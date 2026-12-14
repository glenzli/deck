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
DeckDocumentController::DeckDocumentController(
    DesktopBackend& backend,
    const DeckCliClient& cli,
    const QString& settingsPath,
    QObject* parent
)
    : QObject(parent), backend_(backend), cli_(cli), settings_(settingsPath, QSettings::IniFormat) {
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
    if (importing_template_)
        return false;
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
    if (importing_template_)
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
bool DeckDocumentController::openProject(const QUrl& path) {
    if (importing_template_)
        return false;
    try {
        if (!path.isLocalFile())
            throw std::runtime_error("local project required");
        const auto inspected = cli_.run({"status", path.toLocalFile()});
        const auto guard = inspected["open_guard"].toObject();
        if (!guard["allowed"].toBool()) {
            error_ = QString::fromUtf8(QT_TR_NOOP(
                "This project contains other Shape workflows. Open it in Shape and choose "
                "Continue in Deck to copy the selected cards into a Deck project."
            ));
            emit statusChanged();
            return false;
        }
        if (!backend_.openProject(path, inspectedCatalog(inspected)))
            throw std::runtime_error("project session failed");
        error_.clear();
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
