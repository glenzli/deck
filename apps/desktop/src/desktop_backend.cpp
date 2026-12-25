#include "desktop_backend.hpp"

#include <QDebug>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVariantMap>
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace {
QString fromRust(const rust::String& value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

QVariantMap artifactProjection(const deck::desktop::ArtifactSummaryWire& artifact) {
    const auto revision = fromRust(artifact.accepted_revision_id);
    return {
        {"id", fromRust(artifact.id)},
        {"name", fromRust(artifact.name)},
        {"kindKey", fromRust(artifact.kind_key)},
        {"hasAcceptedRevision", !revision.isEmpty()},
        {"acceptedRevisionId", revision},
    };
}
} // namespace

DesktopBackend::DesktopBackend(QObject* parent) : QObject(parent) {}

bool DesktopBackend::openProject(
    const QUrl& url,
    std::optional<deck::desktop::ProjectSnapshotWire> catalog
) {
    const QFileInfo folder(url.toLocalFile());
    if (!url.isLocalFile() || !folder.isDir()
        || folder.suffix().compare("deck", Qt::CaseInsensitive) != 0) {
        setLastError(tr("Choose a local .deck project folder."));
        return false;
    }
    try {
        const auto path = folder.canonicalFilePath().toStdString();
        auto session = deck::desktop::open_desktop_session(path);
        if (catalog)
            catalog->bundle_path = path;
        else
            catalog.emplace(session->session_snapshot());
        applySnapshot(*catalog);
        session_ = std::move(session);
        setLastError({});
        emit projectChanged();
        return true;
    } catch (const std::exception& error) {
        qWarning().noquote() << "Could not open Deck project:" << error.what();
        setLastError(tr("Could not open this Deck project."));
        return false;
    }
}

void DesktopBackend::closeProject() {
    if (!session_)
        return;
    session_.reset();
    artifacts_.clear();
    project_id_.clear();
    project_name_.clear();
    bundle_path_.clear();
    setLastError({});
    emit projectChanged();
}

bool DesktopBackend::importRaster(const QUrl& url) {
    if (!session_ || !url.isLocalFile()) {
        setLastError(tr("Choose a local PNG or JPEG image."));
        return false;
    }
    const auto path = url.toLocalFile();
    const auto name = QFileInfo(path).completeBaseName().trimmed();
    if (name.isEmpty()) {
        setLastError(tr("The image needs a usable file name."));
        return false;
    }
    try {
        applySnapshot((*session_)->session_import_raster(path.toStdString(), name.toStdString()));
        setLastError({});
        emit projectChanged();
        return true;
    } catch (const std::exception& error) {
        qWarning().noquote() << "Could not import Deck artwork:" << error.what();
        setLastError(
            tr("Could not import this image. Use an 8-bit PNG or JPEG within the local size limit.")
        );
        return false;
    }
}

QString DesktopBackend::cardKitAction(const QString& request) {
    if (!session_)
        throw std::runtime_error("no project");
    const auto json = request.toUtf8();
    const auto result = (*session_)->session_card_kit_action_json(
        rust::Str(json.constData(), static_cast<size_t>(json.size()))
    );
    const auto action = QJsonDocument::fromJson(json).object()["action"].toString();
    if (action == "draft_new" || action == "draft_discard" || action == "accept"
        || action == "frame_apply") {
        applySnapshot((*session_)->session_snapshot());
        emit projectChanged();
    }
    return fromRust(result);
}

void DesktopBackend::applySnapshot(const deck::desktop::ProjectSnapshotWire& snapshot) {
    QVariantList artifacts;
    artifacts.reserve(static_cast<qsizetype>(snapshot.artifacts.size()));
    for (const auto& artifact : snapshot.artifacts)
        artifacts.append(artifactProjection(artifact));
    artifacts_ = std::move(artifacts);
    project_id_ = fromRust(snapshot.project_id);
    project_name_ = fromRust(snapshot.project_name);
    bundle_path_ = fromRust(snapshot.bundle_path);
}

void DesktopBackend::applyCardVersionSnapshot(
    const deck::desktop::ProjectSnapshotWire& snapshot,
    const QString& artifactId,
    const QString& revisionId
) {
    if (!session_ || fromRust(snapshot.project_id) != project_id_
        || fromRust(snapshot.bundle_path) != bundle_path_)
        throw std::runtime_error("card version belongs to a different project");
    const auto saved = std::find_if(
        snapshot.artifacts.begin(),
        snapshot.artifacts.end(),
        [&](const auto& artifact) {
            return fromRust(artifact.id) == artifactId
                   && fromRust(artifact.accepted_revision_id) == revisionId;
        }
    );
    const auto current =
        std::find_if(artifacts_.begin(), artifacts_.end(), [&](const auto& artifact) {
            return artifact.toMap().value("id").toString() == artifactId;
        });
    if (saved == snapshot.artifacts.end() || current == artifacts_.end())
        throw std::runtime_error("saved card version is missing from the project catalog");

    // Merge only this kit. Other material pins may have changed during the review.
    *current = artifactProjection(*saved);
    emit projectChanged();
}

void DesktopBackend::setLastError(const QString& message) {
    if (last_error_ == message)
        return;
    last_error_ = message;
    emit lastErrorChanged();
}
