#include "codex_chat_input.hpp"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJSValue>
#include <QPainter>
#include <QStringConverter>
#include <QSvgRenderer>
#include <QTemporaryFile>
#include <QXmlStreamReader>
#include <algorithm>
#include <cmath>

namespace {
constexpr qsizetype textLimit = 64 * 1024;
constexpr qsizetype imageFileLimit = 5 * 1024 * 1024;
constexpr qsizetype imageTotalLimit = 8 * 1024 * 1024;
constexpr int sourceSideLimit = 4096;
constexpr int encodedSideLimit = 2048;
constexpr int cardFaceSideLimit = 1100;

QByteArray encodeImage(const QImage& image, const QByteArray& format) {
    QByteArray output;
    QBuffer target(&output);
    target.open(QIODevice::WriteOnly);
    if (!image.save(&target, format.constData(), format == "jpeg" ? 85 : -1))
        return {};
    return output;
}

QByteArray cleanImage(const QByteArray& bytes, const QByteArray& format) {
    QBuffer source;
    source.setData(bytes);
    source.open(QIODevice::ReadOnly);
    QImageReader reader(&source, format);
    reader.setAutoDetectImageFormat(false);
    reader.setAutoTransform(true);
    const auto size = reader.size();
    if (size.isEmpty() || size.width() > sourceSideLimit || size.height() > sourceSideLimit)
        return {};
    if (size.width() > encodedSideLimit || size.height() > encodedSideLimit)
        reader.setScaledSize(size.scaled(encodedSideLimit, encodedSideLimit, Qt::KeepAspectRatio));
    const auto image = reader.read();
    if (image.isNull())
        return {};
    // Re-encode the pixels without the selected file's metadata.
    QImage clean(image.size(), format == "png" ? QImage::Format_ARGB32 : QImage::Format_RGB32);
    if (clean.isNull())
        return {};
    clean.fill(Qt::transparent);
    QPainter painter(&clean);
    painter.drawImage(QPoint(0, 0), image);
    painter.end();
    return encodeImage(clean, format);
}

bool inlineSvg(const QByteArray& bytes) {
    QXmlStreamReader xml(bytes);
    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::DTD || token == QXmlStreamReader::ProcessingInstruction
            || token == QXmlStreamReader::EntityReference)
            return false;
        if (!xml.isStartElement())
            continue;
        for (const auto& attribute : xml.attributes()) {
            if (attribute.name() != u"href")
                continue;
            const auto href = attribute.value().trimmed();
            if (!href.startsWith(u'#') && !href.startsWith(u"data:image/png;base64,")
                && !href.startsWith(u"data:image/jpeg;base64,"))
                return false;
        }
    }
    return !xml.hasError();
}

QByteArray renderCardFace(const QString& svg) {
    const auto bytes = svg.toUtf8();
    if (bytes.isEmpty() || bytes.size() > imageTotalLimit || !inlineSvg(bytes))
        return {};
    QSvgRenderer renderer(bytes);
    const auto view = renderer.viewBoxF();
    if (!renderer.isValid() || view.isEmpty() || !std::isfinite(view.width())
        || !std::isfinite(view.height()))
        return {};
    const auto edge = qMax(view.width(), view.height());
    const auto width = qMax(1, qRound(cardFaceSideLimit * (view.width() / edge)));
    const auto height = qMax(1, qRound(cardFaceSideLimit * (view.height() / edge)));
    QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    renderer.render(&painter);
    painter.end();
    return encodeImage(image, QByteArrayLiteral("png"));
}

QJsonObject inlineImage(const QByteArray& bytes, const QByteArray& format) {
    return {
        {"type", "image"},
        {"url", QString::fromLatin1("data:image/" + format + ";base64," + bytes.toBase64())}
    };
}
} // namespace

QJsonObject deck_codex::chatText(const QString& text) {
    return {{"type", "text"}, {"text", text}, {"text_elements", QJsonArray{}}};
}

std::unique_ptr<QTemporaryFile> deck_codex::stageChatClipboardImage(const QImage& image) {
    if (image.isNull())
        return {};
    const auto bounded = image.width() > encodedSideLimit || image.height() > encodedSideLimit
                             ? image.scaled(encodedSideLimit, encodedSideLimit, Qt::KeepAspectRatio,
                                            Qt::SmoothTransformation)
                             : image;
    auto png = encodeImage(bounded, QByteArrayLiteral("png"));
    if (png.size() > imageFileLimit) {
        // A noisy screenshot can exceed the PNG budget at the normal chat resolution.
        png = encodeImage(bounded.scaled(1024, 1024, Qt::KeepAspectRatio, Qt::SmoothTransformation),
                          QByteArrayLiteral("png"));
    }
    if (png.isEmpty() || png.size() > imageFileLimit)
        return {};
    auto file = std::make_unique<QTemporaryFile>(QDir::temp().filePath("Deck-image-XXXXXX.png"));
    if (!file->open() || file->write(png) != png.size() || !file->flush())
        return {};
    file->close();
    return file;
}

