#include "card_kit_controller.hpp"
#include "desktop_backend.hpp"
#include <QClipboard>
#include <QDebug>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <stdexcept>

CardKitController::CardKitController(DesktopBackend& backend, QObject* parent)
    : QObject(parent), backend_(backend), project_id_(backend.projectId()),
      bundle_path_(backend.bundlePath()) {
    connect(&backend_, &DesktopBackend::projectChanged, this, [this] {
        if (project_id_ == backend_.projectId() && bundle_path_ == backend_.bundlePath())
            return;
        project_id_ = backend_.projectId();
        bundle_path_ = backend_.bundlePath();
        clear();
    });
}
void CardKitController::setAcceptedCurrent(bool value) {
    if (accepted_current_ == value)
        return;
    accepted_current_ = value;
    emit currentAcceptedChanged();
}
void CardKitController::clear() {
    draft_ = {};
    source_ = {};
    drafts_.clear();
    setAcceptedCurrent(false);
    error_.clear();
    status_.clear();
    invalidateDraft();
    emit documentChanged();
    emit draftsChanged();
    emit statusChanged();
}
QJsonObject CardKitController::action(QJsonObject request) {
    QJsonParseError parse_error;
    const auto text = backend_.cardKitAction(
        QString::fromUtf8(QJsonDocument(request).toJson(QJsonDocument::Compact))
    );
    const auto result = QJsonDocument::fromJson(text.toUtf8(), &parse_error);
    if (parse_error.error != QJsonParseError::NoError || !result.isObject())
        throw std::runtime_error("invalid card kit response");
    return result.object();
}
bool CardKitController::fail(const char* message, const std::exception& error) {
    qWarning().noquote() << "card kit:" << error.what();
    error_ = QString::fromUtf8(message);
    status_.clear();
    emit statusChanged();
    return false;
}
void CardKitController::invalidateReview() {
    ++review_generation_;
    review_digest_.clear();
    preview_source_.clear();
    preview_ = {};
    emit previewChanged();
}
void CardKitController::invalidateDraft() {
    ++draft_generation_;
    invalidateReview();
    emit draftGenerationChanged();
}
void CardKitController::setDraft(const QJsonObject& value) {
    if (value["artifact_id"].toString().isEmpty() || value["draft_digest"].toString().isEmpty()
        || !value["composition"].isObject())
        throw std::runtime_error("incomplete card kit draft");
    const bool changed = draft_["artifact_id"] != value["artifact_id"]
                         || draft_["draft_digest"] != value["draft_digest"]
                         || draft_["expected_head"] != value["expected_head"];
    draft_ = value;
    error_.clear();
    status_.clear();
    updateSource();
    for (auto& saved : drafts_) {
        if (saved.toMap().value("artifact_id").toString() == draft_["artifact_id"].toString()) {
            saved = draft_.toVariantMap();
            emit draftsChanged();
            break;
        }
    }
    if (changed) {
        ++draft_generation_;
        emit draftGenerationChanged();
    }
    emit documentChanged();
    emit statusChanged();
}
void CardKitController::updateSource() {
    source_ = {};
    for (const auto& value : backend_.artifacts()) {
        const auto item = value.toMap();
        if (item.value("id").toString() == draft_["artifact_id"].toString()
            && item.value("hasAcceptedRevision").toBool()) {
            source_ = {
                {"artifact_id", item.value("id").toString()},
                {"revision_id", item.value("acceptedRevisionId").toString()}
            };
            break;
        }
    }
}
bool CardKitController::refresh() {
    try {
        drafts_ = action({{"action", "draft_list"}})["drafts"].toArray().toVariantList();
        emit draftsChanged();
        return true;
    } catch (const std::exception& e) {
        return fail(
            QT_TR_NOOP("Could not load saved card drafts. Your current work is still here."),
            e
        );
    }
}
bool CardKitController::beginNew() {
    if (versionSaving())
        return false;
    try {
        const QJsonObject card{
            {"id", "card-1"},
            {"title", ""},
            {"card_type", ""},
            {"cost", ""},
            {"rules", ""},
            {"stats", ""},
            {"flavor", ""},
            {"art_prompt", ""},
            {"quantity", 1},
            {"artwork", QJsonValue::Null},
            {"text_material", QJsonValue::Null}
        };
        const QJsonObject composition{
            {"name", tr("New cards")},
            {"brief", ""},
            {"style", ""},
            {"canvas_width", 750},
            {"canvas_height", 1050},
            {"layout", QJsonObject{{"mode", "auto"}}},
            {"cards", QJsonArray{card}}
        };
        auto result = action({{"action", "draft_new"}, {"composition", composition}});
        invalidateReview();
        setAcceptedCurrent(false);
        setDraft(result["draft"].toObject());
        refresh();
        return true;
    } catch (const std::exception& e) {
        return fail(
            QT_TR_NOOP("Could not create a card draft. Check that this project is writable."),
            e
        );
    }
}
bool CardKitController::load(const QString& artifactId) {
    if (versionSaving())
        return false;
    try {
        auto result = action({{"action", "draft_load"}, {"artifact_id", artifactId}});
        invalidateReview();
        setAcceptedCurrent(false);
        setDraft(result["draft"].toObject());
        if (!source_.isEmpty()) {
            const auto accepted = action({{"action", "read"}, {"source", source_}});
            setAcceptedCurrent(
                accepted["composition"].toObject() == draft_["composition"].toObject()
            );
            if (accepted_current_) {
                preview_ = accepted["preview"].toObject();
                preview_source_ =
                    "data:image/svg+xml;base64,"
                    + QString::fromLatin1(preview_["svg"].toString().toUtf8().toBase64());
                emit previewChanged();
            }
        }
        return true;
    } catch (const std::exception& e) {
        return fail(
            QT_TR_NOOP("Could not open these cards. The saved version has not changed."),
            e
        );
    }
}
bool CardKitController::save(const QVariantMap& composition) {
    if (versionSaving())
        return false;
    if (draft_.isEmpty())
        return false;
    try {
        const auto value = QJsonObject::fromVariantMap(composition);
        if (value == draft_["composition"].toObject())
            return true;
        auto result = action(
            {{"action", "draft_save"},
             {"artifact_id", draft_["artifact_id"]},
             {"draft_digest", draft_["draft_digest"]},
             {"composition", value}}
        );
        invalidateReview();
        setAcceptedCurrent(false);
        setDraft(result["draft"].toObject());
        status_ = QString::fromUtf8(QT_TR_NOOP("Draft saved in this project."));
        emit statusChanged();
        return true;
    } catch (const std::exception& e) {
        return fail(
            QT_TR_NOOP(
                "Could not save this draft. Keep this window open and copy your text before "
                "reopening the project."
            ),
            e
        );
    }
}
QVariantMap CardKitController::frameGeometry() {
    try {
        return action({{"action", "frame_geometry"}, {"artifact_id", draft_["artifact_id"]},
                       {"draft_digest", draft_["draft_digest"]}}).toVariantMap();
    } catch (const std::exception& error) {
        fail(QT_TR_NOOP("Could not read the shared frame."), error);
        return {};
    }
}

