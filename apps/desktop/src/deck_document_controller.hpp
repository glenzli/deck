//! Deck document admission and application integration, separate from card composition.
#pragma once
#include "deck_cli_client.hpp"
#include <QObject>
#include <QSettings>
#include <QUrl>
#include <QtQml/qqmlregistration.h>
class DesktopBackend;
class DeckDocumentController final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by Deck")
    Q_PROPERTY(QString error READ error NOTIFY statusChanged)
    Q_PROPERTY(QString shapeExecutable READ shapeExecutable NOTIFY statusChanged)
    Q_PROPERTY(QStringList recentProjects READ recentProjects NOTIFY recentProjectsChanged)
    Q_PROPERTY(QUrl defaultProjectFolder READ defaultProjectFolder CONSTANT)
    Q_PROPERTY(bool openingProject READ openingProject NOTIFY statusChanged)
    Q_PROPERTY(QString failedProjectPath READ failedProjectPath NOTIFY statusChanged)
    Q_PROPERTY(bool importingTemplate READ importingTemplate NOTIFY statusChanged)
    Q_PROPERTY(QString templateErrorDetail READ templateErrorDetail NOTIFY statusChanged)
  public:
    DeckDocumentController(
        DesktopBackend&,
        const DeckCliClient&,
        const QString& settingsPath,
        QObject* parent = nullptr
    );
    QString error() const {
        return tr(error_.toUtf8().constData());
    }
    QString shapeExecutable() const;
    QStringList recentProjects() const;
    QUrl defaultProjectFolder() const;
    bool openingProject() const;
    QString failedProjectPath() const {
        return failed_project_path_;
    }
    bool importingTemplate() const {
        return importing_template_;
    }
    QString templateErrorDetail() const {
        return template_error_detail_;
    }
    Q_INVOKABLE bool createProject(const QUrl& parent, const QString& name);
    Q_INVOKABLE bool importTemplate(const QUrl& source, const QUrl& parent, const QString& name);
    Q_INVOKABLE bool replaceTemplate(const QUrl& source, const QString& kit, const QString& digest);
    Q_INVOKABLE bool
    exportTemplate(const QUrl& destination, const QString& kit, const QString& digest);
    Q_INVOKABLE bool openProject(const QUrl& path);
    Q_INVOKABLE bool checkOpenProject(const QUrl& path, const QString& expectedProjectId);
    Q_INVOKABLE bool finishOpenProject();
    Q_INVOKABLE void cancelOpenProject();
    Q_INVOKABLE void removeRecentProject(const QString& path);
    Q_INVOKABLE QUrl localProjectUrl(const QString& path) const {
        return QUrl::fromLocalFile(path);
    }
    Q_INVOKABLE QString displayPath(const QUrl& path) const;
    Q_INVOKABLE bool openLocalProject(const QString& path) {
        return openProject(QUrl::fromLocalFile(path));
    }
    Q_INVOKABLE void clearError() {
        if (error_.isEmpty() && template_error_detail_.isEmpty())
            return;
        error_.clear();
        template_error_detail_.clear();
        failed_project_path_.clear();
        emit statusChanged();
    }
    Q_INVOKABLE bool openShape();
    Q_INVOKABLE bool setShapeExecutable(const QUrl& path);
    Q_INVOKABLE void copyText(const QString& text);
    const DeckCliClient& cli() const {
        return cli_;
    }
  signals:
    void statusChanged();
    void recentProjectsChanged();
    void projectInspectionReady();
    void templateImported(const QString& kit);

  private:
    struct ProjectInspection;
    struct ProjectOpen;
    static ProjectInspection inspectProject(const DeckCliClient& cli, const QUrl& path);
    bool
    openInspectedProject(const ProjectInspection& inspection, const QString& expectedProjectId);
    void releaseProjectOpen();
    bool fail(const QString& userMessage, const std::exception& error);
    QString newProjectPath(const QUrl& parent, const QString& name);
    bool templateDraftCommand(
        const QString& command,
        const QUrl& file,
        const QString& kit,
        const QString& digest,
        const char* fileKey,
        const char* failure
    );
    void remember();
    DesktopBackend& backend_;
    const DeckCliClient& cli_;
    QSettings settings_;
    QString error_;
    QString failed_project_path_;
    QString template_error_detail_;
    ProjectOpen* project_open_ = nullptr;
    bool importing_template_ = false;
};
