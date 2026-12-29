#include "codex_chat_smoke.hpp"
#include "codex_chat_controller.hpp"
#include "codex_cli_settings.hpp"
#include "icon_image_provider.hpp"

#include <QBuffer>
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJSEngine>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QProcess>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSettings>
#include <QThread>
#include <QUrl>
#include <functional>
#include <memory>
#include <stdexcept>
#include <utility>

namespace {
constexpr auto modelPreferenceKey = "integrations/codexChatModel";
constexpr auto effortPreferenceKey = "integrations/codexChatEfforts";

const auto fixture = R"PY(#!/usr/bin/env python3
import base64
import json
import pathlib
import re
import struct
import sys
import time

root = pathlib.Path(__file__).resolve().parent
catalog_mode_path = root / "catalog-mode"
catalog_mode = catalog_mode_path.read_text(encoding="utf-8") if catalog_mode_path.exists() else ""
assert sys.argv[1:4] == ["app-server", "--listen", "stdio://"]
overrides = sys.argv[5::2]
assert all(arg == "-c" for arg in sys.argv[4::2])
features = {}
for arg in overrides:
    if arg.startswith("features."):
        name, enabled = arg[9:].split("=")
        features[name] = enabled == "true"
profile = next(re.match(r"permissions=\{(deck_chat_[a-f0-9]+)=", arg).group(1)
               for arg in overrides if arg.startswith("permissions="))
mcp_overrides = [arg for arg in overrides if arg.startswith("mcp_servers=")]
isolated = bool(mcp_overrides)
if isolated:
    assert len(mcp_overrides) == 1
    assert '"alpha"={enabled=false}' in mcp_overrides[0]
    assert '"beta.dot"={enabled=false}' in mcp_overrides[0]
assert not features["shell_tool"] and not features["unified_exec"]
assert not features["plugins"] and not features["hooks"] and not features["image_generation"]
assert 'web_search="live"' in overrides
cwd = pathlib.Path.cwd()
assert cwd.name.startswith("deck-chat-") and not any(cwd.iterdir())
thread_id = cwd.name + "-thread"
turn_id = ""
turn_number = 0
thread_started = False

def frame(message):
    print(json.dumps(message), flush=True)

def result(message, data):
    frame({"id": message["id"], "result": data})

def event(method, **params):
    frame({"method": method, "params": params})

def item(text, phase="final_answer"):
    event("item/completed", threadId=thread_id, turnId=turn_id,
          item={"type": "agentMessage", "phase": phase, "text": text, "id": "fixture"})

def finish(status="completed"):
    event("turn/completed", threadId=thread_id, turn={"id": turn_id, "status": status})

def reroute(turn=None, thread=thread_id):
    event("model/rerouted", threadId=thread, turnId=turn_id if turn is None else turn, fromModel=thread_model,
          toModel="other-fixture", reason="highRiskCyberActivity")

def model(model_id, display, efforts, default, hidden=False, images=False, is_default=False):
    return {"id": "catalog-id-" + model_id, "model": model_id, "displayName": display,
            "hidden": hidden, "isDefault": is_default, "defaultReasoningEffort": default,
            "inputModalities": ["text", "image"] if images else ["text"],
            "supportedReasoningEfforts": [{"reasoningEffort": value} for value in efforts]}

for line in sys.stdin:
    message = json.loads(line)
    method = message["method"]
    params = message.get("params", {})
    if method == "initialize":
        assert params["capabilities"]["experimentalApi"]
        result(message, {})
    elif method == "initialized":
        continue
    elif method == "config/read":
        assert pathlib.Path(params["cwd"]) == cwd and not params["includeLayers"]
        result(message, {"config": {
            "approval_policy": "never", "sandbox_mode": "read-only", "web_search": "live",
            "features": features, "plugins": {"_default": {"enabled": False}},
            "project_doc_max_bytes": 0,
            "permissions": {profile: {"filesystem": {":minimal": "read"}, "network": {"enabled": False}}},
            "mcp_servers": {"alpha": {"enabled": not isolated}, "beta.dot": {"enabled": not isolated}}
        }})
    elif method == "model/list":
        assert isolated and params["includeHidden"]
        if catalog_mode == "failure":
            result(message, {"data": None})
        elif not params.get("cursor"):
            result(message, {"data": [model("hidden-fixture", "Hidden Fixture", ["low"], "low", hidden=True),
                                      model("deck-text-v1", "Deck Text", ["medium", "high"], "medium")],
                             "nextCursor": "page 2 / opaque"})
        else:
            assert params["cursor"] == "page 2 / opaque"
            extras = [model(f"extra-{number}", f"Extra Model {number}", ["low"], "low")
                      for number in range(1, 7)]
            page = [model("deck-vision-v2", "Deck Vision", ["low", "high", "max"], "low",
                          images=True, is_default=True)] + extras
            if catalog_mode != "without-sol":
                efforts = ["low", "max"] if catalog_mode == "sol-without-high" else ["low", "high", "max"]
                page.insert(0, model("gpt-6.2-sol", "GPT-6.2-Sol", efforts, "low",
                                     hidden=catalog_mode == "hidden-sol", images=True))
            result(message, {"data": page, "nextCursor": None})
    elif method == "account/read":
        assert isolated and params["refreshToken"] is False
        result(message, {"requiresOpenaiAuth": True, "account": {"type": "chatgpt"}})
    elif method == "account/rateLimits/read":
        assert isolated
        if (root / "quota-unavailable").exists():
            frame({"id": message["id"], "error": {"code": -32000, "message": "quota unavailable"}})
        else:
            result(message, {
                "rateLimits": {"limitId": "codex", "primary": {"usedPercent": 5, "windowDurationMins": 300}},
                "rateLimitsByLimitId": {
                    "codex": {
                        "primary": {"usedPercent": 30, "windowDurationMins": 300},
                        "secondary": {"usedPercent": 60, "windowDurationMins": 10080, "resetsAt": 1900000000}},
                    "additional": {"limitName": "Additional allowance", "primary": {"usedPercent": 107}}}})
    elif method == "thread/start":
        assert not thread_started
        thread_started = True
        assert isolated and params["ephemeral"] and params["permissions"] == profile
        assert params["environments"] == params["runtimeWorkspaceRoots"] == []
        deck_tools = [tool["name"] for tool in params["dynamicTools"]]
        assert deck_tools in ([], ["read_deck", "edit_deck"])
        if deck_tools:
            assert "artwork" in params["dynamicTools"][0]["inputSchema"]["properties"]["section"]["enum"]
        assert params["approvalPolicy"] == "never" and pathlib.Path(params["cwd"]) == cwd
        thread_instructions = params["developerInstructions"]
        assert thread_instructions in ("Review the proposed layout.", "Review the latest layout.")
        assert params["allowProviderModelFallback"] is False
        thread_model = params["model"]
        thread_effort = params["config"]["model_reasoning_effort"]
        assert thread_effort == ("max" if thread_model == "gpt-6.2-sol" else "high")
        result(message, {"thread": {"id": thread_id, "ephemeral": True}, "cwd": str(cwd),
                         "activePermissionProfile": {"id": profile}, "approvalPolicy": "never",
                         "model": "other-fixture" if (root / "change-model").exists() else thread_model,
                         "reasoningEffort": "other-effort" if (root / "change-effort").exists() else thread_effort,
                         "instructionSources": [str(cwd / "unrelated.md")] if (root / "foreign-instruction").exists() else [],
                         "sandbox": {"type": "readOnly", "networkAccess": (root / "deny-profile").exists()}})
    elif method == "turn/start":
        assert thread_started
        previous_turn_id = turn_id
        turn_number += 1
        turn_id = f"{cwd.name}-turn-{turn_number}"
        for marker in ("deny-profile", "change-model", "change-effort", "foreign-instruction"):
            assert not (root / marker).exists(), "inference must not start: " + marker
        assert params["threadId"] == thread_id and params["approvalPolicy"] == "never"
        assert params["model"] == thread_model and params["effort"] == thread_effort
        assert "sandboxPolicy" not in params
        request_id = params["clientUserMessageId"]
        native = request_id.startswith("native-")
        reply_schema = {"type": "string", "const": request_id} if native else {"type": "string"}
        if deck_tools:
            assert "outputSchema" not in params
        else:
            assert params["outputSchema"] == {"type": "object", "required": ["reply"],
                                              "properties": {"reply": reply_schema},
                                              "additionalProperties": False}
        request = json.loads(params["input"][0]["text"])
        expected_model, expected_effort = {
            "first": ("gpt-6.2-sol", "max"),
            "cancel-known": ("deck-text-v1", "high"),
            "stale-project": ("deck-text-v1", "high"),
            "fresh-project": ("deck-text-v1", "high")
        }.get(request_id, ("gpt-6.2-sol", "max") if native else ("deck-text-v1", "high"))
        assert params["model"] == expected_model and params["effort"] == expected_effort
        if request_id == "first":
            assert request == {"request": "Draft a tiny moss exhibit.", "context": {"scope": "moss"}}
            plain, picture, second_picture, face = params["input"][1:]
            assert plain["text"] == "Text attachment 1:\nAn original test fixture."
            assert not any(part in line for part in ("fixture.txt", "fixture.png", "<svg", "<rect"))
            for image, size in [(picture, (2, 3)), (second_picture, (3, 2)), (face, (550, 1100))]:
                assert image["type"] == "image" and image["url"].startswith("data:image/png;base64,")
                png = base64.b64decode(image["url"].split(",", 1)[1])
                assert struct.unpack(">II", png[16:24]) == size
                assert b"image metadata must be discarded" not in png
            (root / "actual-attachment-input").write_text(picture["url"], encoding="ascii")
            (root / "second-attachment-input").write_text(second_picture["url"], encoding="ascii")
        elif request_id == "fresh-project":
            assert request == {"request": "Draft a bell exhibit.", "context": {"scope": "bell"}}
            assert len(params["input"]) == 1 and "moss" not in line
        if native:
            context = request["context"]
            previous_request = context["previous_turn_id"]
            assert request["request"] == "Native fixture request " + request_id
            assert context["latest_content"] == "fresh-" + request_id
            assert context["previous_execution"] == {"request_id": previous_request, "status": "applied"}
            if "recovery_history" in context:
                assert context["recovery_history"] == ([{"request_id": previous_request,
                    "question": "Prior fixture question.", "outcome": "A saved Deck change.", "status": "applied"}]
                    if previous_request and request_id != "native-after-attachment" else [])
            assert len(params["input"]) == (2 if request_id == "native-attachment" else 1)
            if request_id == "native-attachment":
                assert params["input"][1]["text"] == "Text attachment 1:\nAn original test fixture."
            (root / (request_id + ".json")).write_text(json.dumps({
                "thread": thread_id, "turn": turn_id, "ordinal": turn_number, "cwd": str(cwd),
                "history": "recovery_history" in context, "instructions": thread_instructions,
                "rpc": message["id"], "attachments": len(params["input"]) - 1
            }), encoding="utf-8")
            if previous_turn_id:
                # These notifications arrive before the response to the next turn/start call.
                # None may bind the new request to any earlier turn of the retained thread.
                for stale_id in {previous_turn_id, f"{cwd.name}-turn-1"}:
                    event("turn/started", threadId=thread_id, turn={"id": stale_id})
                    reroute(turn=stale_id)
                    event("item/completed", threadId=thread_id, turnId=stale_id,
                          item={"type": "agentMessage", "phase": "final_answer", "text": "old response"})
                    event("turn/completed", threadId=thread_id,
                          turn={"id": stale_id, "status": "completed"})
        if request_id in ("disconnect", "native-disconnect"):
            sys.exit(6)
        if request_id == "reroute-before-start":
            reroute()
        event("turn/started", threadId=thread_id, turn={"id": turn_id})
        result(message, {"turn": {"id": turn_id, "status": "inProgress"}})
        if request_id == "reroute":
            reroute()
        event("thread/settings/updated", threadId=thread_id,
              threadSettings={"model": thread_model,
                              "effort": "other-effort" if request_id == "changed-effort" else thread_effort})
        event("item/agentMessage/delta", threadId=thread_id, turnId=turn_id, itemId="fixture",
              delta='{"reply":"partial')
        if request_id in ("cancel-known", "stale-project", "native-cancel"):
            continue
        if request_id == "first":
            search = {"type": "webSearch", "id": "web-fixture", "query": "public reference"}
            event("item/started", threadId=thread_id, turnId=turn_id, item=search)
            event("item/completed", threadId=thread_id, turnId=turn_id, item=search)
            for _ in range(500):
                if (root / "release-first").exists():
                    break
                time.sleep(0.01)
            else:
                sys.exit(7)
        if request_id == "tool-call":
            frame({"id": "unwanted-tool", "method": "item/commandExecution/requestApproval", "params": {}})
            continue
        if request_id.startswith("native-editor"):
            assert deck_tools == ["read_deck", "edit_deck"]
            event("item/completed", threadId=thread_id, turnId=turn_id,
                  item={"type": "contextCompaction", "id": "fixture-context"})
            reading = {"section": "frame", "query": "artwork", "start": 0}
            calls = [("inspect", "read_deck", reading), ("edit", "edit_deck", {"actions_json": "[{}]"})]
            if request_id == "native-editor-first":
                calls.insert(1, ("style-preview", "read_deck", {"section": "artwork", "query": ["Peer A", "Peer B"], "start": 0}))
                calls.insert(2, ("style-reference", "read_deck", {"section": "artwork", "query": ["Peer A", "Peer B"],
                                                                "start": 0, "reference_only": True}))
            if request_id == "native-editor-next":
                calls += [(f"inspect-{index}", "read_deck", reading) for index in range(5)]
            for index, (key, tool, arguments) in enumerate(calls):
                call_id = turn_id + "-" + key
                tool_item = {"type": "dynamicToolCall", "id": call_id, "namespace": None,
                             "tool": tool, "arguments": arguments, "status": "inProgress"}
                event("item/started", threadId=thread_id, turnId=turn_id, item=tool_item)
                frame({"id": key, "method": "item/tool/call", "params": {"threadId": thread_id,
                    "turnId": turn_id, "callId": call_id, "tool": tool, "namespace": None, "arguments": arguments}})
                answer = json.loads(sys.stdin.readline())
                assert answer["id"] == key and answer["result"]["success"] == (index < 6)
                content = answer["result"]["contentItems"]
                assert content[0]["type"] == "inputText"
                text = content[0]["text"]
                if index < 6:
                    assert json.loads(text)["called"] == tool
                else:
                    assert "editor tool limit" in text
                if key == "style-preview":
                    assert len(content) == 3 and "preview_images" not in json.loads(text)
                    assert content[1]["imageUrl"] != content[2]["imageUrl"]
                    for image in content[1:]:
                        assert image["type"] == "inputImage"
                        prefix, jpeg = image["imageUrl"].split(",", 1)
                        assert prefix == "data:image/jpeg;base64" and base64.b64decode(jpeg).startswith(b"\xff\xd8")
                else:
                    assert len(content) == 1
                event("item/completed", threadId=thread_id, turnId=turn_id, item={**tool_item, "status": "completed"})
        reroute(turn="other-turn")
        reroute(thread="other-thread")
        event("turn/completed", threadId=thread_id, turn={"id": "other-turn", "status": "completed"})
        event("turn/completed", threadId="other-thread", turn={"id": turn_id, "status": "completed"})
        event("account/rateLimits/updated", rateLimits={"limitId": "codex", "secondary": {
            "usedPercent": 63, "windowDurationMins": 10080, "resetsAt": 1900000000}})
        event("thread/tokenUsage/updated", threadId=thread_id, turnId=turn_id, tokenUsage={
            "modelContextWindow": 1000, "total": {"totalTokens": 200 * turn_number},
            "last": {"totalTokens": 120, "inputTokens": 100,
            "cachedInputTokens": 25, "outputTokens": 20, "reasoningOutputTokens": 8}})
        event("thread/tokenUsage/updated", threadId=thread_id, turnId="other-turn", tokenUsage={
            "modelContextWindow": 1000, "last": {"totalTokens": 900}})
        item('{"reply":"commentary"}', "commentary")
        if request_id == "invalid":
            item('not a Deck response')
        elif deck_tools:
            item(request_id)
        else:
            item(json.dumps({"reply": request_id}))
        finish()
        finish()
        if request_id == "native-idle-death":
            for _ in range(500):
                if (root / "release-native-idle-death").exists():
                    sys.exit(0)
                time.sleep(0.01)
            sys.exit(7)
    elif method == "turn/interrupt":
        assert params == {"threadId": thread_id, "turnId": turn_id}
        (root / "interrupt").write_text("matched", encoding="utf-8")
        result(message, {})
        item('{"reply":"cancelled result must be discarded"}')
        finish()
    else:
        assert False, method
)PY";

