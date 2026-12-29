#pragma once

#include "codex_chat_input.hpp"
#include <QFutureWatcher>
#include <QHash>
#include <QJSValue>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QSettings>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>
#include <chrono>
#include <optional>

class QProcess;

class CodexChatController final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by Deck")
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool loadingModels READ loadingModels NOTIFY changed)
    Q_PROPERTY(QString model READ model NOTIFY changed)
    Q_PROPERTY(QString effort READ effort NOTIFY changed)
    Q_PROPERTY(bool canResetEffort READ canResetEffort NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString sessionState READ sessionState NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QVariantList models READ models NOTIFY changed)
    Q_PROPERTY(QStringList efforts READ efforts NOTIFY changed)
    Q_PROPERTY(QVariantMap quota READ quota NOTIFY changed)

  public:
    explicit CodexChatController(const QString& settings, QObject* parent = nullptr);
    ~CodexChatController() override;

    bool busy() const {
        return request_.has_value();
    }
    bool loadingModels() const {
        return loadingModels_;
    }
    QString model() const {
        return model_;
    }
    QString effort() const {
        return effort_;
    }
    bool canResetEffort() const;
    QString status() const;
    QString sessionState() const {
        return sessionState_;
    }
    QString error() const {
        return error_;
    }
    QVariantList models() const {
        return models_;
    }
    QStringList efforts() const;
    QVariantMap quota() const;

    Q_INVOKABLE qint64 elapsedSeconds() const;
    Q_INVOKABLE void refreshModels();
    Q_INVOKABLE void refreshQuota(bool force);
    Q_INVOKABLE void selectModel(const QString& model);
    Q_INVOKABLE void selectEffort(const QString& effort);
    Q_INVOKABLE void resetEffort();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void reset();
    Q_INVOKABLE QVariantMap clipboardImage() const;
    Q_INVOKABLE QVariantMap completedUsage() const { return completedUsage_; }
    Q_INVOKABLE QString artworkReference(const QString& requestId, const QUrl& selected) const;
    Q_INVOKABLE bool send(
        const QString& requestId,
        const QString& prompt,
        const QVariantMap& context,
        const QVariantMap& schema,
        const QString& instructions,
        const QVariantList& attachments,
        const QJSValue& deckTool = QJSValue{}
    );

  signals:
    void changed();
    void completed(const QString& requestId, const QVariantMap& result);
    void failed(const QString& requestId, const QString& message);

  private:
    enum class Phase {
        Idle,
        ReadingAttachments,
        Connecting,
        CheckingConfiguration,
        CheckingAccount,
        FindingModels,
        StartingThread,
        StartingTurn,
        Thinking,
        Receiving,
        Cancelling,
        Cancelled,
        Failed
    };
    enum class Rpc {
        None,
        Initialize,
        ReadConfig,
        ReadAccount,
        ListModels,
        StartThread,
        StartTurn,
        Interrupt
    };
    struct ArtworkReferences {
        QString requestId;
        QHash<QUrl, QString> images;
    };
    struct Request {
        QString id;
        QString model;
        QString effort;
        QString instructions;
        QJsonObject schema;
        QJsonArray input;
        QVector<deck_codex::ChatAttachment> attachments;
        bool acceptsImages = false;
        ArtworkReferences artwork;
        QString conversationId;
        QString conversationScope;
        bool retainConversation = false;
        QJSValue deckTool;
        QHash<QString, QString> toolCalls{}, toolItems{};
        QSet<QString> toolRpcIds{};
        qsizetype toolReplyBytes = 0;
        int toolImages = 0;
        std::chrono::steady_clock::time_point startedAt = std::chrono::steady_clock::now();
    };
    struct LiveConversation {
        QString id;
        QString scope;
        QString lastRequestId;
        QString model;
        QString effort;
        QString instructions;
        QString executable;
        bool deckTools = false;
    };

    void readAttachments();
    void acceptAttachments(const deck_codex::ChatAttachments& attachments);
    void beginOperation(const QString& program);
    void launchServer();
    void stopServer();
    void clearTurn();
    void invalidateConversation();
    void startTurn();
    void setPhase(Phase phase, int timeout);
    void call(Rpc request, const QString& method, const QJsonObject& params);
    void writeFrame(const QJsonObject& message);
    void readFrames(QProcess* server);
    void handleFrame(const QJsonObject& message);
    bool handleDeckTool(const QJsonObject& message);
    void handleResponse(const QJsonObject& message);
    void handleNotification(const QString& method, const QJsonObject& params);
    void readQuota();
    void finishQuota(bool available);
    void acceptQuotaResponse(const QJsonObject& result);
    bool updateQuota(const QJsonObject& bucket, const QString& fallbackId = {});
    void rememberQuota();
    QVariantMap usageSnapshot() const;
    void handleItem(const QJsonObject& item, bool complete);
    void checkConfiguration(const QJsonObject& result);
    void listModels(const QString& cursor);
    void acceptModelPage(const QJsonObject& result);
    QVariantMap modelEntry(const QString& model) const;
    QVariantMap defaultModelEntry() const;
    void useModel(const QVariantMap& entry);
    bool verifyModelSelection(const QString& model, const QString& effort);
    QString missingExecutableError() const;
    QString requestError() const;
    bool reject(const QString& error);
    void fail(const QString& error);
    void transportFailure(const QString& error);
    void finish(Phase phase, const QString& error, const QVariantMap* result = nullptr);

    QSettings settings_;
    QProcess* server_ = nullptr;
    QTimer deadline_;
    QTimer quotaDeadline_;
    QFutureWatcher<deck_codex::ChatAttachments>* attachmentJob_ = nullptr;
    quint64 generation_ = 0;
    std::optional<Request> request_;
    std::optional<LiveConversation> live_;
    ArtworkReferences completedArtwork_;
    QJsonObject turnUsage_;
    QJsonObject threadUsageBaseline_;
    QJsonObject quotaBuckets_;
    QJsonObject displayedQuotaBuckets_;
    QString quotaProgram_, quotaReadId_;
    qint64 quotaAttemptedAt_ = 0, quotaObservedAt_ = 0;
    quint64 quotaSequence_ = 0;
    bool quotaOnly_ = false, quotaFailed_ = false;
    QVariantMap completedUsage_;
    QByteArray buffer_;
    Phase phase_ = Phase::Idle;
    Rpc awaiting_ = Rpc::None;
    int rpcId_ = 0;
    bool loadingModels_ = false;
    QString program_, profile_, catalogProgram_, thread_, turn_;
    QStringList disabledServers_, instructionSandbox_;
    std::optional<QString> finalAnswer_;
    QString unphasedAnswer_, model_, effort_, sessionState_, error_;
    QVariantList models_, pendingModels_;
    QSet<QString> cursors_, pendingModelIds_, completedTurns_;
};
