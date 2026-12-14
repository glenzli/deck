//! Read-only browsing of exact saved card drafts, with independent face and list queues.
#pragma once

#include <QCache>
#include <QFutureWatcher>
#include <QHash>
#include <QStringList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class DeckCliClient;
class DesktopBackend;

class CardPreviewController final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by the Deck host")
    Q_PROPERTY(QString kitId READ kitId NOTIFY draftChanged)
    Q_PROPERTY(QString draftDigest READ draftDigest NOTIFY draftChanged)
    Q_PROPERTY(QVariantMap thumbnails READ thumbnails NOTIFY thumbnailsChanged)
    Q_PROPERTY(QVariantMap face READ face NOTIFY faceChanged)
    Q_PROPERTY(QString faceSource READ faceSource NOTIFY faceChanged)
    Q_PROPERTY(QString unavailableCardId READ unavailableCardId NOTIFY faceChanged)

  public:
    CardPreviewController(DesktopBackend&, const DeckCliClient&, QObject* parent = nullptr);
    ~CardPreviewController() override;

    QString kitId() const { return kit_id_; }
    QString draftDigest() const { return draft_digest_; }
    QVariantMap thumbnails() const { return thumbnails_; }
    QVariantMap face() const { return face_.model; }
    QString faceSource() const { return face_.source; }
    QString unavailableCardId() const;
    Q_INVOKABLE void configure(const QString& kitId, const QString& digest, const QVariantMap& composition);
    Q_INVOKABLE void showCard(const QString& cardId, const QStringList& nearbyIds);
    Q_INVOKABLE bool retryCard(const QString& cardId, const QString& digest);
    Q_INVOKABLE void showRows(const QStringList& cardIds);

  signals:
    void draftChanged();
    void thumbnailsChanged();
    void faceChanged();

  private:
    struct Face {
        QVariantMap model;
        QString source;
    };

    QString faceKey(const QString& cardId) const;
    QFuture<Face> loadFace(const QString& cardId) const;
    void rememberFace(const QString& key, const Face& face);
    void startFace();
    void startPrefetch();
    void startThumbnails();

    DesktopBackend& backend_;
    const DeckCliClient& cli_;
    QFutureWatcher<Face> face_watcher_;
    QFutureWatcher<Face> prefetch_watcher_;
    QFutureWatcher<QVariantMap> thumbnail_watcher_;
    QCache<QString, Face> recent_faces_{48 * 1024 * 1024};
    Face face_;
    QString face_id_, face_job_key_, attempted_face_key_;
    QString prefetch_job_key_;
    QVariantMap thumbnails_;
    QHash<QString, QByteArray> thumbnail_keys_, batch_keys_;
    QString project_id_, project_path_, kit_id_, draft_digest_, batch_digest_;
    QStringList visible_ids_;
    QStringList nearby_ids_;
    quint64 generation_ = 0;
    quint64 face_generation_ = 0;
    quint64 prefetch_generation_ = 0;
    quint64 thumbnail_generation_ = 0;
    bool face_busy_ = false;
    bool thumbnails_busy_ = false;
};
