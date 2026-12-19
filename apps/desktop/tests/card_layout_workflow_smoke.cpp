//! End-to-end authoring and physical front/back pairing through the packaged application.
#include "card_layout_workflow_smoke.hpp"
#include "card_kit_controller.hpp"
#include "card_layout_preset_store.hpp"
#include "card_layout_preset_store_smoke.hpp"
#include "card_print_controller.hpp"
#include "card_print_export.hpp"
#include "deck_cli_client.hpp"
#include "deck_document_controller.hpp"
#include "desktop_backend.hpp"
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QQmlEngine>
#include <QQmlExpression>
#include <QQuickWindow>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace {
void require(bool value, const char* message) {
    if (!value)
        throw std::runtime_error(message);
}
void settle(int milliseconds = 20) {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}
bool waitForPrint(CardPrintController& printing, const CardKitController& cards) {
    QElapsedTimer timer;
    timer.start();
    while ((printing.preparing() || cards.reviewing() || cards.versionSaving()) && timer.elapsed() < 6000)
        settle();
    return printing.ready();
}
bool waitForPage(CardPrintController& printing, int index) {
    QElapsedTimer timer;
    timer.start();
    while (printing.loadingPage() && timer.elapsed() < 6000)
        settle();
    return !printing.loadingPage() && printing.pageIndex() == index
           && printing.pagePreviewError().isEmpty();
}
QVariant evaluate(QObject& owner, const QString& script, bool processEvents = true) {
    QQmlExpression expression(QQmlEngine::contextForObject(&owner), &owner, script);
    const auto result = expression.evaluate();
    if (expression.hasError())
        throw std::runtime_error(expression.error().toString().toStdString());
    if (processEvents)
        QCoreApplication::processEvents();
    return result;
}
void write(const QString& path, const QJsonObject& value) {
    QFile file(path);
    require(file.open(QIODevice::WriteOnly), "write layout workflow evidence");
    const auto bytes = QJsonDocument(value).toJson();
    require(file.write(bytes) == bytes.size(), "complete layout workflow evidence");
}
QString literal(const QString& value) {
    const auto json = QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(json.mid(1, json.size() - 2));
}
double previewScale(const card_print::Document& document) {
    return 1200. / std::max(document.sheet_mm.width(), document.sheet_mm.height());
}
QImage backInk(const card_print::Document& document) {
    auto artworkOnly = document;
    artworkOnly.pages[1].crop_marks.clear();
    return card_print::preview(artworkOnly, 1);
}
QColor sample(const QImage& image, const card_print::Document& document, QPointF millimetres) {
    const auto point = millimetres * previewScale(document);
    return image.pixelColor(int(std::floor(point.x())), int(std::floor(point.y())));
}
void verifySolidSeams(const card_print::Document& document, const QImage& image) {
    const auto& placements = document.pages[1].placements;
    const auto& upperRight = placements[0].rect_mm;
    const auto& upperLeft = placements[1].rect_mm;
    const auto& lowerRight = placements[2].rect_mm;
    const auto scale = previewScale(document);
    const int seamX = qRound((upperLeft.right() + upperRight.left()) / 2 * scale);
    const int seamY = qRound((upperRight.bottom() + lowerRight.top()) / 2 * scale);
    const int centerX = qRound(upperRight.center().x() * scale);
    const int centerY = qRound(upperRight.center().y() * scale);
    const QColor expected("#414141");
    for (int offset = -2; offset <= 2; ++offset) {
        const auto vertical = image.pixelColor(seamX + offset, centerY);
        const auto horizontal = image.pixelColor(centerX, seamY + offset);
        if (vertical != expected || horizontal != expected)
            throw std::runtime_error(
                QString("back seam at %1 mm: expected %2, vertical %3, horizontal %4")
                    .arg(document.back_bleed_mm)
                    .arg(expected.name(), vertical.name(), horizontal.name())
                    .toStdString()
            );
    }
}
} // namespace
QJsonObject card_layout_workflow_smoke::verify(
    QObject& root,
    DesktopBackend& backend,
    CardKitController& cards,
    CardPrintController& printing,
    DeckDocumentController& documents,
    const QString& directory
) {
    require(QDir().mkpath(directory), "layout workflow evidence directory");
    require(
        card_layout_preset_store_smoke::verify(QDir(directory).filePath("preset-store")),
        "personal presets persist and reject invalid or stale library writes"
    );
    auto* workspace = root.findChild<QObject*>("cardKitWorkspace");
    auto* dialog = root.findChild<QObject*>("cardPrintDialog");
    require(workspace && dialog, "real layout and sheet workspaces");
    require(
        documents.createProject(QUrl::fromLocalFile(directory), "Layout and duplex"),
        "isolated layout workflow project"
    );
    evaluate(*workspace, "openWorkspace('')");
    const auto kit = cards.draft().value("artifact_id").toString();
    QJsonObject composition{
        {"name", "Pairing · 正反面"},
        {"layout", QJsonObject{{"mode", "text"}}},
        {"back", QJsonObject{{"mode", "solid"}, {"color", "#313131"}}},
        {"cards",
         QJsonArray{
             QJsonObject{{"id", "a"}, {"title", "A"}, {"rules", "First · 第一"}, {"quantity", 1}},
             QJsonObject{{"id", "b"}, {"title", "B"}, {"rules", "Second · 第二"}, {"quantity", 1}},
             QJsonObject{{"id", "c"}, {"title", "C"}, {"rules", "Third · 第三"}, {"quantity", 1}}
         }}
    };
    require(
        cards.save(composition.toVariantMap()) && cards.review("a") && cards.accept(),
        "save and explicitly accept a shared card back"
    );
    const auto acceptedBeforeBatch = cards.source();
    evaluate(
        *workspace,
        "selectedCardId = 'a'; synchronize(); setCardField('layout', "
        "{mode:'text',text_scale_percent:130,text_offset_x_percent:2}); flush(); "
        "controller.showCard('a')"
    );
    require(
        evaluate(*workspace, "openPresetSave(true)").toBool(),
        "open save-resolved-layout dialog"
    );
    auto* saveDialog = root.findChild<QObject*>("cardPresetSaveDialog");
    auto* nameField = saveDialog ? saveDialog->findChild<QObject*>("cardPresetName") : nullptr;
    auto* library = root.property("layoutPresets").value<CardLayoutPresetStore*>();
    require(saveDialog && nameField && library, "actual preset saving UI and personal store");
    nameField->setProperty("text", "Native custom preset");
    require(evaluate(*saveDialog, "save()").toBool(), "save a named resolved layout from the UI");
    const auto preset = library->presets().last().toMap();
    require(
        preset.value("configuration").toMap().value("text_scale_percent").toInt() == 130,
        "preset captures the effective per-card layout"
    );
    const auto beforeBatch = cards.draft().value("composition").toMap();
    require(evaluate(*workspace, "openBatchLayout()").toBool(), "open real batch selector");
    auto* batchDialog = root.findChild<QObject*>("cardLayoutBatchDialog");
    require(batchDialog, "batch selector component");
    evaluate(
        *batchDialog,
        "selectAll(false); selectCard('b',true); selectCard('c',true); configuration = "
        "store.configuration("
            + literal(preset.value("id").toString()) + ")"
    );
    require(
        evaluate(
            *workspace,
            "applyLayoutToCards(layoutPresets.presets[layoutPresets.presets.length-1]."
            "configuration, ['b','c'], layoutContextIdentity())"
        )
            .toBool(),
        "apply the saved preset to two stable card IDs in one operation"
    );
    auto afterBatch = cards.draft().value("composition").toMap();
    const auto beforeCards = beforeBatch.value("cards").toList();
    const auto afterCards = afterBatch.value("cards").toList();
    require(
        beforeCards.size() == afterCards.size() && beforeCards[0] == afterCards[0]
            && cards.source() == acceptedBeforeBatch && !cards.currentAccepted(),
        "batch preserves the untargeted card and the accepted version"
    );
    for (int i = 1; i < afterCards.size(); ++i) {
        auto before = beforeCards[i].toMap();
        auto after = afterCards[i].toMap();
        require(
            after.value("layout").toMap() == preset.value("configuration").toMap(),
            "selected cards receive the complete saved configuration"
        );
        before.remove("layout");
        after.remove("layout");
        require(before == after, "batch retains IDs, text, quantities and material references");
    }
    require(
        evaluate(*workspace, "undoLayoutBatch()").toBool()
            && cards.draft().value("composition").toMap() == beforeBatch,
        "one undo restores every targeted layout together"
    );
    require(
        evaluate(
            *workspace,
            "applyLayoutToCards(layoutPresets.presets[layoutPresets.presets.length-1]."
            "configuration, ['b','c'], layoutContextIdentity())"
        )
            .toBool(),
        "reapply for stale undo verification"
    );
    const auto staleContext = evaluate(*workspace, "layoutContextIdentity()").toString();
    evaluate(
        *workspace,
        "selectedCardId = 'b'; setCardField('rules', 'Later edit must survive'); flush()"
    );
    const auto later = cards.draft().value("composition").toMap();
    require(
        !evaluate(*workspace, "undoLayoutBatch()").toBool()
            && !evaluate(
                    *workspace,
                    "applyLayoutToCards(layoutPresets.presets[layoutPresets.presets.length-1]."
                    "configuration, ['b'], "
                        + literal(staleContext) + ")"
            )
                    .toBool()
            && cards.draft().value("composition").toMap() == later,
        "later edits fence stale batch application and undo"
    );
    require(cards.save(composition.toVariantMap()), "restore independent duplex fixture");
    evaluate(*workspace, "openSetLayout()");
    auto* backEditor = root.findChild<QObject*>("cardKitBackEditor");
    require(backEditor, "whole-set shared back editor");
    evaluate(*backEditor, "chooseMode(1); setValue('color','#414141')");
    require(
        evaluate(*workspace, "flush()").toBool()
            && cards.draft().value("composition").toMap().value("back").toMap().value("color")
                   == "#414141",
        "whole-set back controls save through the same draft service"
    );
    const auto oldSource = cards.source();
    require(cards.review("a"), "check the edited shared back");
    require(
        evaluate(*workspace, "acceptAndPrint()", false).toBool() && printing.preparing()
            && evaluate(*dialog, "closeLayout()").toBool(),
        "close a draft print layout with a check still pending"
    );
    require(
        evaluate(*workspace, "acceptAndPrint()", false).toBool() && printing.preparing()
            && evaluate(*dialog, "setOption('card_width_mm', 300); !beginExport()").toBool(),
        "supersede another draft check and fence its export before the new plan runs"
    );
    require(
        !waitForPrint(printing, cards) && !printing.preparing() && printing.layoutRejected()
            && !cards.currentAccepted() && cards.source() == oldSource,
        "neither a closed nor a superseded draft check accepts the old request"
    );
    evaluate(*dialog, "closeLayout()");
    bool writeLocked = false;
    const auto acceptance = QObject::connect(
        &cards, &CardKitController::versionSavingChanged, &cards, [&] {
            if (cards.versionSaving()) {
                auto* close = root.findChild<QObject*>("cardPrintClose");
                auto* exportButton = root.findChild<QObject*>("cardPrintExport");
                writeLocked = dialog->property("adoptingDraft").toBool() && close && exportButton
                              && !close->property("enabled").toBool()
                              && !exportButton->property("enabled").toBool();
            }
        }
    );
    const bool reopened = evaluate(*workspace, "acceptAndPrint()").toBool()
                          && waitForPrint(printing, cards);
    QObject::disconnect(acceptance);
    require(
        reopened && writeLocked && cards.currentAccepted() && cards.source() != oldSource
            && dialog->property("gridColumns").toInt() == 3,
        "reopen skips the rejected layout and binds the adopted source before printing"
    );
    evaluate(*dialog, "closeLayout()");
    const auto source = cards.source();
    require(cards.load(kit), "reopen authored shared back");
    require(
        cards.draft().value("composition").toMap().value("back").toMap().value("color")
            == "#414141",
        "card back survives a saved draft reopen"
    );
    evaluate(*workspace, "selectedCardId = 'a'; synchronize(); acceptAndPrint()");
    evaluate(*dialog, "sideMode = 1; flipEdge = 0; gridColumns = 2; gridRows = 2; refresh()");
    auto* bleedControl = root.findChild<QObject*>("cardPrintBackBleed");
    require(
        waitForPrint(printing, cards) && printing.plan().value("total_copies").toInt() == 3
            && printing.plan().value("total_placements").toInt() == 6
            && printing.plan().value("sheet_count").toInt() == 1
            && printing.plan().value("page_count").toInt() == 2,
        "duplex separates physical cards, placements, sheets and PDF pages"
    );
    require(
        bleedControl && bleedControl->property("visible").toBool()
            && bleedControl->property("value").toInt() == 1000
            && bleedControl->property("from").toInt() == 0
            && bleedControl->property("to").toInt() == 3000
            && printing.plan().value("imposition").toMap().value("back_bleed_mm").toDouble() == 1,
        "duplex exposes a 1 mm rear bleed control directly, with a 0–3 mm range"
    );
    const QJsonObject request{
        {"action", "print_plan"},
        {"source", QJsonObject::fromVariantMap(source)},
        {"options", QJsonObject::fromVariantMap(printing.plan().value("options").toMap())},
        {"imposition", QJsonObject::fromVariantMap(printing.plan().value("imposition").toMap())}
    };
    const auto planFrom = [&](const QJsonObject& input, const QString& name) {
        const auto path = QDir(directory).filePath(name + "-request.json");
        write(path, input);
        const auto output =
            documents.cli().run({"card-kit", backend.bundlePath(), path})["print_plan"].toObject();
        write(QDir(directory).filePath(name + "-plan.json"), output);
        return output;
    };
    const auto withBleed = [&](double amount) {
        auto updated = request;
        auto imposition = updated["imposition"].toObject();
        imposition["back_bleed_mm"] = amount;
        updated["imposition"] = imposition;
        return updated;
    };
    const auto shortOffset = [](QJsonObject input, double amount) {
        auto imposition = input["imposition"].toObject();
        imposition["flip_edge"] = "short";
        imposition["back_offset_x_mm"] = 0.2;
        imposition["back_offset_y_mm"] = -0.3;
        imposition["back_bleed_mm"] = amount;
        input["imposition"] = imposition;
        return input;
    };
    const auto plan = planFrom(request, "duplex");
    const auto document = card_print::prepare(plan);
    const auto zeroPlan = planFrom(withBleed(0), "duplex-bleed-zero");
    const auto zeroDocument = card_print::prepare(zeroPlan);
    const auto minimumDocument =
        card_print::prepare(planFrom(withBleed(0.001), "duplex-bleed-minimum"));
    auto rejects = [](const QJsonObject& input) {
        try {
            card_print::prepare(input);
        } catch (const std::exception&) {
            return true;
        }
        return false;
    };
    auto wrongCount = plan;
    wrongCount["total_placements"] = 5;
    require(rejects(wrongCount), "consumer rejects mismatched duplex placement counts");
    auto wrongFace = plan;
    auto wrongPages = plan["pages"].toArray();
    auto wrongBack = wrongPages[1].toObject();
    auto wrongSlots = wrongBack["slots"].toArray();
    auto wrongSlot = wrongSlots[0].toObject();
    wrongSlot["resource_id"] = "a";
    wrongSlots[0] = wrongSlot;
    wrongBack["slots"] = wrongSlots;
    wrongPages[1] = wrongBack;
    wrongFace["pages"] = wrongPages;
    require(rejects(wrongFace), "consumer cannot draw a front SVG as a shared card back");
    const auto replaceSlot = [&](int pageIndex, int slotIndex, const QJsonObject& slot) {
        auto replaced = plan;
        auto pages = replaced["pages"].toArray();
        auto page = pages[pageIndex].toObject();
        auto slotValues = page["slots"].toArray();
        slotValues[slotIndex] = slot;
        page["slots"] = slotValues;
        pages[pageIndex] = page;
        replaced["pages"] = pages;
        return replaced;
    };
    const auto backSlots = plan["pages"].toArray()[1].toObject()["slots"].toArray();
    const auto backSlot = backSlots[0].toObject();
    auto malformedSlot = backSlot;
    malformedSlot.remove("back_render_rect_mm");
    require(
        rejects(replaceSlot(1, 0, malformedSlot)),
        "positive back bleed requires render and ink rectangles"
    );
    malformedSlot = plan["pages"].toArray()[0].toObject()["slots"].toArray()[0].toObject();
    malformedSlot["back_ink_rect_mm"] = backSlot["back_ink_rect_mm"];
    malformedSlot["back_render_rect_mm"] = backSlot["back_render_rect_mm"];
    require(
        rejects(replaceSlot(0, 0, malformedSlot)),
        "front placement cannot borrow back bleed geometry"
    );
    malformedSlot = backSlot;
    auto malformedRect = backSlot["back_ink_rect_mm"].toObject();
    malformedRect["x"] = -0.01;
    malformedSlot["back_ink_rect_mm"] = malformedRect;
    require(rejects(replaceSlot(1, 0, malformedSlot)), "back ink must stay on the paper");
    malformedSlot["back_ink_rect_mm"] = backSlot["rect_mm"];
    require(
        rejects(replaceSlot(1, 0, malformedSlot)),
        "back ink cannot omit the shared dashed trim"
    );
    malformedRect = backSlot["back_ink_rect_mm"].toObject();
    malformedRect["width"] = malformedRect["width"].toDouble() - 0.5;
    malformedSlot["back_ink_rect_mm"] = malformedRect;
    require(rejects(replaceSlot(1, 0, malformedSlot)), "back ink includes the full exposed bleed");
    malformedSlot = backSlots[1].toObject();
    malformedRect = malformedSlot["back_ink_rect_mm"].toObject();
    malformedRect["width"] = malformedRect["width"].toDouble() + 0.5;
    malformedSlot["back_ink_rect_mm"] = malformedRect;
    require(
        rejects(replaceSlot(1, 1, malformedSlot)),
        "back ink cannot intrude into another card's trim"
    );
    malformedSlot = backSlot;
    malformedRect = backSlot["back_render_rect_mm"].toObject();
    malformedRect["width"] = 1e100;
    malformedSlot["back_render_rect_mm"] = malformedRect;
    require(
        rejects(replaceSlot(1, 0, malformedSlot)),
        "back render must be a bounded proportional cover"
    );
    auto invalidBleed = plan;
    auto invalidImposition = plan["imposition"].toObject();
    invalidImposition["back_bleed_mm"] = 3.001;
    invalidBleed["imposition"] = invalidImposition;
    require(rejects(invalidBleed), "consumer rejects an out-of-range back bleed");
    invalidImposition["back_bleed_mm"] = 0;
    invalidBleed["imposition"] = invalidImposition;
    require(rejects(invalidBleed), "zero bleed cannot silently paint positive back rectangles");
    auto legacyDuplex = zeroPlan;
    auto legacyImposition = legacyDuplex["imposition"].toObject();
    legacyImposition.remove("back_bleed_mm");
    legacyDuplex["imposition"] = legacyImposition;
    require(
        card_print::preview(*card_print::prepare(legacyDuplex), 1)
            == card_print::preview(*zeroDocument, 1),
        "legacy duplex plans keep the exact zero-bleed painter"
    );
    auto legacy = plan;
    auto legacyPage = plan["pages"].toArray()[0].toObject();
    legacyPage.remove("side");
    legacyPage.remove("sheet_index");
    QJsonArray legacySlots;
    for (const auto& value : legacyPage["slots"].toArray()) {
        auto slot = value.toObject();
        slot.remove("face");
        slot.remove("resource_id");
        legacySlots.append(slot);
    }
    legacyPage["slots"] = legacySlots;
    QJsonArray legacyResources;
    for (const auto& resource : plan["cards"].toArray())
        if (resource.toObject()["id"] != "@deck/back")
            legacyResources.append(resource);
    legacy["cards"] = legacyResources;
    legacy["pages"] = QJsonArray{legacyPage};
    legacy["page_count"] = 1;
    legacy["duplex"] = false;
    legacy.remove("imposition");
    legacy.remove("total_placements");
    legacy.remove("sheet_count");
    require(
        card_print::prepare(legacy)->pages.size() == 1,
        "consumer retains the original single-sided plan contract"
    );
    require(
        document->pages.size() == 2 && document->pages[0].side == "front"
            && document->pages[1].side == "back" && document->cards.size() == 4,
        "one shared back resource accompanies an interleaved front and back"
    );
    const auto& front = document->pages[0];
    const auto& back = document->pages[1];
    require(
        front.placements.size() == 3 && back.placements.size() == 3,
        "partial sheet retains an empty slot on both sides"
    );
    for (qsizetype i = 0; i < front.placements.size(); ++i) {
        const auto& f = front.placements[i];
        const auto& b = back.placements[i];
        require(
            f.card_id == b.card_id && f.copy_index == b.copy_index && b.resource_id == "@deck/back"
                && b.face == "back"
                && std::abs(b.rect_mm.x() - (document->sheet_mm.width() - f.rect_mm.right()))
                       < 0.002
                && std::abs(b.rect_mm.y() - f.rect_mm.y()) < 0.002,
            "long-edge backs preserve copy identity and mirror the physical slot, including holes"
        );
    }
    const auto frontPreview = card_print::preview(*document, 0);
    const auto backPreview = card_print::preview(*document, 1);
    const auto inkPreview = backInk(*document);
    const auto zeroPreview = card_print::preview(*zeroDocument, 1);
    const auto minInkPreview = backInk(*minimumDocument);
    require(
        frontPreview.save(QDir(directory).filePath("front.png"))
            && backPreview.save(QDir(directory).filePath("back.png"))
            && inkPreview.save(QDir(directory).filePath("back-ink.png"))
            && zeroPreview.save(QDir(directory).filePath("back-zero.png"))
            && minInkPreview.save(QDir(directory).filePath("back-minimum-ink.png")),
        "save real preview evidence at positive, zero and subpixel bleed widths"
    );
    verifySolidSeams(*document, inkPreview);
    verifySolidSeams(*minimumDocument, minInkPreview);
    const auto& lowerRight = back.placements[2];
    const QPointF vacant(back.placements[1].rect_mm.center().x(), lowerRight.rect_mm.center().y());
    const QPointF exposedBleed(
        lowerRight.back_ink_rect_mm.left() + 0.5,
        lowerRight.rect_mm.center().y()
    );
    require(
        sample(inkPreview, *document, vacant) == Qt::white
            && sample(inkPreview, *document, exposedBleed) == QColor("#414141")
            && sample(zeroPreview, *zeroDocument, exposedBleed) == Qt::white,
        "a partial sheet retains its hole and prints the exposed rear bleed into its margin"
    );
    require(
        backPreview != inkPreview && frontPreview == card_print::preview(*zeroDocument, 0),
        "positive bleed preview retains reflected guides and preserves the front painter"
    );
    const auto onePdf = QDir(directory).filePath("duplex-bleed-1mm.pdf");
    const auto zeroPdf = QDir(directory).filePath("duplex-bleed-zero.pdf");
    card_print::exportPdf(*document, onePdf, backend.bundlePath());
    card_print::exportPdf(*zeroDocument, zeroPdf, backend.bundlePath());
    const auto shortPlan =
        card_print::prepare(planFrom(shortOffset(request, 2), "duplex-bleed-short-offset"));
    const auto shortMinimum = card_print::prepare(
        planFrom(shortOffset(request, 0.001), "duplex-bleed-short-offset-minimum")
    );
    const auto shortPdf = QDir(directory).filePath("duplex-bleed-short-offset.pdf");
    const auto shortMinimumPdf = QDir(directory).filePath("duplex-bleed-short-offset-minimum.pdf");
    card_print::exportPdf(*shortPlan, shortPdf, backend.bundlePath());
    card_print::exportPdf(*shortMinimum, shortMinimumPdf, backend.bundlePath());
    require(
        card_print::preview(*shortPlan, 0) == frontPreview
            && card_print::preview(*shortMinimum, 0) == frontPreview,
        "short flip, signed calibration and subpixel back bleed leave the front unchanged"
    );
    const auto draftAtPrint = cards.draft();
    const auto layoutProfile = dialog->property("layoutIdentity").toString();
    evaluate(*dialog, "backBleed = 0; queueRefresh()");
    require(
        waitForPrint(printing, cards)
            && printing.plan().value("imposition").toMap().contains("back_bleed_mm")
            && printing.plan().value("imposition").toMap().value("back_bleed_mm").toDouble() == 0
            && printing.savedLayout(layoutProfile).contains("backBleed")
            && printing.savedLayout(layoutProfile).value("backBleed").toDouble() == 0
            && cards.draft() == draftAtPrint && cards.source() == source,
        "zero bleed is persisted only as a print setting, leaving the draft and accepted source "
        "intact"
    );
    evaluate(*dialog, "closeLayout(); sessionLayouts = []");
    evaluate(*workspace, "acceptAndPrint()");
    require(
        waitForPrint(printing, cards) && dialog->property("backBleed").toDouble() == 0
            && bleedControl->property("value").toInt() == 0
            && printing.plan().value("imposition").toMap().value("back_bleed_mm").toDouble() == 0,
        "explicit zero survives a print dialog reopen from durable settings"
    );
    evaluate(*dialog, "backBleed = 1; queueRefresh()");
    require(waitForPrint(printing, cards), "restore the default bleed for preview navigation");
    require(
        printing.showPage(1) && waitForPage(printing, 1) && printing.pageSide() == "back"
            && printing.sheetIndex() == 0,
        "preview navigation identifies the actual back of sheet one"
    );
    evaluate(*dialog, "chooseGrid(1, 2); advanced = true");
    require(
        waitForPrint(printing, cards) && printing.plan().value("page_count").toInt() == 4
            && printing.pageIndex() == 1,
        "the expanded print plan starts on the back of the first physical sheet"
    );
    auto* previewImage = root.findChild<QObject*>("cardPrintSheetPreview");
    require(previewImage, "packaged sheet preview");
    int displayedPages = 0;
    const auto navigation = QObject::connect(
        &printing, &CardPrintController::previewChanged, &printing, [&] { ++displayedPages; }
    );
    const bool superseded = printing.showPage(0) && printing.loadingPage() && printing.showPage(2)
                            && printing.showPage(3) && printing.requestedPageIndex() == 3
                            && printing.pageIndex() == 1 && !previewImage->property("visible").toBool()
                            && displayedPages == 0;
    const bool published = waitForPage(printing, 3) && displayedPages == 1;
    QObject::disconnect(navigation);
    require(
        superseded && published && printing.sheetIndex() == 1 && printing.pageSide() == "back",
        "rapid paging hides the stale preview and publishes the newest requested physical page"
    );
    auto preview = printing.previewSource();
    int unexpectedResets = 0;
    for (const auto* change :
         {"flipEdge = 1", "backOffsetX = 0.5", "backOffsetY = -0.5", "backBleed = 2.345"}) {
        const auto version = printing.version();
        evaluate(*dialog, QString::fromLatin1(change) + "; queueRefresh()");
        require(
            waitForPrint(printing, cards) && printing.version() != version,
            "calibration prepares a new sheet"
        );
        if (printing.sheetIndex() != 1 || printing.pageSide() != "back") {
            ++unexpectedResets;
            require(printing.showPage(3) && waitForPage(printing, 3), "return to the back of the second sheet to continue");
        }
        require(
            printing.previewSource() != preview,
            "each calibration edit changes the back preview"
        );
        preview = printing.previewSource();
    }
    write(
        QDir(directory).filePath("duplex-navigation.json"),
        {{"calibration_edits", 4}, {"unexpected_page_resets", unexpectedResets}}
    );
    require(unexpectedResets == 0, "calibration keeps the current physical sheet and side");
    evaluate(*dialog, "sideMode = 2; queueRefresh()");
    require(
        waitForPrint(printing, cards) && printing.pageIndex() == 1 && printing.sheetIndex() == 1 && printing.pageSide() == "back",
        "switching to backs only preserves the same sheet and face"
    );
    evaluate(*dialog, "sideMode = 0; queueRefresh()");
    require(
        waitForPrint(printing, cards) && printing.pageIndex() == 1 && printing.sheetIndex() == 1 && printing.pageSide() == "front",
        "switching to fronts only keeps the sheet and selects its available face"
    );
    require(
        !bleedControl->property("visible").toBool(),
        "fronts-only printing hides the rear bleed control"
    );
    evaluate(*dialog, "sideMode = 1; queueRefresh()");
    require(
        waitForPrint(printing, cards) && printing.pageIndex() == 2 && printing.pageSide() == "front"
            && printing.showPage(3) && printing.loadingPage(),
        "returning to duplex preserves the second sheet's front"
    );
    evaluate(*dialog, "chooseGrid(2, 2)");
    require(
        waitForPrint(printing, cards) && printing.pageIndex() == 1 && printing.sheetIndex() == 0 && printing.pageSide() == "back",
        "a smaller sheet count clamps the pending page choice to the last remaining back"
    );
    evaluate(*dialog, "closeLayout()");
    evaluate(*workspace, "acceptAndPrint()");
    require(
        dialog->property("sideMode").toInt() == 1 && dialog->property("flipEdge").toInt() == 1
            && dialog->property("backOffsetX").toDouble() == 0.5
            && dialog->property("backOffsetY").toDouble() == -0.5
            && dialog->property("backBleed").toDouble() == 2.345,
        "duplex mode, binding edge, calibration and fractional bleed survive returning to cards"
    );
    require(
        waitForPrint(printing, cards) && printing.pageIndex() == 0 && printing.sheetIndex() == 0
            && printing.pageSide() == "front",
        "opening the dialog starts at the first PDF page"
    );
    const auto pdf = QDir(directory).filePath("duplex-native.pdf");
    require(
        printing.showPage(1) && waitForPage(printing, 1)
            && printing.exportPdf(QUrl::fromLocalFile(pdf), printing.version()),
        "start the full duplex PDF export while viewing a back"
    );
    QElapsedTimer elapsed;
    elapsed.start();
    while (printing.running() && elapsed.elapsed() < 45000)
        settle();
    require(
        !printing.running() && printing.error().isEmpty() && QFile::exists(pdf),
        "duplex PDF export completes through the same painter"
    );
    evaluate(*dialog, "closeLayout()");
    const auto invalidRequest = withBleed(3.001);
    require(
        !printing.prepare(
            source,
            invalidRequest["options"].toObject().toVariantMap(),
            invalidRequest["imposition"].toObject().toVariantMap(),
            false
        ) && printing.layoutRejected()
            && printing.error().contains("0 and 3 mm"),
        "invalid bleed produces an actionable print-setting error"
    );
    printing.closePreview();

    // Import a real accepted shared-back image through the normal material service.
    QImage artwork(150, 210, QImage::Format_RGB32);
    const QColor leftColor("#20856f"), rightColor("#bd6255");
    artwork.fill(leftColor);
    {
        QPainter painter(&artwork);
        painter.fillRect(75, 0, 75, 210, rightColor);
    }
    const auto imagePath = QDir(directory).filePath("bleed-artwork.png");
    require(
        artwork.save(imagePath) && backend.importRaster(QUrl::fromLocalFile(imagePath)),
        "import shared back image for bleed"
    );
    QJsonObject artworkPin;
    for (const auto& value : backend.artifacts()) {
        const auto item = value.toMap();
        if (item.value("kindKey") == "image_raster")
            artworkPin = {
                {"artifact_id", item.value("id").toString()},
                {"revision_id", item.value("acceptedRevisionId").toString()}
            };
    }
    require(!artworkPin["revision_id"].toString().isEmpty(), "accepted shared back image pin");
    auto imageComposition = QJsonObject::fromVariantMap(cards.draft().value("composition").toMap());
    imageComposition["back"] = QJsonObject{
        {"mode", "image"},
        {"image_fit", "cover"},
        {"artwork", artworkPin},
        {"background_color", "#ffffff"}
    };
    require(
        cards.save(imageComposition.toVariantMap()) && cards.review("a") && cards.accept(),
        "accept the authored image back before printing"
    );
    auto imageRequest = request;
    imageRequest["source"] = QJsonObject::fromVariantMap(cards.source());
    const auto imageDocument = card_print::prepare(planFrom(imageRequest, "duplex-bleed-image"));
    const auto inkWithImage = backInk(*imageDocument);
    const auto& imageSlot = imageDocument->pages[1].placements[2];
    const auto imageBleedLeft =
        QPointF(imageSlot.back_ink_rect_mm.left() + 0.5, imageSlot.rect_mm.center().y());
    const auto imageBleedRight =
        QPointF(imageSlot.back_ink_rect_mm.right() - 0.5, imageSlot.rect_mm.center().y());
    require(
        sample(inkWithImage, *imageDocument, imageBleedLeft) == leftColor
            && sample(inkWithImage, *imageDocument, imageBleedRight) == rightColor
            && sample(inkWithImage, *imageDocument, vacant) == Qt::white,
        "accepted image artwork extends into both exposed bleed edges without filling the empty "
        "slot"
    );
    const auto imagePdf = QDir(directory).filePath("duplex-bleed-image.pdf");
    card_print::exportPdf(*imageDocument, imagePdf, backend.bundlePath());
    const auto shortImage = card_print::prepare(
        planFrom(shortOffset(imageRequest, 2), "duplex-bleed-image-short-offset")
    );
    const auto shortImageMinimum = card_print::prepare(
        planFrom(shortOffset(imageRequest, 0.001), "duplex-bleed-image-short-offset-minimum")
    );
    const auto shortImagePdf = QDir(directory).filePath("duplex-bleed-image-short-offset.pdf");
    const auto shortImageMinimumPdf =
        QDir(directory).filePath("duplex-bleed-image-short-offset-minimum.pdf");
    card_print::exportPdf(*shortImage, shortImagePdf, backend.bundlePath());
    card_print::exportPdf(*shortImageMinimum, shortImageMinimumPdf, backend.bundlePath());
    for (const auto& calibrated : {shortImage, shortImageMinimum}) {
        const auto pixels = backInk(*calibrated);
        const auto& first = calibrated->pages[1].placements[0];
        const auto& second = calibrated->pages[1].placements[1];
        const auto seam = (first.back_ink_rect_mm.right() + second.back_ink_rect_mm.left()) / 2;
        const auto inset = 1.5 / previewScale(*calibrated);
        const auto y = first.rect_mm.center().y();
        require(
            sample(pixels, *calibrated, {seam - inset, y}) == rightColor
                && sample(pixels, *calibrated, {seam + inset, y}) == leftColor,
            "short-edge signed-offset image transitions at the admitted shared seam"
        );
    }
    require(
        inkWithImage.save(QDir(directory).filePath("back-image-ink.png")),
        "save image bleed painter evidence"
    );

    // A transparent, wide contain image exercises the letterbox and alpha composite
    // through the same accepted material path and signed-offset PDF geometry.
    QImage alphaArt(240, 120, QImage::Format_ARGB32);
    alphaArt.fill(qRgb(179, 70, 65));
    for (int y = 0; y < alphaArt.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(alphaArt.scanLine(y));
        for (int x = 120; x < alphaArt.width(); ++x)
            row[x] = qRgba(40, 149, 118, 128);
    }
    const auto alphaPath = QDir(directory).filePath("bleed-alpha-artwork.png");
    require(
        alphaArt.save(alphaPath) && backend.importRaster(QUrl::fromLocalFile(alphaPath)),
        "import accepted transparent back image"
    );
    QJsonObject alphaPin;
    for (const auto& value : backend.artifacts()) {
        const auto item = value.toMap();
        if (item.value("kindKey") == "image_raster"
            && item.value("id").toString() != artworkPin["artifact_id"].toString())
            alphaPin = {
                {"artifact_id", item.value("id").toString()},
                {"revision_id", item.value("acceptedRevisionId").toString()}
            };
    }
    require(!alphaPin["revision_id"].toString().isEmpty(), "accepted transparent image pin");
    imageComposition["back"] = QJsonObject{
        {"mode", "image"},
        {"image_fit", "contain"},
        {"artwork", alphaPin},
        {"background_color", "#203040"}
    };
    require(
        cards.save(imageComposition.toVariantMap()) && cards.review("a") && cards.accept(),
        "accept the transparent contain back"
    );
    auto alphaRequest = shortOffset(imageRequest, 2);
    alphaRequest["source"] = QJsonObject::fromVariantMap(cards.source());
    const auto alphaDocument =
        card_print::prepare(planFrom(alphaRequest, "duplex-bleed-alpha-contain"));
    const auto alphaPixels = backInk(*alphaDocument);
    const auto& alphaLeft = alphaDocument->pages[1].placements[0];
    const auto& alphaRight = alphaDocument->pages[1].placements[1];
    const double seam =
        (alphaLeft.back_ink_rect_mm.right() + alphaRight.back_ink_rect_mm.left()) / 2;
    const double inset = 1.5 / previewScale(*alphaDocument);
    const double photoY = alphaLeft.rect_mm.center().y();
    const double boxY = alphaLeft.rect_mm.top() + 4;
    require(
        sample(alphaPixels, *alphaDocument, {seam - inset, photoY}) == QColor(36, 99, 91)
            && sample(alphaPixels, *alphaDocument, {seam + inset, photoY}) == QColor(179, 70, 65)
            && sample(alphaPixels, *alphaDocument, {seam - inset, boxY}) == QColor("#203040")
            && sample(alphaPixels, *alphaDocument, {seam + inset, boxY}) == QColor("#203040"),
        "transparent contain art composites onto its back color and preserves both image and "
        "letterbox seams"
    );
    const auto alphaPdf = QDir(directory).filePath("duplex-bleed-alpha-contain.pdf");
    card_print::exportPdf(*alphaDocument, alphaPdf, backend.bundlePath());
    require(
        alphaPixels.save(QDir(directory).filePath("back-alpha-contain-ink.png")),
        "save transparent contain bleed evidence"
    );
    const QJsonObject report{
        {"status", "passed"},
        {"project", backend.bundlePath()},
        {"kit_id", kit},
        {"duplex_pdf", pdf},
        {"solid_bleed_pdf", onePdf},
        {"zero_bleed_pdf", zeroPdf},
        {"image_bleed_pdf", imagePdf},
        {"short_offset_bleed_pdf", shortPdf},
        {"short_offset_minimum_bleed_pdf", shortMinimumPdf},
        {"short_offset_image_bleed_pdf", shortImagePdf},
        {"short_offset_image_minimum_bleed_pdf", shortImageMinimumPdf},
        {"alpha_contain_bleed_pdf", alphaPdf},
        {"back_bleed_seams", true},
        {"back_bleed_legacy", true},
        {"back_bleed_plan_validation", true},
        {"back_bleed_image", true},
        {"back_bleed_zero_persistence", true},
        {"duplex_physical_identity", true},
        {"duplex_partial_sheet", true},
        {"back_persistence", true},
        {"back_calibration", true},
        {"preview_keeps_sheet_and_side", true},
        {"rapid_preview_navigation", true},
        {"duplex_session_choices", true},
        {"stale_print_preflight_fenced", true},
        {"rejected_print_layout_reopens", true},
        {"print_adoption_locks_controls", true},
        {"saved_preset_ui", true},
        {"batch_content_preserved", true},
        {"batch_atomic_undo", true},
        {"stale_batch_fenced", true}
    };
    write(QDir(directory).filePath("report.json"), report);
    return report;
}
