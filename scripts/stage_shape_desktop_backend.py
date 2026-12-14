#!/usr/bin/env python3
"""Stage the Deck adaptations of the locked Shape desktop adapter in the build tree."""

import hashlib
import shutil
import sys
from pathlib import Path

source = Path(sys.argv[1])
destination = Path(sys.argv[2])


def stage(name, digest, changes):
    original = (source / name).read_bytes()
    if hashlib.sha256(original).hexdigest() != digest:
        raise SystemExit(f"Recheck the Deck adaptation against the pinned Shape {name}.")
    for before, after in changes:
        if original.count(before) != 1:
            raise SystemExit(f"Could not locate the Deck adaptation point in {name}: {before!r}")
        original = original.replace(before, after)
    (destination / name).write_bytes(original)


destination.mkdir(parents=True, exist_ok=True)
stage("desktop_backend.hpp", "215e27eed34536dfedeac0143462d121ee0ed82af20a47b824db6b75dabe4c7b", [
    (b"    Q_INVOKABLE bool openProject(const QUrl& bundleUrl);", b"""    Q_INVOKABLE bool openProject(const QUrl& bundleUrl);
    bool openProject(
        const QUrl& bundleUrl, std::optional<shape::desktop::ProjectSnapshotWire> catalog
    );"""),
    (b"    void replaceSession(rust::Box<shape::desktop::DesktopSession> session);", b"""    void replaceSession(
        rust::Box<shape::desktop::DesktopSession> session,
        std::optional<shape::desktop::ProjectSnapshotWire> catalog = std::nullopt
    );"""),
    (b"    QString cardKitAction(const QString& request);", b"""    QString cardKitAction(const QString& request);
    void applyCardVersionSnapshot(
        const shape::desktop::ProjectSnapshotWire& snapshot,
        const QString& artifactId,
        const QString& revisionId
    );"""),
])
stage("desktop_backend.cpp", "f00c0b4607c4a7b6cb143eed8547e617273431a45c312f2157366ecfc6b10242", [
    (b"bool DesktopBackend::openProject(const QUrl& bundleUrl) {", b"""bool DesktopBackend::openProject(const QUrl& bundleUrl) {
    return openProject(bundleUrl, std::nullopt);
}

bool DesktopBackend::openProject(
    const QUrl& bundleUrl, std::optional<shape::desktop::ProjectSnapshotWire> catalog
) {"""),
    (b"        replaceSession(shape::desktop::open_desktop_session(to_utf8(bundle.absoluteFilePath())));",
     b"""        const auto path = to_utf8(bundle.absoluteFilePath());
        if (catalog)
            catalog->bundle_path = path;
        replaceSession(shape::desktop::open_desktop_session(path), std::move(catalog));"""),
    (b"void DesktopBackend::replaceSession(rust::Box<shape::desktop::DesktopSession> session) {",
     b"""void DesktopBackend::replaceSession(
    rust::Box<shape::desktop::DesktopSession> session,
    std::optional<shape::desktop::ProjectSnapshotWire> catalog
) {
    if (!catalog)
        catalog.emplace(session->session_snapshot());"""),
    (b"    applySnapshot(session_->session->session_snapshot());\n    applyCandidates(session_->session->session_candidates());",
     b"    applySnapshot(std::move(*catalog));\n    applyCandidates(session_->session->session_candidates());"),
    (b'    if ((action.startsWith("draft_") && action != "draft_list") || action == "accept") {',
     b'''    if (action == "draft_save" || action == "draft_load") {
        // Working configuration edits leave the accepted catalog unchanged.
        applyOperatorDrafts(session_->session->session_operator_drafts());
        emit operatorDraftsChanged();
    } else if ((action.startsWith("draft_") && action != "draft_list") || action == "accept") {'''),
    (b"void DesktopBackend::applyOperatorDrafts(", b"""void DesktopBackend::applyCardVersionSnapshot(
    const shape::desktop::ProjectSnapshotWire& snapshot,
    const QString& artifactId,
    const QString& revisionId
) {
    if (!session_ || from_rust(snapshot.project_id) != project_id_
        || from_rust(snapshot.bundle_path) != bundle_path_)
        throw std::runtime_error("card version belongs to a different project");
    const auto saved = std::find_if(snapshot.artifacts.begin(), snapshot.artifacts.end(), [&](const auto& artifact) {
        return from_rust(artifact.id) == artifactId
            && from_rust(artifact.accepted_revision_id) == revisionId;
    });
    auto current = std::find_if(artifacts_.begin(), artifacts_.end(), [&](const auto& artifact) {
        return artifact.toMap().value("id").toString() == artifactId;
    });
    if (saved == snapshot.artifacts.end() || current == artifacts_.end())
        throw std::runtime_error("saved card version is missing from the project catalog");

    // Merge only the changed kit. Other materials may have changed during the save.
    *current = artifact_projection(*saved);
    graph_edges_.removeIf([&](const auto& edge) {
        return edge.toMap().value("targetArtifactId").toString() == artifactId;
    });
    for (const auto& edge : snapshot.graph_edges) {
        if (from_rust(edge.target_artifact_id) == artifactId)
            graph_edges_.append(graph_edge_projection(edge));
    }
    applyOperatorDrafts(session_->session->session_operator_drafts());
    emit operatorDraftsChanged();
    emit projectChanged();
}

void DesktopBackend::applyOperatorDrafts("""),
])
stage("card_kit_controller.hpp", "025f4bd4786853dcf4b5ce8f859c03c8a663b4b8f89824ee9c0479adffcf00c2", [
    (b"class QSettings;", b"class QSettings;\nclass QFutureWatcherBase;"),
    (b"  public:\n    explicit CardKitController",
     b"    Q_PROPERTY(bool versionSaving READ versionSaving NOTIFY versionSavingChanged)\n"
     b"    Q_PROPERTY(bool reviewing READ reviewing NOTIFY reviewingChanged)\n"
     b"    Q_PROPERTY(quint64 reviewGeneration READ reviewGeneration NOTIFY previewChanged)\n"
     b"  public:\n    explicit CardKitController"),
    (b"    Q_INVOKABLE bool accept();", b"""    Q_INVOKABLE bool accept();
    Q_INVOKABLE bool reviewAsync(const QString& cardId);
    Q_INVOKABLE bool saveVersion(const QString& cardId);
    Q_INVOKABLE bool acceptReviewedVersion(const QString& artifactId, const QString& draftDigest);
    bool versionSaving() const { return version_task_ && !reviewing(); }
    bool reviewing() const { return version_task_ && version_task_kind_ == VersionTask::Review; }
    quint64 reviewGeneration() const { return review_generation_; }"""),
    (b"    void currentAcceptedChanged();",
     b"""    void currentAcceptedChanged();
    void versionSavingChanged();
    void reviewingChanged();
    void reviewFinished(const QString& artifactId, const QString& draftDigest, bool success);
    void reviewedVersionFinished(
        const QString& artifactId, const QString& draftDigest, const QVariantMap& source
    );"""),
    (b"    QJsonObject action(QJsonObject request);", b"""    enum class VersionTask { Review, Save, AcceptReviewed };
    bool startVersionTask(VersionTask task, const QString& cardId);
    QJsonObject action(QJsonObject request);"""),
    (b"    bool accepted_current_ = false;",
     b"""    bool accepted_current_ = false;
    QFutureWatcherBase* version_task_ = nullptr;
    VersionTask version_task_kind_ = VersionTask::Review;
    quint64 review_generation_ = 0;"""),
])
stage("card_kit_controller.cpp", "7fb4e336723cd140fef9dbff4efebe947509132aa69377669ce3eeca31d1cf60", [
    # C++ implementation is in Deck. Keep the Shape controller's destructor out of line.
    (b"CardKitController::~CardKitController() = default;\n", b""),
    (b"void CardKitController::invalidateReview() {",
     b"void CardKitController::invalidateReview() {\n    ++review_generation_;"),
    *[
        (signature + b" {", signature + b" {\n    if (versionSaving())\n        return false;")
        for signature in (
            b"bool CardKitController::beginNew()",
            b"bool CardKitController::load(const QString& artifactId)",
            b"bool CardKitController::save(const QVariantMap& composition)",
        )
    ],
    *[
        (signature + b" {", signature + b" {\n    if (version_task_)\n        return false;")
        for signature in (
            b"bool CardKitController::review(const QString& cardId)",
            b"bool CardKitController::accept()",
        )
    ],
])

# Quoted includes in these translation units must see the same staged backend header.
for name in ("audio_preview_controller.cpp", "material_edit_controller.cpp"):
    shutil.copyfile(source / name, destination / name)
