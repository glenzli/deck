#include "codex_artwork_controller.hpp"
#include "card_kit_controller.hpp"
#include "codex_cli_settings.hpp"
#include "desktop_backend.hpp"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QJsonDocument>
#include <QPainter>
#include <QSaveFile>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace {
constexpr qint64 imageLimit = 20 * 1024 * 1024;
constexpr qsizetype lineLimit = 30 * 1024 * 1024;
constexpr int promptLimit = 24 * 1024;
constexpr int startupTimeout = 25 * 1000;
constexpr int generationTimeout = 10 * 60 * 1000;
constexpr auto preferredArtworkModel = "gpt-6.2-sol";
constexpr int preferredModelPriority = 3;
constexpr QStringView styleImagePrefix = u"data:image/jpeg;base64,";
constexpr qsizetype styleImageLimit = 256 * 1024;
constexpr qsizetype chatStyleImageLimit = 16 * 1024;
enum RequestId {
    Initialize = 1,
    ReadConfig,
    ReadAccount,
    ListModels,
    StartThread,
    StartTurn,
    ReadImage,
    Interrupt
};

bool saveFile(const QString& path, const QByteArray& bytes) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

QByteArray imageFormat(const QByteArray& bytes, bool pngOnly) {
    if (bytes.isEmpty() || bytes.size() > imageLimit)
        return {};
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    const auto format = reader.format();
    const auto size = reader.size();
    if ((format != "png" && (pngOnly || format != "jpeg")) || size.isEmpty() || size.width() > 4096
        || size.height() > 4096 || reader.read().isNull())
        return {};
    return format;
}

QByteArray readImage(const QString& path) {
    const QFileInfo info(path);
    if (!info.isFile() || info.size() > imageLimit)
        return {};
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.read(imageLimit + 1) : QByteArray{};
}

QByteArray decodeImage(QStringView encoded) {
    if (encoded.isEmpty() || encoded.size() > 4 * ((imageLimit + 2) / 3))
        return {};
    auto decoded =
        QByteArray::fromBase64Encoding(encoded.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded || decoded.decoded.size() > imageLimit)
        return {};
    return std::move(decoded.decoded);
}

QString encodeStyleImage(const QImage& image, int quality) {
    QBuffer jpeg;
    if (!jpeg.open(QIODevice::WriteOnly) || !image.save(&jpeg, "JPEG", quality))
        return {};
    return styleImagePrefix.toString() + QString::fromLatin1(jpeg.data().toBase64());
}

QJsonObject rpc(int id, const QString& method, const QJsonObject& params) {
    return {{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}};
}

struct ArtworkModel {
    QString name;
    QString effort;
    int priority = 0;
};

ArtworkModel modelForArtwork(const QJsonArray& models) {
    ArtworkModel selected;
    for (const auto& entry : models) {
        const auto model = entry.toObject();
        const auto name = model.value("model").toString();
        const auto modalities = model.value("inputModalities").toArray();
        const bool supportsImages = modalities.contains("text") && modalities.contains("image");
        if (!deck_codex::safeIdentifier(name, 200) || (!supportsImages && !modalities.isEmpty()))
            continue;
        QStringList efforts;
        for (const auto& value : model.value("supportedReasoningEfforts").toArray()) {
            const auto effort = value.toObject().value("reasoningEffort").toString();
            if (deck_codex::safeIdentifier(effort, 32))
                efforts.append(effort);
        }
        if (name == preferredArtworkModel && supportsImages && efforts.contains("high"))
            return {name, "high", preferredModelPriority};
        if (model.value("hidden").toBool())
            continue;
        const auto priority = model.value("isDefault").toBool() ? 2 : 1;
        if (priority > selected.priority) {
            const auto effort = model.value("defaultReasoningEffort").toString();
            selected = {name, efforts.contains(effort) ? effort : efforts.value(0), priority};
        }
    }
    return selected;
}

QString errorDetail(const QJsonValue& error) {
    const auto detail = error.toObject().value("message").toString();
    const auto nested = QJsonDocument::fromJson(detail.toUtf8())
                            .object()
                            .value("error")
                            .toObject()
                            .value("message")
                            .toString();
    return (nested.isEmpty() ? detail : nested).simplified().left(320);
}
} // namespace

