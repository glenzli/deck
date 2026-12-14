#include "card_chat_workflow_smoke.hpp"
#include "card_kit_controller.hpp"
#include "codex_artwork_controller.hpp"
#include "codex_chat_controller.hpp"
#include "codex_chat_input.hpp"
#include "codex_cli_settings.hpp"
#include "deck_document_controller.hpp"
#include "desktop_backend.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QInputMethodEvent>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QQmlEngine>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSettings>
#include <QStringList>
#include <QSvgRenderer>
#include <QTimer>
#include <cmath>
#include <functional>
#include <stdexcept>

namespace {
// Swap only the transport. The packaged workspace owns selection, persistence, history,
// artwork review and printing exactly as it does for a real connection.
class ChatTransport final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool loadingModels READ loadingModels CONSTANT)
    Q_PROPERTY(QString error READ error CONSTANT)
  public:
    bool busy() const {
        return busy_;
    }
    bool loadingModels() const {
        return false;
    }
    QString error() const {
        return {};
    }

    QString requestId;
    QString prompt;
    QVariantMap context;
    QVariantMap schema;
    QString developerInstructions;
    QVariantList attachments;
    int resets = 0;

    Q_INVOKABLE bool send(
        const QString& id,
        const QString& text,
        const QVariantMap& input,
        const QVariantMap& output,
        const QString& instructions,
        const QVariantList& files
    ) {
        requestId = id;
        prompt = text;
        context = input;
        schema = output;
        developerInstructions = instructions;
        attachments = files;
        captureArtworkReference(files);
        busy_ = true;
        emit busyChanged();
        return true;
    }
    Q_INVOKABLE void reset() {
        ++resets;
        artworkSource_.clear();
        artworkData_.clear();
        busy_ = false;
        emit busyChanged();
    }
    Q_INVOKABLE QString artworkReference(const QString& id, const QUrl& selected) const {
        return completing_ && id == requestId && selected == artworkSource_ ? artworkData_
                                                                            : QString{};
    }
    void complete(
        const QJsonArray& actions,
        const QString& reply = {},
        const QString& id = {},
        bool pumpEvents = true
    ) {
        const auto actual = id.isEmpty() ? requestId : id;
        completeEnvelope(
            {{"request_id", actual},
             {"action",
              actions.isEmpty() ? QString("answer")
                                : actions.first().toObject().value("type").toString()},
             {"actions_json",
              QString::fromUtf8(QJsonDocument(actions).toJson(QJsonDocument::Compact))},
             {"reply", reply}},
            actual,
            pumpEvents
        );
    }
    void
    completeEnvelope(const QJsonObject& response, const QString& id = {}, bool pumpEvents = true) {
        busy_ = false;
        emit busyChanged();
        completing_ = true;
        emit completed(id.isEmpty() ? requestId : id, response.toVariantMap());
        completing_ = false;
        if (pumpEvents)
            QCoreApplication::processEvents();
    }
  signals:
    void busyChanged();
    void completed(const QString& requestId, const QVariantMap& result);
    void failed(const QString& requestId, const QString& message);

  private:
    void captureArtworkReference(const QVariantList& files) {
        artworkSource_.clear();
        artworkData_.clear();
        const auto selected = deck_codex::chatAttachments(files);
        const auto prepared = deck_codex::readChatAttachments(selected, true);
        for (qsizetype index = 0; index < prepared.items.size(); ++index) {
            const auto image = prepared.items.at(index).toObject();
            if (selected.at(index).url.isEmpty() || image.value("type") != "image")
                continue;
            if (!artworkSource_.isEmpty()) {
                artworkSource_.clear();
                artworkData_.clear();
                return;
            }
            artworkSource_ = selected.at(index).url;
            artworkData_ = image.value("url").toString();
        }
    }

    bool busy_ = false;
    bool completing_ = false;
    QUrl artworkSource_;
    QString artworkData_;
};

void require(bool value, const char* message) {
    if (!value)
        throw std::runtime_error(message);
}
QVariant evaluate(QObject& owner, const QString& script) {
    QQmlExpression expression(QQmlEngine::contextForObject(&owner), &owner, script);
    const auto result = expression.evaluate();
    if (expression.hasError())
        throw std::runtime_error(expression.error().toString().toStdString());
    QCoreApplication::processEvents();
    return result;
}
bool waitUntil(const std::function<bool()>& ready) {
    QElapsedTimer elapsed;
    elapsed.start();
    while (!ready() && elapsed.elapsed() < 6000) {
        QEventLoop loop;
        QTimer::singleShot(20, &loop, &QEventLoop::quit);
        loop.exec();
    }
    return ready();
}
QQuickItem* visualChild(QQuickItem& owner, const QString& name) {
    for (auto* child : owner.childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto* found = visualChild(*child, name))
            return found;
    }
    return nullptr;
}
QQuickItem& control(QQuickItem& owner, const QString& name) {
    if (auto* child = visualChild(owner, name))
        return *child;
    throw std::runtime_error(QString("Missing chat workflow control %1").arg(name).toStdString());
}
QRectF bounds(const QQuickItem& item) {
    return item.mapRectToScene(QRectF(QPointF(), item.size()));
}
QString describe(const QQuickItem* item) {
    if (!item)
        return "missing";
    const auto area = bounds(*item);
    return QString("%1 at (%2, %3) %4 × %5 (visible %6, enabled %7)")
        .arg(item->objectName())
        .arg(area.x())
        .arg(area.y())
        .arg(area.width())
        .arg(area.height())
        .arg(item->isVisible())
        .arg(item->isEnabled());
}
void click(
    QQuickWindow& window,
    QQuickItem& item,
    QEvent::Type pressType = QEvent::MouseButtonPress
) {
    const auto area = bounds(item);
    const auto position = area.center();
    if (!item.isVisible() || !item.isEnabled() || !area.isValid()
        || !QRectF(QPointF(), QSizeF(window.size())).contains(position)) {
        throw std::runtime_error(QString("Unreachable chat control %1 in %2 × %3 window")
                                     .arg(describe(&item))
                                     .arg(window.width())
                                     .arg(window.height())
                                     .toStdString());
    }
    const auto screen = window.mapToGlobal(position.toPoint());
    QMouseEvent press(
        QEvent::MouseButtonPress,
        position,
        screen,
        Qt::LeftButton,
        Qt::LeftButton,
        Qt::NoModifier
    );
    QCoreApplication::sendEvent(&window, &press);
    if (pressType == QEvent::MouseButtonDblClick) {
        // Qt Quick needs the second press to establish its pointer grab before double-click.
        QMouseEvent doublePress(
            pressType,
            position,
            screen,
            Qt::LeftButton,
            Qt::LeftButton,
            Qt::NoModifier
        );
        QCoreApplication::sendEvent(&window, &doublePress);
    }
    QMouseEvent release(
        QEvent::MouseButtonRelease,
        position,
        screen,
        Qt::LeftButton,
        Qt::NoButton,
        Qt::NoModifier
    );
    QCoreApplication::sendEvent(&window, &release);
}
void key(
    QQuickWindow& window,
    Qt::Key code,
    const QString& text = {},
    Qt::KeyboardModifiers modifiers = Qt::NoModifier
) {
    QKeyEvent press(QEvent::KeyPress, code, modifiers, text);
    QCoreApplication::sendEvent(&window, &press);
    QKeyEvent release(QEvent::KeyRelease, code, modifiers);
    QCoreApplication::sendEvent(&window, &release);
}
QQuickItem* historyPreview(QQuickItem& history, const QString& requestId) {
    auto* content = history.property("contentItem").value<QQuickItem*>();
    if (!content)
        return nullptr;
    for (auto* row : content->childItems()) {
        auto* button = visualChild(*row, "deckCodexChatHistoryPrintPreview");
        if (!button || !button->isVisible() || !button->isEnabled()
            || !bounds(history).contains(bounds(*button)))
            continue;
        const auto value = button->property("reply");
        const auto reply = value.canConvert<QJSValue>()
                               ? value.value<QJSValue>().toVariant().toMap()
                               : value.toMap();
        if (reply.value("role") == "assistant" && reply.value("requestId") == requestId)
            return button;
    }
    return nullptr;
}
void write(const QString& destination, const QByteArray& bytes) {
    QFile file(destination);
    require(
        file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(),
        "write isolated chat fixture"
    );
}
QVariantMap card(CardKitController& cards, const QString& id) {
    const auto values = cards.draft().value("composition").toMap().value("cards").toList();
    for (const auto& value : values) {
        if (value.toMap().value("id") == id)
            return value.toMap();
    }
    throw std::runtime_error("stable card ID missing from chat smoke");
}
QJsonObject lastMessage(QObject& actions) {
    return QJsonDocument::fromJson(
               evaluate(actions, "JSON.stringify(messages[messages.length - 1] || {})")
                   .toByteArray()
    )
        .object();
}
QVariantMap recentAction(const ChatTransport& transport, const QString& operation) {
    const auto history = transport.context.value("recent_actions").toList();
    for (auto it = history.crbegin(); it != history.crend(); ++it) {
        const auto entry = it->toMap();
        if (entry.value("operations").toList().contains(operation))
            return entry;
    }
    return {};
}
QJsonObject edit(
    const QJsonArray& ids,
    const QString& field,
    const QString& value,
    QJsonValue quantity = QJsonValue::Null
) {
    return {
        {"type", "edit_cards"},
        {"card_ids", ids},
        {"fields", QJsonArray{QJsonObject{{"field", field}, {"value", value}}}},
        {"template_fields", QJsonArray{}},
        {"quantity", quantity}
    };
}
QJsonObject action(const char* type) {
    return {{"type", type}};
}
QJsonObject block(const char* id, const char* color, int width) {
    return {
        {"id", id},
        {"field", "title"},
        {"x", 250},
        {"y", 250},
        {"width", width},
        {"height", 1500},
        {"text_scale_percent", 100},
        {"text_align", "left"},
        {"text_vertical_align", "top"},
        {"bold", false},
        {"italic", false},
        {"text_color", color},
        {"image_fit", "contain"}
    };
}
QJsonObject layout(const char* background, const char* color, const QJsonObject& entry) {
    return {
        {"mode", "blocks"},
        {"background_color", background},
        {"text_color", color},
        {"blocks", QJsonArray{entry}}
    };
}
QVariantMap onlyBlock(const QVariantMap& layoutValue) {
    return layoutValue.value("blocks").toList().value(0).toMap();
}
QJsonObject createCard(const QString& title, const QString& rules = {}) {
    QJsonArray fields{QJsonObject{{"field", "title"}, {"value", title}}};
    if (!rules.isEmpty())
        fields.append(QJsonObject{{"field", "rules"}, {"value", rules}});
    return {
        {"layout_mode", "text"},
        {"quantity", 1},
        {"template_fields", QJsonArray{}},
        {"fields", fields}
    };
}