QVariantMap CardKitController::frameSource(int offset) {
    if (offset < 0)
        return {};
    try {
        return action({{"action", "frame_source"}, {"artifact_id", draft_["artifact_id"]},
                       {"draft_digest", draft_["draft_digest"]}, {"offset", offset}}).toVariantMap();
    } catch (const std::exception& error) {
        fail(QT_TR_NOOP("Could not read the shared frame."), error);
        return {};
    }
}

bool CardKitController::validateDraft(const QVariantMap& composition) {
    try {
        return action({{"action", "draft_validate"}, {"artifact_id", draft_["artifact_id"]},
                       {"draft_digest", draft_["draft_digest"]},
                       {"composition", QJsonObject::fromVariantMap(composition)}})["valid"].toBool();
    } catch (const std::exception& error) {
        return fail(QT_TR_NOOP("This proposal is incompatible with the current card set."), error);
    }
}

QVariantMap CardKitController::previewFrame(const QString& cardId, const QVariantList& patches) {
    try {
        auto result = action({{"action", "frame_preview"}, {"artifact_id", draft_["artifact_id"]},
                              {"draft_digest", draft_["draft_digest"]}, {"card_id", cardId},
                              {"patches", QJsonArray::fromVariantList(patches)}});
        result["image"] = "data:image/svg+xml;base64,"
                          + QString::fromLatin1(result.take("svg").toString().toUtf8().toBase64());
        return result.toVariantMap();
    } catch (const std::exception& error) {
        fail(QT_TR_NOOP("Could not preview this shared frame change."), error);
        return {};
    }
}

