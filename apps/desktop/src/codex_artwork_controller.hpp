//! A single, reviewable Codex image task. CardKit still owns draft saves.
#pragma once

#include "deck_cli_client.hpp"
#include <QFutureWatcher>
#include <QJsonArray>
#include <QObject>
#include <QProcess>
#include <QSet>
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
    Q_PROPERTY(QString chatRequestId READ chatRequestId NOTIFY changed)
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
    QString chatRequestId() const {
        return chatRequestId_;
    }
    QUrl imageSource() const;
    QUrl cardSource() const;
    Q_INVOKABLE QString makePrompt(const QVariantMap& details) const;
    Q_INVOKABLE bool setExecutable(const QUrl& file);
    Q_INVOKABLE bool start(const QString& cardId, const QString& prompt, const QUrl& reference);
    Q_INVOKABLE QString stylePreview(const QString& cardId, const QString& expectedDraftDigest) const;
    Q_INVOKABLE QString chatStylePreview(const QString& reference) const;
    Q_INVOKABLE bool startFromChat(
        const QString& requestId,
        const QString& cardId,
        const QString& expectedDraftDigest,
        const QString& prompt,
        const QString& referenceKind,
        const QStringList& attachmentData,
        const QStringList& styleImages = {}
    );
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void discard();
    Q_INVOKABLE bool apply();

  signals:
    void changed();

  private:
    enum class Phase {
        Idle,
        PreparingReference,
        Connecting,
        CheckingConfiguration,
        CheckingAccount,
        FindingModel,
        StartingThread,
        StartingTurn,
        Generating,
        ReadingImage,
        Rendering,
        Stopping,
        Ready,
        Failed,
        Cancelled,
        Stopped
    };
    enum class Reference { None, Current, Attachment, DirectAttachment, LocalFile, Invalid };
    struct Target {
        QString project, path, kit, digest, card;
        quint64 generation = 0;
    };
    struct Preview {
        bool rendered = false;
        bool cropLimited = false;
    };
    bool taskActive() const;
    bool targetCurrent() const;
    bool startJob(
        const QString& requestId,
        const QString& cardId,
        const QString& expectedDraftDigest,
        const QString& prompt,
        Reference referenceKind,
        const QStringList& references,
        const QStringList& styleImages = {}
    );
    static QByteArray readPinnedArtwork(
        const DeckCliClient& cli, const Target& target, const QJsonObject& source,
        const QTemporaryDir& files, int timeoutMs
    );
    void finishReference();
    void launchServer();
    void restartServer();
    void resetResult();
    void fail(const QString& message);
    void stopServer();
    void send(const QJsonObject& message);
    void readFrames();
    void handleFrame(const QJsonObject& message);
    void handleResponse(const QJsonObject& message);
    void listModels(const QString& cursor = {});
    void acceptModelPage(const QJsonObject& result);
    bool verifyModelSelection(const QString& model, const QString& effort);
    bool receiveCandidate(const QJsonObject& item);
    bool saveCandidate(const QString& encoded);
    void renderCandidate();
    void finishPreview();

    DesktopBackend& backend_;
    CardKitController& cards_;
    DeckCliClient cli_;
    QSettings settings_;
    QProcess process_;
    QTimer deadline_;
    QFutureWatcher<QStringList> reference_;
    QFutureWatcher<Preview> preview_;
    std::shared_ptr<QTemporaryDir> session_;
    QByteArray buffer_, candidateHash_;
    QJsonArray input_;
    QVariantMap imported_;
    Target target_;
    Phase phase_ = Phase::Idle;
    Reference referenceKind_ = Reference::None;
    QString chatRequestId_, program_, profile_, model_, effort_;
    QStringList disabledServers_, instructionSandbox_;
    QSet<QString> modelCursors_;
    int modelPriority_ = 0;
    QString thread_, turn_, item_, png_, svg_, error_;
    bool restartPending_ = false;
    bool referencePending_ = false;
    bool cropLimited_ = false;
    bool renderPending_ = false;
};