void verifyInspectorChat(
    QQuickWindow& window,
    QQuickItem& workspace,
    QQuickItem& panel,
    CodexChatController& catalog,
    QObject& actions,
    ChatTransport& transport
) {
    auto& inspector = control(workspace, "deckInspector");
    auto& tabs = control(inspector, "deckInspectorTabs");
    auto& contentTab = control(tabs, "deckContentTab");
    auto& layoutTab = control(tabs, "deckLayoutTab");
    auto& codexTab = control(tabs, "deckCodexChatOpen");
    auto& fields = control(inspector, "deckInspectorScroll");
    auto& canvas = control(workspace, "deckCardCanvas");
    auto& face = control(canvas, "cardKitPreviewImage");
    auto& prompt = control(panel, "deckCodexChatPrompt");
    auto& history = control(panel, "deckCodexChatMessages");
    auto& composer = control(panel, "deckCodexChatComposer");
    auto& scope = control(panel, "deckCodexChatScope");
    auto& model = control(composer, "deckCodexChatModel");
    auto& send = control(composer, "deckCodexChatSend");
    const auto originalSize = window.size();
    const auto resizeBack = qScopeGuard([&] { window.resize(originalSize); });
    const auto selectedTab = [&](int index) {
        return tabs.property("count").toInt() == 3 && tabs.property("currentIndex").toInt() == index
               && contentTab.property("checked").toBool() == (index == 0)
               && layoutTab.property("checked").toBool() == (index == 1)
               && codexTab.property("checked").toBool() == (index == 2)
               && panel.isVisible() == (index == 2) && fields.isVisible() == (index != 2);
    };
    const auto paintedFace = [&] {
        return QSizeF(
            face.property("paintedWidth").toDouble(),
            face.property("paintedHeight").toDouble()
        );
    };
    const auto faceReady = [&] {
        return face.property("previewReady").toBool() && !paintedFace().isEmpty()
               && face.property("retainedSource") == face.property("candidateSource");
    };
    for (const auto size : {QSize(1280, 840), QSize(980, 680)}) {
        window.resize(size);
        const QRectF windowArea{QPointF(), QSizeF(size)};
        require(
            waitUntil([&] {
                return window.size() == size && workspace.width() == size.width()
                       && qAbs(bounds(inspector).right() - bounds(workspace).right()) < 1.0
                       && bounds(layoutTab).isValid() && windowArea.contains(bounds(layoutTab))
                       && faceReady();
            }),
            "the Deck window settles its inspector and paints the accepted face at the requested "
            "size"
        );
        require(selectedTab(0), "Content is selected in the three-tab inspector");
        const auto cardArea = bounds(canvas);
        const auto inspectorArea = bounds(inspector);
        const auto cardSize = paintedFace();
        const auto still = [&] {
            return faceReady() && bounds(canvas) == cardArea && bounds(inspector) == inspectorArea
                   && qAbs(paintedFace().width() - cardSize.width()) <= 0.5
                   && qAbs(paintedFace().height() - cardSize.height()) <= 0.5;
        };
        click(window, layoutTab);
        require(
            waitUntil([&] { return selectedTab(1) && still(); }),
            "Layout keeps the card size and canvas fixed"
        );
        click(window, codexTab);
        require(
            waitUntil([&] {
                return selectedTab(2) && still() && prompt.hasActiveFocus() && history.isVisible()
                       && inspectorArea.contains(bounds(panel)) && !fields.isEnabled();
            }),
            "the Codex tab opens the live right inspector history and focuses the prompt without "
            "moving the card"
        );
        click(window, contentTab);
        require(
            waitUntil([&] { return selectedTab(0) && still(); }),
            "Content returns without changing card geometry"
        );
    }

    click(window, layoutTab);
    click(window, codexTab);
    require(
        waitUntil([&] { return selectedTab(2) && !catalog.loadingModels() && model.isEnabled(); }),
        "discover the local fixture model through the real Codex picker"
    );
    catalog.selectModel("gpt-6.2-sol");
    catalog.selectEffort("max");

    auto& cards = control(workspace, "cardKitCardList");
    click(window, control(cards, "cardKitRow-b"));
    require(
        waitUntil([&] {
            return workspace.property("selectedCardId") == "b" && selectedTab(2) && faceReady();
        }),
        "clicking a different card repaints the face and leaves Codex selected"
    );
    click(window, control(cards, "cardKitRow-a"));
    click(window, control(control(cards, "cardKitRow-b"), "deckCodexChatSelectCard"));
    click(window, control(control(cards, "cardKitRow-c"), "deckCodexChatSelectCard"));
    evaluate(workspace, "focusCodexChat()");
    const auto question = QStringLiteral("How many cards did I select?");
    key(window, Qt::Key_H, question);
    require(
        prompt.property("text") == question && scope.property("currentValue") == "selected",
        "keyboard input reaches the scoped Codex composer"
    );
    key(window, Qt::Key_Escape);
    require(
        waitUntil([&] { return selectedTab(1); }),
        "Escape returns to the Layout tab that preceded Codex"
    );
    click(window, codexTab);
    require(
        waitUntil([&] {
            return selectedTab(2) && prompt.hasActiveFocus() && prompt.property("text") == question
                   && control(control(cards, "cardKitRow-b"), "deckCodexChatSelectCard")
                          .property("checked")
                          .toBool()
                   && control(control(cards, "cardKitRow-c"), "deckCodexChatSelectCard")
                          .property("checked")
                          .toBool();
        }),
        "reopening Codex restores the unsent prompt and its selected cards"
    );
    window.grabWindow();
    const auto composerArea = bounds(composer);
    const auto scopeArea = bounds(scope);
    const auto modelArea = bounds(model);
    const auto sendArea = bounds(send);
    const auto& modelName = control(model, "deckCodexChatModelLabel");
    const auto& effortName = control(model, "deckCodexChatEffortLabel");
    require(
        window.size() == QSize(980, 680) && history.height() > 0
            && bounds(history).bottom() <= scopeArea.top()
            && scopeArea.bottom() <= composerArea.top() && bounds(panel).contains(scopeArea)
            && bounds(panel).contains(composerArea) && model.property("text") == "GPT-6.2 Sol Max"
            && model.isEnabled() && send.isEnabled() && composerArea.contains(modelArea)
            && composerArea.contains(sendArea) && scopeArea.isValid() && modelArea.isValid()
            && sendArea.isValid() && !modelArea.intersects(sendArea)
            && modelArea.contains(bounds(modelName)) && modelArea.contains(bounds(effortName))
            && !bounds(modelName).intersects(bounds(effortName))
            && !modelName.property("truncated").toBool()
            && !effortName.property("truncated").toBool(),
        "at 980 × 680 the scope, enabled Sol Max picker and Send fit below the history without "
        "overlap"
    );

    evaluate(prompt, "cursorPosition = length");
    QInputMethodEvent preedit(QStringLiteral("灯"), {});
    QCoreApplication::sendEvent(&prompt, &preedit);
    require(prompt.property("inputMethodComposing").toBool(), "compose text in the live prompt");
    key(window, Qt::Key_Return, "\r");
    require(!transport.busy(), "Return during IME composition leaves chat unsent");
    QInputMethodEvent endPreedit;
    QCoreApplication::sendEvent(&prompt, &endPreedit);
    prompt.setProperty("text", question);
    evaluate(prompt, "cursorPosition = length");
    key(window, Qt::Key_Return, "\r", Qt::ShiftModifier);
    require(
        prompt.property("text").toString() == question + '\n' && !transport.busy(),
        "Shift+Return inserts a line break with the default send preference"
    );
    prompt.setProperty("text", question);
    key(window, Qt::Key_Return, "\r");
    require(
        transport.busy() && transport.prompt == question && prompt.property("text") == "",
        "plain Return sends by default"
    );
    const auto firstRequest = transport.requestId;
    prompt.setProperty("text", QStringLiteral("An unfinished follow-up"));
    evaluate(prompt, "cursorPosition = length");
    key(window, Qt::Key_Return, "\r");
    require(
        transport.requestId == firstRequest && prompt.property("text") == "An unfinished follow-up",
        "Return during a busy turn preserves the unsent follow-up"
    );
    transport.complete({}, "You selected two cards.");

    evaluate(window, "chatSettings.chatReturnSends = false");
    prompt.setProperty("text", question);
    evaluate(prompt, "cursorPosition = length");
    key(window, Qt::Key_Return, "\r");
    require(
        prompt.property("text").toString() == question + '\n' && !transport.busy(),
        "plain Return inserts a line break with the send preference disabled"
    );
    prompt.setProperty("text", question);
    key(window, Qt::Key_Return, "\r", Qt::ControlModifier);
    require(transport.busy() && transport.prompt == question, "modified Return still sends");
    transport.complete({}, "You selected two cards.");
    evaluate(window, "chatSettings.chatReturnSends = true");
    evaluate(actions, "clear()");
    prompt.setProperty("text", question);
    click(window, send);
    require(
        transport.busy() && transport.prompt == question
            && prompt.property("text").toString().isEmpty(),
        "the visible Send button delivers the scoped question and clears the composer"
    );
}