QVector<deck_codex::ChatAttachment> deck_codex::chatAttachments(const QVariantList& attachments) {
    QVector<ChatAttachment> files;
    if (attachments.size() > chatAttachmentCount)
        return files;
    bool hasCardFace = false;
    for (auto entry : attachments) {
        if (entry.metaType() == QMetaType::fromType<QJSValue>())
            entry = entry.value<QJSValue>().toVariant();
        if (entry.metaType().id() == QMetaType::QVariantMap) {
            const auto map = entry.toMap();
            const auto svg = map.value("cardFaceSvg");
            if (hasCardFace || map.size() != 1 || svg.metaType().id() != QMetaType::QString
                || svg.toString().isEmpty() || svg.toString().size() > imageTotalLimit)
                return {};
            files.append({{}, svg.toString()});
            hasCardFace = true;
            continue;
        }
        const auto url = entry.toUrl();
        if (!url.isLocalFile() || !url.host().isEmpty() || url.hasQuery() || url.hasFragment()
            || !QDir::isAbsolutePath(url.toLocalFile()))
            return {};
        files.append({url, {}});
    }
    return files;
}

deck_codex::ChatAttachments
deck_codex::readChatAttachments(const QVector<ChatAttachment>& files, bool acceptsImages) {
    QJsonArray items;
    qsizetype textBytes = 0, imageBytes = 0, encodedImageBytes = 0;
    for (qsizetype index = 0; index < files.size(); ++index) {
        const auto& input = files[index];
        if (!input.cardFaceSvg.isEmpty()) {
            if (!acceptsImages)
                return {{}, AttachmentError::ImageModality};
            const auto png = renderCardFace(input.cardFaceSvg);
            encodedImageBytes += png.size();
            if (png.isEmpty() || encodedImageBytes > imageTotalLimit)
                return {{}, AttachmentError::CardFace};
            items.append(inlineImage(png, QByteArrayLiteral("png")));
            continue;
        }
        const QFileInfo info(input.url.toLocalFile());
        const auto extension = info.suffix().toLower();
        const bool image = extension == "png" || extension == "jpg" || extension == "jpeg";
        const auto budget =
            image ? std::min(imageFileLimit, imageTotalLimit - imageBytes) : textLimit - textBytes;
        const auto badContent = image ? AttachmentError::Image : AttachmentError::Text;
        if (image && !acceptsImages)
            return {{}, AttachmentError::ImageModality};
        if (!image && extension != "txt" && extension != "md" && extension != "markdown"
            && extension != "csv" && extension != "tsv" && extension != "json")
            return {{}, AttachmentError::File};
        if (!info.isFile() || info.size() <= 0 || info.size() > budget)
            return {{}, badContent};
        QFile file(info.absoluteFilePath());
        if (!file.open(QIODevice::ReadOnly))
            return {{}, AttachmentError::File};
        const auto bytes = file.read(budget + 1);
        if (bytes.isEmpty() || bytes.size() > budget || file.error() != QFileDevice::NoError)
            return {{}, badContent};
        if (image) {
            const auto format =
                extension == "png" ? QByteArrayLiteral("png") : QByteArrayLiteral("jpeg");
            const auto clean = cleanImage(bytes, format);
            imageBytes += bytes.size();
            encodedImageBytes += clean.size();
            if (clean.isEmpty() || encodedImageBytes > imageTotalLimit)
                return {{}, AttachmentError::Image};
            items.append(inlineImage(clean, format));
        } else {
            QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::Stateless);
            const auto decoded = QString(decoder(bytes));
            if (decoder.hasError() || decoded.contains(QChar::Null))
                return {{}, AttachmentError::Text};
            textBytes += bytes.size();
            // Keep attachment text distinct from Deck's instructions and structured context.
            items.append(
                chatText(QStringLiteral("Text attachment %1:\n%2").arg(index + 1).arg(decoded))
            );
        }
    }
    return {items, AttachmentError::None};
}
