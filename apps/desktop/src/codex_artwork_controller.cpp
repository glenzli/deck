#include "codex_artwork_controller.hpp"
#include "card_kit_controller.hpp"
#include "desktop_backend.hpp"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace {
constexpr qint64 imageLimit = 20 * 1024 * 1024;
constexpr qsizetype lineLimit = 30 * 1024 * 1024;
constexpr int promptLimit = 24 * 1024;
constexpr int startupTimeout = 25 * 1000;
constexpr int generationTimeout = 10 * 60 * 1000;
constexpr auto executableKey = "integrations/codexExecutable";
enum RequestId { Initialize = 1, ListModels, StartThread, StartTurn, Interrupt };

bool executableFile(const QString& path) {
    const QFileInfo file(path);
    return file.isFile() && file.isExecutable();
}

bool saveFile(const QString& path, const QByteArray& bytes) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

QByteArray imageFormat(const QByteArray& bytes, bool pngOnly) {
    if (bytes.isEmpty() || bytes.size() > imageLimit)
        return {};
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    const auto format = reader.format();
    const auto size = reader.size();
    if ((format != "png" && (pngOnly || format != "jpeg")) || size.isEmpty() || size.width() > 4096
        || size.height() > 4096 || reader.read().isNull())
        return {};
    return format;
}

QByteArray readImage(const QString& path) {
    const QFileInfo info(path);
    if (!info.isFile() || info.size() > imageLimit)
        return {};
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.read(imageLimit + 1) : QByteArray{};
}

QJsonObject rpc(int id, const QString& method, const QJsonObject& params) {
    return {{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}};
}

QString modelForArtwork(const QJsonArray& models) {
    QString fallback;
    for (const auto& entry : models) {
        const auto model = entry.toObject();
        const auto name = model.value("model").toString();
        const auto modalities = model.value("inputModalities").toArray();
        if (name.isEmpty()
            || (!modalities.isEmpty()
                && (!modalities.contains("text") || !modalities.contains("image"))))
            continue;
        if (model.value("isDefault").toBool())
            return name;
        if (fallback.isEmpty())
            fallback = name;
    }
    return fallback;
}

QString errorDetail(const QJsonValue& error) {
    const auto detail = error.toObject().value("message").toString();
    const auto nested = QJsonDocument::fromJson(detail.toUtf8())
                            .object()
                            .value("error")
                            .toObject()
                            .value("message")
                            .toString();
    return (nested.isEmpty() ? detail : nested).simplified().left(320);
}
} // namespace

CodexArtworkController::CodexArtworkController(
    DesktopBackend& backend,
    CardKitController& cards,
    const DeckCliClient& cli,
    const QString& settings,
    QObject* parent
)
    : QObject(parent), backend_(backend), cards_(cards), cli_(cli),
      settings_(settings, QSettings::IniFormat) {
    deadline_.setSingleShot(true);
    connect(&backend_, &DesktopBackend::projectChanged, this, &CodexArtworkController::changed);
    connect(&cards_, &CardKitController::documentChanged, this, &CodexArtworkController::changed);
    connect(
        &preview_,
        &QFutureWatcher<Preview>::finished,
        this,
        &CodexArtworkController::finishPreview
    );
    connect(
        &process_,
        &QProcess::readyReadStandardOutput,
        this,
        &CodexArtworkController::readFrames
    );
    connect(&process_, &QProcess::readyReadStandardError, this, [this] {
        process_.readAllStandardError();
    });
    connect(&process_, &QProcess::started, this, [this] {
        if (phase_ == Phase::Connecting)
            send(rpc(
                Initialize,
                "initialize",
                {{"clientInfo", QJsonObject{{"name", "deck"}, {"title", "Deck"}, {"version", "1"}}}}
            ));
    });
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && phase_ == Phase::Connecting)
            fail(tr("Could not start Codex App Server. Check the executable in Deck settings."));
    });
    connect(&process_, &QProcess::finished, this, [this] {
        readFrames();
        if (phase_ == Phase::Stopping) {
            if (renderPending_)
                return;
            phase_ = Phase::Stopped;
            deadline_.stop();
            resetResult();
        } else if (busy() && phase_ != Phase::Rendering) {
            fail(tr("Codex App Server closed before returning an image."));
            return;
        }
        emit changed();
    });
    connect(&deadline_, &QTimer::timeout, this, [this] {
        if (phase_ == Phase::Stopping) {
            phase_ = Phase::Stopped;
            stopServer();
            emit changed();
        } else if (busy()) {
            fail(tr("Codex timed out. You can retry this request."));
        }
    });
}

