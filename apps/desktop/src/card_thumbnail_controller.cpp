#include "card_thumbnail_controller.hpp"
#include "deck_cli_client.hpp"
#include "desktop_backend.hpp"

#include <QBuffer>
#include <QDebug>
#include <QImage>
#include <QJsonArray>
#include <QPainter>
#include <QSvgRenderer>
#include <QTemporaryDir>
#include <QtConcurrent/QtConcurrentRun>
#include <stdexcept>

namespace {
constexpr auto kBatchSize = 12;

QString thumbnailSource(const QString& svg) {
    QSvgRenderer renderer(svg.toUtf8());
    auto size = renderer.viewBoxF().size().toSize();
    if (!renderer.isValid() || size.isEmpty())
        return {};
    size.scale(104, 144, Qt::KeepAspectRatio);
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        renderer.render(&painter, QRectF(QPointF(), QSizeF(size)));
    }
    QBuffer png;
    if (!png.open(QIODevice::WriteOnly) || !image.save(&png, "PNG"))
        return {};
    return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.data().toBase64());
}

QVariantMap loadThumbnails(const DeckCliClient& cli, const QString& project, const QJsonObject& request) {
    try {
        QTemporaryDir directory;
        if (!directory.isValid())
            return {};
        const auto path = directory.filePath("request.json");
        cli.publishJson(path, request);
        const auto faces = cli.run({"card-kit", project, path}, 15000)["thumbnails"].toObject();
        QVariantMap result;
        for (auto it = faces.begin(); it != faces.end(); ++it)
            result.insert(it.key(), thumbnailSource(it.value().toString()));
        return result;
    } catch (const std::exception& error) {
        qWarning().noquote() << "card thumbnails:" << error.what();
        return {};
    }
}
} // namespace

CardThumbnailController::CardThumbnailController(DesktopBackend& backend, const DeckCliClient& cli, QObject* parent)
    : QObject(parent), backend_(backend), cli_(cli) {
    connect(&backend_, &DesktopBackend::projectChanged, this, [this] {
        if (project_id_ != backend_.projectId() || project_path_ != backend_.bundlePath())
            request({}, {}, {});
    });
    connect(&watcher_, &QFutureWatcher<QVariantMap>::finished, this, [this] {
        if (batch_generation_ == generation_) {
            const auto result = watcher_.result();
            // An unavailable face can try again on the next saved draft. It must not spin here.
            for (const auto& id : batch_ids_)
                sources_.insert(id, result.value(id, QString{}));
            emit changed();
        }
        busy_ = false;
        startBatch();
    });
}

CardThumbnailController::~CardThumbnailController() {
    watcher_.waitForFinished();
}

void CardThumbnailController::request(
    const QString& kitId, const QString& draftDigest, const QStringList& cardIds
) {
    if (project_id_ != backend_.projectId() || project_path_ != backend_.bundlePath()
        || kit_id_ != kitId || draft_digest_ != draftDigest) {
        project_id_ = backend_.projectId();
        project_path_ = backend_.bundlePath();
        kit_id_ = kitId;
        draft_digest_ = draftDigest;
        ++generation_;
        sources_.clear();
        emit changed();
    }
    visible_ids_ = cardIds;
    startBatch();
}

void CardThumbnailController::startBatch() {
    if (busy_ || project_path_.isEmpty() || kit_id_.isEmpty() || draft_digest_.isEmpty())
        return;
    batch_ids_.clear();
    for (const auto& id : visible_ids_) {
        if (!sources_.contains(id) && !batch_ids_.contains(id))
            batch_ids_.append(id);
        if (batch_ids_.size() == kBatchSize)
            break;
    }
    if (batch_ids_.isEmpty())
        return;

    busy_ = true;
    batch_generation_ = generation_;
    const QJsonObject request{
        {"action", "preview_thumbnails"},
        {"artifact_id", kit_id_},
        {"draft_digest", draft_digest_},
        {"card_ids", QJsonArray::fromStringList(batch_ids_)},
    };
    watcher_.setFuture(QtConcurrent::run(loadThumbnails, cli_, project_path_, request));
}
