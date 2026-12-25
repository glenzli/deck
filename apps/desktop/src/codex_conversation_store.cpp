#include "codex_conversation_store.hpp"
#include "codex_cli_settings.hpp"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QStringList>
#include <QUuid>
#include <cmath>

namespace {
constexpr auto schema = "deck.codex-conversation/1";
constexpr qint64 maxBytes = 1024 * 1024;
constexpr qsizetype maxMessageBytes = 64 * 1024;

struct Record {
    QString revision;
    QJsonObject state;
};

bool validIdentifier(const QJsonValue& value, bool allowEmpty = false) {
    if (!value.isString())
        return false;
    const auto id = value.toString();
    return (allowEmpty && id.isEmpty()) || deck_codex::safeIdentifier(id, 128);
}

QString documentHash(const QString& key) {
    if (key.isEmpty() || key.size() > 64 * 1024)
        return {};
    const auto document = QJsonDocument::fromJson(key.toUtf8());
    if (!document.isArray())
        return {};
    const auto parts = document.array();
    // The workspace supplies the canonical bundle path. Keep the exact project and kit IDs,
    // even when their documents are copied or opened in another location.
    if (parts.size() != 4 || !validIdentifier(parts[0]) || !parts[1].isString()
        || !QDir::isAbsolutePath(parts[1].toString()) || !validIdentifier(parts[2])
        || !parts[3].isString() || !parts[3].toString().isEmpty())
        return {};
    return QString::fromLatin1(
        QCryptographicHash::hash(
            document.toJson(QJsonDocument::Compact),
            QCryptographicHash::Sha256
        )
            .toHex()
    );
}

bool boundedArray(const QJsonValue& value, qsizetype limit) {
    return value.isArray() && value.toArray().size() <= limit;
}

bool identifierList(const QJsonValue& value, qsizetype limit) {
    if (!boundedArray(value, limit))
        return false;
    for (const auto& item : value.toArray())
        if (!validIdentifier(item))
            return false;
    return true;
}

bool objectList(const QJsonValue& value, qsizetype limit) {
    if (!boundedArray(value, limit))
        return false;
    for (const auto& item : value.toArray())
        if (!item.isObject())
            return false;
    return true;
}

bool validUsage(const QJsonObject& usage) {
    static const QStringList counts{"totalTokens", "inputTokens", "cachedInputTokens",
        "cacheWriteInputTokens", "outputTokens", "reasoningOutputTokens", "contextWindow", "contextTokens",
        "windowDurationMins", "resetsAt"};
    for (auto item = usage.constBegin(); item != usage.constEnd(); ++item) {
        const auto value = item.value().toDouble(-1);
        if (item.key() == "quotaRemaining") {
            if (!(value >= 0 && value <= 100)) return false;
        } else if (!counts.contains(item.key()) || !(value >= 0 && value <= 9'007'199'254'740'991.0)
                   || std::floor(value) != value) {
            return false;
        }
    }
    return !usage.isEmpty();
}

bool validMessage(const QJsonObject& message) {
    // Persist display metadata only. Image attachments and actionable preview handles are
    // session-local; they must never become available by loading an earlier conversation.
    static const QStringList
        keys{"role", "text", "requestId", "scope", "selectedIds", "targetNames", "hadAttachments", "usage"};
    for (auto item = message.constBegin(); item != message.constEnd(); ++item)
        if (!keys.contains(item.key()))
            return false;
    const auto role = message.value("role").toString();
    const auto text = message.value("text");
    if ((role != "user" && role != "assistant" && role != "error") || !text.isString()
        || text.toString().toUtf8().size() > maxMessageBytes
        || (message.contains("requestId") && !validIdentifier(message.value("requestId"), true))
        || (message.contains("scope") && !validIdentifier(message.value("scope")))
        || (message.contains("selectedIds") && !identifierList(message.value("selectedIds"), 64))
        || (message.contains("hadAttachments") && !message.value("hadAttachments").isBool())
        || (message.contains("usage") && (role == "user" || !validUsage(message.value("usage").toObject()))))
        return false;
    if (message.contains("targetNames")) {
        const auto names = message.value("targetNames");
        if (!boundedArray(names, 64))
            return false;
        for (const auto& name : names.toArray())
            if (!name.isString())
                return false;
    }
    return true;
}

bool validState(const QJsonObject& state) {
    if (state.size() != 7 || !validIdentifier(state.value("conversation_id"))
        || !validIdentifier(state.value("last_turn_id"), true)
        || !boundedArray(state.value("messages"), 100) || !objectList(state.value("recovery"), 16)
        || !objectList(state.value("recent_actions"), 10)
        || !objectList(state.value("recent_questions"), 4)
        || !identifierList(state.value("inserted_ids"), 64))
        return false;
    for (const auto& item : state.value("messages").toArray())
        if (!item.isObject() || !validMessage(item.toObject()))
            return false;
    return true;
}

bool compatibleDirectory(const QString& directory) {
    const QFileInfo info(directory);
    return !directory.isEmpty() && !info.isSymLink() && (!info.exists() || info.isDir());
}

#ifdef Q_OS_UNIX
constexpr auto privateFileMode = QFile::ReadOwner | QFile::WriteOwner;
constexpr auto privateDirectoryMode = privateFileMode | QFile::ExeOwner;
constexpr auto unixModeMask = privateDirectoryMode | QFile::ReadGroup | QFile::WriteGroup
                              | QFile::ExeGroup | QFile::ReadOther | QFile::WriteOther
                              | QFile::ExeOther;

bool matchesMode(QFile::Permissions actual, QFile::Permissions expected) {
    return (actual & unixModeMask) == expected;
}
#endif

bool prepareDirectory(const QString& directory) {
    if (!compatibleDirectory(directory))
        return false;
#ifdef Q_OS_UNIX
    const QFileInfo info(directory);
    if (!info.exists()) {
        const QDir parent(info.absolutePath());
        // Create the conversation directory with private permissions in the first operation.
        // Only this directory belongs to the store; leave the settings parent alone.
        if (!QDir().mkpath(parent.absolutePath())
            || (!parent.mkdir(info.fileName(), privateDirectoryMode)
                && !QFileInfo(directory).isDir()))
            return false;
    }
    if (!compatibleDirectory(directory))
        return false;
    if (!matchesMode(QFile::permissions(directory), privateDirectoryMode)
        && !QFile::setPermissions(directory, privateDirectoryMode))
        return false;
    const QFileInfo ready(directory);
    return ready.isDir() && !ready.isSymLink() && ready.isReadable() && ready.isWritable()
           && ready.isExecutable() && matchesMode(ready.permissions(), privateDirectoryMode);
#else
    return QDir().mkpath(directory);
#endif
}

QString recordPath(const QString& directory, const QString& hash) {
    return QDir(directory).filePath(hash + ".json");
}

bool readRecord(const QString& directory, const QString& hash, Record& record) {
    if (!compatibleDirectory(directory))
        return false;
    const QFileInfo info(recordPath(directory, hash));
    if (info.isSymLink())
        return false;
    if (!info.exists()) {
        record = {};
        return true;
    }
    QFile file(info.filePath());
    if (!info.isFile() || !file.open(QIODevice::ReadOnly) || file.size() > maxBytes)
        return false;
    const auto bytes = file.read(maxBytes + 1);
    if (file.error() != QFileDevice::NoError || bytes.size() > maxBytes || !file.atEnd())
        return false;
    const auto document = QJsonDocument::fromJson(bytes);
    if (!document.isObject())
        return false;
    const auto root = document.object();
    const auto revision = root.value("revision").toString();
    const auto state = root.value("state");
    if (root.size() != 4 || root.value("schema") != QString::fromLatin1(schema)
        || root.value("document_hash") != hash || QUuid(revision).isNull()
        || QUuid(revision).toString(QUuid::WithoutBraces) != revision || !state.isObject()
        || !validState(state.toObject()))
        return false;
    record = {revision, state.toObject()};
    return true;
}

QVariantMap result(const QString& revision, const QString& error = {}) {
    return {{"ok", error.isEmpty()}, {"revision", revision}, {"error", error}};
}
} // namespace

CodexConversationStore::CodexConversationStore(const QString& settings, QObject* parent)
    : QObject(parent),
      directory_(
          settings.isEmpty()
              ? QString{}
              : QDir(QFileInfo(settings).absolutePath()).filePath("codex-conversations")
      ) {}

QVariantMap CodexConversationStore::load(const QString& documentKey) const {
    const auto hash = documentHash(documentKey);
    Record record;
    QString error;
    if (hash.isEmpty())
        error = tr("The card set has no valid conversation identity.");
    else if (!readRecord(directory_, hash, record))
        error = tr("Could not read the saved conversation. The saved file was kept.");
    auto reply = result(record.revision, error);
    reply.insert("state", record.state.toVariantMap());
    return reply;
}

QVariantMap CodexConversationStore::save(
    const QString& documentKey,
    const QString& expectedRevision,
    const QVariantMap& state
) const {
    const auto hash = documentHash(documentKey);
    if (hash.isEmpty())
        return result({}, tr("The card set has no valid conversation identity."));
    const auto object = QJsonObject::fromVariantMap(state);
    if (!validState(object))
        return result(
            {},
            tr("Could not save the conversation. Its history is incomplete or invalid.")
        );
    const auto revision = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto bytes = QJsonDocument(
                           QJsonObject{
                               {"schema", QString::fromLatin1(schema)},
                               {"document_hash", hash},
                               {"revision", revision},
                               {"state", object}
                           }
    ).toJson(QJsonDocument::Compact);
    if (bytes.size() > maxBytes)
        return result({}, tr("The conversation history is too large to save."));
    if (!prepareDirectory(directory_))
        return result(
            {},
            tr("Could not protect the local conversation files. Check the permissions and try "
               "again.")
        );

    const auto path = recordPath(directory_, hash);
    QLockFile lock(path + ".lock");
    if (!lock.tryLock(0))
        return result({}, tr("The conversation is busy. Try again."));
    Record current;
    if (!readRecord(directory_, hash, current))
        return result({}, tr("Could not read the saved conversation. The saved file was kept."));
    if (current.revision != expectedRevision)
        return result(
            {},
            tr("The conversation was changed in another window. Reopen the card set to reload it.")
        );
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return result({}, tr("Could not save the conversation. Try again."));
#ifdef Q_OS_UNIX
    // Set the temporary file's private mode before writing, including on atomic replacement
    // of a conversation saved with broader permissions by an earlier build.
    if (!file.setPermissions(privateFileMode)
        || !matchesMode(file.permissions(), privateFileMode)) {
        file.cancelWriting();
        return result(
            {},
            tr("Could not protect the local conversation files. Check the permissions and try "
               "again.")
        );
    }
#endif
    if (file.write(bytes) != bytes.size()) {
        file.cancelWriting();
        return result({}, tr("Could not save the conversation. Try again."));
    }
    if (!file.commit())
        return result({}, tr("Could not save the conversation. Try again."));
    return result(revision);
}
