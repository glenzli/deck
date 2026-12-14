#include "deck_document_controller.hpp"
#include "desktop_backend.hpp"
#include <QClipboard>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtConcurrentRun>
#include <stdexcept>

namespace {
struct TemplateImport {
    QString project;
    QString kit;
    QString error;
};

shape::desktop::ProjectSnapshotWire inspectedCatalog(const QJsonObject& inspection) {
    const auto project = inspection["project"].toObject();
    const auto artifacts = inspection["artifacts"];
    if (project["id"].toString().isEmpty() || !artifacts.isArray())
        throw std::runtime_error("incomplete project catalog");

    // The editor needs stable material identities and pins at open. Detailed history is loaded
    // by the native session when an operation actually uses it.
    shape::desktop::ProjectSnapshotWire catalog{};
    catalog.project_id = project["id"].toString().toStdString();
    catalog.project_name = project["name"].toString().toStdString();
    catalog.schema_revision = project["schema_revision"].toString().toStdString();
    const auto entries = artifacts.toArray();
    catalog.artifacts.reserve(static_cast<size_t>(entries.size()));
    for (const auto& value : entries) {
        const auto artifact = value.toObject();
        const auto revision = artifact["accepted_revision"].toString();
        shape::desktop::ArtifactSummaryWire summary{};
        summary.id = artifact["id"].toString().toStdString();
        summary.name = artifact["name"].toString().toStdString();
        summary.kind_key = artifact["kind"].toString().toStdString();
        summary.has_accepted_revision = !revision.isEmpty();
        summary.accepted_revision_id = revision.toStdString();
        summary.has_content = summary.has_accepted_revision;
        catalog.artifacts.push_back(std::move(summary));
    }
    return catalog;
}
} // namespace

struct DeckDocumentController::ProjectInspection {
    QUrl requestedPath;
    QUrl canonicalPath;
    QJsonObject report;
    QString error;
};

struct DeckDocumentController::ProjectOpen : QFutureWatcher<ProjectInspection> {
    using QFutureWatcher<ProjectInspection>::QFutureWatcher;
    QString originPath;
    QString originId;
    QString expectedProjectId;
    bool originChanged = false;
    bool cancelled = false;
};

