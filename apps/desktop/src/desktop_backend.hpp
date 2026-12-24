//! One Deck project session and its lightweight, identity-bound catalog.
#pragma once

#include "deck-desktop-bridge/src/lib.rs.h"

#include <QObject>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>
#include <optional>

class DesktopBackend : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by Deck")
    Q_PROPERTY(bool projectOpen READ projectOpen NOTIFY projectChanged)
    Q_PROPERTY(QString projectId READ projectId NOTIFY projectChanged)
    Q_PROPERTY(QString projectName READ projectName NOTIFY projectChanged)
    Q_PROPERTY(QString bundlePath READ bundlePath NOTIFY projectChanged)
    Q_PROPERTY(QVariantList artifacts READ artifacts NOTIFY projectChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

  public:
    explicit DesktopBackend(QObject* parent = nullptr);

    bool projectOpen() const {
        return session_.has_value();
    }
    QString projectId() const {
        return project_id_;
    }
    QString projectName() const {
        return project_name_;
    }
    QString bundlePath() const {
        return bundle_path_;
    }
    QVariantList artifacts() const {
        return artifacts_;
    }
    int artifactCount() const {
        return static_cast<int>(artifacts_.size());
    }
    QString lastError() const {
        return last_error_;
    }

    bool openProject(const QUrl&, std::optional<deck::desktop::ProjectSnapshotWire> = std::nullopt);
    void closeProject();
    Q_INVOKABLE bool importRaster(const QUrl&);

    QString cardKitAction(const QString& request);
    void applyCardVersionSnapshot(
        const deck::desktop::ProjectSnapshotWire&,
        const QString& artifactId,
        const QString& revisionId
    );

  signals:
    void projectChanged();
    void lastErrorChanged();

  private:
    void applySnapshot(const deck::desktop::ProjectSnapshotWire&);
    void setLastError(const QString&);
    std::optional<rust::Box<deck::desktop::DesktopSession>> session_;
    QVariantList artifacts_;
    QString project_id_, project_name_, bundle_path_, last_error_;
};