CodexArtworkController::~CodexArtworkController() {
    if (process_.state() != QProcess::NotRunning) {
        process_.disconnect(this);
        process_.kill();
        process_.waitForFinished(1000);
    }
}

bool CodexArtworkController::busy() const {
    return phase_ >= Phase::Connecting && phase_ <= Phase::Stopping;
}

bool CodexArtworkController::ready() const {
    return phase_ == Phase::Ready;
}

bool CodexArtworkController::targetCurrent() const {
    const auto draft = cards_.draft();
    return !target_.card.isEmpty() && backend_.projectOpen()
           && backend_.projectId() == target_.project && backend_.bundlePath() == target_.path
           && draft.value("artifact_id").toString() == target_.kit
           && draft.value("draft_digest").toString() == target_.digest;
}

bool CodexArtworkController::canApply() const {
    return ready() && targetCurrent() && !cropLimited_;
}

QString CodexArtworkController::executable() const {
    const auto selected = settings_.value(executableKey).toString();
    if (!selected.isEmpty())
        return executableFile(selected) ? selected : QString{};
    const auto path = QStandardPaths::findExecutable("codex");
    if (!path.isEmpty())
        return path;
    for (const auto& fallback :
         {QDir::home().filePath(".local/bin/codex"),
          QString("/opt/homebrew/bin/codex"),
          QString("/usr/local/bin/codex")})
        if (executableFile(fallback))
            return fallback;
    return {};
}

bool CodexArtworkController::setExecutable(const QUrl& file) {
    if (busy())
        return false;
    if (file.isEmpty()) {
        settings_.remove(executableKey);
    } else if (file.isLocalFile() && executableFile(file.toLocalFile())) {
        settings_.setValue(executableKey, file.toLocalFile());
    } else {
        error_ = tr("Choose an executable Codex CLI file.");
        emit changed();
        return false;
    }
    settings_.sync();
    error_.clear();
    emit changed();
    return true;
}

QString CodexArtworkController::status() const {
    switch (phase_) {
    case Phase::Connecting:
    case Phase::FindingModel:
    case Phase::StartingThread:
    case Phase::StartingTurn:
        return tr("Connecting to Codex…");
    case Phase::Generating:
        return tr("Codex is generating an image…");
    case Phase::Rendering:
        return tr("Rendering the candidate in the card frame…");
    case Phase::Stopping:
        return tr("Stopping…");
    case Phase::Cancelled:
        return tr("Generation cancelled.");
    case Phase::Stopped:
        return tr("Stopped waiting for Codex.");
    case Phase::Ready:
        if (!targetCurrent())
            return tr("The saved draft changed. Generate again from the current card.");
        if (cropLimited_)
            return tr(
                "This image exceeds the crop limits for the card. Try different proportions."
            );
        return tr("Review how the candidate fits inside the frame.");
    default:
        return {};
    }
}

QUrl CodexArtworkController::imageSource() const {
    return ready() ? QUrl::fromLocalFile(png_) : QUrl{};
}

QUrl CodexArtworkController::cardSource() const {
    return ready() ? QUrl::fromLocalFile(svg_) : QUrl{};
}

