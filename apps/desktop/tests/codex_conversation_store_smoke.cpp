#include "codex_conversation_store_smoke.hpp"
#include "codex_conversation_store.hpp"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QTemporaryDir>
#ifdef Q_OS_UNIX
#include <sys/stat.h>
#endif

namespace {
QByteArray readBytes(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

bool writeBytes(const QString& path, const QByteArray& data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size();
}

#ifdef Q_OS_UNIX
bool modeIs(const QString& path, mode_t expected) {
    struct stat entry{};
    return ::stat(QFile::encodeName(path).constData(), &entry) == 0
           && (entry.st_mode & 0777) == expected;
}
#endif

QString documentKey(const QString& project, const QString& path, const QString& kit) {
    return QString::fromUtf8(
        QJsonDocument(QJsonArray{project, path, kit, QString{}}).toJson(QJsonDocument::Compact)
    );
}

QString recordPath(const QDir& directory, const QString& key) {
    const auto hash = QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).toHex();
    return directory.filePath(QString::fromLatin1(hash) + ".json");
}

QVariantMap emptyState() {
    return {
        {"conversation_id", "museum-conversation"},
        {"last_turn_id", QString{}},
        {"messages", QVariantList{}},
        {"recovery", QVariantList{}},
        {"recent_actions", QVariantList{}},
        {"recent_questions", QVariantList{}},
        {"inserted_ids", QVariantList{}}
    };
}

QVariantMap state(const QString& turn, const QString& title) {
    const auto ids = QVariantList{QString("card-lanternfish")};
    const auto question = QString("Change the title of the selected card to ") + title;
    const auto answer = QString("Updated title on one card.");
    auto result = emptyState();
    result["last_turn_id"] = turn;
    result["messages"] = QVariantList{
        QVariantMap{
            {"role", "user"},
            {"text", question},
            {"requestId", turn},
            {"scope", "current"},
            {"selectedIds", ids},
            {"targetNames", QVariantList{title}},
            {"hadAttachments", false}
        },
        QVariantMap{{"role", "assistant"}, {"text", answer}, {"requestId", turn}}
    };
    result["recovery"] = QVariantList{QVariantMap{
        {"id", turn},
        {"ids", ids},
        {"question", question},
        {"answer", answer},
        {"status", "completed"},
        {"attachmentFree", true}
    }};
    result["recent_actions"] =
        QVariantList{QVariantMap{{"operations", QVariantList{QString("edit_card")}}, {"ids", ids}}};
    result["recent_questions"] =
        QVariantList{QVariantMap{{"question", question}, {"answer", answer}, {"ids", ids}}};
    result["inserted_ids"] = ids;
    return result;
}

bool succeeded(const QVariantMap& answer) {
    return answer.value("ok").toBool() && answer.value("error").toString().isEmpty();
}

bool failed(const QVariantMap& answer) {
    return !answer.value("ok").toBool() && !answer.value("error").toString().isEmpty()
           && answer.value("revision").toString().isEmpty();
}

bool matches(const QVariantMap& answer, const QString& revision, const QVariantMap& state) {
    return succeeded(answer) && answer.value("revision").toString() == revision
           && answer.value("state").toMap() == state;
}

bool verifyRejectedState(
    CodexConversationStore& store,
    const QString& key,
    const QString& revision,
    const QString& path
) {
    const auto before = readBytes(path);
    const auto rejected = [&](const QVariantMap& value) {
        return failed(store.save(key, revision, value)) && readBytes(path) == before;
    };
    auto invalid = emptyState();
    invalid.remove("messages");
    if (!rejected(invalid))
        return false;
    invalid = emptyState();
    invalid["conversation_id"] = QString(129, 'a');
    if (!rejected(invalid))
        return false;
    invalid = emptyState();
    invalid["last_turn_id"] = 12;
    if (!rejected(invalid))
        return false;
    invalid = emptyState();
    invalid["inserted_ids"] = QVariantList{12};
    if (!rejected(invalid))
        return false;
    const QVariantMap caps{
        {"messages", 100},
        {"recovery", 16},
        {"recent_actions", 10},
        {"recent_questions", 4},
        {"inserted_ids", 64}
    };
    for (auto cap = caps.constBegin(); cap != caps.constEnd(); ++cap) {
        invalid = emptyState();
        QVariant item = QVariantMap{};
        if (cap.key() == "messages")
            item = QVariantMap{{"role", "assistant"}, {"text", "A reply"}};
        else if (cap.key() == "inserted_ids")
            item = QString("card-id");
        invalid[cap.key()] = QVariantList(cap.value().toInt() + 1, item);
        if (!rejected(invalid))
            return false;
    }
    invalid = emptyState();
    invalid["messages"] = QVariantList{QVariantMap{{"role", "command"}, {"text", "Run"}}};
    if (!rejected(invalid))
        return false;
    invalid["messages"] = QVariantList{
        QVariantMap{{"role", "assistant"}, {"text", "Candidate"}, {"printPreview", QVariantMap{}}}
    };
    if (!rejected(invalid))
        return false;
    invalid["messages"] =
        QVariantList{QVariantMap{{"role", "assistant"}, {"text", QString(64 * 1024 + 1, 'a')}}};
    if (!rejected(invalid))
        return false;
    const QVariantMap longMessage{{"role", "assistant"}, {"text", QString(64 * 1024, 'a')}};
    invalid["messages"] = QVariantList(16, longMessage);
    return rejected(invalid); // Every message fits individually, but the encoded record does not.
}

bool verifyDamagedRecord(
    CodexConversationStore& store,
    const QString& key,
    const QString& revision,
    const QString& path,
    const QVariantMap& current
) {
    const auto stable = readBytes(path);
    const auto rejected = [&](const QByteArray& damaged) {
        return writeBytes(path, damaged) && failed(store.load(key))
               && failed(store.save(key, {}, current)) && failed(store.save(key, revision, current))
               && readBytes(path) == damaged;
    };
    if (!rejected("{not json") || !rejected(QByteArray(1024 * 1024 + 1, 'a')))
        return false;
    const auto record = QJsonDocument::fromJson(stable).object();
    auto wrongSchema = record;
    wrongSchema["schema"] = "deck.unknown/2";
    auto wrongDocument = record;
    wrongDocument["document_hash"] = QString(64, 'a');
    auto wrongState = record;
    wrongState["state"] = QJsonObject{};
    for (const auto& invalid : {wrongSchema, wrongDocument, wrongState})
        if (!rejected(QJsonDocument(invalid).toJson(QJsonDocument::Compact)))
            return false;
    // A non-file entry at the record path is a read failure, not an invitation to overwrite.
    if (!QFile::remove(path) || !QDir().mkdir(path) || !failed(store.load(key))
        || !failed(store.save(key, {}, current)) || !QFileInfo(path).isDir() || !QDir().rmdir(path))
        return false;
    return writeBytes(path, stable) && matches(store.load(key), revision, current);
}
} // namespace

