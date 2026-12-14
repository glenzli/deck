#include "external_image_task_controller.hpp"
#include "card_kit_controller.hpp"
#include "deck_document_controller.hpp"
#include "desktop_backend.hpp"
#include "process_liveness.hpp"
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QUrl>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>
#include <stdexcept>

namespace {
constexpr auto materialTaskSetting = "deck/material_task";

QJsonObject savedTask(const QSettings& settings) {
    return QJsonDocument::fromJson(settings.value(materialTaskSetting).toByteArray()).object();
}
} // namespace

ExternalImageTaskController::ExternalImageTaskController(
    DesktopBackend& backend,
    CardKitController& cards,
    DeckDocumentController& documents,
    const QString& settings,
    const QString& taskRoot,
    QObject* parent
)
    : QObject(parent), backend_(backend), cards_(cards), documents_(documents),
      settings_(settings, QSettings::IniFormat),
      task_root_(taskRoot.isEmpty()
                     ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                     : taskRoot) {
    poll_.setInterval(500);
    connect(&poll_, &QTimer::timeout, this, &ExternalImageTaskController::poll);
    connect(&backend_, &DesktopBackend::projectChanged, this, [this] { emit changed(); });
    connect(&cards_, &CardKitController::documentChanged, this, [this] { emit changed(); });
    connect(&probe_, &QFutureWatcher<QString>::finished, this, [this] {
        probe_in_flight_ = false;
        probing_ = false;
        if (probe_generation_ != generation_) {
            emit changed();
            return;
        }
        const auto result = probe_.result();
        if (!result.isEmpty()) {
            finishWithError(QT_TR_NOOP(
                "This Shape application does not support Deck image tasks. Choose an updated "
                "Shape in Settings, then try again."
            ));
            return;
        }
        if (!targetCurrent()) {
            finishWithError(QT_TR_NOOP("Return to the original card and try again."));
            return;
        }
        launch();
    });
    restore();
}
ExternalImageTaskController::~ExternalImageTaskController() {
    probe_.waitForFinished();
}
QString ExternalImageTaskController::error() const {
    if (error_ && backend_.projectOpen() && error_project_id_ == backend_.projectId()
        && error_project_path_ == backend_.bundlePath())
        return tr(error_);
    return {};
}
void ExternalImageTaskController::setError(const char* message) {
    setError(message, backend_.bundlePath(), backend_.projectId());
}
void ExternalImageTaskController::setError(
    const char* message,
    const QString& path,
    const QString& id
) {
    error_ = message;
    error_project_path_ = path;
    error_project_id_ = id;
    emit changed();
}
void ExternalImageTaskController::finishWithError(const char* message) {
    const auto path = project_path_;
    const auto id = request_["target"].toObject()["project_id"].toString();
    clearTask();
    setError(message, path, id);
}
void ExternalImageTaskController::dismissError() {
    if (!error_)
        return;
    error_ = nullptr;
    emit changed();
}
QString ExternalImageTaskController::status() const {
    if (probing_)
        return tr("Checking Shape…");
    if (waiting_ && !targetProjectCurrent())
        return tr("A Shape image task is running for another project.");
    if (waiting_)
        return tr(
            "Create and accept an image in Shape, then choose Return to Deck. Your original card "
            "stays unchanged."
        );
    if (ready_ && targetCurrent())
        return tr("Image returned. Review it, then choose Use this image.");
    if (ready_ && targetProjectCurrent()
        && request_["target"].toObject()["kit_id"].toString()
               == cards_.draft().value("artifact_id").toString())
        return tr(
            "The original card changed. You can review the image or import its file explicitly."
        );
    if (ready_)
        return tr("A Shape image is ready to review for its original card.");
    return {};
}
bool ExternalImageTaskController::targetProjectCurrent() const {
    return backend_.projectOpen() && !project_path_.isEmpty()
           && project_path_ == backend_.bundlePath()
           && request_["target"].toObject()["project_id"].toString() == backend_.projectId();
}
bool ExternalImageTaskController::canOpenTarget() const {
    const auto target = request_["target"].toObject();
    return (running() || ready_) && !requestId().isEmpty() && !project_path_.isEmpty()
           && !target["project_id"].toString().isEmpty() && !target["kit_id"].toString().isEmpty()
           && !target["card_id"].toString().isEmpty();
}
bool ExternalImageTaskController::targetCurrent() const {
    if (!targetProjectCurrent())
        return false;
    const auto target = request_["target"].toObject();
    const auto draft = QJsonObject::fromVariantMap(cards_.draft());
    if (target["kit_id"] != draft["artifact_id"])
        return false;
    for (const auto& value : draft["composition"].toObject()["cards"].toArray()) {
        const auto card = value.toObject();
        if (card["id"] == target["card_id"]) {
            const auto artwork =
                card["artwork"].isUndefined() ? QJsonValue(QJsonValue::Null) : card["artwork"];
            return artwork == target["artwork"]
                   && (target.contains("card_snapshot")
                           ? card == target["card_snapshot"].toObject()
                           : target["draft_digest"] == draft["draft_digest"]);
        }
    }
    return false;
}
bool ExternalImageTaskController::begin(
    const QString& prompt,
    int width,
    int height,
    const QString& cardId
) {
    try {
        if (probe_in_flight_) {
            setError(QT_TR_NOOP("The previous Shape check is finishing. Try again in a moment."));
            return false;
        }
        if (running() || ready_) {
            setError(QT_TR_NOOP(
                "Finish or stop waiting for the current Shape task before starting another."
            ));
            return false;
        }
        const auto draft = QJsonObject::fromVariantMap(cards_.draft());
        if (prompt.trimmed().isEmpty() || prompt.toUtf8().size() > 16384 || width < 1 || height < 1
            || width > 4096 || height > 4096 || draft["artifact_id"].toString().isEmpty())
            throw std::runtime_error("invalid image task");
        QJsonValue artwork(QJsonValue::Null);
        QJsonObject snapshot;
        bool found = false;
        for (const auto& value : draft["composition"].toObject()["cards"].toArray()) {
            const auto card = value.toObject();
            if (card["id"].toString() == cardId) {
                found = true;
                snapshot = card;
                if (card.contains("artwork"))
                    artwork = card["artwork"];
            }
        }
        if (!found)
            throw std::runtime_error("card no longer exists");
        executable_ = documents_.shapeExecutable();
        if (!QFileInfo(executable_).isExecutable()) {
            setError(
                QT_TR_NOOP("Choose the Shape application in Settings before generating an image.")
            );
            return false;
        }
        ++generation_;
        pid_ = 0;
        imported_ = {};
        ready_ = false;
        preview_.clear();
        error_ = nullptr;
        project_path_ = backend_.bundlePath();
        const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto directory = QDir(task_root_).filePath("image-tasks/" + id);
        if (!QDir().mkpath(directory))
            throw std::runtime_error("task folder unavailable");
        request_path_ = QDir(directory).filePath("request.json");
        result_path_ = QDir(directory).filePath("result.json");
        request_ = {
            {"schema", "deck.material-task/1"},
            {"request_id", id},
            {"prompt", prompt},
            {"canvas", QJsonObject{{"width", width}, {"height", height}}},
            {"target",
             QJsonObject{
                 {"project_id", backend_.projectId()},
                 {"kit_id", draft["artifact_id"]},
                 {"card_id", cardId},
                 {"draft_digest", draft["draft_digest"]},
                 {"artwork", artwork},
                 {"card_snapshot", snapshot}
             }}
        };
        DeckCliClient::publishJson(request_path_, request_);
        request_digest_ = documents_.cli().hashFile(request_path_)["blake3"].toString();
        probe_generation_ = generation_;
        probe_in_flight_ = true;
        probing_ = true;
        waiting_ = false;
        remember();
        const auto executable = executable_;
        probe_.setFuture(QtConcurrent::run([executable] {
            QProcess process;
            process.start(executable, {"--handoff-capabilities"});
            if (!process.waitForStarted(1000) || !process.waitForFinished(3000)) {
                process.kill();
                process.waitForFinished(1000);
                return QString("probe failed");
            }
            const auto bytes = process.readAllStandardOutput();
            if (bytes.size() > 65536 || process.exitStatus() != QProcess::NormalExit
                || process.exitCode() != 0)
                return QString("unsupported app");
            const auto reply = QJsonDocument::fromJson(bytes).object();
            return reply["schema"] == "shape.handoff-capabilities/1"
                           && reply["deck_material_task"] == "deck.material-task/1"
                           && reply["deck_material_result"] == "deck.material-task-result/1"
                       ? QString{}
                       : QString("unsupported protocol");
        }));
        emit changed();
        return true;
    } catch (const std::exception& error) {
        qWarning().noquote() << "Deck image task:" << error.what();
        clearTask();
        setError(QT_TR_NOOP("Could not prepare this image task. Save the card and try again."));
        return false;
    }
}
void ExternalImageTaskController::launch() {
    const auto generation = generation_;
    auto* process = new QProcess;
    process->setStandardOutputFile(QProcess::nullDevice());
    process->setStandardErrorFile(QFileInfo(request_path_).dir().filePath("shape-stderr.log"));
    connect(
        process,
        qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
        process,
        &QObject::deleteLater
    );
    connect(process, &QProcess::errorOccurred, process, [process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            process->deleteLater();
    });
    connect(process, &QProcess::started, this, [this, process, generation] {
        if (generation == generation_) {
            pid_ = process->processId();
            remember();
        }
    });
    connect(
        process,
        qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
        this,
        [this, generation](int, QProcess::ExitStatus) {
            if (generation == generation_)
                ended(true);
        }
    );
    connect(
        process,
        &QProcess::errorOccurred,
        this,
        [this, generation](QProcess::ProcessError error) {
            if (generation == generation_ && error == QProcess::FailedToStart)
                ended(false);
        }
    );
    waiting_ = true;
    remember();
    poll_.start();
    process->start(
        executable_,
        {"--deck-material-task", request_path_, "--result", result_path_},
        QIODevice::NotOpen
    );
    emit changed();
}
void ExternalImageTaskController::ended(bool started) {
    if (!waiting_)
        return;
    if (QFileInfo::exists(result_path_)) {
        poll();
        return;
    }
    finishWithError(
        started
            ? QT_TR_NOOP("Shape closed without returning an image. Start a new task to try again.")
            : QT_TR_NOOP(
                  "Shape could not start. Choose the correct application in Settings and try again."
              )
    );
}
void ExternalImageTaskController::poll() {
    if (request_.isEmpty() || ready_)
        return;
    if (!QFileInfo::exists(result_path_)) {
        if (waiting_ && pid_ > 0 && !externalProcessAlive(pid_, executable_))
            ended(true);
        return;
    }
    try {
        const auto result = DeckCliClient::readJson(result_path_, 65536);
        const QStringList
            allowed{"schema", "request_id", "request_blake3", "outcome", "output", "error"};
        for (auto i = result.begin(); i != result.end(); ++i)
            if (!allowed.contains(i.key()))
                throw std::runtime_error("unknown result field");
        if (result["schema"] != "deck.material-task-result/1"
            || result["request_id"] != request_["request_id"]
            || result["request_blake3"].toString() != request_digest_)
            throw std::runtime_error("image return belongs to another request");
        waiting_ = false;
        pid_ = 0;
        if (result["outcome"] != "completed") {
            if (result["outcome"] != "cancelled" && result["outcome"] != "failed")
                throw std::runtime_error("unknown material outcome");
            if (!result["output"].isNull())
                throw std::runtime_error("cancelled return has an image");
            finishWithError(
                result["outcome"] == "cancelled"
                    ? QT_TR_NOOP("The Shape task was cancelled.")
                    : QT_TR_NOOP("Shape could not complete this task. Try again.")
            );
            return;
        }
        const auto output = result["output"].toObject();
        const auto path = output["path"].toString();
        const auto hash = documents_.cli().hashFile(path);
        if (output["media_type"] != "image/png" || hash["blake3"] != output["blake3"]
            || hash["byte_length"] != output["byte_length"]
            || hash["byte_length"].toInteger() > 20LL * 1024 * 1024)
            throw std::runtime_error("returned PNG bytes do not match");
        QImageReader reader(path, "PNG");
        const auto size = reader.size();
        if (!size.isValid() || size.width() > 4096 || size.height() > 4096
            || qint64(size.width()) * size.height() > 16777216)
            throw std::runtime_error("returned PNG dimensions exceed the task bounds");
        ready_ = true;
        preview_ = QUrl::fromLocalFile(path).toString();
        error_ = nullptr;
        poll_.stop();
        remember();
        emit changed();
    } catch (const std::exception& error) {
        qWarning().noquote() << "Deck image task:" << error.what();
        finishWithError(
            QT_TR_NOOP("The returned image could not be verified. Start a new Shape task.")
        );
    }
}
QVariantMap ExternalImageTaskController::importReturnedImage() {
    try {
        if (!ready_)
            return {};
        if (!targetCurrent())
            return {};
        if (imported_.isEmpty()) {
            QTemporaryFile request;
            if (!request.open())
                throw std::runtime_error("import request unavailable");
            const QJsonObject object{
                {"task_path", request_path_},
                {"result_path", result_path_},
                {"expected_request_blake3", request_digest_},
                {"name", tr("Image from Shape")}
            };
            const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
            if (request.write(bytes) != bytes.size() || !request.flush())
                throw std::runtime_error("import request failed");
            const auto result =
                documents_.cli().run({"import-material-return", project_path_, request.fileName()});
            const auto imported = result["source"].toObject();
            if (imported["artifact_id"].toString().isEmpty()
                || imported["revision_id"].toString().isEmpty())
                throw std::runtime_error("imported image identity unavailable");
            imported_ = imported;
            remember();
        }
        if (!backend_.openProject(QUrl::fromLocalFile(project_path_)))
            throw std::runtime_error("imported image refresh failed");
        error_ = nullptr;
        emit changed();
        return imported_.toVariantMap();
    } catch (const std::exception& error) {
        qWarning().noquote() << error.what();
        setError(
            QT_TR_NOOP("Could not use the returned image. Try again or import its file explicitly.")
        );
        return {};
    }
}
void ExternalImageTaskController::remember() {
    if (request_.isEmpty())
        return;
    const QJsonObject record{
        {"request", request_path_},
        {"result", result_path_},
        {"digest", request_digest_},
        {"project", project_path_},
        {"executable", executable_},
        {"pid", pid_},
        {"waiting", waiting_},
        {"imported", imported_}
    };
    settings_.setValue(materialTaskSetting, QJsonDocument(record).toJson(QJsonDocument::Compact));
    settings_.sync();
}
void ExternalImageTaskController::restore() {
    try {
        const auto record = savedTask(settings_);
        if (record.isEmpty())
            return;
        request_path_ = record["request"].toString();
        result_path_ = record["result"].toString();
        request_digest_ = record["digest"].toString();
        project_path_ = record["project"].toString();
        executable_ = record["executable"].toString();
        imported_ = record["imported"].toObject();
        pid_ = record["pid"].toInteger();
        waiting_ = record["waiting"].toBool() && externalProcessAlive(pid_, executable_);
        const auto resultExists = QFileInfo::exists(result_path_);
        if (!resultExists && !waiting_) {
            clearTask();
            return;
        }
        request_ = DeckCliClient::readJson(request_path_, 65536);
        if (request_["schema"] != "deck.material-task/1"
            || documents_.cli().hashFile(request_path_)["blake3"].toString() != request_digest_)
            throw std::runtime_error("saved request changed");
        if (!project_path_.isEmpty()) {
            const auto canonical = QFileInfo(project_path_).canonicalFilePath();
            if (!canonical.isEmpty())
                project_path_ = canonical;
        }
        if (resultExists || QFileInfo::exists(result_path_))
            poll();
        else if (waiting_)
            poll_.start();
    } catch (const std::exception& error) {
        clearTask();
        qWarning().noquote() << error.what();
    }
}
void ExternalImageTaskController::clearTask() {
    ++generation_;
    poll_.stop();
    if (!request_path_.isEmpty()) {
        settings_.sync();
        if (savedTask(settings_)["request"].toString() == request_path_) {
            settings_.remove(materialTaskSetting);
            settings_.sync();
        }
    }
    probing_ = false;
    waiting_ = false;
    ready_ = false;
    preview_.clear();
    request_ = {};
    imported_ = {};
    request_path_.clear();
    result_path_.clear();
    request_digest_.clear();
    project_path_.clear();
    executable_.clear();
    pid_ = 0;
}
void ExternalImageTaskController::stopWaiting() {
    clearTask();
    error_ = nullptr;
    emit changed();
}
void ExternalImageTaskController::consumed() {
    stopWaiting();
}
