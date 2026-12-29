#include "card_chat_workflow_smoke.hpp"
#include "card_kit_controller.hpp"
#include "codex_artwork_controller.hpp"
#include "codex_chat_controller.hpp"
#include "codex_chat_input.hpp"
#include "codex_cli_settings.hpp"
#include "codex_conversation_store.hpp"
#include "deck_document_controller.hpp"
#include "desktop_backend.hpp"
#include "ui_preferences.hpp"

#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QInputMethodEvent>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QQmlEngine>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSettings>
#include <QStringList>
#include <QSvgRenderer>
#include <QTemporaryFile>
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
    QJSValue deckTool;
    int resets = 0;

    Q_INVOKABLE bool send(
        const QString& id,
        const QString& text,
        const QVariantMap& input,
        const QVariantMap& output,
        const QString& instructions,
        const QVariantList& files,
        const QJSValue& tool
    ) {
        requestId = id;
        prompt = text;
        context = input;
        schema = output;
        developerInstructions = instructions;
        attachments = files;
        deckTool = tool;
        captureArtworkReference(files);
        busy_ = true;
        emit busyChanged();
        return true;
    }
    QJsonObject tool(const QString& name, const QJsonObject& arguments) {
        const auto input = QString::fromUtf8(QJsonDocument(arguments).toJson(QJsonDocument::Compact));
        const auto result = deckTool.call({QJSValue(name), QJSValue(input)});
        return QJsonDocument::fromJson(result.toString().toUtf8()).object();
    }
    QJsonObject edit(const QJsonArray& actions) {
        return tool("edit_deck", {{"actions_json", QString::fromUtf8(QJsonDocument(actions).toJson(QJsonDocument::Compact))}});
    }
    Q_INVOKABLE void reset() {
        ++resets;
        deckTool = {};
        artworkSource_.clear();
        artworkData_.clear();
        busy_ = false;
        emit busyChanged();
    }
    Q_INVOKABLE void cancel() {
        if (!busy_)
            return;
        busy_ = false;
        emit busyChanged();
        emit failed(requestId, "Codex chat cancelled.");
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
QJsonObject printAction(const char* sides = "fronts") {
    return {
        {"type", "print_preflight"},
        {"paper", "a4"},
        {"sides", sides},
        {"columns", 2},
        {"rows", 3},
        {"back_bleed_mm", QJsonValue::Null},
        {"flip_edge", QJsonValue::Null},
        {"back_offset_x_mm", QJsonValue::Null},
        {"back_offset_y_mm", QJsonValue::Null}
    };
}
QJsonObject printReceipt(QObject& actions) {
    return lastMessage(actions).value("printPreview").toObject().value("imposition").toObject();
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

void verifyContextBudget(QObject& actions) {
    const auto result = QJsonDocument::fromJson(evaluate(actions, R"js(
        const ids = Array.from({length:64}, (_, i) => ('card-' + i).padEnd(64, 'a'));
        const cards = ids.map(id => ({id, fields:{rules:'a'.repeat(850)}}));
        const fields = ['title','card_type','cost','rules','stats','flavor','art_prompt',
            'quantity','layout','palette','template_fields','artwork'];
        const effects = ids.map(card_id => ({card_id, fields, status:'current'}));
        const recent_actions = Array.from({length:6}, (_, i) => ({request_id:'receipt-' + i,
            operations:['edit_cards','adjust_layout'], card_ids:ids, effects, status:'current'}));
        const context = {cards, scope:'all', recent_actions,
            recent_questions:[{question:'q'.repeat(800), answer:'a'.repeat(1200)}]};
        const request = {scope:'all', ids, referenceId:ids[0],
            scopeKey:JSON.stringify(['all', ids.slice().sort(), ids[0]])};
        const required = JSON.stringify(context.cards);
        const untrimmed = JSON.stringify(context).length;
        addConversationContext(context, request);
        JSON.stringify({untrimmed, trimmed:JSON.stringify(context).length,
            intact:JSON.stringify(context.cards) === required, retained:context.recent_actions.length,
            latest:context.recent_actions[context.recent_actions.length - 1].request_id})
    )js")
                                                    .toByteArray())
                            .object();
    require(
        result.value("untrimmed").toInt() > 128 * 1024
            && result.value("trimmed").toInt() < 128 * 1024 && result.value("intact").toBool()
            && result.value("retained").toInt() > 0 && result.value("retained").toInt() < 6
            && result.value("latest") == "receipt-5",
        "large all-card context keeps its complete card projection and newest receipts under the "
        "transport limit"
    );

    const auto visibilityBudget = QJsonDocument::fromJson(evaluate(actions, R"js(
        const ids = Array.from({length:64}, (_, i) => 'card-' + i);
        const cards = ids.map(id => ({id, template_fields:{attribute:'Active', note:'a'.repeat(820)}}));
        const cases = Array.from({length:100}, (_, i) => ({value:'case-' + i + '-'+ 'x'.repeat(900), show:['icon-'+i]}));
        cases.push({value:'Active',show:['current-icon']});
        const context = {cards, scope:'all', recent_actions:[], recent_questions:[],
            template:{visibility:[{field:'attribute',cases,otherwise:['fallback-icon']}]}};
        const request = {scope:'all', ids, referenceId:ids[0], scopeKey:JSON.stringify(['all',ids.slice().sort(),ids[0]])};
        const required = JSON.stringify(cards);
        addConversationContext(context, request);
        JSON.stringify({size:JSON.stringify(context).length, intact:JSON.stringify(context.cards) === required,
            truncated:context.template.visibility_truncated,
            active:context.template.visibility[0].cases.some(c => c.value === 'Active'),
            retained:context.template.visibility[0].cases.length})
    )js").toByteArray()).object();
    require(visibilityBudget.value("size").toInt() < 128 * 1024
                && visibilityBudget.value("intact").toBool() && visibilityBudget.value("truncated").toBool()
                && visibilityBudget.value("active").toBool() && visibilityBudget.value("retained").toInt() < 101,
            "large condition metadata preserves the complete card context and active case under the transport limit");
}

void verifySharedBack(
    QQuickItem& workbench,
    QObject& actions,
    ChatTransport& transport,
    CardKitController& cards,
    DesktopBackend& backend,
    const QDir& directory
) {
    const auto baseline = cards.draft();
    const auto accepted = cards.source();
    const auto fronts = baseline.value("composition").toMap().value("cards");
    const QJsonObject solid{
        {"type", "set_shared_back"},
        {"mode", "solid"},
        {"color", "#30352D"},
        {"background_color", QJsonValue::Null},
        {"image_fit", QJsonValue::Null}
    };
    const auto backing = [&] {
        return cards.draft().value("composition").toMap().value("back").toMap();
    };
    require(backing().isEmpty(), "start the chat backing check with no shared back");
    require(
        evaluate(actions, "submit('Give this card a solid back.', 'current', [], [])").toBool()
            && transport.context.value("shared_back").toMap().value("mode") == "none",
        "the model sees no shared back but the single-card scope cannot create one"
    );
    transport.complete(QJsonArray{solid});
    require(
        cards.draft() == baseline && lastMessage(actions).value("role") == "error",
        "a single-card request cannot alter the entire set's backing"
    );
    require(
        evaluate(actions, "submit('Use a solid back for these.', 'selected', ['a','b'], [])")
            .toBool(),
        "send a selected subset backing request"
    );
    transport.complete(QJsonArray{solid});
    require(
        cards.draft() == baseline && lastMessage(actions).value("role") == "error",
        "a selected subset cannot alter the shared back"
    );
    auto invalid = solid;
    invalid["color"] = "#12345Z";
    require(
        evaluate(actions, "submit('Set a solid shared back.', 'all', [], [])").toBool(),
        "send an all-card backing request with an invalid model color"
    );
    transport.complete(QJsonArray{invalid});
    require(
        cards.draft() == baseline && lastMessage(actions).value("role") == "error",
        "validate the full RGB value before saving a back"
    );

    require(
        evaluate(actions, "submit('Set a solid shared back.', 'selected', ['a','b','c'], [])")
                .toBool()
            && transport.context.value("print_scope") == "all",
        "an explicit selection covering the full set can change its shared back"
    );
    transport.complete(QJsonArray{solid});
    const auto withSolid = cards.draft();
    require(
        backing().value("mode") == "solid" && backing().value("color") == "#30352D"
            && withSolid.value("composition").toMap().value("cards") == fronts
            && cards.source() == accepted
            && lastMessage(actions).value("text").toString().contains("#30352D"),
        "the saved solid back leaves every front and the accepted version intact and reports its "
        "own change"
    );
    require(
        evaluate(actions, "submit('Undo.', 'current', [], [])").toBool()
            && !transport.context.value("can_undo").toBool(),
        "single-card chat cannot undo a shared edit"
    );
    transport.complete(QJsonArray{action("undo")});
    require(
        cards.draft() == withSolid && lastMessage(actions).value("role") == "error",
        "single-card undo keeps the shared back"
    );
    require(
        evaluate(actions, "submit('Undo the backing.', 'selected', ['a','b','c'], [])").toBool()
            && transport.context.value("can_undo").toBool(),
        "undo the whole-set backing edit"
    );
    const auto receipt = recentAction(transport, "set_shared_back");
    require(
        receipt.value("shared_back_status") == "current"
            && receipt.value("intent").toList().value(0).toMap().value("color") == "#30352D",
        "whole-set context exposes the actual applied backing receipt"
    );
    transport.complete(QJsonArray{action("undo")});
    require(cards.draft() == baseline, "one undo restores the exact pre-backing draft");
    require(
        evaluate(actions, "submit('Redo the backing.', 'all', [], [])").toBool()
            && transport.context.value("can_redo").toBool(),
        "redo the whole-set backing edit"
    );
    transport.complete(QJsonArray{action("redo")});
    require(cards.draft() == withSolid, "redo restores the same solid backing");

    QImage image(32, 48, QImage::Format_RGB32);
    image.fill(QColor("#57738E"));
    const auto path = directory.filePath("chat-shared-back.png");
    require(
        image.save(path) && backend.importRaster(QUrl::fromLocalFile(path)),
        "import a real accepted fixture for the manual image backing"
    );
    QJsonObject pin;
    for (const auto& value : backend.artifacts()) {
        const auto artifact = value.toMap();
        if (artifact.value("kindKey") == "image_raster")
            pin = {
                {"artifact_id", artifact.value("id").toString()},
                {"revision_id", artifact.value("acceptedRevisionId").toString()}
            };
    }
    require(!pin.value("revision_id").toString().isEmpty(), "read the exact accepted backing pin");
    const QJsonObject imageBack{
        {"mode", "image"},
        {"artwork", pin},
        {"image_fit", "contain"},
        {"background_color", "#FFFFFF"}
    };
    require(
        evaluate(
            workbench,
            QStringLiteral("setBackConfiguration(%1) && flush()")
                .arg(QString::fromUtf8(QJsonDocument(imageBack).toJson(QJsonDocument::Compact)))
        )
            .toBool(),
        "set the pinned image through the workbench's own backing editor route"
    );
    const auto withImage = cards.draft();
    require(
        evaluate(actions, "submit('Set a solid back.', 'all', [], [])").toBool()
            && !transport.context.value("can_undo").toBool(),
        "image binding changes remain outside chat undo authority"
    );
    const auto shared = transport.context.value("shared_back").toMap();
    const auto projected =
        QJsonDocument::fromVariant(transport.context).toJson(QJsonDocument::Compact);
    require(
        shared.value("mode") == "image" && shared.value("has_artwork").toBool()
            && shared.value("image_fit") == "contain"
            && shared.value("background_color") == "#FFFFFF"
            && !projected.contains(pin.value("artifact_id").toString().toUtf8())
            && !projected.contains(pin.value("revision_id").toString().toUtf8()),
        "the model sees image backing settings and presence without the underlying material pin"
    );
    transport.complete(QJsonArray{solid});
    require(
        cards.draft() == withImage && lastMessage(actions).value("role") == "error",
        "a proposed solid backing cannot remove the existing image pin"
    );
    require(
        evaluate(
            actions,
            "submit('Crop the back image to fill and use a blue background.', 'all', [], [])"
        )
            .toBool(),
        "change the existing backing's fit and matte"
    );
    transport.complete(
        QJsonArray{QJsonObject{
            {"type", "set_shared_back"},
            {"mode", "image"},
            {"color", QJsonValue::Null},
            {"background_color", "#204060"},
            {"image_fit", "cover"}
        }}
    );
    const auto imageEdit = cards.draft();
    require(
        backing().value("artwork").toMap() == pin.toVariantMap()
            && backing().value("image_fit") == "cover"
            && backing().value("background_color") == "#204060"
            && imageEdit.value("composition").toMap().value("cards") == fronts
            && lastMessage(actions).value("text").toString().contains("#204060"),
        "image fit and matte edits preserve the exact material and all fronts"
    );
    require(
        evaluate(actions, "submit('Undo the backing adjustment.', 'all', [], [])").toBool(),
        "undo image backing fit through chat"
    );
    transport.complete(QJsonArray{action("undo")});
    require(
        cards.draft() == withImage,
        "pin-preserving undo restores the prior image configuration"
    );
    require(
        evaluate(actions, "submit('Redo the backing adjustment.', 'all', [], [])").toBool(),
        "redo image backing fit through chat"
    );
    transport.complete(QJsonArray{action("redo")});
    require(cards.draft() == imageEdit, "redo restores the exact image backing adjustment");
    require(
        evaluate(workbench, "setBackConfiguration({mode:'solid',color:'#30352D'}) && flush()")
                .toBool()
            && cards.draft() == withSolid && cards.source() == accepted,
        "explicit manual backing selection restores the solid fixture for subsequent print checks"
    );
}

void verifyDurableConversation(
    QQuickWindow& window,
    QQuickItem& workbench,
    QObject& actions,
    ChatTransport& transport,
    CardKitController& cards,
    DesktopBackend& backend,
    DeckDocumentController& documents,
    const QDir& directory
) {
    auto* store = window.property("conversationStore").value<CodexConversationStore*>();
    require(store, "the production workspace has a native conversation store");
    const auto generated = cards.draft().value("composition").toMap().value("cards").toList();
    const auto targetId = generated.value(1).toMap().value("id").toString();
    require(
        !targetId.isEmpty() && targetId != "card-1"
            && evaluate(workbench, QStringLiteral("revealCard('%1')").arg(targetId)).toBool(),
        "focus the second card in the generated set"
    );
    const auto projectPath = backend.bundlePath();
    const auto kitId = cards.draft().value("artifact_id").toString();
    const auto documentKey = actions.property("documentIdentity").toString();
    const auto conversationId = actions.property("conversationId");
    const auto otherCards = [&] {
        QVariantList result;
        for (const auto& item :
             cards.draft().value("composition").toMap().value("cards").toList()) {
            if (item.toMap().value("id") != targetId)
                result.push_back(item);
        }
        return result;
    };
    const auto others = otherCards();
    require(others.size() == 2, "the demo retains two independent card targets");
    require(
        evaluate(actions, "submit('Rename only the moss boat card.', 'current', [], [])").toBool(),
        "begin a single-card conversation edit"
    );
    const auto renameId = transport.requestId;
    const auto scope = transport.context.value("conversation_scope");
    const auto renamedTitle = QStringLiteral("苔光舟");
    transport.complete(QJsonArray{edit(QJsonArray{targetId}, "title", renamedTitle)});
    require(
        card(cards, targetId).value("title") == renamedTitle && otherCards() == others
            && lastMessage(actions).value("text").toString().contains(renamedTitle),
        "the first edit visibly names the actual changed card and keeps the others intact"
    );
    require(
        evaluate(actions, "submit('Make its lettering a little larger.', 'current', [], [])")
            .toBool(),
        "follow the title edit with a local layout adjustment"
    );
    const auto execution = transport.context.value("previous_execution").toMap();
    const auto recovery = QJsonDocument::fromVariant(transport.context.value("recovery_history"))
                              .toJson(QJsonDocument::Compact);
    require(
        transport.context.value("conversation_id") == conversationId
            && transport.context.value("conversation_scope") == scope
            && transport.context.value("previous_turn_id") == renameId
            && execution.value("status") == "applied"
            && execution.value("current_status") == "current"
            && recovery.contains("Rename only the moss boat card.")
            && recovery.contains("Updated 1 card"),
        "a same-target follow-up receives the actual successful edit and portable dialogue"
    );
    const QJsonObject layoutPatch{
        {"mode", QJsonValue::Null},
        {"image_fit", QJsonValue::Null},
        {"background_color", QJsonValue::Null},
        {"text_color", QJsonValue::Null},
        {"border", QJsonValue::Null},
        {"padding_percent", QJsonValue::Null},
        {"text_align", QJsonValue::Null},
        {"text_scale_percent", 115},
        {"image_position", QJsonValue::Null},
        {"image_share_percent", QJsonValue::Null},
        {"text_vertical_align", QJsonValue::Null},
        {"text_offset_x_percent", QJsonValue::Null},
        {"text_offset_y_percent", QJsonValue::Null}
    };
    transport.complete(
        QJsonArray{QJsonObject{
            {"type", "adjust_layout"},
            {"card_ids", QJsonArray{targetId}},
            {"settings", layoutPatch}
        }}
    );
    require(
        card(cards, targetId).value("layout").toMap().value("text_scale_percent") == 115
            && otherCards() == others,
        "the subsequent layout change applies only to the same card"
    );

    const auto attachmentPath = directory.filePath("private-chat-reference.png");
    QImage image(12, 12, QImage::Format_RGB32);
    image.fill(QColor("#27435D"));
    require(image.save(attachmentPath), "write an isolated attachment fixture");
    const auto attachmentUrl = QUrl::fromLocalFile(attachmentPath).toString(QUrl::FullyEncoded);
    const auto attachmentArray =
        QString::fromUtf8(QJsonDocument(QJsonArray{attachmentUrl}).toJson(QJsonDocument::Compact));
    require(
        evaluate(
            actions,
            QStringLiteral("submit('Attachment-only question marker.', 'current', [], %1)")
                .arg(attachmentArray)
        )
            .toBool(),
        "send an explicitly attached private fixture"
    );
    transport.complete({}, "Attachment-only answer marker.");
    const auto sendCheck = [&] {
        require(
            evaluate(actions, "submit('Check this card on A4.', 'current', [], [])").toBool(),
            "check the edited card through the ordinary chat print preflight"
        );
    };
    const QJsonArray preflight{printAction()};
    sendCheck();
    const auto context =
        QJsonDocument::fromVariant(transport.context).toJson(QJsonDocument::Compact);
    require(
        !context.contains("Attachment-only") && !context.contains(attachmentPath.toUtf8())
            && !context.contains("draft_digest") && !context.contains("revision_id"),
        "prior attachment dialogue, local paths and pins do not enter a later turn"
    );
    transport.complete(preflight);
    require(
        waitUntil([&] { return !actions.property("working").toBool(); })
            && lastMessage(actions).contains("printPreview")
            && lastMessage(actions).value("printPreview").isObject(),
        "the edited card has a live print preview receipt before closing"
    );
    const auto diskResponse = store->load(documentKey);
    const auto diskState = diskResponse.value("state").toMap();
    const auto diskJson = QJsonDocument::fromVariant(diskState).toJson(QJsonDocument::Compact);
    const auto portable =
        QJsonDocument::fromVariant(diskState.value("recovery")).toJson(QJsonDocument::Compact);
    require(
        diskResponse.value("ok").toBool() && diskState.value("conversation_id") == conversationId
            && diskJson.contains("Attachment-only question marker.")
            && diskJson.contains("\"hadAttachments\":true")
            && !diskJson.contains(attachmentUrl.toUtf8()) && !diskJson.contains("\"attachments\"")
            && !diskJson.contains("\"printPreview\"") && !portable.contains("Attachment-only"),
        "the native record keeps readable history while dropping attachments and executable "
        "controls"
    );

    const auto beforeSwitch = cards.draft();
    require(
        evaluate(actions, "submit('A pending local edit before switching.', 'current', [], [])")
            .toBool(),
        "start a turn before leaving the kit"
    );
    const auto abandoned = transport.requestId;
    evaluate(workbench, "newKit()");
    require(
        waitUntil([&] { return actions.property("conversationReady").toBool(); }),
        "the second kit obtains its own conversation binding"
    );
    const auto secondKit = cards.draft().value("artifact_id").toString();
    const auto secondDraft = cards.draft();
    transport.complete(
        QJsonArray{edit(QJsonArray{targetId}, "title", "Stale old-kit edit")},
        {},
        abandoned
    );
    require(
        secondKit != kitId && actions.property("conversationId") != conversationId
            && evaluate(actions, "messages.length === 0").toBool() && cards.draft() == secondDraft,
        "an old turn cannot enter a new kit's transcript or write its starter card"
    );
    evaluate(workbench, QStringLiteral("selectKit('%1')").arg(kitId));
    require(
        waitUntil([&] {
            return actions.property("restoredConversation").toBool()
                   && workbench.property("selectedCardId") == targetId;
        }) && actions.property("conversationId") == conversationId
            && lastMessage(actions).value("text").toString().contains("interrupted")
            && cards.draft() == beforeSwitch
            && evaluate(
                   actions,
                   "messages.every(message => !message.printPreview && !message.artwork)"
            )
                   .toBool(),
        "returning to a kit restores its own transcript and interrupted note without stale controls"
    );

    auto& panel = control(workbench, "deckCodexChatPanel");
    auto& prompt = control(panel, "deckCodexChatPrompt");
    evaluate(workbench, "focusCodexChat(); revealCard('card-1')");
    prompt.setProperty("text", QString("Unsent draft for the first card."));
    require(
        waitUntil([&] {
            return evaluate(panel, "composerTarget && composerTarget.referenceId === 'card-1'")
                .toBool();
        }),
        "bind the unsent composer to its current card before switching kits"
    );
    evaluate(workbench, QStringLiteral("selectKit('%1')").arg(secondKit));
    evaluate(workbench, QStringLiteral("selectKit('%1')").arg(kitId));
    require(
        waitUntil([&] {
            return panel.property("open").toBool()
                   && workbench.property("selectedCardId") == "card-1"
                   && prompt.property("text") == "Unsent draft for the first card.";
        }) && panel.property("scope") == "current",
        "a local unsent draft restores its own target before the last submitted conversation target"
    );
    evaluate(prompt, "clear()");

    require(
        documents.createProject(
            QUrl::fromLocalFile(directory.absolutePath()),
            "Independent chat project"
        ),
        "open another real, independently writable project"
    );
    evaluate(workbench, "openWorkspace('')");
    require(
        waitUntil([&] { return actions.property("conversationReady").toBool(); })
            && actions.property("conversationId") != conversationId
            && evaluate(actions, "messages.length === 0").toBool(),
        "another project does not inherit the earlier kit's conversation"
    );
    require(
        documents.openProject(QUrl::fromLocalFile(projectPath)),
        "reopen the saved original project"
    );
    evaluate(workbench, QStringLiteral("openWorkspace('%1')").arg(kitId));
    require(
        waitUntil([&] {
            return actions.property("restoredConversation").toBool()
                   && workbench.property("selectedCardId") == targetId;
        }) && actions.property("conversationId") == conversationId
            && cards.draft() == beforeSwitch
            && evaluate(
                   actions,
                   QStringLiteral(
                       "restoredTarget.scope === 'current' && restoredTarget.referenceId === '%1'"
                   )
                       .arg(targetId)
            )
                   .toBool(),
        "reopening the real saved project restores the logical conversation and its last stable "
        "target"
    );
    require(
        evaluate(actions, "submit('Continue with the saved card.', 'current', [], [])").toBool(),
        "continue the logical conversation after reopening"
    );
    require(
        transport.context.value("conversation_id") == conversationId
            && transport.context.value("conversation_scope") == scope
            && transport.context.value("previous_turn_id") == abandoned
            && transport.context.value("previous_execution").toMap().value("status")
                   == "interrupted"
            && recentAction(transport, "adjust_layout").value("status") == "current"
            && !QJsonDocument::fromVariant(transport.context).toJson().contains("Attachment-only"),
        "recovery carries actual local effects and an interrupted status without replaying "
        "attachments"
    );
    transport.complete({}, "The saved lettering adjustment is current.");
    require(
        evaluate(workbench, "setCardField('title', 'Manual moon', true)").toBool()
            && evaluate(actions, "submit('What changed manually?', 'current', [], [])").toBool()
            && recentAction(transport, "edit_cards").value("status") == "changed_since"
            && recentAction(transport, "adjust_layout").value("status") == "current"
            && otherCards() == others,
        "manual editing after reopen updates receipt status independently of the saved layout"
    );
    transport.complete({}, "The current title is Manual moon.");

    sendCheck();
    transport.complete(preflight);
    require(
        waitUntil([&] { return !actions.property("working").toBool(); })
            && evaluate(actions, "openPrintPreview(messages[messages.length - 1])").toBool(),
        "run a new explicit print check and open the real preview after reopening"
    );
    auto* printDialog = window.findChild<QObject*>("cardPrintDialog");
    require(
        printDialog && waitUntil([&] {
            return evaluate(*printDialog, "visible && controller.ready").toBool();
        }),
        "the accepted print preview remains operational after a recovered conversation"
    );
    const auto pdf = directory.filePath("reopened-chat-card.pdf");
    const auto pdfUrl = QUrl::fromLocalFile(pdf).toString(QUrl::FullyEncoded);
    const auto pdfArgument =
        QString::fromUtf8(QJsonDocument(QJsonArray{pdfUrl}).toJson(QJsonDocument::Compact));
    require(
        evaluate(
            *printDialog,
            QStringLiteral("controller.exportPdf(%1[0], controller.version)").arg(pdfArgument)
        )
                .toBool()
            && waitUntil([&] {
                   return QFileInfo(pdf).size() > 0
                          && evaluate(
                                 *printDialog,
                                 "!controller.running && controller.exportedPdf.toString().length "
                                 "> 0"
                          )
                                 .toBool();
               }),
        "export the currently prepared card as a real PDF"
    );
    QFile pdfFile(pdf);
    require(
        pdfFile.open(QIODevice::ReadOnly) && pdfFile.read(4) == "%PDF",
        "verify exported PDF bytes"
    );
    evaluate(*printDialog, "closeLayout()");

    const auto rivalBase = store->load(documentKey);
    auto rival = rivalBase.value("state").toMap();
    auto rivalMessages = rival.value("messages").toList();
    rivalMessages.push_back(
        QVariantMap{
            {"role", "assistant"},
            {"text", "Another window's saved turn."},
            {"requestId", "rival-turn"}
        }
    );
    rivalMessages.push_back(
        QVariantMap{
            {"role", "user"},
            {"text", "Another window's pending edit."},
            {"requestId", "rival-pending"},
            {"scope", "current"},
            {"selectedIds", QVariantList{}},
            {"targetNames", QVariantList{QString("Manual moon")}},
            {"hadAttachments", false}
        }
    );
    rival.insert("messages", rivalMessages);
    auto rivalRecovery = rival.value("recovery").toList();
    if (rivalRecovery.size() >= 16)
        rivalRecovery.pop_front();
    rivalRecovery.push_back(
        QVariantMap{
            {"id", "rival-pending"},
            {"scope", scope},
            {"ids", QVariantList{targetId}},
            {"affectedIds", QVariantList{}},
            {"attachmentFree", true},
            {"question", "Another window's pending edit."},
            {"outcome", ""},
            {"status", "pending"}
        }
    );
    rival.insert("recovery", rivalRecovery);
    const auto rivalSave = store->save(documentKey, rivalBase.value("revision").toString(), rival);
    require(rivalSave.value("ok").toBool(), "simulate a competing window's real CAS save");
    require(
        evaluate(actions, "submit('A local turn after the other window saved.', 'current', [], [])")
            .toBool(),
        "a transcript conflict still allows use of the current draft"
    );
    transport.complete({}, "This is the local in-memory reply.");
    require(
        !actions.property("conversationError").toString().isEmpty()
            && evaluate(actions, "clear()").toBool()
            && evaluate(actions, "messages.length === 0").toBool()
            && store->load(documentKey).value("revision") == rivalSave.value("revision"),
        "resetting conflicted local history cannot overwrite another window's saved record"
    );
    evaluate(workbench, "reloadSavedDraft()");
    require(
        waitUntil([&] { return actions.property("restoredConversation").toBool(); })
            && lastMessage(actions).value("text").toString().contains("interrupted")
            && evaluate(
                   actions,
                   "messages.some(message => message.text === \"Another window's saved turn.\")"
            )
                   .toBool()
            && store->load(documentKey).value("revision") == rivalSave.value("revision"),
        "display the competing revision and a local interruption note without stealing its pending "
        "turn"
    );
    require(
        evaluate(actions, "clear()").toBool()
            && actions.property("conversationId") != conversationId
            && actions.property("conversationError").toString().isEmpty()
            && store->load(documentKey).value("state").toMap().value("messages").toList().isEmpty(),
        "a deliberate new conversation replaces only the displayed kit conversation at its current "
        "revision"
    );
}

void verifyInspectorChat(
    QQuickWindow& window,
    QQuickItem& workspace,
    QQuickItem& panel,
    CodexChatController& catalog,
    QObject& actions,
    ChatTransport& transport,
    const QDir& evidence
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
    auto& quota = control(composer, "deckCodexChatQuota");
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
    catalog.selectEffort("high");
    require(control(model, "deckCodexChatEffortLabel").property("text") == "High",
            "use the canonical English effort label");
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
    const auto quotaArea = bounds(quota);
    const auto sendArea = bounds(send);
    const auto& modelName = control(model, "deckCodexChatModelLabel");
    const auto& effortName = control(model, "deckCodexChatEffortLabel");
    require(
        window.size() == QSize(980, 680) && history.height() > 0
            && bounds(history).bottom() <= composerArea.top()
            && composerArea.contains(scopeArea) && scopeArea.bottom() <= bounds(prompt).top()
            && bounds(panel).contains(composerArea) && model.property("text") == "GPT-6.2 Sol Max"
            && model.isEnabled() && send.isEnabled() && composerArea.contains(modelArea)
            && composerArea.contains(quotaArea) && quotaArea.right() <= modelArea.left()
            && composerArea.contains(sendArea) && scopeArea.isValid() && modelArea.isValid()
            && sendArea.isValid() && !modelArea.intersects(sendArea)
            && modelArea.contains(bounds(modelName)) && modelArea.contains(bounds(effortName))
            && !bounds(modelName).intersects(bounds(effortName))
            && !modelName.property("truncated").toBool()
            && !effortName.property("truncated").toBool(),
        "at 980 × 680 the scope is inside the composer and quota, Sol Max and Send fit without overlap"
    );

    require(waitUntil([&] { return catalog.quota().value("windows").toList().size() == 3; }),
            "opening the chat loads account windows before the fixture submits a message");
    auto* quotaPopup = quota.findChild<QObject*>("deckCodexChatQuotaPopup");
    require(quotaPopup, "access the packaged account quota popup");
    click(window, quota);
    require(waitUntil([&] { return quotaPopup->property("opened").toBool(); }),
            "the separate quota ring opens its account details");
    auto* quotaContent = quotaPopup->property("contentItem").value<QQuickItem*>();
    require(quotaContent && bounds(panel).contains(bounds(*quotaContent))
                && control(*quotaContent, "deckCodexChatQuotaHeading").property("text") == "Codex quota",
            "the quota popup and heading stay inside the narrow inspector");
    require(window.grabWindow().save(evidence.filePath("chat-narrow-quota.png")),
            "capture the real narrow composer and loaded quota");
    key(window, Qt::Key_Escape);
    require(waitUntil([&] { return !quotaPopup->property("visible").toBool() && selectedTab(2); }),
            "Escape closes quota without leaving Chat");
    {
        auto* preferences = window.property("preferences").value<UiPreferences*>();
        require(preferences, "access Deck appearance and language settings");
        const auto appearance = preferences->appearanceMode();
        const auto language = preferences->languageMode();
        const auto restore = qScopeGuard([&] {
            preferences->setLanguageMode(language);
            preferences->setAppearanceMode(appearance);
        });
        preferences->setAppearanceMode(2);
        preferences->setLanguageMode("zh_CN");
        click(window, model);
        auto* modelPopup = model.findChild<QObject*>("deckCodexChatModelPopup");
        require(modelPopup && waitUntil([&] { return modelPopup->property("opened").toBool(); })
                    && preferences->dark() && model.property("text") == "GPT-6.2 Sol Max"
                    && window.grabWindow().save(evidence.filePath("chat-narrow-dark-model.png")),
                "the model and English effort stay legible in the Chinese dark inspector");
        key(window, Qt::Key_Escape);
        require(waitUntil([&] { return !modelPopup->property("visible").toBool() && selectedTab(2); }),
                "Escape closes the dark model chooser without leaving Chat");
    }
    prompt.forceActiveFocus(Qt::OtherFocusReason);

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
    const bool offscreen = QGuiApplication::platformName() == "offscreen";
    QTemporaryFile dragFile(QDir::temp().filePath("Deck-drag-fixture-XXXXXX.png"));
    if (offscreen) {
        click(window, control(panel, "deckCodexChatAttach"));
        auto* choose = window.findChild<QQuickItem*>("deckCodexChatAttachFile");
        require(choose && waitUntil([&] { return choose->isVisible(); }), "paperclip exposes the file picker");
        click(window, *choose);
        auto* picker = window.findChild<QObject*>("deckCodexChatAttachmentDialog");
        require(picker && waitUntil([&] { return picker->property("visible").toBool(); }),
                "the chat file dialog opens at the chosen attachment command");
        evaluate(*picker, "close()");
        evaluate(prompt, "forceActiveFocus()");
        QImage screenshot(12, 8, QImage::Format_RGB32);
        screenshot.fill(QColor("#337788"));
        QGuiApplication::clipboard()->setImage(screenshot);
        key(window, Qt::Key_V, "v", Qt::ControlModifier);
        require(evaluate(panel, "attachments.length === 1 && !!attachments[0].clipboardUrl").toBool()
                    && prompt.property("text") == question,
                "pasting an image attaches a temporary snapshot without changing the question");
        auto* previewButton = visualChild(composer, "deckCodexChatAttachmentPreview");
        auto* previewThumbnail = visualChild(composer, "deckCodexChatAttachmentThumbnail");
        require(previewButton && previewThumbnail && waitUntil([&] {
            window.grabWindow();
            return previewThumbnail->property("status").toInt() == 1;
        }), "the actual pasted snapshot has a visible thumbnail");
        click(window, *previewButton);
        auto* attachmentPreview = window.findChild<QObject*>("cardKitLargePreview");
        auto* attachmentImage = window.findChild<QQuickItem*>("cardKitLargeImage");
        require(attachmentPreview && attachmentImage && waitUntil([&] {
            window.grabWindow();
            return attachmentPreview->property("opened").toBool() && attachmentImage->property("status").toInt() == 1;
        }) && attachmentImage->property("sourceSize").toSize() == screenshot.size(),
            "clicking a pasted thumbnail previews its original image in the Deck window");
        auto* previewClose = window.findChild<QQuickItem*>("cardKitPreviewClose");
        require(previewClose, "the attachment viewer has a close control");
        click(window, *previewClose);
        QGuiApplication::clipboard()->clear();
        require(dragFile.open() && screenshot.save(&dragFile, "PNG") && dragFile.flush(),
                "prepare a local image for the drag interaction");
        dragFile.close();
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(dragFile.fileName())});
        const auto position = composer.mapToScene(QPointF(composer.width() / 2, composer.height() / 2));
        QDragEnterEvent enter(position.toPoint(), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &enter);
        QDropEvent drop(position, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &drop);
        require(drop.isAccepted() && evaluate(panel, "attachments.length === 2").toBool(),
                "dropping a local file into the composer queues it as an attachment");
    }
    click(window, send);
    require(
        transport.busy() && transport.prompt == question
            && prompt.property("text").toString().isEmpty(),
        "the visible Send button delivers the scoped question and clears the composer"
    );
    if (offscreen) {
        const auto files = deck_codex::chatAttachments(transport.attachments);
        const auto input = deck_codex::readChatAttachments(files, true);
        require(files.size() == 2 && input.items.size() == 2
                    && input.items.first().toObject().value("type") == "image"
                    && input.items.last().toObject().value("type") == "image",
                "pasted and dragged images reach the same bounded image decoder as selected files");
    }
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
<g id="header"><rect id="header-border" x="14" y="14" width="602" height="60" fill="#E0BA86" stroke="#202020"/></g>
<defs><clipPath id="art-clip"><rect x="35" y="35" width="560" height="610"/></clipPath></defs>
<g id="artwork-layer"><image id="artwork" x="35" y="35" width="560" height="610" preserveAspectRatio="xMidYMid meet" clip-path="url(#art-clip)"/></g>
<text id="name" x="35" y="720" font-size="40" fill="#202020">Sample</text>
<desc id="deck-visibility">{"schema":"deck.svg-visibility/1","switches":[{"field":"attribute","cases":[{"value":"Vaccine","show":["shield-mark"]},{"value":"Data","show":["grid-mark"]},{"value":"Virus","show":["virus-mark"]}],"otherwise":["empty-mark"]}]}</desc>
<g id="shield-mark" display="none"><path d="M510 670H560V695L535 715L510 695Z" fill="#FFFFFF"/></g>
<g id="grid-mark" display="none"><rect x="510" y="670" width="20" height="20" fill="#FFFFFF"/></g>
<g id="virus-mark" display="none"><path d="M510 670L560 674L535 715Z" fill="#FFFFFF"/></g>
<circle id="empty-mark" display="none" cx="535" cy="690" r="16" fill="#FFFFFF"/>
<text id="attribute" x="420" y="755" font-size="25" fill="#202020">Vaccine</text>
</svg>)svg"
    );
    QImage art(64, 64, QImage::Format_RGB32);
    art.fill(QColor("#305578"));
    require(art.save(directory.filePath("artifact.png")), "isolated synthetic template artwork");
    QImage peerArt(640, 320, QImage::Format_RGB32);
    peerArt.fill(QColor("#247E51"));
    require(peerArt.save(directory.filePath("peer-art.png")), "distinct artwork on the unselected reference card");
    const auto manifest = directory.filePath("cards.json");
    write(
        manifest,
        R"json({"schema":"deck.template-project/1","name":"Pocket field notes","template":"chat-frame.svg",
"palettes":{"Dune":{"#E0BA86":"#EACC99"}},"cards":[{"id":"a","artwork":"artifact.png","palette":"Dune","fields":{"name":"Marsh lamp","attribute":"Vaccine"}},
{"id":"b","artwork":"peer-art.png","palette":"Dune","fields":{"name":"Reed owl","attribute":"Data"}}]})json"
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
            return evaluate(workbench, "!!templateMetadata.colors && templateMetadata.visibility.length === 1").toBool();
        }),
        "current template preview exposes its exact SVG colors and conditional choices"
    );
    const auto baseline = cards.draft();
    const auto artwork = card(cards, "a").value("artwork");
    const auto untouchedConditionalPeer = card(cards, "b");
    require(!artwork.toMap().isEmpty(), "template fixture carries a material pin");
    const auto showsMark = [&](const char* id) {
        return evaluate(workbench, QString("browseDraftCurrent && previewSnapshot.selected_card_id === 'a' && String(previewSnapshot.svg || '').includes('id=\"%1\"')").arg(id)).toBool();
    };
    require(waitUntil([&] { return showsMark("shield-mark"); }), "the initial field selects the shield in the actual card preview");
    auto& attributeChoice = control(workbench, "cardTemplateChoices-attribute");
    require(attributeChoice.isVisible() && attributeChoice.isEnabled(), "conditional fields expose their choices in the content inspector");
    click(window, attributeChoice);
    require(waitUntil([&] {
                auto* item = visualChild(*window.contentItem(), "cardTemplateChoice-attribute-Virus");
                return attributeChoice.property("pickerOpened").toBool() && item && item->isVisible();
            }), "the field choice menu offers the exact authored case values");
    require(window.grabWindow().save(directory.filePath("conditional-field-picker.png")), "conditional field choice visual evidence");
    click(window, control(*window.contentItem(), "cardTemplateChoice-attribute-Virus"));
    require(waitUntil([&] { return evaluate(workbench, "currentCard.template_fields.attribute").toString() == "Virus"; }),
            "choosing an authored case updates the editable field");
    require(evaluate(workbench, "flush()").toBool()
                && card(cards, "a").value("template_fields").toMap().value("attribute") == "Virus"
                && card(cards, "a").value("palette") == "Dune" && card(cards, "b") == untouchedConditionalPeer,
            "choosing a field value saves only that field and preserves the palette and peer card");
    require(waitUntil([&] { return showsMark("virus-mark"); }) && !showsMark("shield-mark"),
            "the saved manual field selection switches the vector graphic independently of palette");
    require(evaluate(workbench, "restoreDraft(false)").toBool() && cards.draft() == baseline,
            "undo restores the manual conditional field selection");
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
            && templateScope.value("visibility").toList().size() == 1
            && templateScope.value("visibility").toList().first().toMap().value("field") == "attribute"
            && templateScope.value("visibility").toList().first().toMap().value("cases").toList().size() == 3
            && transport.developerInstructions.contains("field-driven icon")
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

    require(evaluate(actions, "submit('Change the lamp attribute to Data.', 'current', [], [])").toBool(),
            "send scoped conditional graphic change through chat");
    transport.complete(QJsonArray{QJsonObject{
        {"type", "edit_cards"}, {"card_ids", QJsonArray{"a"}}, {"fields", QJsonArray{}},
        {"template_fields", QJsonArray{QJsonObject{{"slot", "attribute"}, {"value", "Data"}}}},
        {"quantity", QJsonValue::Null}
    }});
    require(waitUntil([&] { return showsMark("grid-mark"); }) && !showsMark("shield-mark")
                && card(cards, "a").value("template_fields").toMap().value("attribute") == "Data"
                && card(cards, "a").value("palette") == "Dune"
                && card(cards, "a").value("artwork") == artwork && card(cards, "b") == untouchedConditionalPeer,
            "the AI response changes the bound field, draw and nothing outside the scoped card");
    require(evaluate(actions, "submit('Undo the attribute change.', 'current', [], [])").toBool(), "send conditional field undo");
    transport.complete(QJsonArray{action("undo")});
    require(cards.draft() == baseline && waitUntil([&] { return showsMark("shield-mark"); }),
            "AI undo restores the prior field and vector graphic");

    require(evaluate(actions, "submit('Remove the inner border and round the top corners of the shared frame header.', 'current', [], [])").toBool(),
            "request shared frame geometry through a current-card conversation");
    const auto frameRead = transport.tool("read_deck", {{"section", "frame"}, {"query", "header"}, {"start", 0}});
    const auto geometry = frameRead.value("frame").toObject();
    int header = -1;
    for (const auto& value : geometry.value("elements").toArray()) {
        const auto node = value.toObject();
        if (node.value("svg").toString().contains("header-border")) header = node.value("element").toInt();
    }
    require(header >= 0 && frameRead.value("ok").toBool() && transport.context.value("scope") == "current"
                && !transport.context.value("template").toMap().contains("frame_geometry")
                && geometry.value("truncated").toBool()
                && !QJsonDocument::fromVariant(geometry).toJson().contains("M510 670L560"),
            "the frame request exposes the header without sending unrelated decorative paths");
    const auto rounded = QStringLiteral(R"svg(<path id="header-border" d="M14 74 V34 Q14 14 34 14 H596 Q616 14 616 34 V74 Z" fill="#E0BA86" stroke="none"/>)svg");
    const auto proposed = transport.edit(QJsonArray{QJsonObject{{"type", "edit_shared_frame"},
        {"patches", QJsonArray{QJsonObject{{"element", header}, {"svg", rounded}}}},
        {"summary", "Rounded the header's top corners and removed the inset stroke."}}});
    require(proposed.value("ok").toBool() && cards.draft() == baseline, "the model dispatches a read and an edit tool without saving prematurely");
    transport.complete({}, "Frame edit ready to review.");
    require(lastMessage(actions).value("frame").toBool() && cards.draft() == baseline
                && evaluate(actions, "frameCanApply(messages[messages.length - 1])").toBool(),
            "a native candidate is reviewable and leaves the saved draft unchanged");
    require(evaluate(actions, "applyFrame(messages[messages.length - 1])").toBool()
                && cards.draft() != baseline && card(cards, "b") == untouchedConditionalPeer
                && card(cards, "a").value("artwork") == artwork,
            "apply the reviewed shared frame once while preserving both cards and their artwork");
    require(waitUntil([&] { return evaluate(workbench, "browseDraftCurrent && String(previewSnapshot.svg || '').includes('Q14 14 34 14')").toBool(); }),
            "the new front curve appears in the regular card preview");
    const auto roundedDraft = cards.draft();
    auto& panel = control(workbench, "deckCodexChatPanel");
    auto& history = control(panel, "deckCodexChatMessages");
    evaluate(workbench, "focusCodexChat()");
    require(waitUntil([&] { return panel.isVisible(); }), "show the crop conversation in the workbench");
    auto* preferences = window.property("preferences").value<UiPreferences*>();
    require(preferences && !preferences->autoSaveVersions(), "start the crop test with automatic versions off");
    preferences->setAutoSaveVersions(true);
    const auto automaticSave = qScopeGuard([&] { preferences->setAutoSaveVersions(false); });
    require(evaluate(actions, "submit('哦，那里面的图怎么贴到边缘？那圈线还在，怎么解决？', 'current', [], [])").toBool(),
            "send the natural follow-up that previously received advice only");
    const auto draftGeneration = cards.draftGeneration();
    cards.invalidateReview();
    require(cards.draft() == roundedDraft && cards.draftGeneration() == draftGeneration
                && !workbench.property("automaticSaveReady").toBool()
                && evaluate(workbench, "revealCard('b') && openProjectSettings()").toBool(),
            "review cache invalidation, browsing and a read-only dialog leave the in-flight saved draft intact");
    const auto artRead = transport.tool("read_deck", {{"section", "frame"}, {"query", "artwork"}, {"start", 0}});
    const auto sourceRead = transport.tool("read_deck", {{"section", "frame_source"}, {"query", ""}, {"start", 0}});
    const auto fragments = artRead.value("frame").toObject().value("elements").toArray();
    int artSlot = -1;
    for (const auto& value : fragments) {
        const auto node = value.toObject();
        if (node.value("svg").toString().contains(R"(id="artwork")")) artSlot = node.value("element").toInt();
    }
    require(artRead.value("ok").toBool() && sourceRead.value("ok").toBool() && artSlot >= 0,
            "the read tool exposes the actual bound image slot and can page the source at the exact draft");
    const auto crop = transport.edit(QJsonArray{QJsonObject{{"type", "edit_shared_frame"},
        {"patches", QJsonArray{
            QJsonObject{{"element", artSlot}, {"svg", R"svg(<image id="artwork" x="6" y="14" width="618" height="631" preserveAspectRatio="xMidYMid slice" clip-path="url(#art-clip)"/>)svg"}},
            QJsonObject{{"before", R"svg(<clipPath id="art-clip"><rect x="35" y="35" width="560" height="610"/></clipPath>)svg"},
                        {"after", R"svg(<clipPath id="art-clip"><rect x="6" y="14" width="618" height="631"/></clipPath>)svg"}}
        }}, {"summary", "Extend the illustration and its clip together."}}});
    require(crop.value("ok").toBool() && cards.draft() == roundedDraft,
            "Deck validates a combined clip and illustration viewport proposal before applying");
    transport.complete({}, "Crop ready to review.");
    require(lastMessage(actions).value("frame").toBool() && cards.draft() == roundedDraft,
            "the original shared frame yields a reviewable candidate even from another card and a temporary dialog");
    auto* projectSettings = window.findChild<QObject*>("deckProjectSettingsDialog");
    require(projectSettings && QMetaObject::invokeMethod(projectSettings, "close")
                && waitUntil([&] { return !projectSettings->property("visible").toBool(); }),
            "return to the ready crop candidate");
    require(!workbench.property("automaticSaveReady").toBool() && !cards.versionSaving(),
            "automatic version saving waits for the outstanding crop decision");
    require(evaluate(workbench, "revealCard('a')").toBool(), "inspect the original reference card again");
    QQuickItem* applyCrop = nullptr;
    require(waitUntil([&] {
        auto* row = evaluate(history, "itemAtIndex(count - 1)").value<QQuickItem*>();
        applyCrop = row ? visualChild(*row, "deckCodexChatApplyFrame") : nullptr;
        return applyCrop && applyCrop->isVisible() && applyCrop->isEnabled()
            && bounds(history).contains(bounds(*applyCrop).center());
    }), "the crop candidate exposes its confirmation button in the active conversation");
    click(window, *applyCrop);
    require(waitUntil([&] {
        return card(cards, "a").value("artwork") == artwork && card(cards, "b") == untouchedConditionalPeer
            && evaluate(workbench, "browseDraftCurrent && String(previewSnapshot.svg || '').includes('width=\"618\"')").toBool();
    }),
            "the ordinary renderer shows the new viewport and both exact artwork pins are retained");
    require(evaluate(workbench, "restoreDraft(false)").toBool() && cards.draft() == roundedDraft
                && evaluate(workbench, "restoreDraft(false)").toBool() && cards.draft() == baseline,
            "the crop and top corner edits undo separately");
    preferences->setAutoSaveVersions(false);

    require(evaluate(actions, "submit('Remove that other card.', 'current', [], [])").toBool(), "capture current-card scope");
    const auto draftAction = [](const QJsonArray& changes) {
        return QJsonArray{QJsonObject{{"type", "edit_card_set"},
            {"changes_json", QString::fromUtf8(QJsonDocument(changes).toJson(QJsonDocument::Compact))}}};
    };
    const auto remove = QJsonObject{{"op", "remove"}, {"card_ids", QJsonArray{"b"}}};
    require(!transport.edit(draftAction({remove})).value("ok").toBool() && cards.draft() == baseline,
            "the editor tool cannot remove a card outside the captured scope");
    transport.complete({}, "Select the intended card first.");
    require(evaluate(actions, "submit('Rename this set, copy the first card and move the second to the front.', 'all', [], [])").toBool(),
            "capture the whole set for general editing");
    const auto draftPlan = transport.edit(draftAction({
            QJsonObject{{"op", "set"}, {"card_ids", QJsonArray{}}, {"path", QJsonArray{"name"}}, {"value", "Wetland archive"}},
            QJsonObject{{"op", "duplicate"}, {"card_ids", QJsonArray{"a"}}},
            QJsonObject{{"op", "move"}, {"card_ids", QJsonArray{"b"}}, {"before", "a"}}
        }));
    if (!draftPlan.value("ok").toBool())
        throw std::runtime_error("Card set tool rejected the fixture: " + draftPlan.value("error").toString().toStdString());
    require(cards.draft() == baseline, "one validated plan covers set fields, duplication and reordering without saving");
    transport.complete({}, "Draft edits ready to review.");
    require(evaluate(actions, "applyDraftEdit(messages[messages.length - 1])").toBool(), "confirm the set transaction");
    const auto edited = cards.draft().value("composition").toMap();
    const auto editedCards = edited.value("cards").toList();
    require(edited.value("name") == "Wetland archive" && editedCards.size() == 3
                && editedCards.at(0).toMap().value("id") == "b" && card(cards, "a").value("artwork") == artwork
                && editedCards.at(2).toMap().value("artwork") == artwork,
            "the shared draft service saves the reviewed batch and allocates an exact new card identity");
    require(evaluate(workbench, "restoreDraft(false)").toBool() && cards.draft() == baseline,
            "the whole batch is one undo entry");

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
    require(
        codex && !window.findChild<QObject*>("deckCodexArtworkDialog"),
        "the workspace handles Codex artwork through the conversation"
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
            && codex->chatRequestId().isEmpty(),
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
                && QSvgRenderer(codex->cardSource().toLocalFile()).isValid(),
            "chat generates an in-frame candidate while leaving the draft, version and "
            "material catalog untouched"
        );
    };
    require(evaluate(actions, "submit('Redraw this card in the style of the reed owl.', 'current', [], [])").toBool(),
            "request a visual comparison in the current-card scope");
    require(!QJsonDocument::fromVariant(transport.context).toJson().contains("Reed owl"),
            "other cards are not included in the initial prompt");
    const auto index = transport.tool("read_deck", {{"section", "cards"}, {"query", ""}, {"start", 0}})
                           .value("cards").toArray();
    require(index.size() == 2 && index.at(1).toObject().value("id") == "b"
                && index.at(1).toObject().value("can_edit") == false && !index.at(1).toObject().contains("layout"),
            "the compact index finds an unselected card without including its full data");
    const auto detail = transport.tool("read_deck", {{"section", "cards"}, {"query", "Reed owl"}, {"start", 0}})
                            .value("cards").toArray();
    require(detail.size() == 1 && detail.at(0).toObject().value("name") == "Reed owl"
                && detail.at(0).toObject().value("has_artwork") == true,
            "search by card title returns exact peer details");
    auto styled = artworkPlan("a", "chat use deck style", "current");
    styled.insert("style_card_ids", QJsonArray{"b"});
    require(!transport.edit(QJsonArray{styled}).value("ok").toBool(),
            "the artwork plan cannot cite an unresolved style image");
    const auto bound = transport.tool("read_deck", {{"section", "artwork"},
        {"query", QJsonArray{"Reed owl"}}, {"start", 0}, {"reference_only", true}});
    require(bound.value("ok").toBool() && !bound.contains("preview_images")
                && bound.value("cards").toArray().at(0).toObject().value("reference_ready") == true,
            "resolve an exact style reference without adding a preview to chat");
    require(!transport.edit(draftAction({remove})).value("ok").toBool()
                && transport.edit(QJsonArray{styled}).value("ok").toBool(),
            "staging can use the resolved style without seeing it and remains scoped to the target");
    const auto peerRead = QJsonObject{{"section", "artwork"},
        {"query", QJsonArray{"Reed owl", "a", "Unknown card"}}, {"start", 0}};
    const auto artworkRead = transport.tool("read_deck", peerRead);
    const auto returnedCards = artworkRead.value("cards").toArray();
    const auto previews = artworkRead.value("preview_images").toArray();
    require(artworkRead.value("ok").toBool() && returnedCards.size() == 3 && previews.size() == 2
                && returnedCards.at(0).toObject().value("id") == "b" && returnedCards.at(0).toObject().value("image") == 1
                && returnedCards.at(1).toObject().value("id") == "a" && returnedCards.at(1).toObject().value("image") == 2
                && returnedCards.at(2).toObject().contains("error"),
            "one call resolves exact names and IDs in image order, with a result for an unknown name");
    const auto preview = previews.at(0).toString();
    const auto styleBytes = QByteArray::fromBase64(preview.section(',', 1).toLatin1());
    const auto peerImage = QImage::fromData(styleBytes, "JPEG");
    require(preview.startsWith("data:image/jpeg;base64,") && preview.size() <= 16 * 1024
                && peerImage.size() == QSize(320, 160)
                && peerImage.pixelColor(256, 128).green() > 120 && peerImage.pixelColor(256, 128).red() < 45
                && workbench.property("selectedCardId") == "a" && cards.draft() == baseline,
            "the tool returns the exact peer artwork at preview size without changing the selected card or draft");
    require(!transport.tool("read_deck", peerRead).contains("preview_images"),
            "duplicate reads do not resend pixels");
    const auto pinnedStyle = codex->stylePreview("b", baseline.value("draft_digest").toString());
    const auto generatorBytes = QByteArray::fromBase64(pinnedStyle.section(',', 1).toLatin1());
    require(QImage::fromData(generatorBytes, "JPEG").size() == QSize(512, 256),
            "the generator keeps the larger reference resolved from the exact artwork pin");
    write(directory.filePath("peer-style-preview.jpg"), generatorBytes);
    transport.complete({}, "Using the reed owl's colors and linework as a reference.");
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
    const auto staleArtwork = codex->chatRequestId();
    submitArtwork();
    require(codex->chatRequestId().isEmpty() && !codex->ready(),
            "the next request clears an obsolete preview before starting the model turn");
    transport.complete(QJsonArray{artworkPlan("a", brief, "none")});
    expectCandidate();
    require(codex->chatRequestId() != staleArtwork, "a stale preview cannot block a fresh generation");
    const auto firstPreview = codex->imageSource();
    submitArtwork();
    require(transport.context.value("artwork_pending_review").toMap().value("card_id") == "a",
            "the next model turn knows exactly which card has a pending review");
    transport.complete(QJsonArray{artworkPlan("a", "Paint a second view of the marsh lamp.", "none")});
    expectCandidate();
    require(codex->imageSource() != firstPreview,
            "regenerating the same card replaces its unaccepted preview without changing the draft");
    click(window, *waitArtworkControl("deckCodexChatArtworkDiscard", true));
    require(
        !codex->ready() && cards.draft() == baseline && backend.artifacts() == materials,
        "Keep current discards the regenerated candidate without updating the project"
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
    evaluate(workbench, "revealCard('a')");
    require(evaluate(actions, QStringLiteral("submit('Place this attachment as the actual art.', 'current', [], %1)")
                .arg(QString::fromUtf8(attached))).toBool(), "capture a raster to use without generation");
    require(transport.edit(QJsonArray{QJsonObject{{"type", "use_attached_artwork"}, {"card_id", "a"}}})
                .value("ok").toBool(), "the tool accepts a direct attachment replacement plan");
    transport.complete({}, "The attachment is ready to preview.");
    require(waitUntil([&] { return codex->ready(); }) && cards.draft() == baseline,
            "the exact attachment is previewed without changing the draft or generating an image");
    const QImage direct(codex->imageSource().toLocalFile());
    require(direct.size() == replacement.size() && direct.pixelColor(0, 0) == replacement.pixelColor(0, 0),
            "the candidate is the attached artwork itself");
    click(window, *waitArtworkControl("deckCodexChatArtworkApply", true));
    require(card(cards, "a").value("artwork") != artwork && card(cards, "b") == untouched,
            "adopting the attachment uses the same material intake and only changes its target");
    require(evaluate(workbench, "restoreDraft(false)").toBool() && cards.draft() == baseline,
            "undo restores the original attached image pin");
    const auto illustrated = [](const QString& name, const QString& description) {
        return QJsonObject{
            {"fields", QJsonArray{QJsonObject{{"field", "art_prompt"}, {"value", description}}}},
            {"template_fields", QJsonArray{QJsonObject{{"slot", "name"}, {"value", name}}}},
            {"quantity", 1}, {"layout_mode", QJsonValue::Null}
        };
    };
    const auto originalCount = cards.draft().value("composition").toMap().value("cards").toList().size();
    require(evaluate(actions, "submit('Add two illustrated nature cards.', 'current', [], [])").toBool(),
            "one visible chat flow can request cards together with their artwork");
    require(transport.edit(QJsonArray{QJsonObject{
        {"type", "add_illustrated_cards"}, {"fill_blank", false}, {"reference", "none"},
        {"cards", QJsonArray{illustrated("Fog Lichen", "Paint a lichen on a foggy log."),
                             illustrated("Dune Shell", "Paint one shell on pale sand.")}}
    }}).value("ok").toBool() && cards.draft() == baseline, "the new-card and artwork plan validates before saving");
    transport.complete({}, "The two illustrated card drafts are ready.");
    const auto afterCreation = cards.draft().value("composition").toMap().value("cards").toList();
    require(afterCreation.size() == originalCount + 2 && waitUntil([&] { return codex->ready(); }),
            "saving the two cards starts the first reviewable illustration without another prompt");
    const auto firstCreatedId = afterCreation[originalCount].toMap().value("id").toString();
    const auto lastCreatedId = afterCreation.last().toMap().value("id").toString();
    require(evaluate(actions, "applyArtwork(messages.find(ownsArtwork))").toBool()
                && waitUntil([&] { return codex->ready(); })
                && !card(cards, firstCreatedId).value("artwork").toMap().isEmpty()
                && card(cards, lastCreatedId).value("artwork").toMap().isEmpty(),
            "using the first candidate saves that exact card and starts the next illustration");
    require(evaluate(actions, "applyArtwork(messages.find(ownsArtwork))").toBool()
                && !card(cards, lastCreatedId).value("artwork").toMap().isEmpty()
                && card(cards, "a").value("artwork") == artwork && card(cards, "b") == untouched,
            "both newly generated images are adopted without touching either existing card");
    require(evaluate(workbench, "restoreDraft(false) && restoreDraft(false) && restoreDraft(false)").toBool()
                && cards.draft() == baseline,
            "the candidate applications and card addition remain reviewable and undoable");
#endif
    const auto beforeIndex = cards.draft();
    require(evaluate(workbench, R"js((function () {
        const next = copy(composition)
        for (let index = 0; index < 10; ++index) {
            const card = copy(next.cards[0])
            card.id = "context-card-" + index
            card.art_prompt = "An extended illustration description for this card. ".repeat(32)
            next.cards.push(card)
        }
        return saveEdit(next)
    })())js").toBool(), "prepare a larger set with long per-card descriptions");
    require(evaluate(actions, "submit('Check which cards are here.', 'all', [], [])").toBool(),
            "open a whole-set turn with the larger local fixture");
    const auto indexRows = transport.context.value("cards").toList();
    const auto indexed = std::find_if(indexRows.cbegin(), indexRows.cend(), [](const QVariant& value) {
        return value.toMap().value("id") == "context-card-7";
    });
    require(transport.context.value("card_index").toBool() && indexed != indexRows.cend()
                && !indexed->toMap().contains("fields"),
            "a large scope keeps every card identity without repeating all card text");
    const auto onDemand = transport.tool("read_deck", {{"section", "cards"}, {"query", "context-card-7"}, {"start", 0}});
    require(onDemand.value("ok").toBool()
                && onDemand.value("cards").toArray().at(0).toObject().value("art_prompt").toString().size() > 1000,
            "the model can retrieve the exact long card details on demand");
    transport.complete({}, "The card index is ready.");
    require(evaluate(workbench, "restoreDraft(false)").toBool() && cards.draft() == beforeIndex,
            "restore the dataset after testing the compact model context");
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
    verifyInspectorChat(*scene, *workbench, panel, catalog, *actions, transport, scratch);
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
    verifyContextBudget(*actions);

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
    evaluate(panel, "setCardSelected('c', false)");
    transport.complete(QJsonArray{copy});
    require(
        cards.draft() == base && lastMessage(*actions).value("role") == "error"
            && lastMessage(*actions).value("text").toString().contains("selection changed"),
        "a delayed batch cannot edit a card deselected while the reply was pending"
    );
    evaluate(panel, "addCards(['c'])");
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
    const auto editGeneration = cards.draftGeneration();
    require(
        evaluate(*workbench, "setCardField('title','Temporary title',true) && restoreDraft(false)")
                .toBool()
            && cards.draft() == base && cards.reviewGeneration() > generation
            && cards.draftGeneration() > editGeneration,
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

    verifySharedBack(*workbench, *actions, transport, cards, backend, scratch);
    const QJsonArray printPlan{printAction()};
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
    const auto draftBeforeInvalid = cards.draft();
    const auto rejectRearOption = [&](const char* key, const QJsonValue& value, bool rear = true) {
        auto invalid = printAction(rear ? "duplex" : "fronts");
        if (value.isUndefined())
            invalid.remove(key);
        else
            invalid[key] = value;
        require(
            evaluate(*actions, "submit('Check the print settings.', 'all', [], [])").toBool(),
            "send a proposed print option for validation"
        );
        transport.complete(QJsonArray{invalid});
        require(
            lastMessage(*actions).value("role") == "error"
                && evaluate(*workbench, "cardPrint.version") == printVersion
                && cards.draft() == draftBeforeInvalid && cards.source() == source,
            "reject invalid or contradictory rear settings before starting native print preflight"
        );
    };
    rejectRearOption("back_bleed_mm", -0.001);
    rejectRearOption("back_bleed_mm", 3.001);
    rejectRearOption("back_bleed_mm", 1.2345);
    rejectRearOption("back_bleed_mm", "1.5");
    rejectRearOption("back_bleed_mm", QJsonValue::Undefined);
    rejectRearOption("back_bleed_mm", 1, false);
    rejectRearOption("back_offset_x_mm", -10.001);
    rejectRearOption("back_offset_y_mm", 0.0001);
    rejectRearOption("flip_edge", "middle");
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
    auto duplexPlan = printAction("duplex");
    sendWholeSelection();
    transport.complete(QJsonArray{duplexPlan});
    require(
        waitUntil([&] { return !actions->property("working").toBool(); })
            && lastMessage(*actions).value("text").toString().contains("Manual note · Add artwork")
            && evaluate(*workbench, "cardPrint.version") == printVersion,
        "double-sided checks include the scoped front content"
    );
    auto backsPlan = printAction("backs");
    sendWholeSelection(true);
    transport.complete(QJsonArray{backsPlan});
    require(
        waitUntil([&] { return !actions->property("working").toBool(); })
            && lastMessage(*actions).value("text").toString().contains("backs only")
            && lastMessage(*actions).value("text").toString().contains("Back bleed 1 mm")
            && printReceipt(*actions).value("back_bleed_mm") == 1
            && printReceipt(*actions).value("flip_edge") == "long"
            && printReceipt(*actions).value("back_offset_x_mm") == 0
            && printReceipt(*actions).value("back_offset_y_mm") == 0
            && lastMessage(*actions).value("role") == "assistant" && cards.draft() == incomplete,
        "backs-only preflight ignores incomplete fronts, keeps the draft and resolves rear defaults"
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
            && lastMessage(*actions).value("text") == "Stopped checking the cards.",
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
            && !printReceipt(*actions).contains("back_bleed_mm")
            && !printReceipt(*actions).contains("flip_edge")
            && !printReceipt(*actions).contains("back_offset_x_mm")
            && !printReceipt(*actions).contains("back_offset_y_mm") && cards.draft() == beforePrint
            && cards.source() == source && !cards.currentAccepted() && printDialog
            && !printDialog->property("visible").toBool()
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
                   "controller.plan.imposition.back_bleed_mm === 1 && backBleed === 1 && "
                   "controller.plan.total_copies === cardChoices.length + 3 && "
                   "!controller.exportedPdf.toString().length && !controller.running"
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
            "submit('Preview this card on A4, 3 by 2 duplex, short edge, zero bleed, X 0.2 Y "
            "-0.3.', "
            "'selected', ['b'], [])"
        )
            .toBool(),
        "preflight one selected card from the already accepted set"
    );
    duplexPlan["columns"] = 3;
    duplexPlan["rows"] = 2;
    duplexPlan["back_bleed_mm"] = 0;
    duplexPlan["flip_edge"] = "short";
    duplexPlan["back_offset_x_mm"] = 0.2;
    duplexPlan["back_offset_y_mm"] = -0.3;
    transport.complete(QJsonArray{duplexPlan});
    const auto zeroPrintId = transport.requestId;
    require(
        waitUntil([&] { return !actions->property("working").toBool(); })
            && lastMessage(*actions).value("text").toString().contains("Back bleed 0 mm")
            && printReceipt(*actions).value("back_bleed_mm") == 0
            && printReceipt(*actions).value("flip_edge") == "short"
            && printReceipt(*actions).value("back_offset_x_mm") == 0.2
            && printReceipt(*actions).value("back_offset_y_mm") == -0.3 && cards.source() == adopted
            && cards.draft() == acceptedDraft,
        "exact duplex preflight preserves explicit zero bleed, flip and signed offsets without "
        "adopting"
    );
    click(*scene, *waitForHistoryPreview(transport.requestId, "Print preview"));
    require(
        waitForPreview()
            && evaluate(
                   *printDialog,
                   "controller.plan.imposition.back_bleed_mm === 0 && backBleed === 0 && "
                   "controller.savedLayout(layoutIdentity).backBleed === 0 && flipEdge === 1 && "
                   "backOffsetX === 0.2 && backOffsetY === -0.3"
            )
                   .toBool(),
        "opening chat's zero-bleed preview keeps zero in both the displayed plan and remembered "
        "layout"
    );
    evaluate(*printDialog, "closeLayout()");

    require(
        evaluate(*actions, "submit('改为 1.5 毫米', 'selected', ['b'], [])").toBool(),
        "a natural same-target follow-up after the successful zero-bleed check"
    );
    const auto earlierPrint = recentAction(transport, "print_preflight");
    const auto earlierIntent = earlierPrint.value("intent").toList().value(0).toMap();
    require(
        earlierPrint.value("request_id") == zeroPrintId && earlierPrint.value("status") == "current"
            && earlierIntent.value("scope") == "single" && earlierIntent.value("paper") == "a4"
            && earlierIntent.value("columns") == 3 && earlierIntent.value("rows") == 2
            && earlierIntent.value("sides") == "duplex" && earlierIntent.value("back_bleed_mm") == 0
            && earlierIntent.value("flip_edge") == "short"
            && earlierIntent.value("back_offset_x_mm") == 0.2
            && earlierIntent.value("back_offset_y_mm") == -0.3
            && transport.context.value("previous_execution").toMap().value("status") == "checked",
        "the model gets the exact previous checked scope, grid, sides and resolved registration "
        "settings"
    );
    duplexPlan["back_bleed_mm"] = 1.5;
    transport.complete(QJsonArray{duplexPlan});
    require(
        waitUntil([&] { return !actions->property("working").toBool(); })
            && lastMessage(*actions).value("text").toString().contains("Back bleed 1.5 mm")
            && lastMessage(*actions).value("text").toString().contains("Short edge")
            && lastMessage(*actions).value("text").toString().contains("X 0.2 mm, Y -0.3 mm")
            && printReceipt(*actions).value("back_bleed_mm") == 1.5 && cards.source() == adopted
            && cards.draft() == acceptedDraft,
        "follow-up reports the newly checked amount and unchanged alignment"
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
                   "controller.plan.imposition.back_bleed_mm === 1.5 && backBleed === 1.5 && "
                   "controller.plan.imposition.flip_edge === 'short' && flipEdge === 1 && "
                   "controller.plan.imposition.back_offset_x_mm === 0.2 && backOffsetX === 0.2 && "
                   "controller.plan.imposition.back_offset_y_mm === -0.3 && backOffsetY === -0.3 "
                   "&& "
                   "controller.savedLayout(layoutIdentity).backBleed === 1.5 && "
                   "controller.savedLayout(layoutIdentity).backOffsetX === 0.2 && "
                   "controller.savedLayout(layoutIdentity).backOffsetY === -0.3 && "
                   "!controller.exportedPdf.toString().length && !controller.running"
            )
                   .toBool(),
        "the single-card preview uses the newly checked bleed, exact target, copies and signed "
        "registration"
    );
    evaluate(*printDialog, "closeLayout()");

    require(
        evaluate(*workbench, "setCardField('title','New draft after print check',true)").toBool()
            && evaluate(*actions, "submit('Keep the last print settings?', 'selected', ['b'], [])")
                   .toBool(),
        "follow up after a saved draft edit"
    );
    const auto stalePrint = recentAction(transport, "print_preflight");
    require(
        stalePrint.value("status") == "changed_since" && !stalePrint.contains("intent"),
        "the prior print job is no longer a verified intent for the changed draft"
    );
    transport.complete({}, "The draft needs a new print check.");
    require(
        evaluate(*workbench, "restoreDraft(false)").toBool(),
        "restore the accepted draft after the staleness check"
    );

    require(
        evaluate(*actions, "submit('Is the sheet ready?', 'all', [], [])").toBool()
            && recentAction(transport, "print_preflight").isEmpty(),
        "start a different-scope reply without carrying the single-card print intent"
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
    const auto creationId = transport.requestId;
    const auto creationConversation = transport.context.value("conversation_id");
    const auto creationScope = transport.context.value("conversation_scope");
    require(
        evaluate(*actions, "submit('What did Deck save here?', 'current', [], [])").toBool(),
        "continue on the original starter card after creating a set"
    );
    const auto creationExecution = transport.context.value("previous_execution").toMap();
    require(
        !creationConversation.toString().isEmpty()
            && transport.context.value("conversation_id") == creationConversation
            && transport.context.value("conversation_scope") == creationScope
            && transport.context.value("previous_turn_id") == creationId
            && creationExecution.value("status") == "applied"
            && creationExecution.value("card_ids").toList() == QVariantList{QString("card-1")},
        "the original starter keeps native continuity and receives only its own executed effect"
    );
    transport.complete({}, "The starter now contains the moon seed.");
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

    verifyDurableConversation(
        *scene,
        *workbench,
        *actions,
        transport,
        cards,
        backend,
        documents,
        scratch
    );
    verifyTemplate(*scene, *workbench, *actions, transport, cards, backend, documents, scratch);
    evaluate(*actions, "clear()");
    return QJsonObject{
        {"inspector_tabs_and_fixed_card_geometry", true},
        {"narrow_composer_controls", true},
        {"composer_quota_popup", true},
        {"chat_composer_keys", true},
        {"draft_scope_and_card_navigation", true},
        {"bounded_scoped_context", true},
        {"scrollable_history_and_fixed_composer", true},
        {"atomic_edits", true},
        {"scopes_and_staleness", true},
        {"undos", true},
        {"structured_reply_wire", true},
        {"creation", true},
        {"shared_back_chat", true},
        {"durable_project_conversation", true},
        {"reopened_chat_pdf", true},
        {"conversation_cas_conflict", true},
        {"exact_face_attachment", true},
        {"read_only_print_preflight", true},
        {"rear_print_options_chat", true},
        {"native_print_preview", true},
        {"svg_bindings_and_artwork", true},
#if defined(Q_OS_UNIX)
        {"artwork_preview_dialog", true},
        {"scoped_artwork_style_references", true},
#endif
    };
}
} // namespace card_chat_workflow_smoke

#include "card_chat_workflow_smoke.moc"
