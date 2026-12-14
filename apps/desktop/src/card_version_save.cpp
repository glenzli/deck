#include "card_kit_controller.hpp"
#include "desktop_backend.hpp"

#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <QtConcurrentRun>
#include <optional>
#include <stdexcept>

namespace {
struct CardVersionResult {
    QJsonObject source;
    QJsonObject preview;
    QString review_digest;
    QString preview_source;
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

std::shared_ptr<CardVersionResult> runVersionTask(
    const QString& bundle,
    const QString& artifactId,
    const QString& draftDigest,
    const QString& cardId,
    QString reviewDigest,
    bool acceptVersion
) {
    auto result = std::make_shared<CardVersionResult>();
    try {
        // A separate session keeps artwork verification and catalog I/O off the GUI thread.
        const auto path = bundle.toUtf8();
        auto session = shape::desktop::open_desktop_session(
            rust::Str(path.constData(), static_cast<size_t>(path.size()))
        );
        const QJsonObject target{{"artifact_id", artifactId}, {"draft_digest", draftDigest}};
        if (reviewDigest.isEmpty()) {
            auto check = target;
            check["action"] = "preview";
            if (!cardId.isEmpty())
                check["card_id"] = cardId;
            const auto reviewed = request(*session, check);
            const auto draft = reviewed["draft"].toObject();
            reviewDigest = reviewed["review_digest"].toString();
            if (reviewDigest.isEmpty() || draft["artifact_id"].toString() != artifactId
                || draft["draft_digest"].toString() != draftDigest)
                throw std::runtime_error("card review target mismatch");
            result->preview = reviewed["preview"].toObject();
            result->preview_source =
                "data:image/svg+xml;base64,"
                + QString::fromLatin1(result->preview["svg"].toString().toUtf8().toBase64());
        }
        result->review_digest = reviewDigest;

        if (acceptVersion) {
            // The existing accept action verifies this digest and all material heads again.
            auto accept = target;
            accept["action"] = "accept";
            accept["review_digest"] = reviewDigest;
            result->source = request(*session, accept)["source"].toObject();
            result->snapshot.emplace(session->session_snapshot());
        }
    } catch (const std::exception& error) {
        result->error = QString::fromUtf8(error.what());
    }
    return result;
}
}

CardKitController::~CardKitController() {
    if (version_task_)
        version_task_->waitForFinished();
}

bool CardKitController::reviewAsync(const QString& cardId) {
    return startVersionTask(VersionTask::Review, cardId);
}

bool CardKitController::saveVersion(const QString& cardId) {
    return !currentAccepted() && startVersionTask(VersionTask::Save, cardId);
}

bool CardKitController::acceptReviewedVersion(const QString& artifactId, const QString& draftDigest) {
    return !currentAccepted() && hasReview() && draft_["artifact_id"].toString() == artifactId
           && draft_["draft_digest"].toString() == draftDigest
           && startVersionTask(VersionTask::AcceptReviewed, {});
}

bool CardKitController::startVersionTask(VersionTask task, const QString& cardId) {
    if (draft_.isEmpty() || version_task_)
        return false;

    const auto project = project_id_;
    const auto bundle = bundle_path_;
    const auto artifactId = draft_["artifact_id"].toString();
    const auto draftDigest = draft_["draft_digest"].toString();
    const auto composition = draft_["composition"].toObject();
    const auto generation = review_generation_;
    const bool useReview = task == VersionTask::AcceptReviewed;
    const auto preview = useReview ? preview_ : QJsonObject{};
    const auto previewSource = useReview ? preview_source_ : QString{};
    auto* watcher = new QFutureWatcher<std::shared_ptr<CardVersionResult>>(this);
    version_task_ = watcher;
    version_task_kind_ = task;
    error_.clear();
    connect(watcher, &QFutureWatcherBase::finished, this, [
        this, watcher, task, project, bundle, artifactId, draftDigest, composition, generation,
        preview, previewSource, useReview
    ] {
        const bool current = project == project_id_ && bundle == bundle_path_
                             && artifactId == draft_["artifact_id"].toString()
                             && draftDigest == draft_["draft_digest"].toString()
                             && generation == review_generation_;
        const auto result = watcher->result();
        if (task == VersionTask::Review) {
            const bool success = current && result->error.isEmpty();
            if (success) {
                preview_ = result->preview;
                preview_source_ = result->preview_source;
                review_digest_ = result->review_digest;
                status_ = QString::fromUtf8(QT_TR_NOOP("Check every card before using this version."));
                emit previewChanged();
            } else if (current) {
                invalidateReview();
                fail(
                    QT_TR_NOOP(
                        "Could not check these cards. Check the text, artwork and current materials, then "
                        "try again."
                    ),
                    std::runtime_error(result->error.toStdString())
                );
            }
            version_task_ = nullptr;
            watcher->deleteLater();
            emit reviewingChanged();
            emit statusChanged();
            emit reviewFinished(artifactId, draftDigest, success);
            return;
        }

        QVariantMap printableSource;
        if (current) {
            const auto revisionId = result->source["revision_id"].toString();
            try {
                if (!result->error.isEmpty())
                    throw std::runtime_error(result->error.toStdString());
                if (result->source["artifact_id"].toString() != artifactId || revisionId.isEmpty()
                    || !result->snapshot)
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

                backend_.applyCardVersionSnapshot(*result->snapshot, artifactId, revisionId);
                invalidateReview();
                setDraft(currentDraft);
                const auto matches = currentDraft["composition"].toObject() == composition
                                     && source_ == result->source;
                if (matches) {
                    preview_ = useReview ? preview : result->preview;
                    preview_source_ = useReview ? previewSource : result->preview_source;
                    printableSource = source_.toVariantMap();
                }
                setAcceptedCurrent(matches);
                emit previewChanged();
                status_ = QString::fromUtf8(QT_TR_NOOP("This card version is now accepted."));
            } catch (const std::exception& error) {
                if (useReview)
                    invalidateReview();
                fail(
                    revisionId.isEmpty()
                        ? QT_TR_NOOP("Could not save this version. Your working draft is still saved.")
                        : QT_TR_NOOP("The version was saved. Reopen this project to refresh it."),
                    error
                );
            }
        }
        version_task_ = nullptr;
        watcher->deleteLater();
        emit versionSavingChanged();
        emit statusChanged();
        if (useReview)
            emit reviewedVersionFinished(artifactId, draftDigest, printableSource);
    });
    watcher->setFuture(QtConcurrent::run(
        runVersionTask, bundle, artifactId, draftDigest, cardId, useReview ? review_digest_ : QString{},
        task != VersionTask::Review
    ));
    if (task == VersionTask::Review)
        emit reviewingChanged();
    else
        emit versionSavingChanged();
    emit statusChanged();
    return true;
}
