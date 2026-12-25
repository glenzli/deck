#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QUrl>
#include <QVariantList>
#include <QVector>
#include <memory>

class QImage;
class QTemporaryFile;

namespace deck_codex {
constexpr int chatAttachmentCount = 4;

enum class AttachmentError { None, File, Text, Image, CardFace, ImageModality };

struct ChatAttachment {
    QUrl url;
    QString cardFaceSvg;
};

struct ChatAttachments {
    QJsonArray items;
    AttachmentError error = AttachmentError::None;
};

QJsonObject chatText(const QString& text);
std::unique_ptr<QTemporaryFile> stageChatClipboardImage(const QImage& image);
QVector<ChatAttachment> chatAttachments(const QVariantList& attachments);
ChatAttachments readChatAttachments(const QVector<ChatAttachment>& files, bool acceptsImages);
} // namespace deck_codex