bool codex_conversation_store_smoke::verify(const QString& directory) {
    if (!QDir().mkpath(directory))
        return false;
    QTemporaryDir fixture(QDir(directory).filePath("conversation-store-XXXXXX"));
    if (!fixture.isValid())
        return false;
    const QDir local(fixture.path());
    const auto settings = local.filePath("deck.conf");
    const QByteArray settingsData = "[General]\nmarker=preserve-existing-settings\n";
    if (!writeBytes(settings, settingsData) || !local.mkdir("Museum.deck")
        || !local.mkdir("Copied museum.deck"))
        return false;
    const auto project = QFileInfo(local.filePath("Museum.deck")).canonicalFilePath();
    const auto copy = QFileInfo(local.filePath("Copied museum.deck")).canonicalFilePath();
    const auto content = QDir(project).filePath("cards.json");
    const QByteArray contentData = "existing card content";
    if (!writeBytes(content, contentData))
        return false;
    const auto settingsMode = QFile::permissions(settings);
    const auto parentMode = QFile::permissions(local.absolutePath());
    const auto projectMode = QFile::permissions(project);
    const auto key = documentKey("project-a", project, "kit-a");
    const auto otherProject = documentKey("project-b", project, "kit-a");
    const auto otherPath = documentKey("project-a", copy, "kit-a");
    const auto otherKit = documentKey("project-a", project, "kit-b");
    const QDir records(local.filePath("codex-conversations"));
    const auto path = recordPath(records, key);

    const auto first = state("turn-1", QStringLiteral("灯笼鱼"));
    QString firstRevision;
    QString initialRevision;
    {
        CodexConversationStore store(settings);
        if (!matches(store.load(key), {}, {}) || records.exists() || !failed(store.load({})))
            return false;
        if (!failed(store.save(documentKey("project-a", "relative-path", "kit-a"), {}, first)))
            return false;
        // A conversation can be durably created before its first completed turn.
        const auto initial = store.save(key, {}, emptyState());
        initialRevision = initial.value("revision").toString();
        if (!succeeded(initial) || initialRevision.isEmpty()
            || !matches(store.load(key), initialRevision, emptyState()))
            return false;
#ifdef Q_OS_UNIX
        if (!modeIs(records.absolutePath(), 0700) || !modeIs(path, 0600))
            return false;
#endif
        const auto saved = store.save(key, initialRevision, first);
        firstRevision = saved.value("revision").toString();
        if (!succeeded(saved) || firstRevision.isEmpty() || firstRevision == initialRevision)
            return false;
    }
    CodexConversationStore reopened(settings);
    if (!matches(reopened.load(key), firstRevision, first)
        || !matches(reopened.load(otherProject), {}, {})
        || !matches(reopened.load(otherPath), {}, {}) || !matches(reopened.load(otherKit), {}, {}))
        return false;
    const auto initialBytes = readBytes(path);
    if (initialBytes.isEmpty() || initialBytes.contains(project.toUtf8())
        || records.entryList({"*.json"}, QDir::Files).size() != 1)
        return false;

#ifdef Q_OS_UNIX
    // An earlier build's permissive store can be secured by the next atomic save.
    if (!QFile::setPermissions(
            records.absolutePath(),
            QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner | QFile::ReadGroup
                | QFile::ExeGroup
        )
        || !QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup))
        return false;