QString CodexArtworkController::makePrompt(const QVariantMap& details) const {
    const auto stage = details.value("stage").toString().trimmed();
    const auto level = stage.normalized(QString::NormalizationForm_KC).toUpper();
    const auto name = details.value("name").toString();
    const auto alternate = details.value("alternate").toString().trimmed();
    QStringList lines{
        tr("Generate one standalone illustration for this card. Keep the image free of lettering, "
           "numbers, logos, and card borders."),
        tr("Subject: %1").arg(alternate.isEmpty() ? name : name + " (" + alternate + ")")
    };
    if (!stage.isEmpty())
        lines << tr("Stage: %1").arg(stage);
    const auto window = details.value("window").toMap();
    const auto width = window.value("width").toDouble();
    const auto height = window.value("height").toDouble();
    if (width > 0 && height > 0)
        lines << tr("Match the image window aspect ratio, %1 wide to %2 high.")
                     .arg(width, 0, 'g', 5)
                     .arg(height, 0, 'g', 5);
    lines << tr(
        "Center the subject and the main action. Leave breathing room for the frame and keep "
        "important features away from the top corners."
    );
    QString scale;
    if (level == QStringLiteral("幼年期I") || level == "BABY I" || level == "FRESH")
        scale = "68–72%";
    else if (level == QStringLiteral("幼年期II") || level == "BABY II" || level == "IN-TRAINING")
        scale = "73–77%";
    else if (level == QStringLiteral("成长期") || level == "ROOKIE")
        scale = "78–82%";
    else if (
        level == QStringLiteral("成熟期") || level == QStringLiteral("完全体")
        || level == QStringLiteral("究极体") || level == "CHAMPION" || level == "ULTIMATE"
        || level == "MEGA"
    )
        scale = "84–88%";
    if (!scale.isEmpty())
        lines << tr("Frame the full silhouette at about %1 of the artwork window along its longest "
                    "relative dimension. Keep ears, limbs, and tails clear of the frame.")
                     .arg(scale);
    for (const auto& key : {"brief", "style", "direction"}) {
        const auto value = details.value(key).toString().trimmed();
        if (!value.isEmpty())
            lines << value;
    }
    return lines.join("\n\n");
}

bool CodexArtworkController::start(
    const QString& cardId,
    const QString& prompt,
    const QUrl& reference
) {
    if (busy() || process_.state() != QProcess::NotRunning)
        return false;
    resetResult();
    const auto program = executable();
    if (program.isEmpty()) {
        fail(tr("Install Codex CLI or choose its executable in Deck settings."));
        return false;
    }
    if (prompt.trimmed().isEmpty() || prompt.toUtf8().size() > promptLimit) {
        fail(tr("Enter an image prompt of up to 24 KiB."));
        return false;
    }
    const auto draft = cards_.draft();
    target_ = {
        backend_.projectId(),
        backend_.bundlePath(),
        draft.value("artifact_id").toString(),
        draft.value("draft_digest").toString(),
        cardId
    };
    const auto composition = draft.value("composition").toMap();
    const auto cards = composition.value("cards").toList();
    const bool hasCard = std::any_of(cards.begin(), cards.end(), [&cardId](const QVariant& card) {
        return card.toMap().value("id").toString() == cardId;
    });
    if (target_.kit.isEmpty() || target_.digest.isEmpty() || !targetCurrent() || !hasCard) {
        fail(tr("Save and select a card before generating its artwork."));
        return false;
    }
    session_ = std::make_shared<QTemporaryDir>(QDir::temp().filePath("deck-codex-XXXXXX"));
    if (!session_->isValid() || !QDir(session_->path()).mkdir("input")) {
        fail(tr("Could not create a temporary Codex workspace."));
        return false;
    }
    const auto work = session_->filePath("input");
    input_ = QJsonArray{
        QJsonObject{{"type", "text"}, {"text", prompt}, {"text_elements", QJsonArray{}}}
    };
    if (!reference.isEmpty()) {
        const auto data =
            reference.isLocalFile() ? readImage(reference.toLocalFile()) : QByteArray{};
        const auto format = imageFormat(data, false);
        const auto path = QDir(work).filePath("reference." + QString::fromLatin1(format));
        if (format.isEmpty() || !saveFile(path, data)) {
            fail(
                tr("Choose a readable PNG or JPEG reference up to 20 MiB and 4096 pixels per side.")
            );
            return false;
        }
        input_.append(QJsonObject{{"type", "localImage"}, {"path", path}});
    }
    process_.setWorkingDirectory(work);
    process_.setProgram(program);
    process_.setArguments(
        {"--enable",
         "image_generation",
         "--disable",
         "shell_tool",
         "--disable",
         "multi_agent",
         "--disable",
         "plugins",
         "-c",
         "mcp_servers={}",
         "-c",
         "web_search=\"disabled\"",
         "app-server",
         "--listen",
         "stdio://"}
    );
    phase_ = Phase::Connecting;
    deadline_.start(startupTimeout);
    process_.start();
    emit changed();
    return true;
}

