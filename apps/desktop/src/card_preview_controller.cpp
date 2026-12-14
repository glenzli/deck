#include "card_preview_controller.hpp"
#include "deck_cli_client.hpp"
#include "desktop_backend.hpp"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDebug>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QSvgRenderer>
#include <QTemporaryDir>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>

namespace {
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

QJsonObject loadProjection(const DeckCliClient& cli, const QString& project, const QJsonObject& request) {
    try {
        QTemporaryDir directory;
        if (!directory.isValid())
            return {};
        const auto path = directory.filePath("request.json");
        cli.publishJson(path, request);
        return cli.run({"card-kit", project, path}, 15000);
    } catch (const std::exception& error) {
        qWarning().noquote() << "card preview:" << error.what();
        return {};
    }
}

QHash<QString, QByteArray> thumbnailKeys(const QVariantMap& composition) {
    auto shared = QJsonObject::fromVariantMap(composition);
    const auto cards = shared.take("cards").toArray();
    shared.remove("back");
    auto front = shared.value("front_template").toObject();
    const auto palettes = front.take("palettes").toObject();
    if (!front.isEmpty())
        shared.insert("front_template", front);
    const auto frame = QJsonDocument(shared).toJson(QJsonDocument::Compact);
    QHash<QString, QByteArray> keys;
    for (const auto& entry : cards) {
        const auto card = entry.toObject();
        QCryptographicHash hash(QCryptographicHash::Sha256);
        hash.addData(frame);
        hash.addData(QJsonDocument(card).toJson(QJsonDocument::Compact));
        hash.addData(QJsonDocument(palettes.value(card["palette"].toString()).toObject())
                         .toJson(QJsonDocument::Compact));
        keys.insert(card["id"].toString(), hash.result());
    }
    return keys;
}
} // namespace

CardPreviewController::CardPreviewController(DesktopBackend& backend, const DeckCliClient& cli, QObject* parent)
    : QObject(parent), backend_(backend), cli_(cli) {
    connect(&backend_, &DesktopBackend::projectChanged, this, [this] {
        if (project_id_ != backend_.projectId() || project_path_ != backend_.bundlePath())
            configure({}, {}, {});
    });
    connect(&face_watcher_, &QFutureWatcher<Face>::finished, this, [this] {
        face_busy_ = false;
        if (face_generation_ == generation_) {
            const auto result = face_watcher_.result();
            rememberFace(face_job_key_, result);
            if (face_job_key_ == faceKey(face_id_)) {
                face_ = result;
                emit faceChanged();
            }
        }
        startFace();
        startPrefetch();
    });
    connect(&prefetch_watcher_, &QFutureWatcher<Face>::finished, this, [this] {
        const auto key = prefetch_job_key_;
        prefetch_job_key_.clear();
        if (prefetch_generation_ == generation_) {
            const auto result = prefetch_watcher_.result();
            rememberFace(key, result);
            if (!result.source.isEmpty() && key == faceKey(face_id_)) {
                attempted_face_key_ = key;
                face_ = result;
                emit faceChanged();
            }
        }
        startFace();
        startPrefetch();
    });
    connect(&thumbnail_watcher_, &QFutureWatcher<QVariantMap>::finished, this, [this] {
        thumbnails_busy_ = false;
        if (thumbnail_generation_ == generation_) {
            const auto result = thumbnail_watcher_.result();
            bool changed = false;
            for (auto it = batch_keys_.cbegin(); it != batch_keys_.cend(); ++it) {
                if (thumbnail_keys_.value(it.key()) != it.value())
                    continue;
                const auto source = result.value(it.key()).toString();
                // Retry an old digest on the current draft, but never loop on an unavailable face.
                if (!source.isEmpty() || draft_digest_ == batch_digest_) {
                    thumbnails_.insert(it.key(), source);
                    changed = true;
                }
            }
            if (changed)
                emit thumbnailsChanged();
        }
        startThumbnails();
    });
}

CardPreviewController::~CardPreviewController() {
    face_watcher_.waitForFinished();
    prefetch_watcher_.waitForFinished();
    thumbnail_watcher_.waitForFinished();
}

void CardPreviewController::configure(
    const QString& kitId, const QString& digest, const QVariantMap& composition
) {
    const auto sameKit = project_id_ == backend_.projectId() && project_path_ == backend_.bundlePath()
        && kit_id_ == kitId;
    if (sameKit && draft_digest_ == digest)
        return;
    if (!sameKit) {
        ++generation_;
        recent_faces_.clear();
        visible_ids_.clear();
        face_id_.clear();
        project_id_ = backend_.projectId();
        project_path_ = backend_.bundlePath();
        kit_id_ = kitId;
    }
    draft_digest_ = digest;
    auto keys = thumbnailKeys(composition);
    for (auto it = thumbnails_.begin(); it != thumbnails_.end();) {
        const auto id = it.key();
        if (!sameKit || it.value().toString().isEmpty() || !keys.contains(id)
            || keys.value(id) != thumbnail_keys_.value(id)) {
            it = thumbnails_.erase(it);
        } else {
            ++it;
        }
    }
    thumbnail_keys_ = std::move(keys);
    face_ = {};
    nearby_ids_.clear();
    attempted_face_key_.clear();
    emit draftChanged();
    emit faceChanged();
    emit thumbnailsChanged();
}

