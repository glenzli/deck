#include "card_kit_controller.hpp"
#include "desktop_backend.hpp"

#include <QDebug>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <QtConcurrentRun>
#include <stdexcept>

namespace {
struct SavedCardVersion {
    QJsonObject source;
    QJsonObject preview;
    QString previewSource;
    QString error;
    std::optional<shape::desktop::ProjectSnapshotWire> snapshot;
};

QJsonObject request(shape::desktop::DesktopSession& session, const QJsonObject& action) {
    const auto json = QJsonDocument(action).toJson(QJsonDocument::Compact);
    const auto response = session.session_card_kit_action_json(
        rust::Str(json.constData(), static_cast<size_t>(json.size()))
    );
    const auto object = QJsonDocument::fromJson(
        QByteArray::fromRawData(response.data(), static_cast<qsizetype>(response.size()))
    );
    if (!object.isObject())
        throw std::runtime_error("invalid card version response");
    return object.object();
}

std::shared_ptr<SavedCardVersion> saveCardVersion(
    const QString& bundle,
    const QString& artifactId,
    const QString& draftDigest,
    const QString& cardId
) {
    auto saved = std::make_shared<SavedCardVersion>();
    try {
        // A separate session keeps artwork verification and catalog I/O off the GUI thread.
        const auto path = bundle.toUtf8();
        auto session = shape::desktop::open_desktop_session(
            rust::Str(path.constData(), static_cast<size_t>(path.size()))
        );
        const QJsonObject target{{"artifact_id", artifactId}, {"draft_digest", draftDigest}};
        auto check = target;
        check["action"] = "preview";
        if (!cardId.isEmpty())
            check["card_id"] = cardId;
        const auto reviewed = request(*session, check);
        const auto digest = reviewed["review_digest"].toString();
        if (digest.isEmpty())
            throw std::runtime_error("missing card review digest");

        auto accept = target;
        accept["action"] = "accept";
        accept["review_digest"] = digest;
        saved->source = request(*session, accept)["source"].toObject();
        saved->preview = reviewed["preview"].toObject();
        saved->previewSource =
            "data:image/svg+xml;base64,"
            + QString::fromLatin1(saved->preview["svg"].toString().toUtf8().toBase64());
        saved->snapshot.emplace(session->session_snapshot());
    } catch (const std::exception& error) {
        saved->error = QString::fromUtf8(error.what());
    }
    return saved;
}
}

CardKitController::~CardKitController() {
    if (version_save_)
        version_save_->waitForFinished();
}

bool CardKitController::saveVersion(const QString& cardId) {
    if (draft_.isEmpty() || currentAccepted() || versionSaving())
        return false;

    const auto project = project_id_;
    const auto bundle = bundle_path_;
    const auto artifactId = draft_["artifact_id"].toString();
    const auto draftDigest = draft_["draft_digest"].toString();
    const auto composition = draft_["composition"].toObject();
    auto* watcher = new QFutureWatcher<std::shared_ptr<SavedCardVersion>>(this);
    version_save_ = watcher;
    error_.clear();
    emit versionSavingChanged();
    emit statusChanged();
    connect(watcher, &QFutureWatcherBase::finished, this, [
        this, watcher, project, bundle, artifactId, draftDigest, composition
    ] {
        if (project == project_id_ && bundle == bundle_path_
            && artifactId == draft_["artifact_id"].toString()
            && draftDigest == draft_["draft_digest"].toString()) {
            const auto saved = watcher->result();
            const auto revisionId = saved->source["revision_id"].toString();
            try {
                if (!saved->error.isEmpty())
                    throw std::runtime_error(saved->error.toStdString());
                if (revisionId.isEmpty() || !saved->snapshot)
                    throw std::runtime_error("incomplete card version response");

                // Refresh the live operator drafts and honor any newer draft from another writer.
                const auto drafts = action({{"action", "draft_list"}})["drafts"].toArray();
                QJsonObject currentDraft;
                for (const auto& value : drafts) {
                    const auto draft = value.toObject();
                    if (draft["artifact_id"].toString() == artifactId) {
                        currentDraft = draft;
                        break;
                    }
                }
                if (currentDraft["expected_head"].toString() != revisionId)
                    throw std::runtime_error("the accepted card version changed during refresh");

                backend_.applyCardVersionSnapshot(*saved->snapshot, artifactId, revisionId);
                invalidateReview();
                setDraft(currentDraft);
                const auto matches = currentDraft["composition"].toObject() == composition;
                if (matches) {
                    preview_ = saved->preview;
                    preview_source_ = saved->previewSource;
                }
                setAcceptedCurrent(matches);
                emit previewChanged();
                status_ = QString::fromUtf8(QT_TR_NOOP("This card version is now accepted."));
            } catch (const std::exception& error) {
                fail(
                    revisionId.isEmpty()
                        ? QT_TR_NOOP("Could not save this version. Your working draft is still saved.")
                        : QT_TR_NOOP("The version was saved. Reopen this project to refresh it."),
                    error
                );
            }
        }
        version_save_ = nullptr;
        watcher->deleteLater();
        emit versionSavingChanged();
        emit statusChanged();
    });
    watcher->setFuture(QtConcurrent::run(saveCardVersion, bundle, artifactId, draftDigest, cardId));
    return true;
}