CodexArtworkController::CodexArtworkController(
    DesktopBackend& backend,
    CardKitController& cards,
    const DeckCliClient& cli,
    const QString& settings,
    QObject* parent
)
    : QObject(parent), backend_(backend), cards_(cards), cli_(cli),
      settings_(settings, QSettings::IniFormat) {
    deadline_.setSingleShot(true);
    connect(&backend_, &DesktopBackend::projectChanged, this, &CodexArtworkController::changed);
    connect(&cards_, &CardKitController::documentChanged, this, &CodexArtworkController::changed);
    connect(&cards_, &CardKitController::previewChanged, this, &CodexArtworkController::changed);
    connect(
        &reference_,
        &QFutureWatcher<QStringList>::finished,
        this,
        &CodexArtworkController::finishReference
    );
    connect(
        &preview_,
        &QFutureWatcher<Preview>::finished,
        this,
        &CodexArtworkController::finishPreview
    );
    connect(
        &process_,
        &QProcess::readyReadStandardOutput,
        this,
        &CodexArtworkController::readFrames
    );
    connect(&process_, &QProcess::readyReadStandardError, this, [this] {
        process_.readAllStandardError();
    });
    connect(&process_, &QProcess::started, this, [this] {
        if (phase_ == Phase::Connecting)
            send(rpc(
                Initialize,
                "initialize",
                {{"clientInfo", QJsonObject{{"name", "deck"}, {"title", "Deck"}, {"version", "1"}}},
                 {"capabilities",
                  QJsonObject{{"experimentalApi", true}, {"requestAttestation", false}}}}
            ));
    });
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && phase_ == Phase::Connecting)
            fail(tr("Could not start Codex App Server. Check the executable in Deck settings."));
    });
    connect(&process_, &QProcess::finished, this, [this] {
        readFrames();
        if (process_.state() != QProcess::NotRunning)
            return;
        if (std::exchange(restartPending_, false)) {
            launchServer();
            return;
        }
        if (phase_ == Phase::Stopping) {
            if (referencePending_ || renderPending_)
                return;
            phase_ = Phase::Stopped;
            deadline_.stop();
            resetResult();
        } else if (phase_ == Phase::Rendering) {
            if (!renderPending_)
                finishPreview();
            return;
        } else if (taskActive()) {
            fail(tr("Codex App Server closed before returning an image."));
            return;
        }
        if (!ready())
            session_.reset();
        emit changed();
    });
    connect(&deadline_, &QTimer::timeout, this, [this] {
        if (phase_ == Phase::Stopping) {
            phase_ = Phase::Stopped;
            stopServer();
            emit changed();
        } else if (taskActive()) {
            fail(tr("Codex timed out. You can retry this request."));
        }
    });
}

CodexArtworkController::~CodexArtworkController() {
    if (process_.state() != QProcess::NotRunning) {
        process_.disconnect(this);
        process_.kill();
        process_.waitForFinished(1000);
    }
}

bool CodexArtworkController::busy() const {
    return taskActive() || process_.state() != QProcess::NotRunning;
}

bool CodexArtworkController::taskActive() const {
    return phase_ >= Phase::PreparingReference && phase_ <= Phase::Stopping;
}

bool CodexArtworkController::ready() const {
    return phase_ == Phase::Ready;
}

bool CodexArtworkController::targetCurrent() const {
    const auto draft = cards_.draft();
    return !target_.card.isEmpty() && backend_.projectOpen()
           && backend_.projectId() == target_.project && backend_.bundlePath() == target_.path
           && draft.value("artifact_id").toString() == target_.kit
           && draft.value("draft_digest").toString() == target_.digest
           && cards_.reviewGeneration() == target_.generation;
}

bool CodexArtworkController::canApply() const {
    return ready() && targetCurrent() && !cropLimited_;
}

QString CodexArtworkController::executable() const {
    return deck_codex::executable(settings_);
}

bool CodexArtworkController::setExecutable(const QUrl& file) {
    if (busy())
        return false;
    if (!deck_codex::setExecutable(settings_, file)) {
        error_ = tr("Choose an executable Codex CLI file.");
        emit changed();
        return false;
    }
    error_.clear();
    emit changed();
    return true;
}

QString CodexArtworkController::status() const {
    switch (phase_) {
    case Phase::PreparingReference:
        return tr("Preparing the reference image…");
    case Phase::Connecting:
    case Phase::CheckingConfiguration:
    case Phase::CheckingAccount:
    case Phase::FindingModel:
    case Phase::StartingThread:
    case Phase::StartingTurn:
        return tr("Connecting to Codex…");
    case Phase::Generating:
    case Phase::ReadingImage:
        return tr("Codex is generating an image…");
    case Phase::Rendering:
        return tr("Rendering the candidate in the card frame…");
    case Phase::Stopping:
        return tr("Stopping…");
    case Phase::Cancelled:
        return tr("Generation cancelled.");
    case Phase::Stopped:
        return tr("Stopped waiting for Codex.");
    case Phase::Ready:
        if (!targetCurrent())
            return tr("The saved draft changed. Generate again from the current card.");
        if (cropLimited_)
            return tr(
                "This image exceeds the crop limits for the card. Try different proportions."
            );
        return tr("Review how the candidate fits inside the frame.");
    default:
        return {};
    }
}

QUrl CodexArtworkController::imageSource() const {
    return ready() ? QUrl::fromLocalFile(png_) : QUrl{};
}

QUrl CodexArtworkController::cardSource() const {
    return ready() ? QUrl::fromLocalFile(svg_) : QUrl{};
}

QString CodexArtworkController::makePrompt(const QVariantMap& details) const {
    const auto stage = details.value("stage").toString().trimmed();
    const auto level = stage.normalized(QString::NormalizationForm_KC).toUpper();
    const auto name = details.value("name").toString();
    const auto alternate = details.value("alternate").toString().trimmed();
    QStringList lines{
        tr("Generate one standalone illustration for this card. Keep the image free of lettering, "
           "numbers, logos, and card borders."),
        tr("Subject: %1").arg(alternate.isEmpty() ? name : name + " (" + alternate + ")")
    };
    if (!stage.isEmpty())
        lines << tr("Stage: %1").arg(stage);
    const auto window = details.value("window").toMap();
    const auto width = window.value("width").toDouble();
    const auto height = window.value("height").toDouble();
    if (width > 0 && height > 0)
        lines << tr("Match the image window aspect ratio, %1 wide to %2 high.")
                     .arg(width, 0, 'g', 5)
                     .arg(height, 0, 'g', 5);
    lines << tr(
        "Center the subject and the main action. Leave breathing room for the frame and keep "
        "important features away from the top corners."
    );
    QString scale;
    if (level == QStringLiteral("幼年期I") || level == "BABY I" || level == "FRESH")
        scale = "68–72%";
    else if (level == QStringLiteral("幼年期II") || level == "BABY II" || level == "IN-TRAINING")
        scale = "73–77%";
    else if (level == QStringLiteral("成长期") || level == "ROOKIE")
        scale = "78–82%";
    else if (
        level == QStringLiteral("成熟期") || level == QStringLiteral("完全体")
        || level == QStringLiteral("究极体") || level == "CHAMPION" || level == "ULTIMATE"
        || level == "MEGA"
    )
        scale = "84–88%";
    if (!scale.isEmpty())
        lines << tr("Frame the full silhouette at about %1 of the artwork window along its longest "
                    "relative dimension. Keep ears, limbs, and tails clear of the frame.")
                     .arg(scale);
    for (const auto& key : {"brief", "style", "direction"}) {
        const auto value = details.value(key).toString().trimmed();
        if (!value.isEmpty())
            lines << value;
    }
    return lines.join("\n\n");
}

