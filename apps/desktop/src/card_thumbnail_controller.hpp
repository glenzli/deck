#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QStringList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class DeckCliClient;
class DesktopBackend;

class CardThumbnailController final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by the Deck host")
    Q_PROPERTY(QVariantMap sources READ sources NOTIFY changed)
    Q_PROPERTY(QString draftDigest READ draftDigest NOTIFY changed)

  public:
    CardThumbnailController(DesktopBackend&, const DeckCliClient&, QObject* parent = nullptr);
    ~CardThumbnailController() override;

    QVariantMap sources() const {
        return sources_;
    }
    QString draftDigest() const {
        return draft_digest_;
    }
    Q_INVOKABLE void request(const QString& kitId, const QString& draftDigest, const QStringList& cardIds);

  signals:
    void changed();

  private:
    void startBatch();

    DesktopBackend& backend_;
    const DeckCliClient& cli_;
    QFutureWatcher<QVariantMap> watcher_;
    QVariantMap sources_;
    QString project_id_, project_path_, kit_id_, draft_digest_;
    QStringList visible_ids_, batch_ids_;
    quint64 generation_ = 0;
    quint64 batch_generation_ = 0;
    bool busy_ = false;
};