QString CardPreviewController::faceKey(const QString& cardId) const {
    if (project_path_.isEmpty() || kit_id_.isEmpty() || draft_digest_.isEmpty()
        || !thumbnail_keys_.contains(cardId)) {
        return {};
    }
    return draft_digest_ + QLatin1Char(':') + cardId;
}

QString CardPreviewController::unavailableCardId() const {
    return !face_busy_ && face_.source.isEmpty() && !attempted_face_key_.isEmpty()
        && attempted_face_key_ == faceKey(face_id_) ? face_id_ : QString{};
}

void CardPreviewController::showCard(const QString& cardId, const QStringList& nearbyIds) {
    if (face_id_ != cardId) {
        face_id_ = cardId;
        attempted_face_key_.clear();
        face_ = {};
        emit faceChanged();
    }
    nearby_ids_ = nearbyIds.first(std::min(qsizetype(2), nearbyIds.size()));
    startFace();
    startPrefetch();
}

bool CardPreviewController::retryCard(const QString& cardId, const QString& digest) {
    if (cardId.isEmpty() || digest != draft_digest_ || unavailableCardId() != cardId)
        return false;
    attempted_face_key_.clear();
    startFace();
    emit faceChanged();
    if (thumbnails_.contains(cardId) && thumbnails_.value(cardId).toString().isEmpty()) {
        thumbnails_.remove(cardId);
        emit thumbnailsChanged();
        startThumbnails();
    }
    return true;
}

void CardPreviewController::startFace() {
    const auto key = faceKey(face_id_);
    if (key.isEmpty() || key == attempted_face_key_)
        return;
    if (const auto* cached = recent_faces_.object(key)) {
        attempted_face_key_ = key;
        face_ = *cached;
        emit faceChanged();
        return;
    }
    if (face_busy_ || (prefetch_generation_ == generation_ && key == prefetch_job_key_))
        return;
    face_busy_ = true;
    face_generation_ = generation_;
    face_job_key_ = attempted_face_key_ = key;
    face_watcher_.setFuture(loadFace(face_id_));
}

void CardPreviewController::startPrefetch() {
    // Keep the foreground slot free for a click on any other card.
    if (face_busy_ || !prefetch_job_key_.isEmpty())
        return;
    while (!nearby_ids_.isEmpty()) {
        const auto id = nearby_ids_.takeFirst();
        const auto key = faceKey(id);
        if (key.isEmpty() || id == face_id_ || recent_faces_.contains(key))
            continue;
        prefetch_generation_ = generation_;
        prefetch_job_key_ = key;
        prefetch_watcher_.setFuture(loadFace(id));
        return;
    }
}

QFuture<CardPreviewController::Face> CardPreviewController::loadFace(const QString& cardId) const {
    const QJsonObject request{{"action", "preview_draft_card"}, {"artifact_id", kit_id_},
        {"draft_digest", draft_digest_}, {"card_id", cardId}};
    return QtConcurrent::run([this, project = project_path_, request] {
        const auto model = loadProjection(cli_, project, request).value("preview").toObject();
        const auto svg = model.value("svg").toString().toUtf8();
        return Face{model.toVariantMap(), svg.isEmpty() ? QString{}
            : QStringLiteral("data:image/svg+xml;base64,") + QString::fromLatin1(svg.toBase64())};
    });
}

void CardPreviewController::rememberFace(const QString& key, const Face& face) {
    if (face.source.isEmpty())
        return;
    const auto svg = face.model.value("svg").toString();
    const auto back = face.model.value("back").toMap().value("svg").toString();
    const auto cost = (svg.size() + back.size() + face.source.size()) * 2;
    recent_faces_.insert(key, new Face(face), cost);
}

void CardPreviewController::showRows(const QStringList& cardIds) {
    visible_ids_ = cardIds;
    startThumbnails();
}

void CardPreviewController::startThumbnails() {
    if (thumbnails_busy_ || project_path_.isEmpty() || kit_id_.isEmpty() || draft_digest_.isEmpty())
        return;
    const auto anyVisible = std::ranges::any_of(visible_ids_, [this](const QString& id) {
        return !thumbnails_.value(id).toString().isEmpty();
    });
    const auto batchSize = anyVisible ? 3 : 1;
    batch_keys_.clear();
    QJsonArray ids;
    for (const auto& id : visible_ids_) {
        if (!thumbnail_keys_.contains(id) || thumbnails_.contains(id) || batch_keys_.contains(id))
            continue;
        batch_keys_.insert(id, thumbnail_keys_.value(id));
        ids.append(id);
        if (ids.size() == batchSize)
            break;
    }
    if (ids.isEmpty())
        return;

    thumbnails_busy_ = true;
    thumbnail_generation_ = generation_;
    batch_digest_ = draft_digest_;
    const QJsonObject request{{"action", "preview_thumbnails"}, {"artifact_id", kit_id_},
        {"draft_digest", batch_digest_}, {"card_ids", ids}};
    thumbnail_watcher_.setFuture(QtConcurrent::run([this, project = project_path_, request] {
        const auto faces = loadProjection(cli_, project, request).value("thumbnails").toObject();
        QVariantMap result;
        for (auto it = faces.begin(); it != faces.end(); ++it)
            result.insert(it.key(), thumbnailSource(it.value().toString()));
        return result;
    }));
}
