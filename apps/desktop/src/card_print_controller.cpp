#include "card_print_controller.hpp"
#include "deck_cli_client.hpp"
#include "desktop_backend.hpp"
#include <QBuffer>
#include <QCryptographicHash>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QtConcurrent/QtConcurrentRun>
#include <stdexcept>

namespace {
QString layoutKey(const QString& identity) {
    return QStringLiteral("printing/layouts/")
           + QString::fromLatin1(
               QCryptographicHash::hash(identity.toUtf8(), QCryptographicHash::Sha256).toHex()
           );
}
QString renderPrintPage(const card_print::Document& document, int index) {
    const auto image = card_print::preview(document, index);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    if (!image.save(&buffer, "PNG"))
        throw std::runtime_error("preview encoding failed");
    return "data:image/png;base64," + QString::fromLatin1(bytes.toBase64());
}
void writePrintRequest(QTemporaryFile& input, const QJsonObject& request) {
    if (!input.open())
        throw std::runtime_error("print request unavailable");
    const auto bytes = QJsonDocument(request).toJson(QJsonDocument::Compact);
    if (input.write(bytes) != bytes.size() || !input.flush())
        throw std::runtime_error("print request write failed");
}
QString outputFolder(const QString& path, const QString& project) {
    const QFileInfo info(path);
    if (!info.isAbsolute() || !info.isDir() || !info.isReadable() || !info.isWritable())
        return {};
    const auto canonical = info.canonicalFilePath();
    if (canonical.isEmpty())
        return {};
    const auto projectPath = QFileInfo(project).canonicalFilePath();
    QDir directory(canonical);
    do {
        if ((!projectPath.isEmpty() && directory.absolutePath() == projectPath)
            || directory.dirName().endsWith(".deck", Qt::CaseInsensitive)
            || directory.dirName().endsWith(".shape", Qt::CaseInsensitive))
            return {};
    } while (directory.cdUp());
    return canonical;
}
QString pdfBaseName(QString name) {
    static const QRegularExpression invalid(QStringLiteral(R"([/\\:*?"<>|\p{Cc}\p{Cf}])"));
    name.replace(invalid, QStringLiteral("_"));
    name = name.simplified().left(64);
    if (!name.isEmpty() && name.at(name.size() - 1).isHighSurrogate())
        name.chop(1);
    while (!name.isEmpty() && (name.endsWith('.') || name.endsWith(' ')))
        name.chop(1);
    while (name.startsWith('.') || name.startsWith(' '))
        name.remove(0, 1);
    if (name.isEmpty())
        return QStringLiteral("Cards");
    static const QRegularExpression reserved(
        QStringLiteral("^(con|prn|aux|nul|com[1-9]|lpt[1-9])(?:\\..*)?$"),
        QRegularExpression::CaseInsensitiveOption
    );
    if (reserved.match(name).hasMatch())
        name.prepend('_');
    return name;
}
} // namespace