#endif

    // A separate process may load the same revision. Only one writer can update it.
    CodexConversationStore peer(settings);
    const auto second = state("turn-2", QStringLiteral("深海提灯"));
    const auto written = peer.save(key, firstRevision, second);
    const auto revision = written.value("revision").toString();
    const auto stable = readBytes(path);
    if (!succeeded(written) || revision.isEmpty() || revision == firstRevision
        || !failed(reopened.save(key, firstRevision, first))
        || !failed(reopened.save(key, {}, first)) || readBytes(path) != stable
        || !matches(reopened.load(key), revision, second))
        return false;
#ifdef Q_OS_UNIX
    if (!modeIs(records.absolutePath(), 0700) || !modeIs(path, 0600))
        return false;
#endif
    {
        QLockFile lock(path + ".lock");
        if (!lock.tryLock(0) || !failed(peer.save(key, revision, first))
            || readBytes(path) != stable)
            return false;
    }
    const auto isolated = peer.save(otherKit, {}, first);
    if (!succeeded(isolated) || !matches(peer.load(key), revision, second)
        || !matches(reopened.load(otherKit), isolated.value("revision").toString(), first))
        return false;
#ifdef Q_OS_UNIX
    if (!modeIs(recordPath(records, otherKit), 0600))
        return false;
#endif
    return verifyRejectedState(reopened, key, revision, path)
           && verifyDamagedRecord(reopened, key, revision, path, second)
           && matches(peer.load(otherKit), isolated.value("revision").toString(), first)
           && readBytes(settings) == settingsData && readBytes(content) == contentData
           && QFile::permissions(settings) == settingsMode
           && QFile::permissions(local.absolutePath()) == parentMode
           && QFile::permissions(project) == projectMode
           && QDir(project).entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot).size() == 1
           && QDir(copy).entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot).isEmpty();
}
