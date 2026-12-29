#include "deck_native_smoke.hpp"
#include "card_block_workflow_smoke.hpp"
#include "card_chat_workflow_smoke.hpp"
#include "card_draft_assistant_smoke.hpp"
#include "card_kit_controller.hpp"
#include "card_layout_preset_store.hpp"
#include "card_layout_workflow_smoke.hpp"
#include "card_print_controller.hpp"
#include "card_print_export.hpp"
#include "codex_artwork_controller.hpp"
#include "codex_chat_controller.hpp"
#include "codex_chat_input.hpp"
#include "codex_chat_smoke.hpp"
#include "codex_cli_settings.hpp"
#include "codex_conversation_store_smoke.hpp"
#include "deck_cli_client.hpp"
#include "deck_document_controller.hpp"
#include "desktop_backend.hpp"
#include "ui_preferences.hpp"
#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFont>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QInputMethodEvent>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMouseEvent>
#include <QPainter>
#include <QProcess>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QStandardPaths>
#include <QSvgRenderer>
#include <QTimer>
#include <QtGui/qtestsupport_gui.h>
#if __has_include(<QtTest/qtestkeyboard.h>)
#include <QtTest/qtestkeyboard.h>
#endif
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <stdexcept>
namespace {
QString sha256(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file))
        return {};
    return QString::fromLatin1(hash.result().toHex());
}
void require(bool value, const char* message) {
    if (!value)
        throw std::runtime_error(message);
}
void verifyDashedCutGuides(const card_print::Document& document) {
    auto isolated = document;
    for (auto it = isolated.cards.begin(); it != isolated.cards.end(); ++it)
        it.value() = QByteArrayLiteral(
            "<svg xmlns='http://www.w3.org/2000/svg' width='100' height='100'>"
            "<rect width='100' height='100' fill='white'/></svg>"
        );
    const auto image = card_print::preview(isolated, 0);
    int inkPixels = 0;
    for (int y = 0; y < image.height(); ++y) {
        require(image.pixelColor(image.width() - 1, y) == Qt::white, "rounded paper edge is white");
        for (int x = 0; x < image.width(); ++x) {
            const auto pixel = image.pixelColor(x, y);
            require(pixel.red() >= 130, "cut guides remain light rather than solid black");
            if (pixel.red() < 245)
                ++inkPixels;
        }
    }
    require(inkPixels > 100, "light cut guides are visible on paper");
    const auto line = isolated.pages.first().crop_marks.first();
    const auto scale = 1200. / std::max(document.sheet_mm.width(), document.sheet_mm.height());
    const auto samples = int(line.length() * scale);
    int drawn = 0, breaks = 0;
    for (int i = 1; i < samples; ++i) {
        const auto point = line.pointAt(double(i) / samples) * scale;
        const auto pixel = image.pixelColor(
            qBound(0, qRound(point.x()), image.width() - 1),
            qBound(0, qRound(point.y()), image.height() - 1)
        );
        if (pixel.red() < 245)
            ++drawn;
        if (pixel.red() > 250)
            ++breaks;
    }
    require(drawn > 2 && breaks > 2, "cut guides contain both dashes and paper breaks");
}
void settle(int milliseconds = 100) {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}
bool wait(const std::function<bool()>& done, int limit = 45000) {
    QElapsedTimer elapsed;
    elapsed.start();
    while (!done() && elapsed.elapsed() < limit)
        settle(20);
    return done();
}
QVariant evaluate(QObject& owner, const QString& script) {
    QQmlExpression expression(QQmlEngine::contextForObject(&owner), &owner, script);
    const auto result = expression.evaluate();
    if (expression.hasError())
        throw std::runtime_error(expression.error().toString().toStdString());
    QCoreApplication::processEvents();
    return result;
}
QVariant value(QObject& owner, const char* name) {
    const auto result = owner.property(name);
    return result.canConvert<QJSValue>() ? result.value<QJSValue>().toVariant() : result;
}
QString literal(const QString& input) {
    const auto json = QJsonDocument(QJsonArray{input}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(json.mid(1, json.size() - 2));
}
QQuickItem* visualChild(QQuickItem* owner, const QString& name) {
    if (!owner)
        return nullptr;
    if (owner->objectName() == name)
        return owner;
    for (auto* item : owner->childItems())
        if (auto* found = visualChild(item, name))
            return found;
    return nullptr;
}
QObject& child(QObject& owner, const char* name) {
    QObject* found = owner.findChild<QObject*>(QString::fromLatin1(name));
    if (!found) {
        auto* window = qobject_cast<QQuickWindow*>(&owner);
        found = visualChild(
            window ? window->contentItem() : qobject_cast<QQuickItem*>(&owner),
            QString::fromLatin1(name)
        );
    }
    require(found, name);
    return *found;
}
QJsonObject
verifyIcon(QObject& button, QQuickWindow& window, const QImage& capture, const QString& evidence) {
    auto* hitArea = qobject_cast<QQuickItem*>(&button);
    auto* glyph = qobject_cast<QQuickItem*>(&child(button, "buttonIcon"));
    const auto size = button.property("iconSize").toInt();
    require(
        hitArea && glyph && glyph->width() == size && glyph->height() == size
            && hitArea->width() >= size + 10 && hitArea->height() >= size + 10,
        "fixed-size icon leaves a generous hit area without stretching"
    );
    const auto scale = double(capture.width()) / window.width();
    const auto logical = glyph->mapRectToScene(glyph->boundingRect());
    const QRectF pixels(
        logical.x() * scale,
        logical.y() * scale,
        logical.width() * scale,
        logical.height() * scale
    );
    const auto bounds = pixels.toAlignedRect();
    const auto backgroundPoint = hitArea->mapToScene(QPointF(2, hitArea->height() / 2));
    const auto background = capture.pixelColor(
        qRound(backgroundPoint.x() * scale),
        qRound(backgroundPoint.y() * scale)
    );
    QImage reference(bounds.size(), QImage::Format_ARGB32_Premultiplied);
    reference.fill(Qt::transparent);
    const auto source =
        QQmlEngine::contextForObject(glyph)->resolvedUrl(glyph->property("source").toUrl());
    QSvgRenderer renderer(":" + source.path());
    require(renderer.isValid(), "toolbar icon is a packaged vector");
    {
        QPainter painter(&reference);
        painter.setRenderHint(QPainter::Antialiasing);
        renderer.render(&painter, pixels.translated(-bounds.topLeft()));
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(reference.rect(), glyph->property("color").value<QColor>());
    }
    QImage expected(bounds.size(), QImage::Format_ARGB32_Premultiplied);
    expected.fill(background);
    {
        QPainter painter(&expected);
        painter.drawImage(0, 0, reference);
    }
    // Compare actual pixels to a direct SVG render at the window's physical scale.
    // This detects clipped, stretched or low-resolution cached icon artwork.
    double error = 0;
    for (int y = 0; y < bounds.height(); ++y)
        for (int x = 0; x < bounds.width(); ++x) {
            const auto actual = capture.pixelColor(bounds.x() + x, bounds.y() + y);
            const auto wanted = expected.pixelColor(x, y);
            error +=
                (std::abs(actual.red() - wanted.red()) + std::abs(actual.green() - wanted.green())
                 + std::abs(actual.blue() - wanted.blue()))
                / 3.0;
        }
    error /= bounds.width() * bounds.height();
    if (error >= 6) {
        capture.copy(bounds).save(QDir(evidence).filePath("icon-actual.png"));
        expected.save(QDir(evidence).filePath("icon-expected.png"));
        throw std::runtime_error(
            QString("Icon %1 at %2x (source DPR %3) differs from the native SVG render: %4")
                .arg(button.objectName())
                .arg(scale)
                .arg(glyph->property("pixelRatio").toDouble())
                .arg(error)
                .toStdString()
        );
    }
    return {
        {"control", button.objectName()},
        {"glyph_size", size},
        {"pixel_ratio", scale},
        {"mean_pixel_error", error}
    };
}
void click(QQuickWindow& window, QObject& control, int settleMs = 80,
           Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    auto* item = qobject_cast<QQuickItem*>(&control);
    if (!item || !item->isVisible() || !item->isEnabled())
        throw std::runtime_error(
            (QStringLiteral("visible interactive control: ") + control.objectName()).toStdString()
        );
    const auto position = item->mapToScene(item->boundingRect().center());
    require(
        QRectF(0, 0, window.width(), window.height()).contains(position),
        "interaction within window"
    );
    const auto global = window.mapToGlobal(position.toPoint());
    QMouseEvent
        move(QEvent::MouseMove, position, global, Qt::NoButton, Qt::NoButton, modifiers);
    QCoreApplication::sendEvent(&window, &move);
    QMouseEvent press(
        QEvent::MouseButtonPress,
        position,
        global,
        Qt::LeftButton,
        Qt::LeftButton,
        modifiers
    );
    QCoreApplication::sendEvent(&window, &press);
    QMouseEvent release(
        QEvent::MouseButtonRelease,
        position,
        global,
        Qt::LeftButton,
        Qt::NoButton,
        modifiers
    );
    QCoreApplication::sendEvent(&window, &release);
    if (settleMs)
        settle(settleMs);
}
int visibleButtons(QQuickItem* item, QQuickWindow& window) {
    if (!item || !item->isVisible())
        return 0;
    int count = item->metaObject()->indexOfSignal("clicked()") >= 0 && item->width() > 0
                        && item->height() > 0
                        && QRectF(0, 0, window.width(), window.height())
                               .intersects(item->mapRectToScene(item->boundingRect()))
                    ? 1
                    : 0;
    for (auto* child : item->childItems())
        count += visibleButtons(child, window);
    return count;
}
void write(const QString& path, const QJsonObject& object) {
    QFile file(path);
    require(file.open(QIODevice::WriteOnly), "evidence file");
    file.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
}
#if defined(Q_OS_UNIX)
void verifyCodexArtwork(
    QObject& root, QQuickWindow& window, CodexArtworkController& codex,
    CardKitController& cards, DesktopBackend& backend, const DeckCliClient& cli, const QDir& folder
) {
    QFile server(folder.filePath("codex-fixture"));
    const QByteArray script = R"python(#!/usr/bin/env python3
import base64, json, pathlib, re, struct, sys, time, zlib

def send(message, fragmented=False):
    data = (json.dumps(message) + "\n").encode()
    if fragmented:
        sys.stdout.buffer.write(data[:37])
        sys.stdout.flush()
        time.sleep(0.05)
        data = data[37:]
    sys.stdout.buffer.write(data)
    sys.stdout.flush()

def notify(method, **params):
    send({"method": method, "params": params}, fragmented=method == "item/completed")

def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

def picture():
    header = struct.pack(">IIBBBBB", 120, 70, 8, 2, 0, 0, 0)
    pixels = (b"\0" + bytes((90, 154, 106)) * 120) * 70
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(pixels)) + chunk(b"IEND", b"")

assert sys.argv[1:4] == ["app-server", "--listen", "stdio://"]
root = pathlib.Path(__file__).resolve().parent
cwd = pathlib.Path.cwd()
assert cwd.name == "input" and cwd.parent.name.startswith("deck-codex-")
overrides = sys.argv[5::2]
features = dict(arg[9:].split("=") for arg in overrides if arg.startswith("features."))
features = {key: enabled == "true" for key, enabled in features.items()}
assert features["image_generation"] and not any(features[key] for key in ("shell_tool", "unified_exec", "plugins", "hooks", "multi_agent", "apps"))
profile = next(re.match(r"permissions=\{(deck_artwork_[a-f0-9]+)=", arg).group(1)
               for arg in overrides if arg.startswith("permissions="))
mcp_override = 'mcp_servers={"unrelated.fixture"={enabled=false}}'
isolated = mcp_override in overrides
completed = False
fallback = (root / "fallback-model").exists()
selected_model, selected_effort = ("gpt-6.3-astra", "max") if fallback else ("gpt-6.2-sol", "high")

def model(name, efforts, default, is_default=False, hidden=False):
    return {"model": name, "isDefault": is_default, "hidden": hidden, "inputModalities": ["text", "image"],
            "supportedReasoningEfforts": [{"reasoningEffort": effort} for effort in efforts],
            "defaultReasoningEffort": default}

for line in sys.stdin:
    request = json.loads(line)
    method = request["method"]
    params = request.get("params", {})
    if method == "initialize":
        assert params["clientInfo"]["name"] == "deck" and params["capabilities"]["experimentalApi"]
        send({"id": request["id"], "result": {}})
    elif method == "config/read":
        assert pathlib.Path(params["cwd"]) == cwd and params["includeLayers"] is False
        send({"id": request["id"], "result": {"config": {
            "approval_policy": "never", "sandbox_mode": "read-only", "web_search": "disabled",
            "features": features, "plugins": {"_default": {"enabled": False}}, "project_doc_max_bytes": 0,
            "permissions": {profile: {"filesystem": {":minimal": "read"}, "network": {"enabled": False}}},
            "mcp_servers": {"unrelated.fixture": {"enabled": not isolated}},
        }}})
    elif method == "account/read":
        assert isolated and params["refreshToken"] is False
        send({"id": request["id"], "result": {"requiresOpenaiAuth": True, "account": {"type": "chatgpt"}}})
    elif method == "model/list":
        assert params["includeHidden"] and isolated
        if not params.get("cursor"):
            page = [model("gpt-6.3-astra", ["high", "max"], "max", is_default=True)]
            send({"id": request["id"], "result": {"data": page, "nextCursor": "fixture-sol"}})
        else:
            assert params["cursor"] == "fixture-sol"
            efforts = ["low", "max"] if fallback else ["low", "high", "max"]
            page = [model("gpt-6.2-sol", efforts, "low", hidden=True)]
            send({"id": request["id"], "result": {"data": page, "nextCursor": None}})
    elif method == "thread/start":
        assert isolated and params["ephemeral"] and params["permissions"] == profile
        assert params["approvalPolicy"] == "never" and params["model"] == selected_model
        assert params["config"]["model_reasoning_effort"] == selected_effort
        assert params["allowProviderModelFallback"] is False
        assert params["dynamicTools"] == params["environments"] == params["runtimeWorkspaceRoots"] == []
        assert pathlib.Path(params["cwd"]) == cwd
        send({"id": request["id"], "result": {
            "thread": {"id": "fixture-thread", "ephemeral": True}, "cwd": str(cwd),
            "model": selected_model, "reasoningEffort": selected_effort, "approvalPolicy": "never",
            "activePermissionProfile": {"id": profile},
            "instructionSources": [str(cwd / "external.md")] if (root / "foreign-instruction").exists() else [],
            "sandbox": {"type": "readOnly", "networkAccess": False},
        }})
    elif method == "turn/start":
        assert not (root / "foreign-instruction").exists(), "unverified thread received a prompt"
        assert params["threadId"] == "fixture-thread" and params["approvalPolicy"] == "never"
        assert "sandboxPolicy" not in params and params["model"] == selected_model and params["effort"] == selected_effort
        prompt = params["input"][0]["text"]
        if prompt.startswith("chat use two references"):
            references = params["input"][1:]
            assert len(references) == 2 and all(image["type"] == "localImage" for image in references)
            paths = [pathlib.Path(reference["path"]).resolve() for reference in references]
            assert all(path.parent == cwd for path in paths) and paths[0] != paths[1]
            assert [path.read_bytes() for path in paths] == [
                (root / "attached-reference.png").read_bytes(), (root / "art-c.png").read_bytes()]
        elif prompt.startswith("chat use deck style"):
            references = params["input"][1:]
            assert len(references) == 2 and all(image["type"] == "localImage" for image in references)
            original, style = [pathlib.Path(reference["path"]).resolve() for reference in references]
            assert original.parent == style.parent == cwd and original.suffix == ".png" and style.suffix == ".jpg"
            assert struct.unpack(">II", original.read_bytes()[16:24]) == (64, 64)
            assert style.read_bytes() == (root.parent / "chat-workflow" / "peer-style-preview.jpg").read_bytes()
            assert "last 1 supplied image(s) only as style references" in prompt
        elif prompt.startswith(("generate one woodland illustration", "chat use current original", "chat use attachment")):
            reference = params["input"][1]
            assert reference["type"] == "localImage" and len(params["input"]) == 2
            path = pathlib.Path(reference["path"]).resolve()
            assert path.parent == cwd and [path] == list(cwd.iterdir())
            expected = root / ("pinned-reference.png" if prompt.startswith("chat use current original")
                               else "attached-reference.png" if prompt.startswith("chat use attachment") else "art-c.png")
            assert path.read_bytes() == expected.read_bytes()
        else:
            assert len(params["input"]) == 1 and not any(cwd.iterdir())
        send({"id": request["id"], "result": {"turn": {"id": "fixture-turn"}}})
        if prompt.startswith("wait for cancel"):
            continue
        item = {"id": "art", "type": "imageGeneration", "status": "completed",
                "savedPath": "/unused-reported-path", "result": "invalid"}
        notify("item/completed", threadId="wrong-thread", turnId="fixture-turn", item=item)
        if prompt.startswith("generate one woodland illustration"):
            item["result"] = base64.b64encode(picture()).decode()
        elif not prompt.startswith("return damaged image"):
            item["fileId"] = "fixture-generated-image"
        notify("item/completed", threadId="fixture-thread", turnId="fixture-turn", item=item)
        notify("turn/completed", threadId="fixture-thread", turn={"id": "fixture-turn", "status": "completed"})
        completed = True
    elif method == "thread/images/read":
        assert completed and params == {"threadId": "fixture-thread", "turnId": "fixture-turn", "itemId": "art", "index": 0}
        send({"id": request["id"], "result": {"result": base64.b64encode(picture()).decode()}})
    elif method == "turn/interrupt":
        assert params == {"threadId": "fixture-thread", "turnId": "fixture-turn"}
        send({"id": request["id"], "result": {}})
        notify("turn/completed", threadId="fixture-thread", turn={"id": "fixture-turn", "status": "interrupted"})
)python";
    require(server.open(QIODevice::WriteOnly) && server.write(script) == script.size(), "write Codex fixture");
    server.close();
    require(server.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner)
                && codex.setExecutable(QUrl::fromLocalFile(server.fileName())),
            "configure the local App Server fixture");
    const auto before = cards.draft();
    const auto accepted = cards.source();
    auto materials = backend.artifacts();
    auto& workspace = child(root, "cardKitWorkspace");
    auto& conversation = child(root, "deckCodexChatPanel");
    auto& prompt = child(root, "deckCodexChatPrompt");
    const auto firstCard = before.value("composition").toMap().value("cards").toList().first().toMap();
    const auto cardId = firstCard.value("id").toString();
    conversation.setProperty("scope", "all");
    prompt.setProperty("text", "Keep this unsent artwork direction.");
    click(window, child(root, "deckGenerateWithCodex"));
    require(wait([&] { return conversation.property("promptFocused").toBool(); }, 2000)
                && conversation.property("open").toBool() && conversation.property("scope") == "current"
                && conversation.property("currentCardId") == cardId
                && prompt.property("text") == "Keep this unsent artwork direction."
                && !codex.busy() && cards.draft() == before
                && !root.findChild<QObject*>("deckCodexArtworkDialog"),
            "the artwork button targets the current card in Chat without sending or replacing the composer");
    prompt.setProperty("text", "");
    evaluate(workspace, "toggleCodexChat()");
    const auto brief = evaluate(workspace, "artworkBrief()").toString();
    require(brief.contains("山 & 河") && brief.contains("68–72%")
                && brief.contains("570") && brief.contains("620"),
            "the artwork brief still includes the bound title and actual artwork ratio");
    require(codex.start(cardId, "return damaged image", {}), "start the damaged-image fixture");
    require(wait([&] {
                return !codex.busy() && codex.error().contains("readable PNG");
            }, 5000)
                && !codex.ready() && cards.draft() == before && backend.artifacts() == materials,
            "damaged results cannot become card candidates or project materials");
    require(codex.start(cardId, "wait for cancel", {}), "start the cancellation fixture");
    require(wait([&] { return codex.status().contains("generating", Qt::CaseInsensitive); }, 5000),
            "the App Server turn reaches image generation");
    codex.cancel();
    require(wait([&] { return !codex.busy(); }, 5000) && !codex.ready() && codex.error().isEmpty()
                && cards.draft() == before,
            "interrupting a generation never updates the draft");
    const auto oldPin = firstCard.value("artwork").toMap();
    const auto asset = oldPin.value("artifact_id").toString();
    const auto digest = before.value("draft_digest").toString();
    const auto referenceRequest = folder.filePath("codex-historical-artwork.json");
    write(referenceRequest, {
        {"project_id", backend.projectId()},
        {"target", QJsonObject{{"artifact_id", before.value("artifact_id").toString()},
                               {"draft_digest", digest}, {"card_id", cardId}}}
    });
    const auto png = QByteArray::fromBase64(
        cli.run({"artwork-reference", backend.bundlePath(), referenceRequest})["png"].toString().toLatin1()
    );
    QFile reference(folder.filePath("pinned-reference.png"));
    require(!png.isEmpty() && reference.open(QIODevice::WriteOnly) && reference.write(png) == png.size(),
            "capture the exact historical artwork bytes");
    reference.close();
    {
        auto session = deck::desktop::open_desktop_session(backend.bundlePath().toStdString());
        session->session_crop_raster(asset.toStdString(), oldPin.value("revision_id").toString().toStdString(),
                                     0, 0, 80, 70);
    }
    require(backend.openProject(QUrl::fromLocalFile(backend.bundlePath())),
            "refresh the accepted material head from the Deck session");
    materials = backend.artifacts();
    require(std::any_of(materials.cbegin(), materials.cend(), [&asset, &oldPin](const QVariant& entry) {
                const auto material = entry.toMap();
                return material.value("id").toString() == asset
                       && material.value("acceptedRevisionId") != oldPin.value("revision_id");
            }) && cards.draft() == before,
            "the card retains its old raster pin after the image head advances");
    require(!codex.startFromChat("stale-draft", cardId, "stale", "never send", "current", {})
                && codex.chatRequestId() == "stale-draft" && codex.error().contains("saved draft changed"),
            "reject a stale chat target before starting Codex");
    require(codex.startFromChat("pinned-artwork", cardId, digest, "chat use current original", "current", {})
                && wait([&] { return !codex.busy(); }, 8000)
                && codex.ready() && codex.canApply() && codex.chatRequestId() == "pinned-artwork"
                && QSvgRenderer(codex.cardSource().toLocalFile()).isValid()
                && cards.draft() == before && cards.source() == accepted && backend.artifacts() == materials,
            "chat uses the exact historical raster and renders a reviewable file-ID result without writing");
    require(!codex.startFromChat("competing-artwork", cardId, digest, "never send", "none", {})
                && codex.chatRequestId() == "pinned-artwork" && codex.ready(),
            "a new chat request cannot replace an existing candidate");
    codex.discard();
    require(codex.chatRequestId().isEmpty() && !codex.ready(), "discard clears only the temporary candidate");
    const auto selectedFile = QUrl::fromLocalFile(folder.filePath("art-c.png"));
    const auto attachment = deck_codex::readChatAttachments({{selectedFile, {}}}, true);
    const auto imageData = attachment.items.at(0).toObject().value("url").toString();
    require(imageData.startsWith("data:image/png;base64,"), "capture normalized artwork bytes from chat input");
    const auto normalized = QByteArray::fromBase64(imageData.mid(imageData.indexOf(',') + 1).toLatin1());
    QFile staged(folder.filePath("attached-reference.png"));
    require(staged.open(QIODevice::WriteOnly) && staged.write(normalized) == normalized.size(),
            "retain fixture bytes to compare the planner snapshot with the image input");
    staged.close();
    const auto fallbackModel = folder.filePath("fallback-model");
    write(fallbackModel, {{"present", true}});
    require(codex.startFromChat("attached-artwork", cardId, digest, "chat use attachment", "attachment", {imageData})
                && wait([&] { return !codex.busy(); }, 5000)
                && codex.ready() && codex.chatRequestId() == "attached-artwork"
                && cards.draft() == before && backend.artifacts() == materials,
            "chat stages the exact planner attachment and uses the compatible catalog fallback when Sol lacks High");
    require(QFile::remove(fallbackModel), "restore the preferred artwork model fixture");
    codex.discard();
    QFile secondReference(folder.filePath("art-c.png"));
    require(secondReference.open(QIODevice::ReadOnly), "read the second exact artwork reference");
    const auto secondImageData = QStringLiteral("data:image/png;base64,")
        + QString::fromLatin1(secondReference.readAll().toBase64());
    require(codex.startFromChat("multiple-artwork-references", cardId, digest, "chat use two references",
                                "attachment", {imageData, secondImageData})
                && wait([&] { return !codex.busy(); }, 8000)
                && codex.ready() && cards.draft() == before && backend.artifacts() == materials,
            "one production artwork request sends both immutable references in order");
    codex.discard();
    const auto foreignSource = folder.filePath("foreign-instruction");
    write(foreignSource, {{"present", true}});
    require(codex.startFromChat("unverified-artwork", cardId, digest, "never send", "none", {})
                && wait([&] { return !codex.busy(); }, 5000) && !codex.ready()
                && codex.error().contains("external instruction") && cards.draft() == before,
            "an unverified thread never receives the prompt");
    require(QFile::remove(foreignSource), "clear the unverified thread fixture");
    codex.discard();

    require(codex.start(cardId, "generate one woodland illustration",
                        QUrl::fromLocalFile(folder.filePath("art-c.png"))),
            "start an illustration with the exact local reference");
    require(wait([&] { return codex.ready(); }, 5000), "a matching PNG and completed turn yield a candidate");
    require(cards.draft() == before && cards.source() == accepted && backend.artifacts() == materials
                && QSvgRenderer(codex.cardSource().toLocalFile()).isValid() && codex.canApply(),
            "the in-frame candidate renders with no project changes before confirmation");
    require(evaluate(workspace, "applyCodexArtwork()").toBool(), "apply through the card workspace");
    const auto previous = before.value("composition").toMap().value("cards").toList();
    const auto updated = cards.draft().value("composition").toMap().value("cards").toList();
    require(cards.source() == accepted && !cards.currentAccepted() && previous[1] == updated[1]
                && previous[0].toMap().value("artwork") != updated[0].toMap().value("artwork")
                && backend.artifacts().size() == materials.size() + 1,
            "explicit confirmation imports one material and saves only the selected card draft");
    const auto applied = cards.draft().value("composition");
    const auto afterImport = backend.artifacts();
    click(window, child(root, "deckUndoDraft"));
    require(cards.draft().value("composition") == before.value("composition")
                && cards.source() == accepted && backend.artifacts() == afterImport,
            "one undo restores the exact pre-Codex composition and retains the imported material");
    click(window, child(root, "deckRedoDraft"));
    require(cards.draft().value("composition") == applied && cards.source() == accepted
                && backend.artifacts() == afterImport,
            "redo reuses the same artwork pin without importing a second material");
    require(codex.setExecutable(QUrl()), "restore automatic Codex detection");
}
#endif
void verifyLayoutPresetNavigation(QObject& root, QQuickWindow& window, QObject& options) {
    auto* panel = qobject_cast<QQuickItem*>(&options);
    auto* library = root.property("layoutPresets").value<CardLayoutPresetStore*>();
    require(panel && library && library->presets().isEmpty(), "isolated personal preset library");
    const auto layout = value(options, "configuration").toMap();
    auto tile = [&](const QString& name) { return visualChild(panel, "cardPreset-" + name); };
    require(tile("study") && !tile("game"), "the first six built-in presets load initially");
    click(window, child(options, "cardLayoutMoreBuiltInPresets"));
    require(tile("game"), "more built-in presets exposes the remaining designs");
    click(window, child(options, "cardLayoutPresetsDisclosure"));
    require(!tile("study") && !tile("game"), "collapsed layout releases all preset tiles");
    click(window, child(options, "cardLayoutPresetsDisclosure"));
    click(window, child(options, "cardLayoutMoreBuiltInPresets"));
    for (int i = 1; i <= 7; ++i)
        require(!library->savePreset(QString("Study %1").arg(i), layout).isEmpty(),
                "save a personal layout for paging");
    click(window, child(options, "cardLayoutPersonalPresets"));
    const auto saved = library->presets();
    const auto first = "user-" + saved.first().toMap().value("id").toString();
    const auto last = "user-" + saved.last().toMap().value("id").toString();
    auto& next = child(options, "cardLayoutNextPresetPage");
    auto& previous = child(options, "cardLayoutPreviousPresetPage");
    require(tile(first) && !tile(last) && !tile("study"), "personal presets start on page one");
    qobject_cast<QQuickItem*>(&next)->forceActiveFocus(Qt::TabFocusReason);
    QKeyEvent press(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
    QKeyEvent release(QEvent::KeyRelease, Qt::Key_Space, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &press);
    QCoreApplication::sendEvent(&window, &release);
    settle();
    if (tile(first) || !tile(last) || next.property("enabled").toBool()
        || !previous.property("activeFocus").toBool())
        qInfo() << "Preset paging focus:" << window.isActive() << window.activeFocusItem()
                << next.property("activeFocus") << previous.property("activeFocus");
    require(!tile(first) && tile(last) && !next.property("enabled").toBool()
                && previous.property("activeFocus").toBool(),
            "keyboard paging moves focus off the disabled last-page button");
    click(window, previous);
    require(tile(first) && !tile(last) && value(options, "configuration").toMap() == layout,
            "paging does not apply a preset");
    click(window, child(options, "cardLayoutBuiltInPresets"));
    for (const auto& preset : saved)
        require(library->removePreset(preset.toMap().value("id").toString()),
                "clear the paging fixtures");
}
void verifyImageBatchHistory(
    QObject& root, QQuickWindow& window, CardKitController& cards, DesktopBackend& backend,
    const QDir& folder
) {
    auto& intake = child(root, "cardImageIntakeDialog");
    const auto before = cards.draft().value("composition");
    const auto materials = backend.artifacts().size();
    const auto accepted = cards.source();
    const auto first = literal(QUrl::fromLocalFile(folder.filePath("art-a.png")).toString());
    const auto last = literal(QUrl::fromLocalFile(folder.filePath("art-b.png")).toString());
    require(evaluate(intake,
                "targetProject = backend.projectId; targetPath = backend.bundlePath;"
                "targetKit = controller.draft.artifact_id; prepareFiles([" + first + "," + last + "])"
            ).toBool() && wait([&] { return intake.property("opened").toBool(); }, 2000),
            "prepare two local images for the open template");
    click(window, child(root, "cardImagesApply"));
    require(wait([&] { return !intake.property("running").toBool(); }, 6000)
                && intake.property("addedCount").toInt() == 2,
            "one image batch appends both cards");
    click(window, child(root, "cardImagesCancel"));
    const auto after = cards.draft().value("composition");
    const auto imported = backend.artifacts();
    require(after.toMap().value("cards").toList().size()
                    == before.toMap().value("cards").toList().size() + 2
                && imported.size() == materials + 2,
            "two distinct cards and source pins are retained");
    click(window, child(root, "deckUndoDraft"));
    require(cards.draft().value("composition") == before && cards.source() == accepted
                && backend.artifacts() == imported,
            "one undo removes the entire image batch and retains both imported materials");
    click(window, child(root, "deckRedoDraft"));
    require(cards.draft().value("composition") == after && cards.source() == accepted
                && backend.artifacts() == imported,
            "one redo reuses both exact image references without another import");
}
QJsonObject pin(DesktopBackend& backend, const QString& id) {
    for (const auto& value : backend.artifacts()) {
        const auto item = value.toMap();
        if (item["id"].toString() == id)
            return {{"artifact_id", id}, {"revision_id", item["acceptedRevisionId"].toString()}};
    }
    return {};
}
bool verifyLiveProjectChat(
    QObject& root,
    DesktopBackend& backend,
    CardKitController& cards,
    CardPrintController& printing,
    DeckDocumentController& documents,
    UiPreferences& preferences,
    const QString& directory,
    const QString& executable
) {
    const QDir evidence(directory);
    auto* window = qobject_cast<QQuickWindow*>(&root);
    auto* chat = root.property("codexChat").value<CodexChatController*>();
    require(window && chat, "live Deck window and native Codex controller");
    const bool bleedDemo = qEnvironmentVariableIntValue("DECK_LIVE_CHAT_BLEED") == 1;
    const bool visibilityDemo = qEnvironmentVariableIntValue("DECK_LIVE_CHAT_VISIBILITY") == 1;
    const bool frameDemo = qEnvironmentVariableIntValue("DECK_LIVE_CHAT_FRAME") == 1;
    const bool styleDemo = qEnvironmentVariableIntValue("DECK_LIVE_CHAT_STYLE") == 1;
    preferences.setLanguageMode(bleedDemo || visibilityDemo || frameDemo ? "zh_CN" : "en");
    window->resize(1280, 840);
    const auto settingsPath = root.property("settingsLocation").toUrl().toLocalFile();
    QSettings settings(settingsPath, QSettings::IniFormat);
    require(
        deck_codex::setExecutable(settings, QUrl::fromLocalFile(executable)),
        "configured real Codex CLI in isolated demo settings"
    );

    auto& workspace = child(root, "cardKitWorkspace");
    auto& actions = child(root, "deckCardChatActions");
    auto& panel = child(root, "deckCodexChatPanel");
    auto& prompt = child(root, "deckCodexChatPrompt");
    auto& sendButton = child(root, "deckCodexChatSend");
    const auto resumePath = qEnvironmentVariable("DECK_LIVE_CHAT_RESUME_REPORT");
    const bool reopening = !resumePath.isEmpty();
    require(!bleedDemo || !reopening, "the live bleed workflow starts in an isolated new project");
    require(!styleDemo || (!reopening && !bleedDemo && !visibilityDemo && !frameDemo),
            "the live style workflow uses its own isolated fixture");
    require(!(visibilityDemo || frameDemo) || (!reopening && !bleedDemo && !(visibilityDemo && frameDemo)),
            "each shared-frame proof uses its own fixture project");
    QJsonObject first;
    const QString brief = QStringLiteral(
        "Create exactly three text-only field-note cards in this empty set, filling the "
        "starter as the first. Titles in order: Tide Lantern, Moss Post, Glass Snail. Each "
        "card has one short English nature-observation note in its rules field and quantity "
        "one. Keep the notes concise and choose a text-only layout."
    );
    if (visibilityDemo || frameDemo || styleDemo) {
        require(backend.projectOpen() && !cards.draft().value("artifact_id").toString().isEmpty(),
                "open the isolated conditional SVG fixture before the real chat turn");
        evaluate(workspace, "revealCard('a'); focusCodexChat()");
        require(wait([&] { return panel.property("open").toBool()
                    && (!visibilityDemo || evaluate(workspace, "(templateMetadata.visibility || []).length === 1").toBool()); }, 10000),
                "the real conversation is scoped to the fixture shared frame");
    } else if (reopening) {
        QFile previous(resumePath);
        require(previous.open(QIODevice::ReadOnly), "previous live conversation report");
        first = QJsonDocument::fromJson(previous.readAll()).object();
        require(
            first.value("status").toString() == "passed"
                && backend.bundlePath() == first.value("project").toString()
                && cards.draft().value("artifact_id").toString()
                       == first.value("kit_id").toString(),
            "launch a new Deck process with the same exact project and set"
        );
        require(
            wait(
                [&] {
                    return actions.property("restoredConversation").toBool()
                           && panel.property("open").toBool();
                },
                10000
            )
                && actions.property("conversationId").toString()
                       == first.value("conversation_id").toString()
                && value(actions, "messages").toList().size() >= first.value("messages").toInt(),
            "restore the durable logical conversation and visible transcript on app restart"
        );
        require(wait([&] { return !chat->loadingModels(); }, 30000), "reopen model catalog");
        if (chat->model().isEmpty())
            chat->refreshModels();
    } else {
        require(!backend.projectOpen(), "start with a welcome page and an isolated new project");
        settle();
        click(*window, child(root, "deckWelcomeChat"));
        auto& dialog = child(root, "deckNewProjectDialog");
        require(dialog.property("visible").toBool(), "open the create-with-chat dialog");
        dialog.setProperty("folder", QUrl::fromLocalFile(directory));
        child(root, "deckProjectName").setProperty("text", "Conversation Field Notes");
        child(root, "deckProjectBrief").setProperty("text", brief);
        click(*window, child(root, "deckCreateProject"));
        require(
            wait(
                [&] {
                    return backend.projectOpen() && panel.property("open").toBool()
                           && prompt.property("text").toString() == brief;
                },
                10000
            ),
            "create a real project and carry the brief into its Chat composer"
        );
    }
    require(
        wait([&] { return !chat->loadingModels() && !chat->models().isEmpty(); }, 35000),
        "discover the real Codex model catalog"
    );
    chat->selectModel(QStringLiteral("gpt-6.2-sol"));
    const auto effort = qEnvironmentVariable("DECK_LIVE_CHAT_EFFORT", "max");
    require(
        chat->model() == "gpt-6.2-sol" && chat->efforts().contains(effort),
        "real catalog offers GPT-6.2 Sol at the requested effort"
    );
    chat->selectEffort(effort);
    require(chat->effort() == effort, "select the requested reasoning effort");

    const auto composition = [&] {
        return QJsonObject::fromVariantMap(cards.draft().value("composition").toMap());
    };
    const auto cardList = [&] { return composition().value("cards").toArray(); };
    auto& face = child(root, "cardKitPreviewImage");
    const auto captureCard = [&](const QString& name) {
        return wait(
                   [&] {
                       return workspace.property("browseDraftCurrent").toBool()
                              && face.property("previewReady").toBool()
                              && face.property("retainedSource") == face.property("candidateSource")
                              && face.property("paintedWidth").toDouble() > 0;
                   },
                   15000
               )
               && window->grabWindow().save(evidence.filePath(name));
    };
    QJsonArray turnStates;
    auto send = [&](const QString& text, const QString& expectedState) {
        prompt.setProperty("text", text);
        require(
            wait([&] { return panel.property("maySend").toBool(); }, 10000),
            "real scoped composer is ready to send"
        );
        qInfo().noquote() << "Live GPT-6.2 Sol" << effort << "request:" << text;
        click(*window, sendButton);
        require(
            wait(
                [&] { return !chat->busy() && !actions.property("working").toBool(); },
                10 * 60 * 1000 + 10000
            ),
            "real Codex turn completes"
        );
        const auto messages = value(actions, "messages").toList();
        const auto outcome = messages.isEmpty() ? QVariantMap{} : messages.last().toMap();
        if (!chat->error().isEmpty() || outcome.value("role") != "assistant") {
            qWarning().noquote() << "Live Deck outcome:" << chat->error()
                                 << outcome.value("text").toString();
            require(false, "live turn failed before a reviewable result");
        }
        qInfo().noquote() << "Live Deck outcome:" << chat->sessionState()
                          << outcome.value("text").toString();
        require(expectedState.isEmpty() || chat->sessionState() == expectedState,
                "expected live native session continuity");
        require(
            actions.property("conversationError").toString().isEmpty(),
            "the conversation was saved"
        );
        turnStates.append(chat->sessionState());
    };
    if (styleDemo) {
        const auto draft = cards.draft();
        require(cardList().size() == 2 && cardList().first().toObject().value("id") == "a"
                    && cardList().last().toObject().value("id") == "b" && captureCard("01-original.png"),
                "open both original synthetic artwork pins");
        panel.setProperty("scope", "current");
        send("Compare the illustrations on the current card and the other card in this set. "
             "Look at their actual artwork and give the dominant color of each, with each card's name. "
             "Only report your comparison.", "started");
        const auto message = value(actions, "messages").toList().last().toMap();
        const auto answer = message.value("text").toString();
        require(answer.contains("Marsh lamp", Qt::CaseInsensitive) && answer.contains("Reed owl", Qt::CaseInsensitive)
                    && answer.contains("blue", Qt::CaseInsensitive) && answer.contains("green", Qt::CaseInsensitive)
                    && cards.draft() == draft && captureCard("02-compared.png"),
                "real model sees the unselected card's green artwork and preserves both cards");
        write(evidence.filePath("report.json"), {{"status", "passed"}, {"model", chat->model()},
            {"effort", chat->effort()}, {"comparison", answer}, {"draft_preserved", true},
            {"usage", QJsonObject::fromVariantMap(message.value("usage").toMap())}});
        qInfo().noquote() << "Live Deck artwork comparison passed:" << directory;
        return true;
    }
    if (frameDemo) {
        const auto original = cardList();
        const auto originalDraft = cards.draft();
        const auto screenshot = evidence.filePath("01-original.png");
        require(original.size() == 2 && captureCard("01-original.png"), "capture a real card with its inset stroke");
        evaluate(panel, "addAttachments([" + literal(QUrl::fromLocalFile(screenshot).toString()) + "])");
        send("现在呢，能优化了吗？里面那张图边缘还露出一圈底色。把图铺到两边，等比裁切，让我先看效果。保持原配色、文字和图片素材。", {});
        require(cards.draft() == originalDraft && evaluate(actions,
            "frameCanApply(messages[messages.length - 1])").toBool(), "live output offers a reviewed frame with no draft change");
        const auto usage = value(actions, "messages").toList().last().toMap().value("usage").toMap();
        settle();
        require(window->grabWindow().save(evidence.filePath("02-review.png")), "capture preview and real usage footer");
        auto& history = child(panel, "deckCodexChatMessages");
        QQuickItem* confirmation = nullptr;
        require(wait([&] {
            auto* row = evaluate(history, "itemAtIndex(count - 1)").value<QQuickItem*>();
            confirmation = visualChild(row, "deckCodexChatApplyFrame");
            return confirmation && confirmation->isVisible() && confirmation->isEnabled();
        }), "the real candidate exposes its confirmation in the visible conversation");
        click(*window, *confirmation);
        require(wait([&] { return cards.draft() != originalDraft && cardList() == original; })
                    && captureCard("03-applied.png"), "live proposal changes the shared frame while both cards stay intact");
        write(evidence.filePath("report.json"), {{"status", "passed"}, {"model", chat->model()},
            {"effort", chat->effort()}, {"cards", original.size()}, {"usage", QJsonObject::fromVariantMap(usage)},
            {"turn_states", turnStates}});
        qInfo().noquote() << "Live shared frame conversation passed:" << directory;
        return true;
    }
    if (visibilityDemo) {
        const auto original = cardList();
        require(original.size() == 2 && original.first().toObject().value("id") == "a",
                "the isolated proof has two fictional cards");
        panel.setProperty("scope", "current");
        require(captureCard("01-before.png"), "initial real conditional graphic preview");
        send("只将当前卡的属性字段改成病毒种，让右上角图标自动切换。保持现有配色、其他文字、立绘和另一张卡不变。", "started");
        auto expected = original.first().toObject();
        auto fields = expected.value("template_fields").toObject();
        fields["attribute"] = QStringLiteral("病毒种");
        expected["template_fields"] = fields;
        require(cardList().size() == 2 && cardList().first() == expected && cardList().last() == original.last(),
                "the live model changes only the controlling field and keeps the other card and palette");
        require(wait([&] { return evaluate(workspace,
                    "browseDraftCurrent && String(previewSnapshot.svg || '').includes('id=\"attribute-virus\"')"
                    " && !String(previewSnapshot.svg || '').includes('id=\"attribute-vaccine\"')").toBool(); }, 15000)
                    && captureCard("02-field-switch.png"),
                "the actual native preview selects the virus graphic after the real AI turn");
        require(evaluate(workspace, "saveVersion()").toBool()
                    && wait([&] { return !cards.versionSaving() && cards.currentAccepted(); }),
                "accept the exact live edited synthetic kit through Deck");
        require(evaluate(workspace, "acceptAndPrint()").toBool()
                    && wait([&] { return printing.ready() && !printing.preparing(); }),
                "prepare native printing for the same field-driven SVG");
        const auto planRequest = evidence.filePath("conditional-print-request.json");
        write(planRequest, {{"action", "print_plan"},
                             {"source", QJsonObject::fromVariantMap(cards.source())},
                             {"options", QJsonObject::fromVariantMap(printing.plan().value("options").toMap())}});
        const auto fullPlan = documents.cli().printPlan(backend.bundlePath(), planRequest);
        bool virusOnSheet = false;
        for (const auto& value : fullPlan.value("cards").toArray()) {
            const auto resource = value.toObject();
            if (resource.value("id") == "a")
                virusOnSheet = resource.value("svg").toString().contains("id=\"attribute-virus\"");
        }
        require(virusOnSheet, "the actual print plan includes the field-selected virus graphic");
        const auto pdfPath = evidence.filePath("conditional-visibility.pdf");
        require(printing.exportPdf(QUrl::fromLocalFile(pdfPath), printing.version())
                    && wait([&] { return !printing.running(); }) && printing.error().isEmpty(),
                "export actual PDF with the selected conditional graphic");
        QFile pdf(pdfPath);
        require(pdf.open(QIODevice::ReadOnly) && pdf.read(4) == "%PDF", "conditional proof PDF signature");
        write(evidence.filePath("report.json"),
              {{"status", "passed"}, {"model", chat->model()}, {"effort", chat->effort()},
               {"project", backend.bundlePath()}, {"field_only", true}, {"peer_preserved", true},
               {"palette_preserved", true}, {"selected_graphic", "attribute-virus"},
               {"turn_states", turnStates}, {"pdf", pdfPath}, {"pdf_sha256", sha256(pdfPath)}});
        qInfo().noquote() << "Live conditional visibility conversation passed:" << directory;
        return true;
    }
    if (bleedDemo) {
        // Seed only fictional front content. The live model must perform the shared-back
        // edit and every print configuration through the regular conversation action path.
        auto fixture = composition();
        require(cardList().size() == 1, "new project has exactly one starter card");
        const auto starter = cardList().first().toObject();
        QJsonArray fronts;
        const QStringList titles{"Tide Lantern", "Moss Waypost", "Glass Snail"};
        for (int index = 0; index < titles.size(); ++index) {
            auto card = starter;
            if (index > 0)
                card["id"] = QString("bleed-card-%1").arg(index + 1);
            card["title"] = titles[index];
            card["rules"] = QString("Field observation %1.").arg(index + 1);
            card["layout"] = QJsonObject{{"mode", "text"}};
            card["quantity"] = 1;
            fronts.append(card);
        }
        fixture["cards"] = fronts;
        require(evaluate(workspace, "saveEdit(JSON.parse(" + literal(QString::fromUtf8(
                    QJsonDocument(fixture).toJson(QJsonDocument::Compact))) + "))").toBool()
                    && cardList().size() == 3, "seed three actual printable front cards");
        const auto original = cardList();
        const auto previousSource = cards.source();
        panel.setProperty("scope", "all");
        settle();
        send("将整套卡牌的统一卡背设为纯色 #28485A。保留所有正面内容、图片和版式。", "started");
        const auto back = composition().value("back").toObject();
        require(back.value("mode") == "solid"
                    && back.value("color").toString().compare("#28485A", Qt::CaseInsensitive) == 0
                    && original == cardList() && cards.source() == previousSource,
                "the real model saves only the shared solid back in the current draft");
        const auto reviewedDraft = cards.draft();
        const auto checkSettings = [&](double amount) {
            const auto messages = value(actions, "messages").toList();
            const auto message = messages.last().toMap();
            const auto preview = message.value("printPreview").toMap();
            const auto options = preview.value("options").toMap();
            const auto settings = preview.value("imposition").toMap();
            require(options.value("paper") == "a4" && settings.value("columns") == 2
                        && settings.value("rows") == 2 && settings.value("sides") == "duplex"
                        && settings.value("flip_edge") == "short"
                        && settings.value("back_bleed_mm").toDouble() == amount
                        && settings.value("back_offset_x_mm").toDouble() == 0.2
                        && settings.value("back_offset_y_mm").toDouble() == -0.3
                        && cards.draft() == reviewedDraft && cards.source() == previousSource,
                    "the reviewed chat receipt retains exact sheet, flip, offset and bleed choices");
            return QJsonObject::fromVariantMap(settings);
        };
        send("请对整套卡进行双面打印预检。A4，2列×2行，短边翻转，卡背每边出血 1.5 毫米，"
             "背面水平偏移 0.2 毫米、垂直偏移 -0.3 毫米。", {});
        const auto firstSettings = checkSettings(1.5);
        send("把卡背出血改成 2 毫米，其余刚才的拼版设置保持原样，再预检一次。", {});
        const auto finalSettings = checkSettings(2);
        auto& history = child(root, "deckCodexChatMessages");
        evaluate(history, "positionViewAtEnd()");
        QQuickItem* previewButton = nullptr;
        require(wait([&] {
                    auto* row = evaluate(history, "itemAtIndex(count - 1)").value<QQuickItem*>();
                    previewButton = visualChild(row, "deckCodexChatHistoryPrintPreview");
                    return previewButton && previewButton->isVisible() && previewButton->isEnabled();
                }, 5000), "real chat offers an adopt-and-preview action");
        require(window->grabWindow().save(evidence.filePath("01-chat-duplex.png")),
                "chat prints its successful bleed check visibly");
        click(*window, *previewButton);
        auto& dialog = child(root, "cardPrintDialog");
        require(wait([&] {
                    return dialog.property("visible").toBool() && printing.ready()
                           && cards.currentAccepted();
                }, 30000) && cards.draft().value("composition") == reviewedDraft.value("composition")
                    && printing.plan().value("page_count") == 2,
                "explicit preview adopts the exact draft and prepares one two-sided sheet");
        const auto admitted = QJsonObject::fromVariantMap(printing.plan());
        const auto imposition = admitted.value("imposition").toObject();
        for (const auto& key : {"sides", "flip_edge", "columns", "rows", "back_bleed_mm",
                               "back_offset_x_mm", "back_offset_y_mm"})
            require(imposition.value(key) == finalSettings.value(key), "admitted settings equal chat receipt");
        auto& sheet = child(root, "cardPrintSheetPreview");
        const auto captureSheet = [&](const QString& side, const QString& name) {
            return wait([&] {
                return printing.pageSide() == side && !printing.loadingPage()
                       && sheet.property("status").toInt() == 1
                       && sheet.property("source").toUrl() == QUrl(printing.previewSource())
                       && sheet.property("paintedWidth").toDouble() > 0;
            }, 15000) && window->grabWindow().save(evidence.filePath(name));
        };
        require(captureSheet("front", "02-front.png"), "capture real front sheet");
        click(*window, child(root, "cardPrintNext"));
        require(captureSheet("back", "03-back.png"), "capture real back sheet with bleed");
        const auto pdfPath = evidence.filePath("duplex-bleed.pdf");
        require(printing.exportPdf(QUrl::fromLocalFile(pdfPath), printing.version())
                    && wait([&] { return !printing.running(); }) && printing.error().isEmpty(),
                "export the actual duplex PDF from the checked native preview");
        QFile pdf(pdfPath);
        require(pdf.open(QIODevice::ReadOnly) && pdf.read(4) == "%PDF", "real duplex PDF signature");
        require(original == cardList(), "all three front cards survive the complete duplex workflow");
        write(evidence.filePath("report.json"),
              {{"status", "passed"}, {"model", chat->model()}, {"effort", chat->effort()},
               {"project", backend.bundlePath()}, {"fronts_preserved", original == cardList()},
               {"back", back}, {"first_check", firstSettings}, {"final_check", finalSettings},
               {"page_count", admitted.value("page_count")}, {"turn_states", turnStates},
               {"pdf", pdfPath}, {"pdf_sha256", sha256(pdfPath)},
               {"binary_sha256", sha256(QCoreApplication::applicationFilePath())},
               {"cli_sha256", sha256(documents.cli().executable())}});
        qInfo().noquote() << "Live duplex bleed conversation passed:" << directory;
        return true;
    }
    QString target;
    QJsonArray original;
    const auto scale = [](const QJsonObject& card) {
        return card.value("layout").toObject().value("text_scale_percent").toInt();
    };
    const auto verifyLocalized = [&](const QJsonArray& before, int expectedScale) {
        const auto current = cardList();
        require(
            current.size() == 3 && before.size() == 3 && current[0] == before[0]
                && current[2] == before[2],
            "both cards outside the scope are byte-equivalent JSON values"
        );
        auto edited = current[1].toObject();
        auto previous = before[1].toObject();
        require(
            edited.value("id").toString() == target
                && edited.value("title").toString() == "Moss Waypost"
                && scale(edited) == expectedScale,
            "the targeted stable card has exactly the requested title and scale"
        );
        auto editedLayout = edited.take("layout").toObject();
        auto previousLayout = previous.take("layout").toObject();
        editedLayout.remove("text_scale_percent");
        previousLayout.remove("text_scale_percent");
        edited.remove("title");
        previous.remove("title");
        require(
            edited == previous && editedLayout == previousLayout,
            "target card's unrelated content and layout values remain intact"
        );
    };
    if (!reopening) {
        target = cardList().first().toObject().value("id").toString();
        send(brief, QStringLiteral("started"));
        original = cardList();
        require(
            original.size() == 3 && original[0].toObject().value("id").toString() == target
                && original[0].toObject().value("title").toString() == "Tide Lantern"
                && original[1].toObject().value("title").toString() == "Moss Post"
                && original[2].toObject().value("title").toString() == "Glass Snail",
            "the real model creates the requested set and retains the starter identity"
        );
        require(captureCard("01-created.png"), "created cards screenshot");
        target = original[1].toObject().value("id").toString();
        evaluate(workspace, "revealCard(" + literal(target) + ")");
        panel.setProperty("scope", "current");
        send(
            "Rename only this card to Moss Waypost and set its text scale to 125%. "
            "Keep its other content and layout values.",
            "restored"
        );
        verifyLocalized(original, 125);
        const auto second = cardList();
        send(
            "Keep that new title. Lower this same card's text scale by ten percentage "
            "points from the previous adjustment and keep the rest.",
            "continued"
        );
        verifyLocalized(second, 115);
        const auto third = cardList();
        require(
            evaluate(workspace, "restoreDraft(false)").toBool() && cardList() == second
                && evaluate(workspace, "restoreDraft(true)").toBool() && cardList() == third,
            "the actual AI edit can be undone and redone through the ordinary editor history"
        );
        settle();
        require(captureCard("02-follow-up.png"), "targeted follow-up screenshot");
    } else {
        original = first.value("cards").toArray();
        require(cardList() == original, "reopening preserves the saved card composition");
        target = original[1].toObject().value("id").toString();
        require(
            wait(
                [&] {
                    return workspace.property("selectedCardId").toString() == target
                           && panel.property("scope").toString() == "current";
                },
                10000
            ),
            "reopening restores the last non-first card's exact target without manual selection"
        );
        send(
            "Keep the title we chose in the conversation. Make this card's text scale "
            "five percentage points higher than our most recent change. Keep everything else.",
            "restored"
        );
        verifyLocalized(original, 120);
        settle();
        require(captureCard("03-restored.png"), "restored conversation screenshot");
    }
    QJsonObject report{
        {"status", "passed"},
        {"model", chat->model()},
        {"effort", chat->effort()},
        {"phase", reopening ? "reopened" : "created"},
        {"project", backend.bundlePath()},
        {"kit_id", cards.draft().value("artifact_id").toString()},
        {"cards", cardList()},
        {"conversation_id", actions.property("conversationId").toString()},
        {"messages", value(actions, "messages").toList().size()},
        {"turn_states", turnStates},
        {"binary_sha256", sha256(QCoreApplication::applicationFilePath())},
        {"cli_sha256", sha256(documents.cli().executable())}
    };
    if (reopening) {
        require(
            evaluate(workspace, "saveVersion()").toBool()
                && wait([&] { return !cards.versionSaving() && cards.currentAccepted(); }),
            "save the reopened project's actual card version"
        );
        require(
            evaluate(workspace, "acceptAndPrint()").toBool()
                && wait([&] { return printing.ready() && !printing.preparing(); }),
            "prepare real printable sheets after continuing the conversation"
        );
        auto& dialog = child(root, "cardPrintDialog");
        evaluate(dialog, "contentMode = 1; setOption('paper', 'a4'); chooseGrid(2, 3)");
        require(
            wait([&] {
                return printing.ready() && !printing.preparing()
                       && printing.plan().value("columns").toInt() == 2
                       && printing.plan().value("rows").toInt() == 3
                       && printing.plan().value("total_copies").toInt() == 3;
            }),
            "three actual cards are ready on the requested A4 sheet"
        );
        auto& sheet = child(root, "cardPrintSheetPreview");
        require(
            wait(
                [&] {
                    return sheet.property("status").toInt() == 1
                           && sheet.property("source").toUrl() == QUrl(printing.previewSource())
                           && sheet.property("paintedWidth").toDouble() > 0;
                },
                15000
            ) && window->grabWindow().save(evidence.filePath("04-print.png")),
            "print preview screenshot"
        );
        const auto pdfPath = evidence.filePath("conversation-field-notes.pdf");
        require(
            printing.exportPdf(QUrl::fromLocalFile(pdfPath), printing.version())
                && wait([&] { return !printing.running(); }) && printing.error().isEmpty(),
            "export the actual reopened deck through the print controller"
        );
        QFile pdf(pdfPath);
        require(
            pdf.open(QIODevice::ReadOnly) && pdf.read(4) == "%PDF",
            "the exported file has a real PDF signature"
        );
        report["pdf"] = pdfPath;
        report["pdf_sha256"] = sha256(pdfPath);
        report["page_count"] = printing.plan().value("page_count").toInt();
    }
    write(evidence.filePath("report.json"), report);
    qInfo().noquote() << "Live project conversation passed:" << directory;
    return true;
}
} // namespace
bool deck_native_smoke::verify(
    QObject& root,
    DesktopBackend& backend,
    CardKitController& cards,
    CardPrintController& printing,
    DeckDocumentController& documents,
    UiPreferences& preferences,
    const QString& directory
) {
    try {
        require(QDir().mkpath(directory), "evidence directory");
        const auto liveCodex = qEnvironmentVariable("DECK_LIVE_CHAT_DEMO");
        if (!liveCodex.isEmpty())
            return verifyLiveProjectChat(root, backend, cards, printing, documents, preferences,
                                         directory, liveCodex);
        auto* window = qobject_cast<QQuickWindow*>(&root);
        require(window, "actual Deck window");
        require(
            window->flags().testFlag(Qt::ExpandedClientAreaHint)
                && window->flags().testFlag(Qt::NoTitleBarBackgroundHint),
            "native title area and toolbar share the window surface"
        );
        auto& titleBar = child(root, "titleToolBar");
        require(
            preferences.appearanceMode() == 1 && !preferences.dark(),
            "fresh Deck profile defaults to light appearance"
        );
        const QImage branding(QStringLiteral(":/branding/app-icon.png"));
        require(
            !branding.isNull() && branding.size() == QSize(1024, 1024)
                && !QGuiApplication::windowIcon().isNull() && !window->icon().isNull(),
            "approved application icon is packaged and assigned to the window"
        );
        for (const auto size : {16, 32, 64, 128}) {
            const auto icon = QGuiApplication::windowIcon().pixmap(QSize(size, size));
            require(
                !icon.isNull()
                    && icon.save(QDir(directory).filePath(QString("qt-app-icon-%1.png").arg(size))),
                "Qt application icon resolves at small sizes"
            );
        }
        {
            const auto previousSize = window->size();
            const auto previousLanguage = preferences.languageMode();
            struct WelcomeCase {
                QSize size;
                QString language;
                int appearance;
                QString screenshot;
            };
            const QList<WelcomeCase> cases{
                {{980, 680}, "zh_CN", 1, "deck-welcome-zh.png"},
                {{980, 680}, "en", 2, "deck-welcome-en-dark.png"},
                {{1280, 680}, "zh_CN", 1, "deck-welcome-wide-zh.png"},
                {{980, 900}, "en", 2, "deck-welcome-tall-en-dark.png"},
                {{1280, 840}, "en", 1, "deck-welcome-en-1280.png"},
                {{1280, 840}, "zh_CN", 2, "deck-welcome-zh-1280-dark.png"}
            };
            const auto bounds = [&](const char* name) {
                auto* item = qobject_cast<QQuickItem*>(&child(root, name));
                require(item && item->isVisible(), "visible welcome control");
                return item->mapRectToScene(item->boundingRect());
            };
            const auto verifyWelcomeAlignment = [&] {
                const auto page = bounds("deckWelcomePage");
                const auto brand = bounds("deckWelcomeBrand");
                const auto recentPanel = bounds("deckWelcomeRecentPanel");
                const auto lastAction = bounds("deckWelcomeTemplate");
                const auto group = brand.united(recentPanel).united(lastAction);
                require(std::abs(brand.width() - recentPanel.width()) <= 1
                            && std::abs(brand.top() - recentPanel.top()) <= 1
                            && std::abs(group.center().x() - page.center().x()) <= 1
                            && std::abs(group.center().y() - window->height() / 2.0) <= 1,
                        "equal welcome columns are centered on the full window at every aspect ratio");
            };
            for (const auto& entry : cases) {
                window->resize(entry.size);
                preferences.setLanguageMode(entry.language);
                preferences.setAppearanceMode(entry.appearance);
                settle();
                verifyWelcomeAlignment();
                const auto chatAction = bounds("deckWelcomeChat");
                const auto openAction = bounds("deckWelcomeOpen");
                const auto recentPanel = bounds("deckWelcomeRecentPanel");
                const auto blank = bounds("deckWelcomeNew");
                const auto images = bounds("deckWelcomeImages");
                const auto list = bounds("deckWelcomeList");
                const auto frame = bounds("deckWelcomeTemplate");
                const auto brand = bounds("deckWelcomeWordmark");
                const QRectF area(QPointF(), QSizeF(window->size()));
                require(
                    area.contains(chatAction) && area.contains(openAction)
                        && area.contains(recentPanel) && area.contains(frame)
                        && brand.bottom() < chatAction.top() && area.contains(brand)
                        && child(root, "deckWelcomeWordmark").property("font").value<QFont>().pixelSize() == 26
                        && child(root, "deckWelcomeRecentHeading").property("font").value<QFont>().pixelSize() == 13
                        && chatAction.height() >= 52 && chatAction.height() <= 60
                        && openAction.height() == chatAction.height()
                        && openAction.top() > chatAction.bottom()
                        && std::abs(openAction.left() - chatAction.left()) <= 1
                        && std::abs(openAction.width() - chatAction.width()) <= 1,
                    "a compact title and two primary actions fit the welcome page"
                );
                require(
                    recentPanel.left() >= chatAction.right() + 23
                        && recentPanel.right() - chatAction.left() <= 790
                        && recentPanel.height() < 320 && recentPanel.bottom() >= frame.bottom() - 1,
                    "a separate recent-project panel aligns beside the project actions"
                );
                require(
                    blank.top() > openAction.bottom() && images.left() > blank.right()
                        && std::abs(blank.top() - images.top()) <= 1 && list.top() > blank.bottom()
                        && frame.left() > list.right() && std::abs(list.top() - frame.top()) <= 1
                        && std::abs(blank.left() - chatAction.left()) <= 1
                        && std::abs(frame.right() - chatAction.right()) <= 1
                        && blank.height() < chatAction.height(),
                    "the four secondary creation modes fit as two compact rows"
                );
                for (const auto* name : {"deckWelcomeNew", "deckWelcomeImages", "deckWelcomeList", "deckWelcomeTemplate"}) {
                    const auto* button = qobject_cast<QQuickItem*>(&child(root, name));
                    require(button && button->width() + 1 >= button->implicitWidth(),
                            "all welcome entry labels fit in both languages");
                }
                const auto capture = window->grabWindow();
                const auto page = bounds("deckWelcomePage");
                const auto scale = double(capture.width()) / window->width();
                const auto x = qRound(page.center().x() * scale);
                const auto seam = qRound(page.top() * scale);
                require(!capture.isNull() && seam >= 4 && seam < capture.height()
                            && capture.pixelColor(x, seam - 4) == capture.pixelColor(x, seam)
                            && capture.pixelColor(x, seam - 1) == capture.pixelColor(x, seam),
                        "the title bar and welcome page render as one surface");
                require(capture.save(QDir(directory).filePath(entry.screenshot)),
                        "two-column welcome screenshot");
            }
            preferences.setLanguageMode("zh_CN");
            preferences.setAppearanceMode(1);
            window->resize(980, 680);
            settle();
            click(*window, child(root, "deckWelcomeChat"));
            auto& newProject = child(root, "deckNewProjectDialog");
            require(
                newProject.property("visible").toBool()
                    && newProject.property("startMode").toString() == "chat"
                    && child(root, "deckProjectBrief").property("visible").toBool(),
                "the primary welcome action opens the real chat project form"
            );
            child(root, "deckProjectName").setProperty("text", "口袋自然手记");
            child(root, "deckProjectBrief")
                .setProperty("text", "制作六张自然观察卡，每张都有简短的标题和观察笔记。");
            settle();
            require(
                window->grabWindow().save(QDir(directory).filePath("deck-new-chat-zh.png")),
                "new project dialog screenshot"
            );
            evaluate(newProject, "close()");
            require(
                wait([&] { return !newProject.property("visible").toBool(); }, 3000)
                    && !backend.projectOpen(),
                "closing the new project form returns to the untouched welcome page"
            );
            click(*window, child(root, "deckWelcomeOpen"));
            auto& folderPicker = child(root, "deckOpenFolder");
            require(
                wait([&] { return folderPicker.property("visible").toBool(); }, 3000)
                    && !child(root, "deckProjectsDialog").property("visible").toBool(),
                "welcome Open project goes directly to the native folder chooser"
            );
            evaluate(folderPicker, "reject()");
            require(
                wait([&] { return !folderPicker.property("visible").toBool(); }, 3000)
                    && !folderPicker.property("openedFromWelcome").toBool() && !backend.projectOpen(),
                "cancelling the native folder chooser leaves the welcome page available"
            );
            // The offscreen platform also creates a separate window for the folder chooser.
            // Restore activation after rejecting it before sending workbench keyboard events.
            window->requestActivate();
            require(wait([&] { return window->isActive(); }, 3000), "welcome window regains activation");

            const QDir fixture(QDir(directory).filePath("welcome-projects"));
            require(QDir().mkpath(fixture.absolutePath()), "isolated welcome project fixtures");
            QStringList recent;
            for (const auto& name :
                 {QStringLiteral("Pocket Museum"),
                  QStringLiteral("海岸图鉴"),
                  QStringLiteral("Night Garden"),
                  QStringLiteral("Field notes from the forest floor and the coast")}) {
                const auto path = fixture.filePath(name + ".deck");
                const auto request = fixture.filePath(name + ".json");
                write(
                    request,
                    {{"name", name},
                     {"composition",
                      QJsonObject{
                          {"name", name},
                          {"layout", QJsonObject{{"mode", "text"}}},
                          {"cards",
                           QJsonArray{QJsonObject{
                               {"id", "card-1"},
                               {"title", name},
                               {"rules", "Welcome fixture"}
                           }}}
                      }}}
                );
                require(
                    !documents.cli()
                         .run({"create", path, request})
                         .value("project_id")
                         .toString()
                         .isEmpty(),
                    "create a valid recent project through Deck CLI"
                );
                recent.append(QFileInfo(path).canonicalFilePath());
            }
            QSettings welcomeSettings(
                root.property("settingsLocation").toUrl().toLocalFile(),
                QSettings::IniFormat
            );
            const QString recentKey = QStringLiteral("deck/recent_projects");
            const auto priorRecent = welcomeSettings.value(recentKey);
            const bool hadRecent = welcomeSettings.contains(recentKey);
            welcomeSettings.setValue(recentKey, recent);
            welcomeSettings.sync();
            documents.recentProjectsChanged();
            auto& recentList = child(root, "deckWelcomeRecent");
            require(
                wait([&] { return recentList.property("count").toInt() == recent.size(); }, 3000),
                "the welcome panel consumes the actual recent-project model"
            );
            for (const auto& entry : {
                     WelcomeCase{{980, 680}, "zh_CN", 1, "deck-welcome-recents-zh.png"},
                     WelcomeCase{{1280, 840}, "en", 2, "deck-welcome-recents-en-dark.png"}
                 }) {
                preferences.setLanguageMode(entry.language);
                preferences.setAppearanceMode(entry.appearance);
                window->resize(entry.size);
                settle();
                verifyWelcomeAlignment();
                auto* view = qobject_cast<QQuickItem*>(&recentList);
                auto* firstRow = evaluate(recentList, "itemAtIndex(0)").value<QQuickItem*>();
                auto* lastRow = evaluate(recentList, "itemAtIndex(count - 1)").value<QQuickItem*>();
                auto* folder = visualChild(firstRow, "deckRecentProjectFolder");
                require(
                    view && lastRow && folder
                        && folder->property("text").toString().endsWith("/welcome-projects")
                        && !folder->property("text").toString().contains(".deck")
                        && view->mapRectToScene(view->boundingRect()).contains(lastRow->mapRectToScene(lastRow->boundingRect()))
                        && window->grabWindow().save(QDir(directory).filePath(entry.screenshot)),
                    "populated recent-project panel screenshot"
                );
            }
            auto* recentItem = qobject_cast<QQuickItem*>(&recentList);
            auto* remove = visualChild(recentItem, "deckRemoveRecentProject");
            require(remove, "recent project removal control is visible on the welcome page");
            click(*window, *remove);
            require(
                wait(
                    [&] { return recentList.property("count").toInt() == recent.size() - 1; },
                    3000
                ),
                "welcome recent-project removal updates the list"
            );
            for (const auto& path : recent)
                require(
                    QFileInfo::exists(QDir(path).filePath("manifest.json")),
                    "removing a recent entry preserves the saved project"
                );
            auto* open = visualChild(recentItem, "deckRecentProjectOpen");
            require(open, "a remaining recent project has its open control");
            click(*window, *open);
            require(
                wait([&] { return backend.projectOpen() && !documents.openingProject(); }, 6000)
                    && recent.contains(backend.bundlePath()),
                "opening a welcome recent row admits its actual project"
            );
            if (hadRecent)
                welcomeSettings.setValue(recentKey, priorRecent);
            else
                welcomeSettings.remove(recentKey);
            welcomeSettings.sync();
            documents.recentProjectsChanged();
            preferences.setLanguageMode(previousLanguage);
            preferences.setAppearanceMode(1);
            window->resize(previousSize);
            settle();
        }
        auto& workspace = child(root, "cardKitWorkspace");
        require(qobject_cast<QQuickItem*>(&workspace), "card editor is embedded Page");
        require(
            documents.createProject(QUrl::fromLocalFile(directory), "Deck 原生 # cards"),
            "new card-only Deck project"
        );
        evaluate(workspace, "openWorkspace('')");
        require(!cards.draft().value("artifact_id").toString().isEmpty(), "new recoverable kit");
        const auto kit = cards.draft().value("artifact_id").toString();
        const auto project = backend.bundlePath();
        const auto initialState = documents.cli().run({"status", project});
        require(
            initialState["open_guard"].toObject()["allowed"].toBool(),
            "card-only open admitted"
        );
        for (const auto& artifact : backend.artifacts())
            require(
                artifact.toMap()["kindKey"] == "card_kit",
                "new Deck has no speech defaults or unrelated artifacts"
            );
        window->resize(1280, 840);
        preferences.setAppearanceMode(1);
        preferences.setLanguageMode("en");
        settle(150);
        click(*window, child(root, "deckProjectMenuButton"));
        auto& openProject = child(root, "deckOpenProject");
        require(
            evaluate(openProject, "icon.source.toString()").toString().endsWith("/folder.svg")
                && child(root, "deckWelcomeOpen").property("iconSource").toUrl().path().endsWith("/folder.svg"),
            "project opening uses the same folder icon on the welcome screen and in the project menu"
        );
        require(
            evaluate(child(root, "deckNewChatProject"), "icon.source.toString()").toString().endsWith("/sparkle.svg")
                && child(root, "deckWelcomeChat").property("iconSource").toUrl().path().endsWith("/sparkle.svg"),
            "chat project creation uses the same generation icon at both entry points"
        );
        click(*window, openProject);
        require(
            !documents.openLocalProject(QDir(directory).filePath("missing.deck"))
                && child(root, "deckProjectOpenError").property("visible").toBool()
                && !child(root, "deckProjectOpenError").property("text").toString().isEmpty(),
            "project-open failures are visible inside the active project picker"
        );
        evaluate(child(root, "deckProjectsDialog"), "close()");
        evaluate(root, "showProjects()");
        require(documents.error().isEmpty(), "a fresh project attempt clears the old error");
        evaluate(child(root, "deckProjectsDialog"), "close()");
        {
            const auto origin = cards.draft();
            const auto missing = QUrl::fromLocalFile(QDir(directory).filePath("cancelled.deck"));
            require(documents.checkOpenProject(missing, {}) && documents.openingProject()
                        && !documents.checkOpenProject(QUrl::fromLocalFile(project), {}),
                    "admit one background inspection at a time");
            documents.cancelOpenProject();
            bool started = false;
            require(!documents.openingProject() && wait([&] {
                        if (!started)
                            started = documents.checkOpenProject(QUrl::fromLocalFile(project), "wrong-project");
                        return started;
                    }, 5000)
                        && wait([&] { return !documents.openingProject(); }, 5000)
                        && documents.failedProjectPath() == project && !documents.error().isEmpty()
                        && backend.bundlePath() == project && cards.draft() == origin,
                    "cancelled inspection cannot displace the subsequent identity check or replace the draft");
            documents.clearError();
        }
        require(
            child(root, "cardKitPrint").property("text").toString().isEmpty()
                && child(root, "cardKitPrint").property("toolTipText").toString()
                       == "Accept & print…"
                && child(root, "cardKitPrint").property("accessibleName").toString()
                       == "Accept & print…",
            "icon-only printing keeps explicit acceptance in its tooltip and accessible name"
        );
        click(*window, child(root, "cardKitAddMenuButton"));
        require(
            child(root, "cardKitAddMenu").property("visible").toBool(),
            "single labeled add menu opens"
        );
        click(*window, child(root, "cardKitAddCard"));
        const auto addedId = workspace.property("selectedCardId").toString();
        require(value(workspace, "cards").toList().size() == 2, "menu adds a blank stable-ID card");
        click(*window, child(root, ("cardKitRowMenu-" + addedId).toUtf8().constData()));
        require(
            window->grabWindow().save(QDir(directory).filePath("deck-card-menu.png")),
            "styled card menu screenshot"
        );
        // Popup coordinates are relative to their visual parent; compare in window space.
        auto* rowAnchor = qobject_cast<QQuickItem*>(
            &child(root, ("cardKitRowMenu-" + addedId).toUtf8().constData())
        );
        auto* firstAction = qobject_cast<QQuickItem*>(&child(root, "deckDuplicateCardMenu"));
        const auto anchorRect = rowAnchor->mapRectToScene(rowAnchor->boundingRect());
        const auto actionRect = firstAction->mapRectToScene(firstAction->boundingRect());
        require(
            std::abs(actionRect.left() - anchorRect.left()) <= 16
                && actionRect.top() >= anchorRect.bottom()
                && actionRect.top() <= anchorRect.bottom() + 20,
            "card action menu stays anchored beside its row"
        );
        click(*window, child(root, "cardKitMoveUp"));
        require(
            value(workspace, "cards").toList().first().toMap().value("id").toString() == addedId
                && workspace.property("selectedCardId").toString() == addedId,
            "row menu reorders the selected stable card"
        );
        const auto cardsBeforeRemoval = value(workspace, "cards").toList();
        click(*window, child(root, ("cardKitRowMenu-" + addedId).toUtf8().constData()));
        click(*window, child(root, "cardKitRemoveCard"));
        require(
            value(workspace, "cards").toList().size() == 1
                && evaluate(workspace, "flush()").toBool(),
            "row action saves removal of only the selected card"
        );
        click(*window, child(root, "deckUndoCardRemoval"));
        require(
            value(workspace, "cards").toList() == cardsBeforeRemoval
                && cards.draft().value("composition").toMap().value("cards").toList()
                       == cardsBeforeRemoval
                && workspace.property("selectedCardId").toString() == addedId,
            "undo restores the saved deletion, exact card fields and original order"
        );
        click(*window, child(root, ("cardKitRowMenu-" + addedId).toUtf8().constData()));
        click(*window, child(root, "cardKitRemoveCard"));
        click(*window, child(root, "deckDismissCardRemoval"));
        const auto previousLayoutSize = window->size();
        window->resize(980, 680);
        settle();
        click(*window, child(root, "deckLayoutTab"));
        require(
            qobject_cast<QQuickItem*>(&child(root, "cardKitSetLayoutDialog"))
                && child(root, "cardKitShape").property("visible").toBool()
                && !child(root, "cardKitCardLayoutOptions").property("visible").toBool(),
            "Layout opens whole-set settings directly"
        );
        const auto cardIdsBeforePreset = value(workspace, "cards").toList();
        auto& defaults = child(root, "cardKitDefaultLayoutOptions");
        click(*window, child(defaults, "cardPreset-study"));
        require(
            value(workspace, "composition").toMap().value("layout").toMap().value("text_align")
                    == "left"
                && value(workspace, "cards").toList() == cardIdsBeforePreset,
            "visual preset changes only layout and preserves card content and IDs"
        );
        verifyLayoutPresetNavigation(root, *window, defaults);
        click(*window, child(root, "deckContentTab"));
        click(*window, child(root, "deckAdjustCardLayout"));
        click(*window, child(child(root, "cardKitCardLayoutOptions"), "cardPreset-caption"));
        require(
            evaluate(workspace, "flush()").toBool()
                && cards.review(workspace.property("selectedCardId").toString()),
            "missing-art preset saves through the ordinary draft owner"
        );
        settle(150);
        require(
            cards.preview().value("svg").toString().contains("image-placeholder")
                && !cards.preview().value("ready_to_export").toBool(),
            "the native preview reserves missing artwork without claiming export readiness"
        );
        require(
            window->grabWindow().save(QDir(directory).filePath("deck-image-placeholder.png")),
            "actual missing-art placeholder screenshot"
        );
        click(*window, child(child(root, "cardKitCardLayoutOptions"), "cardPreset-clean-text"));
        click(*window, child(root, "deckContentTab"));
        window->resize(previousLayoutSize);
        settle();
        click(*window, child(root, "deckImageMenuButton"));
        click(*window, child(root, "cardKitGenerateArtwork"));
        require(
            child(root, "deckCodexChatPanel").property("open").toBool()
                && child(root, "deckCodexChatPanel").property("scope") == "current",
            "image menu opens the native conversation scoped to the current card"
        );
        click(*window, child(root, "deckCodexChatMore"));
        click(*window, child(root, "deckCodexChatSettings"));
        require(child(root, "deckSettingsDialog").property("visible").toBool(),
                "the chat CLI settings entry opens Deck preferences");
        click(*window, child(root, "deckSettingsDone"));
        evaluate(workspace, "toggleCodexChat()");
        click(*window, child(root, "deckProjectMenuButton"));
        click(*window, child(root, "deckSettings"));
        require(
            child(root, "deckSettingsDialog").property("visible").toBool(),
            "project menu reaches settings"
        );
        click(*window, child(root, "deckSettingsDone"));
        QImage fixture(640, 400, QImage::Format_RGBA8888);
        fixture.fill(QColor("#e9c967"));
        {
            QPainter painter(&fixture);
            painter.fillRect(0, 0, 640, 36, QColor("#dc4747"));
            painter.fillRect(0, 364, 640, 36, QColor("#486bc7"));
            painter.fillRect(0, 0, 36, 400, QColor("#4da66b"));
            painter.fillRect(604, 0, 36, 400, QColor("#9b5ec7"));
            painter.fillRect(160, 90, 320, 220, QColor("#4b9ba4"));
        }
        const auto imagePath = QDir(directory).filePath("card-face.png");
        require(fixture.save(imagePath), "bounded four-edge source image");
        require(backend.importRaster(QUrl::fromLocalFile(imagePath)), "actual raster import");
        QJsonObject artwork;
        for (const auto& artifact : backend.artifacts()) {
            const auto map = artifact.toMap();
            if (map["kindKey"] == "image_raster")
                artwork = pin(backend, map["id"].toString());
        }
        require(!artwork["revision_id"].toString().isEmpty(), "exact accepted local image pin");
        auto composition = QJsonObject::fromVariantMap(cards.draft().value("composition").toMap());
        composition["name"] = "Season cards · 季节卡";
        composition["layout"] = QJsonObject{{"mode", "auto"}};
        composition["cards"] = QJsonArray{
            QJsonObject{
                {"id", "spring"},
                {"title", "SPRING"},
                {"rules", "春"},
                {"quantity", 6},
                {"layout", QJsonObject{{"mode", "text"}, {"text_scale_percent", 200}}}
            },
            QJsonObject{
                {"id", "landscape"},
                {"title", "A complete image"},
                {"rules", "Preserved hidden text"},
                {"quantity", 4},
                {"artwork", artwork},
                {"layout", QJsonObject{{"mode", "image"}, {"image_fit", "contain"}}}
            },
            QJsonObject{
                {"id", "picture-text"},
                {"title", "Look and learn"},
                {"rules", "Find the colored edges.\n寻找四边的颜色。"},
                {"quantity", 2},
                {"artwork", artwork},
                {"layout",
                 QJsonObject{
                     {"mode", "image_text"},
                     {"image_fit", "cover"},
                     {"image_position", "left"},
                     {"image_share_percent", 35},
                     {"text_vertical_align", "center"},
                     {"text_offset_x_percent", 1},
                     {"text_offset_y_percent", -1},
                     {"padding_percent", 10}
                 }}
            }
        };
        require(
            cards.save(composition.toVariantMap()) && cards.review("spring") && cards.accept(),
            "save review explicit accept"
        );
        composition = QJsonObject::fromVariantMap(cards.draft().value("composition").toMap());
        const auto source = cards.source();
        require(cards.currentAccepted(), "exact accepted state");
        const auto count = backend.artifactCount();
        evaluate(workspace, "selectedCardId = 'picture-text'; synchronize()");
        const auto workbenchBounds = [&](const char* name) {
            const auto* item = qobject_cast<QQuickItem*>(&child(root, name));
            require(item, name);
            return item->mapRectToScene(item->boundingRect());
        };
        QJsonArray uiEvidence;
        for (const auto& size : {QSize(1280, 840), QSize(1120, 720), QSize(980, 680)}) {
            window->resize(size);
            for (const auto appearance : {1, 2}) {
                preferences.setAppearanceMode(appearance);
                for (const auto& language : {QStringLiteral("en"), QStringLiteral("zh_CN")}) {
                    preferences.setLanguageMode(language);
                    settle(200);
                    if (appearance == 1 && language == "en") {
                        const auto inspector = workbenchBounds("deckInspector");
                        const auto canvas = workbenchBounds("deckCardCanvas");
                        auto& contentTab = child(root, "deckContentTab");
                        auto& layoutTab = child(root, "deckLayoutTab");
                        click(*window, layoutTab);
                        require(
                            layoutTab.property("checked").toBool()
                                && !contentTab.property("checked").toBool()
                                && workbenchBounds("deckInspector") == inspector
                                && workbenchBounds("deckCardCanvas") == canvas,
                            "switching to Layout keeps the inspector and card canvas still"
                        );
                        click(*window, contentTab);
                        require(
                            contentTab.property("checked").toBool()
                                && !layoutTab.property("checked").toBool()
                                && workbenchBounds("deckInspector") == inspector
                                && workbenchBounds("deckCardCanvas") == canvas,
                            "switching back to Content keeps both columns in place"
                        );
                    }
                    const auto chromeColor = window->color();
                    require(
                        chromeColor.red() == chromeColor.green()
                            && chromeColor.green() == chromeColor.blue(),
                        "main UI is neutral in both appearances"
                    );
                    const auto controls = visibleButtons(window->contentItem(), *window);
                    const auto* projectButton =
                        qobject_cast<QQuickItem*>(&child(root, "deckProjectMenuButton"));
                    const auto* moreButton =
                        qobject_cast<QQuickItem*>(&child(root, "deckMoreMenuButton"));
                    require(
                        projectButton->mapToScene(QPointF(0, 0)).x()
                                >= titleBar.property("leftPadding").toDouble()
                            && moreButton->mapToScene(QPointF(moreButton->width(), 0)).x()
                                   <= window->width() - titleBar.property("rightPadding").toDouble()
                                          + 0.5,
                        "toolbar actions remain within the native window control safe areas"
                    );
                    auto* heading = qobject_cast<QQuickItem*>(&child(root, "deckProjectHeading"));
                    const auto centerY = [](const QQuickItem& item) {
                        return item.mapToScene(item.boundingRect().center()).y();
                    };
                    const auto* toolbar = qobject_cast<QQuickItem*>(&titleBar);
                    require(
                        toolbar && toolbar->height() == 44 && heading
                            && heading->property("lineCount").toInt() == 1,
                        "title toolbar has a compact single row"
                    );
                    for (const auto* name :
                         {"deckTitleWordmark", "deckProjectMenuButton", "deckProjectHeading", "deckCardSetButton",
                          "deckUndoDraft", "deckRedoDraft",
                          "deckLanguageButton", "deckAppearanceButton",
                          "deckSettingsButton", "deckSaveStatus", "cardKitAccept", "cardKitPrint",
                          "deckMoreMenuButton"}) {
                        const auto* item = qobject_cast<QQuickItem*>(&child(root, name));
                        require(item && std::abs(centerY(*item) - centerY(*toolbar)) <= 0.5,
                                "toolbar text and controls share the vertical center");
                    }
                    const auto& saveAction = child(root, "cardKitAccept");
                    require(saveAction.property("width").toInt() == 28
                                && saveAction.property("height").toInt() == 28
                                && saveAction.property("source").toUrl().path().endsWith("/save.svg")
                                && !saveAction.property("primary").toBool(),
                            "saving has a dedicated quiet icon in the native toolbar");
                    const auto& printAction = child(root, "cardKitPrint");
                    require(
                        printAction.property("width").toInt() == 28
                            && printAction.property("height").toInt() == 28
                            && printAction.property("iconSize").toInt() == 16
                            && !printAction.property("primary").toBool(),
                        "printing uses the same quiet icon scale as the adjacent actions"
                    );
                    const auto& preview = child(root, "cardKitPreviewImage");
                    const auto previewWidth = preview.property("paintedWidth").toDouble();
                    const auto previewHeight = preview.property("paintedHeight").toDouble();
                    require(
                        previewWidth > 300 && previewHeight > 400,
                        "card face dominates the workbench"
                    );
                    require(controls <= 28, "compact controls keep the resting workbench bounded");
                    const auto path =
                        QDir(directory).filePath(QString("deck-%1-%2-%3.png")
                                                     .arg(language == "en" ? "en" : "zh")
                                                     .arg(size.width())
                                                     .arg(appearance == 1 ? "light" : "dark"));
                    window->update();
                    settle(100);
                    const auto capture = window->grabWindow();
                    QJsonArray iconEvidence;
                    for (const auto* name :
                         {"deckUndoDraft",
                          "deckRedoDraft",
                          "deckLanguageButton",
                          "deckAppearanceButton",
                          "deckSettingsButton",
                          "cardKitAccept",
                          "cardKitPrint",
                          "deckMoreMenuButton",
                          "deckMoveCardUp",
                          "deckMoveCardDown",
                          "deckDuplicateCard",
                          "cardKitEnlargePreview",
                          "cardKitRowMenu-picture-text"})
                        iconEvidence.append(
                            verifyIcon(child(root, name), *window, capture, directory)
                        );
                    auto* languageButton =
                        qobject_cast<QQuickItem*>(&child(root, "deckLanguageButton"));
                    const auto iconCenter = languageButton->mapToScene(
                        QPointF(languageButton->width() / 2, languageButton->height() / 2)
                    );
                    const auto captureScale = double(capture.width()) / window->width();
                    const auto rasterSize = preview.property("sourceSize").toSize();
                    require(
                        std::abs(rasterSize.width() - previewWidth * captureScale) <= 2.0
                            && std::abs(rasterSize.height() - previewHeight * captureScale) <= 2.0,
                        "card preview raster follows fitted physical display pixels"
                    );
                    int iconPixels = 0;
                    for (int y = int((iconCenter.y() - 9) * captureScale);
                         y < int((iconCenter.y() + 9) * captureScale);
                         ++y)
                        for (int x = int((iconCenter.x() - 9) * captureScale);
                             x < int((iconCenter.x() + 9) * captureScale);
                             ++x) {
                            const auto pixel = capture.pixelColor(x, y);
                            if (appearance == 2 ? pixel.lightness() > 140 : pixel.lightness() < 120)
                                ++iconPixels;
                        }
                    require(iconPixels > 12, "toolbar icons contrast with both appearances");
                    auto* face = qobject_cast<QQuickItem*>(&child(root, "cardKitPreviewImage"));
                    const auto bounds = face->mapRectToScene(QRectF(
                        (face->width() - previewWidth) / 2,
                        (face->height() - previewHeight) / 2,
                        previewWidth,
                        previewHeight
                    ));
                    const QRectF physicalBounds(
                        bounds.topLeft() * captureScale,
                        bounds.size() * captureScale
                    );
                    const auto sampleStep = qMax(1, qRound(4 * captureScale));
                    int artworkPixels = 0;
                    for (int y = std::max(0, int(physicalBounds.top()));
                         y < std::min(capture.height(), int(physicalBounds.bottom()));
                         y += sampleStep)
                        for (int x = std::max(0, int(physicalBounds.left()));
                             x < std::min(capture.width(), int(physicalBounds.right()));
                             x += sampleStep) {
                            const auto pixel = capture.pixelColor(x, y);
                            if (std::max({pixel.red(), pixel.green(), pixel.blue()})
                                    - std::min({pixel.red(), pixel.green(), pixel.blue()})
                                > 30)
                                ++artworkPixels;
                        }
                    require(capture.save(path), "bilingual workbench screenshot");
                    require(
                        artworkPixels > 100,
                        "card artwork stays visible across language and appearance switches"
                    );
                    uiEvidence.append(
                        QJsonObject{
                            {"width", size.width()},
                            {"language", language},
                            {"appearance", appearance == 1 ? "light" : "dark"},
                            {"visible_buttons", controls},
                            {"card_width", previewWidth},
                            {"card_height", previewHeight},
                            {"icons", iconEvidence},
                            {"screenshot", path}
                        }
                    );
                }
            }
        }
        preferences.setAppearanceMode(1);
        preferences.setLanguageMode("en");
        click(*window, child(root, "cardKitEnlargePreview"));
        settle(100);
        auto& largePreview = child(root, "cardKitLargeImage");
        const auto largeRaster = largePreview.property("sourceSize").toSize();
        require(
            largePreview.property("status").toInt() == 1
                && std::abs(largeRaster.width() - largePreview.property("width").toDouble()
                                               * window->devicePixelRatio()) <= 2.0
                && std::abs(largeRaster.height() - largePreview.property("height").toDouble()
                                                * window->devicePixelRatio()) <= 2.0,
            "enlarged SVG is rendered at physical display size"
        );
        click(*window, child(root, "cardKitPreviewFit"));
        require(
            evaluate(largePreview, "x > 0 && Math.abs(2 * x + width - parent.width) <= 1").toBool(),
            "the fitted card is centered in its preview"
        );
        click(*window, child(root, "cardKitPreviewClose"));
        {
            auto& list = child(root, "cardKitCardList");
            click(*window, child(root, "cardKitRow-picture-text"));
            require(list.property("activeFocus").toBool(), "clicking a card focuses the card list");
            const auto sendKey = [&](int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
                QKeyEvent press(QEvent::KeyPress, key, modifiers);
                QKeyEvent release(QEvent::KeyRelease, key, modifiers);
                QCoreApplication::sendEvent(window, &press);
                QCoreApplication::sendEvent(window, &release);
                QCoreApplication::processEvents();
            };
            sendKey(Qt::Key_Home);
            const auto firstId = workspace.property("selectedCardId").toString();
            const auto reviewedBeforeNavigation = cards.preview();
            require(list.property("currentIndex").toInt() == 0, "Home selects the first card");
            sendKey(Qt::Key_Down, Qt::KeypadModifier);
            require(
                list.property("currentIndex").toInt() == 1
                    && workspace.property("selectedCardId").toString() != firstId,
                "keyboard navigation updates the editor immediately"
            );
            sendKey(Qt::Key_End);
            require(list.property("currentIndex").toInt() == 2, "End selects the final card");
            sendKey(Qt::Key_Up);
            require(list.property("currentIndex").toInt() == 1, "Up selects the preceding card");
            click(*window, child(root, "cardKitRow-picture-text"));
            require(
                list.property("currentIndex").toInt() == 2,
                "a row click updates the list index after keyboard navigation"
            );
            require(wait([&] {
                return value(workspace, "previewSnapshot").toMap().value("selected_card_id") == "picture-text";
            }, 4000) && cards.preview() == reviewedBeforeNavigation,
                "rapid navigation displays the latest card without replacing the review");
            auto& search = child(root, "deckCardSearch");
            evaluate(workspace, "cardQuery = 'picture'");
            sendKey(Qt::Key_F, Qt::ControlModifier);
            require(search.property("activeFocus").toBool() && search.property("selectedText") == "picture",
                    "Find selects the existing card search for replacement");
            sendKey(Qt::Key_Escape);
            require(workspace.property("cardQuery").toString().isEmpty()
                        && workspace.property("selectedCardId") == "picture-text",
                    "Escape clears Find without moving to another card");
            const auto order = [&] {
                QStringList ids;
                for (const auto& card : value(workspace, "cards").toList())
                    ids.append(card.toMap().value("id").toString());
                return ids.join(',');
            };
            const auto beforeOrder = order();
            const auto undoOrder = [&] {
                require(evaluate(workspace, "restoreDraft(false)").toBool() && order() == beforeOrder,
                        "each order operation is one undo step");
                settle();
            };
            click(*window, child(root, "cardKitRow-picture-text"));
            sendKey(Qt::Key_Up, Qt::AltModifier);
            require(order() == "spring,picture-text,landscape", "Alt+Up moves one position");
            undoOrder();
            sendKey(Qt::Key_Up, Qt::AltModifier | Qt::ShiftModifier);
            require(order() == "picture-text,spring,landscape", "Alt+Shift+Up jumps to the top");
            undoOrder();
            click(*window, child(root, "cardKitRow-spring"));
            click(*window, child(root, "cardKitRowMenu-spring"));
            click(*window, child(root, "cardKitMoveBottom"));
            require(order() == "landscape,picture-text,spring", "the menu moves a card straight to the bottom");
            undoOrder();
            click(*window, child(root, "cardKitRow-picture-text"));
            sendKey(Qt::Key_M, Qt::ControlModifier | Qt::ShiftModifier);
            require(child(root, "cardKitMovePositionDialog").property("opened").toBool(),
                    "the exact-position keyboard command opens its dialog");
            child(root, "cardKitMovePosition").setProperty("value", 2);
            click(*window, child(root, "cardKitApplyMovePosition"));
            require(order() == "spring,picture-text,landscape", "an exact position uses the full set");
            undoOrder();
            click(*window, child(root, "cardKitRow-spring"));
            click(*window, child(root, "cardKitRow-picture-text"), 80, Qt::ControlModifier);
            require(value(workspace, "orderCardIds").toList().size() == 2,
                    "the list supports modifier-click selection without changing chat scope");
            click(*window, child(root, "cardKitRowMenu-picture-text"));
            click(*window, child(root, "cardKitMoveTop"));
            require(order() == "spring,picture-text,landscape", "moving several cards preserves their order");
            undoOrder();
            click(*window, child(root, "cardKitRow-picture-text"));
            const auto start = workbenchBounds("cardKitOrderGrip-picture-text").center();
            const auto target = QPointF(start.x(), workbenchBounds("cardKitRow-spring").top() + 7);
            const auto mouse = [&](QEvent::Type type, QPointF point, Qt::MouseButton button, Qt::MouseButtons buttons) {
                QMouseEvent event(type, point, window->mapToGlobal(point.toPoint()), button, buttons, Qt::NoModifier);
                QCoreApplication::sendEvent(window, &event);
                QCoreApplication::processEvents();
            };
            mouse(QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
            mouse(QEvent::MouseMove, start - QPointF(0, 18), Qt::NoButton, Qt::LeftButton);
            mouse(QEvent::MouseMove, target, Qt::NoButton, Qt::LeftButton);
            mouse(QEvent::MouseButtonRelease, target, Qt::LeftButton, Qt::NoButton);
            require(wait([&] { return order() == "picture-text,spring,landscape"; }, 2000),
                    "dragging the row handle reorders the card at the indicated boundary");
            undoOrder();
            evaluate(workspace, "reloadSavedDraft()");
            require(order() == beforeOrder && cards.currentAccepted() && cards.source() == source,
                    "the original accepted order and export source still reopen after undo");
        }
        click(*window, child(root, "deckImageMenuButton"));
        evaluate(workspace, "selectedCardId = 'landscape'");
        evaluate(child(root, "cardKitGenerateArtwork"), "triggered()");
        require(
            !child(root, "deckCodexChatPanel").property("open").toBool()
                && workspace.property("selectedCardId").toString() == "landscape",
            "late image-menu action cannot retarget another card"
        );
        click(*window, child(root, "cardKitRow-landscape"));
        require(
            child(root, "deckTextFields").property("visible").toBool() == false,
            "complete-image mode starts with image and copies rather than hidden text forms"
        );
        click(*window, child(root, "deckHiddenTextToggle"));
        require(
            child(root, "deckTextFields").property("visible").toBool()
                && child(root, "cardKitRules").property("text").toString()
                       == "Preserved hidden text",
            "hidden text remains available without changing layout or contents"
        );
        click(*window, child(root, "deckHiddenTextToggle"));
        require(
            window->grabWindow().save(QDir(directory).filePath("deck-image-en-1120.png")),
            "image-first inspector screenshot"
        );
        click(*window, child(root, "cardKitRow-picture-text"));
        click(*window, child(root, "deckLayoutTab"));
        require(
            window->grabWindow().save(QDir(directory).filePath("deck-layout-en-1120.png")),
            "whole-set layout inspector screenshot"
        );
        click(*window, child(root, "deckContentTab"));
        auto* printButton = qobject_cast<QQuickItem*>(&child(root, "cardKitPrint"));
        require(printButton && printButton->isVisible(), "print entry visible");
        const auto printRect = printButton->mapRectToScene(printButton->boundingRect());
        require(
            printRect.bottom() <= window->height() && printRect.right() <= window->width(),
            "1120 print action within window"
        );
        preferences.setLanguageMode("zh_CN");
        settle(200);
        require(
            child(root, "cardKitPrint").property("toolTipText").toString()
                    == QString::fromUtf8("打印…")
                && child(root, "cardKitPrint").property("accessibleName").toString()
                       == QString::fromUtf8("打印…"),
            "live Chinese print tooltip and accessible name"
        );
        require(
            window->grabWindow().save(QDir(directory).filePath("deck-zh-1120.png")),
            "Chinese actual window screenshot"
        );
        preferences.setLanguageMode("en");
        settle();
        click(*window, child(root, "deckMoreMenuButton"));
        require(
            child(root, "cardKitExport").property("enabled").toBool()
                && evaluate(child(root, "cardKitExport"), "icon.source.toString()").toString().endsWith("/export.svg"),
            "accepted card files remain available under the file export icon"
        );
        require(
            window->grabWindow().save(QDir(directory).filePath("deck-more-en-1120.png")),
            "version and archive menu screenshot"
        );
        evaluate(child(root, "deckMoreMenu"), "close()");
        click(*window, child(root, "cardKitPrint"));
        const auto awaitPrint = [&] { return wait([&] { return printing.ready(); }, 6000); };
        const auto awaitPage = [&](int index) {
            return wait([&] {
                return !printing.loadingPage() && printing.pageIndex() == index
                       && !printing.previewSource().isEmpty();
            }, 6000);
        };
        const auto awaitSheetImage = [&] {
            auto& image = child(root, "cardPrintSheetPreview");
            return wait([&] {
                return image.property("status").toInt() == 1
                       && image.property("source").toUrl() == QUrl(printing.previewSource())
                       && image.property("paintedWidth").toDouble() > 0;
            }, 6000);
        };
        require(
            cards.source() == source && backend.artifactCount() == count,
            "opening print does not reaccept or switch content"
        );
        require(
            awaitPrint() && printing.plan().value("page_count").toInt() == 2
                && printing.plan().value("total_copies").toInt() == 12,
            "12 copies create full and partial pages"
        );
        auto& printDialog = child(root, "cardPrintDialog");
        {
            const auto previousSize = window->size();
            const auto previousLanguage = preferences.languageMode();
            const auto selectedCard = workspace.property("selectedCardId");
            const auto backInWorkbench = [&] {
                return wait([&] { return !printDialog.property("visible").toBool(); }, 3000)
                       && window->isVisible() && backend.projectOpen() && cards.source() == source
                       && workspace.property("selectedCardId") == selectedCard;
            };
            const auto reopenPrint = [&] {
                click(*window, child(root, "cardKitPrint"));
                return awaitPrint()
                       && wait([&] { return printDialog.property("opened").toBool(); }, 3000);
            };
            window->resize(980, 680);
            preferences.setLanguageMode("zh_CN");
            require(awaitSheetImage(), "narrow print preview has a rendered sheet");
            settle();
            auto& headerClose = child(root, "cardPrintCloseHeader");
            auto* headerButton = qobject_cast<QQuickItem*>(&headerClose);
            auto* toolbarItem = qobject_cast<QQuickItem*>(&titleBar);
            auto* background = printDialog.property("background").value<QQuickItem*>();
            require(headerButton && toolbarItem && background, "actual print and title bar items");
            const auto toolbarRect = toolbarItem->mapRectToScene(toolbarItem->boundingRect());
            const auto dialogRect = background->mapRectToScene(background->boundingRect());
            const auto closeRect = headerButton->mapRectToScene(headerButton->boundingRect());
            require(dialogRect.top() > toolbarRect.bottom()
                        && QRectF(0, 0, window->width(), window->height()).contains(dialogRect)
                        && dialogRect.contains(closeRect) && closeRect.center().x() > dialogRect.center().x()
                        && closeRect.center().y() < dialogRect.center().y(),
                    "print preview and its top-right close button clear the integrated title bar");
            require(headerClose.property("accessibleName").toString() == QStringLiteral("关闭拼版预览")
                        && window->grabWindow().save(QDir(directory).filePath("deck-print-close-zh-980.png")),
                    "the Chinese print close control has a label and appears in the narrow window");
            click(*window, headerClose);
            require(backInWorkbench() && reopenPrint(), "the dialog close button returns to the current card");
            require(!window->close() && backInWorkbench() && reopenPrint(),
                    "the window close request dismisses print preview while keeping the project open");
#if __has_include(<QtTest/qtestkeyboard.h>)
            window->requestActivate();
            require(QTest::qWaitForWindowActive(window, 3000), "activate Deck for print close shortcut");
            const auto closeKey = QKeySequence(QKeySequence::Close)[0];
            qt_handleKeyEvent(window, QEvent::KeyPress, closeKey.key(), closeKey.keyboardModifiers());
            qt_handleKeyEvent(window, QEvent::KeyRelease, closeKey.key(), closeKey.keyboardModifiers());
            require(backInWorkbench() && reopenPrint(), "the standard close shortcut dismisses print preview");
#endif
            preferences.setLanguageMode(previousLanguage);
            window->resize(previousSize);
            settle();
        }
        const auto tightOptions = printing.plan().value("options").toMap();
        require(
            tightOptions.value("cut_line_style").toString() == "dashed_grid"
                && std::abs(tightOptions.value("gap_mm").toDouble() - 0.2) < 0.0001
                && tightOptions.value("gap_mm") == tightOptions.value("stroke_width_mm"),
            "default sheet uses a single line-width gap and shared dashed cut guides"
        );
        {
            const auto previousSize = window->size();
            window->resize(1120, 920);
            settle();
            auto& fineAdjustments = child(root, "cardPrintAdvanced");
            const auto& pdfExport = child(root, "cardPrintExport");
            require(
                fineAdjustments.property("iconSource").toUrl().path().endsWith("/sliders-horizontal.svg")
                    && pdfExport.property("iconSource").toUrl().path().endsWith("/export.svg")
                    && pdfExport.property("enabled").toBool(),
                "print fine adjustments and PDF export have distinct action icons"
            );
            require(awaitSheetImage() && window->grabWindow().save(QDir(directory).filePath("deck-print-controls.png")),
                    "visible print fine-adjustment and PDF export actions");
            click(*window, fineAdjustments);
            require(printDialog.property("advanced").toBool(), "fine adjustments expand in the print dialog");
            click(*window, fineAdjustments);
            require(!printDialog.property("advanced").toBool(), "fine adjustments collapse again");
            window->resize(previousSize);
            settle();
        }
        auto& marginControl = child(root, "cardPrint-margin_mm");
        require(
            marginControl.property("visible").toBool()
                && !printDialog.property("advanced").toBool(),
            "paper margin is available without opening fine adjustments"
        );
        {
            evaluate(printDialog,
                     "useFixedSize(); keepProportions = false; "
                     "setOption('card_width_mm', 63); setOption('card_height_mm', 88); "
                     "setOption('margin_mm', 5)");
            require(awaitPrint() && awaitSheetImage(), "prepare the fixed-size sheet margin guide");
            auto& guide = child(root, "cardPrintMarginGuide");
            const auto& corners = child(root, "cardPrintMarginCorners");
            const auto& pageImage = child(root, "cardPrintSheetPreview");
            const auto guideWidthFraction = [&] {
                return guide.property("width").toDouble() / pageImage.property("paintedWidth").toDouble();
            };
            auto* field = marginControl.property("contentItem").value<QQuickItem*>();
            require(field, "paper margin has an editable text field");
            require(guide.property("visible").toBool() && corners.property("count").toInt() == 4,
                    "the sheet preview shows all four margin corners before editing");
            require(std::abs(guideWidthFraction() - (1.0 - 10.0 / 210.0)) < 0.001,
                    "the initial margin corners mark the inner A4 area");
            click(*window, *field);
#if __has_include(<QtTest/qtestkeyboard.h>)
            evaluate(*field, "selectAll()");
            qt_handleKeyEvent(window, QEvent::KeyPress, Qt::Key_8, Qt::NoModifier, "8");
            qt_handleKeyEvent(window, QEvent::KeyRelease, Qt::Key_8, Qt::NoModifier, "8");
            qt_handleKeyEvent(window, QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            qt_handleKeyEvent(window, QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
#else
            marginControl.setProperty("value", 80);
            require(QMetaObject::invokeMethod(&marginControl, "valueModified"), "edit the fixed-size margin");
#endif
            require(wait([&] {
                return printing.ready() && printing.plan().value("options").toMap().value("margin_mm").toDouble() == 8.0;
            }, 6000) && awaitSheetImage(), "the typed minimum margin reaches the prepared sheet");
            const auto fixed = printing.plan().value("options").toMap();
            require(fixed.value("card_width_mm").toDouble() == 63.0
                        && fixed.value("card_height_mm").toDouble() == 88.0
                        && printing.plan().value("slots_per_page").toInt() == 9
                        && guide.property("visible").toBool()
                        && std::abs(guideWidthFraction() - (1.0 - 16.0 / 210.0)) < 0.001,
                    "the margin boundary moves even when the centered fixed-size cards still fit");
            require(window->grabWindow().save(QDir(directory).filePath("deck-print-margin.png")),
                    "fixed-size paper margin evidence");

            auto& fitPaper = child(root, "cardPrintFitPaper");
            click(*window, fitPaper);
            require(awaitPrint() && awaitSheetImage() && fitPaper.property("selected").toBool(),
                    "fit-to-paper is available next to the paper margin");
            const auto fittedPlan = printing.plan();
            const auto fitted = fittedPlan.value("options").toMap();
            const auto columns = fittedPlan.value("columns").toInt();
            const auto rows = fittedPlan.value("rows").toInt();
            const auto gap = fitted.value("gap_mm").toDouble();
            const auto remainingWidth = fittedPlan.value("sheet_width_mm").toDouble() - 16.0
                - columns * fitted.value("card_width_mm").toDouble() - (columns - 1) * gap;
            const auto remainingHeight = fittedPlan.value("sheet_height_mm").toDouble() - 16.0
                - rows * fitted.value("card_height_mm").toDouble() - (rows - 1) * gap;
            require(columns == 3 && rows == 3 && fitted.value("margin_mm").toDouble() == 8.0
                        && fitted.value("card_width_mm").toDouble() > 63.0
                        && remainingWidth >= 0 && remainingHeight >= 0
                        && std::min(remainingWidth, remainingHeight) < 0.5
                        && guide.property("visible").toBool(),
                    "fit-to-paper uses the selected rows and columns and fills the available area proportionally");
            require(window->grabWindow().save(QDir(directory).filePath("deck-print-fit-area.png")),
                    "proportional layout and corner guides in the real sheet preview");
            require(evaluate(printDialog, "resetLayout()").toBool() && awaitPrint(),
                    "restore the default grid after the fixed-size margin check");
        }
        evaluate(printDialog, "setOption('margin_mm', 10); refresh()");
        marginControl.setProperty("value", 120);
        require(QMetaObject::invokeMethod(&marginControl, "valueModified"), "edit paper margin");
        require(
            printing.preparing() && !printing.ready()
                && !child(root, "cardPrintExport").property("enabled").toBool(),
            "an outdated background plan cannot be exported while the latest margin is pending"
        );
        require(awaitPrint(), "background preparation publishes the latest settings");
        const auto insetOptions = printing.plan().value("options").toMap();
        require(
            printing.ready() && insetOptions.value("margin_mm").toDouble() == 12.0
                && insetOptions.value("card_height_mm").toDouble()
                       < tightOptions.value("card_height_mm").toDouble(),
            "increasing the paper margin recomputes the physical card grid"
        );
        evaluate(printDialog, "contentMode = 1; chooseGrid(2,3); closeLayout()");
        settle(100);
        click(*window, child(root, "cardKitPrint"));
        require(
            awaitPrint()
                && printing.plan().value("options").toMap().value("margin_mm").toDouble() == 12.0
                && printing.plan().value("columns").toInt() == 2
                && printing.plan().value("rows").toInt() == 3
                && printing.plan().value("total_copies").toInt() == 3,
            "returning to cards before the refresh timer fires preserves sheet choices"
        );
        {
            CardPrintController reopened(backend, documents.cli(), QDir(directory).filePath("deck.conf"));
            const auto persisted = reopened.savedLayout(printDialog.property("layoutIdentity").toString());
            require(
                persisted.value("gridColumns").toInt() == 2 && persisted.value("gridRows").toInt() == 3
                    && persisted.value("options").toMap().value("margin_mm").toDouble() == 12.0,
                "a new print controller reads this card set's confirmed print settings from disk"
            );
        }
        evaluate(printDialog, "closeLayout()");
        settle(100);
        evaluate(printDialog, "sessionLayouts = []");
        click(*window, child(root, "cardKitPrint"));
        require(
            awaitPrint() && printing.plan().value("columns").toInt() == 2
                && printing.plan().value("rows").toInt() == 3
                && printing.plan().value("total_copies").toInt() == 3,
            "printing restores persisted choices with no session cache"
        );
        require(evaluate(printDialog, "resetLayout()").toBool() && awaitPrint(), "reset saved sheet choices");
        require(
            printing.plan().value("options").toMap().value("margin_mm").toDouble() == 5.0
                && printing.plan().value("columns").toInt() == 3
                && printing.plan().value("total_copies").toInt() == 12,
            "reset restores the default layout and authored quantities"
        );
        const auto planRequestPath = QDir(directory).filePath("print-plan-request.json");
        write(
            planRequestPath,
            {{"action", "print_plan"},
             {"source", QJsonObject::fromVariantMap(source)},
             {"options", QJsonObject::fromVariantMap(printing.plan().value("options").toMap())},
             {"imposition",
              QJsonObject::fromVariantMap(printing.plan().value("imposition").toMap())}}
        );
        const auto fullPlan =
            documents.cli().run({"card-kit", project, planRequestPath})["print_plan"].toObject();
        require(
            fullPlan["page_count"].toInt() == printing.plan().value("page_count").toInt(),
            "CLI and desktop consume the same print plan"
        );
        write(QDir(directory).filePath("print-plan.json"), fullPlan);
        const auto plan = card_print::prepare(fullPlan);
        verifyDashedCutGuides(*plan);
        {
            int changes = 0;
            const auto connection =
                QObject::connect(&printing, &CardPrintController::previewChanged, &printing, [&] {
                    ++changes;
                });
            require(printing.showPage(0) && changes == 0, "current print page is a no-op");
            const auto first = printing.previewSource();
            click(*window, child(root, "cardPrintNext"), 0);
            require(printing.loadingPage() && printing.requestedPageIndex() == 1
                        && printing.pageIndex() == 0 && printing.previewSource() == first,
                    "an uncached page request returns before replacing the displayed page");
            require(awaitPage(1), "the requested sheet finishes in the background");
            const auto second = printing.previewSource();
            require(
                printing.pageIndex() == 1 && first != second && changes == 1,
                "the Next button displays the second page"
            );
            click(*window, child(root, "cardPrintPrevious"));
            require(
                printing.pageIndex() == 0 && printing.previewSource() == first && changes == 2,
                "the Previous button restores the first page with identical bytes"
            );
            require(
                !printing.showPage(-1) && !printing.showPage(2) && printing.previewSource() == first
                    && changes == 2,
                "invalid pages preserve the current preview"
            );
            constexpr int repetitions = 16;
            QElapsedTimer timer;
            timer.start();
            for (int i = 0; i < repetitions; ++i) {
                const auto index = (i + 1) % 2;
                require(
                    printing.showPage(index)
                        && printing.previewSource() == (index ? second : first),
                    "cached print navigation preserves the exact page bytes"
                );
            }
            const auto cachedNs = timer.nsecsElapsed();
            timer.restart();
            for (int i = 0; i < repetitions; ++i) {
                const auto index = (i + 1) % 2;
                QByteArray png;
                QBuffer buffer(&png);
                require(buffer.open(QIODevice::WriteOnly), "preview encoding buffer");
                require(
                    card_print::preview(*plan, index).save(&buffer, "PNG"),
                    "encode reference page"
                );
                const auto expected =
                    "data:image/png;base64," + QString::fromLatin1(png.toBase64());
                const auto& actual = index ? second : first;
                if (expected != actual) {
                    const auto bytes = QByteArray::fromBase64(actual.section(',', 1).toLatin1());
                    const auto prefix = QDir(directory).filePath(QString("page-%1").arg(index + 1));
                    QImage::fromData(bytes).save(prefix + "-cached.png");
                    QImage::fromData(png).save(prefix + "-reference.png");
                    throw std::runtime_error(QString("Cached PNG differs from the shared painter "
                        "on page %1 at comparison %2 (%3 vs %4 bytes)")
                        .arg(index + 1).arg(i + 1).arg(bytes.size()).arg(png.size()).toStdString());
                }
            }
            const auto uncachedNs = timer.nsecsElapsed();
            QObject::disconnect(connection);
            write(
                QDir(directory).filePath("print-preview-cache.json"),
                {{"alternating_page_requests", repetitions},
                 {"cached_navigation_ms", cachedNs / 1e6},
                 {"reference_render_and_encode_ms", uncachedNs / 1e6},
                 {"identical_reference_png", true},
                 {"same_page_emits_no_change", true}}
            );
        }
        require(
            card_print::preview(*plan, 0).save(QDir(directory).filePath("print-page-1.png"))
                && card_print::preview(*plan, 1).save(QDir(directory).filePath("print-page-2.png")),
            "actual shared painter previews"
        );
        require(
            awaitSheetImage() && window->grabWindow().save(QDir(directory).filePath("deck-print-en-1120.png")),
            "print layout actual window"
        );
        const auto previousPlanVersion = printing.version();
        const auto previousPlanPreview = printing.previewSource();
        click(*window, child(root, "cardSheetPreset-2x3"));
        require(
            awaitPrint() && printing.plan().value("columns").toInt() == 2
                && printing.plan().value("rows").toInt() == 3
                && printing.plan().value("page_count").toInt() == 2,
            "quick grid applies exact two-column three-row layout"
        );
        {
            const auto changedPage = printing.previewSource();
            require(
                changedPage != previousPlanPreview && printing.showPage(1) && printing.loadingPage()
                    && printing.showPage(0) && !printing.loadingPage()
                    && printing.previewSource() == changedPage && printing.showPage(1)
                    && awaitPage(1) && printing.showPage(0) && printing.previewSource() == changedPage,
                "fresh plan ignores obsolete page requests and preserves the exact cached first page"
            );
        }
        const auto stalePdf = QDir(directory).filePath("stale-print.pdf");
        require(
            !printing.exportPdf(QUrl::fromLocalFile(stalePdf), previousPlanVersion)
                && !QFileInfo::exists(stalePdf),
            "changed sheet rejects stale export snapshot"
        );
        evaluate(printDialog, "contentMode = 1; refresh()");
        require(
            awaitPrint() && printing.plan().value("total_copies").toInt() == 3
                && printing.plan().value("page_count").toInt() == 1,
            "different designs mix on one A4 sheet without changing authored quantities"
        );
        require(
            awaitSheetImage() && window->grabWindow().save(QDir(directory).filePath("deck-print-mixed.png")),
            "mixed sheet screenshot"
        );
        const auto mixedPdf = QDir(directory).filePath("mixed-native.pdf");
        require(
            printing.exportPdf(QUrl::fromLocalFile(mixedPdf), printing.version())
                && wait([&] { return !printing.running(); }) && printing.error().isEmpty(),
            "mixed-card sheet exports through the same native PDF writer"
        );
        {
            PdfOpenProbe probe;
            QDesktopServices::setUrlHandler("file", &probe, "open");
            struct ResetPdfHandler {
                ~ResetPdfHandler() {
                    QDesktopServices::unsetUrlHandler("file");
                }
            } resetHandler;
            require(
                printing.exportedPdf() == QUrl::fromLocalFile(mixedPdf)
                    && child(root, "cardPrintOpenPdf").property("visible").toBool(),
                "successful export exposes the exact PDF and open action"
            );
            click(*window, child(root, "cardPrintOpenPdf"));
            require(
                probe.opened == QUrl::fromLocalFile(mixedPdf),
                "open action hands the exact PDF to its reader"
            );
            probe.opened.clear();
            const auto movedPdf = QDir(directory).filePath("mixed-moved.pdf");
            require(QFile::rename(mixedPdf, movedPdf), "move the temporary exported PDF");
            require(
                !printing.openExportedPdf() && probe.opened.isEmpty(),
                "missing PDF cannot open a stale destination"
            );
            require(QFile::rename(movedPdf, mixedPdf), "restore the temporary PDF fixture");
        }
        {
            const auto folder = QUrl::fromLocalFile(directory);
            const auto suggestion = printing.suggestedPdfDestination(folder);
            const QFileInfo proposed(suggestion.toLocalFile());
            require(
                suggestion.isLocalFile()
                    && proposed.dir().canonicalPath() == QFileInfo(directory).canonicalFilePath()
                    && proposed.fileName().endsWith(".pdf") && !proposed.exists(),
                "PDF suggestion uses a fresh name in the chosen output folder"
            );
            QFile existing(suggestion.toLocalFile());
            require(
                existing.open(QIODevice::WriteOnly) && existing.write("existing export") == 15,
                "create a prior filename fixture"
            );
            existing.close();
            const auto next = printing.suggestedPdfDestination(folder);
            require(
                next != suggestion && QFileInfo(next.toLocalFile()).fileName().endsWith(" (2).pdf")
                    && existing.size() == 15,
                "repeated export suggests a numbered filename without altering the existing file"
            );
            const auto fallback = printing.suggestedPdfDestination(QUrl::fromLocalFile(project));
            require(
                fallback.isEmpty()
                    || (QFileInfo(fallback.toLocalFile()).dir().canonicalPath()
                            == QFileInfo(
                                   QStandardPaths::writableLocation(
                                       QStandardPaths::DocumentsLocation
                                   )
                            )
                                   .canonicalFilePath()
                        && !fallback.toLocalFile().startsWith(project + "/")),
                "project bundles are never suggested as PDF destinations"
            );
        }
        evaluate(
            printDialog,
            "contentMode = 2; selectedCardId = 'landscape'; fillSheet = true; refresh()"
        );
        require(
            awaitPrint() && printing.plan().value("total_copies").toInt() == 6,
            "one selected card repeats across the complete six-up sheet"
        );
        require(
            printing.exportedPdf().isEmpty()
                && !child(root, "cardPrintOpenPdf").property("visible").toBool(),
            "changing the sheet clears the old PDF open action"
        );
        auto* gridNumber = qobject_cast<QQuickItem*>(&child(root, "cardPrintColumns"));
        auto* fillCheck = qobject_cast<QQuickItem*>(&child(root, "cardPrintFillSheet"));
        require(
            gridNumber && fillCheck && gridNumber->height() <= 30 && fillCheck->height() <= 30,
            "numeric and checkbox controls use compact desktop density"
        );
        window->resize(980, 720);
        preferences.setAppearanceMode(2);
        preferences.setLanguageMode("zh_CN");
        settle(200);
        require(
            child(root, "cardPrintContent").property("currentIndex").toInt() == 2
                && child(root, "cardPrintContent").property("displayText").toString()
                       == QString::fromUtf8("单卡重复")
                && child(root, "cardPrintSelectedCard").property("currentIndex").toInt() == 1,
            "language switch preserves the displayed repeat mode and selected card"
        );
        require(
            awaitSheetImage() && window->grabWindow().save(
                QDir(directory).filePath("deck-print-repeat-zh-dark-980.png")
            ),
            "compact dark Chinese sheet screenshot"
        );
        const auto repeatPdf = QDir(directory).filePath("repeat-native.pdf");
        require(
            printing.exportPdf(QUrl::fromLocalFile(repeatPdf), printing.version())
                && wait([&] { return !printing.running(); }) && printing.error().isEmpty(),
            "single-card repeat exports a real PDF"
        );
        window->resize(1120, 780);
        preferences.setAppearanceMode(1);
        preferences.setLanguageMode("en");
        evaluate(printDialog, "contentMode = 0; chooseGrid(3,3); refresh()");
        require(awaitPrint(), "return to the default print setup");
        require(
            cards.source() == source && backend.artifactCount() == count,
            "imposition never creates a revision or changes the accepted source"
        );
        const auto pdf = QDir(directory).filePath("cards-native.pdf");
        require(
            printing.exportPdf(QUrl::fromLocalFile(pdf), printing.version())
                && wait([&] { return !printing.running(); }),
            "same native PDF writer complete"
        );
        require(QFileInfo(pdf).size() > 1000 && printing.error().isEmpty(), "real PDF published");
        require(
            !printing.exportPdf(QUrl::fromLocalFile(pdf), printing.version())
                || wait([&] { return !printing.running(); }),
            "repeated export settles"
        );
        require(!printing.error().isEmpty(), "existing PDF is never overwritten");
        require(
            printing.exportedPdf().isEmpty(),
            "failed export cannot retain a successful PDF action"
        );
        const auto pdfRequest = QDir(directory).filePath("pdf-request.json");
        write(
            pdfRequest,
            {{"schema", "deck.pdf-export/1"},
             {"project", QString(project).replace("/private/tmp/", "/tmp/")},
             {"source", QJsonObject::fromVariantMap(source)},
             {"imposition", QJsonObject{{"columns", 2}, {"rows", 2}, {"content", "one_each"}}},
             {"destination", QDir(directory).filePath("cards-cli.pdf")}}
        );
        const auto exported = documents.cli().run(
            {"print-pdf",
             project,
             pdfRequest,
             "--desktop",
             QCoreApplication::applicationFilePath()},
            60000
        );
        require(
            exported["independently_verified"].toBool()
                && exported["output"].toObject()["blake3"].toString().size() == 64,
            "AI CLI produces independently verified actual PDF with alias path and omitted options"
        );
        evaluate(child(root, "cardPrintDialog"), "close()");
        evaluate(root, "openDocument(" + literal(project) + ", " + literal(kit) + ")");
        require(
            backend.bundlePath() == QFileInfo(project).canonicalFilePath()
                && cards.draft().value("artifact_id").toString() == kit,
            "Unicode space hash path reopens through production navigation"
        );
        require(
            QJsonObject::fromVariantMap(cards.draft().value("composition").toMap()) == composition,
            "full card data persists after reopen"
        );
        {
            require(cards.beginNew(), "separate selected-print regression kit");
            const QJsonObject selectedComposition{
                {"name", "Selected copy regression"},
                {"layout", QJsonObject{{"mode", "text"}}},
                {"cards",
                 QJsonArray{
                     QJsonObject{{"id", "many"}, {"title", "Many"}, {"quantity", 300}},
                     QJsonObject{{"id", "one"}, {"title", "One"}, {"quantity", 1}}
                 }}
            };
            require(
                cards.save(selectedComposition.toVariantMap()) && cards.review("one")
                    && cards.accept(),
                "accept selected-print regression cards"
            );
            const auto selectedSource = cards.source();
            const QVariantMap each{{"columns", 1}, {"rows", 1}, {"content", "one_each"}};
            require(
                printing.prepare(selectedSource, {}, each)
                    && printing.plan().value("page_count").toInt() == 2,
                "one-each ignores the authored 300-copy quantity in the native consumer"
            );
            const QVariantMap repeated{
                {"columns", 1},
                {"rows", 1},
                {"content", "repeat"},
                {"card_id", "one"},
                {"copies", 1}
            };
            require(
                printing.prepare(selectedSource, {}, repeated)
                    && printing.plan().value("total_copies").toInt() == 1,
                "one selected copy prepares through the packaged CLI"
            );
            const auto selectedPdf = QDir(directory).filePath("selected-copy-native.pdf");
            require(
                printing.exportPdf(QUrl::fromLocalFile(selectedPdf), printing.version())
                    && wait([&] { return !printing.running(); }) && printing.error().isEmpty()
                    && QFileInfo(selectedPdf).size() > 1000,
                "selected copy exports a real native PDF"
            );
            require(
                !printing.prepare(selectedSource, {}, {{"columns", 1}, {"rows", 1}}),
                "authored quantities still enforce the physical page limit"
            );
            require(
                cards.source() == selectedSource
                    && cards.draft()
                               .value("composition")
                               .toMap()
                               .value("cards")
                               .toList()
                               .first()
                               .toMap()
                               .value("quantity")
                               .toInt()
                           == 300,
                "selected printing never rewrites authored quantities or accepted identity"
            );
            const auto openCurrentSheet = [&] {
                const auto sourceJson =
                    QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(cards.source()))
                                          .toJson(QJsonDocument::Compact));
                const auto cardsJson = QString::fromUtf8(
                    QJsonDocument(
                        QJsonArray::fromVariantList(
                            cards.draft().value("composition").toMap().value("cards").toList()
                        )
                    )
                        .toJson(QJsonDocument::Compact)
                );
                return evaluate(
                           printDialog,
                           "openForSource(" + sourceJson + ", {}, " + cardsJson + ", 'many')"
                )
                    .toBool();
            };
            require(openCurrentSheet(), "open a different card set in the layout dialog");
            require(
                printDialog.property("gridColumns").toInt() == 3
                    && printDialog.property("contentMode").toInt() == 0,
                "new card sets receive their own default layout"
            );
            evaluate(
                printDialog,
                "keepProportions = false; setOption('card_width_mm', 50); "
                "setOption('card_height_mm', 70); "
                "setOption('margin_mm', 8); setOption('stroke_width_mm', 0.4); "
                "contentMode = 2; selectedCardId = 'one'; fillSheet = false; repeatCopies = 5; "
                "closeLayout()"
            );
            settle(100);
            const QVariantMap versionSheet{
                {"columns", 1},
                {"rows", 1},
                {"content", "repeat"},
                {"card_id", "many"},
                {"copies", 2}
            };
            require(
                printing.prepare(selectedSource, {}, versionSheet),
                "prime the old version's preview cache"
            );
            const auto oldVersion = printing.version();
            const auto oldFirst = printing.previewSource();
            require(printing.showPage(1) && awaitPage(1), "prime the old version's second page");
            const auto oldSecond = printing.previewSource();
            auto changed = selectedComposition;
            changed["name"] = QString::fromUtf8("更新 / Cards: title");
            changed["cards"] =
                QJsonArray{QJsonObject{{"id", "many"}, {"title", "Updated"}, {"quantity", 300}}};
            require(
                cards.save(changed.toVariantMap()) && cards.review("many") && cards.accept(),
                "accept revised card content with the old repeat selection removed"
            );
            const auto revisedSource = cards.source();
            require(
                revisedSource.value("artifact_id") == selectedSource.value("artifact_id")
                    && revisedSource.value("revision_id") != selectedSource.value("revision_id")
                    && printing.prepare(revisedSource, {}, versionSheet, true)
                    && printing.pageIndex() == 0,
                "prepare the new revision of the same card set and sheet settings"
            );
            const auto newFirst = printing.previewSource();
            require(
                newFirst != oldFirst && printing.showPage(1) && awaitPage(1)
                    && printing.previewSource() != oldSecond && printing.showPage(0)
                    && printing.previewSource() == newFirst,
                "the new revision replaces both cached pages and is stable on return"
            );
            const auto obsoletePdf = QDir(directory).filePath("obsolete-version.pdf");
            require(
                !printing.exportPdf(QUrl::fromLocalFile(obsoletePdf), oldVersion)
                    && !QFileInfo::exists(obsoletePdf),
                "a destination chosen for the old revision cannot export the new sheet"
            );
            require(
                printing.prepare(selectedSource, {}, versionSheet, true)
                    && printing.pageIndex() == 0 && printing.previewSource() == oldFirst
                    && printing.showPage(1) && awaitPage(1) && printing.previewSource() == oldSecond,
                "the historical revision still produces its exact pages"
            );
            require(openCurrentSheet() && awaitPrint(), "reopen layout after accepting a new card version");
            const auto restoredOptions = printing.plan().value("options").toMap();
            require(
                printing.plan().value("source").toMap() == cards.source()
                    && printing.plan().value("name").toString()
                           == QString::fromUtf8("更新 / Cards: title")
                    && printDialog.property("selectedCardId").toString() == "many"
                    && printing.plan().value("total_copies").toInt() == 5
                    && restoredOptions.value("card_width_mm").toDouble() == 50.0
                    && restoredOptions.value("card_height_mm").toDouble() == 70.0
                    && restoredOptions.value("margin_mm").toDouble() == 8.0
                    && restoredOptions.value("stroke_width_mm").toDouble() == 0.4,
                "session layout follows the latest accepted content and safely replaces a removed "
                "repeat card"
            );
            const auto safeName =
                QFileInfo(
                    printing.suggestedPdfDestination(QUrl::fromLocalFile(directory)).toLocalFile()
                )
                    .fileName();
            require(
                safeName.startsWith(QString::fromUtf8("更新")) && !safeName.contains('/')
                    && !safeName.contains(':'),
                "suggested PDF names retain Chinese while removing path and filename separators"
            );
            evaluate(printDialog, "closeLayout()");
            settle(100);
            require(cards.load(kit), "restore original kit after selected-print regression");
            click(*window, child(root, "cardKitPrint"));
            require(
                awaitPrint() && printDialog.property("gridColumns").toInt() == 3
                    && printDialog.property("contentMode").toInt() == 0
                    && printing.plan().value("options").toMap().value("margin_mm").toDouble()
                           == 5.0,
                "switching back to the original card set restores its own layout"
            );
            evaluate(printDialog, "closeLayout()");
            settle(100);
        }
        const auto foreignDeck = QDir(directory).filePath("foreign-source.deck");
        const auto foreignProject = QDir(directory).filePath("foreign-source.shape");
        {
            const auto fixture = deck::desktop::create_desktop_project(
                foreignDeck.toStdString(), std::string("Foreign project fixture")
            );
        }
        require(QDir().rename(foreignDeck, foreignProject), "prepare an unsupported project folder");
        require(
            !documents.openLocalProject(foreignProject) && backend.bundlePath() == project,
            "opening a companion project is rejected and leaves the active Deck document intact"
        );
        const auto catalogIdentities = [&] {
            QVariantMap identities;
            for (const auto& value : backend.artifacts()) {
                const auto artifact = value.toMap();
                identities.insert(artifact.value("id").toString(), QVariantList{
                    artifact.value("name"), artifact.value("kindKey"),
                    artifact.value("hasAcceptedRevision"), artifact.value("acceptedRevisionId")
                });
            }
            return identities;
        };
        const auto identitiesBeforeOpen = catalogIdentities();
        require(
            documents.openLocalProject(project) && !identitiesBeforeOpen.isEmpty()
                && catalogIdentities() == identitiesBeforeOpen && cards.load(kit),
            "opening from inspected metadata preserves material pins and the editable card set"
        );
        const auto before = backend.artifactCount();
        require(cards.beginNew(), "second kit for late callback fence");
        evaluate(
            workspace,
            "importArtwork(" + literal(QUrl::fromLocalFile(imagePath).toString()) + ", 'spring', "
                + literal(backend.projectId()) + ", " + literal(kit) + ", " + literal(project) + ")"
        );
        require(backend.artifactCount() == before + 1, "old kit callback creates no image orphan");
        require(cards.load(kit), "return to original kit");
        click(*window, child(root, "cardKitAddMenuButton"));
        require(child(root, "cardKitAddMenu").property("visible").toBool(),
                "the card list Add menu offers the Infer workflow");
        click(*window, child(root, "deckAddAICards"));
        require(
            child(root, "deckAssistantDialog").property("visible").toBool(),
            "AI workflow opens from the card list"
        );
        require(
            !child(root, "deckAssistantGenerate").property("enabled").toBool(),
            "empty brief cannot start a model request"
        );
        require(
            window->grabWindow().save(QDir(directory).filePath("deck-assistant.png")),
            "assistant review workflow screenshot"
        );
        click(*window, child(root, "deckAssistantClose"));
        {
            const auto previousSize = window->size();
            const auto previousAppearance = preferences.appearanceMode();
            const auto previousLanguage = preferences.languageMode();
            window->resize(980, 680);
            for (const auto appearance : {1, 2}) {
                preferences.setLanguageMode(appearance == 1 ? "zh_CN" : "en");
                preferences.setAppearanceMode(appearance);
                settle();
                click(*window, child(root, "deckSettingsButton"));
                auto& settings = child(root, "deckSettingsDialog");
                require(settings.property("opened").toBool()
                            && settings.property("height").toDouble() < window->height() - 40,
                        "preferences open from the toolbar and fit their content");
                const char* settingsActions[] = {"deckInferCredential", "deckInferCheck",
                    "deckChooseCodex", "deckDetectCodex"};
                require(!root.findChild<QObject*>("deckChooseShape")
                            && !root.findChild<QObject*>("deckChooseShadow"),
                        "Deck preferences expose only the built-in workflows");
                for (const auto* name : settingsActions) {
                    const auto& action = child(root, name);
                    require(action.property("compact").toBool() && !action.property("quiet").toBool()
                                && !action.property("primary").toBool()
                                && action.property("iconSource").toUrl().isEmpty()
                                && workbenchBounds(name).height() == 28,
                            "preferences actions use matching compact text buttons");
                }
                const auto leftAction = workbenchBounds("deckInferCredential");
                const auto rightAction = workbenchBounds("deckInferCheck");
                require(std::abs(workbenchBounds("deckChooseCodex").left() - leftAction.left()) <= 0.5,
                        "selection actions share a column");
                require(std::abs(workbenchBounds("deckDetectCodex").left() - rightAction.left()) <= 0.5,
                        "secondary settings actions align across sections");
                auto& done = child(root, "deckSettingsDone");
                require(done.property("primary").toBool() && workbenchBounds("deckSettingsDone").height() == 28,
                        "the settings footer has one compact primary action");
                require(
                    window->grabWindow().save(QDir(directory).filePath(
                        appearance == 1 ? "deck-settings.png" : "deck-settings-en-dark.png")),
                    "preferences appearance screenshot"
                );
                click(*window, done);
                require(wait([&] { return !settings.property("visible").toBool(); }, 2000),
                        "Done closes preferences");
            }
            preferences.setLanguageMode(previousLanguage);
            preferences.setAppearanceMode(previousAppearance);
            window->resize(previousSize);
            settle();
        }
        require(
            card_draft_assistant_smoke::verify(QDir(directory).filePath("assistant-lifecycle")),
            "assistant candidate and cancellation lifecycle"
        );
        const auto beforeAssistant =
            cards.draft().value("composition").toMap().value("cards").toList().size();
        require(
            !evaluate(
                 workspace,
                 "appendAssistantCards([{title:'Moon',rules:'A satellite'}], 'stale-target')"
            )
                 .toBool(),
            "stale assistant target cannot append cards"
        );
        require(
            cards.draft().value("composition").toMap().value("cards").toList().size()
                == beforeAssistant,
            "stale candidate leaves saved draft intact"
        );
        require(
            evaluate(
                workspace,
                "appendAssistantCards([{title:'Moon',rules:'A satellite'}], assistantIdentity())"
            )
                .toBool(),
            "explicit candidate append uses CardKit save service"
        );
        require(
            cards.draft().value("composition").toMap().value("cards").toList().size()
                    == beforeAssistant + 1
                && !cards.currentAccepted(),
            "AI suggestions append a draft without accepting a version"
        );
        {
            const auto before = cards.draft().value("composition").toMap();
            evaluate(
                workspace,
                "setField('layout', Object.assign({}, composition.layout, {mode:'image'})); "
                "flush(); openCardList()"
            );
            const auto imageComposition = cards.draft().value("composition").toMap();
            child(root, "cardKitListText")
                .setProperty(
                    "text",
                    QString::fromUtf8("月亮\t今晚抬头看一眼月亮。\n引力\t让小球落向桌面。")
                );
            require(
                evaluate(workspace, "appendCardList()").toBool(),
                "text list saves into an image-default kit"
            );
            const auto after = cards.draft().value("composition").toMap();
            auto originalCards = after.value("cards").toList();
            originalCards.removeLast();
            originalCards.removeLast();
            require(
                originalCards == imageComposition.value("cards").toList()
                    && after.value("layout") == imageComposition.value("layout")
                    && cards.review(workspace.property("selectedCardId").toString())
                    && cards.preview().value("svg").toString().contains(QString::fromUtf8("月亮"))
                    && !cards.preview().value("svg").toString().contains("image-placeholder"),
                "list cards show text while existing cards and image defaults remain intact"
            );
            require(
                evaluate(
                    workspace,
                    "CardListImport.parse('Moon\\u0085light', composition, false).error === "
                    "'invalid_text'"
                )
                    .toBool(),
                "C1 control text is rejected before adding cards"
            );
            auto legacy = before;
            legacy.remove("layout");
            auto legacyCards = legacy.value("cards").toList();
            for (auto& item : legacyCards) {
                auto card = item.toMap();
                card.remove("layout");
                item = card;
            }
            legacy["cards"] = legacyCards;
            require(cards.save(legacy), "legacy layout regression draft");
            const auto legacyDraft = cards.draft();
            require(
                !evaluate(workspace, "openAssistant()").toBool() && cards.draft() == legacyDraft
                    && workspace.property("editingSetLayout").toBool(),
                "AI on legacy cards requests an explicit layout choice without altering content"
            );
            require(cards.save(before), "restore original cards after intake regressions");
            evaluate(workspace, "showCardContent()");
        }
        evaluate(workspace, "setCardField(\"rules\", \"Unfinished observation\")");
        click(*window, child(root, "deckAppearanceButton"));
        click(*window, child(root, "deckAppearanceDark"));
        require(
            preferences.appearanceMode() == 2 && preferences.dark(),
            "toolbar appearance switch changes live preferences"
        );
        click(*window, child(root, "deckLanguageButton"));
        click(*window, child(root, "deckChinese"));
        require(
            preferences.languageMode() == "zh_CN",
            "toolbar language switch changes live preferences"
        );
        require(
            evaluate(workspace, "currentCard.rules === 'Unfinished observation'").toBool(),
            "unsaved card text survives live language and appearance changes"
        );
        evaluate(workspace, "flush()");
        {
            UiPreferences reopened(
                *qobject_cast<QGuiApplication*>(QCoreApplication::instance()),
                QDir(directory).filePath("deck.conf")
            );
            require(
                reopened.appearanceMode() == 2 && reopened.dark()
                    && reopened.languageMode() == "zh_CN",
                "language and appearance persist across preferences reopening"
            );
        }
        preferences.setLanguageMode("en");
        preferences.setAppearanceMode(1);
        const auto layoutWorkflow = card_layout_workflow_smoke::verify(
            root,
            backend,
            cards,
            printing,
            documents,
            QDir(directory).filePath("layout-workflow")
        );
        const auto blockWorkflow = card_block_workflow_smoke::verify(
            root,
            backend,
            cards,
            printing,
            documents,
            QDir(directory).filePath("block-workflow")
        );
        {
            const QDir folder(QDir(directory).filePath("template-workflow"));
            require(QDir().mkpath(folder.absolutePath()), "template smoke directory");
            QFile templateFile(folder.filePath("frame.svg"));
            require(templateFile.open(QIODevice::WriteOnly), "shared SVG source");
            const QByteArray svg = R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="63mm" height="88mm" viewBox="0 0 630 880">
<style>.frame{fill:#F08020}.name{font-size:40;fill:#202B38}</style>
<rect class="frame" width="630" height="880"/>
<image id="artwork" x="30" y="30" width="570" height="620" preserveAspectRatio="xMidYMid slice"/>
<rect x="455" y="680" width="138" height="73" fill="#E8EDF3"/>
<text id="name" class="name" x="35" y="725">Sample</text>
<text id="stage" x="35" y="775">Sample stage</text>
</svg>)svg";
            require(templateFile.write(svg) == svg.size(), "write shared SVG source");
            templateFile.close();
            QImage art(120, 70, QImage::Format_RGB32);
            art.fill(QColor("#144999"));
            require(art.save(folder.filePath("art-a.png")), "first template illustration");
            art.fill(QColor("#955428"));
            require(art.save(folder.filePath("art-b.png")), "second template illustration");
            const auto manifest = folder.filePath("cards.json");
            write(
                manifest,
                QJsonDocument::fromJson(R"json({
                    "schema":"deck.template-project/1","name":"Native template check","template":"frame.svg",
                    "palettes":{"Forest":{"#F08020":"#2060A0"},"Copper":{"#F08020":"#8E623B"}},
                    "cards":[{"id":"a","artwork":"art-a.png","palette":"Forest","fields":{"name":"First","stage":"幼年期Ⅰ"}},
                             {"id":"b","artwork":"art-b.png","palette":"Forest","fields":{"name":"Second"}}]
                })json").object()
            );
            require(
                documents.importTemplate(
                    QUrl::fromLocalFile(manifest), QUrl::fromLocalFile(folder.absolutePath()), "Template proof"
                )
                    && wait([&] { return !documents.importingTemplate(); })
                    && documents.error().isEmpty()
                    && cards.draft().value("composition").toMap().contains("front_template"),
                "document controller imports a template project and the window opens its draft"
            );
            evaluate(workspace, "selectedCardId = 'a'; showCardContent()");
            auto& fields = child(root, "cardTemplateFields");
            require(evaluate(fields, "fieldLabel('note')").toString() == "Note"
                        && evaluate(fields, "fieldLabel('field-journal')").toString() == "field-journal",
                    "the note slot has a readable name while custom field IDs stay intact");
            preferences.setLanguageMode("zh_CN");
            require(evaluate(fields, "fieldLabel('note')").toString() == QString::fromUtf8("备注"),
                    "the template note label follows language changes");
            preferences.setLanguageMode("en");
            const auto secondThumbnailImage = [&] {
                // A saved card model can replace a ListView delegate during the wait.
                auto* thumbnail = visualChild(window->contentItem(), "cardKitThumbnail-b");
                if (!thumbnail || !thumbnail->property("previewReady").toBool())
                    return QImage{};
                const auto source = thumbnail->property("source").toUrl().toString();
                const auto prefix = QStringLiteral("data:image/png;base64,");
                return source.startsWith(prefix)
                           ? QImage::fromData(QByteArray::fromBase64(source.sliced(prefix.size()).toLatin1()))
                           : QImage{};
            };
            require(
                wait([&] { return !secondThumbnailImage().isNull(); }, 5000)
                    && workspace.property("selectedCardId") == "a",
                "the unselected SVG card automatically loads a sidebar thumbnail"
            );
            const auto originalThumbnail = secondThumbnailImage();
            require(
                !originalThumbnail.isNull()
                    && originalThumbnail.pixelColor(originalThumbnail.width() / 2, 34) == QColor("#955428"),
                "an unselected thumbnail uses its own pinned artwork and SVG frame"
            );
            const auto draftBeforeLayout = cards.draft();
            require(wait([&] { return !workspace.property("currentCardPreviewSource").toString().isEmpty(); }, 4000),
                    "the selected SVG face arrives independently of thumbnails");
            {
                auto& face = child(root, "cardKitPreviewImage");
                QQmlExpression source(QQmlEngine::contextForObject(&face), &face, "source.toString()");
                bool showedThumbnail = false;
                source.setNotifyOnValueChanged(true);
                source.evaluate();
                QObject::connect(&source, &QQmlExpression::valueChanged, &source, [&] {
                    showedThumbnail |= source.evaluate().toString().startsWith("data:image/png");
                });
                const auto selectedFaceReady = [&](const QString& id) {
                    const auto url = face.property("source").toUrl().toString();
                    return face.property("previewReady").toBool() && url.startsWith("data:image/svg+xml")
                        && url == workspace.property("currentCardPreviewSource").toString()
                        && value(workspace, "previewSnapshot").toMap().value("selected_card_id") == id;
                };
                click(*window, child(root, "cardKitRow-b"), 0);
                require(wait([&] { return selectedFaceReady("b"); }, 4000),
                        "selecting a card shows its full SVG face");
                click(*window, child(root, "cardKitRow-a"), 0);
                require(wait([&] { return selectedFaceReady("a"); }, 4000) && !showedThumbnail,
                        "switching card faces never enlarges a sidebar thumbnail on the canvas");
            }
            const auto fullSvg = value(workspace, "previewSnapshot").toMap().value("svg").toString().toUtf8();
            const auto templateInspector = workbenchBounds("deckInspector");
            const auto templateCanvas = workbenchBounds("deckCardCanvas");
            click(*window, child(root, "deckLayoutTab"));
            const auto layoutUrl = workspace.property("layoutPreviewSource").toString();
            const auto layoutSvg = QByteArray::fromBase64(layoutUrl.section(',', 1).toLatin1());
            const auto renderFace = [](const QByteArray& svg) {
                QSvgRenderer renderer(svg);
                require(renderer.isValid(), "valid card face SVG");
                QImage face(renderer.defaultSize(), QImage::Format_ARGB32_Premultiplied);
                face.fill(Qt::transparent);
                QPainter painter(&face);
                renderer.render(&painter);
                return face;
            };
            const auto fullFace = renderFace(fullSvg);
            const auto layoutFace = renderFace(layoutSvg);
            const auto inspectorFont = [&](const char* id) {
                return child(root, id).property("font").value<QFont>().pixelSize();
            };
            require(
                child(root, "deckProjectReplaceFrame").property("visible").toBool()
                    && inspectorFont("deckSharedFrameHeading") == inspectorFont("deckInspectorArtworkLabel")
                    && inspectorFont("deckCardBackHeading") == inspectorFont("deckInspectorArtworkLabel")
                    && workbenchBounds("deckInspector") == templateInspector
                    && workbenchBounds("deckCardCanvas") == templateCanvas
                    && !child(root, "deckContentInspector").property("visible").toBool()
                    && !child(root, "deckDuplicateCard").property("visible").toBool()
                    && !child(root, "cardKitAddMenuButton").property("visible").toBool()
                    && layoutFace.pixelColor(5, 5) == fullFace.pixelColor(5, 5)
                    && layoutFace.pixelColor(315, 310) != fullFace.pixelColor(315, 310)
                    && layoutSvg.contains("opacity=\"0.42\"") && cards.draft() == draftBeforeLayout,
                "Layout emphasizes the shared frame while dimming card-specific content in preview"
            );
            require(
                window->grabWindow().save(folder.filePath("shared-frame-preview.png")),
                "shared frame preview screenshot"
            );
            click(*window, child(root, "deckContentTab"));
            require(
                workspace.property("displayCardSource") == workspace.property("currentCardPreviewSource")
                    && workspace.property("layoutPreviewSource").toString().isEmpty(),
                "Content restores the full-strength card face"
            );
            {
                auto& face = child(root, "cardKitPreviewImage");
                require(wait([&] { return face.property("previewReady").toBool(); }, 4000),
                        "a prior face is displayed before the same-card preview failure");
                const auto before = cards.draft().value("composition").toMap();
                auto edited = before;
                edited["name"] = "Preview recovery";
                require(cards.save(edited), "save another draft before the queued preview starts");
                // Withhold only the synthetic fixture manifest between save and the worker read.
                const auto manifestPath = folder.filePath("Template proof.deck/manifest.json");
                const auto offlinePath = folder.filePath("temporarily-unavailable.json");
                require(QFile::rename(manifestPath, offlinePath), "simulate an unavailable project");
                const bool unavailable = wait([&] { return workspace.property("faceUnavailable").toBool(); }, 5000);
                require(QFile::rename(offlinePath, manifestPath), "restore the isolated project");
                auto& retry = child(root, "cardKitRetryPreview");
                require(unavailable && retry.property("visible").toBool()
                            && face.property("retainedSource").toString().isEmpty()
                            && face.property("source").toUrl().isEmpty()
                            && !child(root, "cardKitEnlargePreview").property("enabled").toBool(),
                        "failed refresh removes the old face and offers a retry instead of stale zoom");
                click(*window, retry);
                require(wait([&] { return face.property("previewReady").toBool(); }, 4000)
                            && !retry.property("visible").toBool()
                            && cards.draft().value("composition").toMap() == edited,
                        "retry reloads the same draft without changing it");
                require(cards.save(before), "restore the initial template draft after retry");
            }
            click(*window, child(root, "deckProjectMenuButton"));
            auto& projectSettings = child(root, "deckProjectSettingsAction");
            require(evaluate(projectSettings, "icon.source.toString()").toString().endsWith("/sliders-horizontal.svg"),
                    "project settings use the scoped adjustment icon");
            click(*window, projectSettings);
            require(
                child(root, "deckProjectSettingsDialog").property("opened").toBool()
                    && child(root, "cardKitName").property("visible").toBool(),
                "project settings open independently of Layout"
            );
            click(*window, child(root, "deckProjectSettingsDone"));
            auto& name = child(root, "cardTemplateField-name");
            require(name.property("visible").toBool() && name.property("text") == "First", "bound text is editable");
            click(*window, name);
            evaluate(name, "selectAll()");
            const auto unchangedDraft = cards.draft();
            QInputMethodEvent tooLong;
            const QString oversized(683, QChar(u'山'));
            tooLong.setCommitString(oversized);
            QCoreApplication::sendEvent(window, &tooLong);
            require(name.property("text") == oversized && workspace.property("dirty").toBool()
                        && !evaluate(workspace, "flush()").toBool() && cards.draft() == unchangedDraft
                        && child(root, "cardTemplateFieldError-name").property("visible").toBool()
                        && child(root, "deckSaveStatus").property("text") == "Not saved",
                    "oversized UTF-8 stays editable and cannot be mistaken for a saved field");
            evaluate(name, "selectAll()");
            for (const auto& text : {QString::fromUtf8("山"), QString::fromUtf8(" & 河")}) {
                QInputMethodEvent input;
                input.setCommitString(text);
                QCoreApplication::sendEvent(window, &input);
            }
            auto& paletteButton = child(root, "cardTemplateEditPalette");
            auto& paletteControl = child(root, "cardTemplatePalette");
            require(paletteControl.property("width").toInt() <= 32 && !paletteButton.property("visible").toBool(),
                    "only a compact palette swatch is visible in the resting inspector");
            require(
                wait([&] { return value(workspace, "previewSnapshot").toMap().value("svg").toString().contains("山 &amp; 河"); }, 4000)
                    && &child(root, "cardTemplateField-name") == &name
                    && name.property("activeFocus").toBool() && name.property("cursorPosition").toInt() == 5,
                "consecutive text commits and autosave preserve the bound editor and caret"
            );
            const auto selectPalette = [&](const QString& palette) {
                click(*window, paletteControl);
                require(child(root, "deckPalettePicker").property("width").toInt() <= 260,
                        "existing colors open in a compact popover");
                auto& search = child(root, "deckPaletteSearch");
                search.setProperty("text", palette);
                require(child(root, "deckPaletteList").property("count").toInt() == 1,
                        "filter the named palettes by their display name");
                evaluate(search, "accepted()");
                require(evaluate(workspace, "flush()").toBool()
                            && cards.draft().value("composition").toMap().value("cards").toList()
                                   .first().toMap().value("palette") == palette,
                        "apply a searched palette through the card draft");
            };
            selectPalette("Copper");
            selectPalette("Forest");
            click(*window, paletteControl);
            click(*window, paletteButton);
            require(child(root, "cardTemplatePaletteScope").property("text").toString().contains("(2)"),
                    "the shared palette editor shows the affected cards");
            auto& paletteEditor = child(root, "cardTemplatePaletteDialog");
            require(
                child(root, "deckPaletteThemeColor").property("text") == "#2060A0"
                    && !paletteEditor.property("advanced").toBool(),
                "existing palettes open with one theme color and collapsed advanced colors"
            );
            const auto untouchedPaletteDraft = cards.draft();
            click(*window, child(root, "deckPaletteChooseColor"));
            auto& colorDialog = child(root, "deckPaletteColorDialog");
            require(colorDialog.property("visible").toBool(), "theme color opens a real color dialog");
#if defined(Q_OS_MACOS)
            const auto beforeSpectrum = colorDialog.property("selectedColor");
            require(colorDialog.property("width").toInt() < 260 && colorDialog.property("height").toInt() < 240,
                    "the compact color picker fits next to its swatch");
            click(*window, child(root, "deckColorSpectrum"));
            require(colorDialog.property("selectedColor") != beforeSpectrum, "the color spectrum updates the choice");
#endif
            evaluate(colorDialog, "selectedColor = '#307046'; accept()");
            const auto suggestions = value(paletteEditor, "swatches").toMap();
            require(
                suggestions.value("#F08020") == "#307046"
                    && QColor(suggestions.value("#E8EDF3").toString()).isValid()
                    && suggestions.value("#E8EDF3") != "#E8EDF3"
                    && !suggestions.contains("#202B38") && cards.draft() == untouchedPaletteDraft,
                "one picked color stages an accent and a pale tint while preserving the ink and saved draft"
            );
            require(window->grabWindow().save(folder.filePath("palette-theme.png")),
                    "theme editor screenshot");
            click(*window, child(root, "deckPaletteAdvanced"));
            auto& paleSwatch = child(root, "cardTemplateSwatch-#E8EDF3");
            require(workbenchBounds("cardTemplateSwatch-#F08020").left()
                        == workbenchBounds("cardTemplateSwatch-#E8EDF3").left(),
                    "advanced replacement fields share a fixed column");
            evaluate(paleSwatch, "text = '#E1E9E5'; textEdited()");
            require(window->grabWindow().save(folder.filePath("palette-advanced.png")),
                    "aligned advanced editor screenshot");
            click(*window, child(root, "cardTemplateSavePalette"));
            const auto forest = cards.draft().value("composition").toMap().value("front_template").toMap()
                                    .value("palettes").toMap().value("Forest").toMap();
            require(
                forest.value("#F08020") == "#307046" && forest.value("#E8EDF3") == "#E1E9E5",
                "one theme color and an advanced override save through the existing shared palette"
            );
            require(
                wait([&] {
                    const auto updated = secondThumbnailImage();
                    return !updated.isNull() && updated.pixelColor(3, 3) == QColor("#307046");
                }, 5000) && workspace.property("selectedCardId") == "a",
                "a saved palette update refreshes the unselected thumbnail"
            );
            const auto paletteComposition = cards.draft().value("composition");
            click(*window, child(root, "deckUndoDraft"));
            require(cards.draft().value("composition") == untouchedPaletteDraft.value("composition"),
                    "Undo restores the saved shared palette in one step");
            click(*window, child(root, "deckRedoDraft"));
            require(cards.draft().value("composition") == paletteComposition,
                    "Redo restores the generated colors and advanced override");
            {
                const auto previous = cards.source();
                auto& save = child(root, "cardKitAccept");
                require(!save.property("primary").toBool() && save.property("height").toInt() == 28
                            && save.property("source").toUrl().path().endsWith("/save.svg"),
                        "the compact save icon uses the normal version acceptance action");
                click(*window, save, 0);
                require(cards.versionSaving() && !save.property("enabled").toBool()
                            && !child(root, "deckContentInspector").property("enabled").toBool()
                            && cards.source() == previous,
                        "toolbar save returns with an exact version still in progress");
                click(*window, child(root, "cardKitRow-b"), 0);
                require(cards.versionSaving() && workspace.property("selectedCardId") == "b",
                        "another card remains selectable during the version save");
                require(wait([&] { return !cards.versionSaving(); }, 6000)
                            && cards.currentAccepted() && cards.canExport()
                            && cards.source() != previous && !save.property("enabled").toBool()
                            && workspace.property("selectedCardId") == "b"
                            && cards.draft().value("composition") == paletteComposition,
                        "save publishes the captured draft and retains the browsed card");
                click(*window, child(root, "cardKitRow-a"));
            }
            {
                const auto secondArt = cards.draft().value("composition").toMap().value("cards")
                                           .toList().at(1).toMap().value("artwork");
                click(*window, child(root, "deckImageMenuButton"));
                click(*window, child(root, "cardKitArtworkPicker"));
                auto& picker = child(root, "deckProjectImagePicker");
                auto& imageSearch = child(root, "deckProjectImageSearch");
                require(picker.property("opened").toBool() && imageSearch.property("activeFocus").toBool(),
                        "project images open a searchable picker with keyboard focus");
                imageSearch.setProperty("text", "art-b");
                require(child(root, "deckProjectImageList").property("count").toInt() == 1,
                        "the image filter finds the named project asset");
                evaluate(imageSearch, "accepted()");
                require(cards.draft().value("composition").toMap().value("cards")
                            .toList().first().toMap().value("artwork") == secondArt,
                        "choosing a project image saves its exact accepted revision on the target card");
            }
            art.fill(QColor("#7444A0"));
            const auto replacement = folder.filePath("art-c.png");
            require(art.save(replacement), "replacement template illustration");
            require(
                evaluate(
                    workspace,
                    "importArtwork(" + literal(QUrl::fromLocalFile(replacement).toString())
                        + ", selectedCardId, backend.projectId, controller.draft.artifact_id, backend.bundlePath)"
                ).toBool(),
                "the standard artwork intake binds a new source to the selected template card"
            );
            const auto originalTemplateSource = cards.source();
            {
                const auto beforeReview = cards.draft();
                click(*window, child(root, "cardKitPrint"), 0);
                require(cards.reviewing() && !cards.versionSaving()
                            && !child(root, "cardKitPrint").property("enabled").toBool(),
                        "printing an edited kit first returns control with a pending review");
                evaluate(workspace, "setCardField('quantity', 2)");
                require(wait([&] { return !cards.reviewing(); }, 6000)
                            && !cards.hasReview() && !printDialog.property("visible").toBool()
                            && !printing.ready() && cards.source() == originalTemplateSource,
                        "editing while checking invalidates the pending print and does not accept");
                require(evaluate(workspace, "restoreDraft(false)").toBool()
                            && cards.draft().value("composition") == beforeReview.value("composition"),
                        "restore the original print target through undo");
                click(*window, child(root, "deckCheckCards"), 0);
                require(cards.reviewing() && wait([&] { return !cards.reviewing(); }, 6000)
                            && cards.hasReview() && !cards.currentAccepted()
                            && workspace.property("checkedDigest") == cards.draft().value("draft_digest"),
                        "checking the current draft finishes independently of adoption");
            }
            const auto templateDraft = cards.draft();
            const auto profileKey =
                QString::fromUtf8(QJsonDocument(
                                      QJsonArray{
                                          backend.projectId(),
                                          backend.bundlePath(),
                                          templateDraft.value("artifact_id").toString()
                                      }
                )
                                      .toJson(QJsonDocument::Compact));
            printing.saveLayout(
                profileKey,
                {{"options", QVariantMap{{"margin_mm", 5.0}}},
                 {"sizeAnchor", ""},
                 {"keepProportions", true},
                 {"gridColumns", 3},
                 {"gridRows", 3},
                 {"contentMode", 0},
                 {"fillSheet", true},
                 {"repeatCopies", 9},
                 {"sideMode", 2},
                 {"advanced", true}}
            );
            click(*window, child(root, "cardKitPrint"), 0);
            require(
                wait([&] { return printDialog.property("opened").toBool()
                                   && !printing.preparing() && !printing.error().isEmpty(); }, 6000)
                    && !printing.ready()
                    && printing.error().contains("Add a card back") && !cards.currentAccepted()
                    && cards.source() == originalTemplateSource,
                "preflight keeps the draft unaccepted when the requested sheet cannot print"
            );
            require(evaluate(printDialog, "resetLayout() && closeLayout()").toBool(),
                    "close while a valid replacement preflight is in flight");
            settle(120);
            require(!printDialog.property("visible").toBool() && !printing.ready()
                        && !cards.versionSaving() && !cards.currentAccepted()
                        && cards.source() == originalTemplateSource,
                    "closing a draft preview before preflight completes prevents adoption");
            click(*window, child(root, "cardKitPrint"), 0);
            require(
                awaitPrint() && cards.currentAccepted()
                    && printDialog.property("gridColumns").toInt() == 0
                    && printing.plan().value("options").toMap().value("card_width_mm").toDouble()
                           == 63.0
                    && printing.plan().value("options").toMap().value("card_height_mm").toDouble()
                           == 88.0,
                "the valid draft adopts and prints at the SVG's authored physical size"
            );
            const auto planRequest = folder.filePath("plan.json");
            write(
                planRequest,
                {{"action", "print_plan"}, {"source", QJsonObject::fromVariantMap(cards.source())}}
            );
            const auto plan = card_print::prepare(
                documents.cli()
                    .run({"card-kit", backend.bundlePath(), planRequest})["print_plan"]
                    .toObject()
            );
            require(
                plan->cards.value("a").contains("山 &amp; 河") && plan->cards.value("a").contains("#307046")
                    && plan->cards.value("b").contains("Second") && plan->cards.value("b").contains("#307046"),
                "the same palette applies to both cards and each keeps its own text"
            );
            const auto printed = card_print::preview(*plan, 0);
            const auto rect = plan->pages.first().placements.first().content_rect_mm;
            const auto scale = 1200. / std::max(plan->sheet_mm.width(), plan->sheet_mm.height());
            require(
                printed.pixelColor(qRound((rect.x() + 1) * scale), qRound((rect.y() + 1) * scale))
                    == QColor("#307046")
                    && printed.pixelColor(qRound(rect.center().x() * scale), qRound(rect.center().y() * scale))
                           == QColor("#7444A0"),
                "the native sheet painter draws the recolored frame and replacement artwork"
            );
            const auto templatePdf = folder.filePath("template.pdf");
            require(
                printing.exportPdf(QUrl::fromLocalFile(templatePdf), printing.version())
                    && wait([&] { return !printing.running(); }) && printing.error().isEmpty(),
                "native PDF exports the template set"
            );
            evaluate(printDialog, "closeLayout()");
            const auto output = folder.filePath("exported");
            require(
                documents.exportTemplate(
                    QUrl::fromLocalFile(output), cards.draft().value("artifact_id").toString(),
                    cards.draft().value("draft_digest").toString()
                )
                    && QFileInfo::exists(QDir(output).filePath("cards.json")),
                "desktop exports editable template source files"
            );
            auto& search = child(root, "deckCardSearch");
            evaluate(workspace, "cardQuery = 'second'");
            evaluate(search, "accepted()");
            require(child(root, "cardKitCardList").property("count").toInt() == 1
                        && workspace.property("selectedCardId") == "b"
                        && child(root, "cardKitPosition-b").property("text").toString().startsWith("02"),
                    "search selects a stable template card and keeps its full-set number");
            evaluate(workspace, "cardQuery = ''; selectedCardId = 'a'");
#if defined(Q_OS_UNIX)
            auto* codex = qobject_cast<CodexArtworkController*>(root.property("codexArtwork").value<QObject*>());
            require(codex != nullptr, "Deck owns the Codex artwork controller");
            preferences.setLanguageMode("en");
            verifyCodexArtwork(root, *window, *codex, cards, backend, documents.cli(), folder);
#endif
            verifyImageBatchHistory(root, *window, cards, backend, folder);
            const auto currentProject = backend.bundlePath();
            const auto currentDraft = cards.draft();
            evaluate(root, "showProjects()");
            settle();
            auto& picker = child(root, "deckProjectsDialog");
            auto* contents = picker.property("contentItem").value<QQuickItem*>();
            auto* removeRecent = visualChild(contents, "deckRemoveRecentProject");
            require(removeRecent && documents.recentProjects().value(0) == currentProject,
                    "the most recently opened project has its own removal action");
            require(window->grabWindow().save(folder.filePath("recent-projects.png")),
                    "project picker with recent entries");
            click(*window, *removeRecent);
            require(!documents.recentProjects().contains(currentProject)
                        && QFileInfo::exists(QDir(currentProject).filePath("manifest.json"))
                        && backend.bundlePath() == currentProject && cards.draft() == currentDraft,
                    "removing a recent entry leaves the open project and draft untouched");
            const auto nextProject = documents.recentProjects().value(0);
            auto* openRecent = visualChild(contents, "deckRecentProjectOpen");
            require(openRecent && !nextProject.isEmpty() && nextProject != currentProject,
                    "remaining recent projects can be opened independently");
            click(*window, *openRecent, 0);
            require(documents.openingProject() && backend.bundlePath() == currentProject
                        && wait([&] { return !documents.openingProject() && !picker.property("visible").toBool(); }, 6000)
                        && backend.bundlePath() == nextProject && documents.error().isEmpty(),
                    "a recent row opens its own inspected project after returning to the event loop");
        }
        const QDir chatCatalogDirectory(QDir(directory).filePath("codex-chat"));
        const auto codexChat = codex_chat_smoke::verify(chatCatalogDirectory.absolutePath());
        require(
            codex_conversation_store_smoke::verify(QDir(directory).filePath("chat-conversations")),
            "local Codex conversation storage and exact project identity"
        );
        const auto cardChatWorkflow = card_chat_workflow_smoke::verify(
            root, backend, cards, documents, QDir(directory).filePath("chat-workflow"),
            chatCatalogDirectory.absoluteFilePath("codex-fixture")
        );
        {
            require(evaluate(workspace, "flush()").toBool()
                        && documents.createProject(QUrl::fromLocalFile(directory), "海岸图鉴"),
                    "open an isolated project for navigation");
            evaluate(workspace, "openWorkspace(''); setField('name', '潮间带'); flush()");
            const auto first = cards.draft().value("artifact_id").toString();
            auto& setButton = child(root, "deckCardSetButton");
            auto& setMenu = child(root, "deckCardSetMenu");
            click(*window, setButton);
            click(*window, child(root, "cardKitNew"));
            evaluate(workspace, "setField('name', '沿海林地'); flush()");
            const auto second = cards.draft().value("artifact_id").toString();
            require(!first.isEmpty() && !second.isEmpty() && first != second,
                    "the top bar chooser creates a separate saved card set");

            window->resize(980, 680);
            preferences.setAppearanceMode(1);
            preferences.setLanguageMode("zh_CN");
            settle();
            const auto option = [&](const QString& id) -> QObject& {
                return child(root, qPrintable("deckCardSetOption-" + id));
            };
            click(*window, setButton);
            require(setMenu.property("opened").toBool()
                        && setButton.property("text").toString() == QStringLiteral("卡组 · 沿海林地")
                        && option(second).property("checked").toBool()
                        && !option(first).property("checked").toBool(),
                    "the narrow Chinese toolbar opens all card sets and identifies the current set");
            require(window->grabWindow().save(QDir(directory).filePath("card-set-chooser.png")),
                    "actual narrow card set chooser screenshot");
            click(*window, option(first));
            require(cards.draft().value("artifact_id") == first
                        && setButton.property("text").toString() == QStringLiteral("卡组 · 潮间带"),
                    "clicking a top-level option switches to its exact set");
            const auto navigationProject = backend.bundlePath();
            click(*window, child(root, "deckProjectMenuButton"));
            auto& closeAction = child(root, "deckCloseProject");
            require(closeAction.property("text").toString() == QStringLiteral("关闭项目"),
                    "Close project is a visible localized action in the first-level project menu");
            require(window->grabWindow().save(QDir(directory).filePath("project-close-menu.png")),
                    "actual project menu screenshot");
            evaluate(workspace, "setField('brief', 'A draft survives closing.')");
            require(workspace.property("dirty").toBool(), "a pending edit is still in the editor");
            click(*window, closeAction, 0);
            require(wait([&] { return !backend.projectOpen(); })
                        && window->isVisible() && child(root, "deckWelcomePage").property("visible").toBool()
                        && cards.draft().isEmpty() && backend.artifacts().isEmpty()
                        && documents.recentProjects().value(0) == navigationProject,
                    "closing flushes the draft, releases the session, and returns to the welcome page");
            auto* recentList = qobject_cast<QQuickItem*>(&child(root, "deckWelcomeRecent"));
            auto* recent = visualChild(recentList, "deckRecentProjectOpen");
            require(recent, "the closed project can be reopened from the welcome list");
            click(*window, *recent);
            require(wait([&] { return !documents.openingProject() && backend.bundlePath() == navigationProject; }),
                    "the same project opens from the recent entry");
            if (cards.draft().value("artifact_id") != first) {
                click(*window, setButton);
                click(*window, option(first));
            }
            require(cards.draft().value("artifact_id") == first
                        && cards.draft().value("composition").toMap().value("brief") == "A draft survives closing."
                        && !cards.currentAccepted(),
                    "reopening recovers the draft at the same card set without adopting a version");
            require(!preferences.autoSaveVersions()
                        && evaluate(workspace, "setCardField('title', 'Tide pools', true)").toBool()
                        && !workspace.property("automaticSaveReady").toBool(),
                    "automatic version saving is off for a fresh profile while edits persist as drafts");
            click(*window, child(root, "deckSettingsButton"));
            auto& savedByDefault = child(root, "deckAutoSaveVersions");
            require(!savedByDefault.property("checked").toBool(), "the localized settings switch starts unchecked");
            click(*window, savedByDefault);
            require(preferences.autoSaveVersions()
                        && !workspace.property("automaticSaveReady").toBool()
                        && window->grabWindow().save(QDir(directory).filePath("deck-auto-save-settings.png")),
                    "the switch persists and queues a version after the preferences close");
            QSettings savedPreferences(root.property("settingsLocation").toUrl().toLocalFile(), QSettings::IniFormat);
            savedPreferences.sync();
            require(savedPreferences.value("ui/autoSaveVersions").toBool(),
                    "the opt-in is saved in the application preferences");
            click(*window, child(root, "deckSettingsDone"));
            require(wait([&] { return cards.currentAccepted() && !cards.versionSaving(); }, 8000),
                    "the current draft is automatically accepted after the editor settles");
            const auto automatic = cards.source();
            require(evaluate(workspace, "setCardField('title', 'Tide pools at dusk', true)").toBool()
                        && wait([&] { return cards.currentAccepted() && cards.source() != automatic; }, 8000)
                        && cards.draft().value("artifact_id") == first,
                    "later edits automatically save another version of the same set");
            preferences.setAutoSaveVersions(false);
            const auto manual = cards.source();
            require(evaluate(workspace, "setCardField('title', 'Tide pools at night', true)").toBool()
                        && cards.source() == manual && !workspace.property("automaticSaveReady").toBool(),
                    "turning the setting off returns edits to draft-only saving");
            click(*window, child(root, "cardKitAccept"));
            require(wait([&] { return cards.currentAccepted() && cards.source() != manual; }, 8000),
                    "the toolbar disk icon still publishes the exact working draft as a version");

            const auto& shortcut = child(root, "deckCloseProjectShortcut");
            require(shortcut.property("enabled").toBool() && !shortcut.property("nativeText").toString().isEmpty(),
                    "Close project has an enabled native shortcut");
#if __has_include(<QtTest/qtestkeyboard.h>)
            window->requestActivate();
            require(QTest::qWaitForWindowActive(window, 3000), "activate Deck for shortcut delivery");
            const auto closeKey = QKeySequence(QKeySequence::Close)[0];
            qt_handleKeyEvent(window, QEvent::KeyPress, closeKey.key(), closeKey.keyboardModifiers());
            qt_handleKeyEvent(window, QEvent::KeyRelease, closeKey.key(), closeKey.keyboardModifiers());
            require(wait([&] { return !backend.projectOpen(); }, 3000) && window->isVisible(),
                    "the standard keyboard shortcut closes only the project");
#endif
        }
        write(
            QDir(directory).filePath("report.json"),
            {{"status", "passed"},
             {"binary_sha256", sha256(QCoreApplication::applicationFilePath())},
             {"cli_sha256", sha256(documents.cli().executable())},
             {"project", project},
             {"kit_id", kit},
             {"source", QJsonObject::fromVariantMap(source)},
             {"gui_pdf", pdf},
             {"cli_pdf", exported},
             {"codex_conversation_store", true},
             {"dedicated_main_page", true},
             {"bilingual_1120", true},
             {"late_import_fenced", true},
             {"cancelled_probe_fenced", true},
             {"shape_debug_alias_follows_promotion", true},
             {"calm_workbench_interactions", true},
             {"application_icon_loaded", true},
             {"monochrome_both_appearances", true},
             {"toolbar_icon_contrast_both_appearances", true},
             {"toolbar_save_version_and_browse", true},
             {"sharp_card_switch_and_consistent_inspector_type", true},
             {"preferences_live_and_persisted", true},
             {"opt_in_automatic_versions_and_save_icon", true},
             {"consistent_settings_actions", true},
             {"two_column_welcome", true},
             {"welcome_direct_open", true},
             {"welcome_recent_rows", true},
             {"fresh_profile_defaults_to_light", true},
             {"integrated_titlebar_safe_at_980", true},
             {"assistant_stale_candidate_fenced", true},
             {"assistant_cancel_before_start_acknowledgement", true},
             {"project_open_error_in_active_dialog", true},
             {"project_open_preserves_catalog_pins", true},
             {"selected_copy_print_native_pdf", true},
             {"restored_image_task_exit_detected", true},
             {"image_default_text_list_visible", true},
             {"legacy_assistant_layout_preserved", true},
             {"control_character_intake_rejected", true},
             {"tight_shared_dashed_cut_guides", true},
             {"print_close_stays_in_workbench", true},
             {"paper_margin_directly_adjustable", true},
             {"fixed_size_paper_margin_guide", true},
             {"fit_paper_with_margin_corners", true},
             {"sheet_session_choices_retained", true},
             {"sheet_session_follows_new_card_revision", true},
             {"sheet_session_card_set_isolation", true},
             {"project_menu_close_and_card_set_chooser", true},
             {"pdf_filename_collision_suggestion", true},
             {"pdf_open_exact_successful_destination", true},
             {"pdf_missing_or_stale_destination_rejected", true},
             {"layout_workflow", layoutWorkflow},
             {"block_workflow", blockWorkflow},
             {"codex_chat_protocol", codexChat},
             {"card_chat_workflow", cardChatWorkflow},
             {"template_workflow", true},
             {"workbench_screenshots", uiEvidence}}
        );
        qInfo().noquote() << "Deck native smoke passed:" << directory;
        return true;
    } catch (const std::exception& error) {
        qCritical().noquote() << "Deck native smoke failed:" << error.what();
        if (auto* window = qobject_cast<QQuickWindow*>(&root))
            window->grabWindow().save(QDir(directory).filePath("failure.png"));
        write(
            QDir(directory).filePath("report.json"),
            {{"status", "failed"}, {"error", QString::fromUtf8(error.what())}}
        );
        return false;
    }
}