void verifyTemplate(
    QQuickWindow& window,
    QQuickItem& workbench,
    QObject& actions,
    ChatTransport& transport,
    CardKitController& cards,
    DesktopBackend& backend,
    DeckDocumentController& documents,
    const QDir& directory
) {
    write(
        directory.filePath("chat-frame.svg"),
        R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="63mm" height="88mm" viewBox="0 0 630 880">
<rect width="630" height="880" fill="#E0BA86"/>
<image id="artwork" x="35" y="35" width="560" height="610" preserveAspectRatio="xMidYMid meet"/>
<text id="name" x="35" y="720" font-size="40" fill="#202020">Sample</text>
</svg>)svg"
    );
    QImage art(64, 64, QImage::Format_RGB32);
    art.fill(QColor("#305578"));
    require(art.save(directory.filePath("artifact.png")), "isolated synthetic template artwork");
    const auto manifest = directory.filePath("cards.json");
    write(
        manifest,
        R"json({"schema":"deck.template-project/1","name":"Pocket field notes","template":"chat-frame.svg",
"palettes":{"Dune":{"#E0BA86":"#EACC99"}},"cards":[{"id":"a","artwork":"artifact.png","palette":"Dune","fields":{"name":"Marsh lamp"}},
{"id":"b","artwork":"artifact.png","palette":"Dune","fields":{"name":"Reed owl"}}]})json"
    );
    require(
        documents.importTemplate(
            QUrl::fromLocalFile(manifest),
            QUrl::fromLocalFile(directory.absolutePath()),
            "Chat SVG proof"
        ) && waitUntil([&] { return !documents.importingTemplate(); })
            && documents.error().isEmpty(),
        "import the real editable SVG template"
    );
    evaluate(workbench, "revealCard('a'); showCardContent()");
    require(
        waitUntil([&] {
            return evaluate(workbench, "!!(previewSnapshot.template || {}).colors").toBool();
        }),
        "current template preview exposes the exact SVG color slots"
    );
    const auto baseline = cards.draft();
    const auto artwork = card(cards, "a").value("artwork");
    require(!artwork.toMap().isEmpty(), "template fixture carries a material pin");
    require(
        evaluate(
            actions,
            "submit('Rename the lamp and recolor only its frame.', 'current', [], [])"
        )
            .toBool(),
        "send SVG edit"
    );
    const auto templateScope = transport.context.value("template").toMap();
    require(
        templateScope.value("source_colors").toList().contains("#E0BA86")
            && templateScope.value("active_palettes").toMap().value("Dune").toMap().value("#E0BA86")
                   == "#EACC99"
            && transport.context.value("cards")
                       .toList()
                       .value(0)
                       .toMap()
                       .value("template_fields")
                       .toMap()
                       .value("name")
                   == "Marsh lamp"
            && !QJsonDocument::fromVariant(transport.context).toJson().contains("revision_id"),
        "context includes bound fields and active palette colors without pins"
    );
    const auto boundTitle = [](const char* slot, const char* title) {
        return QJsonObject{
            {"type", "edit_cards"},
            {"card_ids", QJsonArray{"a"}},
            {"fields", QJsonArray{}},
            {"template_fields", QJsonArray{QJsonObject{{"slot", slot}, {"value", title}}}},
            {"quantity", 4}
        };
    };
    transport.complete(
        QJsonArray{boundTitle("name", "Night lamp"), boundTitle("unknown-slot", "No")}
    );
    require(
        cards.draft() == baseline && lastMessage(actions).value("role") == "error",
        "invalid SVG slot rejects the entire plan"
    );
    require(
        evaluate(actions, "submit('Rename and recolor the lamp.', 'current', [], [])").toBool(),
        "retry with exact bound slot"
    );
    transport.complete(
        QJsonArray{
            boundTitle("name", "Night lamp"),
            QJsonObject{
                {"type", "set_palette"},
                {"card_ids", QJsonArray{"a"}},
                {"name", "Night garden"},
                {"colors", QJsonArray{QJsonObject{{"source", "#E0BA86"}, {"color", "#7A93B8"}}}}
            }
        }
    );
    require(
        card(cards, "a").value("template_fields").toMap().value("name") == "Night lamp"
            && card(cards, "a").value("artwork") == artwork
            && card(cards, "a").value("quantity") == 4
            && card(cards, "a").value("palette") == "Night garden"
            && card(cards, "b").value("palette") == "Dune",
        "SVG field, quantity and scoped palette save together without replacing a material or "
        "shared palette"
    );
    require(
        evaluate(actions, "submit('Undo that change.', 'current', [], [])").toBool(),
        "send undo after SVG edit"
    );
    transport.complete(QJsonArray{action("undo")});
    require(
        cards.draft() == baseline,
        "one scoped undo restores the original SVG draft and palette map"
    );

    const auto artworkPlan = [](const QString& cardId, const QString& prompt, const QString& ref) {
        return QJsonObject{
            {"type", "generate_artwork"},
            {"card_id", cardId},
            {"prompt", prompt},
            {"reference", ref}
        };
    };
    const auto brief = QStringLiteral("An original hand-painted marsh lamp at dusk.");
    auto* codex = window.property("codexArtwork").value<CodexArtworkController*>();
    auto* artworkDialog = window.findChild<QObject*>("deckCodexArtworkDialog");
    require(
        codex && artworkDialog && !artworkDialog->property("visible").toBool(),
        "the workspace owns the native artwork controller and manual dialog"
    );
    const auto submitArtwork = [&] {
        require(
            evaluate(actions, "submit('Generate the lamp illustration.', 'current', [], [])")
                .toBool(),
            "send scoped image request"
        );
    };
    require(
        evaluate(actions, "submit('Write an image prompt only.', 'current', [], [])").toBool()
            && transport.developerInstructions.contains("requests only to write an image prompt")
            && transport.context.value("cards").toList().value(0).toMap().value("has_artwork")
                   == true,
        "planning instructions distinguish prompt writing from image generation and expose the "
        "scoped original availability"
    );
    transport.complete({}, brief);
    require(
        cards.draft() == baseline && lastMessage(actions).value("text") == brief
            && codex->chatRequestId().isEmpty() && !artworkDialog->property("visible").toBool(),
        "writing a prompt only produces a chat answer"
    );

    submitArtwork();
    transport.complete(QJsonArray{artworkPlan("b", brief, "none")});
    require(
        codex->chatRequestId().isEmpty() && lastMessage(actions).value("role") == "error",
        "artwork planning rejects an out-of-scope card"
    );
    submitArtwork();
    transport.complete(QJsonArray{artworkPlan("a", brief, "attachment")});
    require(
        codex->chatRequestId().isEmpty() && lastMessage(actions).value("role") == "error",
        "artwork planning requires a selected image for an attached reference"
    );
    submitArtwork();
    transport.complete(QJsonArray{artworkPlan("a", brief, "none"), boundTitle("name", "Not yet")});
    require(
        codex->chatRequestId().isEmpty() && cards.draft() == baseline
            && lastMessage(actions).value("role") == "error",
        "artwork generation and draft mutations cannot run in one model plan"
    );
    const auto files =
        QJsonDocument(
            QJsonArray{
                QUrl::fromLocalFile(directory.filePath("artifact.png")).toString(QUrl::FullyEncoded)
            }
        )
            .toJson(QJsonDocument::Compact);
    require(
        evaluate(
            actions,
            QStringLiteral("submit('Discuss this image.', 'current', [], %1)")
                .arg(QString::fromUtf8(files))
        )
                .toBool()
            && transport.context.value("attached_artwork_images").toInt() == 1
            && !QJsonDocument::fromVariant(transport.context).toJson().contains("artifact.png"),
        "the structured planner context exposes image availability without attachment paths"
    );
    transport.complete({}, "It has a flat blue field.");

