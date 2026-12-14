//! Transient exact-version print preparation, preview navigation and file-export lifecycle.
#pragma once
#include "card_print_export.hpp"
#include <QCache>
#include <QFutureWatcher>
#include <QObject>
#include <QSettings>
#include <QThreadPool>
#include <QUrl>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>
#include <optional>
class DesktopBackend;
class DeckCliClient;
class CardPrintController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by the Shape host")
    Q_PROPERTY(QVariantMap plan READ plan NOTIFY documentChanged)
    Q_PROPERTY(QString previewSource READ previewSource NOTIFY previewChanged)
    Q_PROPERTY(int pageIndex READ pageIndex NOTIFY previewChanged)
    Q_PROPERTY(QString pageSide READ pageSide NOTIFY previewChanged)
    Q_PROPERTY(int sheetIndex READ sheetIndex NOTIFY previewChanged)
    Q_PROPERTY(int requestedPageIndex READ requestedPageIndex NOTIFY pageNavigationChanged)
    Q_PROPERTY(bool loadingPage READ loadingPage NOTIFY pageNavigationChanged)
    Q_PROPERTY(QString pagePreviewError READ pagePreviewError NOTIFY pageNavigationChanged)
    Q_PROPERTY(int version READ version NOTIFY documentChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY documentChanged)
    Q_PROPERTY(bool preparing READ preparing NOTIFY documentChanged)
    Q_PROPERTY(bool running READ running NOTIFY statusChanged)
    Q_PROPERTY(QString error READ error NOTIFY statusChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QUrl exportedPdf READ exportedPdf NOTIFY statusChanged)
    Q_PROPERTY(QString problemCardId READ problemCardId NOTIFY statusChanged)
  public:
    explicit CardPrintController(
        DesktopBackend&,
        const DeckCliClient&,
        const QString& settingsFile,
        QObject* parent = nullptr
    );
    ~CardPrintController() override;
    QVariantMap plan() const {
        return document_ ? document_->summary.toVariantMap() : QVariantMap{};
    }
    QString previewSource() const {
        return preview_;
    }
    int pageIndex() const {
        return page_index_;
    }
    QString pageSide() const {
        return document_ && page_index_ < document_->pages.size()
                   ? document_->pages[page_index_].side
                   : QString{};
    }
    int sheetIndex() const {
        return document_ && page_index_ < document_->pages.size()
                   ? document_->pages[page_index_].sheet_index
                   : -1;
    }
    int requestedPageIndex() const {
        return requested_page_index_;
    }
    bool loadingPage() const {
        return loading_page_;
    }
    QString pagePreviewError() const;
    int version() const {
        return version_;
    }
    bool ready() const {
        return document_ && !preparing_;
    }
    bool preparing() const {
        return preparing_;
    }
    bool running() const {
        return running_;
    }
    QString error() const {
        return tr(error_.toUtf8().constData());
    }
    QString status() const;
    QUrl exportedPdf() const {
        return exported_pdf_;
    }
    QString problemCardId() const {
        return problem_card_id_;
    }
    Q_INVOKABLE bool layoutRejected() const {
        return layout_rejected_;
    }
    bool prepare(
        const QVariantMap& source,
        const QVariantMap& options,
        const QVariantMap& imposition = {},
        bool keepPreviewPage = false
    );
    Q_INVOKABLE bool prepareAsync(
        const QVariantMap& source,
        const QVariantMap& options,
        const QVariantMap& imposition = {},
        bool keepPreviewPage = false
    );
    Q_INVOKABLE bool preflightDraft(
        const QVariantMap& draft,
        const QVariantMap& options,
        const QVariantMap& imposition
    );
    Q_INVOKABLE QVariantMap savedLayout(const QString& identity) const;
    Q_INVOKABLE void saveLayout(const QString& identity, const QVariantMap& layout);
    Q_INVOKABLE bool showPage(int index);
    Q_INVOKABLE void invalidatePreparation();
    Q_INVOKABLE void closePreview();
    Q_INVOKABLE QUrl suggestedPdfDestination(const QUrl& folder) const;
    Q_INVOKABLE bool exportPdf(const QUrl& destination, int expectedVersion);
    Q_INVOKABLE bool openExportedPdf();
    void retranslate() {
        emit statusChanged();
        emit pageNavigationChanged();
    }
  signals:
    void documentChanged();
    void previewChanged();
    void pageNavigationChanged();
    void statusChanged();
    void preparationFinished(bool success);
    void draftPreflightFinished(int version, bool success);
    void finished(bool success);

  private:
    struct PreparationRequest {
        QString project_path;
        QJsonObject json;
        int previous_sheet = -1;
        QString previous_side;
        bool draft_preflight = false;
    };
    struct PreparedSheet {
        std::shared_ptr<const card_print::Document> document;
        QString preview;
        QString error;
        int page = 0;
    };
    struct PageRequest {
        std::shared_ptr<const card_print::Document> document;
        int version;
        int index;
    };
    struct RenderedPage {
        QString source;
        QString error;
    };
    PreparationRequest planRequest(
        const QVariantMap& source,
        const QVariantMap& options,
        const QVariantMap& imposition,
        bool keepPreviewPage
    ) const;
    static PreparedSheet prepareRequest(const DeckCliClient& cli, const PreparationRequest& request);
    void startPreparation();
    void startPageRendering();
    bool installPreparedSheet(const PreparedSheet& result);
    void setPreview(int index, const QString& source);
    void clear();
    bool fail(const char* message, const QString& detail);
    bool reportPreparationError(const QString& detail, bool draftPreflight = false);
    DesktopBackend& backend_;
    const DeckCliClient& cli_;
    QSettings settings_;
    std::shared_ptr<const card_print::Document> document_;
    // Encoded sources are shared with QML; cache residency is bounded independently of page count.
    // clear() invalidates the entire cache whenever the exact prepared document changes.
    QCache<int, QString> preview_cache_{8 * 1024 * 1024};
    QString project_id_, project_path_, preview_, error_, problem_card_id_;
    QUrl exported_pdf_, pending_export_pdf_;
    int page_index_ = 0, requested_page_index_ = 0, version_ = 0, exported_pages_ = 0;
    int pending_export_version_ = -1;
    bool running_ = false;
    bool preparing_ = false;
    bool loading_page_ = false;
    bool page_preview_failed_ = false;
    bool layout_rejected_ = false;
    bool active_draft_preflight_ = false;
    int active_preparation_version_ = -1;
    std::optional<PreparationRequest> queued_preparation_;
    std::optional<PageRequest> active_page_request_;
    QThreadPool page_pool_;
    QFutureWatcher<PreparedSheet> plan_watcher_;
    QFutureWatcher<RenderedPage> page_watcher_;
    QFutureWatcher<QString> watcher_;
};