bool CardKitController::applyFrame(const QString& digest, const QString& previewDigest,
                                   const QVariantList& patches) {
    if (version_task_ || draft_["draft_digest"].toString() != digest)
        return false;
    try {
        const auto result = action({{"action", "frame_apply"}, {"artifact_id", draft_["artifact_id"]},
                                    {"draft_digest", digest}, {"preview_digest", previewDigest},
                                    {"patches", QJsonArray::fromVariantList(patches)}});
        invalidateReview();
        setAcceptedCurrent(false);
        setDraft(result["draft"].toObject());
        return true;
    } catch (const std::exception& error) {
        return fail(QT_TR_NOOP("Could not apply this shared frame change."), error);
    }
}

bool CardKitController::review(const QString& cardId) {
    if (version_task_)
        return false;
    if (draft_.isEmpty())
        return false;
    try {
        auto result = action(
            {{"action", "preview"},
             {"artifact_id", draft_["artifact_id"]},
             {"draft_digest", draft_["draft_digest"]},
             {"card_id", cardId}}
        );
        preview_ = result["preview"].toObject();
        review_digest_ = result["review_digest"].toString();
        preview_source_ = "data:image/svg+xml;base64,"
                          + QString::fromLatin1(preview_["svg"].toString().toUtf8().toBase64());
        error_.clear();
        status_ = QString::fromUtf8(QT_TR_NOOP("Check every card before using this version."));
        emit previewChanged();
        emit statusChanged();
        return !review_digest_.isEmpty();
    } catch (const std::exception& e) {
        invalidateReview();
        return fail(
            QT_TR_NOOP(
                "Could not check these cards. Check the text, artwork and current materials, then "
                "try again."
            ),
            e
        );
    }
}
bool CardKitController::accept() {
    if (version_task_)
        return false;
    if (!hasReview())
        return false;
    try {
        const auto result = action(
            {{"action", "accept"},
             {"artifact_id", draft_["artifact_id"]},
             {"draft_digest", draft_["draft_digest"]},
             {"review_digest", review_digest_}}
        );
        setDraft(result["draft"].toObject());
        source_ = result["source"].toObject();
        setAcceptedCurrent(true);
        review_digest_.clear();
        status_ = QString::fromUtf8(QT_TR_NOOP("This card version is now accepted."));
        emit documentChanged();
        emit previewChanged();
        emit statusChanged();
        refresh();
        return true;
    } catch (const std::exception& e) {
        invalidateReview();
        setAcceptedCurrent(false);
        return fail(
            QT_TR_NOOP(
                "The cards or a material changed. Reopen the draft and check again before using "
                "this version."
            ),
            e
        );
    }
}
bool CardKitController::showCard(const QString& cardId) {
    if (!accepted_current_ || source_.isEmpty())
        return review(cardId);
    try {
        preview_ = action({{"action", "read"}, {"source", source_}, {"card_id", cardId}})["preview"]
                       .toObject();
        preview_source_ = "data:image/svg+xml;base64,"
                          + QString::fromLatin1(preview_["svg"].toString().toUtf8().toBase64());
        emit previewChanged();
        return preview_["selected_card_id"].toString() == cardId;
    } catch (const std::exception& e) {
        invalidateReview();
        return fail(
            QT_TR_NOOP("Could not open these cards. The saved version has not changed."),
            e
        );
    }
}
bool CardKitController::canExport() const {
    return accepted_current_ && !source_.isEmpty() && preview_["ready_to_export"].toBool();
}
bool CardKitController::exportFiles(const QUrl& destination) {
    if (!canExport() || !destination.isLocalFile())
        return false;
    try {
        action(
            {{"action", "export"}, {"source", source_}, {"destination", destination.toLocalFile()}}
        );
        error_.clear();
        status_ = QString::fromUtf8(QT_TR_NOOP("Exported accepted card files for inspection."));
        emit statusChanged();
        return true;
    } catch (const std::exception& e) {
        return fail(QT_TR_NOOP("Could not export the cards. Choose a new writable ZIP file."), e);
    }
}

void CardKitController::copyDraft(const QVariantMap& composition) {
    QGuiApplication::clipboard()->setText(
        QString::fromUtf8(
            QJsonDocument(QJsonObject::fromVariantMap(composition)).toJson(QJsonDocument::Indented)
        )
    );
    status_ = QString::fromUtf8(QT_TR_NOOP("Copied the complete card draft."));
    emit statusChanged();
}