#if defined(Q_OS_UNIX)
    const auto fixture = directory.absoluteFilePath("../template-workflow/codex-fixture");
    require(
        QFileInfo(fixture).isExecutable() && codex->setExecutable(QUrl::fromLocalFile(fixture)),
        "use the native artwork App Server fixture for the inspector"
    );
    const auto restoreExecutable = qScopeGuard([&] { codex->setExecutable({}); });
    const auto accepted = cards.source();
    const auto materials = backend.artifacts();
    evaluate(workbench, "focusCodexChat()");
    auto& panel = control(workbench, "deckCodexChatPanel");
    auto& history = control(panel, "deckCodexChatMessages");
    const auto waitArtworkControl = [&](const QString& name, bool enabled = false) {
        QQuickItem* item = nullptr;
        if (!waitUntil([&] {
                auto* row = evaluate(history, "itemAtIndex(count - 1)").value<QQuickItem*>();
                item = row ? visualChild(*row, name) : nullptr;
                return item && item->isVisible() && bounds(history).contains(bounds(*item))
                       && (!enabled || item->isEnabled());
            })) {
            throw std::runtime_error(QString("Artwork control %1 is unreachable: %2")
                                         .arg(name, describe(item))
                                         .toStdString());
        }
        return item;
    };
    submitArtwork();
    evaluate(panel, "scope = 'all'");
    transport.complete(QJsonArray{artworkPlan("a", brief, "none")});
    require(
        codex->chatRequestId().isEmpty() && lastMessage(actions).value("role") == "error",
        "a scope change while Codex plans prevents an artwork launch"
    );
    evaluate(panel, "scope = 'current'");

    submitArtwork();
    transport.complete(QJsonArray{artworkPlan("a", "wait for cancel", "none")});
    require(
        waitUntil([&] { return codex->status().contains("generating", Qt::CaseInsensitive); }),
        "the real artwork turn reaches generation inside the inspector"
    );
    click(window, *waitArtworkControl("deckCodexChatArtworkCancel", true));
    require(
        waitUntil([&] { return !codex->busy(); }) && !codex->ready() && cards.draft() == baseline
            && backend.artifacts() == materials,
        "the in-chat Cancel button leaves the card draft and material catalog intact"
    );

    submitArtwork();
    transport.complete(QJsonArray{artworkPlan("a", "return damaged image", "none")});
    require(
        waitUntil([&] { return !codex->busy() && !codex->error().isEmpty(); })
            && !waitArtworkControl("deckCodexChatArtworkStatus")
                    ->property("text")
                    .toString()
                    .isEmpty()
            && !codex->ready() && cards.draft() == baseline && backend.artifacts() == materials,
        "a failed image displays its error inside the inspector and leaves the project intact"
    );

    const auto expectCandidate = [&] {
        require(
            waitUntil([&] { return codex->ready() && !codex->busy(); })
                && codex->chatRequestId() == transport.requestId && cards.draft() == baseline
                && cards.source() == accepted && backend.artifacts() == materials
                && !artworkDialog->property("visible").toBool()
                && QSvgRenderer(codex->cardSource().toLocalFile()).isValid(),
            "chat generates an in-frame candidate while leaving the modal, draft, version and "
            "material catalog untouched"
        );
    };
    submitArtwork();
    transport.complete(QJsonArray{artworkPlan("a", brief, "none")});
    expectCandidate();
    auto& thumbnail = *waitArtworkControl("deckCodexChatArtworkPreview");
    waitArtworkControl("deckCodexChatArtworkApply", true);
    const auto thumbnailWidth = thumbnail.width();
    const auto scrollPosition = history.property("contentY").toReal();
    auto* largePreview = workbench.findChild<QObject*>("cardKitLargePreview");
    require(largePreview, "the workbench owns the shared large preview dialog");
    const auto expectLargeImage = [&](const char* entry) {
        require(waitUntil([&] { return largePreview->property("opened").toBool(); }), entry);
        auto* modalContent = largePreview->property("contentItem").value<QQuickItem*>();
        require(modalContent, "the large preview has a content item");
        QQuickItem* image = nullptr;
        require(
            waitUntil([&] {
                image = visualChild(*modalContent, "cardKitLargeImage");
                return image && image->isVisible() && image->property("status").toInt() == 1;
            }),
            "the open preview decodes and displays the candidate image"
        );
        require(
            image->property("source").toUrl() == codex->imageSource()
                && largePreview->property("width").toReal() > thumbnailWidth,
            "the modal enlarges the exact uncropped candidate"
        );
        require(
            cards.draft() == baseline && cards.source() == accepted
                && backend.artifacts() == materials,
            "previewing the artwork preserves the draft, accepted version and material catalog"
        );
        return modalContent;
    };
    click(window, *waitArtworkControl("deckCodexChatArtworkEnlarge", true));
    expectLargeImage("the enlargement button opens the artwork preview");
    require(
        window.grabWindow().save(directory.filePath("chat-artwork-large-preview.png")),
        "capture the native large artwork preview"
    );
    key(window, Qt::Key_Escape);
    require(
        waitUntil([&] { return !largePreview->property("visible").toBool(); })
            && panel.property("open").toBool()
            && std::abs(history.property("contentY").toReal() - scrollPosition) < 1.0
            && codex->ready(),
        "Escape returns to the same chat position and leaves the candidate ready"
    );
    auto& doubleClickTarget = *waitArtworkControl("deckCodexChatArtworkPreview");
    click(window, doubleClickTarget);
    click(window, doubleClickTarget, QEvent::MouseButtonDblClick);
    auto* modalContent =
        expectLargeImage("double-clicking the candidate opens the artwork preview");
    click(window, control(*modalContent, "cardKitPreviewClose"));
    require(
        waitUntil([&] { return !largePreview->property("visible").toBool(); }) && codex->ready(),
        "the enlargement button and the dialog's close action preserve the candidate"
    );
    require(
        evaluate(workbench, "setTemplateText('name', 'Temporary change'); flush()").toBool()
            && cards.draft() != baseline && evaluate(workbench, "restoreDraft(false)").toBool()
            && cards.draft() == baseline
            && !waitArtworkControl("deckCodexChatArtworkApply")->isEnabled(),
        "editing and restoring the exact digest still invalidates an earlier artwork candidate"
    );
    click(window, *waitArtworkControl("deckCodexChatArtworkDiscard", true));
    require(
        !codex->ready() && cards.draft() == baseline && backend.artifacts() == materials,
        "Keep current discards even a stale candidate without updating the project"
    );

    QFile originalReference(directory.absoluteFilePath("../template-workflow/art-c.png"));
    require(
        originalReference.open(QIODevice::ReadOnly),
        "read the isolated original image fixture"
    );
    const auto referenceFile = directory.filePath("selected-reference.png");
    write(referenceFile, originalReference.readAll());
    const auto reference = QUrl::fromLocalFile(referenceFile).toString(QUrl::FullyEncoded);
    const auto attached = QJsonDocument(QJsonArray{reference}).toJson(QJsonDocument::Compact);
    require(
        evaluate(
            actions,
            QStringLiteral(
                "submit('Use the attached image as an illustration reference.', "
                "'current', [], %1)"
            )
                .arg(QString::fromUtf8(attached))
        )
                .toBool()
            && transport.context.value("attached_artwork_images").toInt() == 1,
        "capture the selected attachment for an explicit artwork generation request"
    );
    QImage replacement(28, 28, QImage::Format_RGB32);
    replacement.fill(QColor("#DF4029"));
    require(replacement.save(referenceFile), "replace the file after Codex receives its snapshot");
    transport.complete(QJsonArray{artworkPlan("a", "chat use attachment", "attachment")});
    expectCandidate();
    evaluate(workbench, "revealCard('b')");
    const auto untouched = card(cards, "b");
    click(window, *waitArtworkControl("deckCodexChatArtworkApply", true));
    require(
        card(cards, "a").value("artwork") != artwork && card(cards, "b") == untouched
            && cards.source() == accepted && backend.artifacts().size() == materials.size() + 1,
        "explicit Use artwork updates only the captured card even while a different card is shown"
    );
    click(window, control(*window.contentItem(), "deckUndoDraft"));
    require(
        cards.draft() == baseline && cards.source() == accepted
            && backend.artifacts().size() == materials.size() + 1,
        "the usual Undo restores the previous artwork pin and keeps the imported material"
    );
