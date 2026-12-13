//! A single, reviewable Codex image task. CardKit still owns draft saves.
#pragma once

#include "deck_cli_client.hpp"
#include <QFutureWatcher>
#include <QJsonArray>
#include <QObject>
#include <QProcess>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>
#include <memory>

class CardKitController;
class DesktopBackend;

class CodexArtworkController final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by Deck")
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(bool canApply READ canApply NOTIFY changed)
    Q_PROPERTY(QString executable READ executable NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QUrl imageSource READ imageSource NOTIFY changed)
    Q_PROPERTY(QUrl cardSource READ cardSource NOTIFY changed)

  public:
    CodexArtworkController(
        DesktopBackend&,
        CardKitController&,
        const DeckCliClient&,
        const QString& settings,
        QObject* parent = nullptr
    );
    ~CodexArtworkController() override;
    bool busy() const;
    bool ready() const;
    bool canApply() const;
    QString executable() const;
    QString status() const;
    QString error() const {
        return error_;
    }
    QUrl imageSource() const;
    QUrl cardSource() const;
    Q_INVOKABLE QString makePrompt(const QVariantMap& details) const;
    Q_INVOKABLE bool setExecutable(const QUrl& file);
    Q_INVOKABLE bool start(const QString& cardId, const QString& prompt, const QUrl& reference);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void discard();
    Q_INVOKABLE bool apply();

  signals:
    void changed();

  private:
    enum class Phase {
        Idle,
        Connecting,
        FindingModel,
        StartingThread,
        StartingTurn,
        Generating,
        Rendering,
        Stopping,
        Ready,
        Failed,
        Cancelled,
        Stopped
    };
    struct Target {
        QString project, path, kit, digest, card;
    };
    struct Preview {
        bool rendered = false;
        bool cropLimited = false;
    };
    bool targetCurrent() const;
    void resetResult();
    void fail(const QString& message);
    void stopServer();
    void send(const QJsonObject& message);
    void readFrames();
    void handleFrame(const QJsonObject& message);
    void handleResponse(const QJsonObject& message);
    bool saveCandidate(const QJsonObject& item);
    void renderCandidate();
    void finishPreview();

    DesktopBackend& backend_;
    CardKitController& cards_;
    DeckCliClient cli_;
    QSettings settings_;
    QProcess process_;
    QTimer deadline_;
    QFutureWatcher<Preview> preview_;
    std::shared_ptr<QTemporaryDir> session_;
    QByteArray buffer_, candidateHash_;
    QJsonArray input_;
    QVariantMap imported_;
    Target target_;
    Phase phase_ = Phase::Idle;
    QString thread_, turn_, item_, png_, svg_, error_;
    bool cropLimited_ = false;
    bool renderPending_ = false;
};
