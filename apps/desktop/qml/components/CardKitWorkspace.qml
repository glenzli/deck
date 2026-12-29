pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import Deck.Desktop
import "CardListImport.js" as CardListImport

Page {
    id: root
    objectName: "cardKitWorkspace"
    required property DesktopBackend backend
    required property CardKitController controller
    required property CardPrintController cardPrint
    required property CardPreviewController previews
    required property CodexArtworkController codexArtwork
    required property CodexChatController codexChat
    required property CodexConversationStore conversationStore
    property bool chatReturnSends: true
    property bool autoSaveVersions: false
    property bool autoSavePaused: false
    required property CardLayoutPresetStore layoutPresets
    property var composition: ({cards: []})
    property string selectedCardId: ""
    property var orderSelection: []
    property string orderAnchorId: ""
    property bool dirty: false
    property string sessionProject: ""
    property string sessionPath: ""
    property string localError: ""
    readonly property var cards: composition.cards || []
    readonly property int totalCopies: cards.reduce((sum, card) => sum + (card.quantity || 1), 0)
    readonly property bool narrowWorkbench: width < 1180
    property string cardQuery: ""
    property bool attentionOnly: false
    property string checkedDigest: ""
    property var pendingReview: null
    property bool loadingKit: false
    readonly property var draftSnapshot: controller.draft
    readonly property bool currentSession: sessionProject === backend.projectId && sessionPath === backend.bundlePath
    readonly property bool browseDraftCurrent: currentSession && !!thumbnailDraftDigest
        && previews.kitId === draftSnapshot.artifact_id && previews.draftDigest === thumbnailDraftDigest
    readonly property var reviewedPreview: currentSession ? controller.preview : ({})
    readonly property var browsePreview: browseDraftCurrent ? previews.face : ({})
    readonly property var previewSnapshot: reviewedPreview.selected_card_id === selectedCardId || !browsePreview.cards
        ? reviewedPreview : browsePreview
    readonly property bool versionSaving: controller.versionSaving
    readonly property bool canSaveVersion: visible && !versionSaving && !controller.reviewing && !printDialog.visible
        && !cardPrint.running
        && !!draftSnapshot.artifact_id && (dirty || !controller.currentAccepted)
    property string automaticSaveDigest: ""
    readonly property bool automaticSaveReady: autoSaveVersions && !autoSavePaused && canSaveVersion
        && currentSession && !loadingKit && !dirty && automaticSaveDigest.length > 0
        && automaticSaveDigest === thumbnailDraftDigest && !chatPresentationBusy
        && !chatActions.working && !chatActions.awaitingDraftDecision && !codexChat.busy
        && !codexArtwork.busy && !codexArtwork.canApply && !cardPrint.preparing
        && !blockEditor.gestureActive && blockEditor.pendingLayout === null
    onAutoSaveVersionsChanged: automaticSaveDigest = autoSaveVersions && currentSession
        && !controller.currentAccepted ? thumbnailDraftDigest : ""
    onAutomaticSaveReadyChanged: scheduleAutomaticVersion()
    onAutomaticSaveDigestChanged: scheduleAutomaticVersion()
    readonly property bool canUndoDraft: !versionSaving && history.canUndo
    readonly property bool canRedoDraft: !versionSaving && history.canRedo
    readonly property string templateDraftError: dirty ? templateTextError(composition) : ""
    readonly property var previewCardsById: {
        const index = Object.create(null)
        for (const card of previewSnapshot.cards || []) index[card.id] = card
        return index
    }
    onPreviewCardsByIdChanged: if (attentionOnly) Qt.callLater(revealRepairedCard)
    readonly property var attentionCards: cards.filter(card => cardNeedsAttention(card))
    readonly property var visibleRows: {
        const query = cardQuery.trim().toLocaleLowerCase()
        return cards.map((card, index) => ({card: card, position: index + 1})).filter(row => {
            if (attentionOnly && !cardNeedsAttention(row.card)
                && !(row.card.id === selectedCardId && (dirty || !previewCardsById[row.card.id]))) return false
            return matchesCardQuery(row.card, row.position, query)
        })
    }
    onVisibleRowsChanged: thumbnailTimer.restart()
    readonly property var currentCard: cards.find(c => c.id === selectedCardId) || null
    readonly property var orderCardIds: orderSelection.includes(selectedCardId)
        ? cards.filter(card => orderSelection.includes(card.id)).map(card => card.id)
        : currentCard ? [selectedCardId] : []
    readonly property bool canReorderCards: visible && currentSession && !loadingKit && !versionSaving
        && !editingSetLayout && !chatPresentationBusy && cards.length > 1
    readonly property string orderIdentity: JSON.stringify([menuIdentity(false), controller.draftGeneration,
        cards.map(card => card.id)])
    readonly property string orderUpShortcut: Qt.platform.os === "osx" ? "⌥↑" : "Alt+↑"
    readonly property string orderDownShortcut: Qt.platform.os === "osx" ? "⌥↓" : "Alt+↓"
    readonly property string orderTopShortcut: Qt.platform.os === "osx" ? "⌥⇧↑" : "Alt+Shift+↑"
    readonly property string orderBottomShortcut: Qt.platform.os === "osx" ? "⌥⇧↓" : "Alt+Shift+↓"
    readonly property string orderPositionShortcut: Qt.platform.os === "osx" ? "⌘⇧M" : "Ctrl+Shift+M"
    onCardQueryChanged: orderSelection = []
    onAttentionOnlyChanged: orderSelection = []
    readonly property var frontTemplate: composition.front_template || null
    property var cachedTemplateMetadata: ({})
    readonly property var templateMetadata: templateMetadataMatches(previewSnapshot && previewSnapshot.template)
        ? previewSnapshot.template : templateMetadataMatches(cachedTemplateMetadata) ? cachedTemplateMetadata : ({})
    onPreviewSnapshotChanged: rememberTemplateMetadata()
    onFrontTemplateChanged: rememberTemplateMetadata()
    readonly property var imageIntakeCards: frontTemplate ? cards : CardListImport.effectiveCards(composition)
    readonly property bool hasProjectImages: backend.artifacts.some(a => a.kindKey === "image_raster" && a.hasAcceptedRevision)
    readonly property var savedKits: {
        const result = [{name: qsTr("Continue saved cards…"), id: ""}]
        const seen = {}
        for (const item of controller.drafts) {
            result.push({name: item.composition.name, id: item.artifact_id})
            seen[item.artifact_id] = true
        }
        for (const item of backend.artifacts)
            if (item.kindKey === "card_kit" && item.hasAcceptedRevision && !seen[item.id])
                result.push({name: item.name, id: item.id})
        return result
    }
    property bool listApplied: false
    property string appendSaveError: ""
    required property CardDraftAssistant assistant
    property string assistantLanguage: "en"
    property string codexChatShortcutText: ""
    readonly property bool chatAvailable: visible && currentSession && !!draftSnapshot.artifact_id
    readonly property bool chatOpen: chatAvailable && chatPanel.open
    readonly property bool chatPromptFocused: chatPanel.promptFocused
    readonly property bool chatPromptComposing: chatPanel.promptComposing
    readonly property bool chatPresentationBusy: printDialog.visible || projectSettings.visible
        || assistantDialog.visible
    readonly property var visibleChatCardIds: chatOpen ? visibleRows.map(row => row.card.id) : []
    readonly property int hiddenChatSelectionCount: chatOpen
        ? chatPanel.selectedCardIds.filter(id => !visibleChatCardIds.includes(id)).length : 0
    signal assistantSettingsRequested()
    signal codexSettingsRequested()
    signal replaceTemplateRequested()
    signal exportTemplateRequested()
    property bool listFirstHeader: false
    property int cardIdSequence: 1
    property bool moreText: false
    property bool showHiddenText: false
    property bool showArtPrompt: false
    property string inspectorPage: "content"
    readonly property bool editingSetLayout: !chatOpen && inspectorPage === "setLayout"
    readonly property bool editingCardLayout: !chatOpen && inspectorPage === "cardLayout" && !frontTemplate
    readonly property bool projectSettingsOpen: projectSettings.opened
    property bool blockEditingRequested: false
    property bool showBlockLayoutChoices: false
    property var layoutBatchUndo: null
    readonly property bool canUndoLayoutBatch: layoutBatchUndoMatches()
    property var cardRemoval: null
    readonly property bool canUndoCardRemoval: cardRemoval !== null && cardRemoval.identity === menuIdentity(false)
        && cards.length < 64 && !cards.some(card => card.id === cardRemoval.card.id)
    readonly property var currentPreview: previewCardsById[selectedCardId] || ({})
    readonly property string thumbnailDraftDigest: draftSnapshot.draft_digest || ""
    readonly property string currentCardPreviewSource: reviewedPreview.selected_card_id === selectedCardId ? controller.previewSource
        : browsePreview.selected_card_id === selectedCardId ? previews.faceSource : ""
    readonly property bool faceUnavailable: !!currentCard && !currentCardPreviewSource.length
        && browseDraftCurrent && previews.unavailableCardId === selectedCardId
    readonly property var currentLayout: currentPreview.resolved_layout || ({})
    readonly property size previewCanvasSize: Qt.size(currentLayout.canvas_width || composition.canvas_width || 750,
        currentLayout.canvas_height || composition.canvas_height || 1050)
    readonly property bool blockLayoutCurrent: ((currentCard && currentCard.layout && currentCard.layout.mode)
        || (composition.layout && composition.layout.mode) || currentLayout.mode) === "blocks"
    readonly property bool blockEditorActive: (blockLayoutCurrent || blockEditingRequested) && !showBlockLayoutChoices
    readonly property string layoutPreviewSource: editingSetLayout && currentCardPreviewSource.length
        ? CardLayoutPreview.source(previewSnapshot.svg || "", !!frontTemplate, frontTemplate ? frontTemplate.bindings.text : [])
        : ""
    readonly property string displayCardSource: editingSetLayout ? layoutPreviewSource || currentCardPreviewSource
        : editingCardLayout && blockEditorActive && currentCardPreviewSource.length ? blockEditor.displaySource : currentCardPreviewSource
    readonly property var hiddenContent: currentPreview.hidden_content || ({artwork: false, text_fields: []})
    readonly property bool imageCropLimited: !dirty && (previewSnapshot.cards || []).some(card => (card.issues || []).indexOf("image_crop_limit") >= 0)
    readonly property string imageCropMessage: qsTr("Some images are too narrow or wide for edge cropping. Choose Show the complete image, or use artwork with more suitable proportions.")
    readonly property var listPreview: CardListImport.parse(listText.text, composition, listFirstHeader)
    signal shapeRequested(string instruction)
    signal projectsRequested()
    signal newChatProjectRequested()
    signal openChatProjectRequested()
    signal copyProjectPathRequested()
    signal opened()
    signal closeRequested()
    function open() { opened(); return true }
    function close() {
        if (!flush()) return false
        pendingReview = null
        closeRequested(); return true
    }

    padding: 0
    title: qsTr("Make cards")
    background: Rectangle { color: Theme.window }

    component InspectorTab: TabButton {
        id: tab
        implicitHeight: 38
        padding: 0
        hoverEnabled: true
        focusPolicy: Qt.StrongFocus
        Accessible.name: text

        contentItem: Label {
            id: tabLabel
            text: tab.text
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            color: tab.checked || tab.hovered ? Theme.text : Theme.muted
            font.pixelSize: Theme.fontBody
            font.weight: tab.checked ? Font.DemiBold : Font.Normal
        }
        background: Item {
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                width: tabLabel.implicitWidth + 16
                height: 2
                radius: 1
                visible: tab.checked
                color: Theme.accent
            }
            Rectangle {
                anchors.centerIn: parent
                width: tabLabel.implicitWidth + 20
                height: Theme.compactControlHeight
                visible: tab.visualFocus
                radius: Theme.compactControlRadius
                color: "transparent"
                border.color: Theme.focusRing
            }
        }
    }

    component CardPreviewImage: Image {
        id: previewImage
        property string previewIdentity: ""
        property string candidateSource: ""
        property bool unavailable: false
        property string displayedIdentity: ""
        property string readyIdentity: ""
        property string readySource: ""
        property string failedSource: ""
        readonly property bool imageFailed: failedSource.length > 0 && failedSource === candidateSource
            && displayedIdentity === previewIdentity
        readonly property string retainedSource: readyIdentity === previewIdentity && !unavailable && !imageFailed ? readySource : ""
        readonly property bool previewReady: status === Image.Ready && !!retainedSource.length
            && readySource === source.toString()
        fillMode: Image.PreserveAspectFit
        asynchronous: false
        retainWhileLoading: true

        function clearImage() {
            retainWhileLoading = false; source = ""
            readyIdentity = ""; readySource = ""
            retainWhileLoading = true
        }
        function clearPreviousFace() {
            // Clear immediately, then read the candidate after its bindings settle.
            clearImage()
            displayedIdentity = previewIdentity; failedSource = ""
            Qt.callLater(refreshPreviewSource)
        }
        function refreshPreviewSource() {
            if (unavailable || imageFailed || displayedIdentity !== previewIdentity) return
            if (previewIdentity.length && candidateSource.length) source = candidateSource
        }
        function rememberImageStatus() {
            const loadedSource = source.toString()
            if (unavailable || displayedIdentity !== previewIdentity || !loadedSource.length) return
            if (status === Image.Ready) {
                readyIdentity = previewIdentity; readySource = loadedSource
            } else if (status === Image.Error && loadedSource === candidateSource) {
                failedSource = loadedSource
                clearImage()
            }
        }
        function retryImage() {
            failedSource = ""
            Qt.callLater(refreshPreviewSource)
        }
        onPreviewIdentityChanged: clearPreviousFace()
        onCandidateSourceChanged: {
            if (failedSource !== candidateSource) failedSource = ""
            Qt.callLater(refreshPreviewSource)
        }
        onUnavailableChanged: if (unavailable) clearImage(); else Qt.callLater(refreshPreviewSource)
        onStatusChanged: rememberImageStatus()
        Component.onCompleted: clearPreviousFace()
    }

    function menuIdentity(includeCard) { return JSON.stringify([backend.projectId, backend.bundlePath, controller.draft.artifact_id || "", includeCard ? selectedCardId : ""]) }
    function templateMetadataMatches(metadata) {
        const source = frontTemplate && frontTemplate.source
        return !!(source && metadata && metadata.source
            && source.artifact_id === metadata.source.artifact_id && source.revision_id === metadata.source.revision_id)
    }
    function rememberTemplateMetadata() {
        if (templateMetadataMatches(previewSnapshot && previewSnapshot.template)) cachedTemplateMetadata = previewSnapshot.template
    }
    function copy(value) { return JSON.parse(JSON.stringify(value)) }
    function pin(item) { return {artifact_id: item.id, revision_id: item.acceptedRevisionId} }
    function synchronize() {
        composition = copy(controller.draft.composition || {cards: []})
        if (!cards.some(c => c.id === selectedCardId)) selectedCardId = cards.length ? cards[0].id : ""
        dirty = false
        if (layoutBatchUndo && !layoutBatchUndoMatches()) layoutBatchUndo = null
        if (cardRemoval && (cardRemoval.identity !== menuIdentity(false)
            || cards.some(card => card.id === cardRemoval.card.id))) cardRemoval = null
    }
    function changed(next, group = "") {
        if (versionSaving) return false
        const wasSearchingForSelection = cardQuery.length && visibleRows.some(row => row.card.id === selectedCardId)
        history.remember(composition, selectedCardId, group)
        layoutBatchUndo = null
        composition = next; dirty = true; localError = ""
        if (wasSearchingForSelection && currentCard && !visibleRows.some(row => row.card.id === selectedCardId)) cardQuery = ""
        controller.invalidateDraft(); saveTimer.restart()
        return true
    }
    function saveEdit(next, batchId = "") {
        if (versionSaving) return false
        const textError = templateTextError(next)
        if (textError.length) { localError = textError; return false }
        const before = composition, cardId = selectedCardId
        saveTimer.stop()
        if (!controller.save(next)) {
            if (dirty) saveTimer.restart()
            return false
        }
        if (before !== composition) history.remember(before, cardId, "", batchId)
        layoutBatchUndo = null; localError = ""
        if (visible) previewTimer.restart()
        return true
    }
    function applySharedFrame(digest, previewDigest, patches, batchId) {
        const before = composition, cardId = selectedCardId
        if (dirty || versionSaving || !controller.applyFrame(digest, previewDigest, patches)) return false
        history.remember(before, cardId, "", batchId)
        layoutBatchUndo = null
        localError = ""
        previewTimer.restart()
        return true
    }
    function restoreDraft(redo) {
        if (versionSaving) return false
        return history.restore(redo, composition, selectedCardId, (snapshot, cardId) => {
            saveTimer.stop()
            if (templateTextError(snapshot).length) {
                composition = snapshot; dirty = true
                controller.invalidateDraft()
            } else if (!controller.save(snapshot)) {
                if (dirty) saveTimer.restart()
                return false
            } else if (dirty) {
                // A quick undo can return to the saved draft before the edited text was autosaved.
                synchronize()
            }
            layoutBatchUndo = null; localError = ""
            if (!revealCard(cardId) && cards.length) revealCard(cards[0].id)
            previewTimer.restart()
            return true
        })
    }
    function setField(key, value) {
        if (composition[key] === value) return
        const next = copy(composition); next[key] = value
        changed(next, typeof value === "string" ? "set:" + key : "")
    }
    function setTemplateText(slot, value) {
        if (!frontTemplate || !currentCard) return
        const fields = copy(currentCard.template_fields || {})
        Object.defineProperty(fields, slot, {value: value, enumerable: true, writable: true, configurable: true})
        setCardField("template_fields", fields, false, "template:" + slot)
    }
    function templateTextError(draft) {
        if (!draft.front_template) return ""
        for (const [index, card] of (draft.cards || []).entries()) {
            for (const [slot, value] of Object.entries(card.template_fields || {})) {
                const error = templateFields.textError(value)
                if (error.length)
                    return qsTr("Card %1, %2. %3").arg(index + 1).arg(templateFields.fieldLabel(slot)).arg(error)
            }
        }
        return ""
    }
    function saveTemplatePalette(name, colors, identity) {
        if (!frontTemplate || !currentCard || identity !== menuIdentity(true) || !flush()) return false
        const next = copy(composition)
        const palettes = next.front_template.palettes || {}
        Object.defineProperty(palettes, name, {value: colors, enumerable: true, writable: true, configurable: true})
        next.front_template.palettes = palettes
        next.cards.find(card => card.id === selectedCardId).palette = name
        return saveEdit(next)
    }
    function setCardField(key, value, saveImmediately = false, group = "") {
        if (!currentCard) return false
        if (currentCard[key] === value) return true
        if (key === "layout" && value && !composition.layout) {
            localError = qsTr("Choose a flexible default layout for this set before changing a card’s layout."); return false
        }
        if (!saveImmediately && key === "layout" && value && value.mode !== "blocks" && value.blocks === undefined
            && currentCard.layout && currentCard.layout.blocks !== undefined) {
            value = copy(value); value.blocks = copy(currentCard.layout.blocks)
        }
        if (value && typeof value === "object" && JSON.stringify(value) === JSON.stringify(currentCard[key])) return true
        const nextCards = cards.slice(), index = nextCards.findIndex(c => c.id === selectedCardId)
        const edited = Object.assign({}, currentCard, {[key]: value})
        if (key === "rules") edited.text_material = null
        nextCards[index] = edited
        const next = Object.assign({}, composition, {cards: nextCards})
        if (saveImmediately) return saveEdit(next)
        const textField = typeof value === "string" && key !== "palette"
        return changed(next, (group || textField) ? selectedCardId + ":" + (group || key) : "")
    }
    function flush() {
        if (versionSaving) return false
        saveTimer.stop()
        if (!dirty) return true
        if (templateDraftError.length) return false
        if (!controller.save(composition)) return false
        history.editGroup = ""
        dirty = false; if (visible) previewTimer.restart(); return true
    }
    function layoutContextIdentity() {
        return JSON.stringify([backend.projectId, backend.bundlePath, controller.draft.artifact_id || "",
            controller.draft.draft_digest || "", composition])
    }
    function blockContextIdentity() {
        return JSON.stringify([layoutContextIdentity(), selectedCardId, controller.source])
    }
    function commitBlockLayout(value, identity) {
        if (dirty || identity !== blockContextIdentity() || !currentCard || !composition.layout) {
            localError = qsTr("The card changed. Reopen the block editor before changing its layout."); return false
        }
        return setCardField("layout", value, true)
    }
    function openBlockEditor() {
        if (!flush() || !currentCard) return false
        if (!composition.layout) {
            localError = qsTr("Choose a flexible default layout for this set before changing a card’s layout.")
            openSetLayout(); return false
        }
        if (!currentCardPreviewSource && !controller.showCard(selectedCardId)) return false
        openCardLayout()
        showBlockLayoutChoices = false; blockEditingRequested = true
        return blockEditor.enter()
    }
    function openPresetSave(perCard) {
        if (perCard && (blockEditor.gestureActive || blockEditor.pendingLayout !== null)) {
            localError = qsTr("Finish or discard the current block change before using presets."); return false
        }
        if (!flush()) return false
        if (!composition.layout) {
            localError = qsTr("Choose a flexible layout before saving or applying presets."); openSetLayout(); return false
        }
        if (!currentCardPreviewSource && !controller.showCard(selectedCardId)) return false
        const value = perCard ? currentLayout : previewSnapshot.default_layout || ({})
        presetSave.openForLayout(value, layoutContextIdentity()); return true
    }
    function openBatchLayout() {
        if (blockEditor.gestureActive || blockEditor.pendingLayout !== null) {
            localError = qsTr("Finish or discard the current block change before using presets."); return false
        }
        if (!flush()) return false
        if (!composition.layout) {
            localError = qsTr("Choose a flexible layout before saving or applying presets."); openSetLayout(); return false
        }
        batchLayout.openForCards(cards, selectedCardId, layoutContextIdentity()); return true
    }
    function layoutBatchUndoMatches() {
        return !!layoutBatchUndo && !dirty && layoutBatchUndo.context === menuIdentity(false)
            && layoutBatchUndo.digest === (controller.draft.draft_digest || "")
            && layoutBatchUndo.source === JSON.stringify(controller.source)
            && layoutBatchUndo.after === JSON.stringify(composition)
    }
    function applyLayoutToCards(configuration, cardIds, identity) {
        if (dirty || identity !== layoutContextIdentity() || !composition.layout) {
            localError = qsTr("The card set changed. Reopen this window before applying a layout.")
            batchLayout.error = localError; return false
        }
        const layout = layoutPresets.validatedConfiguration(configuration), ids = new Set(cardIds)
        if (!Object.keys(layout).length || !ids.size || ids.size !== cardIds.length
            || cardIds.some(id => !cards.some(card => card.id === id))) return false
        const next = copy(composition)
        for (const card of next.cards) if (ids.has(card.id)) card.layout = copy(layout)
        if (JSON.stringify(next) === JSON.stringify(composition)) { batchLayout.close(); return true }
        if (!saveEdit(next)) { batchLayout.error = controller.error; return false }
        layoutBatchUndo = {context: menuIdentity(false), after: JSON.stringify(composition),
            digest: controller.draft.draft_digest || "", source: JSON.stringify(controller.source)}
        localError = ""; if (visible) previewTimer.restart(); batchLayout.close(); return true
    }
    function undoLayoutBatch() {
        if (!layoutBatchUndoMatches()) {
            localError = qsTr("The cards changed after the batch. Your later edits were kept."); return false
        }
        return restoreDraft(false)
    }
    function setBackConfiguration(value) {
        if (sessionProject !== backend.projectId || sessionPath !== backend.bundlePath) return false
        const next = copy(composition)
        if (value) next.back = copy(value)
        else delete next.back
        if (JSON.stringify(next) === JSON.stringify(composition)) return true
        changed(next); return true
    }
    function beginBackImageImport() {
        if (!composition.back || composition.back.mode !== "image" || !flush()) return false
        backImport.targetIdentity = layoutContextIdentity(); backImport.open(); return true
    }
    function importBackArtwork(file, identity) {
        if (identity !== layoutContextIdentity() || !composition.back || composition.back.mode !== "image") return false
        const previous = new Set(backend.artifacts.map(item => item.id))
        if (!backend.importRaster(file)) return false
        const added = backend.artifacts.filter(item => !previous.has(item.id) && item.kindKey === "image_raster" && item.hasAcceptedRevision)
        if (added.length !== 1) {
            localError = qsTr("The image was imported. Choose it from the project’s accepted images for the card back."); return false
        }
        const next = copy(composition.back); next.artwork = pin(added[0])
        return setBackConfiguration(next) && flush()
    }
    function openWorkspace(artifactId) {
        orderSelection = []; orderAnchorId = ""
        clearCardFilter(); checkedDigest = ""; pendingReview = null
        if (sessionProject !== backend.projectId || sessionPath !== backend.bundlePath) {
            sessionProject = backend.projectId; sessionPath = backend.bundlePath; dirty = false; composition = ({cards: []})
            selectedCardId = ""; history.clear()
        }
        if (!flush()) return
        controller.refresh()
        if (artifactId && artifactId.length) {
            if (!loadKit(artifactId)) return
        } else if (!controller.draft.artifact_id) {
            if (!loadKit(savedKits.length > 1 ? savedKits[1].id : "")) return
        } else {
            synchronize(); showLoadedCard()
        }
        open()
    }
    function newKit() {
        if (flush() && loadKit("")) clearCardFilter()
    }
    function requestReloadDraft() { if (dirty) reloadConfirmation.open(); else reloadSavedDraft() }
    function reloadSavedDraft() {
        saveTimer.stop()
        if (controller.draft.artifact_id) loadKit(controller.draft.artifact_id)
    }
    function selectKit(artifactId) {
        if (artifactId && flush() && loadKit(artifactId)) clearCardFilter()
    }
    function loadKit(artifactId) {
        automaticSaveDigest = ""
        previewTimer.stop(); loadingKit = true
        const loaded = artifactId ? controller.load(artifactId) : controller.beginNew()
        if (loaded) {
            orderSelection = []; orderAnchorId = ""
            history.clear(); layoutBatchUndo = null; checkedDigest = ""
            synchronize()
        }
        loadingKit = false
        if (loaded) showLoadedCard()
        return loaded
    }
    function showLoadedCard() {
        previewTimer.restart()
    }
    function clearCardFilter() { cardQuery = ""; attentionOnly = false }
    function matchesCardQuery(card, position, query) {
        if (!query.length) return true
        return [cardName(card), card.id, String(position).padStart(2, "0"), card.card_type, card.rules]
            .concat(Object.values(card.template_fields || {}))
            .some(value => String(value || "").toLocaleLowerCase().includes(query))
    }
    function revealCard(cardId) {
        const index = cards.findIndex(card => card.id === cardId)
        if (index < 0) return false
        if (!matchesCardQuery(cards[index], index + 1, cardQuery.trim().toLocaleLowerCase())) cardQuery = ""
        selectedCardId = cardId
        revealRepairedCard()
        return true
    }
    function revealRepairedCard() {
        if (attentionOnly && !dirty && currentCard && previewCardsById[selectedCardId]
            && !cardNeedsAttention(currentCard)) attentionOnly = false
    }
    function addCard() {
        const next = copy(composition)
        const id = nextCardId(new Set(next.cards.map(c => c.id)))
        next.cards.push({id: id, title: "", card_type: "", cost: "", rules: "", stats: "", flavor: "", art_prompt: "", quantity: 1, artwork: null, text_material: null})
        clearCardFilter(); changed(next); selectedCardId = id
    }
    function assistantIdentity() { return JSON.stringify([backend.projectId, backend.bundlePath, controller.draft, composition]) }
    function ensureAssistantLayout() {
        if (composition.layout) return true
        localError = qsTr("Choose a flexible layout or start a new set before creating cards with AI. The saved cards keep their original layout until you choose.")
        openSetLayout(); return false
    }
    function openAssistant() {
        if (!flush() || !ensureAssistantLayout()) return false
        appendSaveError = ""; assistantDialog.open(); return true
    }
    function saveAppendedCards(next, firstCardId) {
        appendSaveError = ""
        // Keep the draft and reviewed candidate intact until saving succeeds.
        if (!saveEdit(next)) { appendSaveError = templateDraftError || controller.error; return false }
        clearCardFilter(); localError = ""; selectedCardId = firstCardId
        if (visible) previewTimer.restart()
        return true
    }
    function appendAssistantCards(rows, identity) {
        if (identity !== assistantIdentity() || !rows.length || rows.length > 16) {
            localError = qsTr("The card set changed. Generate again for the current draft."); return false
        }
        if (!ensureAssistantLayout()) return false
        const next = copy(composition)
        next.cards = copy(CardListImport.effectiveCards(composition))
        if (next.cards.length + rows.length > 64) { localError = qsTr("This set already contains 64 cards."); return false }
        const ids = new Set(next.cards.map(c => c.id))
        for (const row of rows) {
            if (typeof row.title !== "string" || typeof row.rules !== "string" || !row.title.trim().length || !row.rules.trim().length) return false
            const id = nextCardId(ids); ids.add(id)
            next.cards.push({id: id, title: row.title, rules: row.rules, art_prompt: row.art_prompt || "",
                card_type: "", cost: "", stats: "", flavor: "", quantity: 1, artwork: null, text_material: null,
                layout: {mode: "text"}})
        }
        if (CardListImport.utf8Length(JSON.stringify(next)) > 60 * 1024) {
            localError = qsTr("This list is too large for these cards. Add a smaller group."); return false
        }
        if (!saveAppendedCards(next, next.cards[next.cards.length - rows.length].id)) return false
        assistantDialog.close(); return true
    }
    function nextCardId(ids) {
        let id
        do { id = "card-" + Date.now().toString(36) + "-" + (cardIdSequence++).toString(36) } while (ids.has(id))
        return id
    }
    function duplicateCard() {
        if (!currentCard || cards.length >= 64) return false
        const next = copy(composition), index = next.cards.findIndex(c => c.id === selectedCardId)
        const duplicate = copy(currentCard)
        duplicate.id = nextCardId(new Set(next.cards.map(c => c.id)))
        next.cards.splice(index + 1, 0, duplicate)
        clearCardFilter(); changed(next); selectedCardId = duplicate.id; return true
    }
    function openCardList() {
        if (!flush()) return
        listApplied = false; appendSaveError = ""; listFirstHeader = false; listText.text = ""; listDialog.open(); listText.focusEditor()
    }
    function cardListError() {
        const result = listPreview
        switch (result.error) {
        case "empty": return qsTr("Paste at least one card title or text to begin.")
        case "too_large": case "composition_size": return qsTr("This list is too large for these cards. Add a smaller group.")
        case "too_many_cards": return qsTr("A set can contain up to 64 cards. Add fewer rows or start a new set.")
        case "columns": return qsTr("Row %1 has more than three columns. Use title, text and image description.").arg(result.line)
        case "content": return qsTr("Row %1 needs a title or text. An image description alone is not printable content.").arg(result.line)
        case "heading": return qsTr("Use title, text or image description as column headings, or turn off the heading option.")
        case "field_length": return qsTr("Row %1 has too much text. Shorten its title, rules or artwork description.").arg(result.line)
        case "quote": return qsTr("Check the quotation marks around row %1. Copying the cells again may help.").arg(result.line)
        case "invalid_text": return qsTr("Row %1 contains unsupported text. Remove hidden control characters and try again.").arg(result.line)
        default: return ""
        }
    }
    function appendCardList() {
        const result = CardListImport.parse(listText.text, composition, listFirstHeader)
        if (listApplied || result.error.length || !result.rows.length) return false
        const next = copy(composition)
        next.cards = copy(CardListImport.effectiveCards(composition))
        const ids = new Set(next.cards.map(c => c.id))
        for (const row of result.rows) {
            const id = nextCardId(ids)
            ids.add(id)
            const card = {id: id, title: row.title, rules: row.rules, art_prompt: row.art_prompt,
                card_type: "", cost: "", stats: "", flavor: "", quantity: 1, artwork: null, text_material: null}
            if (next.layout) card.layout = {mode: "text"}
            next.cards.push(card)
        }
        if (!saveAppendedCards(next, next.cards[next.cards.length - result.rows.length].id)) return false
        listApplied = true; listDialog.close(); return true
    }
    function selectCardForOrder(id, modifiers) {
        let ids = []
        if (modifiers & Qt.ShiftModifier) {
            const anchor = visibleRows.findIndex(row => row.card.id === (orderAnchorId || selectedCardId))
            const target = visibleRows.findIndex(row => row.card.id === id)
            if (anchor >= 0 && target >= 0)
                ids = visibleRows.slice(Math.min(anchor, target), Math.max(anchor, target) + 1).map(row => row.card.id)
        } else {
            if (modifiers & Qt.ControlModifier)
                ids = orderCardIds.includes(id) ? orderCardIds.filter(cardId => cardId !== id) : [...orderCardIds, id]
            orderAnchorId = id
        }
        selectedCardId = ids.length && !ids.includes(id) ? ids[0] : id
        orderSelection = ids.length > 1 ? ids : []
    }
    function applyOrder(next) {
        if (!canReorderCards || !next.some((card, index) => card.id !== cards[index].id)) return false
        return changed(Object.assign({}, composition, {cards: next}))
    }
    function canMoveCard(delta) {
        return (delta === -1 || delta === 1) && canReorderCards && cards.some((card, index) => orderCardIds.includes(card.id)
            && cards[index + delta] && !orderCardIds.includes(cards[index + delta].id))
    }
    function moveCard(delta) {
        if (!canMoveCard(delta)) return false
        const next = cards.slice()
        // Move adjacent selections together without reversing their order.
        for (let index = delta < 0 ? 1 : next.length - 2; index >= 0 && index < next.length; index -= delta) {
            const other = index + delta
            if (!orderCardIds.includes(next[index].id) || orderCardIds.includes(next[other].id)) continue
            const card = next[index]
            next[index] = next[other]
            next[other] = card
        }
        return applyOrder(next)
    }
    function moveCardsTo(ids, position) {
        if (!Number.isInteger(position) || position < 1 || position > cards.length - ids.length + 1) return false
        const moving = cards.filter(card => ids.includes(card.id))
        if (!moving.length || moving.length !== ids.length) return false
        const remaining = cards.filter(card => !ids.includes(card.id))
        remaining.splice(position - 1, 0, ...moving)
        return applyOrder(remaining)
    }
    function openMovePosition() {
        if (!canReorderCards || !orderCardIds.length || orderCardIds.length === cards.length) return false
        movePositionDialog.ids = orderCardIds.slice()
        movePositionDialog.identity = orderIdentity
        movePosition.value = cards.findIndex(card => orderCardIds.includes(card.id)) + 1
        movePositionDialog.open()
        return true
    }
    function removeCard() {
        if (!currentCard || cards.length < 2) return false
        const next = copy(composition), index = next.cards.findIndex(c => c.id === selectedCardId)
        cardRemoval = {identity: menuIdentity(false), card: next.cards[index], title: cardName(currentCard), index: index,
            left: index > 0 ? next.cards[index - 1].id : "", right: index + 1 < next.cards.length ? next.cards[index + 1].id : ""}
        next.cards.splice(index, 1)
        changed(next)
        revealCard(next.cards[Math.min(index, next.cards.length - 1)].id)
        return true
    }
    function undoCardRemoval() {
        if (!canUndoCardRemoval) return false
        const removal = cardRemoval, next = copy(composition)
        const right = next.cards.findIndex(c => c.id === removal.right)
        const left = next.cards.findIndex(c => c.id === removal.left)
        const index = right >= 0 ? right : left >= 0 ? left + 1 : Math.min(removal.index, next.cards.length)
        next.cards.splice(index, 0, removal.card)
        const previous = history.undoStack[history.undoStack.length - 1]
        if (previous && JSON.stringify(previous.composition) === JSON.stringify(next)) {
            if (!restoreDraft(false)) return false
        } else if (!saveEdit(next)) return false
        cardRemoval = null
        revealCard(removal.card.id); previewTimer.restart()
        return true
    }
    function cardState(card) {
        if (!card) return ""
        const state = dirty ? null : previewCardsById[card.id]
        const issues = state ? state.issues || [] : []
        if (issues.indexOf("image_crop_limit") >= 0) return qsTr("Use the full image or artwork with different proportions")
        if (issues.indexOf("layout_overflow") >= 0) return qsTr("Shorten text or change the layout")
        if (issues.indexOf("empty_content") >= 0) return qsTr("Add an image or text")
        if (issues.indexOf("missing_artwork") >= 0) return qsTr("Add an image")
        if (issues.indexOf("missing_text") >= 0 || issues.indexOf("missing_title") >= 0 || issues.indexOf("missing_body") >= 0) return qsTr("Add text")
        if (state && state.content_ready) return qsTr("Ready")
        return qsTr("Ready to check")
    }
    function cardName(card) {
        const slot = frontTemplate ? frontTemplate.bindings.title : null
        const value = slot && card.template_fields && Object.prototype.hasOwnProperty.call(card.template_fields, slot)
            ? card.template_fields[slot] : ""
        if (value.trim().length) return value
        if ((card.title || "").trim().length) return card.title
        if ((card.rules || "").trim().length) return card.rules.trim().split("\n")[0]
        const image = card.artwork ? backend.artifacts.find(item => item.id === card.artwork.artifact_id) : null
        return image ? image.name : qsTr("Untitled card")
    }
    function cardNeedsAttention(card) {
        const state = previewCardsById[card.id]
        return !dirty && !!state && !state.content_ready && (state.issues || []).length > 0
    }
    function checkCards() {
        if (!visible || !currentSession || controller.reviewing || printDialog.visible || !flush()) return false
        checkedDigest = ""
        localError = ""
        return startCardReview(false)
    }
    function reviewTarget() {
        return {artifact_id: draftSnapshot.artifact_id, draft_digest: thumbnailDraftDigest,
            identity: menuIdentity(false), generation: controller.reviewGeneration}
    }
    function isCurrentReviewTarget(target) {
        return visible && currentSession && !dirty && target.identity === menuIdentity(false)
            && target.draft_digest === thumbnailDraftDigest && target.generation === controller.reviewGeneration
    }
    function startCardReview(forPrint) {
        const target = reviewTarget()
        if (!controller.reviewAsync(selectedCardId)) return false
        pendingReview = {target: target, forPrint: forPrint}
        return true
    }
    function finishCardReview(artifactId, draftDigest, success) {
        const adoption = printDialog.draftAcceptance
        if (adoption && adoption.draft.artifact_id === artifactId && adoption.draft.draft_digest === draftDigest) {
            if (!success || !printDialog.isCurrentPreflight(adoption) || !isCurrentReviewTarget(adoption.draft)
                || !controller.acceptReviewedVersion(artifactId, draftDigest))
                printDialog.finishDraftAcceptance(artifactId, draftDigest, null, controller.error)
            return
        }
        const review = pendingReview
        if (!review || review.target.artifact_id !== artifactId || review.target.draft_digest !== draftDigest) return
        pendingReview = null
        if (!success || !controller.hasReview || !isCurrentReviewTarget(review.target)) return
        if (review.forPrint) {
            openPrintLayout()
            return
        }
        checkedDigest = thumbnailDraftDigest
        if (attentionCards.length) {
            cardQuery = ""; attentionOnly = true
            if (!cardNeedsAttention(currentCard || ({}))) revealCard(attentionCards[0].id)
        }
    }
    function hiddenDescription() {
        const names = []
        if (hiddenContent.artwork) names.push(qsTr("image"))
        const labels = {title: qsTr("title"), rules: qsTr("body text"), text_material: qsTr("accepted text"),
            card_type: qsTr("type"), cost: qsTr("cost"), stats: qsTr("stats"), flavor: qsTr("additional text")}
        for (const key of hiddenContent.text_fields || []) if (labels[key]) names.push(labels[key])
        return names.length ? qsTr("This layout hides %1. The content is kept.").arg(names.join(" · ")) : ""
    }
    function removeArtwork() {
        if (!currentCard || !currentCard.artwork) return false
        setCardField("artwork", null)
        return flush()
    }
    function setCanvas(width, height) {
        const next = copy(composition)
        if (next.canvas_width === width && next.canvas_height === height) return
        next.canvas_width = width; next.canvas_height = height
        if (!next.layout) next.layout = {mode: "auto"}
        changed(next)
    }
    function beginCardImages() {
        if (!flush()) return false
        if (!composition.layout && !frontTemplate) {
            localError = qsTr("Choose a flexible layout or start a new set before adding complete card images. The saved cards keep their original layout until you choose.")
            openSetLayout(); return false
        }
        return imageIntake.chooseFiles()
    }
    function canAppendImage(cardId) {
        return (!!composition.layout || !!frontTemplate) && (cards.some(card => card.id === cardId) || imageIntakeCards.length < 64)
    }
    function appendImportedCard(source, cardId, width, height, useShape, projectId, projectPath, kitId, batchOrder) {
        if (projectId !== backend.projectId || projectPath !== backend.bundlePath || kitId !== controller.draft.artifact_id)
            return {ok: false, message: qsTr("The project or card set changed. Reopen the image list.")}
        const existing = cards.find(card => card.id === cardId)
        if (existing) {
            if (JSON.stringify(existing.artwork) !== JSON.stringify(source))
                return {ok: false, message: qsTr("This card changed. Keep its current content and reopen the image list.")}
            return {ok: flush(), message: controller.error}
        }
        if (!canAppendImage(cardId)) return {ok: false, message: qsTr("This set already contains 64 cards.")}
        const next = copy(composition)
        next.cards = copy(imageIntakeCards)
        let notice = ""
        if (useShape && next.cards.length === 0 && width > 0 && height > 0) {
            if (width / height < 0.1 || width / height > 10) {
                notice = qsTr("This image is unusually narrow or wide. The set’s proportions were kept, and the complete image will fit inside the card.")
            } else {
                const scale = Math.min(2400 / Math.max(width, height), Math.max(1, 240 / Math.min(width, height)))
                next.canvas_width = Math.round(width * scale)
                next.canvas_height = Math.round(height * scale)
            }
        }
        const card = {id: cardId, title: "", card_type: "", cost: "", rules: "", stats: "", flavor: "", art_prompt: "",
            quantity: 1, artwork: source, text_material: null}
        if (!frontTemplate) card.layout = {mode: "image", image_fit: "contain", padding_percent: 0, border: false}
        const later = (batchOrder || []).slice((batchOrder || []).indexOf(cardId) + 1)
        const insertion = next.cards.findIndex(item => later.indexOf(item.id) >= 0)
        next.cards.splice(insertion < 0 ? next.cards.length : insertion, 0, card)
        const batchId = batchOrder && batchOrder.length ? batchOrder[0] : ""
        if (!saveEdit(next, batchId)) return {ok: false, message: templateDraftError || controller.error}
        revealCard(cardId)
        if (notice.length) localError = notice
        return {ok: true, message: notice}
    }
    function acceptAndPrint() {
        if (!visible || !currentSession || cardPrint.running || printDialog.visible
            || controller.reviewing || !flush()) return false
        previewTimer.stop()
        localError = ""
        return controller.currentAccepted || controller.hasReview ? openPrintLayout() : startCardReview(true)
    }
    function dismissPrintLayout() {
        if (!printDialog.visible) return false
        printDialog.closeLayout()
        return true
    }
    function openPrintLayout(preflight = null) {
        const preview = controller.preview
        if (!preflight && !controller.currentAccepted) {
            const cropLimited = (preview.cards || []).find(card => (card.issues || []).includes("image_crop_limit"))
            if (cropLimited) {
                revealCard(cropLimited.id); localError = imageCropMessage; return false
            }
            const blocker = (preview.cards || []).find(card =>
                (card.issues || []).some(issue => issue !== "layout_overflow"))
            if (blocker) {
                cardQuery = ""; attentionOnly = true
                revealCard(blocker.id)
                localError = qsTr("Complete the content needed by each card’s layout before printing.")
                return false
            }
        }
        const namedCards = cards.map(card => ({id: card.id, title: cardName(card)}))
        const defaults = preview.print_defaults
        const physicalSize = (preview.template || {}).print_size_mm || null
        if (controller.currentAccepted)
            return printDialog.openForSource(controller.source, defaults, namedCards, selectedCardId, physicalSize, preflight)
        return printDialog.openForDraft(reviewTarget(), defaults, namedCards, selectedCardId, physicalSize, preflight)
    }
    function adoptPrintDraft(target) {
        if (!isCurrentReviewTarget(target)) return false
        if (controller.hasReview) return controller.acceptReviewedVersion(target.artifact_id, target.draft_digest)
        // Backs-only preflight can succeed without building a front review. Adoption still reviews the saved draft.
        return controller.reviewAsync(printDialog.selectedCardId)
    }
    function saveVersion() {
        if (!canSaveVersion || !flush() || !controller.saveVersion(selectedCardId)) return false
        automaticSaveDigest = ""
        return true
    }
    function scheduleAutomaticVersion() {
        if (automaticSaveReady) automaticVersionTimer.restart()
        else automaticVersionTimer.stop()
    }
    function exportAcceptedFiles() {
        if (!flush() || !controller.canExport) return false
        zipExport.projectId = backend.projectId; zipExport.projectPath = backend.bundlePath
        zipExport.sourcePin = copy(controller.source); zipExport.open(); return true
    }
    function showInspectorPage(page) {
        inspectorPage = page
        if (chatPanel.open) chatPanel.hide()
    }
    function showCardContent() {
        showInspectorPage("content")
    }
    function openCardLayout() {
        if (!currentCard || frontTemplate) return false
        showInspectorPage("cardLayout")
        return true
    }
    function openSetLayout() {
        showInspectorPage("setLayout")
    }
    function openProjectSettings() {
        if (!backend.projectOpen || !flush()) return false
        projectSettings.open(); return true
    }
    function setProportions() {
        const width = composition.canvas_width || 750
        const height = composition.canvas_height || 1050
        let first = width, second = height
        while (second) {
            const remainder = first % second
            first = second; second = remainder
        }
        return (width / first) + " : " + (height / first)
    }
    function artworkName() {
        if (!currentCard || !currentCard.artwork) return qsTr("Add an image")
        const artwork = backend.artifacts.find(item => item.id === currentCard.artwork.artifact_id)
        return artwork ? artwork.name : qsTr("Selected image")
    }
    function bindArtwork(cardId, source) {
        if (sessionProject !== backend.projectId || sessionPath !== backend.bundlePath) return false
        const next = copy(composition), index = next.cards.findIndex(c => c.id === cardId)
        if (index < 0) return false
        next.cards[index].artwork = source; changed(next); return flush()
    }
    function previewRasterSize(viewWidth, viewHeight, canvasSize, ratio) {
        const scale = Math.min(viewWidth / canvasSize.width, viewHeight / canvasSize.height) * ratio
        return Qt.size(Math.max(1, Math.ceil(canvasSize.width * scale)),
            Math.max(1, Math.ceil(canvasSize.height * scale)))
    }
    function retryPreview() {
        if (faceUnavailable) return previews.retryCard(selectedCardId, thumbnailDraftDigest)
        if (!cardFace.imageFailed) return false
        cardFace.retryImage()
        return true
    }
    function openLargePreview() {
        if (largePreview.visible || !displayCardSource.length || canvas.previewUnavailable) return false
        largePreview.previewSource = displayCardSource
        largePreview.canvasWidth = previewCanvasSize.width
        largePreview.canvasHeight = previewCanvasSize.height
        largePreview.cardTitle = editingSetLayout ? qsTr("Layout preview") : currentCard ? cardName(currentCard) : ""
        largePreview.actualSize = true
        largePreview.open(); return true
    }
    function openChatArtworkPreview(reply, focusItem) {
        if (!chatOpen || chatPresentationBusy || largePreview.visible || !chatActions.artworkReady
            || !chatActions.ownsArtwork(reply)) return false
        const source = chatActions.artworkImageSource
        if (!source.toString().length) return false
        largePreview.chatDocument = chatActions.documentIdentity
        largePreview.chatFocusItem = focusItem
        largePreview.chatRequestId = reply.requestId
        largePreview.cardTitle = reply.text
        largePreview.actualSize = false
        largePreview.previewSource = source
        largePreview.open()
        return true
    }
    function openChatAttachmentPreview(source, name, focusItem) {
        if (!chatOpen || chatPresentationBusy || largePreview.visible || !source.toString().length) return false
        largePreview.chatDocument = chatActions.documentIdentity
        largePreview.chatFocusItem = focusItem
        largePreview.cardTitle = name
        largePreview.actualSize = false
        largePreview.previewSource = source
        largePreview.open()
        return true
    }
    function beginImageImport() {
        if (!currentCard || !flush()) return
        imageImport.cardId = selectedCardId; imageImport.projectId = backend.projectId
        imageImport.kitId = controller.draft.artifact_id; imageImport.projectPath = backend.bundlePath; imageImport.open()
    }
    function importArtwork(file, cardId, projectId, kitId, projectPath) {
        if (projectId !== backend.projectId || projectPath !== backend.bundlePath
            || kitId !== controller.draft.artifact_id || !cards.some(c => c.id === cardId)) return false
        const previous = new Set(backend.artifacts.map(a => a.id))
        if (!backend.importRaster(file)) return false
        const added = backend.artifacts.filter(a => !previous.has(a.id)
            && a.kindKey === "image_raster" && a.hasAcceptedRevision)
        if (added.length === 1) return bindArtwork(cardId, pin(added[0]))
        localError = qsTr("The image was imported. Choose it from accepted artwork to add it to this card.")
        return false
    }
    function artworkBrief() {
        const fields = currentCard.template_fields || ({})
        const artworkWindow = (previewSnapshot.template || {}).artwork_window
            || (currentLayout.mode === "image" ? {width: previewCanvasSize.width, height: previewCanvasSize.height} : {})
        return codexArtwork.makePrompt({name: cardName(currentCard), alternate: fields["name-en"] || "",
            stage: fields.stage || "", brief: composition.brief || "", style: composition.style || "",
            direction: currentCard.art_prompt || "", window: artworkWindow})
    }
    function focusCodexChat(currentCardOnly = false) {
        if (!chatAvailable || chatPresentationBusy || largePreview.visible) return
        if (currentCardOnly) {
            if (!currentCard) return
            chatPanel.restoredDraftNeedsTarget = false
            chatPanel.scope = "current"
            chatPanel.notice = ""
        } else if (chatPanel.restoredDraftNeedsTarget) {
            chatPanel.restoredDraftNeedsTarget = false
            restoreChatTarget(chatPanel.restoredDraftTarget)
        }
        imageMenu.close()
        chatPanel.show()
    }
    function beginChatProject(identity, brief) {
        if (identity !== menuIdentity(false) || !chatAvailable || chatPresentationBusy) return false
        focusCodexChat()
        return chatPanel.startWithBrief(brief)
    }
    function restoreChatTarget(target) {
        if (!target) {
            chatPanel.requireNewTarget()
            return
        }
        const available = cards.map(card => card.id)
        const ids = target.ids || []
        const scope = target.scope
        const valid = available.includes(target.referenceId) && ids.length > 0
            && new Set(ids).size === ids.length
            && ids.every(id => available.includes(id))
            && (scope === "current" ? ids.length === 1 && ids[0] === target.referenceId
                : scope === "selected" || (scope === "all" && ids.length === available.length))
        if (valid && revealCard(target.referenceId)) chatPanel.restoreScope(scope, ids)
        else chatPanel.requireNewTarget()
    }
    function toggleCodexChat() {
        if (largePreview.visible) return
        if (chatPanel.open) {
            chatPanel.hide()
            cardList.forceActiveFocus(Qt.ShortcutFocusReason)
        } else {
            focusCodexChat()
        }
    }
    function applyCodexArtwork() {
        if (!flush() || !codexArtwork.canApply) return false
        const before = composition, cardId = selectedCardId
        if (!codexArtwork.apply()) return false
        if (before !== composition) history.remember(before, cardId)
        layoutBatchUndo = null; localError = ""
        previewTimer.restart()
        return true
    }
    onDirtyChanged: {
        if (dirty) { pendingReview = null; checkedDigest = "" }
        else if (attentionOnly) Qt.callLater(revealRepairedCard)
    }
    onThumbnailDraftDigestChanged: {
        if (autoSaveVersions && currentSession && !loadingKit && !versionSaving)
            automaticSaveDigest = thumbnailDraftDigest
        if (pendingReview && pendingReview.target.draft_digest !== thumbnailDraftDigest) pendingReview = null
        previewTimer.restart()
        thumbnailTimer.restart()
    }
    onVisibleChanged: if (visible) previewTimer.restart(); else pendingReview = null
    onSelectedCardIdChanged: {
        if (!orderSelection.includes(selectedCardId)) orderSelection = []
        showHiddenText = false
        blockEditingRequested = false; showBlockLayoutChoices = false
        imageMenu.close(); cardActions.close()
        history.editGroup = ""
        if (!loadingKit) previewTimer.restart()
    }
    function resetInspectorScroll() {
        if (inspectorScroll.contentItem && inspectorScroll.contentItem.contentY !== undefined)
            inspectorScroll.contentItem.contentY = 0
    }
    onInspectorPageChanged: Qt.callLater(resetInspectorScroll)
    Keys.onEscapePressed: event => {
        event.accepted = chatOpen && !chatPresentationBusy && !largePreview.visible && !chatPromptComposing
        if (event.accepted) toggleCodexChat()
    }
    Connections {
        target: root.controller
        function onDocumentChanged() {
            root.synchronize()
            if (printDialog.pendingDraft && !printDialog.adoptingDraft
                && !root.isCurrentReviewTarget(printDialog.pendingDraft)) printDialog.closeLayout()
        }
        function onReviewFinished(artifactId, draftDigest, success) {
            root.finishCardReview(artifactId, draftDigest, success)
        }
        function onReviewedVersionFinished(artifactId, draftDigest, source) {
            const current = root.currentSession && root.controller.currentAccepted
                && source.artifact_id === root.controller.source.artifact_id
                && source.revision_id === root.controller.source.revision_id
            printDialog.finishDraftAcceptance(artifactId, draftDigest, current ? source : null, root.controller.error)
        }
    }
    Connections {
        target: root.backend
        function onProjectChanged() {
            if (root.sessionProject !== root.backend.projectId || root.sessionPath !== root.backend.bundlePath) {
                addMenu.close(); imageMenu.close(); cardActions.close()
                root.automaticSaveDigest = ""
                saveTimer.stop(); previewTimer.stop(); root.dirty = false; root.close()
                assistantDialog.close(); root.assistant.discard()
                presetSave.close(); batchLayout.close(); backImport.close(); root.layoutBatchUndo = null; root.cardRemoval = null
                history.clear()
                root.blockEditingRequested = false; root.showBlockLayoutChoices = false; blockEditor.cancelGesture()
                listDialog.close(); largePreview.close(); imageImport.close(); imagePicker.close()
                zipExport.close(); printDialog.close(); projectSettings.close()
                root.showCardContent()
            }
        }
    }

    CardDraftHistory { id: history }
    CardChatActions {
        id: chatActions
        objectName: "deckCardChatActions"
        workspace: root
        chat: root.codexChat
        conversationStore: root.conversationStore
        draftHistory: history
        selectionIdentity: chatPanel.selectionIdentity
        onRestoredConversationChanged: {
            if (!restoredConversation) return
            Qt.callLater(function() {
                if (chatActions.restoredConversation && root.chatAvailable && !root.chatPresentationBusy) {
                    if (!chatPanel.hasRestoredUnsentDraft) root.restoreChatTarget(chatActions.restoredTarget)
                    root.focusCodexChat()
                }
            })
        }
    }
    Shortcut {
        objectName: "deckFindCardsShortcut"
        sequences: [StandardKey.Find]
        context: Qt.WindowShortcut
        enabled: root.visible && root.currentSession && !blockEditor.gestureActive
        autoRepeat: false
        onActivated: {
            cardSearch.forceActiveFocus(Qt.ShortcutFocusReason)
            cardSearch.selectAll()
        }
    }
    Shortcut { sequences: [StandardKey.Undo]; enabled: root.visible && root.canUndoDraft && !chatPanel.usesPromptUndo; onActivated: root.restoreDraft(false) }
    Shortcut { sequences: [StandardKey.Redo]; enabled: root.visible && root.canRedoDraft && !chatPanel.usesPromptRedo; onActivated: root.restoreDraft(true) }
    Timer { id: saveTimer; interval: 500; onTriggered: root.flush() }
    Timer {
        id: automaticVersionTimer
        interval: 2000
        onTriggered: {
            if (!root.automaticSaveReady) return
            root.automaticSaveDigest = ""
            root.saveVersion()
        }
    }
    Timer {
        id: previewTimer
        interval: 0
        onTriggered: {
            if (root.loadingKit || !root.visible || !root.currentSession) return
            const draft = root.draftSnapshot
            root.previews.configure(draft.artifact_id || "", draft.draft_digest || "", draft.composition || ({}))
            const ids = root.visibleRows.map(row => row.card.id)
            const index = ids.indexOf(root.selectedCardId)
            const nearby = index < 0 ? [] : [ids[index + 1], ids[index - 1]].filter(id => !!id)
            root.previews.showCard(
                root.reviewedPreview.selected_card_id === root.selectedCardId ? "" : root.selectedCardId, nearby)
        }
    }
    FileDialog {
        id: imageImport
        property string cardId: ""
        property string projectId: ""
        property string projectPath: ""
        property string kitId: ""
        title: qsTr("Choose card artwork")
        nameFilters: [qsTr("Images (*.png *.jpg *.jpeg)")]
        onAccepted: {
            root.importArtwork(selectedFile, cardId, projectId, kitId, projectPath)
        }
    }
    FileDialog {
        id: backImport
        objectName: "cardBackImportDialog"
        property string targetIdentity: ""
        title: qsTr("Choose card back artwork")
        nameFilters: [qsTr("Images (*.png *.jpg *.jpeg)")]
        onAccepted: root.importBackArtwork(selectedFile, targetIdentity)
    }
    CardPresetSaveDialog { id: presetSave; store: root.layoutPresets; currentIdentity: root.layoutContextIdentity() }
    CardLayoutBatchDialog {
        id: batchLayout; store: root.layoutPresets; currentIdentity: root.layoutContextIdentity()
        onApplyRequested: (configuration, cardIds, identity) => root.applyLayoutToCards(configuration, cardIds, identity)
    }
    FileDialog {
        id: zipExport
        property string projectId: ""
        property string projectPath: ""
        property var sourcePin: ({})
        title: qsTr("Export accepted card files")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "zip"
        nameFilters: [qsTr("Card material archive (*.zip)")]
        onAccepted: root.exportKitFiles(selectedFile, projectId, projectPath, sourcePin)
    }
    contentItem: ColumnLayout {
        spacing: 0
        RowLayout {
            Layout.fillWidth: true; Layout.fillHeight: true; spacing: 0
            Rectangle {
                Layout.preferredWidth: root.narrowWorkbench ? 204 : 226
                Layout.fillHeight: true
                color: Theme.chrome
                ColumnLayout {
                    anchors.fill: parent; anchors.margins: 11; spacing: 8
                    RowLayout {
                        Layout.fillWidth: true
                        Label { Layout.fillWidth: true; text: qsTr("Cards"); font.pixelSize: Theme.fontBody; font.weight: Font.DemiBold; color: Theme.text }
                        Label { text: root.cards.length; font.pixelSize: Theme.fontSection; color: Theme.muted }
                        ShapeIconButton {
                            id: addButton
                            objectName: "cardKitAddMenuButton"
                            visible: !root.editingSetLayout
                            enabled: !root.versionSaving
                            buttonSize: 28; iconSize: 16
                            source: "../../icons/add.svg"; toolTipText: qsTr("Add cards")
                            onClicked: { addMenu.targetIdentity = root.menuIdentity(false); addMenu.popup(addButton, 0, addButton.height) }
                        }
                    }
                    Item {
                        Layout.fillWidth: true; implicitHeight: Theme.controlHeight
                        ShapeTextField {
                            id: cardSearch
                            objectName: "deckCardSearch"
                            anchors.fill: parent
                            leftPadding: 29; rightPadding: 29
                            text: root.cardQuery; placeholderText: qsTr("Search cards")
                            Accessible.name: placeholderText
                            onTextEdited: root.cardQuery = text
                            onAccepted: if (root.visibleRows.length) {
                                root.selectedCardId = root.visibleRows[0].card.id
                                cardList.forceActiveFocus()
                            }
                            Keys.onDownPressed: event => {
                                event.accepted = !cardSearch.inputMethodComposing && root.visibleRows.length > 0
                                    && (event.modifiers & ~Qt.KeypadModifier) === Qt.NoModifier
                                if (!event.accepted) return
                                if (cardList.currentIndex < 0) root.selectedCardId = root.visibleRows[0].card.id
                                cardList.forceActiveFocus(Qt.TabFocusReason)
                            }
                            Keys.onEscapePressed: event => {
                                event.accepted = !cardSearch.inputMethodComposing && root.cardQuery.length > 0
                                if (event.accepted) root.cardQuery = ""
                            }
                        }
                        ShapeIcon {
                            anchors.left: parent.left; anchors.leftMargin: 8; anchors.verticalCenter: parent.verticalCenter
                            width: 14; height: 14; size: 14; color: Theme.muted
                            source: "../../icons/search.svg"
                        }
                        ShapeIconButton {
                            anchors.right: parent.right; anchors.rightMargin: 3; anchors.verticalCenter: parent.verticalCenter
                            visible: root.cardQuery.length > 0
                            buttonSize: 26; iconSize: 13; source: "../../icons/close.svg"
                            toolTipText: qsTr("Clear search")
                            onClicked: { root.cardQuery = ""; cardSearch.forceActiveFocus() }
                        }
                    }
                    ShapeButton {
                        objectName: "deckCheckCards"
                        visible: !root.editingSetLayout || root.attentionOnly
                        enabled: root.attentionOnly || (!root.versionSaving && !root.controller.reviewing)
                        compact: true; quiet: true; alignContentLeft: true; iconSize: 14
                        iconSource: "../../icons/verified.svg"
                        selected: root.attentionOnly
                        text: root.attentionOnly ? qsTr("Show all cards")
                            : root.controller.reviewing ? qsTr("Checking cards…")
                            : root.attentionCards.length ? qsTr("%1 to check").arg(root.attentionCards.length)
                            : root.checkedDigest === root.thumbnailDraftDigest && root.checkedDigest.length && !root.dirty
                            ? qsTr("Cards checked") : qsTr("Check cards")
                        onClicked: if (root.attentionOnly) root.clearCardFilter(); else root.checkCards()
                    }
                    RowLayout {
                        visible: root.chatOpen
                        Layout.fillWidth: true
                        spacing: Theme.spaceXs
                        ShapeButton {
                            objectName: "deckCodexChatSelectVisible"
                            compact: true; quiet: true
                            text: root.cardQuery.trim().length || root.attentionOnly ? qsTr("Select shown") : qsTr("Select all")
                            enabled: root.visibleChatCardIds.some(id => !chatPanel.selectedCardIds.includes(id))
                            onClicked: chatPanel.addCards(root.visibleChatCardIds)
                        }
                        ShapeButton {
                            objectName: "deckCodexChatClearSelection"
                            compact: true; quiet: true
                            text: qsTr("Clear")
                            Accessible.name: qsTr("Clear chat card selection")
                            enabled: chatPanel.selectedCardIds.length > 0
                            onClicked: chatPanel.clearSelection()
                        }
                        Item { Layout.fillWidth: true }
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: root.chatOpen && chatPanel.selectedCardIds.length > 0
                        text: root.hiddenChatSelectionCount > 0
                            ? qsTr("%1 selected · %2 hidden by filters").arg(chatPanel.selectedCardIds.length).arg(root.hiddenChatSelectionCount)
                            : qsTr("%1 selected").arg(chatPanel.selectedCardIds.length)
                        color: Theme.muted; font.pixelSize: Theme.fontSection
                        wrapMode: Text.WordWrap
                    }
                    Label {
                        Layout.fillWidth: true; Layout.topMargin: 12
                        visible: root.visibleRows.length === 0
                        text: root.cardQuery.trim().length ? qsTr("No matching cards") : qsTr("No cards to check")
                        color: Theme.muted; wrapMode: Text.WordWrap
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        visible: root.orderCardIds.length > 1
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("%n card(s) selected for ordering", "", root.orderCardIds.length)
                            color: Theme.muted; font.pixelSize: Theme.fontSection
                            wrapMode: Text.WordWrap
                        }
                        ShapeButton {
                            text: qsTr("Move…")
                            compact: true; quiet: true
                            enabled: root.canReorderCards && root.orderCardIds.length < root.cards.length
                            onClicked: root.openMovePosition()
                        }
                    }
                    ListView {
                        id: cardList
                        objectName: "cardKitCardList"
                        readonly property int rowHeight: root.narrowWorkbench ? 66 : 72
                        Layout.fillWidth: true; Layout.fillHeight: true
                        model: root.visibleRows; spacing: 3; clip: true
                        currentIndex: root.visibleRows.findIndex(row => row.card.id === root.selectedCardId)
                        activeFocusOnTab: true
                        property var orderDrag: null
                        property point orderPoint: Qt.point(-1, -1)
                        readonly property int orderDropSlot: orderDrag && orderDrag.identity === root.orderIdentity
                            && orderPoint.x >= 0 && orderPoint.x <= width && orderPoint.y >= 0 && orderPoint.y <= height
                            ? Math.max(0, Math.min(count, Math.round((contentY - originY + orderPoint.y) / (rowHeight + spacing))))
                            : -1
                        function beginOrderDrag(cardId, location) {
                            if (!root.canReorderCards) return
                            if (!root.orderCardIds.includes(cardId)) root.selectCardForOrder(cardId, Qt.NoModifier)
                            else root.selectedCardId = cardId
                            forceActiveFocus(Qt.MouseFocusReason)
                            orderDrag = {sourceId: cardId, ids: root.orderCardIds.slice(), identity: root.orderIdentity}
                            orderPoint = location
                        }
                        function finishOrderDrag(cardId) {
                            if (orderDrag?.sourceId !== cardId) return
                            const ids = orderDrag.ids, slot = orderDropSlot
                            orderDrag = null
                            if (slot < 0 || !root.visibleRows.length) return
                            const boundary = slot < root.visibleRows.length ? root.visibleRows[slot].position - 1
                                : root.visibleRows[root.visibleRows.length - 1].position
                            const position = 1 + root.cards.slice(0, boundary).filter(card => !ids.includes(card.id)).length
                            root.moveCardsTo(ids, position)
                        }
                        // Route navigation through selectedCardId to keep the editor and list in sync.
                        keyNavigationEnabled: false
                        Keys.onPressed: event => {
                            const modifiers = event.modifiers & ~Qt.KeypadModifier
                            if (root.canReorderCards && modifiers === (Qt.ControlModifier | Qt.ShiftModifier)
                                && event.key === Qt.Key_M) {
                                event.accepted = root.openMovePosition()
                                return
                            }
                            if (root.canReorderCards && (modifiers === Qt.AltModifier
                                || modifiers === (Qt.AltModifier | Qt.ShiftModifier))
                                && (event.key === Qt.Key_Up || event.key === Qt.Key_Down)) {
                                const up = event.key === Qt.Key_Up
                                if (modifiers & Qt.ShiftModifier) root.moveCardsTo(root.orderCardIds,
                                    up ? 1 : root.cards.length - root.orderCardIds.length + 1)
                                else root.moveCard(up ? -1 : 1)
                                event.accepted = true
                                return
                            }
                            if (modifiers !== Qt.NoModifier || !count) return
                            let next = currentIndex
                            switch (event.key) {
                            case Qt.Key_Up: next = next < 0 ? count - 1 : next - 1; break
                            case Qt.Key_Down: ++next; break
                            case Qt.Key_Home: next = 0; break
                            case Qt.Key_End: next = count - 1; break
                            default: return
                            }
                            next = Math.max(0, Math.min(count - 1, next))
                            root.selectCardForOrder(root.visibleRows[next].card.id, Qt.NoModifier)
                            event.accepted = true
                        }
                        function keepCurrentVisible() { if (!orderDrag && currentIndex >= 0 && height > 0) positionViewAtIndex(currentIndex, ListView.Contain) }
                        onCurrentIndexChanged: Qt.callLater(keepCurrentVisible)
                        onModelChanged: Qt.callLater(keepCurrentVisible)
                        onCountChanged: { Qt.callLater(keepCurrentVisible); thumbnailTimer.restart() }
                        onHeightChanged: { Qt.callLater(keepCurrentVisible); thumbnailTimer.restart() }
                        onRowHeightChanged: { Qt.callLater(keepCurrentVisible); thumbnailTimer.restart() }
                        onContentYChanged: if (!thumbnailTimer.running) thumbnailTimer.start()
                        onVisibleChanged: if (visible) { Qt.callLater(keepCurrentVisible); thumbnailTimer.restart() }
                        Timer {
                            interval: 24; repeat: true
                            running: cardList.orderDropSlot >= 0
                                && (cardList.orderPoint.y < 32 || cardList.orderPoint.y > cardList.height - 32)
                            onTriggered: {
                                const step = cardList.orderPoint.y < 32 ? -12 : 12
                                const end = cardList.originY + Math.max(0, cardList.contentHeight - cardList.height)
                                cardList.contentY = Math.max(cardList.originY, Math.min(end, cardList.contentY + step))
                            }
                        }
                        Timer {
                            id: thumbnailTimer
                            interval: 45
                            onTriggered: {
                                if (!cardList.visible || cardList.height <= 0 || !root.browseDraftCurrent) return
                                const pitch = cardList.rowHeight + cardList.spacing
                                const top = cardList.contentY - cardList.originY
                                const first = Math.max(0, Math.floor(top / pitch) - 1)
                                const end = Math.min(cardList.count, Math.ceil((top + cardList.height) / pitch) + 1)
                                const ids = root.visibleRows.slice(first, end).map(row => row.card.id)
                                const selected = ids.indexOf(root.selectedCardId)
                                if (selected > 0) ids.unshift(ids.splice(selected, 1)[0])
                                root.previews.showRows(ids)
                            }
                        }
                        delegate: ItemDelegate {
                            id: cardRow
                            objectName: "cardKitRow-" + (cardRow.card.id || "")
                            required property var modelData
                            required property int index
                            property int pressModifiers: Qt.NoModifier
                            readonly property var card: modelData.card
                            width: ListView.view.width; height: cardList.rowHeight; padding: 6; hoverEnabled: true
                            onClicked: {
                                if (!cardRow.card.id) return
                                cardList.forceActiveFocus(Qt.MouseFocusReason)
                                root.selectCardForOrder(cardRow.card.id, cardRow.pressModifiers)
                                cardRow.pressModifiers = Qt.NoModifier
                            }
                            TapHandler {
                                onPressedChanged: if (pressed) cardRow.pressModifiers = point.modifiers
                            }
                            background: Rectangle {
                                radius: Theme.controlRadius
                                color: root.selectedCardId === cardRow.card.id || root.orderSelection.includes(cardRow.card.id)
                                    ? Theme.accentSoft : cardRow.hovered ? Theme.surfaceSubtle : "transparent"
                                Rectangle {
                                    readonly property bool afterLast: cardList.orderDropSlot === cardList.count
                                        && cardRow.index === cardList.count - 1
                                    visible: cardRow.index === cardList.orderDropSlot || afterLast
                                    x: 5; y: afterLast ? parent.height - height : 0
                                    width: parent.width - 10; height: 2
                                    radius: 1; color: Theme.textSoft
                                }
                            }
                            contentItem: RowLayout {
                                spacing: 8
                                ShapeCheckBox {
                                    objectName: "deckCodexChatSelectCard"
                                    readonly property string cardId: cardRow.card.id || ""
                                    visible: root.chatOpen
                                    enabled: cardId.length > 0
                                    Layout.preferredWidth: 18
                                    Layout.alignment: Qt.AlignVCenter
                                    Accessible.name: qsTr("Select %1 for chat").arg(root.cardName(cardRow.card))
                                    checked: chatPanel.selectedCardIds.includes(cardId)
                                    onToggled: chatPanel.setCardSelected(cardId, checked)
                                }
                                Rectangle {
                                    Layout.preferredWidth: root.narrowWorkbench ? 38 : 42
                                    Layout.preferredHeight: root.narrowWorkbench ? 54 : 60
                                    radius: 4; color: Theme.panelRaised; border.color: Theme.border
                                    CardPreviewImage {
                                        id: thumbnail
                                        objectName: "cardKitThumbnail-" + (cardRow.card.id || "")
                                        anchors.fill: parent
                                        opacity: root.editingSetLayout ? 0.66 : 1
                                        asynchronous: true
                                        previewIdentity: JSON.stringify([root.sessionProject, root.sessionPath,
                                            root.draftSnapshot.artifact_id || "", cardRow.card.id])
                                        candidateSource: root.browseDraftCurrent
                                            ? root.previews.thumbnails[cardRow.card.id] || "" : ""
                                        unavailable: root.browseDraftCurrent && !candidateSource.length
                                            && Object.prototype.hasOwnProperty.call(root.previews.thumbnails, cardRow.card.id)
                                    }
                                    ShapeIcon {
                                        anchors.centerIn: parent; size: 15; color: Theme.muted
                                        visible: !!cardRow.card.artwork && !thumbnail.previewReady && !thumbnail.retainedSource.length
                                        source: "../../icons/image.svg"
                                    }
                                    Label { anchors.centerIn: parent; visible: !cardRow.card.artwork && !thumbnail.previewReady && !thumbnail.retainedSource.length; text: "Aa"; font.pixelSize: Theme.fontSection; color: Theme.muted }
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true; Layout.minimumWidth: 0; spacing: 1
                                    Label { Layout.fillWidth: true; text: root.cardName(cardRow.card); textFormat: Text.PlainText; elide: Text.ElideRight; color: Theme.text; font.pixelSize: Theme.fontBody; font.weight: root.selectedCardId === cardRow.card.id ? Font.Medium : Font.Normal }
                                    RowLayout {
                                        Layout.fillWidth: true; Layout.preferredHeight: 24; spacing: 4
                                        Label { objectName: "cardKitPosition-" + cardRow.card.id; text: String(cardRow.modelData.position).padStart(2, "0") + "  ·  ×" + (cardRow.card.quantity || 1); color: Theme.muted; font.pixelSize: Theme.fontMeta }
                                        Rectangle { implicitWidth: 5; implicitHeight: 5; radius: 3; color: Theme.warning; visible: root.cardNeedsAttention(cardRow.card) }
                                        Item { Layout.fillWidth: true }
                                        Item {
                                            id: orderGrip
                                            objectName: "cardKitOrderGrip-" + cardRow.card.id
                                            visible: !root.editingSetLayout && root.cards.length > 1
                                            Layout.preferredWidth: 18; Layout.preferredHeight: 24
                                            ShapeIcon {
                                                anchors.centerIn: parent
                                                source: "../../icons/grip-vertical.svg"; size: 14; color: Theme.muted
                                                opacity: cardRow.hovered || root.orderCardIds.includes(cardRow.card.id) ? 1 : 0.55
                                            }
                                            HoverHandler {
                                                id: orderHover
                                                enabled: root.canReorderCards
                                                cursorShape: orderHandler.active ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                                            }
                                            ToolTip.visible: orderHover.hovered && !orderHandler.active
                                            ToolTip.delay: 450
                                            ToolTip.text: qsTr("Drag to reorder")
                                            DragHandler {
                                                id: orderHandler
                                                target: null
                                                enabled: root.canReorderCards
                                                onActiveChanged: {
                                                    if (active)
                                                        cardList.beginOrderDrag(cardRow.card.id, orderGrip.mapToItem(cardList, centroid.position))
                                                    else
                                                        Qt.callLater(cardList.finishOrderDrag, cardRow.card.id)
                                                }
                                                onCentroidChanged: if (active && cardList.orderDrag?.sourceId === cardRow.card.id)
                                                    cardList.orderPoint = orderGrip.mapToItem(cardList, centroid.position)
                                                onCanceled: if (cardList.orderDrag?.sourceId === cardRow.card.id) cardList.orderDrag = null
                                            }
                                        }
                                        ShapeIconButton {
                                            id: cardRowMenuButton
                                            objectName: "cardKitRowMenu-" + (cardRow.card.id || "")
                                            visible: !root.editingSetLayout && (cardRow.hovered || root.selectedCardId === cardRow.card.id)
                                            buttonSize: 24; iconSize: 14; source: "../../icons/more.svg"; toolTipText: qsTr("Card actions")
                                            onClicked: { root.selectedCardId = cardRow.card.id; cardActions.targetIdentity = root.menuIdentity(true); cardActions.popup(cardRowMenuButton, 0, cardRowMenuButton.height + 4) }
                                        }
                                    }
                                }
                            }
                        }
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: root.totalCopies === 1 ? qsTr("1 copy in this set") : qsTr("%1 copies in this set").arg(root.totalCopies)
                        font.pixelSize: Theme.fontSection; color: Theme.muted; wrapMode: Text.WordWrap
                    }
                }
            }
            Rectangle { Layout.fillHeight: true; implicitWidth: 1; color: Theme.border }
            ColumnLayout {
                Layout.fillWidth: true; Layout.fillHeight: true; spacing: 0
                Rectangle {
                    Layout.fillWidth: true; implicitHeight: 52; color: Theme.canvas
                    RowLayout {
                        anchors.fill: parent; anchors.leftMargin: 18; anchors.rightMargin: 16
                        spacing: 7
                        ColumnLayout {
                            Layout.fillWidth: true; Layout.minimumWidth: 0; spacing: 2
                            Label {
                                Layout.fillWidth: true; textFormat: Text.PlainText; color: Theme.text
                                font.pixelSize: Theme.fontTitle; font.weight: Font.DemiBold; elide: Text.ElideRight
                                text: root.editingSetLayout ? qsTr("Layout preview")
                                    : root.currentCard ? root.cardName(root.currentCard) : qsTr("Your card")
                            }
                            Label {
                                Layout.fillWidth: true; textFormat: Text.PlainText; color: Theme.muted
                                font.pixelSize: Theme.fontSection; elide: Text.ElideRight
                                text: root.editingSetLayout && root.currentCard
                                    ? root.cardName(root.currentCard)
                                    : qsTr("Card %1 of %2").arg(Math.max(1, root.cards.findIndex(c => c.id === root.selectedCardId) + 1)).arg(root.cards.length)
                            }
                        }
                        ShapeIconButton { objectName: "deckMoveCardUp"; visible: !root.editingSetLayout; buttonSize: 28; iconSize: 16; source: "../../icons/arrow-up.svg"; toolTipText: qsTr("Move card up") + " (" + root.orderUpShortcut + ")"; enabled: root.canMoveCard(-1); onClicked: root.moveCard(-1) }
                        ShapeIconButton { objectName: "deckMoveCardDown"; visible: !root.editingSetLayout; buttonSize: 28; iconSize: 16; source: "../../icons/arrow-down.svg"; toolTipText: qsTr("Move card down") + " (" + root.orderDownShortcut + ")"; enabled: root.canMoveCard(1); onClicked: root.moveCard(1) }
                        ShapeIconButton { objectName: "deckDuplicateCard"; visible: !root.editingSetLayout; buttonSize: 28; iconSize: 16; source: "../../icons/duplicate.svg"; toolTipText: qsTr("Duplicate card"); enabled: !root.versionSaving && root.currentCard !== null && root.cards.length < 64; onClicked: root.duplicateCard() }
                        ShapeIconButton { objectName: "cardKitEnlargePreview"; Layout.leftMargin: 4; buttonSize: 28; iconSize: 16; source: "../../icons/zoom-in.svg"; toolTipText: qsTr("Enlarge"); enabled: root.displayCardSource.length > 0 && !canvas.previewUnavailable; onClicked: root.openLargePreview() }
                    }
                }
                Rectangle {
                    id: canvas
                    objectName: "deckCardCanvas"
                    readonly property bool previewUnavailable: root.faceUnavailable || cardFace.imageFailed
                    readonly property bool awaitingPreview: !!root.currentCard
                        && !previewUnavailable && !cardFace.retainedSource.length
                    Layout.fillWidth: true; Layout.fillHeight: true
                    color: Theme.canvas
                    CardPreviewImage {
                        id: cardFace
                        objectName: "cardKitPreviewImage"
                        anchors.fill: parent; anchors.leftMargin: 26; anchors.rightMargin: 26; anchors.topMargin: 7; anchors.bottomMargin: 18
                        previewIdentity: root.currentCard ? root.menuIdentity(true) : ""
                        candidateSource: root.displayCardSource
                        unavailable: root.faceUnavailable
                        asynchronous: true
                        // Keep the vector faces sharp when the fitted card occupies Retina pixels.
                        sourceSize: root.previewRasterSize(width, height, root.previewCanvasSize, Screen.devicePixelRatio)
                    }
                    ColumnLayout {
                        anchors.centerIn: parent; width: Math.max(0, parent.width - 60)
                        spacing: Theme.spaceSm
                        visible: !root.currentCard || canvas.previewUnavailable
                        Label {
                            Layout.fillWidth: true
                            text: root.currentCard ? qsTr("Preview unavailable") : qsTr("Your card will appear here as you edit.")
                            wrapMode: Text.WordWrap; horizontalAlignment: Text.AlignHCenter; color: Theme.muted
                        }
                        ShapeButton {
                            objectName: "cardKitRetryPreview"
                            Layout.alignment: Qt.AlignHCenter
                            visible: !!root.currentCard && canvas.previewUnavailable
                            text: qsTr("Retry preview")
                            compact: true
                            onClicked: if (root.retryPreview()) cardList.forceActiveFocus(Qt.OtherFocusReason)
                        }
                    }
                    BusyIndicator {
                        id: faceLoading
                        property bool delayed: false
                        anchors.centerIn: parent; width: 26; height: 26
                        running: canvas.awaitingPreview && delayed
                        visible: running
                    }
                    Timer {
                        interval: 120
                        running: canvas.awaitingPreview
                        onTriggered: faceLoading.delayed = true
                    }
                    onAwaitingPreviewChanged: if (!awaitingPreview) faceLoading.delayed = false
                    MouseArea { anchors.fill: cardFace; enabled: !blockOverlay.visible && !canvas.previewUnavailable && root.displayCardSource.length > 0; cursorShape: Qt.PointingHandCursor; onDoubleClicked: root.openLargePreview() }
                    CardBlockOverlay {
                        id: blockOverlay
                        editor: blockEditor
                        x: cardFace.x + (cardFace.width - cardFace.paintedWidth) / 2
                        y: cardFace.y + (cardFace.height - cardFace.paintedHeight) / 2
                        width: cardFace.paintedWidth; height: cardFace.paintedHeight
                        visible: !canvas.previewUnavailable && root.blockEditorActive && root.editingCardLayout && width > 0 && height > 0
                        enabled: blockEditor.editingEnabled
                    }
                }
                Rectangle {
                    Layout.fillWidth: true; implicitHeight: 29; color: Theme.canvas
                    Label {
                        anchors.centerIn: parent; width: Math.max(0, parent.width - 32)
                        text: root.editingSetLayout ? (root.layoutPreviewSource.length ? qsTr("Artwork and card text dimmed") : "")
                            : root.currentCard ? root.cardState(root.currentCard) : ""
                        color: !root.editingSetLayout && root.currentCard && root.cardNeedsAttention(root.currentCard) ? Theme.warning : Theme.muted
                        font.pixelSize: Theme.fontSection; elide: Text.ElideRight; horizontalAlignment: Text.AlignHCenter
                    }
                }
            }
            Rectangle { Layout.fillHeight: true; implicitWidth: 1; color: Theme.border }
            Rectangle {
                objectName: "deckInspector"
                Layout.preferredWidth: root.narrowWorkbench ? 300 : 324
                Layout.fillHeight: true; color: Theme.chrome
                ColumnLayout {
                    anchors.fill: parent; spacing: 0
                    TabBar {
                        objectName: "deckInspectorTabs"
                        Layout.fillWidth: true
                        padding: 0
                        spacing: 0
                        currentIndex: root.chatOpen ? 2 : root.inspectorPage === "setLayout" ? 1 : 0
                        onCurrentIndexChanged: {
                            if (currentIndex === 2 && !root.chatOpen) root.focusCodexChat()
                            else if (currentIndex === 1 && !root.editingSetLayout) root.openSetLayout()
                            else if (currentIndex === 0 && (root.chatOpen || root.editingSetLayout)) root.showCardContent()
                        }
                        background: Rectangle {
                            color: Theme.chrome
                            Rectangle {
                                anchors.left: parent.left; anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                height: 1; color: Theme.border
                            }
                        }
                        InspectorTab {
                            objectName: "deckContentTab"
                            text: qsTr("Content")
                            onClicked: if (root.editingCardLayout) root.showCardContent()
                        }
                        InspectorTab {
                            objectName: "deckLayoutTab"
                            text: qsTr("Layout")
                        }
                        InspectorTab {
                            objectName: "deckCodexChatOpen"
                            text: qsTr("Chat")
                            enabled: root.chatAvailable && !root.chatPresentationBusy
                            ToolTip.visible: hovered || visualFocus
                            ToolTip.text: root.codexChat.busy || chatActions.working ? qsTr("Codex is working…") : root.codexChatShortcutText
                            ToolTip.delay: 450
                            onClicked: if (!root.chatPromptFocused) root.focusCodexChat()
                        }
                    }
                    ScrollView {
                        id: inspectorScroll
                        objectName: "deckInspectorScroll"
                        Layout.fillWidth: true; Layout.fillHeight: true
                        visible: !root.chatOpen
                        enabled: visible
                        contentWidth: availableWidth; clip: true
                        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                        ColumnLayout {
                            width: inspectorScroll.availableWidth; spacing: 12
                            enabled: !root.versionSaving
                            ColumnLayout {
                                objectName: "deckContentInspector"
                                visible: !root.editingSetLayout && !root.editingCardLayout
                                Layout.fillWidth: true; Layout.margins: 15; spacing: 12
                                ColumnLayout {
                                    visible: root.currentLayout.mode !== "text"
                                    Layout.fillWidth: true; spacing: 9
                                    Label { objectName: "deckInspectorArtworkLabel"; text: qsTr("Image"); color: Theme.textSoft; font.pixelSize: Theme.fontSection; font.weight: Font.DemiBold }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 8
                                        ShapeButton {
                                            id: imageMenuButton
                                            objectName: root.currentLayout.mode !== "text" ? "deckImageMenuButton" : "deckHiddenImageMenuButton"
                                            Layout.fillWidth: true; expanded: true; quiet: true
                                            Layout.minimumWidth: 98
                                            alignContentLeft: true; iconSize: 15
                                            iconSource: "../../icons/image.svg"; trailingIconSource: "../../icons/chevron-down.svg"
                                            text: root.artworkName()
                                            onClicked: imageMenu.openFor(imageMenuButton)
                                        }
                                        ShapeButton {
                                            objectName: "deckGenerateWithCodex"
                                            compact: true; iconSize: 15
                                            iconSource: "../../icons/sparkle.svg"; text: qsTr("Generate in chat…")
                                            Accessible.name: qsTr("Generate artwork with Codex")
                                            enabled: root.chatAvailable && root.currentCard !== null
                                                && root.currentPreview.artwork_visible !== false
                                            onClicked: root.focusCodexChat(true)
                                        }
                                    }
                                    ShapeDisclosure { objectName: "cardKitImageInstructionToggle"; disclosed: root.showArtPrompt; text: qsTr("Image instruction"); onClicked: root.showArtPrompt = !root.showArtPrompt }
                                    ShapeTextEditor {
                                        objectName: "cardKitArtPrompt"; visible: root.showArtPrompt
                                        Layout.fillWidth: true; Layout.preferredHeight: 105
                                        text: root.currentCard ? root.currentCard.art_prompt : ""; placeholderText: qsTr("Describe this card’s image…"); wrapMode: TextEdit.Wrap
                                        onTextChanged: if (editorActiveFocus) root.setCardField("art_prompt", text)
                                    }
                                    Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }
                                }
                                ShapeDisclosure {
                                    objectName: "deckHiddenTextToggle"
                                    visible: !root.frontTemplate && root.currentLayout.mode === "image"
                                    disclosed: root.showHiddenText; text: qsTr("Hidden text")
                                    onClicked: root.showHiddenText = !root.showHiddenText
                                }
                                ColumnLayout {
                                    objectName: "deckTextFields"
                                    visible: !root.frontTemplate && (root.currentLayout.mode !== "image" || root.showHiddenText)
                                    Layout.fillWidth: true; spacing: 12
                                    Label { text: qsTr("Title"); color: Theme.textSoft; font.pixelSize: Theme.fontSection; font.weight: Font.DemiBold }
                                    ShapeTextField { objectName: "cardKitTitle"; Layout.fillWidth: true; text: root.currentCard ? root.currentCard.title : ""; placeholderText: qsTr("Title (optional)"); onTextEdited: root.setCardField("title", text) }
                                    Label { text: qsTr("Body text"); color: Theme.textSoft; font.pixelSize: Theme.fontSection; font.weight: Font.DemiBold }
                                    ShapeTextEditor {
                                        objectName: "cardKitRules"
                                        Layout.fillWidth: true; Layout.preferredHeight: root.height < 740 ? 145 : 180
                                        text: root.currentCard ? root.currentCard.rules : ""
                                        placeholderText: qsTr("A word, question, explanation…"); wrapMode: TextEdit.Wrap
                                        onTextChanged: if (editorActiveFocus) root.setCardField("rules", text)
                                    }
                                    Label { Layout.fillWidth: true; visible: root.currentCard !== null && !!root.currentCard.text_material; text: qsTr("This card uses accepted text from the project. Writing here replaces that text binding."); color: Theme.muted; wrapMode: Text.WordWrap; font.pixelSize: 11 }
                                    ShapeDisclosure { objectName: "cardKitMoreText"; disclosed: root.moreText; text: qsTr("More text"); onClicked: root.moreText = !root.moreText }
                                    ColumnLayout {
                                        visible: root.moreText; Layout.fillWidth: true; spacing: 8
                                        RowLayout {
                                            Layout.fillWidth: true
                                            ShapeTextField { Layout.fillWidth: true; text: root.currentCard ? root.currentCard.card_type : ""; placeholderText: qsTr("Type (optional)"); onTextEdited: root.setCardField("card_type", text) }
                                            ShapeTextField { Layout.preferredWidth: 75; text: root.currentCard ? root.currentCard.cost : ""; placeholderText: qsTr("Cost"); onTextEdited: root.setCardField("cost", text) }
                                        }
                                        ShapeTextField { Layout.fillWidth: true; text: root.currentCard ? root.currentCard.stats : ""; placeholderText: qsTr("Stats (optional)"); onTextEdited: root.setCardField("stats", text) }
                                        ShapeTextField { Layout.fillWidth: true; text: root.currentCard ? root.currentCard.flavor : ""; placeholderText: qsTr("Additional text (optional)"); onTextEdited: root.setCardField("flavor", text) }
                                    }
                                }
                                CardTemplateFields {
                                    id: templateFields
                                    visible: !!root.frontTemplate
                                    Layout.fillWidth: true
                                    template: root.frontTemplate || ({})
                                    card: root.currentCard || ({})
                                    cards: root.cards
                                    colors: root.templateMetadata.colors || []
                                    visibilityRules: root.templateMetadata.visibility || []
                                    identity: root.chatOpen ? "" : root.menuIdentity(true)
                                    savePalette: (name, swatches, identity) => root.saveTemplatePalette(name, swatches, identity)
                                    error: root.controller.error
                                    onTextEdited: (slot, value) => root.setTemplateText(slot, value)
                                    onPaletteSelected: name => root.setCardField("palette", name || null)
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    Label { Layout.fillWidth: true; text: qsTr("Copies"); color: Theme.textSoft; font.pixelSize: Theme.fontSection }
                                    ShapeSpinBox { objectName: "cardKitQuantity"; from: 1; to: 999; editable: true; value: root.currentCard ? root.currentCard.quantity : 1; onValueModified: root.setCardField("quantity", value); implicitWidth: 112; implicitHeight: 32 }
                                    ShapeIconButton {
                                        id: textImageMenuButton
                                        objectName: root.currentLayout.mode === "text" ? "deckImageMenuButton" : "deckHiddenTextImageMenuButton"
                                        visible: root.currentLayout.mode === "text"
                                        source: "../../icons/image.svg"; toolTipText: qsTr("Image options…")
                                        onClicked: imageMenu.openFor(textImageMenuButton)
                                    }
                                }
                                Label { objectName: "cardKitHiddenContent"; Layout.fillWidth: true; visible: text.length > 0; text: root.hiddenDescription(); color: Theme.muted; wrapMode: Text.WordWrap; font.pixelSize: 11 }
                                ShapeButton {
                                    objectName: "deckAdjustCardLayout"
                                    visible: !root.frontTemplate && root.currentCard !== null
                                    compact: true; quiet: true; iconSize: 14; iconSource: "../../icons/layout.svg"
                                    text: qsTr("Adjust this card’s layout…")
                                    onClicked: root.openCardLayout()
                                }
                            }
                            ColumnLayout {
                                visible: root.editingCardLayout
                                Layout.fillWidth: true; Layout.margins: 15; spacing: 14
                                RowLayout {
                                    Layout.fillWidth: true; spacing: 8
                                    ShapeIconButton { source: "../../icons/back.svg"; buttonSize: 28; iconSize: 16; toolTipText: qsTr("Back to content"); onClicked: root.showCardContent() }
                                    Label { Layout.fillWidth: true; text: qsTr("Card layout"); color: Theme.textSoft; font.pixelSize: Theme.fontSection; font.weight: Font.DemiBold }
                                }
                                CardBlockEditor {
                                    id: blockEditor
                                    visible: root.blockEditorActive
                                    Layout.fillWidth: true
                                    configuration: root.currentCard ? root.currentCard.layout || null : null
                                    resolvedLayout: root.currentLayout
                                    card: root.currentCard || ({})
                                    targetIdentity: root.blockContextIdentity()
                                    cardIdentity: root.menuIdentity(true)
                                    svgSource: root.currentCardPreviewSource
                                    editingEnabled: root.visible && root.editingCardLayout && !!root.composition.layout && !root.versionSaving
                                    commitConfiguration: (value, identity) => root.commitBlockLayout(value, identity)
                                    onChooseLayoutRequested: root.showBlockLayoutChoices = true
                                    onContentRequested: root.showCardContent()
                                    onSavePresetRequested: root.openPresetSave(true)
                                    onBatchRequested: root.openBatchLayout()
                                }
                                CardLayoutOptions {
                                    objectName: "cardKitCardLayoutOptions"
                                    presetStore: root.layoutPresets; canUndoBatch: root.canUndoLayoutBatch
                                    visible: !root.blockEditorActive
                                    Layout.fillWidth: true; perCard: true; enabled: !!root.composition.layout
                                    configuration: root.currentCard ? root.currentCard.layout || null : null
                                    resolved: root.currentLayout
                                    editIdentity: root.backend.projectId + "|" + root.backend.bundlePath + "|" + (root.controller.draft.artifact_id || "") + "|" + root.selectedCardId
                                    editingEnabled: root.visible && root.editingCardLayout && !!root.composition.layout
                                    onEdited: value => { root.blockEditingRequested = false; root.showBlockLayoutChoices = false; root.setCardField("layout", value) }
                                    onEditBlocksRequested: root.openBlockEditor()
                                    onSavePresetRequested: root.openPresetSave(true)
                                    onBatchRequested: root.openBatchLayout()
                                    onUndoBatchRequested: root.undoLayoutBatch()
                                }
                                ShapeButton { visible: !root.composition.layout; text: qsTr("Choose a set layout…"); onClicked: root.openSetLayout() }
                            }
                            ColumnLayout {
                                id: setLayoutDialog
                                objectName: "cardKitSetLayoutDialog"
                                visible: root.editingSetLayout
                                Layout.fillWidth: true; Layout.margins: 15; spacing: 14
                                property bool customRatioExpanded: false
                                property string ratioError: ""
                                function applyCustomRatio() {
                                    let width = NaN, height = NaN
                                    try { width = Number.fromLocaleString(Qt.locale(), customWidth.text); height = Number.fromLocaleString(Qt.locale(), customHeight.text) } catch (_) {}
                                    const ratio = width / height
                                    if (!customWidth.acceptableInput || !customHeight.acceptableInput || !isFinite(width) || !isFinite(height) || width <= 0 || height <= 0 || ratio < 0.1 || ratio > 10) {
                                        ratioError = qsTr("Enter a positive width and height. Neither side can be more than ten times the other."); return false
                                    }
                                    ratioError = ""
                                    root.setCanvas(ratio >= 1 ? 2400 : Math.round(2400 * ratio), ratio >= 1 ? Math.round(2400 / ratio) : 2400)
                                    return true
                                }
                                RowLayout {
                                    visible: !!root.frontTemplate; Layout.fillWidth: true; spacing: 8
                                    Label { objectName: "deckSharedFrameHeading"; Layout.fillWidth: true; text: qsTr("Shared SVG frame"); color: Theme.textSoft; font.pixelSize: Theme.fontSection; font.weight: Font.DemiBold }
                                    Label { objectName: "deckProjectAspect"; text: root.setProportions(); color: Theme.muted; font.pixelSize: Theme.fontSection }
                                }
                                Flow {
                                    visible: !!root.frontTemplate; Layout.fillWidth: true
                                    spacing: 8
                                    ShapeButton { objectName: "deckProjectReplaceFrame"; compact: true; iconSource: "../../icons/layout.svg"; iconSize: 15; text: qsTr("Replace shared frame…"); onClicked: root.replaceTemplateRequested() }
                                    ShapeButton { objectName: "deckProjectExportSources"; compact: true; quiet: true; iconSource: "../../icons/export.svg"; iconSize: 15; text: qsTr("Export sources…"); onClicked: root.exportTemplateRequested() }
                                }
                                ColumnLayout {
                                    visible: !root.frontTemplate
                                    Layout.fillWidth: true; spacing: 12
                                    RowLayout {
                                        Layout.fillWidth: true
                                        Label { Layout.fillWidth: true; text: qsTr("Card proportions"); color: Theme.textSoft; font.pixelSize: Theme.fontSection; font.weight: Font.DemiBold }
                                        Label { text: root.setProportions(); color: Theme.muted; font.pixelSize: Theme.fontSection }
                                    }
                                    ShapeComboBox {
                                        objectName: "cardKitShape"; Layout.fillWidth: true
                                        model: [qsTr("Keep current proportions"), qsTr("Portrait · 5:7"), qsTr("Landscape · 7:5"), qsTr("Square · 1:1"), qsTr("Landscape · 3:2"), qsTr("Portrait · 2:3")]
                                        selectedIndex: {
                                            const w = root.composition.canvas_width || 750, h = root.composition.canvas_height || 1050
                                            if (w * 7 === h * 5) return 1
                                            if (w * 5 === h * 7) return 2
                                            if (w === h) return 3
                                            if (w * 2 === h * 3) return 4
                                            if (w * 3 === h * 2) return 5
                                            return 0
                                        }
                                        onActivated: index => { const sizes = [[0, 0], [750, 1050], [1050, 750], [900, 900], [1200, 800], [800, 1200]]; if (index > 0) root.setCanvas(sizes[index][0], sizes[index][1]) }
                                    }
                                    ShapeDisclosure { objectName: "cardKitCustomRatio"; disclosed: setLayoutDialog.customRatioExpanded; text: qsTr("Custom proportions"); onClicked: setLayoutDialog.customRatioExpanded = !setLayoutDialog.customRatioExpanded }
                                    RowLayout {
                                        visible: setLayoutDialog.customRatioExpanded; Layout.fillWidth: true
                                        ShapeTextField { id: customWidth; objectName: "cardKitRatioWidth"; Layout.fillWidth: true; placeholderText: qsTr("Width"); text: "3"; validator: DoubleValidator { bottom: 0.001; top: 10000; decimals: 3; notation: DoubleValidator.StandardNotation } }
                                        Label { text: ":"; color: Theme.muted }
                                        ShapeTextField { id: customHeight; objectName: "cardKitRatioHeight"; Layout.fillWidth: true; placeholderText: qsTr("Height"); text: "2"; validator: DoubleValidator { bottom: 0.001; top: 10000; decimals: 3; notation: DoubleValidator.StandardNotation } }
                                        ShapeButton { objectName: "cardKitRatioApply"; quiet: true; text: qsTr("Apply"); onClicked: setLayoutDialog.applyCustomRatio() }
                                    }
                                    Label { Layout.fillWidth: true; visible: setLayoutDialog.ratioError.length > 0; text: setLayoutDialog.ratioError; color: Theme.danger; wrapMode: Text.WordWrap; font.pixelSize: 11 }
                                    Label { Layout.fillWidth: true; visible: !root.composition.layout; text: qsTr("Choosing new proportions or a flexible layout changes the appearance of these original cards. Their text and images are kept."); color: Theme.warning; wrapMode: Text.WordWrap; font.pixelSize: 11 }
                                    CardLayoutOptions {
                                        objectName: "cardKitDefaultLayoutOptions"; Layout.fillWidth: true
                                        presetStore: root.layoutPresets; canUndoBatch: root.canUndoLayoutBatch
                                        configuration: root.composition.layout || null; resolved: root.previewSnapshot.default_layout || ({})
                                        editIdentity: root.backend.projectId + "|" + root.backend.bundlePath + "|" + (root.controller.draft.artifact_id || "") + "|default"
                                        editingEnabled: root.visible && root.editingSetLayout
                                        onEdited: value => root.setField("layout", value)
                                        onSavePresetRequested: root.openPresetSave(false)
                                        onBatchRequested: root.openBatchLayout()
                                        onUndoBatchRequested: root.undoLayoutBatch()
                                    }
                                }
                                Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }
                                CardBackEditor {
                                    Layout.fillWidth: true; backend: root.backend
                                    configuration: root.composition.back || null
                                    editIdentity: root.menuIdentity(false)
                                    editingEnabled: root.visible && root.editingSetLayout
                                    canvasWidth: root.currentLayout.canvas_width || root.composition.canvas_width || 750
                                    canvasHeight: root.currentLayout.canvas_height || root.composition.canvas_height || 1050
                                    previewSvg: (root.previewSnapshot.back || {}).svg || ""
                                    onEdited: value => root.setBackConfiguration(value)
                                    onImportRequested: root.beginBackImageImport()
                                }
                            }
                            Item { Layout.preferredHeight: 18 }
                        }
                    }
                    CodexChatPanel {
                        id: chatPanel
                        visible: root.chatOpen
                        Layout.fillWidth: true; Layout.fillHeight: true; Layout.minimumHeight: 0
                        chat: root.codexChat
                        actions: chatActions
                        returnSends: root.chatReturnSends
                        identity: root.chatAvailable ? root.menuIdentity(false) : ""
                        cards: root.cards
                        currentCardId: root.selectedCardId
                        currentCardName: root.currentCard ? root.cardName(root.currentCard) : ""
                        onArtworkPreviewRequested: (reply, focusItem) => root.openChatArtworkPreview(reply, focusItem)
                        onAttachmentPreviewRequested: (source, name, focusItem) => root.openChatAttachmentPreview(source, name, focusItem)
                        onSettingsRequested: root.codexSettingsRequested()
                        onNewProjectRequested: root.newChatProjectRequested()
                        onOpenProjectRequested: root.openChatProjectRequested()
                        onFocusReturned: cardList.forceActiveFocus(Qt.OtherFocusReason)
                    }
                }
            }
        }
        Rectangle {
            Layout.fillWidth: true; implicitHeight: 42
            visible: root.canUndoCardRemoval
            color: Theme.panelRaised
            Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: Theme.border }
            RowLayout {
                anchors.fill: parent; anchors.leftMargin: 20; anchors.rightMargin: 12; spacing: 8
                Label { Layout.fillWidth: true; text: root.cardRemoval ? qsTr("Removed %1").arg(root.cardRemoval.title) : ""; textFormat: Text.PlainText; elide: Text.ElideRight; color: Theme.textSoft; font.pixelSize: Theme.fontSection }
                ShapeButton { objectName: "deckUndoCardRemoval"; text: qsTr("Undo removal"); compact: true; quiet: true; onClicked: root.undoCardRemoval() }
                ShapeIconButton { objectName: "deckDismissCardRemoval"; source: "../../icons/close.svg"; buttonSize: 24; iconSize: 13; toolTipText: qsTr("Dismiss"); onClicked: root.cardRemoval = null }
            }
        }
        Rectangle {
            Layout.fillWidth: true; implicitHeight: feedbackText.implicitHeight + 20
            visible: feedbackText.text.length > 0
            color: Theme.warningSoft
            Label {
                id: feedbackText; objectName: "cardKitFeedback"
                anchors.fill: parent; anchors.leftMargin: 20; anchors.rightMargin: 20; anchors.topMargin: 10; anchors.bottomMargin: 10
                text: root.templateDraftError || root.localError || root.controller.error || (root.imageCropLimited ? root.imageCropMessage : !root.dirty && (root.previewSnapshot.stale_inputs || []).length > 0 ? qsTr("Some chosen materials have newer versions. Choose them explicitly if you want to update these cards.") : "")
                color: root.templateDraftError.length || root.localError.length || root.controller.error.length ? Theme.danger : Theme.warning
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap; font.pixelSize: 11
            }
        }
    }
    ShapeDialog {
        id: projectSettings
        objectName: "deckProjectSettingsDialog"
        parent: Overlay.overlay; anchors.centerIn: parent
        width: Math.min(510, parent.width - 40)
        modal: true; title: qsTr("Project settings")
        contentItem: ColumnLayout {
            spacing: 12
            Rectangle {
                objectName: "deckProjectOverview"
                Layout.fillWidth: true; implicitHeight: projectOverview.implicitHeight + 16
                radius: Theme.controlRadius; color: Theme.panelRaised; border.color: Theme.border
                ColumnLayout {
                    id: projectOverview
                    anchors.fill: parent; anchors.margins: 8; anchors.leftMargin: 11
                    spacing: 1
                    Label { Layout.fillWidth: true; text: root.backend.projectName; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: Theme.fontBody; font.weight: Font.Medium; elide: Text.ElideRight }
                    RowLayout {
                        Layout.fillWidth: true; spacing: 6
                        Label {
                            Layout.fillWidth: true; Layout.minimumWidth: 0
                            text: root.backend.bundlePath; textFormat: Text.PlainText
                            color: Theme.muted; font.pixelSize: Theme.fontSection; elide: Text.ElideLeft
                            HoverHandler { id: projectPathHover }
                            ToolTip.visible: projectPathHover.hovered && truncated
                            ToolTip.delay: 500
                            ToolTip.text: text
                        }
                        ShapeIconButton {
                            objectName: "deckCopyProjectPath"
                            source: "../../icons/duplicate.svg"; toolTipText: qsTr("Copy project path")
                            buttonSize: 26; iconSize: 15
                            onClicked: root.copyProjectPathRequested()
                        }
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true; spacing: 6
                visible: root.savedKits.length > 2
                Label { text: qsTr("Active card set"); color: Theme.textSoft; font.pixelSize: Theme.fontSection }
                ShapeComboBox {
                    objectName: "deckProjectCardSet"
                    Layout.fillWidth: true
                    readonly property var choices: root.savedKits.slice(1)
                    model: choices.map(item => item.name)
                    selectedIndex: choices.findIndex(item => item.id === root.controller.draft.artifact_id)
                    onActivated: index => { if (choices[index]) root.selectKit(choices[index].id) }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true; spacing: 6
                RowLayout {
                    Layout.fillWidth: true; spacing: 8
                    Label { Layout.fillWidth: true; text: qsTr("Card set name"); color: Theme.textSoft; font.pixelSize: Theme.fontSection }
                    Label {
                        text: root.cards.length === 1
                            ? (root.totalCopies === 1 ? qsTr("1 card · 1 copy") : qsTr("1 card · %1 copies").arg(root.totalCopies))
                            : qsTr("%1 cards · %2 copies").arg(root.cards.length).arg(root.totalCopies)
                        color: Theme.muted; font.pixelSize: Theme.fontMeta
                    }
                }
                ShapeTextField { objectName: "cardKitName"; Layout.fillWidth: true; text: root.composition.name || ""; placeholderText: qsTr("Name this card set"); Accessible.name: qsTr("Card set name"); onTextEdited: root.setField("name", text) }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }
            Label { text: qsTr("Creative direction"); color: Theme.textSoft; font.pixelSize: Theme.fontSection; font.weight: Font.DemiBold }
            ColumnLayout {
                Layout.fillWidth: true; spacing: 8
                Label { text: qsTr("Shared brief"); color: Theme.muted; font.pixelSize: 11 }
                ShapeTextEditor { objectName: "cardKitBrief"; Layout.fillWidth: true; Layout.preferredHeight: 76; text: root.composition.brief || ""; placeholderText: qsTr("What are these cards for?"); wrapMode: TextEdit.Wrap; onTextChanged: if (editorActiveFocus) root.setField("brief", text) }
                Label { text: qsTr("Visual style"); color: Theme.muted; font.pixelSize: 11 }
                ShapeTextEditor { objectName: "cardKitStyle"; Layout.fillWidth: true; Layout.preferredHeight: 72; text: root.composition.style || ""; placeholderText: qsTr("Palette, mood and illustration style…"); wrapMode: TextEdit.Wrap; onTextChanged: if (editorActiveFocus) root.setField("style", text) }
            }
            Label {
                Layout.fillWidth: true; visible: text.length > 0; text: root.controller.error
                color: Theme.danger; wrapMode: Text.WordWrap
            }
            ShapeButton {
                objectName: "deckProjectSettingsDone"
                Layout.alignment: Qt.AlignRight; text: qsTr("Done"); primary: true
                onClicked: if (root.flush()) projectSettings.close()
            }
        }
    }
    ShapeDialog {
        id: reloadConfirmation
        parent: Overlay.overlay; anchors.centerIn: parent
        width: Math.min(450, parent.width - 40); modal: true
        title: qsTr("Reload the saved draft?")
        contentItem: ColumnLayout {
            spacing: 18
            Label { Layout.fillWidth: true; text: qsTr("Unsaved edits will be replaced. Copy the complete draft first if you want to keep them."); wrapMode: Text.WordWrap; color: Theme.muted }
            RowLayout {
                Layout.fillWidth: true
                ShapeButton { quiet: true; text: qsTr("Cancel"); onClicked: reloadConfirmation.close() }
                Item { Layout.fillWidth: true }
                ShapeButton { text: qsTr("Reload draft"); onClicked: { root.reloadSavedDraft(); reloadConfirmation.close() } }
            }
        }
    }
    ShapeMenu {
        popupType: Popup.Item
        id: addMenu; objectName: "cardKitAddMenu"
        property string targetIdentity: ""
        readonly property bool targetCurrent: !root.versionSaving && targetIdentity === root.menuIdentity(false)
        ShapeMenuItem { objectName: "cardKitAddCard"; icon.source: "../../icons/add.svg"; icon.color: Theme.text; text: qsTr("Blank card"); enabled: addMenu.targetCurrent && root.cards.length < 64; onTriggered: if (addMenu.targetCurrent) root.addCard() }
        ShapeMenuItem { objectName: "cardKitAddImages"; icon.source: "../../icons/image.svg"; icon.color: Theme.text; text: root.frontTemplate ? qsTr("Cards from artwork…") : qsTr("Existing card images…"); enabled: addMenu.targetCurrent && root.cards.length < 64; onTriggered: if (addMenu.targetCurrent) root.beginCardImages() }
        ShapeMenuItem { objectName: "cardKitAddFromList"; icon.source: "../../icons/layout.svg"; icon.color: Theme.text; text: qsTr("Cards from a list…"); visible: !root.frontTemplate; enabled: addMenu.targetCurrent && root.cards.length < 64; onTriggered: if (addMenu.targetCurrent) root.openCardList() }
        ShapeMenuSeparator {}
        ShapeMenuItem { objectName: "deckAddCardsWithChat"; icon.source: "../../icons/sparkle.svg"; text: qsTr("Add cards with chat…"); enabled: addMenu.targetCurrent && root.chatAvailable && root.cards.length < 64; onTriggered: if (addMenu.targetCurrent) root.focusCodexChat() }
        ShapeMenuItem { objectName: "deckAddAICards"; icon.source: "../../icons/sparkle.svg"; icon.color: Theme.text; text: qsTr("Draft with Infer…"); visible: !root.frontTemplate; enabled: addMenu.targetCurrent && root.cards.length < 64 && !root.assistant.busy; onTriggered: if (addMenu.targetCurrent) root.openAssistant() }
    }
    ShapeMenu {
        popupType: Popup.Item
        id: cardActions; objectName: "cardKitCardActions"
        implicitWidth: 252
        property string targetIdentity: ""
        readonly property bool targetCurrent: !root.versionSaving && targetIdentity === root.menuIdentity(true)
        ShapeMenuItem { objectName: "deckDuplicateCardMenu"; icon.source: "../../icons/duplicate.svg"; icon.color: Theme.text; text: qsTr("Duplicate card"); enabled: cardActions.targetCurrent && root.cards.length < 64; onTriggered: if (cardActions.targetCurrent) root.duplicateCard() }
        ShapeMenuItem { objectName: "cardKitMoveUp"; icon.source: "../../icons/arrow-up.svg"; text: qsTr("Move up"); shortcutText: root.orderUpShortcut; enabled: cardActions.targetCurrent && root.canMoveCard(-1); onTriggered: if (cardActions.targetCurrent) root.moveCard(-1) }
        ShapeMenuItem { objectName: "cardKitMoveDown"; icon.source: "../../icons/arrow-down.svg"; text: qsTr("Move down"); shortcutText: root.orderDownShortcut; enabled: cardActions.targetCurrent && root.canMoveCard(1); onTriggered: if (cardActions.targetCurrent) root.moveCard(1) }
        ShapeMenuItem {
            objectName: "cardKitMoveTop"; text: qsTr("Move to top"); shortcutText: root.orderTopShortcut
            enabled: cardActions.targetCurrent && root.canReorderCards
                && root.cards.slice(0, root.orderCardIds.length).some(card => !root.orderCardIds.includes(card.id))
            onTriggered: if (cardActions.targetCurrent) root.moveCardsTo(root.orderCardIds, 1)
        }
        ShapeMenuItem {
            objectName: "cardKitMoveBottom"; text: qsTr("Move to bottom"); shortcutText: root.orderBottomShortcut
            enabled: cardActions.targetCurrent && root.canReorderCards
                && root.cards.slice(-root.orderCardIds.length).some(card => !root.orderCardIds.includes(card.id))
            onTriggered: if (cardActions.targetCurrent) root.moveCardsTo(root.orderCardIds, root.cards.length - root.orderCardIds.length + 1)
        }
        ShapeMenuItem {
            objectName: "cardKitMovePositionAction"; text: qsTr("Move to position…"); shortcutText: root.orderPositionShortcut
            enabled: cardActions.targetCurrent && root.canReorderCards
                && root.orderCardIds.length > 0 && root.orderCardIds.length < root.cards.length
            onTriggered: if (cardActions.targetCurrent) root.openMovePosition()
        }
        ShapeMenuSeparator {}
        ShapeMenuItem { objectName: "cardKitRemoveCard"; destructive: true; icon.source: "../../icons/trash.svg"; icon.color: Theme.text; text: qsTr("Remove card"); enabled: cardActions.targetCurrent && root.cards.length > 1; onTriggered: if (cardActions.targetCurrent) root.removeCard() }
    }
    ShapeDialog {
        id: movePositionDialog
        objectName: "cardKitMovePositionDialog"
        property var ids: []
        property string identity: ""
        readonly property bool targetCurrent: root.canReorderCards && identity === root.orderIdentity
        parent: Overlay.overlay; anchors.centerIn: parent
        width: Math.min(360, parent.width - 40); modal: true
        title: qsTr("Move to position…")
        onOpened: movePosition.forceActiveFocus(Qt.PopupFocusReason)
        onClosed: if (root.visible) cardList.forceActiveFocus(Qt.PopupFocusReason)
        contentItem: ColumnLayout {
            spacing: Theme.spaceMd
            RowLayout {
                Layout.fillWidth: true
                Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: qsTr("Position in the full card set") }
                ShapeSpinBox {
                    id: movePosition
                    objectName: "cardKitMovePosition"
                    from: 1; to: Math.max(1, root.cards.length - movePositionDialog.ids.length + 1)
                    Accessible.name: qsTr("Position in the full card set")
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                ShapeButton { text: qsTr("Cancel"); quiet: true; onClicked: movePositionDialog.close() }
                ShapeButton {
                    objectName: "cardKitApplyMovePosition"
                    text: qsTr("Move"); primary: true; enabled: movePositionDialog.targetCurrent
                    onClicked: {
                        root.moveCardsTo(movePositionDialog.ids, movePosition.value)
                        movePositionDialog.close()
                    }
                }
            }
        }
    }
    CardDraftDialog {
        id: assistantDialog
        assistant: root.assistant
        currentIdentity: visible ? root.assistantIdentity() : ""
        language: root.assistantLanguage
        availableCards: 64 - CardListImport.effectiveCards(root.composition).length
        onAppendRequested: (rows, identity) => root.appendAssistantCards(rows, identity)
        onSettingsRequested: root.assistantSettingsRequested()
        footer: Label {
            objectName: "deckAssistantSaveError"
            visible: root.appendSaveError.length > 0
            text: root.appendSaveError; color: Theme.danger; wrapMode: Text.WordWrap
            leftPadding: 20; rightPadding: 20; bottomPadding: 20
        }
    }
    ShapeMenu {
        popupType: Popup.Item
        id: imageMenu; objectName: "deckImageMenu"
        property string targetIdentity: ""
        readonly property bool targetCurrent: targetIdentity === root.menuIdentity(true)
        function openFor(button) { targetIdentity = root.menuIdentity(true); popup(button, 0, button.height) }
        ShapeMenuItem { objectName: "cardKitImportArtwork"; icon.source: "../../icons/open.svg"; icon.color: Theme.text; text: qsTr("Import image…"); enabled: imageMenu.targetCurrent; onTriggered: if (imageMenu.targetCurrent) root.beginImageImport() }
        ShapeMenuItem {
            objectName: "cardKitGenerateArtwork"
            icon.source: "../../icons/sparkle.svg"; icon.color: Theme.text
            text: qsTr("Generate in chat…")
            enabled: imageMenu.targetCurrent && root.chatAvailable && !!root.currentCard
                && root.currentPreview.artwork_visible !== false
            onTriggered: if (imageMenu.targetCurrent) root.focusCodexChat(true)
        }
        ShapeMenuItem {
            objectName: "cardKitArtworkPicker"; text: qsTr("Images in this project") + "…"
            enabled: imageMenu.targetCurrent && root.hasProjectImages
            onTriggered: {
                imagePicker.targetIdentity = imageMenu.targetIdentity
                imageSearch.clear()
                imagePicker.open()
            }
        }
        ShapeMenuSeparator {}
        ShapeMenuItem { objectName: "cardKitRemoveImage"; destructive: true; icon.source: "../../icons/trash.svg"; icon.color: Theme.text; text: qsTr("Remove image"); enabled: imageMenu.targetCurrent && root.currentCard !== null && !!root.currentCard.artwork; onTriggered: if (imageMenu.targetCurrent) root.removeArtwork() }
    }
    ShapeDialog {
        id: imagePicker
        objectName: "deckProjectImagePicker"
        parent: Overlay.overlay; anchors.centerIn: parent
        width: Math.min(520, parent.width - 40); height: Math.min(560, parent.height - 40)
        modal: true; title: qsTr("Images in this project")
        property string targetIdentity: ""
        readonly property var rows: {
            if (!visible) return []
            const entries = root.backend.artifacts.filter(item => item.kindKey === "image_raster" && item.hasAcceptedRevision)
            const counts = Object.create(null)
            for (const item of entries) counts[item.name] = (counts[item.name] || 0) + 1
            const current = (root.currentCard || {}).artwork || ({})
            const usage = Object.create(null)
            for (const card of root.cards) {
                if (!card.artwork) continue
                const revision = card.artwork.revision_id
                usage[revision] = (usage[revision] || 0) + 1
            }
            const query = imageSearch.text.trim().toLocaleLowerCase()
            return entries.map(item => {
                const revision = item.acceptedRevisionId
                return {source: root.pin(item), name: item.name,
                        version: counts[item.name] > 1 ? revision.slice(-8) : "",
                        current: revision === current.revision_id && item.id === current.artifact_id,
                        uses: usage[revision] || 0}
            }).filter(row => row.name.toLocaleLowerCase().includes(query) || row.version.includes(query))
              .sort((a, b) => Number(b.current) - Number(a.current) || Number(b.uses > 0) - Number(a.uses > 0))
        }
        onOpened: imageSearch.forceActiveFocus()
        function choose(row) {
            if (!row || targetIdentity !== root.menuIdentity(true)) return
            if (row.current || root.bindArtwork(root.selectedCardId, row.source)) close()
        }
        contentItem: ColumnLayout {
            spacing: 10
            ShapeTextField {
                id: imageSearch
                objectName: "deckProjectImageSearch"
                Layout.fillWidth: true; placeholderText: qsTr("Search project images…")
                Accessible.name: placeholderText
                onAccepted: if (imagePicker.rows.length === 1) imagePicker.choose(imagePicker.rows[0])
            }
            ListView {
                id: projectImages
                objectName: "deckProjectImageList"
                Layout.fillWidth: true; Layout.fillHeight: true; clip: true; spacing: 3
                model: imagePicker.rows
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    id: imageRow
                    required property var modelData
                    width: ListView.view.width
                    highlighted: modelData.current
                    onClicked: imagePicker.choose(modelData)
                    contentItem: ColumnLayout {
                        spacing: 2
                        Label {
                            Layout.fillWidth: true; text: imageRow.modelData.name; textFormat: Text.PlainText
                            elide: Text.ElideRight; color: Theme.text; font.pixelSize: Theme.fontBody
                        }
                        Label {
                            Layout.fillWidth: true
                            text: [imageRow.modelData.current ? qsTr("Current artwork")
                                : imageRow.modelData.uses === 1 ? qsTr("Used on 1 card")
                                : imageRow.modelData.uses ? qsTr("Used on %1 cards").arg(imageRow.modelData.uses) : "",
                                imageRow.modelData.version].filter(value => value.length).join(" · ")
                            visible: text.length > 0; color: Theme.muted; font.pixelSize: Theme.fontSection
                        }
                    }
                }
                Label {
                    anchors.centerIn: parent; visible: projectImages.count === 0
                    text: qsTr("No matching images"); color: Theme.muted
                }
            }
            ShapeButton { Layout.alignment: Qt.AlignRight; quiet: true; text: qsTr("Cancel"); onClicked: imagePicker.close() }
        }
    }
    function exportKitFiles(file, projectId, projectPath, sourcePin) {
        if (projectId !== backend.projectId || projectPath !== backend.bundlePath
            || JSON.stringify(sourcePin) !== JSON.stringify(controller.source)) return false
        return controller.exportFiles(file)
    }
    CardPrintDialog {
        id: printDialog
        parent: root
        backend: root.backend; controller: root.cardPrint
        acceptDraft: target => root.adoptPrintDraft(target)
        onEditCardRequested: cardId => { if (root.revealCard(cardId)) { root.showCardContent(); root.localError = "" } }
    }
    CardImageIntakeDialog {
        id: imageIntake
        backend: root.backend; controller: root.controller
        capacity: 64 - root.imageIntakeCards.length
        usesTemplate: !!root.frontTemplate
        canUseImageShape: !!root.composition.layout && CardListImport.effectiveCards(root.composition).length === 0
        appendImage: (source, cardId, width, height, useShape, projectId, projectPath, kitId, order) => root.appendImportedCard(source, cardId, width, height, useShape, projectId, projectPath, kitId, order)
        canAppend: cardId => root.canAppendImage(cardId)
    }
    ShapeDialog {
        id: largePreview
        objectName: "cardKitLargePreview"
        property url previewSource: ""
        property string cardTitle: ""
        property int canvasWidth: 750
        property int canvasHeight: 1050
        property size artworkSize: Qt.size(0, 0)
        property bool actualSize: true
        property string chatDocument: ""
        property string chatRequestId: ""
        property Item chatFocusItem: null
        readonly property bool showsArtwork: chatRequestId.length > 0
        readonly property bool showsChatImage: chatDocument.length > 0
        readonly property bool previewStillCurrent: showsChatImage && root.chatOpen
            && chatActions.documentIdentity === chatDocument && (!showsArtwork || (chatActions.artworkReady
                && chatActions.artworkRequestId === chatRequestId
                && chatActions.artworkImageSource.toString() === previewSource.toString()))
        function readArtworkSize() {
            if (previewStillCurrent && largeImage.status === Image.Ready)
                artworkSize = largeImage.sourceSize
        }
        function closeStaleArtwork() {
            if (visible && showsChatImage && !previewStillCurrent) close()
        }
        parent: Overlay.overlay; anchors.centerIn: parent
        width: parent ? Math.min(1200, parent.width - 60) : 1100
        height: parent ? parent.height - 60 : 800
        modal: true; focus: true; title: cardTitle || qsTr("Card preview"); closePolicy: Popup.CloseOnEscape
        onPreviewStillCurrentChanged: if (visible && showsChatImage && !previewStillCurrent)
            Qt.callLater(largePreview.closeStaleArtwork)
        onOpened: {
            previewScroll.resetPosition()
            if (showsChatImage) closePreviewButton.forceActiveFocus(Qt.PopupFocusReason)
        }
        onClosed: {
            const focusItem = chatFocusItem
            const restoreChat = showsChatImage && root.chatOpen && chatActions.documentIdentity === chatDocument
            previewSource = ""
            cardTitle = ""
            artworkSize = Qt.size(0, 0)
            chatRequestId = ""
            chatDocument = ""
            chatFocusItem = null
            if (restoreChat) chatPanel.restoreArtworkPreviewFocus(focusItem)
        }
        contentItem: ColumnLayout {
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true; color: Theme.muted; wrapMode: Text.WordWrap
                    text: !largePreview.actualSize ? qsTr("Fit to window") : largePreview.showsChatImage
                        ? qsTr("Actual size · Scroll to inspect the whole image")
                        : qsTr("Actual size · Scroll to inspect the whole card")
                }
                ShapeIconButton {
                    objectName: "cardKitPreviewFit"; source: "../../icons/fit.svg"; toolTipText: qsTr("Fit to window")
                    selected: !largePreview.actualSize
                    onClicked: { largePreview.actualSize = false; previewScroll.resetPosition() }
                }
                ShapeIconButton {
                    objectName: "cardKitPreviewActual"; source: "../../icons/zoom-in.svg"; toolTipText: qsTr("Actual size")
                    enabled: !largePreview.showsChatImage || largePreview.artworkSize.width > 0
                    selected: largePreview.actualSize
                    onClicked: largePreview.actualSize = true
                }
            }
            ScrollView {
                id: previewScroll
                Layout.fillWidth: true; Layout.fillHeight: true
                clip: true
                background: Rectangle { color: Theme.panelInset; radius: Theme.controlRadius }
                function resetPosition() {
                    previewViewport.contentX = 0
                    previewViewport.contentY = 0
                }
                Flickable {
                    id: previewViewport
                    contentWidth: Math.max(width, largeImage.width)
                    contentHeight: Math.max(height, largeImage.height)
                    Image {
                        id: largeImage
                        objectName: "cardKitLargeImage"
                        readonly property int displayWidth: largePreview.showsChatImage ? Math.max(1, largePreview.artworkSize.width) : largePreview.canvasWidth
                        readonly property int displayHeight: largePreview.showsChatImage ? Math.max(1, largePreview.artworkSize.height) : largePreview.canvasHeight
                        readonly property real fitScale: Math.min(largePreview.showsChatImage ? Infinity : 1,
                            previewViewport.width / displayWidth, previewViewport.height / displayHeight)
                        x: Math.max(0, (previewViewport.width - width) / 2)
                        y: Math.max(0, (previewViewport.height - height) / 2)
                        width: displayWidth * (largePreview.actualSize ? 1 : fitScale)
                        height: displayHeight * (largePreview.actualSize ? 1 : fitScale)
                        source: largePreview.showsChatImage && !largePreview.previewStillCurrent ? "" : largePreview.previewSource
                        sourceSize: largePreview.showsChatImage ? Qt.size(-1, -1) : root.previewRasterSize(width, height,
                            Qt.size(largePreview.canvasWidth, largePreview.canvasHeight), Screen.devicePixelRatio)
                        fillMode: Image.PreserveAspectFit
                        visible: !largePreview.showsChatImage || largePreview.artworkSize.width > 0
                        asynchronous: largePreview.showsChatImage
                        autoTransform: largePreview.showsChatImage
                        cache: false
                        Accessible.name: largePreview.showsArtwork ? qsTr("Candidate artwork")
                            : largePreview.showsChatImage ? largePreview.cardTitle : qsTr("Card preview")
                        onStatusChanged: if (status === Image.Ready && largePreview.showsChatImage)
                            Qt.callLater(largePreview.readArtworkSize)
                    }
                    BusyIndicator {
                        anchors.centerIn: parent
                        running: largePreview.showsChatImage && largeImage.status === Image.Loading
                        visible: running
                        Accessible.ignored: true
                    }
                    Label {
                        anchors.centerIn: parent
                        visible: largePreview.showsChatImage && largeImage.status === Image.Error
                        text: qsTr("Preview unavailable")
                        color: Theme.muted
                    }
                }
            }
            ShapeButton {
                id: closePreviewButton
                objectName: "cardKitPreviewClose"; Layout.alignment: Qt.AlignRight
                text: largePreview.showsChatImage ? qsTr("Back to chat") : qsTr("Back to cards")
                onClicked: largePreview.close()
            }
        }
    }
    ShapeDialog {
        id: listDialog
        objectName: "cardKitListDialog"
        parent: Overlay.overlay; anchors.centerIn: parent
        width: parent ? Math.min(760, parent.width - 60) : 760
        height: parent ? Math.min(660, parent.height - 60) : 660
        modal: true; title: qsTr("Add cards from a list"); closePolicy: Popup.CloseOnEscape
        contentItem: ColumnLayout {
            spacing: 10
            Label { Layout.fillWidth: true; text: qsTr("Paste one card per row, or copy table columns for title, text and image description. A title or body text is enough. A single column keeps every row as a card."); wrapMode: Text.WordWrap; color: Theme.muted }
            ShapeTextEditor { id: listText; objectName: "cardKitListText"; Layout.fillWidth: true; Layout.preferredHeight: 200; wrapMode: TextEdit.NoWrap; placeholderText: qsTr("Paste your rows here…") }
            ShapeCheckBox { objectName: "cardKitListHasHeading"; text: qsTr("First row contains column headings"); checked: root.listFirstHeader; onToggled: root.listFirstHeader = checked }
            Label { objectName: "cardKitListSaveError"; Layout.fillWidth: true; visible: root.appendSaveError.length > 0; text: root.appendSaveError; color: Theme.danger; wrapMode: Text.WordWrap }
            Label { objectName: "cardKitListSummary"; Layout.fillWidth: true; text: root.listPreview.error.length ? root.cardListError() : root.listPreview.replacesPlaceholder ? qsTr("New cards: %1. The empty starter card will be replaced.").arg(root.listPreview.rows.length) : qsTr("New cards: %1. Existing cards stay as they are.").arg(root.listPreview.rows.length); color: root.listPreview.error.length && root.listPreview.error !== "empty" ? Theme.danger : Theme.text; wrapMode: Text.WordWrap }
            Label { Layout.fillWidth: true; visible: root.listPreview.headerSkipped; text: qsTr("The column heading row is skipped."); color: Theme.muted }
            Label { Layout.fillWidth: true; visible: root.listPreview.duplicateCount > 0; text: qsTr("Repeated titles are kept as separate cards: %1.").arg(root.listPreview.duplicateCount); color: Theme.warning; wrapMode: Text.WordWrap }
            ListView {
                objectName: "cardKitListPreview"
                Layout.fillWidth: true; Layout.fillHeight: true; clip: true; spacing: 5
                model: root.listPreview.rows
                delegate: Rectangle {
                    id: rowPreview
                    required property var modelData
                    required property int index
                    readonly property var row: modelData || ({})
                    width: ListView.view.width; height: 58
                    radius: 6; color: Theme.panel; border.color: Theme.border
                    ColumnLayout {
                        anchors.fill: parent; anchors.margins: 8; spacing: 3
                        Label { Layout.fillWidth: true; text: (rowPreview.index + 1) + ". " + (rowPreview.row.title || ""); color: Theme.text; elide: Text.ElideRight }
                        Label { Layout.fillWidth: true; text: rowPreview.row.rules || rowPreview.row.art_prompt || qsTr("Details can be added later."); color: Theme.muted; elide: Text.ElideRight }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                ShapeButton { objectName: "cardKitListCancel"; text: qsTr("Cancel"); onClicked: listDialog.close() }
                Item { Layout.fillWidth: true }
                ShapeButton { objectName: "cardKitListApply"; text: root.listPreview.rows.length === 1 ? qsTr("Add card") : qsTr("Add %1 cards").arg(root.listPreview.rows.length); primary: true; enabled: !root.listApplied && !root.listPreview.error.length && root.listPreview.rows.length > 0; onClicked: root.appendCardList() }
            }
        }
    }
}