DeckDocumentController::DeckDocumentController(
    DesktopBackend& backend,
    const DeckCliClient& cli,
    const QString& settingsPath,
    QObject* parent
)
    : QObject(parent), backend_(backend), cli_(cli), settings_(settingsPath, QSettings::IniFormat) {
    connect(&backend_, &DesktopBackend::projectChanged, this, [this] {
        if (project_open_
            && (project_open_->originPath != backend_.bundlePath()
                || project_open_->originId != backend_.projectId()))
            project_open_->originChanged = true;
    });
}
bool DeckDocumentController::fail(const QString& message, const std::exception& error) {
    qWarning().noquote() << "Deck document:" << error.what();
    error_ = message;
    emit statusChanged();
    return false;
}
QStringList DeckDocumentController::recentProjects() const {
    return settings_.value("deck/recent_projects").toStringList();
}
void DeckDocumentController::removeRecentProject(const QString& path) {
    auto projects = recentProjects();
    if (!projects.removeAll(path))
        return;
    settings_.setValue("deck/recent_projects", projects);
    settings_.sync();
    if (failed_project_path_ == path)
        clearError();
    emit recentProjectsChanged();
}
QUrl DeckDocumentController::defaultProjectFolder() const {
    const auto home = QDir::home();
    return QUrl::fromLocalFile(home.exists("Deck") && QFileInfo(home.filePath("Deck")).isDir()
        ? home.filePath("Deck") : home.absolutePath());
}
QString DeckDocumentController::displayPath(const QUrl& path) const {
    return QDir::toNativeSeparators(path.toLocalFile());
}
void DeckDocumentController::remember() {
    auto projects = recentProjects();
    projects.removeAll(backend_.bundlePath());
    projects.prepend(backend_.bundlePath());
    while (projects.size() > 12)
        projects.removeLast();
    settings_.setValue("deck/recent_projects", projects);
    emit recentProjectsChanged();
}
QString DeckDocumentController::newProjectPath(const QUrl& parent, const QString& name) {
    const auto label = name.trimmed();
    if (!parent.isLocalFile() || !QFileInfo(parent.toLocalFile()).isDir() || label.isEmpty()
        || label.contains('/') || label.contains('\\') || label == "." || label == "..") {
        error_ = QString::fromUtf8(QT_TR_NOOP("Choose a local folder and enter a project name."));
        emit statusChanged();
        return {};
    }
    const auto path = QDir(parent.toLocalFile()).filePath(label + ".deck");
    if (QFileInfo::exists(path)) {
        error_ = QString::fromUtf8(
            QT_TR_NOOP("A project with this name already exists. Choose another name.")
        );
        emit statusChanged();
        return {};
    }
    return path;
}
bool DeckDocumentController::createProject(const QUrl& parent, const QString& name) {
    if (importing_template_ || openingProject())
        return false;
    clearError();
    const auto path = newProjectPath(parent, name);
    if (path.isEmpty())
        return false;
    try {
        // An empty card project has no audio graphs to initialize. Existing projects use the strict
        // guard below.
        auto created = shape::desktop::create_desktop_project(
            path.toStdString(),
            name.trimmed().toStdString()
        );
        Q_UNUSED(created);
        if (!backend_.openProject(QUrl::fromLocalFile(path)))
            throw std::runtime_error("new project could not be opened");
        error_.clear();
        remember();
        emit statusChanged();
        return true;
    } catch (const std::exception& error) {
        return fail(
            QString::fromUtf8(QT_TR_NOOP(
                "Could not create this Deck project. Choose another folder and try again."
            )),
            error
        );
    }
}
bool DeckDocumentController::importTemplate(
    const QUrl& source,
    const QUrl& parent,
    const QString& name
) {
    if (importing_template_ || openingProject())
        return false;
    clearError();
    if (!source.isLocalFile())
        return false;
    const auto path = newProjectPath(parent, name);
    if (path.isEmpty())
        return false;
    importing_template_ = true;
    emit statusChanged();
    const auto origin = backend_.projectId();
    auto* watcher = new QFutureWatcher<TemplateImport>(this);
    connect(watcher, &QFutureWatcher<TemplateImport>::finished, this, [this, watcher, origin] {
        const auto result = watcher->result();
        watcher->deleteLater();
        importing_template_ = false;
        if (!result.error.isEmpty()) {
            error_ = QString::fromUtf8(QT_TR_NOOP("Could not import the template project."));
            template_error_detail_ = result.error;
            emit statusChanged();
        } else if (origin != backend_.projectId()) {
            error_ = QString::fromUtf8(
                QT_TR_NOOP("The template project was saved. Open it from its folder.")
            );
            template_error_detail_ = result.project;
            emit statusChanged();
        } else if (openProject(QUrl::fromLocalFile(result.project))) {
            emit templateImported(result.kit);
        }
    });
    watcher->setFuture(QtConcurrent::run([cli = cli_, path, source, name] {
        try {
            const auto result = cli.run(
                {"import-template", path, source.toLocalFile(), "--name", name.trimmed()},
                120000
            );
            const auto imported = result["project"].toString();
            const auto kit = result["draft"].toObject()["artifact_id"].toString();
            if (imported.isEmpty() || kit.isEmpty())
                throw std::runtime_error("import did not name its saved project and draft");
            return TemplateImport{imported, kit, {}};
        } catch (const std::exception& error) {
            return TemplateImport{{}, {}, QString::fromUtf8(error.what())};
        }
    }));
    return true;
}
bool DeckDocumentController::replaceTemplate(
    const QUrl& source,
    const QString& kit,
    const QString& digest
) {
    return templateDraftCommand(
        "replace-template",
        source,
        kit,
        digest,
        "template",
        QT_TR_NOOP("Could not replace the shared SVG frame.")
    );
}
bool DeckDocumentController::exportTemplate(
    const QUrl& destination,
    const QString& kit,
    const QString& digest
) {
    return templateDraftCommand(
        "export-template",
        destination,
        kit,
        digest,
        "destination",
        QT_TR_NOOP("Could not export the template sources.")
    );
}
bool DeckDocumentController::templateDraftCommand(
    const QString& command,
    const QUrl& file,
    const QString& kit,
    const QString& digest,
    const char* fileKey,
    const char* failure
) {
    if (!backend_.projectOpen() || importing_template_ || !file.isLocalFile() || kit.isEmpty()
        || digest.isEmpty())
        return false;
    clearError();
    try {
        QTemporaryDir temporary;
        if (!temporary.isValid())
            throw std::runtime_error("temporary request directory unavailable");
        const auto request = temporary.filePath("request.json");
        cli_.publishJson(
            request,
            {{"artifact_id", kit}, {"draft_digest", digest}, {fileKey, file.toLocalFile()}}
        );
        cli_.run({command, backend_.bundlePath(), request});
        return true;
    } catch (const std::exception& error) {
        template_error_detail_ = QString::fromUtf8(error.what());
        return fail(QString::fromUtf8(failure), error);
    }
}
DeckDocumentController::ProjectInspection
DeckDocumentController::inspectProject(const DeckCliClient& cli, const QUrl& path) {
    ProjectInspection inspection;
    inspection.requestedPath = path;
    try {
        if (!path.isLocalFile())
            throw std::runtime_error("local project required");
        const auto canonical = QFileInfo(path.toLocalFile()).canonicalFilePath();
        if (canonical.isEmpty())
            throw std::runtime_error("project folder unavailable");
        inspection.canonicalPath = QUrl::fromLocalFile(canonical);
        inspection.report = cli.run({"status", canonical});
    } catch (const std::exception& error) {
        inspection.error = QString::fromUtf8(error.what());
    }
    return inspection;
}
bool DeckDocumentController::openInspectedProject(
    const ProjectInspection& inspection,
    const QString& expectedProjectId
) {
    failed_project_path_ = inspection.requestedPath.toLocalFile();
    try {
        if (!inspection.error.isEmpty())
            throw std::runtime_error(inspection.error.toStdString());
        if (!expectedProjectId.isEmpty()
            && inspection.report["project"].toObject()["id"].toString() != expectedProjectId) {
            error_ = QString::fromUtf8(QT_TR_NOOP(
                "The Shape task belongs to a different project. Find the original project to open "
                "its card."
            ));
            emit statusChanged();
            return false;
        }
        const auto guard = inspection.report["open_guard"].toObject();
        if (!guard["allowed"].toBool()) {
            error_ = QString::fromUtf8(QT_TR_NOOP(
                "This project contains other Shape workflows. Open it in Shape and choose "
                "Continue in Deck to copy the selected cards into a Deck project."
            ));
            emit statusChanged();
            return false;
        }
        if (!backend_.openProject(inspection.canonicalPath, inspectedCatalog(inspection.report)))
            throw std::runtime_error("project session failed");
        error_.clear();
        failed_project_path_.clear();
        remember();
        emit statusChanged();
        return true;
    } catch (const std::exception& error) {
        return fail(
            QString::fromUtf8(
                QT_TR_NOOP("Could not open this Deck project. Check the folder and try again.")
            ),
            error
        );
    }
}
bool DeckDocumentController::openProject(const QUrl& path) {
    if (importing_template_ || openingProject())
        return false;
    clearError();
    return openInspectedProject(inspectProject(cli_, path), {});
}
bool DeckDocumentController::openingProject() const {
    return project_open_ && !project_open_->cancelled;
}
bool DeckDocumentController::checkOpenProject(const QUrl& path, const QString& expectedProjectId) {
    if (importing_template_ || openingProject())
        return false;
    if (project_open_) {
        error_ = QString::fromUtf8(
            QT_TR_NOOP("The previous project check is finishing. Try again in a moment.")
        );
        emit statusChanged();
        return false;
    }
    auto* pending = new ProjectOpen(this);
    pending->originPath = backend_.bundlePath();
    pending->originId = backend_.projectId();
    pending->expectedProjectId = expectedProjectId;
    project_open_ = pending;
    error_.clear();
    failed_project_path_.clear();
    template_error_detail_.clear();
    connect(pending, &QFutureWatcherBase::finished, this, [this, pending] {
        if (project_open_ != pending)
            return;
        if (pending->cancelled)
            releaseProjectOpen();
        else
            emit projectInspectionReady();
    });
    pending->setFuture(QtConcurrent::run([cli = cli_, path] { return inspectProject(cli, path); }));
    emit statusChanged();
    return true;
}
bool DeckDocumentController::finishOpenProject() {
    auto* pending = project_open_;
    if (!openingProject() || !pending->isFinished())
        return false;
    bool opened = false;
    if (pending->originChanged) {
        error_ = QString::fromUtf8(
            QT_TR_NOOP("The current project changed. Open the project again to continue.")
        );
    } else {
        opened = openInspectedProject(pending->result(), pending->expectedProjectId);
    }
    if (project_open_ == pending)
        releaseProjectOpen();
    return opened;
}
void DeckDocumentController::cancelOpenProject() {
    if (!openingProject())
        return;
    if (project_open_->isFinished()) {
        releaseProjectOpen();
        return;
    }
    // The bounded read can finish in the background. Keep its slot until it returns.
    project_open_->cancelled = true;
    emit statusChanged();
}
void DeckDocumentController::releaseProjectOpen() {
    project_open_->deleteLater();
    project_open_ = nullptr;
    emit statusChanged();
}
QString DeckDocumentController::shapeExecutable() const {
    const auto configured = settings_.value("deck/shape_executable").toString();
    auto executable =
        configured.isEmpty() ? QStandardPaths::findExecutable("shape-desktop") : configured;
#ifdef Q_OS_MACOS
    if (executable.isEmpty()
        && QFileInfo("/Applications/Shape.app/Contents/MacOS/shape-desktop").isExecutable())
        executable = "/Applications/Shape.app/Contents/MacOS/shape-desktop";
#endif
    const auto resolved = QFileInfo(executable).canonicalFilePath();
    return resolved.isEmpty() ? executable : resolved;
}
bool DeckDocumentController::setShapeExecutable(const QUrl& url) {
    clearError();
    auto path = url.toLocalFile();
#ifdef Q_OS_MACOS
    if (path.endsWith(".app", Qt::CaseInsensitive))
        path += "/Contents/MacOS/shape-desktop";
#endif
    path = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    if (!url.isLocalFile() || !QFileInfo(path).isExecutable()) {
        error_ = QString::fromUtf8(QT_TR_NOOP("Choose the Shape application or executable."));
        emit statusChanged();
        return false;
    }
    // Preserve the selected update alias; callers capture its current executable when starting.
    settings_.setValue("deck/shape_executable", path);
    error_.clear();
    emit statusChanged();
    return true;
}
bool DeckDocumentController::openShape() {
    clearError();
    const auto path = shapeExecutable();
    if (path.isEmpty() || !QProcess::startDetached(path, {})) {
        error_ = QString::fromUtf8(QT_TR_NOOP("Choose Shape in Settings before opening it."));
        emit statusChanged();
        return false;
    }
    error_.clear();
    emit statusChanged();
    return true;
}
void DeckDocumentController::copyText(const QString& text) {
    QGuiApplication::clipboard()->setText(text);
}