void require(bool value, const char* message) {
    if (!value)
        throw std::runtime_error(message);
}

void write(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    require(
        file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(),
        "write chat fixture"
    );
}

void writeExecutable(const QString& path, const QByteArray& bytes) {
    require(QDir().mkpath(QFileInfo(path).absolutePath()), "create executable directory");
    write(path, bytes);
    require(
        QFile::setPermissions(
            path,
            QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
        ),
        "make fake Codex executable"
    );
}

void verifyExecutableSelection(const QDir& folder) {
    constexpr auto runtimeVariable = "CODEX_APP_RUNTIME_CLI_PATH";
    const auto previousRuntime = qgetenv(runtimeVariable);
    const auto previousPath = qgetenv("PATH");
    const auto restoreEnvironment = qScopeGuard([&] {
        if (previousRuntime.isNull())
            qunsetenv(runtimeVariable);
        else
            qputenv(runtimeVariable, previousRuntime);
        if (previousPath.isNull())
            qunsetenv("PATH");
        else
            qputenv("PATH", previousPath);
    });
    const auto systemApps = folder.absoluteFilePath("System Applications");
    const auto userApps = folder.absoluteFilePath("User Applications");
    const QStringList applications{systemApps, userApps};
    const auto embedded = QDir(userApps).filePath(
        "ChatGPT.app/Contents/Resources/codex-cli/CodexCLI.app/Contents/MacOS/codex"
    );
    const auto legacy = QDir(systemApps).filePath("Codex.app/Contents/Resources/codex");
    const auto desktopRuntime = folder.absoluteFilePath("Runtime CLI/codex");
    const auto pathCli = folder.absoluteFilePath("path/codex");
    const auto selected = folder.absoluteFilePath("Selected CLI/codex");
    for (const auto& program : {embedded, legacy, desktopRuntime, pathCli, selected})
        writeExecutable(program, "#!/bin/sh\nexit 0\n");
    qputenv(runtimeVariable, QFile::encodeName(desktopRuntime));
    qputenv("PATH", QFile::encodeName(QFileInfo(pathCli).absolutePath()));
    QSettings settings(folder.absoluteFilePath("selection.conf"), QSettings::IniFormat);
    const auto resolve = [&] { return deck_codex::executable(settings, applications); };
    require(
        deck_codex::setExecutable(settings, QUrl::fromLocalFile(selected)) && resolve() == selected,
        "prefer an explicitly chosen CLI over desktop discovery"
    );
    require(
        QFile::remove(selected) && resolve().isEmpty()
            && deck_codex::hasExplicitExecutable(settings),
        "retain an unavailable explicit choice without executing a fallback"
    );
    CodexChatController unavailable(settings.fileName());
    unavailable.refreshModels();
    require(
        !unavailable.loadingModels() && unavailable.error().contains("selected Codex CLI"),
        "explain an unavailable explicit choice in chat"
    );
    require(
        deck_codex::setExecutable(settings, {}) && resolve() == desktopRuntime,
        "prefer the desktop runtime environment over installed bundles and PATH"
    );
    qputenv(runtimeVariable, QFile::encodeName(folder.absolutePath()));
    require(
        resolve() == embedded,
        "recover from an invalid runtime path using the current app bundle"
    );
    require(QFile::remove(embedded) && resolve() == legacy, "discover the older macOS app layout");
    require(
        QFile::remove(legacy) && resolve() == pathCli,
        "retain standalone CLI discovery on PATH"
    );
}