void CodexArtworkController::resetResult() {
    session_.reset();
    target_ = {};
    input_ = {};
    imported_.clear();
    buffer_.clear();
    candidateHash_.clear();
    thread_.clear();
    turn_.clear();
    item_.clear();
    png_.clear();
    svg_.clear();
    error_.clear();
    cropLimited_ = false;
}

void CodexArtworkController::stopServer() {
    deadline_.stop();
    if (process_.state() != QProcess::NotRunning)
        process_.kill();
}

void CodexArtworkController::fail(const QString& message) {
    phase_ = Phase::Failed;
    stopServer();
    resetResult();
    error_ = message;
    emit changed();
}

void CodexArtworkController::cancel() {
    if (!busy() || phase_ == Phase::Stopping)
        return;
    if (phase_ == Phase::Rendering) {
        phase_ = Phase::Stopping;
    } else if (turn_.isEmpty() || process_.state() != QProcess::Running) {
        phase_ = Phase::Stopped;
        stopServer();
        resetResult();
    } else {
        phase_ = Phase::Stopping;
        send(rpc(Interrupt, "turn/interrupt", {{"threadId", thread_}, {"turnId", turn_}}));
        deadline_.start(2500);
    }
    emit changed();
}

void CodexArtworkController::discard() {
    if (busy()) {
        cancel();
        return;
    }
    resetResult();
    phase_ = Phase::Idle;
    emit changed();
}

void CodexArtworkController::send(const QJsonObject& message) {
    process_.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
}

void CodexArtworkController::readFrames() {
    const auto chunk = process_.readAllStandardOutput();
    if (!busy() || renderPending_)
        return;
    for (qsizetype start = 0; start < chunk.size();) {
        const auto newline = chunk.indexOf('\n', start);
        const auto end = newline < 0 ? chunk.size() : newline;
        if (buffer_.size() + end - start > lineLimit) {
            fail(tr("Codex returned a message larger than Deck can load."));
            return;
        }
        buffer_.append(chunk.constData() + start, end - start);
        if (newline < 0)
            return;
        start = end + 1;
        const auto line = std::exchange(buffer_, QByteArray{});
        if (line.trimmed().isEmpty())
            continue;
        const auto document = QJsonDocument::fromJson(line);
        if (!document.isObject()) {
            fail(tr("Codex App Server returned an invalid response."));
            return;
        }
        handleFrame(document.object());
        if (!busy() || phase_ == Phase::Rendering)
            return;
    }
}