CardPrintController::CardPrintController(
    DesktopBackend& backend,
    const DeckCliClient& cli,
    const QString& settingsFile,
    QObject* parent
)
    : QObject(parent), backend_(backend), cli_(cli), settings_(settingsFile, QSettings::IniFormat) {
    // Keep page rendering on a single worker separate from other desktop jobs.
    page_pool_.setMaxThreadCount(1);
    connect(&backend_, &DesktopBackend::projectChanged, this, [this] {
        if (project_id_ != backend_.projectId() || project_path_ != backend_.bundlePath())
            clear();
    });
    connect(&plan_watcher_, &QFutureWatcher<PreparedSheet>::finished, this, [this] {
        const auto result = plan_watcher_.future().takeResult();
        const auto version = active_preparation_version_;
        const bool draftPreflight = active_draft_preflight_;
        active_preparation_version_ = -1;
        // A result has no effect after a different request, project or dialog lifetime takes over.
        if (version == version_ && preparing_ && project_id_ == backend_.projectId()
            && project_path_ == backend_.bundlePath()) {
            if (draftPreflight) {
                preparing_ = false;
                const bool success = result.error.isEmpty();
                if (!success)
                    reportPreparationError(result.error, true);
                emit documentChanged();
                if (version == version_)
                    emit draftPreflightFinished(version, success);
            } else {
                const bool success = installPreparedSheet(result);
                if (version == version_)
                    emit preparationFinished(success);
            }
        }
        startPreparation();
    });
    connect(&page_watcher_, &QFutureWatcher<RenderedPage>::finished, this, [this] {
        const auto result = page_watcher_.future().takeResult();
        const auto request = std::move(*active_page_request_);
        active_page_request_.reset();
        if (loading_page_ && request.index == requested_page_index_ && request.version == version_
            && document_ == request.document && project_id_ == backend_.projectId()
            && project_path_ == backend_.bundlePath()) {
            loading_page_ = false;
            page_preview_failed_ = !result.error.isEmpty();
            if (page_preview_failed_)
                qWarning().noquote() << "card print:" << result.error;
            else
                setPreview(request.index, result.source);
            emit pageNavigationChanged();
        }
        startPageRendering();
    });
    connect(&watcher_, &QFutureWatcher<QString>::finished, this, [this] {
        const auto result = watcher_.result();
        const auto destination = pending_export_pdf_;
        const bool current = pending_export_version_ == version_ && !destination.isEmpty()
                             && project_id_ == backend_.projectId()
                             && project_path_ == backend_.bundlePath() && document_;
        pending_export_pdf_.clear();
        pending_export_version_ = -1;
        running_ = false;
        if (current) {
            if (result.isEmpty()) {
                exported_pages_ = document_->pages.size();
                exported_pdf_ = destination;
                error_.clear();
            } else {
                qWarning().noquote() << "card print:" << result;
                error_ = QString::fromUtf8(QT_TR_NOOP(
                    "Could not export PDF. Choose a new file outside the project and try again."
                ));
                exported_pages_ = 0;
                exported_pdf_.clear();
            }
            emit finished(result.isEmpty());
        }
        emit statusChanged();
    });
}
CardPrintController::~CardPrintController() {
    plan_watcher_.waitForFinished();
    page_watcher_.waitForFinished();
    watcher_.waitForFinished();
}
QString CardPrintController::status() const {
    if (running_)
        return tr("Exporting print PDF…");
    if (exported_pages_ == 1)
        return tr("Exported 1 page. Print at 100% or Actual size.");
    return exported_pages_
               ? tr("Exported %1 pages. Print at 100% or Actual size.").arg(exported_pages_)
               : QString{};
}
QString CardPrintController::pagePreviewError() const {
    return page_preview_failed_ ? tr("Could not show this print page. Try again.") : QString{};
}
void CardPrintController::clear() {
    ++version_;
    preparing_ = false;
    queued_preparation_.reset();
    document_.reset();
    preview_cache_.clear();
    preview_.clear();
    error_.clear();
    problem_card_id_.clear();
    layout_rejected_ = false;
    page_index_ = 0;
    requested_page_index_ = 0;
    loading_page_ = false;
    page_preview_failed_ = false;
    exported_pages_ = 0;
    exported_pdf_.clear();
    pending_export_pdf_.clear();
    pending_export_version_ = -1;
    emit documentChanged();
    emit previewChanged();
    emit pageNavigationChanged();
    emit statusChanged();
}
void CardPrintController::closePreview() {
    if (!running_)
        clear();
}
void CardPrintController::invalidatePreparation() {
    if (running_)
        return;
    ++version_;
    preparing_ = true;
    queued_preparation_.reset();
    loading_page_ = false;
    page_preview_failed_ = false;
    error_.clear();
    problem_card_id_.clear();
    layout_rejected_ = false;
    exported_pages_ = 0;
    exported_pdf_.clear();
    emit statusChanged();
    emit documentChanged();
    emit pageNavigationChanged();
}
bool CardPrintController::fail(const char* message, const QString& detail) {
    qWarning().noquote() << "card print:" << detail;
    error_ = QString::fromUtf8(message);
    exported_pages_ = 0;
    exported_pdf_.clear();
    emit statusChanged();
    return false;
}
QVariantMap CardPrintController::savedLayout(const QString& identity) const {
    return identity.isEmpty() ? QVariantMap{} : settings_.value(layoutKey(identity)).toMap();
}
void CardPrintController::saveLayout(const QString& identity, const QVariantMap& layout) {
    if (identity.isEmpty() || layout.isEmpty())
        return;
    const auto key = layoutKey(identity);
    if (settings_.value(key).toMap() == layout)
        return;
    settings_.setValue(key, layout);
    settings_.sync();
}
bool CardPrintController::preflightDraft(
    const QVariantMap& draft,
    const QVariantMap& options,
    const QVariantMap& imposition
) {
    if (running_)
        return false;
    clear();
    project_id_ = backend_.projectId();
    project_path_ = backend_.bundlePath();
    queued_preparation_ = PreparationRequest{
        .project_path = project_path_,
        .json = {{"action", "print_preflight"},
                 {"artifact_id", draft.value("artifact_id").toString()},
                 {"draft_digest", draft.value("draft_digest").toString()},
                 {"options", QJsonObject::fromVariantMap(options)},
                 {"imposition", QJsonObject::fromVariantMap(imposition)}},
        .previous_side = {},
        .draft_preflight = true
    };
    preparing_ = true;
    startPreparation();
    emit documentChanged();
    return true;
}
bool CardPrintController::prepare(
    const QVariantMap& source,
    const QVariantMap& options,
    const QVariantMap& imposition,
    bool keepPreviewPage
) {
    if (running_)
        return false;
    const auto request = planRequest(source, options, imposition, keepPreviewPage);
    invalidatePreparation();
    project_id_ = backend_.projectId();
    project_path_ = request.project_path;
    return installPreparedSheet(prepareRequest(cli_, request));
}
bool CardPrintController::prepareAsync(
    const QVariantMap& source,
    const QVariantMap& options,
    const QVariantMap& imposition,
    bool keepPreviewPage
) {
    if (running_)
        return false;
    auto request = planRequest(source, options, imposition, keepPreviewPage);
    invalidatePreparation();
    project_id_ = backend_.projectId();
    project_path_ = request.project_path;
    queued_preparation_ = std::move(request);
    startPreparation();
    return true;
}
CardPrintController::PreparationRequest CardPrintController::planRequest(
    const QVariantMap& source,
    const QVariantMap& options,
    const QVariantMap& imposition,
    bool keepPreviewPage
) const {
    const auto sourcePin = QJsonObject::fromVariantMap(source);
    const bool sameSource =
        keepPreviewPage && document_ && document_->summary["source"] == sourcePin
        && project_id_ == backend_.projectId() && project_path_ == backend_.bundlePath();
    const auto* previousPage = sameSource ? &document_->pages.at(requested_page_index_) : nullptr;
    QJsonObject request{
        {"action", "print_plan"},
        {"source", sourcePin},
        {"options", QJsonObject::fromVariantMap(options)}
    };
    if (!imposition.isEmpty())
        request["imposition"] = QJsonObject::fromVariantMap(imposition);
    return {
        backend_.bundlePath(),
        std::move(request),
        previousPage ? previousPage->sheet_index : -1,
        previousPage ? previousPage->side : QString{}
    };
}
CardPrintController::PreparedSheet
CardPrintController::prepareRequest(const DeckCliClient& cli, const PreparationRequest& request) {
    PreparedSheet result;
    try {
        QTemporaryFile input;
        if (request.draft_preflight) {
            const auto artifact = request.json["artifact_id"].toString();
            const auto digest = request.json["draft_digest"].toString();
            if (request.project_path.isEmpty() || artifact.isEmpty() || digest.isEmpty())
                throw std::runtime_error("saved draft required");
            writePrintRequest(input, request.json);
            const auto check = cli.run({"card-kit", request.project_path, input.fileName()})
                                   ["print_preflight"].toObject();
            if (check["artifact_id"].toString() != artifact || check["draft_digest"].toString() != digest)
                throw std::runtime_error("print draft mismatch");
            return result;
        }
        const auto sourcePin = request.json["source"].toObject();
        if (request.project_path.isEmpty() || sourcePin["artifact_id"].toString().isEmpty()
            || sourcePin["revision_id"].toString().isEmpty())
            throw std::runtime_error("accepted kit required");
        writePrintRequest(input, request.json);
        {
            const auto plan = cli.printPlan(request.project_path, input.fileName());
            if (plan["source"].toObject() != sourcePin)
                throw std::runtime_error("print source mismatch");
            result.document = card_print::prepare(plan);
        }
        if (request.previous_sheet >= 0) {
            const auto& pages = result.document->pages;
            const auto targetSheet = qMin(request.previous_sheet, pages.constLast().sheet_index);
            for (int index = 0; index < pages.size(); ++index) {
                const auto& page = pages[index];
                if (page.sheet_index == targetSheet) {
                    result.page = index;
                    if (page.side == request.previous_side)
                        break;
                }
            }
        }
        result.preview = renderPrintPage(*result.document, result.page);
    } catch (const std::exception& e) {
        result.document.reset();
        result.error = QString::fromUtf8(e.what());
    }
    return result;
}
void CardPrintController::startPreparation() {
    if (active_preparation_version_ >= 0 || !queued_preparation_)
        return;
    active_preparation_version_ = version_;
    active_draft_preflight_ = queued_preparation_->draft_preflight;
    auto request = std::move(*queued_preparation_);
    queued_preparation_.reset();
    plan_watcher_.setFuture(QtConcurrent::run(prepareRequest, cli_, std::move(request)));
}
bool CardPrintController::installPreparedSheet(const PreparedSheet& result) {
    preparing_ = false;
    document_ = result.document;
    preview_cache_.clear();
    requested_page_index_ = result.page;
    setPreview(result.page, result.preview);
    emit pageNavigationChanged();
    emit documentChanged();
    if (!result.error.isEmpty())
        return reportPreparationError(result.error);
    return bool(document_);
}
bool CardPrintController::reportPreparationError(const QString& detail, bool draftPreflight) {
    layout_rejected_ = detail.startsWith("deck.print.") || detail.startsWith("card_print.")
                       || detail.startsWith("card_render.cover_limit:");
    static const QRegularExpression cardError(
        R"((?:card_print\.text_overflow|card_render\.cover_limit): card ([A-Za-z0-9_-]{1,64}) )"
    );
    const auto problem = cardError.match(detail);
    if (problem.hasMatch())
        problem_card_id_ = problem.captured(1);
    if (detail.contains("deck.print.grid") || detail.contains("deck.print.card"))
        return fail(QT_TR_NOOP("Choose valid rows, columns and a card from this set."), detail);
    if (detail.contains("card_print.back_required"))
        return fail(
            QT_TR_NOOP(
                "Add a card back in Whole set settings, then accept this version before "
                "printing backs."
            ),
            detail
        );
    if (detail.contains("card_print.back_incomplete"))
        return fail(
            QT_TR_NOOP(
                "The card back is incomplete. Choose an accepted image or a solid color in "
                "Whole set settings, then accept this version."
            ),
            detail
        );
    if (detail.contains("card_print.back_offset"))
        return fail(
            QT_TR_NOOP(
                "Keep each back offset between -10 and 10 mm, with the cards and cut lines "
                "on the paper. Reduce the offsets or use smaller cards."
            ),
            detail
        );
    if (detail.contains("card_print.back_bleed"))
        return fail(
            QT_TR_NOOP(
                "Back bleed must be between 0 and 3 mm and stay on the paper. Reduce bleed or "
                "offsets, or increase the margin."
            ),
            detail
        );
    if (detail.contains("card_render.cover_limit:"))
        return fail(
            QT_TR_NOOP(
                "An image is too narrow or wide for edge cropping. Go back to cards and "
                "choose Show the complete image, or use artwork with more suitable proportions."
            ),
            detail
        );
    if (detail.contains("card_print.cut_clearance"))
        return fail(QT_TR_NOOP("The card gap must be at least as wide as the cut line."), detail);
    if (detail.contains("card_print.crop_clearance"))
        return fail(
            QT_TR_NOOP(
                "The crop marks need more room. Increase the card spacing or shorten the "
                "marks, and keep the mark offset at least half the line width."
            ),
            detail
        );
    if (detail.contains("card_print.paper_fit"))
        return fail(
            QT_TR_NOOP(
                "The cards and crop marks do not fit on this paper. Use smaller cards or "
                "margins, or shorter crop marks."
            ),
            detail
        );
    if (detail.contains("card_print.artwork_bytes") || detail.contains("card_print.artwork_pixels"))
        return fail(
            QT_TR_NOOP(
                "The selected artwork exceeds the print limit. Choose Repeat one card or "
                "use smaller images."
            ),
            detail
        );
    if (detail.contains("card_print.quantity_limit") || detail.contains("card_print.page_limit"))
        return fail(
            QT_TR_NOOP(
                "This print job has too many copies or pages. Reduce the quantities or split "
                "the cards into smaller sets."
            ),
            detail
        );
    if (detail.contains("card_print.slot_limit"))
        return fail(
            QT_TR_NOOP("Too many cards fit on one sheet. Use a larger card size or more spacing."),
            detail
        );
    if (detail.contains("card_print.incomplete"))
        return fail(
            QT_TR_NOOP(
                "Some cards still need content for their chosen layout. Check the unfinished "
                "cards and accept the version before printing."
            ),
            detail
        );
    if (detail.contains("card_print.text_overflow"))
        return fail(
            QT_TR_NOOP(
                "The text does not fit at a readable print size. Shorten it or use larger "
                "cards, then check the layout again."
            ),
            detail
        );
    if (detail.contains("card_print.option_range"))
        return fail(
            QT_TR_NOOP(
                "One of the print measurements is outside its allowed range. Check the paper "
                "and crop-mark settings."
            ),
            detail
        );
    if (draftPreflight)
        return fail(
            QT_TR_NOOP("Could not check this draft for printing. Return to the card set and check the saved draft."),
            detail
        );
    return fail(
        QT_TR_NOOP(
            "Could not prepare this print layout. Reopen the accepted card version and check "
            "its saved artwork, then try again."
        ),
        detail
    );
}
bool CardPrintController::showPage(int index) {
    if (!ready() || index < 0 || index >= document_->pages.size())
        return false;
    if (index == requested_page_index_ && (loading_page_ || (index == page_index_ && !page_preview_failed_)))
        return true;
    requested_page_index_ = index;
    page_preview_failed_ = false;
    loading_page_ = false;
    if (index != page_index_) {
        if (const auto* cached = preview_cache_.object(index)) {
            preview_ = *cached;
            page_index_ = index;
            emit previewChanged();
        } else {
            loading_page_ = true;
            startPageRendering();
        }
    }
    emit pageNavigationChanged();
    return true;
}
void CardPrintController::startPageRendering() {
    // The latest requested index is the only waiting slot. It never owns a second render result.
    if (active_page_request_ || !loading_page_)
        return;
    active_page_request_ = PageRequest{document_, version_, requested_page_index_};
    page_watcher_.setFuture(QtConcurrent::run(&page_pool_, [request = *active_page_request_] {
        try {
            return RenderedPage{renderPrintPage(*request.document, request.index), {}};
        } catch (const std::exception& error) {
            return RenderedPage{{}, QString::fromUtf8(error.what())};
        }
    }));
}
void CardPrintController::setPreview(int index, const QString& source) {
    preview_ = source;
    page_index_ = index;
    const auto cost = source.size() * qsizetype(sizeof(QChar));
    if (cost > 0 && cost <= preview_cache_.maxCost())
        preview_cache_.insert(index, new QString(source), cost);
    emit previewChanged();
}
QUrl CardPrintController::suggestedPdfDestination(const QUrl& folder) const {
    auto directory = folder.isLocalFile()
                         ? outputFolder(folder.toLocalFile(), backend_.bundlePath())
                         : QString{};
    if (directory.isEmpty())
        directory = outputFolder(
            QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
            backend_.bundlePath()
        );
    if (directory.isEmpty())
        return {};
    const auto name = pdfBaseName(document_ ? document_->name : QString{});
    auto path = QDir(directory).filePath(name + ".pdf");
    quint64 copy = 2;
    while (QFileInfo::exists(path) || QFileInfo(path).isSymLink())
        path = QDir(directory).filePath(name + " (" + QString::number(copy++) + ").pdf");
    return QUrl::fromLocalFile(path);
}
bool CardPrintController::exportPdf(const QUrl& destination, int expectedVersion) {
    if (running_)
        return false;
    if (!ready() || expectedVersion != version_ || !destination.isLocalFile()
        || project_id_ != backend_.projectId() || project_path_ != backend_.bundlePath())
        return fail(
            QT_TR_NOOP("The print layout changed. Choose the PDF destination again."),
            "stale print export"
        );
    const auto document = document_;
    const auto project = project_path_;
    const QFileInfo requested(destination.toLocalFile());
    if (!requested.isAbsolute())
        return fail(
            QT_TR_NOOP(
                "Could not export PDF. Choose a new file outside the project and try again."
            ),
            "absolute PDF destination required"
        );
    const auto directory = requested.dir().canonicalPath();
    const auto path = directory.isEmpty() ? requested.absoluteFilePath()
                                          : QDir(directory).filePath(requested.fileName());
    running_ = true;
    error_.clear();
    exported_pages_ = 0;
    exported_pdf_.clear();
    pending_export_pdf_ = QUrl::fromLocalFile(path);
    pending_export_version_ = version_;
    emit statusChanged();
    watcher_.setFuture(QtConcurrent::run([document, path, project] {
        try {
            card_print::exportPdf(*document, path, project);
            return QString{};
        } catch (const std::exception& e) {
            return QString::fromUtf8(e.what());
        }
    }));
    return true;
}
bool CardPrintController::openExportedPdf() {
    const QFileInfo file(exported_pdf_.toLocalFile());
    if (running_ || !document_ || !exported_pdf_.isLocalFile()
        || project_id_ != backend_.projectId() || project_path_ != backend_.bundlePath()
        || !file.isAbsolute() || !file.isFile() || file.isSymLink() || !file.isReadable())
        return fail(
            QT_TR_NOOP("The exported PDF is no longer available. Export it again before opening."),
            "exported PDF is unavailable"
        );
    if (!QDesktopServices::openUrl(exported_pdf_))
        return fail(
            QT_TR_NOOP("Could not open the exported PDF. Open it from the destination folder."),
            "PDF viewer could not open the exported file"
        );
    return true;
}