bool waitFor(const std::function<bool()>& predicate) {
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < 6000) {
        QCoreApplication::processEvents();
        QThread::msleep(5);
    }
    return predicate();
}

void verifyPicker(CodexChatController& chat, const QDir& folder, const QSettings& settings) {
    QQuickWindow window;
    window.resize(430, 340);
    QQmlEngine engine;
    engine.addImageProvider("deck-icons", new DeckIconImageProvider);
    QQmlComponent component(&engine);
    component.loadFromModule("Deck.Desktop", "CodexModelPicker");
    const std::unique_ptr<QObject> control(
        component.createWithInitialProperties({{"chat", QVariant::fromValue(&chat)}})
    );
    auto* trigger = qobject_cast<QQuickItem*>(control.get());
    if (!trigger)
        throw std::runtime_error(component.errorString().toStdString());
    trigger->setParentItem(window.contentItem());
    trigger->setPosition(QPointF(240, 280));
    trigger->setSize(QSizeF(155, 32));
    window.show();
    window.requestActivate();
    require(waitFor([&] { return window.isExposed(); }), "expose the packaged model picker");

    auto* spinner = trigger->findChild<QQuickItem*>("deckCodexChatModelsBusy");
    require(spinner && !spinner->isVisible(), "hide the discovery spinner before loading");
    const auto refresh = [&] {
        QCoreApplication::processEvents();
        const auto idleWidth = trigger->implicitWidth();
        chat.refreshModels();
        require(
            chat.loadingModels() && spinner->isVisible() && spinner->property("running").toBool()
                && trigger->property("text").toString() == QStringLiteral("Loading models…")
                && qFuzzyCompare(trigger->implicitWidth(), idleWidth),
            "show discovery feedback in the model button without changing its size"
        );
        require(waitFor([&] { return !chat.loadingModels(); }), "finish offline model discovery");
        require(
            !spinner->isVisible() && !spinner->property("running").toBool(),
            "stop discovery feedback at the terminal result"
        );
    };
    const auto catalogMode = folder.filePath("catalog-mode");
    write(catalogMode, "failure");
    refresh();
    require(
        chat.error().contains("invalid model list") && chat.models().isEmpty(),
        "report a terminal model catalog failure"
    );
    write(catalogMode, "hidden-sol");
    refresh();
    require(
        chat.error().isEmpty() && chat.model() == "deck-vision-v2" && chat.effort() == "low"
            && !settings.contains(modelPreferenceKey),
        "use the provider default when Sol is hidden and leave settings untouched"
    );
    require(QFile::remove(catalogMode), "restore the visible Sol fixture");
    refresh();
    const auto catalog = chat.models();
    require(
        chat.error().isEmpty() && catalog.size() == 10
            && catalog[0].toMap().value("hidden").toBool()
            && catalog[0].toMap().value("model").toString() == "hidden-fixture"
            && catalog[1].toMap().value("displayName").toString() == "Deck Text"
            && chat.model() == "gpt-6.2-sol" && chat.effort() == "high"
            && chat.efforts() == QStringList{"low", "high", "max"} && !chat.canResetEffort()
            && !settings.contains(modelPreferenceKey) && !settings.contains(effortPreferenceKey),
        "finish model pagination and choose visible Sol High without writing preferences"
    );
    chat.selectModel(chat.model());
    require(
        settings.value(modelPreferenceKey).toString() == "gpt-6.2-sol",
        "store an explicit selection of the currently displayed model"
    );

    auto* popup = trigger->findChild<QObject*>("deckCodexChatModelPopup");
    require(popup, "find the packaged model popup");
    const auto pointer = [&](QQuickItem& item,
                             QEvent::Type type,
                             qreal fraction,
                             Qt::MouseButton button,
                             Qt::MouseButtons buttons) {
        const auto scene = item.mapToScene(QPointF(item.width() * fraction, item.height() / 2));
        const auto global = window.mapToGlobal(scene.toPoint());
        QMouseEvent event(type, scene, global, button, buttons, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &event);
    };
    const auto click = [&](QQuickItem& item, qreal fraction = 0.5) {
        // Changing pages moves the popup. Click the geometry of the next rendered frame.
        bool rendered = false;
        QObject frame;
        QObject::connect(
            &window,
            &QQuickWindow::afterFrameEnd,
            &frame,
            [&] { rendered = true; },
            Qt::QueuedConnection
        );
        window.update();
        require(waitFor([&] { return rendered; }), "render the picker before pointer input");
        pointer(item, QEvent::MouseMove, fraction, Qt::NoButton, Qt::NoButton);
        pointer(item, QEvent::MouseButtonPress, fraction, Qt::LeftButton, Qt::LeftButton);
        pointer(item, QEvent::MouseButtonRelease, fraction, Qt::LeftButton, Qt::NoButton);
        QCoreApplication::processEvents();
    };
    const auto pressKey = [&](Qt::Key key) {
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
        QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &press);
        QCoreApplication::sendEvent(&window, &release);
        QCoreApplication::processEvents();
    };
    click(*trigger);
    require(
        waitFor([&] { return popup->property("opened").toBool(); }),
        "open the picker by click"
    );
    const auto height = popup->property("height").toReal();
    require(height >= 82 && height <= 94, "keep the effort popup compact with a combined heading");
    auto* content = popup->property("contentItem").value<QQuickItem*>();
    require(content, "access the packaged popup content");
    const auto item = [&](const char* name) -> QQuickItem& {
        auto* found = content->findChild<QQuickItem*>(QString::fromLatin1(name));
        require(found, name);
        return *found;
    };
    auto& slider = item("deckCodexChatEffort");
    require(slider.property("to").toInt() == 2, "render just the server's three Sol efforts");
    click(slider, 0.96);
    require(
        chat.effort() == "max" && trigger->property("text").toString() == "GPT-6.2 Sol Max",
        "select the last effort by pointer and format the display name without modifying the model"
    );
    pressKey(Qt::Key_Left);
    require(chat.effort() == "high", "adjust effort from the keyboard");
    pointer(slider, QEvent::MouseButtonPress, 0.5, Qt::LeftButton, Qt::LeftButton);
    pointer(slider, QEvent::MouseMove, 0.04, Qt::NoButton, Qt::LeftButton);
    require(chat.effort() == "high", "preview a dragged step without persisting before release");
    pointer(slider, QEvent::MouseButtonRelease, 0.04, Qt::LeftButton, Qt::NoButton);
    require(chat.effort() == "low", "commit the dragged step on release");
    click(slider, 0.96);

    auto& browse = item("deckCodexChatBrowseModels");
    auto& list = item("deckCodexChatModelList");
    click(browse);
    require(waitFor([&] { return list.hasActiveFocus(); }), "focus the model list after browsing");
    require(
        list.property("count").toInt() == 9 && item("deckCodexChatModelScroll").isVisible(),
        "keep all visible models reachable in the compact scrollable list"
    );
    pressKey(Qt::Key_Up);
    pressKey(Qt::Key_Return);
    require(
        chat.model() == "deck-text-v1" && chat.effort() == "medium"
            && slider.property("to").toInt() == 1,
        "choose a different model by keyboard and reflect its own effort choices"
    );
    click(browse);
    require(waitFor([&] { return list.hasActiveFocus(); }), "return focus to the model list");
    pressKey(Qt::Key_Down);
    pressKey(Qt::Key_Return);
    require(
        chat.model() == "gpt-6.2-sol" && chat.effort() == "max",
        "restore the model's saved effort"
    );
    click(item("deckCodexChatResetEffort"));
    require(
        chat.effort() == "high" && !chat.canResetEffort(),
        "reset the active model through the picker"
    );
    click(browse);
    trigger->setProperty("showHiddenModels", true);
    require(
        waitFor([&] { return list.property("count").toInt() == 10; }),
        "include hidden models when enabled"
    );
    pressKey(Qt::Key_Escape);
    require(
        waitFor([&] { return !popup->property("visible").toBool(); }),
        "dismiss the picker from the keyboard"
    );

    chat.selectEffort("max");
    write(catalogMode, "without-sol");
    refresh();
    require(
        chat.error().isEmpty() && chat.model() == "deck-vision-v2" && chat.effort() == "low"
            && settings.value(modelPreferenceKey).toString() == "gpt-6.2-sol",
        "use the provider fallback without overwriting the saved model missing from this catalog"
    );
    require(QFile::remove(catalogMode), "restore the full catalog after the fallback");
    refresh();
    require(
        chat.model() == "gpt-6.2-sol" && chat.effort() == "max" && chat.canResetEffort(),
        "restore the saved model and effort when a refresh brings it back"
    );
    chat.resetEffort();
    write(catalogMode, "sol-without-high");
    refresh();
    require(
        chat.error().isEmpty() && chat.model() == "gpt-6.2-sol" && chat.effort() == "low"
            && chat.efforts() == QStringList{"low", "max"},
        "use Sol's provider default when High is unavailable"
    );
    chat.selectEffort("max");
    chat.resetEffort();
    require(chat.effort() == "low" && !chat.canResetEffort(), "reset Sol to its available default");
    require(QFile::remove(catalogMode), "restore all Sol effort options");
    refresh();
    require(chat.effort() == "high", "restore the High default when it becomes available");
}