bool CodexArtworkController::start(
    const QString& cardId,
    const QString& prompt,
    const QUrl& reference
) {
    if (ready() && !chatRequestId_.isEmpty())
        return false;
    QString path;
    if (reference.isLocalFile() && reference.host().isEmpty() && !reference.hasQuery()
        && !reference.hasFragment() && QDir::isAbsolutePath(reference.toLocalFile()))
        path = reference.toLocalFile();
    return startJob(
        {},
        cardId,
        cards_.draft().value("draft_digest").toString(),
        prompt,
        reference.isEmpty() ? Reference::None : Reference::LocalFile,
        reference.isEmpty() ? QStringList{} : QStringList{path}
    );
}

bool CodexArtworkController::startFromChat(
    const QString& requestId,
    const QString& cardId,
    const QString& expectedDraftDigest,
    const QString& prompt,
    const QString& referenceKind,
    const QStringList& attachmentData,
    const QStringList& styleImages
) {
    if (ready() || !deck_codex::safeIdentifier(requestId, 128))
        return false;
    auto kind = Reference::Invalid;
    if (referenceKind == "none")
        kind = Reference::None;
    else if (referenceKind == "current")
        kind = Reference::Current;
    else if (referenceKind == "attachment")
        kind = Reference::Attachment;
    else if (referenceKind == "use_attachment")
        kind = Reference::DirectAttachment;
    return startJob(requestId, cardId, expectedDraftDigest, prompt, kind, attachmentData, styleImages);
}

QByteArray CodexArtworkController::readPinnedArtwork(
    const DeckCliClient& cli, const Target& target, const QJsonObject& source,
    const QTemporaryDir& files, int timeoutMs
) {
    if (source.value("artifact_id").toString().isEmpty() || source.value("revision_id").toString().isEmpty())
        return {};
    try {
        const auto request = files.filePath("reference.json");
        DeckCliClient::publishJson(
            request,
            {{"project_id", target.project},
             {"target", QJsonObject{{"artifact_id", target.kit}, {"draft_digest", target.digest},
                                    {"card_id", target.card}}}}
        );
        const auto result = cli.run({"artwork-reference", target.path, request}, timeoutMs);
        if (result.value("source").toObject() == source)
            return decodeImage(result.value("png").toString());
    } catch (const std::exception&) {
        return {};
    }
    return {};
}

QString CodexArtworkController::stylePreview(const QString& cardId, const QString& expectedDraftDigest) const {
    const auto draft = cards_.draft();
    const Target target{backend_.projectId(), backend_.bundlePath(), draft.value("artifact_id").toString(),
                        expectedDraftDigest, cardId, cards_.reviewGeneration()};
    if (target.project.isEmpty() || target.path.isEmpty() || target.kit.isEmpty() || target.digest.isEmpty()
        || draft.value("draft_digest").toString() != target.digest)
        return {};
    const auto cards = draft.value("composition").toMap().value("cards").toList();
    const auto card = std::find_if(cards.cbegin(), cards.cend(), [&cardId](const QVariant& card) {
        return card.toMap().value("id").toString() == cardId;
    });
    if (card == cards.cend())
        return {};
    const QTemporaryDir files(QDir::temp().filePath("deck-style-reference-XXXXXX"));
    if (!files.isValid())
        return {};
    const auto source = QJsonObject::fromVariantMap(card->toMap().value("artwork").toMap());
    QBuffer input;
    input.setData(readPinnedArtwork(cli_, target, source, files, 5000));
    input.open(QIODevice::ReadOnly);
    QImageReader reader(&input, "PNG");
    const auto size = reader.size();
    if (!size.isValid() || size.isEmpty() || size.width() > 4096 || size.height() > 4096)
        return {};
    if (size.width() > 512 || size.height() > 512)
        reader.setScaledSize(size.scaled(512, 512, Qt::KeepAspectRatio).expandedTo({1, 1}));
    const auto image = reader.read();
    if (image.isNull())
        return {};
    QImage preview(image.size(), QImage::Format_RGB32);
    preview.fill(Qt::white);
    {
        QPainter painter(&preview);
        painter.drawImage(0, 0, image);
    }
    const auto data = encodeStyleImage(preview, 80);
    return data.size() <= styleImageLimit ? data : QString{};
}