#endif
}
} // namespace

namespace card_chat_workflow_smoke {
QJsonObject verify(
    QObject& window,
    DesktopBackend& backend,
    CardKitController& cards,
    DeckDocumentController& documents,
    const QString& directory,
    const QString& codexFixtureExecutable
) {
    const QDir scratch(directory);
    require(QDir().mkpath(scratch.absolutePath()), "create isolated Card Chat smoke directory");
    auto* scene = qobject_cast<QQuickWindow*>(&window);
    auto* workbench = window.findChild<QQuickItem*>("cardKitWorkspace");
    auto* actions = window.findChild<QObject*>("deckCardChatActions");
    require(scene && workbench && actions, "real packaged chat actions are wired to the workspace");
    auto& panel = control(*workbench, "deckCodexChatPanel");
    auto& history = control(panel, "deckCodexChatMessages");
    auto& composer = control(panel, "deckCodexChatComposer");

    const auto settingsPath = scratch.filePath("catalog.conf");
    {
        QSettings settings(settingsPath, QSettings::IniFormat);
        require(
            QDir::isAbsolutePath(codexFixtureExecutable) && !codexFixtureExecutable.isEmpty()
                && deck_codex::setExecutable(settings, QUrl::fromLocalFile(codexFixtureExecutable))
                && settings.status() == QSettings::NoError,
            "point the inspector at the executable local model catalog fixture"
        );
    }
    CodexChatController catalog(settingsPath);
    ChatTransport transport;
    const auto originalController = window.property("codexChat");
    const auto originalTransport = actions->property("chat");
    const auto restoreControllers = qScopeGuard([&] {
        window.setProperty("codexChat", originalController);
        actions->setProperty("chat", originalTransport);
    });
    require(
        window.setProperty("codexChat", QVariant::fromValue(&catalog))
            && actions->setProperty("chat", QVariant::fromValue<QObject*>(&transport)),
        "install the offline model catalog and response transport"
    );
    require(
        documents.createProject(QUrl::fromLocalFile(directory), "Chat field notes"),
        "isolated chat project"
    );
    evaluate(*workbench, "openWorkspace('')");
    const QJsonObject starter{
        {"name", "Pocket museum"},
        {"brief", "Use short field notes."},
        {"layout", QJsonObject{{"mode", "text"}}},
        {"back", QJsonObject{{"mode", "solid"}, {"color", "#30352D"}}},
        {"cards",
         QJsonArray{
             QJsonObject{
                 {"id", "a"},
                 {"title", "Reference title outside scope"},
                 {"layout", layout("#113355", "#F7CAAA", block("title-a", "#827766", 8500))}
             },
             QJsonObject{
                 {"id", "b"},
                 {"title", "Moth"},
                 {"flavor", "Hidden content sentinel"},
                 {"layout", layout("#305778", "#AACEFF", block("title-b", "#FFDDBB", 7000))}
             },
             QJsonObject{{"id", "c"}, {"title", "Owl"}}
         }}
    };
    require(
        cards.save(starter.toVariantMap()) && cards.review("a") && cards.accept(),
        "build a real accepted card version for comparison"
    );
    evaluate(*workbench, "revealCard('a'); showCardContent()");
    const auto base = cards.draft();
    const auto source = cards.source();
    verifyInspectorChat(*scene, *workbench, panel, catalog, *actions, transport);
    const auto projection =
        QJsonDocument::fromVariant(transport.context).toJson(QJsonDocument::Compact);
    const auto scopedCards = transport.context.value("cards").toList();
    require(
        scopedCards.size() == 2
            && scopedCards.value(0).toMap().value("fields").toMap().value("title") == "Moth"
            && transport.context.value("reference").toMap().value("id") == "a"
            && projection.contains("Use short field notes.")
            && !projection.contains("Reference title outside scope")
            && !projection.contains("Hidden content sentinel")
            && !projection.contains(backend.bundlePath().toUtf8())
            && !projection.contains("draft_digest"),
        "send only scoped editable facts and readonly reference settings"
    );
    const auto wireSchema = QJsonObject::fromVariantMap(transport.schema);
    const auto wireProperties = wireSchema.value("properties").toObject();
    require(
        wireSchema.value("additionalProperties") == false
            && wireProperties.keys() == QStringList{"action", "actions_json", "reply", "request_id"}
            && wireSchema.value("required").toArray().first() == "action"
            && wireProperties.value("actions_json").toObject() == QJsonObject{{"type", "string"}}
            && wireProperties.value("request_id").toObject().value("enum")
                   == QJsonArray{transport.requestId}
            && !QJsonDocument(wireSchema).toJson(QJsonDocument::Compact).contains("anyOf")
            && transport.developerInstructions.toUtf8().size() <= 16 * 1024,
        "transport receives a closed, shallow action-first reply with the exact request ID"
    );
    transport.complete({}, "You selected two cards.");
    require(
        lastMessage(*actions).value("text") == "You selected two cards." && cards.draft() == base,
        "plain chat leaves draft and history untouched"
    );

    const auto sendBatch = [&] {
        require(
            evaluate(
                *actions,
                "submit('Apply the reference layout to the selected cards.', 'selected', "
                "['b','c'], [])"
            )
                .toBool(),
            "send shared layout edit"
        );
    };
    const auto copy = QJsonObject{
        {"type", "copy_style"},
        {"style", "layout"},
        {"card_ids", QJsonArray{"b", "c"}}
    };
    sendBatch();
    transport.complete(QJsonArray{copy, edit(QJsonArray{"a"}, "title", "Outside target")});
    require(
        cards.draft() == base && lastMessage(*actions).value("role") == "error",
        "malformed batch cannot partially write selected cards"
    );
    sendBatch();
    transport.complete(QJsonArray{copy, edit(QJsonArray{"b"}, "flavor", "Overwrite hidden text")});
    require(
        cards.draft() == base && card(cards, "b").value("flavor") == "Hidden content sentinel",
        "hidden content survives a failed edit"
    );

    sendBatch();
    const auto generation = cards.reviewGeneration();
    require(
        evaluate(*workbench, "setCardField('title','Temporary title',true) && restoreDraft(false)")
                .toBool()
            && cards.draft() == base && cards.reviewGeneration() > generation,
        "manual edit and undo restore the exact digest with a new generation"
    );
    transport.complete(QJsonArray{copy});
    require(
        cards.draft() == base && lastMessage(*actions).value("role") == "error",
        "the pre-edit response cannot replay after the digest returns"
    );

    sendBatch();
    transport.complete(
        QJsonArray{copy, edit(QJsonArray{"b", "c"}, "title", "Specimen", 2)},
        "The edits are already saved."
    );
    const auto modified = cards.draft();
    const auto changedLayout = card(cards, "b").value("layout").toMap();
    require(
        card(cards, "a").value("title") == "Reference title outside scope"
            && card(cards, "b").value("quantity") == 2
            && card(cards, "c").value("title") == "Specimen"
            && onlyBlock(changedLayout).value("width") == 8500
            && onlyBlock(changedLayout).value("text_color") == "#FFDDBB"
            && changedLayout.value("background_color") == "#305778" && cards.source() == source
            && lastMessage(*actions).value("text") != "The edits are already saved.",
        "reference geometry preserves target palette, untouched content and accepted version"
    );
    require(
        evaluate(*actions, "submit('What changed on the moth?', 'selected', ['b'], [])").toBool(),
        "request a follow-up with a narrowed scope"
    );
    const auto narrowed = recentAction(transport, "copy_style");
    require(
        narrowed.value("card_ids").toList().size() == 1 && !narrowed.contains("intent"),
        "a narrower scope receives matching effects without the previous batch intent"
    );
    transport.complete({}, "The moth uses the reference layout.");
    require(
        evaluate(*actions, "submit('Undo.', 'selected', ['b','c'], [])").toBool(),
        "batch undo request"
    );
    const auto intent = recentAction(transport, "copy_style").value("intent").toList();
    require(
        intent.size() == 2 && intent[0].toMap().value("style") == "layout"
            && intent[1].toMap().value("quantity") == 2
            && !QJsonDocument::fromVariant(intent).toJson().contains("Apply the reference layout"),
        "a matching scope receives concise executed settings without resending the user prompt"
    );
    transport.complete(QJsonArray{action("undo")});
    require(cards.draft() == base, "one undo restores the atomic chat batch");
    require(
        evaluate(*actions, "submit('Redo.', 'selected', ['b','c'], [])").toBool(),
        "batch redo request"
    );
    transport.complete(QJsonArray{action("redo")});
    require(cards.draft() == modified, "redo restores that same batch");

    require(
        evaluate(
            *actions,
            "submit('Move the title block on the moth card.', 'selected', ['b'], [])"
        )
            .toBool(),
        "send a bounded block adjustment"
    );
    const QJsonObject blockPatch{
        {"block_id", "title-a"},
        {"x", 450},
        {"y", QJsonValue::Null},
        {"width", QJsonValue::Null},
        {"height", QJsonValue::Null},
        {"text_scale_percent", QJsonValue::Null},
        {"text_align", QJsonValue::Null},
        {"text_vertical_align", QJsonValue::Null},
        {"bold", QJsonValue::Null},
        {"italic", QJsonValue::Null},
        {"text_color", QJsonValue::Null},
        {"image_fit", QJsonValue::Null}
    };
    transport.complete(
        QJsonArray{QJsonObject{
            {"type", "adjust_blocks"},
            {"card_ids", QJsonArray{"b"}},
            {"blocks", QJsonArray{blockPatch}}
        }}
    );
    require(
        onlyBlock(card(cards, "b").value("layout").toMap()).value("x") == 450
            && onlyBlock(card(cards, "a").value("layout").toMap()).value("x") == 250
            && onlyBlock(card(cards, "b").value("layout").toMap()).value("text_color") == "#FFDDBB",
        "adjust only the chosen block and retain its independent styling"
    );

    require(
        evaluate(*workbench, "revealCard('c'); setCardField('title', 'Manual note', true)")
            .toBool(),
        "manual editing remains available after chat"
    );
    require(
        evaluate(*actions, "submit('What happened to these cards?', 'selected', ['b','c'], [])")
            .toBool(),
        "ask a follow-up after manual edit"
    );
    const auto obsolete = recentAction(transport, "copy_style");
    require(
        obsolete.value("status") == "changed_since" && !obsolete.contains("intent"),
        "changed effects retain their status without reusing an outdated operation intent"
    );
    transport.complete({}, "The current title is Manual note.");

    require(cards.showCard("c"), "render the actual card face for explicit attachment");
    require(
        evaluate(
            *actions,
            "submit('Set three copies for this exact face.', 'current', [], "
            "[{includeCurrentFace:true,cardId:'c'}])"
        )
            .toBool(),
        "attach the selected current face explicitly"
    );
    const auto inputContext = QJsonDocument::fromVariant(transport.context).toJson();
    require(
        transport.attachments.size() == 1
            && transport.attachments.first()
                   .toMap()
                   .value("cardFaceSvg")
                   .toString()
                   .contains("<svg")
            && !inputContext.contains("<svg"),
        "face is routed through the attachment boundary only"
    );
    transport.complete(
        QJsonArray{QJsonObject{
            {"type", "edit_cards"},
            {"card_ids", QJsonArray{"c"}},
            {"fields", QJsonArray{}},
            {"template_fields", QJsonArray{}},
            {"quantity", 3}
        }}
    );

    require(
        evaluate(*actions, "submit('Check this card.', 'current', [], [])").toBool(),
        "send a scoped content review"
    );
    const auto fromAttachment = recentAction(transport, "edit_cards");
    require(
        card(cards, "c").value("quantity") == 3 && fromAttachment.value("status") == "current"
            && !fromAttachment.contains("intent"),
        "successful attachment-based edits exclude intent from later context"
    );
    const auto beforeReview = cards.draft();
    transport.complete(QJsonArray{action("review")});
    require(
        waitUntil([&] { return !actions->property("working").toBool(); })
            && lastMessage(*actions).value("text").toString().contains("Checked 1 card")
            && cards.draft() == beforeReview && cards.source() == source,
        "real CardKit review reports only the scoped card and leaves revisions untouched"
    );

    const QJsonArray printPlan{QJsonObject{
        {"type", "print_preflight"},
        {"paper", "a4"},
        {"sides", "fronts"},
        {"columns", 2},
        {"rows", 3}
    }};
    const auto printVersion = evaluate(*workbench, "cardPrint.version");
    require(
        evaluate(*actions, "submit('Check these cards for printing.', 'selected', ['b','c'], [])")
                .toBool()
            && QJsonObject::fromVariantMap(transport.context).value("print_scope").isNull(),
        "a multi-card subset has no eligible preflight scope"
    );
    transport.complete(printPlan);
    require(
        lastMessage(*actions).value("role") == "error"
            && lastMessage(*actions).value("printPreview").isNull()
            && evaluate(*workbench, "cardPrint.version") == printVersion,
        "multi-card subset is rejected before a native print request can start"
    );
    const auto sendWholeSelection = [&](bool backs = false) {
        require(
            evaluate(
                *actions,
                backs
                    ? "submit('Check all backs for printing on A4.', 'selected', ['c','a','b'], [])"
                    : "submit('Check all cards for printing on A4, two columns and three rows.', "
                      "'selected', ['c','a','b'], [])"
            )
                    .toBool()
                && transport.context.value("scope") == "selected"
                && transport.context.value("print_scope") == "all",
            "a complete explicit selection resolves to whole-set print preflight"
        );
    };
    require(
        evaluate(
            *workbench,
            "revealCard('a'); const roomy = copy(currentCard.layout); roomy.blocks[0].height = "
            "3500; "
            "setCardField('title', 'Guide', true) && setCardField('layout', roomy, true) && "
            "revealCard('c')"
        )
                .toBool()
            && evaluate(*workbench, "setCardField('layout', {mode:'image'}, true)").toBool(),
        "introduce missing artwork on the final card only"
    );
    const auto incomplete = cards.draft();
    sendWholeSelection();
    transport.complete(printPlan);
    require(
        waitUntil([&] { return !actions->property("working").toBool(); })
            && lastMessage(*actions).value("role") == "error"
            && lastMessage(*actions).value("text").toString().contains("Manual note · Add artwork")
            && evaluate(*workbench, "cardPrint.version") == printVersion
            && cards.draft() == incomplete,
        "whole-selection front review reports missing artwork on the final card before sheet "
        "preflight"
    );
    auto duplexPlan = printPlan.at(0).toObject();
    duplexPlan["sides"] = "duplex";
    sendWholeSelection();
    transport.complete(QJsonArray{duplexPlan});
    require(
        waitUntil([&] { return !actions->property("working").toBool(); })
            && lastMessage(*actions).value("text").toString().contains("Manual note · Add artwork")
            && evaluate(*workbench, "cardPrint.version") == printVersion,
        "double-sided checks include the scoped front content"
    );
    auto backsPlan = printPlan.at(0).toObject();
    backsPlan["sides"] = "backs";
    sendWholeSelection(true);
    transport.complete(QJsonArray{backsPlan});
    require(
        waitUntil([&] { return !actions->property("working").toBool(); })
            && lastMessage(*actions).value("text").toString().contains("backs only")
            && lastMessage(*actions).value("role") == "assistant" && cards.draft() == incomplete,
        "backs-only preflight ignores incomplete fronts and preserves the draft"
    );
    require(
        evaluate(*workbench, "restoreDraft(false)").toBool(),
        "restore the printable final card"
    );

    const auto versionBeforeStop = evaluate(*workbench, "cardPrint.version");
    evaluate(*workbench, "focusCodexChat()");
    auto& stopButton = control(panel, "deckCodexChatSend");
    sendWholeSelection();
    transport.complete(printPlan, {}, {}, false);
    require(
        stopButton.property("mayStop").toBool() && cards.reviewing(),
        "the chat Stop control remains available while the front review runs"
    );
    click(*scene, stopButton);
    require(
        waitUntil([&] { return !cards.reviewing(); }) && !actions->property("working").toBool()
            && evaluate(*workbench, "cardPrint.version") == versionBeforeStop
            && lastMessage(*actions).value("role") == "user",
        "Stop prevents a pending front review from launching sheet preflight"
    );

    evaluate(panel, "addCards(['a','b','c'])");
    const auto composerBottom = bounds(composer).bottom();
    sendWholeSelection();
    const auto beforePrint = cards.draft();
    transport.complete(printPlan);
    require(
        waitUntil([&] { return !actions->property("working").toBool(); }),
        "read-only print check finishes"
    );
    const auto preflight = lastMessage(*actions);
    auto* printDialog = window.findChild<QObject*>("cardPrintDialog");
    const auto preflightId = transport.requestId;
    const auto waitForHistoryPreview = [&](const QString& requestId, const QString& text) {
        QQuickItem* button = nullptr;
        const auto ready = waitUntil([&] {
            button = historyPreview(history, requestId);
            return button && button->property("text") == text;
        });
        if (!ready) {
            auto* row = evaluate(history, "itemAtIndex(count - 1)").value<QQuickItem*>();
            auto* latest = row ? visualChild(*row, "deckCodexChatHistoryPrintPreview") : nullptr;
            const auto scroll =
                evaluate(
                    history,
                    "[count, contentY, contentHeight, originY, atYEnd, followingLatest].join(', ')"
                )
                    .toString();
            const auto reply =
                latest
                    ? evaluate(*latest, "reply && [reply.role, reply.requestId, text].join(', ')")
                          .toString()
                    : QString{};
            throw std::runtime_error(
                QString(
                    "No visible history preview for %1. History %2, scroll %3. Latest button %4, "
                    "reply %5"
                )
                    .arg(requestId, describe(&history), scroll, describe(latest), reply)
                    .toStdString()
            );
        }
        return button;
    };
    waitForHistoryPreview(preflightId, "Adopt and preview");
    require(
        preflight.value("role") == "assistant"
            && preflight.value("text").toString().contains("passed for all cards")
            && preflight.value("text").toString().contains("2 columns × 3 rows")
            && cards.draft() == beforePrint && cards.source() == source && !cards.currentAccepted()
            && printDialog && !printDialog->property("visible").toBool()
            && evaluate(*workbench, "!cardPrint.exportedPdf.toString().length").toBool(),
        "read-only preflight offers explicit adoption without opening or exporting a preview"
    );
    history.forceActiveFocus(Qt::OtherFocusReason);
    key(*scene, Qt::Key_Home);
    require(
        waitUntil([&] { return history.property("atYBeginning").toBool(); })
            && history.property("contentHeight").toDouble() > history.height()
            && !historyPreview(history, preflightId) && bounds(composer).bottom() == composerBottom,
        "scrolling through older replies leaves the composer fixed below the history"
    );
    key(*scene, Qt::Key_End);
    waitForHistoryPreview(preflightId, "Adopt and preview");
    evaluate(panel, "setCardSelected('b', false); addCards(['b'])");
    require(
        !historyPreview(history, preflightId)
            && evaluate(*actions, "!openPrintPreview(messages[messages.length - 1])").toBool()
            && cards.source() == source,
        "changing and restoring the chat selection invalidates the old preview action"
    );
    require(
        evaluate(
            *workbench,
            "setCardField('title','Temporary preview title',true) && restoreDraft(false)"
        )
                .toBool()
            && cards.draft() == beforePrint && !cards.hasReview(),
        "restore the same saved draft with a fresh generation and without a cached review"
    );
    backsPlan["paper"] = "letter";
    sendWholeSelection(true);
    transport.complete(QJsonArray{backsPlan});
    require(
        waitUntil([&] { return !actions->property("working").toBool(); })
            && cards.source() == source && !cards.hasReview(),
        "the backs-only preflight retains the exact draft without requiring a front review"
    );
    click(*scene, *waitForHistoryPreview(transport.requestId, "Adopt and preview"));
    const auto waitForPreview = [&] {
        return waitUntil([&] {
            return evaluate(*printDialog, "visible && controller.ready").toBool();
        });
    };
    require(
        waitForPreview() && cards.currentAccepted() && cards.source() != source
            && cards.draft().value("composition") == beforePrint.value("composition")
            && evaluate(
                   *printDialog,
                   "controller.plan.options.paper === 'letter' && controller.plan.columns === 2 && "
                   "controller.plan.rows === 3 && controller.pageSide === 'back' && "
                   "controller.plan.total_copies === cardChoices.length + 3 && "
                   "!controller.exportedPdf.toString().length && !pendingExportPath.length"
            )
                   .toBool(),
        "the chat click adopts once and opens real backs-only sheets with the checked paper, grid "
        "and quantities"
    );
    const auto adopted = cards.source();
    const auto acceptedDraft = cards.draft();
    evaluate(*printDialog, "closeLayout()");

    evaluate(panel, "clearSelection(); addCards(['b'])");
    require(
        evaluate(
            *actions,
            "submit('Preview only this card on A4, three columns and two rows, with backs.', "
            "'selected', ['b'], [])"
        )
            .toBool(),
        "preflight one selected card from the already accepted set"
    );
    duplexPlan["columns"] = 3;
    duplexPlan["rows"] = 2;
    transport.complete(QJsonArray{duplexPlan});
    require(
        waitUntil([&] { return !actions->property("working").toBool(); })
            && cards.source() == adopted && cards.draft() == acceptedDraft,
        "the accepted version offers a preview without another adoption"
    );
    click(*scene, *waitForHistoryPreview(transport.requestId, "Print preview"));
    require(
        waitForPreview() && cards.source() == adopted && cards.draft() == acceptedDraft
            && evaluate(
                   *printDialog,
                   "controller.plan.options.paper === 'a4' && controller.plan.columns === 3 && "
                   "controller.plan.rows === 2 && controller.plan.page_count === 2 && "
                   "controller.plan.imposition.card_id === 'b' && controller.plan.total_copies === "
                   "2 && "
                   "contentMode === 2 && !fillSheet && repeatCopies === 2 && "
                   "!controller.exportedPdf.toString().length && !pendingExportPath.length"
            )
                   .toBool(),
        "the single-card preview carries the exact repeat target and copies over the remembered "
        "whole-set layout"
    );
    evaluate(*printDialog, "closeLayout()");

    require(
        evaluate(*actions, "submit('Is the sheet ready?', 'all', [], [])").toBool(),
        "start a reply before browsing older history"
    );
    history.forceActiveFocus(Qt::OtherFocusReason);
    key(*scene, Qt::Key_Home);
    require(
        waitUntil([&] { return history.property("atYBeginning").toBool(); }),
        "keyboard navigation reaches the first message during a request"
    );
    const auto beforeReplyCount = history.property("count").toInt();
    transport.complete({}, "The checked sheet is ready.");
    scene->grabWindow();
    require(
        history.property("count").toInt() == beforeReplyCount + 1
            && history.property("atYBeginning").toBool()
            && bounds(composer).bottom() == composerBottom,
        "new replies leave an earlier reading position and the composer in place"
    );

    require(
        evaluate(*actions, "submit('Delayed response.', 'all', [], [])").toBool(),
        "send before switching kits"
    );
    const auto abandoned = transport.requestId;
    const auto resets = transport.resets;
    evaluate(*workbench, "newKit()");
    transport.complete({}, "Old kit response", abandoned);
    require(
        transport.resets > resets && !panel.isVisible()
            && evaluate(*actions, "messages.length === 0").toBool(),
        "kit switch closes Codex, clears conversation and ignores late replies"
    );
    const auto blank = cards.draft();
    const auto sendCreation = [&] {
        require(
            evaluate(
                *actions,
                "submit('用空白卡制作三张月光、苔船和纸蜗牛的纯文字卡。', 'current', [], [])"
            )
                    .toBool()
                && transport.context.value("can_fill_blank").toBool(),
            "start a new set from the saved empty starter card"
        );
    };
    const auto title = QStringLiteral("月光 \"种子\"");
    const auto rules = QStringLiteral("她在手记写下：\"潮水\"，路径是 tide\\notes。");
    const QJsonArray create{QJsonObject{
        {"type", "add_cards"},
        {"fill_blank", true},
        {"cards", QJsonArray{createCard(title, rules), createCard("苔船"), createCard("纸蜗牛")}}
    }};
    const auto encodedActions =
        QString::fromUtf8(QJsonDocument(create).toJson(QJsonDocument::Compact));
    sendCreation();
    transport.completeEnvelope(
        {{"action", "review"},
         {"actions_json", encodedActions},
         {"reply", ""},
         {"request_id", transport.requestId}}
    );
    require(
        cards.draft() == blank && !cards.reviewing()
            && lastMessage(*actions).value("role") == "error",
        "reject a valid body that disagrees with the leading action"
    );
    sendCreation();
    transport.completeEnvelope(
        {{"action", "add_cards"},
         {"actions_json", "[{"},
         {"reply", ""},
         {"request_id", transport.requestId}}
    );
    require(
        cards.draft() == blank && lastMessage(*actions).value("role") == "error",
        "reject malformed inner JSON before any write"
    );
    sendCreation();
    transport.completeEnvelope(
        {{"action", "add_cards"},
         {"actions_json", encodedActions},
         {"reply", ""},
         {"request_id", "other-request"}}
    );
    require(
        cards.draft() == blank && lastMessage(*actions).value("role") == "error",
        "reject an envelope with a mismatched request ID even when the transport signal matches"
    );
    sendCreation();
    transport.complete(create);
    const auto generated = cards.draft();
    require(
        card(cards, "card-1").value("title") == title
            && card(cards, "card-1").value("rules") == rules
            && generated.value("composition").toMap().value("cards").toList().size() == 3
            && lastMessage(*actions).value("text").toString().startsWith("Created 3 card"),
        "card creation retains the starter ID and quoted multilingual text and reports three new "
        "cards"
    );
    require(
        evaluate(*actions, "submit('Undo the new set.', 'all', [], [])").toBool(),
        "undo generated set"
    );
    transport.complete(QJsonArray{action("undo")});
    require(cards.draft() == blank, "one undo restores the untouched starter set");
    require(
        evaluate(*actions, "submit('Redo the new set.', 'all', [], [])").toBool(),
        "redo generated set"
    );
    transport.complete(QJsonArray{action("redo")});
    require(cards.draft() == generated, "redo preserves all generated card IDs");

    verifyTemplate(*scene, *workbench, *actions, transport, cards, backend, documents, scratch);
    evaluate(*actions, "clear()");
    return QJsonObject{
        {"inspector_tabs_and_fixed_card_geometry", true},
        {"narrow_composer_controls", true},
        {"chat_composer_keys", true},
        {"draft_scope_and_card_navigation", true},
        {"scrollable_history_and_fixed_composer", true},
        {"atomic_edits", true},
        {"scopes_and_staleness", true},
        {"undos", true},
        {"structured_reply_wire", true},
        {"creation", true},
        {"exact_face_attachment", true},
        {"read_only_print_preflight", true},
        {"native_print_preview", true},
        {"svg_bindings_and_artwork", true},
#if defined(Q_OS_UNIX)
        {"artwork_preview_dialog", true},
#endif
    };
}
} // namespace card_chat_workflow_smoke

#include "card_chat_workflow_smoke.moc"