void verifyNativeContinuity(
    const QDir& folder,
    const QString& executable,
    const QString& textPath
) {
    const auto settingsPath = folder.filePath("native-chat.conf");
    QSettings settings(settingsPath, QSettings::IniFormat);
    settings.setValue("integrations/codexExecutable", executable);
    settings.sync();
    CodexChatController chat(settingsPath);
    QStringList completed, failed;
    QVariantMap editorUsage;
    QObject::connect(
        &chat,
        &CodexChatController::completed,
        &chat,
        [&](const QString& id, const QVariantMap& result) {
            if (id.startsWith("native-editor")) editorUsage = chat.completedUsage();
            completed.append(
                result.value("reply").toString() == id ? id : QStringLiteral("wrong answer")
            );
        }
    );
    QObject::connect(
        &chat,
        &CodexChatController::failed,
        &chat,
        [&](const QString& id, const QString&) { failed.append(id); }
    );
    chat.refreshModels();
    require(waitFor([&] { return !chat.loadingModels(); }), "load native continuity catalog");
    chat.selectModel("gpt-6.2-sol");
    chat.selectEffort("max");
    require(
        chat.model() == "gpt-6.2-sol" && chat.effort() == "max",
        "use Sol Max for native continuity"
    );

    QString conversationId = "e844d813-cfc0-4a2d-8dc2-4a2c5bf2d112";
    QString conversationScope = R"json(["current",["card-a"],"card-a"])json";
    QString instructions = "Review the proposed layout.";
    const auto send = [&](const QString& id,
                          const QString& previous,
                          const QVariantList& files = {},
                          const QJSValue& tool = {}) {
        QVariantList recovery;
        if (!previous.isEmpty() && id != "native-after-attachment")
            recovery.append(
                QVariantMap{
                    {"request_id", previous},
                    {"question", "Prior fixture question."},
                    {"outcome", "A saved Deck change."},
                    {"status", "applied"}
                }
            );
        const QVariantMap context{
            {"scope", "current"},
            {"conversation_id", conversationId},
            {"previous_turn_id", previous},
            {"conversation_scope", conversationScope},
            {"recovery_history", recovery},
            {"previous_execution", QVariantMap{{"request_id", previous}, {"status", "applied"}}},
            {"latest_content", "fresh-" + id}
        };
        const QVariantMap schema{
            {"type", "object"},
            {"required", QStringList{"reply"}},
            {"properties", QVariantMap{{"reply", QVariantMap{{"type", "string"}, {"const", id}}}}},
            {"additionalProperties", false}
        };
        return chat.send(id, "Native fixture request " + id, context, schema, instructions, files, tool);
    };
    const auto receipt = [&](const QString& id) {
        QFile file(folder.filePath(id + ".json"));
        require(file.open(QIODevice::ReadOnly), "read native App Server receipt");
        const auto document = QJsonDocument::fromJson(file.readAll());
        require(document.isObject(), "decode the native App Server receipt");
        return document.object();
    };
    const auto complete = [&](const QString& id,
                              const QString& previous,
                              const QString& state,
                              const QVariantList& files = {},
                              const QJSValue& tool = {}) {
        const auto count = completed.size();
        require(
            send(id, previous, files, tool) && chat.sessionState() == state,
            "admit the expected native session"
        );
        if (!waitFor([&] { return !chat.busy(); }) || completed.size() != count + 1
            || completed.last() != id || !chat.error().isEmpty() || chat.sessionState() != state) {
            throw std::runtime_error(
                QString("Native turn %1 failed: %2").arg(id, chat.error()).toStdString()
            );
        }
        return receipt(id);
    };
    const auto reused = [](const QJsonObject& before, const QJsonObject& after) {
        return before.value("thread") == after.value("thread")
               && before.value("cwd") == after.value("cwd")
               && before.value("turn") != after.value("turn")
               && after.value("rpc").toInt() > before.value("rpc").toInt()
               && after.value("ordinal").toInt() == before.value("ordinal").toInt() + 1
               && !after.value("history").toBool();
    };
    const auto restored = [](const QJsonObject& before, const QJsonObject& after) {
        return before.value("thread") != after.value("thread")
               && before.value("cwd") != after.value("cwd") && after.value("ordinal").toInt() == 1
               && after.value("history").toBool();
    };

    const auto first = complete("native-start", "", "started");
    chat.refreshQuota(true);
    require(waitFor([&] { return !chat.quota().value("loading").toBool(); })
                && !chat.quota().value("failed").toBool(),
            "refresh account quota from an idle live App Server without retiring its native thread");
    const auto second = complete("native-next", "native-start", "continued");
    const auto third = complete("native-third", "native-next", "continued");
    require(
        first.value("ordinal").toInt() == 1 && first.value("history").toBool()
            && reused(first, second) && reused(second, third),
        "reuse one verified process and thread, filter prior turn events, and send fresh context "
        "and schema"
    );

    const auto fork = complete("native-fork", "native-next", "restored");
    require(restored(third, fork), "a mismatched predecessor restores into a fresh thread");
    conversationScope = R"json(["current",["card-a"],"card-b"])json";
    const auto scoped = complete("native-scope", "native-fork", "restored");
    require(restored(fork, scoped), "changing the reference inside a scope retires the thread");
    conversationId = "78ed5023-4dd1-4be8-870f-c64615da9ca4";
    const auto switched = complete("native-project", "native-scope", "restored");
    require(
        restored(scoped, switched),
        "changing the logical project conversation retires the thread"
    );
    instructions = "Review the latest layout.";
    const auto changedInstructions = complete("native-instructions", "native-project", "restored");
    require(
        restored(switched, changedInstructions)
            && changedInstructions.value("instructions").toString() == instructions,
        "verify a new thread after changing developer instructions"
    );

    const auto attachment = complete(
        "native-attachment",
        "native-instructions",
        "restored",
        {QUrl::fromLocalFile(textPath)}
    );
    const auto afterAttachment =
        complete("native-after-attachment", "native-attachment", "restored");
    require(
        restored(changedInstructions, attachment) && restored(attachment, afterAttachment)
            && attachment.value("attachments").toInt() == 1
            && afterAttachment.value("attachments").toInt() == 0,
        "retire attachment threads on both sides of the attachment request"
    );

    chat.selectModel("deck-text-v1");
    chat.selectModel("gpt-6.2-sol");
    chat.selectEffort("high");
    chat.selectEffort("max");
    const auto afterSelection = complete("native-selection", "native-after-attachment", "restored");
    require(
        restored(afterAttachment, afterSelection),
        "retire a thread after model or effort changes"
    );
    chat.refreshModels();
    require(
        waitFor([&] { return !chat.loadingModels(); }) && chat.sessionState().isEmpty(),
        "refresh the catalog and retire the native session"
    );
    const auto afterRefresh = complete("native-refresh", "native-selection", "restored");
    require(restored(afterSelection, afterRefresh), "restore history after model discovery");

    const auto previousCount = completed.size();
    require(
        send("native-cancel", "native-refresh") && chat.sessionState() == "continued"
            && waitFor([&] { return chat.status() == "Receiving the response…"; }),
        "start another cancellable turn of the live thread"
    );
    chat.cancel();
    require(
        waitFor([&] { return !chat.busy(); }) && failed == QStringList{"native-cancel"}
            && completed.size() == previousCount,
        "cancel one native turn and retire its thread"
    );
    const auto afterCancel = complete("native-after-cancel", "native-cancel", "restored");
    require(
        restored(receipt("native-cancel"), afterCancel),
        "restore after a cancelled native turn"
    );

    const auto release = folder.filePath("release-native-idle-death");
    QFile::remove(release);
    const auto idleDeath = complete("native-idle-death", "native-after-cancel", "continued");
    require(
        reused(afterCancel, idleDeath),
        "keep the verified process idle after a completed turn"
    );
    QPointer<QProcess> idleProcess;
    const auto cwd = idleDeath.value("cwd").toString();
    for (auto* process : chat.findChildren<QProcess*>())
        if (process->workingDirectory() == cwd)
            idleProcess = process;
    require(
        idleProcess && idleProcess->state() == QProcess::Running,
        "observe the retained idle process"
    );
    write(release, "ready");
    require(
        waitFor([&] { return !idleProcess || idleProcess->state() == QProcess::NotRunning; })
            && chat.error().isEmpty() && failed == QStringList{"native-cancel"},
        "retire an idle process exit without failing an already completed turn"
    );
    const auto afterIdleDeath =
        complete("native-after-idle-death", "native-idle-death", "restored");
    require(
        restored(idleDeath, afterIdleDeath),
        "restore history after the idle native process exits"
    );

    require(
        send("native-disconnect", "native-after-idle-death") && chat.sessionState() == "continued"
            && waitFor([&] { return !chat.busy(); })
            && failed == QStringList{"native-cancel", "native-disconnect"},
        "retire an active native transport failure"
    );
    const auto afterDisconnect =
        complete("native-after-disconnect", "native-disconnect", "restored");
    require(
        restored(receipt("native-disconnect"), afterDisconnect),
        "restore after an active process exit"
    );

    chat.reset();
    require(chat.sessionState().isEmpty(), "reset the native conversation state");
    const auto afterReset = complete("native-after-reset", "native-after-disconnect", "restored");
    require(
        restored(afterDisconnect, afterReset),
        "restore a portable conversation after resetting the project"
    );
    QJSEngine engine;
    QImage peer(4, 4, QImage::Format_RGB32);
    QJsonArray previews;
    for (const auto color : {Qt::green, Qt::blue}) {
        peer.fill(color);
        QBuffer jpeg;
        require(jpeg.open(QIODevice::WriteOnly) && peer.save(&jpeg, "JPEG"), "create a tiny artwork tool fixture");
        previews.append("data:image/jpeg;base64," + QString::fromLatin1(jpeg.data().toBase64()));
    }
    engine.globalObject().setProperty("toolPreviews", engine.toScriptValue(previews.toVariantList()));
    const auto tool = engine.evaluate(R"js((name, raw) => {
        const args = JSON.parse(raw);
        if (name === 'read_deck' && args.section === 'artwork') {
            const result = {ok: true, called: name};
            if (!args.reference_only) result.preview_images = toolPreviews;
            return JSON.stringify(result);
        }
        return JSON.stringify({ok: name === 'read_deck' ? args.query === 'artwork' : args.actions_json === '[{}]', called: name});
    })js");
    const auto editorFirst = complete("native-editor-first", "native-after-reset", "restored", {}, tool);
    const auto editorNext = complete("native-editor-next", "native-editor-first", "continued", {}, tool);
    require(restored(afterReset, editorFirst) && reused(editorFirst, editorNext)
                && editorUsage.value("totalTokens") == 200 && editorUsage.value("contextTokens") == 120,
            "registered Deck tools deliver multiple images in one reply, survive compaction and decline a seventh call");
    chat.reset();
}
} // namespace

