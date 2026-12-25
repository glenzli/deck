//! Recoverable card-kit authoring and explicit reviewed acceptance.
#pragma once
#include <QJsonObject>
#include <QObject>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>
#include <exception>
#include <memory>
class DesktopBackend;
class QFutureWatcherBase;

class CardKitController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by Deck")
    Q_PROPERTY(QVariantMap draft READ draft NOTIFY documentChanged)
    Q_PROPERTY(QVariantList drafts READ drafts NOTIFY draftsChanged)
    Q_PROPERTY(QVariantMap source READ source NOTIFY documentChanged)
    Q_PROPERTY(QVariantMap preview READ preview NOTIFY previewChanged)
    Q_PROPERTY(QString previewSource READ previewSource NOTIFY previewChanged)
    Q_PROPERTY(QString error READ error NOTIFY statusChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool hasReview READ hasReview NOTIFY previewChanged)
    Q_PROPERTY(bool canExport READ canExport NOTIFY previewChanged)
    Q_PROPERTY(bool currentAccepted READ currentAccepted NOTIFY currentAcceptedChanged)
    Q_PROPERTY(bool versionSaving READ versionSaving NOTIFY versionSavingChanged)
    Q_PROPERTY(bool reviewing READ reviewing NOTIFY reviewingChanged)
    Q_PROPERTY(quint64 reviewGeneration READ reviewGeneration NOTIFY previewChanged)
    Q_PROPERTY(quint64 draftGeneration READ draftGeneration NOTIFY draftGenerationChanged)
  public:
    explicit CardKitController(DesktopBackend& backend, QObject* parent = nullptr);
    ~CardKitController() override;
    QVariantMap draft() const {
        return draft_.toVariantMap();
    }
    QVariantList drafts() const {
        return drafts_;
    }
    QVariantMap source() const {
        return source_.toVariantMap();
    }
    QVariantMap preview() const {
        return preview_.toVariantMap();
    }
    QString previewSource() const {
        return preview_source_;
    }
    QString error() const {
        return tr(error_.toUtf8().constData());
    }
    QString status() const {
        return tr(status_.toUtf8().constData());
    }
    bool hasReview() const {
        return !review_digest_.isEmpty();
    }
    bool canExport() const;
    bool currentAccepted() const {
        return accepted_current_ && !source_.isEmpty();
    }
    Q_INVOKABLE bool refresh();
    Q_INVOKABLE bool beginNew();
    Q_INVOKABLE bool load(const QString& artifactId);
    Q_INVOKABLE bool save(const QVariantMap& composition);
    Q_INVOKABLE QVariantMap frameGeometry();
    Q_INVOKABLE QVariantMap frameSource(int offset);
    Q_INVOKABLE bool validateDraft(const QVariantMap& composition);
    Q_INVOKABLE QVariantMap previewFrame(const QString& cardId, const QVariantList& patches);
    Q_INVOKABLE bool applyFrame(const QString& digest, const QString& previewDigest,
                                const QVariantList& patches);
    Q_INVOKABLE void invalidateReview();
    Q_INVOKABLE void invalidateDraft();
    Q_INVOKABLE bool review(const QString& cardId);
    Q_INVOKABLE bool showCard(const QString& cardId);
    Q_INVOKABLE bool accept();
    Q_INVOKABLE bool reviewAsync(const QString& cardId);
    Q_INVOKABLE bool saveVersion(const QString& cardId);
    Q_INVOKABLE bool acceptReviewedVersion(const QString& artifactId, const QString& draftDigest);
    bool versionSaving() const {
        return version_task_ && !reviewing();
    }
    bool reviewing() const {
        return version_task_ && version_task_kind_ == VersionTask::Review;
    }
    quint64 reviewGeneration() const {
        return review_generation_;
    }
    quint64 draftGeneration() const {
        return draft_generation_;
    }
    Q_INVOKABLE bool exportFiles(const QUrl& destination);
    Q_INVOKABLE void copyDraft(const QVariantMap& composition);
    void retranslate() {
        emit statusChanged();
    }
  signals:
    void documentChanged();
    void draftsChanged();
    void previewChanged();
    void draftGenerationChanged();
    void statusChanged();
    void currentAcceptedChanged();
    void versionSavingChanged();
    void reviewingChanged();
    void reviewFinished(const QString& artifactId, const QString& draftDigest, bool success);
    void reviewedVersionFinished(
        const QString& artifactId,
        const QString& draftDigest,
        const QVariantMap& source
    );

  private:
    enum class VersionTask { Review, Save, AcceptReviewed };
    bool startVersionTask(VersionTask task, const QString& cardId);
    QJsonObject action(QJsonObject request);
    void setDraft(const QJsonObject& value);
    void updateSource();
    void clear();
    void setAcceptedCurrent(bool value);
    bool fail(const char* message, const std::exception& error);
    DesktopBackend& backend_;
    QString project_id_, bundle_path_;
    QJsonObject draft_, source_, preview_;
    QVariantList drafts_;
    QString preview_source_, review_digest_, error_, status_;
    bool accepted_current_ = false;
    QFutureWatcherBase* version_task_ = nullptr;
    VersionTask version_task_kind_ = VersionTask::Review;
    quint64 review_generation_ = 0;
    quint64 draft_generation_ = 0;
};