QString CodexArtworkController::chatStylePreview(const QString& reference) const {
    if (!reference.startsWith(styleImagePrefix) || reference.size() > styleImageLimit)
        return {};
    const auto image = QImage::fromData(decodeImage(QStringView(reference).sliced(styleImagePrefix.size())), "JPEG");
    if (image.isNull())
        return {};
    const auto preview = image.width() > 320 || image.height() > 320
        ? image.scaled(image.size().scaled(320, 320, Qt::KeepAspectRatio).expandedTo({1, 1}),
                       Qt::IgnoreAspectRatio, Qt::SmoothTransformation) : image;
    for (int quality : {72, 55, 38}) {
        const auto data = encodeStyleImage(preview, quality);
        if (data.size() <= chatStyleImageLimit)
            return data;
    }
    const auto reduced = preview.scaled(192, 192, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    const auto data = encodeStyleImage(reduced, 35);
    return data.size() <= chatStyleImageLimit ? data : QString{};
}

bool CodexArtworkController::startJob(
    const QString& requestId,
    const QString& cardId,
    const QString& expectedDraftDigest,
    const QString& prompt,
    Reference referenceKind,
    const QStringList& references,
    const QStringList& styleImages
) {
    if (busy())
        return false;
    resetResult();
    chatRequestId_ = requestId;
    const bool direct = referenceKind == Reference::DirectAttachment;
    if (!direct) program_ = executable();
    if (!direct && program_.isEmpty()) {
        fail(tr("Install Codex CLI or choose its executable in Deck settings."));
        return false;
    }
    if ((!direct && prompt.trimmed().isEmpty()) || prompt.toUtf8().size() > promptLimit) {
        fail(tr("Enter an image prompt of up to 24 KiB."));
        return false;
    }
    const auto draft = cards_.draft();
    target_ = {
        backend_.projectId(),
        backend_.bundlePath(),
        draft.value("artifact_id").toString(),
        expectedDraftDigest,
        cardId,
        cards_.reviewGeneration()
    };
    const auto composition = draft.value("composition").toMap();
    const auto cards = composition.value("cards").toList();
    const auto card = std::find_if(cards.cbegin(), cards.cend(), [&cardId](const QVariant& card) {
        return card.toMap().value("id").toString() == cardId;
    });
    if (target_.kit.isEmpty() || target_.digest.isEmpty() || !targetCurrent()
        || card == cards.cend()) {
        fail(
            chatRequestId_.isEmpty()
                ? tr("Save and select a card before generating its artwork.")
                : tr("The saved draft changed. Generate again from the current card.")
        );
        return false;
    }
    const auto count = references.size();
    const bool validReferences = referenceKind == Reference::None || referenceKind == Reference::Current
        ? count == 0
        : referenceKind == Reference::Attachment ? count >= 1 && count <= 4
        : (direct || referenceKind == Reference::LocalFile) && count == 1;
    const auto primaryCount = referenceKind == Reference::Current ? 1 : count;
    if (!validReferences || references.contains(QString{}) || styleImages.size() > 3
        || primaryCount + styleImages.size() > 4
        || (!styleImages.isEmpty() && (direct || referenceKind == Reference::LocalFile))
        || std::any_of(styleImages.cbegin(), styleImages.cend(), [](const QString& image) {
            return !image.startsWith(styleImagePrefix) || image.size() > styleImageLimit;
        })) {
        fail(tr("Choose valid artwork references for this request."));
        return false;
    }
    const auto source = QJsonObject::fromVariantMap(card->toMap().value("artwork").toMap());
    if (referenceKind == Reference::Current
        && (source.value("artifact_id").toString().isEmpty()
            || source.value("revision_id").toString().isEmpty())) {
        fail(tr("This card has no artwork to use as a reference."));
        return false;
    }
    const auto root = QDir::temp().canonicalPath();
    if (!root.isEmpty())
        session_ = std::make_shared<QTemporaryDir>(QDir(root).filePath("deck-codex-XXXXXX"));
    if (!session_ || !session_->isValid() || !QDir(session_->path()).mkdir("input")) {
        fail(tr("Could not create a temporary Codex workspace."));
        return false;
    }
    profile_ = "deck_artwork_" + QUuid::createUuid().toString(QUuid::Id128);
    const auto brief = styleImages.isEmpty() ? prompt : prompt + QStringLiteral(
        "\n\nUse the last %1 supplied image(s) only as style references for linework, palette, and shading. "
        "Follow the brief for the subject, setting, and composition."
    ).arg(styleImages.size());
    input_ = QJsonArray{
        QJsonObject{{"type", "text"}, {"text", brief}, {"text_elements", QJsonArray{}}}
    };
    if (referenceKind == Reference::None && styleImages.isEmpty()) {
        launchServer();
        return true;
    }
    referenceKind_ = referenceKind;
    phase_ = Phase::PreparingReference;
    referencePending_ = true;
    reference_.setFuture(
        QtConcurrent::run(
            [cli = cli_, target = target_, source, referenceKind, references, styleImages, files = session_]
            () -> QStringList {
                QStringList paths;
                if (referenceKind == Reference::Current) {
                    const auto bytes = readPinnedArtwork(cli, target, source, *files, 15000);
                    const auto path = files->filePath("input/reference.png");
                    if (imageFormat(bytes, true) != "png" || !saveFile(path, bytes))
                        return {};
                    paths.append(path);
                }

                for (const auto& reference : references) {
                    QByteArray bytes;
                    QByteArray expectedFormat;
                    if (referenceKind == Reference::LocalFile) {
                        bytes = readImage(reference);
                    } else {
                        constexpr QStringView png = u"data:image/png;base64,";
                        constexpr QStringView jpeg = u"data:image/jpeg;base64,";
                        if (reference.startsWith(png)) {
                            bytes = decodeImage(QStringView(reference).sliced(png.size()));
                            expectedFormat = "png";
                        } else if (reference.startsWith(jpeg)) {
                            bytes = decodeImage(QStringView(reference).sliced(jpeg.size()));
                            expectedFormat = "jpeg";
                        }
                    }
                    const auto format = imageFormat(bytes, false);
                    if (format.isEmpty() || (!expectedFormat.isEmpty() && format != expectedFormat))
                        return {};
                    if (referenceKind == Reference::DirectAttachment && format == "jpeg") {
                        const auto image = QImage::fromData(bytes, "JPEG");
                        bytes.clear();
                        QBuffer output(&bytes);
                        if (!output.open(QIODevice::WriteOnly) || !image.save(&output, "PNG"))
                            return {};
                    }
                    const auto path = referenceKind == Reference::DirectAttachment
                        ? files->filePath("attached-" + target.card + ".png")
                        : files->filePath(QStringLiteral("input/reference-%1.%2")
                              .arg(paths.size() + 1).arg(QString::fromLatin1(format)));
                    if (bytes.size() > imageLimit || !saveFile(path, bytes))
                        return {};
                    paths.append(path);
                }
                for (const auto& image : styleImages) {
                    const auto bytes = decodeImage(QStringView(image).sliced(styleImagePrefix.size()));
                    const auto path = files->filePath(QStringLiteral("input/style-%1.jpg").arg(paths.size() + 1));
                    if (imageFormat(bytes, false) != "jpeg" || !saveFile(path, bytes))
                        return {};
                    paths.append(path);
                }
                return paths;
            }
        )
    );
    emit changed();
    return true;
}

void CodexArtworkController::finishReference() {
    referencePending_ = false;
    if (phase_ == Phase::Stopping) {
        phase_ = Phase::Stopped;
        resetResult();
        emit changed();
        return;
    }
    if (phase_ != Phase::PreparingReference)
        return;
    if (!targetCurrent()) {
        fail(tr("The saved draft changed. Generate again from the current card."));
        return;
    }
    const auto paths = reference_.result();
    if (paths.isEmpty()) {
        fail(
            referenceKind_ == Reference::Current
                ? tr("Deck could not read the card’s saved artwork as a reference.")
                : tr("Choose a readable PNG or JPEG reference up to 20 MiB and 4096 pixels per "
                     "side.")
        );
        return;
    }
    if (referenceKind_ == Reference::DirectAttachment) {
        const auto& path = paths.first();
        const auto bytes = readImage(path);
        if (bytes.isEmpty()) {
            fail(tr("Deck could not read the attached artwork."));
            return;
        }
        png_ = path;
        candidateHash_ = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
        renderCandidate();
        return;
    }
    for (const auto& path : paths)
        input_.append(QJsonObject{{"type", "localImage"}, {"path", path}});
    launchServer();
}

void CodexArtworkController::launchServer() {
    if (!targetCurrent()) {
        fail(tr("The saved draft changed. Generate again from the current card."));
        return;
    }
    auto args =
        deck_codex::serverArguments(profile_, disabledServers_, deck_codex::SessionMode::Artwork);
    if (args.isEmpty()) {
        fail(tr("Deck could not verify a Codex session limited to image generation."));
        return;
    }
    buffer_.clear();
    model_.clear();
    effort_.clear();
    modelCursors_.clear();
    modelPriority_ = 0;
    process_.setWorkingDirectory(session_->filePath("input"));
    process_.setProgram(
        instructionSandbox_.isEmpty() ? program_ : QString("/usr/bin/sandbox-exec")
    );
    if (!instructionSandbox_.isEmpty())
        args = instructionSandbox_ + QStringList{program_} + args;
    process_.setArguments(args);
    phase_ = Phase::Connecting;
    deadline_.start(startupTimeout);
    process_.start();
    emit changed();
}

void CodexArtworkController::restartServer() {
    restartPending_ = true;
    stopServer();
}

void CodexArtworkController::resetResult() {
    if (process_.state() == QProcess::NotRunning)
        session_.reset();
    target_ = {};
    input_ = {};
    imported_.clear();
    buffer_.clear();
    candidateHash_.clear();
    thread_.clear();
    turn_.clear();
    item_.clear();
    png_.clear();
    svg_.clear();
    error_.clear();
    program_.clear();
    profile_.clear();
    model_.clear();
    effort_.clear();
    modelCursors_.clear();
    modelPriority_ = 0;
    disabledServers_.clear();
    instructionSandbox_.clear();
    restartPending_ = false;
    referenceKind_ = Reference::None;
    cropLimited_ = false;
}

void CodexArtworkController::stopServer() {
    deadline_.stop();
    if (process_.state() != QProcess::NotRunning)
        process_.kill();
}

void CodexArtworkController::fail(const QString& message) {
    phase_ = Phase::Failed;
    stopServer();
    resetResult();
    error_ = message;
    emit changed();
}

void CodexArtworkController::cancel() {
    if (!taskActive() || phase_ == Phase::Stopping)
        return;
    if (phase_ == Phase::PreparingReference || phase_ == Phase::Rendering) {
        phase_ = Phase::Stopping;
    } else if (
        phase_ == Phase::ReadingImage || turn_.isEmpty() || process_.state() != QProcess::Running
    ) {
        phase_ = Phase::Stopped;
        stopServer();
        resetResult();
    } else {
        phase_ = Phase::Stopping;
        send(rpc(Interrupt, "turn/interrupt", {{"threadId", thread_}, {"turnId", turn_}}));
        deadline_.start(2500);
    }
    emit changed();
}

void CodexArtworkController::discard() {
    if (taskActive()) {
        cancel();
        return;
    }
    resetResult();
    chatRequestId_.clear();
    phase_ = Phase::Idle;
    emit changed();
}

void CodexArtworkController::send(const QJsonObject& message) {
    process_.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
}

void CodexArtworkController::readFrames() {
    const auto chunk = process_.readAllStandardOutput();
    if (!taskActive() || restartPending_ || phase_ == Phase::Rendering)
        return;
    for (qsizetype start = 0; start < chunk.size();) {
        const auto newline = chunk.indexOf('\n', start);
        const auto end = newline < 0 ? chunk.size() : newline;
        if (buffer_.size() + end - start > lineLimit) {
            fail(tr("Codex returned a message larger than Deck can load."));
            return;
        }
        buffer_.append(chunk.constData() + start, end - start);
        if (newline < 0)
            return;
        start = end + 1;
        const auto line = std::exchange(buffer_, QByteArray{});
        if (line.trimmed().isEmpty())
            continue;
        const auto document = QJsonDocument::fromJson(line);
        if (!document.isObject()) {
            fail(tr("Codex App Server returned an invalid response."));
            return;
        }
        handleFrame(document.object());
        if (!taskActive() || restartPending_ || phase_ == Phase::Rendering)
            return;
    }
}

void CodexArtworkController::handleResponse(const QJsonObject& message) {
    const int id = message.value("id").toInt();
    if (!((id == Initialize && phase_ == Phase::Connecting)
          || (id == ReadConfig && phase_ == Phase::CheckingConfiguration)
          || (id == ReadAccount && phase_ == Phase::CheckingAccount)
          || (id == ListModels && phase_ == Phase::FindingModel)
          || (id == StartThread && phase_ == Phase::StartingThread)
          || (id == StartTurn && (phase_ == Phase::StartingTurn || phase_ == Phase::Generating))
          || (id == ReadImage && phase_ == Phase::ReadingImage)))
        return;
    if (message.contains("error") || !message.value("result").isObject()) {
        if (id == ReadImage) {
            fail(tr("Codex could not return the generated image."));
            return;
        }
        const auto detail = errorDetail(message.value("error"));
        fail(detail.isEmpty() ? tr("Codex could not start this image request.") : detail);
        return;
    }
    const auto result = message.value("result").toObject();
    switch (id) {
    case Initialize:
        phase_ = Phase::CheckingConfiguration;
        deadline_.start(startupTimeout);
        send({{"jsonrpc", "2.0"}, {"method", "initialized"}});
        send(
            rpc(ReadConfig,
                "config/read",
                {{"cwd", process_.workingDirectory()}, {"includeLayers", false}})
        );
        break;
    case ReadConfig: {
        const auto config = result.value("config").toObject();
        const auto active = deck_codex::enabledServers(config);
        if (!deck_codex::isolatedConfiguration(config, profile_, deck_codex::SessionMode::Artwork)
            || !active || (!active->isEmpty() && !disabledServers_.isEmpty())) {
            fail(tr("Deck could not verify a Codex session limited to image generation."));
            return;
        }
        if (!active->isEmpty()) {
            disabledServers_ = *active;
            restartServer();
            return;
        }
        phase_ = Phase::CheckingAccount;
        deadline_.start(startupTimeout);
        send(rpc(ReadAccount, "account/read", {{"refreshToken", false}}));
        break;
    }
    case ReadAccount:
        if (!result.value("account").isObject()) {
            fail(tr("Sign in with the Codex CLI to generate images."));
            return;
        }
        listModels();
        break;
    case ListModels:
        acceptModelPage(result);
        break;
    case StartThread: {
        const auto sources = result.value("instructionSources");
        if (!deck_codex::isolatedThread(result, process_.workingDirectory(), profile_)
            || !sources.isArray()) {
            fail(tr("Deck could not verify a Codex session limited to image generation."));
            return;
        }
        if (!verifyModelSelection(
                result.value("model").toString(),
                result.value("reasoningEffort").toString()
            ))
            return;
        if (!sources.toArray().isEmpty()) {
            if (instructionSandbox_.isEmpty()) {
                instructionSandbox_ = deck_codex::instructionSandboxArguments(
                    sources.toArray(),
                    process_.workingDirectory()
                );
                if (!instructionSandbox_.isEmpty()) {
                    restartServer();
                    return;
                }
            }
            fail(tr("Deck could not isolate Codex from external instruction files."));
            return;
        }
        if (!targetCurrent()) {
            fail(tr("The saved draft changed. Generate again from the current card."));
            return;
        }
        thread_ = result.value("thread").toObject().value("id").toString();
        if (!deck_codex::safeIdentifier(thread_, 128)) {
            fail(tr("Codex did not create an image task."));
            return;
        }
        phase_ = Phase::StartingTurn;
        deadline_.start(startupTimeout);
        QJsonObject params{
            {"threadId", thread_},
            {"input", std::exchange(input_, QJsonArray{})},
            {"approvalPolicy", "never"},
            {"model", model_}
        };
        if (!effort_.isEmpty())
            params.insert("effort", effort_);
        send(rpc(StartTurn, "turn/start", params));
        break;
    }
    case StartTurn: {
        const auto turn = result.value("turn").toObject().value("id").toString();
        if (!deck_codex::safeIdentifier(turn, 128) || (!turn_.isEmpty() && turn_ != turn)) {
            fail(tr("Codex did not start an image turn."));
            return;
        }
        turn_ = turn;
        phase_ = Phase::Generating;
        deadline_.start(generationTimeout);
        break;
    }
    case ReadImage:
        if (saveCandidate(result.value("result").toString()))
            renderCandidate();
        return;
    default:
        return;
    }
    emit changed();
}

void CodexArtworkController::listModels(const QString& cursor) {
    QJsonObject params{{"limit", 40}, {"includeHidden", true}};
    if (!cursor.isEmpty())
        params.insert("cursor", cursor);
    phase_ = Phase::FindingModel;
    deadline_.start(startupTimeout);
    send(rpc(ListModels, "model/list", params));
}

void CodexArtworkController::acceptModelPage(const QJsonObject& result) {
    const auto data = result.value("data");
    if (!data.isArray() || data.toArray().size() > 1024) {
        fail(tr("Codex returned an invalid model list."));
        return;
    }
    const auto candidate = modelForArtwork(data.toArray());
    if (candidate.priority > modelPriority_) {
        model_ = candidate.name;
        effort_ = candidate.effort;
        modelPriority_ = candidate.priority;
    }
    const auto cursor = result.value("nextCursor").toString();
    if (modelPriority_ != preferredModelPriority && !cursor.isEmpty()) {
        if (!deck_codex::safeIdentifier(cursor, 2048) || modelCursors_.size() >= 31
            || modelCursors_.contains(cursor)) {
            fail(tr("Codex returned an invalid model list."));
            return;
        }
        modelCursors_.insert(cursor);
        listModels(cursor);
        return;
    }
    if (model_.isEmpty()) {
        fail(tr("Codex did not list an available model that accepts image references."));
        return;
    }
    phase_ = Phase::StartingThread;
    deadline_.start(startupTimeout);
    QJsonObject params{
        {"ephemeral", true},
        {"model", model_},
        {"cwd", process_.workingDirectory()},
        {"approvalPolicy", "never"},
        {"permissions", profile_},
        {"dynamicTools", QJsonArray{}},
        {"environments", QJsonArray{}},
        {"runtimeWorkspaceRoots", QJsonArray{}},
        {"personality", "none"},
        {"allowProviderModelFallback", false},
        {"baseInstructions",
         "Generate exactly one image with the image generation tool. "
         "Use only the supplied image brief and optional image reference. "
         "Do not inspect local files or use other tools."}
    };
    if (!effort_.isEmpty())
        params.insert("config", QJsonObject{{"model_reasoning_effort", effort_}});
    send(rpc(StartThread, "thread/start", params));
}

bool CodexArtworkController::verifyModelSelection(const QString& model, const QString& effort) {
    if (model != model_) {
        fail(tr("Codex reported a different model for this request."));
        return false;
    }
    if (!effort_.isEmpty() && effort != effort_) {
        fail(tr("Codex reported a different reasoning effort for this request."));
        return false;
    }
    return true;
}

void CodexArtworkController::handleFrame(const QJsonObject& message) {
    const auto method = message.value("method").toString();
    if (message.contains("id")) {
        if (method.isEmpty()) {
            handleResponse(message);
        } else {
            send(
                {{"jsonrpc", "2.0"},
                 {"id", message.value("id")},
                 {"error",
                  QJsonObject{
                      {"code", -32601},
                      {"message", "Deck only supports image generation"}
                  }}}
            );
        }
        return;
    }
    const auto parameters = message.value("params").toObject();
    if (thread_.isEmpty() || parameters.value("threadId").toString() != thread_)
        return;
    if (method == "thread/settings/updated") {
        if (phase_ != Phase::Stopping) {
            const auto settings = parameters.value("threadSettings").toObject();
            verifyModelSelection(
                settings.value("model").toString(),
                settings.value("effort").toString()
            );
        }
        return;
    }
    if (method == "model/rerouted") {
        const auto rerouted = parameters.value("turnId").toString();
        if (phase_ != Phase::Stopping && deck_codex::safeIdentifier(rerouted, 128)
            && (rerouted == turn_ || (turn_.isEmpty() && phase_ == Phase::StartingTurn))
            && parameters.value("toModel").toString() != model_) {
            fail(
                tr("Codex routed this request to a different model. Deck discarded the response.")
            );
        }
        return;
    }
    if (method == "turn/started" && phase_ == Phase::StartingTurn) {
        const auto started = parameters.value("turn").toObject().value("id").toString();
        if (deck_codex::safeIdentifier(started, 128)) {
            turn_ = started;
            phase_ = Phase::Generating;
            deadline_.start(generationTimeout);
            emit changed();
        }
        return;
    }
    if (method == "item/completed" && phase_ == Phase::Generating
        && parameters.value("turnId").toString() == turn_) {
        receiveCandidate(parameters.value("item").toObject());
        return;
    }
    if (method != "turn/completed" || turn_.isEmpty()
        || (phase_ != Phase::Generating && phase_ != Phase::Stopping))
        return;
    const auto turn = parameters.value("turn").toObject();
    if (turn.value("id").toString() != turn_)
        return;
    const auto status = turn.value("status").toString();
    if (phase_ == Phase::Stopping || status == "interrupted") {
        phase_ = status == "interrupted" ? Phase::Cancelled : Phase::Stopped;
        stopServer();
        resetResult();
        emit changed();
    } else if (status != "completed") {
        const auto detail = errorDetail(turn.value("error"));
        fail(detail.isEmpty() ? tr("Codex could not finish this image request.") : detail);
    } else {
        for (const auto& value : turn.value("items").toArray())
            if (!receiveCandidate(value.toObject()))
                return;
        if (!png_.isEmpty()) {
            renderCandidate();
        } else if (!item_.isEmpty()) {
            // Use the reported attachment identity from this completed turn.
            phase_ = Phase::ReadingImage;
            deadline_.start(startupTimeout);
            send(
                rpc(ReadImage,
                    "thread/images/read",
                    {{"threadId", thread_}, {"turnId", turn_}, {"itemId", item_}, {"index", 0}})
            );
            emit changed();
        } else {
            fail(tr("Codex finished without returning an image. Try a more direct image prompt."));
        }
    }
}

bool CodexArtworkController::receiveCandidate(const QJsonObject& item) {
    const auto failure = item.value("failure");
    if (item.value("type") != "imageGeneration" || item.value("status") != "completed"
        || (!failure.isUndefined() && !failure.isNull()))
        return true;
    const auto id = item.value("id").toString();
    if (!item_.isEmpty()) {
        if (id == item_)
            return true;
        fail(tr("Codex returned more than one image. Ask for a single illustration."));
        return false;
    }
    if (!deck_codex::safeIdentifier(id, 128)) {
        fail(tr("Codex returned an empty or oversized image."));
        return false;
    }
    item_ = id;
    if (deck_codex::safeIdentifier(item.value("fileId").toString(), 320))
        return true;
    return saveCandidate(item.value("result").toString());
}

bool CodexArtworkController::saveCandidate(const QString& encoded) {
    if (encoded.isEmpty() || encoded.size() > 4 * ((imageLimit + 2) / 3)) {
        fail(tr("Codex returned an empty or oversized image."));
        return false;
    }
    const auto decoded = decodeImage(encoded);
    const auto path = session_->filePath("codex-" + target_.card + ".png");
    if (imageFormat(decoded, true).isEmpty() || !saveFile(path, decoded)) {
        fail(tr("Codex did not return a readable PNG within Deck’s image limits."));
        return false;
    }
    png_ = path;
    candidateHash_ = QCryptographicHash::hash(decoded, QCryptographicHash::Sha256);
    return true;
}

void CodexArtworkController::renderCandidate() {
    if (!targetCurrent()) {
        fail(tr("The saved draft changed. Generate again from the current card."));
        return;
    }
    const auto request = session_->filePath("preview.json");
    const QJsonObject details{
        {"artifact_id", target_.kit},
        {"draft_digest", target_.digest},
        {"card_id", target_.card},
        {"png", png_}
    };
    if (!saveFile(request, QJsonDocument(details).toJson(QJsonDocument::Compact))) {
        fail(tr("Could not prepare the candidate card preview."));
        return;
    }
    phase_ = Phase::Rendering;
    renderPending_ = true;
    stopServer();
    svg_ = session_->filePath("card-preview.svg");
    preview_.setFuture(
        QtConcurrent::run(
            [cli = cli_, project = target_.path, request, svg = svg_, keepFiles = session_] {
                try {
                    if (!keepFiles->isValid())
                        return Preview{};
                    const auto result = cli.run({"preview-artwork", project, request}, 15000);
                    const auto bytes = result.value("svg").toString().toUtf8();
                    return Preview{
                        !bytes.isEmpty() && saveFile(svg, bytes),
                        result.value("crop_limited").toBool()
                    };
                } catch (const std::exception&) {
                    return Preview{};
                }
            }
        )
    );
    emit changed();
}

void CodexArtworkController::finishPreview() {
    renderPending_ = false;
    if (phase_ == Phase::Stopping) {
        phase_ = Phase::Stopped;
        resetResult();
    } else if (phase_ == Phase::Rendering) {
        if (process_.state() != QProcess::NotRunning)
            return;
        const auto result = preview_.result();
        if (!result.rendered) {
            fail(tr(
                "Could not render this candidate in the saved card. Check the layout and try again."
            ));
            return;
        }
        cropLimited_ = result.cropLimited;
        phase_ = Phase::Ready;
    }
    emit changed();
}

bool CodexArtworkController::apply() {
    if (!canApply())
        return false;
    if (imported_.isEmpty()) {
        const auto bytes = readImage(png_);
        if (bytes.isEmpty()
            || QCryptographicHash::hash(bytes, QCryptographicHash::Sha256) != candidateHash_) {
            error_ = tr("The temporary image changed. Generate a fresh candidate.");
            emit changed();
            return false;
        }
        const auto request = session_->filePath("import.json");
        const QJsonObject details{
            {"name", QFileInfo(png_).completeBaseName()},
            {"path", png_},
            {"target",
             QJsonObject{
                 {"artifact_id", target_.kit},
                 {"draft_digest", target_.digest},
                 {"card_id", target_.card}
             }}
        };
        try {
            if (!saveFile(request, QJsonDocument(details).toJson(QJsonDocument::Compact)))
                throw std::runtime_error("could not prepare raster import");
            const auto result = cli_.run({"import-raster", target_.path, request});
            imported_ = result.value("source").toObject().toVariantMap();
        } catch (const std::exception&) {
            error_ = tr("Could not import the candidate image. You can try again.");
            emit changed();
            return false;
        }
    }
    if (imported_.value("artifact_id").toString().isEmpty()
        || imported_.value("revision_id").toString().isEmpty()
        || !backend_.openProject(QUrl::fromLocalFile(target_.path))) {
        error_ = tr("The candidate was imported. Select it from Images in this project.");
        emit changed();
        return false;
    }
    if (!targetCurrent())
        return false;
    auto composition = cards_.draft().value("composition").toMap();
    auto cards = composition.value("cards").toList();
    for (auto& row : cards) {
        auto card = row.toMap();
        if (card.value("id").toString() != target_.card)
            continue;
        card.insert("artwork", imported_);
        row = card;
        composition.insert("cards", cards);
        if (!cards_.save(composition)) {
            error_ = cards_.error();
            emit changed();
            return false;
        }
        discard();
        return true;
    }
    return false;
}