QJsonObject codex_chat_smoke::verify(const QString& directory) {
    const QDir folder(directory);
    require(QDir().mkpath(directory), "create Codex chat smoke directory");
    verifyExecutableSelection(folder);
    const auto executable = folder.filePath("codex-fixture");
    const auto settingsPath = folder.filePath("chat.conf");
    writeExecutable(executable, fixture);
    QSettings settings(settingsPath, QSettings::IniFormat);
    settings.setValue("integrations/codexExecutable", executable);
    settings.sync();
    const auto textPath = folder.filePath("fixture.txt");
    const auto imagePath = folder.filePath("fixture.png");
    const auto selectedImage = QUrl::fromLocalFile(imagePath);
    const auto secondImagePath = folder.filePath("second-fixture.png");
    const auto selectedSecondImage = QUrl::fromLocalFile(secondImagePath);
    write(textPath, "An original test fixture.");
    QImage image(2, 3, QImage::Format_ARGB32);
    image.fill(QColor(51, 111, 75));
    image.setText("Description", "image metadata must be discarded");
    require(image.save(imagePath), "write Codex chat smoke image");
    QImage secondImage(3, 2, QImage::Format_ARGB32);
    secondImage.fill(QColor(129, 67, 22));
    require(secondImage.save(secondImagePath), "write second Codex chat smoke image");
    const auto face = QStringLiteral(
        R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 60 120">
        <rect width="60" height="120" fill="#143b32"/></svg>)svg"
    );
    CodexChatController chat(settingsPath);
    QStringList passed, failures;
    QString message;
    QString completedAttachment;
    QString secondCompletedAttachment;
    QVariantMap firstUsage;
    bool rejectedOtherAttachmentIdentities = false;
    QObject::connect(
        &chat,
        &CodexChatController::completed,
        &chat,
        [&](const QString& id, const QVariantMap& result) {
            if (id == "first") {
                firstUsage = chat.completedUsage();
                completedAttachment = chat.artworkReference(id, selectedImage);
                secondCompletedAttachment = chat.artworkReference(id, selectedSecondImage);
                rejectedOtherAttachmentIdentities =
                    chat.artworkReference("other-request", selectedImage).isEmpty()
                    && chat.artworkReference(id, QUrl::fromLocalFile(textPath)).isEmpty();
            }
            passed.append(
                result.value("reply").toString() == id ? id : QStringLiteral("wrong answer")
            );
        }
    );
    QObject::connect(
        &chat,
        &CodexChatController::failed,
        &chat,
        [&](const QString& id, const QString& error) {
            failures.append(id);
            message = error;
        }
    );
    const QVariantMap schema{
        {"type", "object"},
        {"required", QStringList{"reply"}},
        {"properties", QVariantMap{{"reply", QVariantMap{{"type", "string"}}}}},
        {"additionalProperties", false}
    };
    const auto send = [&](const QString& id,
                          const QString& prompt = "Draft a tiny moss exhibit.",
                          const QString& scope = "moss",
                          const QVariantList& files = {}) {
        return chat
            .send(id, prompt, {{"scope", scope}}, schema, "Review the proposed layout.", files);
    };

    verifyPicker(chat, folder, settings);
    chat.refreshQuota(false);
    require(chat.quota().value("loading").toBool()
                && waitFor([&] { return !chat.quota().value("loading").toBool(); }),
            "load quota before sending any model turn");
    const auto snapshot = chat.quota();
    const auto windows = snapshot.value("windows").toList();
    require(windows.size() == 3 && windows.first().toMap().value("remaining") == 70
                && windows.at(1).toMap().value("minutes") == 10080
                && windows.at(1).toMap().value("resetsAt").toLongLong() == 1900000000
                && snapshot.value("limiting").toMap().value("remaining") == 0
                && snapshot.value("observedAt").toLongLong() > 0 && !chat.busy() && chat.error().isEmpty(),
            "prefer keyed quota windows, including exhausted allowances, over the mirrored legacy meter");
    write(folder.filePath("quota-unavailable"), "unavailable");
    chat.refreshQuota(true);
    require(waitFor([&] { return !chat.quota().value("loading").toBool(); })
                && chat.quota().value("failed").toBool()
                && chat.quota().value("windows").toList() == windows && chat.error().isEmpty(),
            "a quota refresh error keeps the last reading and leaves chat available");
    require(QFile::remove(folder.filePath("quota-unavailable")), "restore the quota fixture");
    chat.selectEffort("max");
    require(
        send(
            "first",
            "Draft a tiny moss exhibit.",
            "moss",
            {QUrl::fromLocalFile(textPath),
             selectedImage,
             selectedSecondImage,
             QVariantMap{{"cardFaceSvg", face}}}
        ),
        "admit a chat with explicit attachments"
    );
    require(
        !send("overlap") && waitFor([&] { return chat.status() == "Receiving the response…"; })
            && chat.busy() && passed.isEmpty() && waitFor([&] { return chat.elapsedSeconds() >= 1; }),
        "show streaming progress without accepting a partial or overlapping result"
    );
    chat.selectModel("deck-text-v1");
    require(
        chat.effort() == "medium" && chat.efforts() == QStringList{"medium", "high"} && chat.busy(),
        "changing the model keeps the admitted turn active"
    );
    chat.selectEffort("high");
    QFile sentAttachment(folder.filePath("actual-attachment-input"));
    require(sentAttachment.open(QIODevice::ReadOnly), "read the exact fixture attachment input");
    const auto attachmentInput = QString::fromLatin1(sentAttachment.readAll());
    sentAttachment.close();
    QImage replacement(5, 7, QImage::Format_RGB32);
    replacement.fill(QColor("#DF4029"));
    require(!attachmentInput.isEmpty() && replacement.save(imagePath)
                && chat.artworkReference("first", selectedImage).isEmpty(),
            "overwrite the selected path after planning input is admitted");
    write(folder.filePath("release-first"), "ready");
    require(
        waitFor([&] { return !chat.busy(); }) && passed == QStringList{"first"}
            && chat.error().isEmpty() && chat.elapsedSeconds() == 0,
        "finish the first turn exactly once"
    );
    QFile secondInput(folder.filePath("second-attachment-input"));
    require(secondInput.open(QIODevice::ReadOnly), "read the second exact image sent to the planner");
    require(completedAttachment == attachmentInput && rejectedOtherAttachmentIdentities
                && secondCompletedAttachment == QString::fromUtf8(secondInput.readAll())
                && chat.artworkReference("first", selectedSecondImage).isEmpty()
                && chat.artworkReference("first", selectedImage).isEmpty(),
            "only the matching completion exposes the exact raster sent before replacement");
    require(firstUsage.value("totalTokens") == 200 && firstUsage.value("contextTokens") == 120
                && firstUsage.value("cachedInputTokens") == 25
                && firstUsage.value("contextWindow") == 1000 && firstUsage.value("quotaRemaining") == 37
                && firstUsage.value("windowDurationMins") == 10080 && chat.completedUsage().isEmpty(),
            "the exact completed turn reports its usage and the limiting quota window");
    chat.selectModel("gpt-6.2-sol");
    require(
        chat.effort() == "max" && chat.canResetEffort(),
        "restore the independently selected Max effort"
    );
    chat.resetEffort();
    require(
        chat.effort() == "high" && !chat.canResetEffort(),
        "restore only the active model's default effort"
    );
    chat.selectModel("deck-text-v1");
    require(chat.effort() == "high" && chat.canResetEffort(), "keep the second model's override");
    chat.selectEffort("low");
    require(chat.effort() == "high", "reject an effort unavailable for the selected model");
    require(
        !send(
            "untrusted-url",
            "Try an attachment.",
            "moss",
            {QUrl("https://example.invalid/fixture.png")}
        ),
        "reject remote attachment locations before starting a request"
    );
    require(
        send("wrong-modality", "Try an attachment.", "moss", {QUrl::fromLocalFile(imagePath)})
            && waitFor([&] { return !chat.busy(); }) && failures == QStringList{"wrong-modality"},
        "respect catalog input modalities"
    );

    require(
        send("cancel-known") && waitFor([&] { return chat.status() == "Receiving the response…"; }),
        "start an interruptible turn"
    );
    chat.cancel();
    require(
        waitFor([&] { return !chat.busy(); }) && failures.last() == "cancel-known"
            && QFileInfo::exists(folder.filePath("interrupt")) && passed.size() == 1,
        "interrupt the exact turn and discard its racing completion"
    );
    require(send("cancel-early"), "admit a turn before App Server startup");
    chat.cancel();
    require(!chat.busy() && failures.last() == "cancel-early", "cancel before a turn ID exists");

    require(
        send("stale-project")
            && waitFor([&] { return chat.status() == "Receiving the response…"; }),
        "start a turn in the previous project"
    );
    chat.reset();
    require(
        !chat.busy() && failures.last() == "stale-project" && chat.error().isEmpty(),
        "reset a project session and dismiss its outstanding request"
    );
    require(
        send("fresh-project", "Draft a bell exhibit.", "bell") && waitFor([&] {
            return !chat.busy();
        }) && passed == QStringList{"first", "fresh-project"},
        "use only the newly supplied project scope after reset"
    );
    for (const auto& id : {QString("invalid"), QString("disconnect"), QString("tool-call")}) {
        require(
            send(id) && waitFor([&] { return !chat.busy(); }) && failures.last() == id
                && !chat.error().isEmpty() && passed.size() == 2,
            "validate terminal chat failure"
        );
    }
    write(folder.filePath("deny-profile"), "deny");
    require(
        send("bad-isolation") && waitFor([&] { return !chat.busy(); })
            && failures.last() == "bad-isolation" && message.contains("verify"),
        "reject an unverified thread before any inference"
    );
    QFile::remove(folder.filePath("deny-profile"));
    for (const auto& [marker, error] :
         {std::pair{"change-model", "different model"},
          std::pair{"change-effort", "different reasoning effort"},
          std::pair{"foreign-instruction", "external instruction files"}}) {
        const auto markerPath = folder.filePath(marker);
        write(markerPath, "active");
        require(
            send(marker) && waitFor([&] { return !chat.busy(); }) && failures.last() == marker
                && message.contains(error) && passed.size() == 2,
            "reject threads with unexpected models, efforts, or instruction sources before "
            "inference"
        );
        require(QFile::remove(markerPath), "remove App Server fixture override");
    }
    for (const auto& id :
         {QString("reroute"), QString("reroute-before-start"), QString("changed-effort")}) {
        require(
            send(id) && waitFor([&] { return !chat.busy(); }) && failures.last() == id
                && message.contains("different") && passed.size() == 2,
            "discard a turn after a model reroute or effort change"
        );
    }

    CodexChatController reopened(settingsPath);
    reopened.refreshModels();
    require(
        waitFor([&] { return !reopened.loadingModels(); }) && reopened.model() == "deck-text-v1"
            && reopened.effort() == "high",
        "restore model and effort from the isolated settings"
    );
    verifyNativeContinuity(folder, executable, textPath);
    return {
        {"cli_selection", true},
        {"paginated_catalog", true},
        {"model_picker", true},
        {"turn_elapsed_time", true},
        {"account_quota_without_turn", true},
        {"per_model_effort", true},
        {"verified_model_and_effort", true},
        {"native_continuity", true},
        {"native_recovery", true},
        {"native_attachment_isolation", true},
        {"scoped_stdio", true},
        {"card_face_raster", true},
        {"artwork_attachment_snapshot", true},
        {"cancel_and_reset", true},
        {"terminal_failures", true}
    };
}