void CodexArtworkController::handleResponse(const QJsonObject& message) {
    const int id = message.value("id").toInt();
    if (!((id == Initialize && phase_ == Phase::Connecting)
          || (id == ListModels && phase_ == Phase::FindingModel)
          || (id == StartThread && phase_ == Phase::StartingThread)
          || (id == StartTurn && phase_ == Phase::StartingTurn)))
        return;
    if (!message.value("result").isObject()) {
        const auto detail = errorDetail(message.value("error"));
        fail(detail.isEmpty() ? tr("Codex could not start this image request.") : detail);
        return;
    }
    const auto result = message.value("result").toObject();
    if (id == Initialize) {
        phase_ = Phase::FindingModel;
        deadline_.start(startupTimeout);
        send({{"jsonrpc", "2.0"}, {"method", "initialized"}});
        send(rpc(ListModels, "model/list", {{"limit", 40}, {"includeHidden", false}}));
    } else if (id == ListModels) {
        const auto model = modelForArtwork(result.value("data").toArray());
        if (model.isEmpty()) {
            fail(tr("Codex did not list an available model that accepts image references."));
            return;
        }
        phase_ = Phase::StartingThread;
        deadline_.start(startupTimeout);
        send(
            rpc(StartThread,
                "thread/start",
                {{"ephemeral", true},
                 {"model", model},
                 {"cwd", process_.workingDirectory()},
                 {"approvalPolicy", "never"},
                 {"sandbox", "read-only"},
                 {"developerInstructions",
                  "Generate exactly one image with the image generation tool. "
                  "Use only the supplied image brief and optional image reference. "
                  "Do not inspect local files or use other tools."}})
        );
    } else if (id == StartThread) {
        thread_ = result.value("thread").toObject().value("id").toString();
        if (thread_.isEmpty()) {
            fail(tr("Codex did not create an image task."));
            return;
        }
        phase_ = Phase::StartingTurn;
        deadline_.start(startupTimeout);
        send(
            rpc(StartTurn,
                "turn/start",
                {{"threadId", thread_},
                 {"input", input_},
                 {"approvalPolicy", "never"},
                 {"sandboxPolicy", QJsonObject{{"type", "readOnly"}, {"networkAccess", false}}}})
        );
    } else {
        turn_ = result.value("turn").toObject().value("id").toString();
        if (turn_.isEmpty()) {
            fail(tr("Codex did not start an image turn."));
            return;
        }
        phase_ = Phase::Generating;
        deadline_.start(generationTimeout);
    }
    emit changed();
}

void CodexArtworkController::handleFrame(const QJsonObject& message) {
    const auto method = message.value("method").toString();
    if (message.contains("id")) {
        if (method.isEmpty()) {
            handleResponse(message);
        } else {
            send(
                {{"jsonrpc", "2.0"},
                 {"id", message.value("id")},
                 {"error",
                  QJsonObject{
                      {"code", -32601},
                      {"message", "Deck only supports image generation"}
                  }}}
            );
        }
        return;
    }
    const auto parameters = message.value("params").toObject();
    if (turn_.isEmpty() || parameters.value("threadId").toString() != thread_)
        return;
    if (method == "item/completed" && phase_ == Phase::Generating
        && parameters.value("turnId").toString() == turn_) {
        const auto item = parameters.value("item").toObject();
        const auto failure = item.value("failure");
        if (item.value("type") == "imageGeneration" && item.value("status") == "completed"
            && (failure.isUndefined() || failure.isNull()) && !saveCandidate(item))
            return;
    }
    if (method != "turn/completed")
        return;
    const auto turn = parameters.value("turn").toObject();
    if (turn.value("id").toString() != turn_)
        return;
    const auto status = turn.value("status").toString();
    if (phase_ == Phase::Stopping || status == "interrupted") {
        phase_ = status == "interrupted" ? Phase::Cancelled : Phase::Stopped;
        stopServer();
        resetResult();
        emit changed();
    } else if (status != "completed") {
        const auto detail = errorDetail(turn.value("error"));
        fail(detail.isEmpty() ? tr("Codex could not finish this image request.") : detail);
    } else if (png_.isEmpty()) {
        fail(tr("Codex finished without returning an image. Try a more direct image prompt."));
    } else {
        renderCandidate();
    }
}

bool CodexArtworkController::saveCandidate(const QJsonObject& item) {
    const auto id = item.value("id").toString();
    if (!item_.isEmpty()) {
        if (id == item_)
            return true;
        fail(tr("Codex returned more than one image. Ask for a single illustration."));
        return false;
    }
    const auto encoded = item.value("result").toString();
    if (id.isEmpty() || encoded.isEmpty() || encoded.size() > 4 * ((imageLimit + 2) / 3)) {
        fail(tr("Codex returned an empty or oversized image."));
        return false;
    }
    const auto decoded =
        QByteArray::fromBase64Encoding(encoded.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    const auto path = session_->filePath("codex-" + target_.card + ".png");
    if (!decoded || imageFormat(decoded.decoded, true).isEmpty()
        || !saveFile(path, decoded.decoded)) {
        fail(tr("Codex did not return a readable PNG within Deck’s image limits."));
        return false;
    }
    item_ = id;
    png_ = path;
    candidateHash_ = QCryptographicHash::hash(decoded.decoded, QCryptographicHash::Sha256);
    return true;
}

void CodexArtworkController::renderCandidate() {
    if (!targetCurrent()) {
        fail(tr("The saved draft changed. Generate again from the current card."));
        return;
    }
    const auto request = session_->filePath("preview.json");
    const QJsonObject details{
        {"artifact_id", target_.kit},
        {"draft_digest", target_.digest},
        {"card_id", target_.card},
        {"png", png_}
    };
    if (!saveFile(request, QJsonDocument(details).toJson(QJsonDocument::Compact))) {
        fail(tr("Could not prepare the candidate card preview."));
        return;
    }
    phase_ = Phase::Rendering;
    renderPending_ = true;
    stopServer();
    svg_ = session_->filePath("card-preview.svg");
    preview_.setFuture(
        QtConcurrent::run(
            [cli = cli_, project = target_.path, request, svg = svg_, keepFiles = session_] {
                try {
                    if (!keepFiles->isValid())
                        return Preview{};
                    const auto result = cli.run({"preview-artwork", project, request}, 15000);
                    const auto bytes = result.value("svg").toString().toUtf8();
                    return Preview{
                        !bytes.isEmpty() && saveFile(svg, bytes),
                        result.value("crop_limited").toBool()
                    };
                } catch (const std::exception&) {
                    return Preview{};
                }
            }
        )
    );
    emit changed();
}

void CodexArtworkController::finishPreview() {
    renderPending_ = false;
    if (phase_ == Phase::Stopping) {
        phase_ = Phase::Stopped;
        resetResult();
    } else if (phase_ == Phase::Rendering) {
        const auto result = preview_.result();
        if (!result.rendered) {
            fail(tr(
                "Could not render this candidate in the saved card. Check the layout and try again."
            ));
            return;
        }
        cropLimited_ = result.cropLimited;
        phase_ = Phase::Ready;
    }
    emit changed();
}

bool CodexArtworkController::apply() {
    if (!canApply())
        return false;
    if (imported_.isEmpty()) {
        const auto bytes = readImage(png_);
        if (bytes.isEmpty()
            || QCryptographicHash::hash(bytes, QCryptographicHash::Sha256) != candidateHash_) {
            error_ = tr("The temporary image changed. Generate a fresh candidate.");
            emit changed();
            return false;
        }
        const auto request = session_->filePath("import.json");
        const QJsonObject details{
            {"name", QFileInfo(png_).completeBaseName()},
            {"path", png_},
            {"target",
             QJsonObject{
                 {"artifact_id", target_.kit},
                 {"draft_digest", target_.digest},
                 {"card_id", target_.card}
             }}
        };
        try {
            if (!saveFile(request, QJsonDocument(details).toJson(QJsonDocument::Compact)))
                throw std::runtime_error("could not prepare raster import");
            const auto result = cli_.run({"import-raster", target_.path, request});
            imported_ = result.value("source").toObject().toVariantMap();
        } catch (const std::exception&) {
            error_ = tr("Could not import the candidate image. You can try again.");
            emit changed();
            return false;
        }
    }
    if (imported_.value("artifact_id").toString().isEmpty()
        || imported_.value("revision_id").toString().isEmpty()
        || !backend_.openProject(QUrl::fromLocalFile(target_.path))) {
        error_ = tr("The candidate was imported. Select it from Images in this project.");
        emit changed();
        return false;
    }
    if (!targetCurrent())
        return false;
    auto composition = cards_.draft().value("composition").toMap();
    auto cards = composition.value("cards").toList();
    for (auto& row : cards) {
        auto card = row.toMap();
        if (card.value("id").toString() != target_.card)
            continue;
        card.insert("artwork", imported_);
        row = card;
        composition.insert("cards", cards);
        if (!cards_.save(composition)) {
            error_ = cards_.error();
            emit changed();
            return false;
        }
        discard();
        return true;
    }
    return false;
}
