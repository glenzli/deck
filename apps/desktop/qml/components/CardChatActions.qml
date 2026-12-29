import QtQml
import "CardChatPlan.js" as Plan
import "CardListImport.js" as CardListImport

QtObject {
    id: root
    objectName: "deckCardChatActions"
    required property var workspace
    required property var chat
    required property var draftHistory
    required property var conversationStore
    required property string selectionIdentity
    property var messages: []
    property var activeRequest: null
    property var pendingCheck: null
    property var pendingArtwork: null
    property var pendingFrame: null
    property var pendingDraftEdit: null
    property var pendingUsage: null
    property var recentActions: []
    property var recentQuestions: []
    property var insertedCardIds: []
    property var recovery: []
    property string conversationId: ""
    property string lastTurnId: ""
    property string boundDocument: ""
    property string conversationRevision: ""
    property var boundStore: null
    property bool storeWritable: false
    property bool storeRevisionKnown: false
    property string conversationError: ""
    property bool restoredConversation: false
    property var restoredTarget: null
    property bool initialized: false
    property bool decidingArtwork: false
    property bool reloadingDocument: false
    property int requestSequence: 0
    property int focusGeneration: 0
    property int selectionGeneration: 0
    readonly property bool working: activeRequest !== null || pendingCheck !== null
    readonly property string documentIdentity: workspace ? workspace.menuIdentity(false) : ""
    readonly property string readyDocumentIdentity: workspace && workspace.currentSession
        && workspace.backend.projectOpen && !!workspace.draftSnapshot.artifact_id && !workspace.loadingKit
        ? documentIdentity : ""
    readonly property bool conversationReady: !!conversationId && !!boundDocument
        && boundDocument === readyDocumentIdentity
    readonly property bool workspaceReady: !!workspace && workspace.visible && workspace.currentSession
        && !!workspace.draftSnapshot.artifact_id && !workspace.versionSaving && !workspace.controller.reviewing
        && !workspace.cardPrint.running && !workspace.cardPrint.preparing && !workspace.chatPresentationBusy
    readonly property bool canSend: conversationReady && workspaceReady && !working
    readonly property bool awaitingDraftDecision: [pendingFrame, pendingDraftEdit]
        .some(candidate => candidate && currentDraftTarget(candidate.request))
        || (artworkReady && artworkTargetCurrent)
        || (printPreviewNeedsAdoption && messages.some(printPreviewCurrent))
    readonly property bool printPreviewNeedsAdoption: !!workspace && !workspace.controller.currentAccepted
    readonly property var artworkController: workspace ? workspace.codexArtwork : null
    readonly property string artworkRequestId: pendingArtwork && artworkController
        && artworkController.chatRequestId === pendingArtwork.request.id ? pendingArtwork.request.id : ""
    readonly property bool artworkBusy: !!artworkRequestId && artworkController.busy
        && !artworkController.ready && !artworkController.error.length
    readonly property bool artworkReady: !!artworkRequestId && artworkController.ready
    readonly property bool artworkInBatch: !!pendingArtwork?.batch
    readonly property bool artworkTargetCurrent: !!pendingArtwork && currentDraftTarget(pendingArtwork.request)
    readonly property bool artworkCanApply: artworkReady && artworkTargetCurrent && workspaceReady
        && !working && !chat.busy && artworkController.canApply
    readonly property string artworkError: artworkRequestId ? artworkController.error : ""
    readonly property string artworkStatus: !artworkRequestId ? ""
        : artworkReady && !artworkTargetCurrent ? qsTr("The saved draft changed. Generate again from the current card.")
        : artworkController.status
    readonly property url artworkImageSource: artworkReady ? artworkController.imageSource : ""
    readonly property url artworkCardSource: artworkReady ? artworkController.cardSource : ""

    onSelectionIdentityChanged: ++selectionGeneration
    onDocumentIdentityChanged: reconcileDocument()
    onReadyDocumentIdentityChanged: reconcileDocument()
    onConversationStoreChanged: reconcileDocument()
    Component.onCompleted: {
        initialized = true
        reconcileDocument()
    }
    function reconcileDocument() {
        if (!initialized) return
        if (boundDocument && (boundDocument !== documentIdentity || !workspace.currentSession || !workspace.backend.projectOpen
            || !workspace.draftSnapshot.artifact_id || boundStore !== conversationStore)) retireDocument()
        else if (boundDocument && workspace.loadingKit) reloadingDocument = true
        else if (boundDocument && reloadingDocument && readyDocumentIdentity) {
            reloadingDocument = false
            if (!storeWritable) retireDocument()
        }
        if (readyDocumentIdentity && readyDocumentIdentity !== boundDocument) Qt.callLater(bindDocument)
    }
    function newIdentity(prefix) {
        return prefix + "-" + Date.now().toString(36) + "-" + Math.random().toString(36).slice(2)
            + "-" + (++requestSequence).toString(36)
    }
    function resetHistory() {
        messages = []
        recentActions = []
        recentQuestions = []
        insertedCardIds = []
        recovery = []
        lastTurnId = ""
        conversationId = newIdentity("deck-conversation")
        restoredConversation = false
        restoredTarget = null
    }
    function stopWork() {
        activeRequest = null
        pendingFrame = null
        pendingDraftEdit = null
        pendingUsage = null
        cancelCheck(false)
        const artworkId = artworkRequestId
        pendingArtwork = null
        if (artworkId) artworkController.discard()
        if (chat) chat.reset()
    }
    function retireDocument() {
        // Signals may already describe the incoming project. The durable record still belongs
        // to boundDocument and the pending callbacks must lose their admission immediately.
        stopWork()
        interruptOutstanding()
        boundDocument = ""
        boundStore = null
        storeWritable = false
        storeRevisionKnown = false
        reloadingDocument = false
        conversationRevision = ""
        conversationError = ""
        resetHistory()
    }
    function loadConversation() {
        conversationError = ""
        storeWritable = false
        storeRevisionKnown = false
        conversationRevision = ""
        if (!boundStore) {
            conversationError = qsTr("Conversation history is unavailable. You can still chat in this window.")
            return null
        }
        const result = boundStore.load(boundDocument)
        if (!result.ok) {
            conversationError = result.error
            return null
        }
        const state = Plan.copy(result.state)
        if (result.revision) {
            let valid = false
            try { valid = Plan.validHistory(state) } catch (error) { }
            if (!valid) {
                conversationError = qsTr("The saved conversation has invalid history. You can still chat in this window.")
                return null
            }
        }
        conversationRevision = result.revision
        storeRevisionKnown = true
        storeWritable = true
        return result.revision ? state : null
    }
    function bindDocument() {
        if (!readyDocumentIdentity || boundDocument) return
        boundDocument = readyDocumentIdentity
        boundStore = conversationStore
        resetHistory()
        const saved = loadConversation()
        if (!saved) return
        conversationId = saved.conversation_id
        lastTurnId = saved.last_turn_id
        messages = saved.messages
        recovery = saved.recovery
        recentActions = saved.recent_actions
        recentQuestions = saved.recent_questions
        insertedCardIds = saved.inserted_ids
        restoredTarget = restoredTurnTarget()
        restoredConversation = messages.length > 0
        // Opening a saved transcript is a read-only action. Another window may still have
        // the pending request. Mark it locally without advancing the persisted revision.
        interruptOutstanding(false)
    }
    function restoredTurnTarget() {
        if (!recovery.length) return null
        const turn = recovery[recovery.length - 1]
        const target = Plan.turnTarget(turn)
        if (!target || target.scope !== "current" || !["applied", "unchanged"].includes(turn.status)) return target
        const action = recentActions.find(item => item.requestId === turn.id)
        if (action && action.ids.includes(action.focus) && workspace.cards.some(card => card.id === action.focus)
            && action.operations.some(operation => ["add_cards", "add_illustrated_cards", "focus_card"].includes(operation))) {
            target.ids = [action.focus]
            target.referenceId = action.focus
        }
        return target
    }
    function clear() {
        if (!conversationReady) return false
        stopWork()
        // An explicit reset may retry a failed save at this window's known revision. Loading
        // another window's successor here would make New conversation silently overwrite it.
        storeWritable = storeRevisionKnown
        resetHistory()
        saveConversation()
        return true
    }
    function storedMessage(message) {
        let text = message.text
        const user = messages.find(item => item.role === "user" && item.requestId === message.requestId)
        // References are live input only. Remove any attached local URL echoed in the visible text.
        for (const file of (user && user.attachments || [])) {
            const url = String(attachmentUrl(file))
            if (!url.startsWith("file:///")) continue
            text = text.split(url).join("…")
            try { text = text.split(decodeURIComponent(url.slice(7))).join("…") } catch (error) { }
        }
        if (message.artworkNote) text += "\n" + message.artworkNote
        const stored = {role: message.role, text: Plan.byteExcerpt(text, 64 * 1024), requestId: message.requestId || ""}
        if (message.usage) stored.usage = message.usage
        if (message.role === "user") {
            stored.scope = message.scope
            stored.selectedIds = (message.selectedIds || []).slice(0, 64)
            stored.targetNames = (message.targetNames || []).slice(0, 64).map(name => Plan.excerpt(name, 256))
            stored.hadAttachments = !!message.hadAttachments || !!(message.attachments || []).length
        }
        return stored
    }
    function saveConversation() {
        if (!boundDocument || !boundStore || !storeRevisionKnown) return false
        const state = {conversation_id: conversationId, last_turn_id: lastTurnId,
            messages: messages.map(storedMessage), recovery: recovery.slice(), recent_actions: recentActions.slice(),
            recent_questions: recentQuestions, inserted_ids: insertedCardIds}
        // Account for the native JSON envelope, including escaped text. Keep the latest visible
        // history within the store's one MiB limit even when individual messages are large.
        let bytes = CardListImport.utf8Length(JSON.stringify(state))
        while (bytes > 960 * 1024 && state.messages.length > 1) {
            bytes -= CardListImport.utf8Length(JSON.stringify(state.messages.shift())) + 1
        }
        while (bytes > 960 * 1024 && state.recent_actions.length > 1) {
            bytes -= CardListImport.utf8Length(JSON.stringify(state.recent_actions.shift())) + 1
        }
        while (bytes > 960 * 1024 && state.recovery.length > 1) {
            const index = state.recovery.findIndex(turn => turn.id !== lastTurnId
                && !["pending", "artwork_pending", "artwork_review"].includes(turn.status))
            if (index < 0) break
            bytes -= CardListImport.utf8Length(JSON.stringify(state.recovery.splice(index, 1)[0])) + 1
        }
        const result = boundStore.save(boundDocument, conversationRevision, Plan.copy(state))
        if (!result.ok) {
            storeWritable = false
            conversationError = result.error
            return false
        }
        conversationRevision = result.revision
        storeWritable = true
        conversationError = ""
        return true
    }
    function interruptOutstanding(persist = true) {
        let changed = false
        for (const turn of recovery.slice()) {
            if (turn.status === "pending" || turn.status === "artwork_pending" || turn.status === "artwork_review") {
                const text = turn.status === "pending"
                    ? qsTr("An earlier request was interrupted. Check the saved cards before sending it again.")
                    : qsTr("An earlier artwork candidate is unavailable. Check the saved artwork before generating again.")
                recordOutcome(turn.id, "interrupted", text)
                appendMessage({role: "error", text, requestId: turn.id}, false)
                changed = true
            }
        }
        if (changed && persist) saveConversation()
    }
    function cancelCheck(report = true) {
        const check = pendingCheck
        if (!check) return false
        pendingCheck = null
        if (check.kind === "review" && workspace.controller.reviewing
            && check.request.document === documentIdentity && workspace.currentSession
            && workspace.draftSnapshot.draft_digest === check.request.digest
            && workspace.controller.reviewGeneration === check.reviewGeneration)
            workspace.controller.invalidateReview()
        if (check.kind === "print" && check.version === workspace.cardPrint.version)
            workspace.cardPrint.closePreview()
        if (report) appendOutcome("assistant", qsTr("Stopped checking the cards."), check.request.id, "cancelled")
        return true
    }
    function stop() {
        if (!activeRequest) return cancelCheck()
        activeRequest.cancelled = true
        chat.cancel()
        return true
    }
    function append(role, text, requestId = "", printPreview = null, artwork = false) {
        appendMessage({role, text, requestId, printPreview, artwork})
    }
    function appendMessage(message, persist = true) {
        if (message.role !== "user" && pendingUsage?.id === message.requestId) {
            message.usage = pendingUsage.values
            pendingUsage = null
        }
        const kept = messages.slice(-99)
        const artworkEntry = messages.find(entry => entry.artwork && entry.requestId === artworkRequestId)
        if (artworkEntry && !kept.includes(artworkEntry)) {
            kept.shift()
            kept.unshift(artworkEntry)
        }
        messages = [...kept, message]
        if (persist) saveConversation()
    }
    function rememberRequest(request) {
        const kept = recovery.slice(-15)
        const outstanding = pendingArtwork && recovery.find(turn => turn.id === (pendingArtwork.batch?.request.id || pendingArtwork.request.id)
            && (turn.status === "artwork_pending" || turn.status === "artwork_review"))
        if (outstanding && !kept.includes(outstanding)) {
            kept.shift()
            kept.unshift(outstanding)
        }
        recovery = [...kept, {id: request.id, scope: request.scopeKey, ids: request.ids, affectedIds: [],
            attachmentFree: request.allowIntent, question: request.question, outcome: "", status: "pending"}]
    }
    function recordOutcome(requestId, status, text, affectedIds) {
        const turn = recovery.find(item => item.id === requestId)
        if (!turn) return
        if (turn.status === "pending") lastTurnId = requestId
        recovery = recovery.map(item => item !== turn ? item : Object.assign({}, turn,
            {status, outcome: turn.attachmentFree ? Plan.portableText(text, 1200) : "",
                affectedIds: affectedIds || turn.affectedIds}))
    }
    function appendOutcome(role, text, requestId, status, affectedIds, printPreview = null, artwork = false) {
        recordOutcome(requestId, status, text, affectedIds)
        append(role, text, requestId, printPreview, artwork)
    }
    function fail(text, requestId = "", status = "failed", retire = true) {
        appendOutcome("error", text, requestId, status)
        if (retire && requestId && requestId === lastTurnId && chat && !chat.busy) chat.reset()
        return false
    }
    function failureMessage(code) {
        switch (code) {
        case "target": return qsTr("The response includes cards outside the chosen scope. Choose the intended cards and try again.")
        case "field": return qsTr("The response contains an invalid card field or text that is too long.")
        case "hidden": return qsTr("The response tries to replace content hidden by the card layout.")
        case "material": return qsTr("The card uses an accepted text material. Its binding was kept.")
        case "template_field": return qsTr("An SVG field must use an existing slot and fit on one line.")
        case "quantity": return qsTr("Card quantities must be between 1 and 999.")
        case "template_only": return qsTr("These palettes need a shared SVG template.")
        case "palette": return qsTr("Use an existing palette or a unique name and colors from the shared SVG.")
        case "layout": return qsTr("The response contains an invalid layout value.")
        case "block": return qsTr("The response uses a missing block or a block outside the card canvas.")
        case "flexible_only": return qsTr("This edit requires a flexible card layout.")
        case "empty_card": return qsTr("Each new card needs visible text.")
        case "capacity": return qsTr("A card set can contain up to 64 cards.")
        case "size": return qsTr("These edits would make the card set too large. Try a smaller group.")
        case "artwork": return qsTr("Generating artwork needs one card that shows artwork and a valid image brief.")
        case "artwork_original": return qsTr("This card has no original artwork to use as a reference.")
        case "artwork_attachment": return qsTr("Attach up to four PNG or JPEG reference images.")
        case "artwork_style": return qsTr("Choose up to three other illustrated cards from this set and use at most four images in total.")
        case "direct_artwork_attachment": return qsTr("Choose one image to place on the card.")
        case "print_scope": return qsTr("Choose one card or All cards to run print preflight.")
        case "print_grid": return qsTr("Print preflight needs both rows and columns between 1 and 8.")
        case "print_bleed": return qsTr("Back bleed must be between 0 and 3 mm, with at most three decimal places.")
        case "print_offset": return qsTr("Back offsets must be between −10 and 10 mm, with at most three decimal places.")
        case "print_rear": return qsTr("Back bleed and alignment require double-sided or backs-only printing.")
        case "shared_back_scope": return qsTr("Choose All cards to edit the shared card back.")
        case "shared_back": return qsTr("Use a valid RGB color and settings for the selected card back mode.")
        case "shared_back_pin": return qsTr("The existing back image was kept. Use the card back editor to replace it with a solid color.")
        case "shared_back_image": return qsTr("Choose Image in the card back editor before adjusting its fit or background.")
        case "shared_frame": return qsTr("Deck could not match the frame edit to the shared shapes in this request.")
        case "draft_path": return qsTr("This edit uses a field that is unavailable in the current card set.")
        case "draft_material": return qsTr("Choose an accepted image or text material from this project.")
        case "draft_no_change": return qsTr("The card set already matches those changes.")
        case "draft_edit": return qsTr("Deck could not validate this card set edit.")
        case "editor_tool": return qsTr("Ask Codex to retry the edit with Deck’s editor tools.")
        default: return qsTr("Deck could not validate this response. Try again with a more specific request.")
        }
    }
    function stale(request) {
        if (request.selectionGeneration !== selectionGeneration)
            return fail(qsTr("The chat selection changed. Send the request again for the selected cards."), request.id, "rejected")
        if (currentDraftTarget(request) && request.focusGeneration !== focusGeneration)
            return fail(qsTr("The reference card changed. Send the request again from the intended card."), request.id, "rejected")
        return fail(qsTr("The card or draft changed while Codex was working. Send the request again for the current draft."), request.id, "rejected")
    }
    function currentTarget(request) {
        return !workspace.chatPresentationBusy && currentSetTarget(request) && focusGeneration === request.focusGeneration
    }
    function currentSetTarget(request) {
        return workspace.visible && currentDraftTarget(request) && selectionGeneration === request.selectionGeneration
    }
    function currentDraftTarget(request) {
        return conversationReady && request.conversationId === conversationId
            && workspace.currentSession && !workspace.dirty && !workspace.versionSaving
            && documentIdentity === request.document
            && workspace.draftSnapshot.draft_digest === request.digest
            && workspace.draftSnapshot.expected_head === request.expectedHead
            && workspace.controller.source.revision_id === request.acceptedVersion
            && workspace.controller.draftGeneration === request.draftGeneration
    }
    function reportRecentAction(request, operations, ids, changes = [], intent = null, backChanged = false) {
        const intentBytes = request.allowIntent && intent ? CardListImport.utf8Length(JSON.stringify(intent)) : 0
        const receipt = {requestId: request.id, operations, ids,
            changes: Plan.receiptChanges(changes), scopeIds: request.ids,
            intent: intentBytes > 0 && intentBytes <= 768 ? intent : null, intentBytes,
            digest: workspace.draftSnapshot.draft_digest, focus: workspace.selectedCardId}
        if (backChanged) receipt.backFingerprint = Plan.sharedBackFingerprint(workspace.composition)
        recentActions = [...recentActions.slice(-9), receipt]
    }
    function recentContext(request) {
        const inScope = new Set(request.ids)
        const allowed = new Set(inScope)
        // Whole-set history may refer to chat-created cards currently in the redo stack.
        if (request.scope === "all") for (const id of insertedCardIds) allowed.add(id)
        const wholeSet = Plan.printScope(workspace.cards, request) === "all"
        const backFingerprint = wholeSet ? Plan.sharedBackFingerprint(workspace.composition) : null
        const actions = []
        let remainingIntents = 3, remainingBytes = 768
        for (const item of recentActions.slice().reverse()) {
            const print = item.operations.includes("print_preflight")
            if (print && !recovery.some(turn => turn.id === item.requestId && turn.status === "checked"
                && compatibleScope(turn, request))) continue
            const ids = item.ids.filter(id => allowed.has(id))
            if (!ids.length) continue
            const effects = Plan.presentEffects(item, workspace.composition, allowed)
            const backEffect = item.backFingerprint && wholeSet
            if (item.backFingerprint && !backEffect && !effects.length) continue
            const backCurrent = backEffect && item.backFingerprint === backFingerprint
            const current = effects.length || backEffect ? effects.every(effect => effect.status === "current")
                && (!backEffect || backCurrent)
                : item.digest === request.digest
                    && (!item.operations.includes("focus_card") || item.focus === request.referenceId)
            const record = {request_id: item.requestId, operations: item.operations, card_ids: ids, effects,
                status: current ? "current" : "changed_since"}
            if (backEffect) record.shared_back_status = backCurrent ? "current" : "changed_since"
            // Carry only locally validated settings, never the previous prompt or attachment.
            if (item.intent && current && remainingIntents > 0 && item.intentBytes <= remainingBytes
                && (!print || Plan.resolvedPrintIntent(item.intent))
                && item.scopeIds.every(id => inScope.has(id)) && item.ids.every(id => inScope.has(id))) {
                record.intent = item.intent
                --remainingIntents
                remainingBytes -= item.intentBytes
            }
            actions.unshift(record)
            if (actions.length === 6) break
        }
        return actions
    }
    function previousQuestions(request) {
        return recentQuestions.filter(turn => turn.digest === request.digest && turn.scope === request.scopeKey
            && turn.ids.every(id => request.ids.includes(id))).slice(-2)
            .map(turn => ({question: Plan.portableText(turn.question, 800), answer: Plan.portableText(turn.answer, 1200)}))
            .filter(turn => turn.question && turn.answer)
    }
    function compatibleScope(turn, request) {
        return turn.scope === request.scopeKey
            && turn.ids.every(id => request.ids.includes(id))
    }
    function addConversationContext(context, request) {
        context.conversation_id = conversationId
        context.previous_turn_id = lastTurnId
        context.conversation_scope = request.scopeKey
        const previous = recovery.find(turn => turn.id === lastTurnId && compatibleScope(turn, request))
        if (previous) {
            const execution = {request_id: previous.id, status: previous.status}
            const receipt = context.recent_actions.find(item => item.request_id === previous.id)
            if (receipt) Object.assign(execution, {operations: receipt.operations, card_ids: receipt.card_ids,
                current_status: receipt.status})
            if (receipt || previous.affectedIds.every(id => request.ids.includes(id))) context.previous_execution = execution
        }
        // The current card projection is authoritative. Spend the remaining transport budget
        // on the newest optional receipts instead of failing a large but valid card set.
        const limit = 126 * 1024
        const contextBytes = () => CardListImport.utf8Length(JSON.stringify(context))
        while (contextBytes() > limit && context.recent_questions.length) context.recent_questions.shift()
        while (contextBytes() > limit && context.recent_actions.length) context.recent_actions.shift()
        if (contextBytes() > limit && context.previous_execution) {
            delete context.previous_execution.operations
            delete context.previous_execution.card_ids
        }
        if (contextBytes() > limit) delete context.previous_execution
        if (contextBytes() > limit && context.template && context.template.visibility?.length) {
            // A large valid SVG can have more condition metadata than the chat transport can
            // carry. Keep every field identity and as many exact case values as fit, preferring
            // values already in the scoped cards. The renderer still has the complete rules.
            const rules = context.template.visibility
            const compact = rules.map(rule => ({field: rule.field, cases: [],
                has_otherwise: !!(rule.otherwise || []).length}))
            context.template.visibility = compact
            context.template.visibility_truncated = true
            let budget = limit - contextBytes() - 1
            for (const [index, rule] of rules.entries()) {
                const active = new Set(context.cards.map(card => card.template_fields?.[rule.field] || ""))
                const cases = rule.cases.slice().sort((a, b) => Number(active.has(b.value)) - Number(active.has(a.value)))
                for (const choice of cases) {
                    const entry = {value: choice.value}
                    const bytes = CardListImport.utf8Length(JSON.stringify(entry)) + 1
                    if (bytes > budget) continue
                    compact[index].cases.push(entry)
                    budget -= bytes
                }
            }
            if (contextBytes() > limit) context.template.visibility = []
        }
        const history = []
        let remaining = Math.min(4 * 1024, limit - contextBytes() - 512)
        for (const turn of recovery.slice().reverse()) {
            if (!turn.attachmentFree || turn.status === "pending" || !compatibleScope(turn, request)
                || !turn.affectedIds.every(id => request.ids.includes(id))) continue
            const question = Plan.portableText(turn.question, 800)
            if (!question) continue
            const entry = {request_id: turn.id, question, outcome: Plan.portableText(turn.outcome, 1200), status: turn.status}
            remaining -= CardListImport.utf8Length(JSON.stringify(entry)) + 1
            if (remaining < 0) break
            history.unshift(entry)
        }
        context.recovery_history = history
    }
    function snapshotPreview() {
        // The browse controller may still be rendering a prior draft. The primary controller
        // clears its own review whenever a draft edit or document change invalidates it.
        return workspace.browseDraftCurrent ? workspace.previewSnapshot : workspace.reviewedPreview
    }
    function attachmentUrl(attachment) {
        return attachment && attachment.clipboardUrl ? attachment.clipboardUrl : attachment
    }
    function resolveAttachments(request, attachments) {
        const files = []
        let includedFace = false
        for (const attachment of attachments) {
            if (attachment && attachment.includeCurrentFace === true) {
                const preview = snapshotPreview()
                if (includedFace || attachment.cardId !== request.referenceId || !request.referenceId.length
                    || preview.selected_card_id !== request.referenceId || !workspace.currentCardPreviewSource
                    || typeof preview.svg !== "string" || !preview.svg.length) return null
                files.push({cardFaceSvg: preview.svg})
                includedFace = true
            } else files.push(attachmentUrl(attachment))
        }
        return files
    }
    function historySnapshot(redo, request) {
        const next = Plan.restoreTarget(draftHistory, redo, workspace.composition, request, insertedCardIds)
        return next && !workspace.templateTextError(next).length ? next : null
    }
    function readArtwork(request, args) {
        const queries = Array.isArray(args.query) ? args.query : [args.query]
        if (args.start !== 0 || !queries.length || queries.length > 3
            || (args.reference_only !== undefined && typeof args.reference_only !== "boolean")
            || !queries.every(query => typeof query === "string" && query.length <= 160 && query.trim()))
            return {ok: false, error: "Use up to three exact card names or IDs from this set and start at 0."}
        const set = workspace.composition.cards
        const previews = []
        const cards = queries.map(value => {
            const query = value.trim()
            let card = set.find(item => item.id === query)
            if (!card) {
                const matches = set.filter(item => workspace.cardName(item).toLowerCase() === query.toLowerCase())
                if (matches.length !== 1)
                    return {query, error: matches.length ? "Use the exact ID to distinguish cards with this name."
                        : "No card in this set has this exact name or ID."}
                card = matches[0]
            }
            const info = {id: card.id, name: Plan.excerpt(workspace.cardName(card), 160),
                can_edit: request.ids.includes(card.id)}
            if (!card.artwork) return Object.assign(info, {error: "This card has no saved illustration."})
            let reference = request.stylePreviews.get(card.id)
            if (!reference) {
                if (request.stylePreviews.size >= 3)
                    return Object.assign(info, {error: "Use the three style references already resolved this turn."})
                const data = artworkController.stylePreview(card.id, request.digest)
                if (!data) return Object.assign(info, {error: "Deck could not read this card's pinned illustration."})
                reference = {data, shown: false}
                request.stylePreviews.set(card.id, reference)
            }
            if (args.reference_only) return Object.assign(info, {reference_ready: true})
            if (reference.shown)
                return Object.assign(info, {note: "Use the illustration already returned in this turn."})
            const image = artworkController.chatStylePreview(reference.data)
            if (!image) return Object.assign(info, {error: "Deck could not render a compact chat preview."})
            reference.shown = true
            return Object.assign(info, {image: previews.push(image)})
        })
        const result = {ok: cards.some(card => !card.error), cards}
        if (previews.length) result.preview_images = previews
        return result
    }
    function readEditor(request, args) {
        if (!args || !Number.isInteger(args.start) || args.start < 0 || args.start > 128 * 1024)
            return {ok: false, error: "Use a section, a short query and a valid start offset."}
        if (args.section === "artwork") return readArtwork(request, args)
        if (typeof args.query !== "string" || args.query.length > 160)
            return {ok: false, error: "Use a short query."}
        const search = args.query.trim()
        const query = search.toLowerCase()
        if (args.section === "frame") {
            if (!workspace.frontTemplate) return {ok: false, error: "This set uses flexible card layouts."}
            const geometry = Plan.focusFrameGeometry(workspace.controller.frameGeometry(), query)
            if (!geometry.elements?.length) return {ok: false, error: "No shared frame geometry is available."}
            request.frameElements = [...new Set((request.frameElements || []).concat(geometry.elements.map(item => item.element)))]
            return {ok: true, frame: geometry}
        }
        if (args.section === "frame_source") {
            const page = workspace.frontTemplate ? workspace.controller.frameSource(args.start) : null
            if (typeof page?.source !== "string") return {ok: false, error: "No shared frame source at this offset."}
            request.frameSourcePages = [...(request.frameSourcePages || []), page.source]
            return {ok: true, page}
        }
        if (args.section === "materials") {
            const materials = workspace.backend.artifacts.filter(artifact => artifact.hasAcceptedRevision
                && ["image_raster", "text_document"].includes(artifact.kindKey)
                && (!query || artifact.name.toLowerCase().includes(query) || artifact.id === query))
            const page = materials.slice(args.start, args.start + 16).map(artifact => ({
                name: Plan.excerpt(artifact.name, 160), kind: artifact.kindKey,
                artifact_id: artifact.id, revision_id: artifact.acceptedRevisionId}))
            request.materialPins = [...new Set((request.materialPins || []).concat(page.map(item =>
                JSON.stringify([item.artifact_id, item.revision_id]))))]
            return {ok: true, materials: page, next_offset: args.start + page.length < materials.length ? args.start + page.length : null}
        }
        if (args.section === "cards") {
            const kit = workspace.composition
            const rows = kit.cards.map((card, index) => ({card, info: {id: card.id,
                name: Plan.excerpt(workspace.cardName(card), 160), position: index + 1,
                has_artwork: !!card.artwork, can_edit: request.ids.includes(card.id)}}))
            const exact = rows.find(row => row.info.id === search)
            const cards = exact ? [exact] : rows.filter(row => !query || row.info.name.toLowerCase().includes(query))
            const page = []
            let budget = 7600
            for (const {card, info} of cards.slice(args.start, args.start + 64)) {
                const entry = query ? Object.assign({}, card, info) : info
                const bytes = CardListImport.utf8Length(JSON.stringify(entry)) + 1
                if (page.length && bytes > budget) break
                if (bytes > 11000) {
                    page.push(Object.assign({layout: card.layout || null, text_truncated: true}, info))
                    break
                }
                page.push(entry)
                budget -= bytes
            }
            return {ok: true, cards: page, next_offset: args.start + page.length < cards.length ? args.start + page.length : null,
                set: {name: kit.name, cards: kit.cards.length, canvas_width: kit.canvas_width, canvas_height: kit.canvas_height,
                    layout: kit.layout || null, back: kit.back || null, shared_frame: !!kit.front_template}}
        }
        return {ok: false, error: "Use frame, frame_source, cards, artwork or materials."}
    }
    function runEditorTool(request, name, encoded) {
        try {
            if (activeRequest !== request || request.cancelled || !currentSetTarget(request))
                return JSON.stringify({ok: false, error: "The Deck draft or target selection changed."})
            const args = JSON.parse(encoded)
            if (name === "read_deck") return JSON.stringify(readEditor(request, args))
            if (name !== "edit_deck" || typeof args.actions_json !== "string" || Object.keys(args).length !== 1
                || CardListImport.utf8Length(args.actions_json) > 62 * 1024)
                return JSON.stringify({ok: false, error: "Supply one actions_json operation array."})
            if (request.toolPlan) return JSON.stringify({ok: false, error: "Deck already has a validated plan for this turn."})
            const response = {request_id: request.id, reply: "", actions: JSON.parse(args.actions_json)}
            if (!Array.isArray(response.actions) || !response.actions.length)
                return JSON.stringify({ok: false, error: "Use a nonempty action array to edit."})
            if (focusGeneration !== request.focusGeneration && response.actions[0]?.type !== "edit_shared_frame")
                return JSON.stringify({ok: false, error: "The reference card changed during this request. A shared frame edit can still use the original reference."})
            const plan = Plan.prepare(response, request, workspace.composition, request.sourceColors,
                ids => workspace.nextCardId(ids))
            if (plan.kind === "edit_shared_frame") {
                plan.preview = workspace.controller.previewFrame(request.referenceId, plan.action.patches)
                if (!plan.preview.preview_digest || !plan.preview.image)
                    return JSON.stringify({ok: false, error: "Deck rejected this frame. Check the exact elements, bindings, colors and passive SVG syntax."})
            }
            if ((plan.kind === "edit_card_set" || plan.kind === "edit") && !workspace.controller.validateDraft(plan.next))
                return JSON.stringify({ok: false, error: "Deck rejected this draft. Check the CardKit layout, template and accepted material values."})
            request.toolPlan = plan
            return JSON.stringify({ok: true, status: "validated", operation: response.actions[0].type,
                shared: plan.kind === "edit_shared_frame" || !!plan.shared?.length})
        } catch (error) {
            return JSON.stringify({ok: false, error: failureMessage(error.message)})
        }
    }
    function submit(text, scope, selectedIds = [], attachments = []) {
        if (!canSend || !chat || chat.busy || chat.loadingModels) return false
        if (!text.trim().length) return false
        const bytes = CardListImport.utf8Length(text)
        if (bytes < 0 || bytes > 64 * 1024)
            return fail(qsTr("This message is too large or contains unsupported characters. Try sending a shorter message."))
        if (!workspace.flush())
            return fail(workspace.templateDraftError || workspace.controller.error || qsTr("Save the current changes before sending a message."))
        releaseDiscardableArtwork()
        if (artworkController.busy)
            return fail(qsTr("Finish the other artwork task before starting a new one."), "", "rejected", false)
        const ids = Plan.targets(workspace.cards, scope, workspace.selectedCardId, selectedIds)
        if (!ids.length) return fail(qsTr("Choose at least one card before sending a message."))
        const request = {
            id: newIdentity("card-chat"), conversationId,
            scope, ids, referenceId: workspace.selectedCardId, document: documentIdentity,
            digest: workspace.draftSnapshot.draft_digest, expectedHead: workspace.draftSnapshot.expected_head,
            acceptedVersion: workspace.controller.source.revision_id, draftGeneration: workspace.controller.draftGeneration,
            focusGeneration, selectionGeneration, stylePreviews: new Map(), allowIntent: attachments.length === 0,
            question: attachments.length ? "" : Plan.portableText(text, 800)
        }
        request.scopeKey = Plan.scopeSignature(request)
        const files = resolveAttachments(request, attachments)
        if (!files) return fail(qsTr("The current card face is still updating. Wait for its preview and send again."))
        request.artworkReferences = files.filter(file => /^file:\/\/\/.*\.(png|jpe?g)$/i.test(String(file)))
        const preview = snapshotPreview()
        const rows = Plan.byId(preview.cards || [])
        const templateMetadata = workspace.templateMetadata
        if (workspace.frontTemplate && !templateMetadata.source)
            return fail(qsTr("The current card face is still updating. Wait for its preview and send again."))
        request.sourceColors = templateMetadata.colors || []
        request.visibility = templateMetadata.visibility || []
        const context = Plan.context(workspace.composition, request, rows, request.sourceColors,
            !!historySnapshot(false, request), !!historySnapshot(true, request),
            recentContext(request), previousQuestions(request))
        if (pendingArtwork && artworkReady)
            context.artwork_pending_review = {card_id: pendingArtwork.cardId, batch: artworkInBatch}
        addConversationContext(context, request)
        const targetNames = workspace.cards.filter(card => ids.includes(card.id)).map(card => Plan.excerpt(workspace.cardName(card), 256))
        rememberRequest(request)
        activeRequest = request
        appendMessage({role: "user", text, scope, selectedIds: [...selectedIds],
            attachments: [...attachments], hadAttachments: attachments.length > 0, targetNames, requestId: request.id})
        if (chat.send(request.id, text, Plan.copy(context), Plan.wireSchema(request.id), Plan.instructions(), files,
            (name, input) => root.runEditorTool(request, name, input))) return true
        if (activeRequest !== request) return false
        activeRequest = null
        return fail(chat.error || qsTr("Deck could not send this message to Codex."), request.id)
    }
    function fieldName(field) {
        switch (field) {
        case "title": return qsTr("Title")
        case "card_type": return qsTr("Type")
        case "cost": return qsTr("Cost")
        case "rules": return qsTr("Rules")
        case "stats": return qsTr("Stats")
        case "flavor": return qsTr("Flavor text")
        case "art_prompt": return qsTr("Artwork prompt")
        case "quantity": return qsTr("Quantity")
        case "template_fields": return qsTr("Template text")
        case "layout": return qsTr("Layout")
        case "palette": return qsTr("Palette")
        case "artwork": return qsTr("Artwork")
        default: return qsTr("Card content")
        }
    }
    function summarizeChanges(summary, changes) {
        const lines = changes.slice(0, 3).map(change => {
            const name = Plan.excerpt(workspace.cardName(change.after || change.before), 120)
            if (!change.after) return qsTr("%1 · Removed").arg(name)
            if (!change.before) return qsTr("%1 · Added").arg(name)
            return qsTr("%1 · %2").arg(name).arg([...new Set(change.fields.map(fieldName))].join(qsTr(", ")))
        })
        if (changes.length > 3) lines.push(qsTr("%n more card(s).", "", changes.length - 3))
        return [summary, ...lines].join("\n")
    }
    function sharedBackSummary(kit) {
        const back = Plan.sharedBack(kit)
        if (back.mode === "none") return qsTr("No card back")
        if (back.mode === "solid") return qsTr("Shared card back · Solid color %1").arg(back.color)
        const fit = back.image_fit === "cover" ? qsTr("Fill the card · crop edges") : qsTr("Show the complete image")
        const summary = qsTr("Shared card back · Image · %1 · Background %2").arg(fit).arg(back.background_color)
        return back.has_artwork ? summary : summary + "\n" + qsTr("Choose an accepted image before exporting card backs.")
    }
    function applyEdit(plan, request) {
        if (plan.artworkJobs?.length && !releaseDiscardableArtwork())
            return fail(qsTr("Finish the other artwork task before starting a new one."), request.id)
        const before = workspace.composition
        const edited = !Plan.equal(before, plan.next)
        if (edited && !workspace.saveEdit(plan.next))
            return fail(workspace.localError || workspace.controller.error || qsTr("Deck could not save these edits."), request.id)
        if (plan.operations.includes("set_shared_back")) {
            const changed = !Plan.equal(before.back, workspace.composition.back)
            if (changed) reportRecentAction(request, plan.operations, request.ids, [],
                [Object.assign({operation: "set_shared_back"}, Plan.sharedBack(workspace.composition))], true)
            const summary = changed ? qsTr("Updated the shared card back for all cards.")
                : qsTr("The shared card back already matches these settings.")
            appendOutcome("assistant", summary + "\n" + sharedBackSummary(workspace.composition),
                request.id, changed ? "applied" : "unchanged", request.ids)
            return true
        }
        if (plan.focusId) workspace.revealCard(plan.focusId)
        if (edited) {
            insertedCardIds = [...new Set([...insertedCardIds, ...plan.inserted])].slice(-64)
            const changes = Plan.cardChanges(before, workspace.composition)
            const ids = changes.map(change => change.id)
            if (plan.focusId && !ids.includes(plan.focusId)) ids.push(plan.focusId)
            reportRecentAction(request, plan.operations, ids, changes, plan.intent)
            if (plan.createdFromStarter) {
                appendOutcome("assistant", summarizeChanges(qsTr("Created %n card(s).", "", changes.length), changes),
                    request.id, "applied", ids)
            } else {
                const count = changes.length - plan.inserted.length
                const added = plan.inserted.length ? qsTr("Added %n card(s).", "", plan.inserted.length) : ""
                const updated = count ? qsTr("Updated %n card(s).", "", count) : ""
                appendOutcome("assistant", summarizeChanges([added, updated].filter(text => text.length).join(" "), changes),
                    request.id, "applied", ids)
            }
            if (plan.artworkJobs?.length)
                startArtworkBatchStep({request, jobs: plan.artworkJobs, inputs: plan.artworkInputs, index: 0, applied: 0})
        } else if (plan.focusId) {
            reportRecentAction(request, ["focus_card"], [plan.focusId])
            appendOutcome("assistant", qsTr("Selected %1.").arg(workspace.cardName(workspace.currentCard)),
                request.id, "unchanged", [plan.focusId])
        } else appendOutcome("assistant", qsTr("The cards already match these edits."), request.id, "unchanged")
        return true
    }
    function restore(redo, request) {
        const before = workspace.composition
        if (!historySnapshot(redo, request))
            return fail(qsTr("The latest history entry cannot be restored for these cards. Check the scope or use the workbench’s Undo and Redo controls."), request.id)
        if (!workspace.restoreDraft(redo))
            return fail(workspace.controller.error || qsTr("Deck could not restore this draft edit."), request.id)
        const changes = Plan.cardChanges(before, workspace.composition)
        const backChanged = !Plan.equal(before.back, workspace.composition.back)
        const ids = backChanged ? [...new Set([...request.ids, ...changes.map(change => change.id)])]
            : changes.length ? changes.map(change => change.id) : request.ids
        reportRecentAction(request, [redo ? "redo" : "undo"], ids, changes, null, backChanged)
        let summary = summarizeChanges(redo ? qsTr("Redid the latest draft edit.")
            : qsTr("Undid the latest draft edit."), changes)
        if (backChanged) summary += "\n" + sharedBackSummary(workspace.composition)
        appendOutcome("assistant", summary, request.id, "applied", ids)
        return true
    }
    function beginReview(request, print = null) {
        const primary = request.ids.includes(request.referenceId) ? request.referenceId : request.ids[0]
        if (!workspace.controller.reviewAsync(primary))
            return fail(qsTr("Deck could not start checking these cards."), request.id)
        pendingCheck = {kind: "review", request, kitId: workspace.draftSnapshot.artifact_id,
            reviewGeneration: workspace.controller.reviewGeneration, print}
        return true
    }
    function finishReview(kitId, digest, success) {
        const check = pendingCheck
        if (!check || check.kind !== "review" || check.kitId !== kitId || check.request.digest !== digest) return
        try {
            const request = check.request
            if (!success && documentIdentity === request.document && workspace.draftSnapshot.draft_digest === request.digest
                && workspace.controller.error.length) return fail(workspace.controller.error, request.id)
            if (!currentTarget(request)) return stale(request)
            if (!success) return fail(qsTr("Deck could not check these cards."), request.id)
            const rows = (workspace.controller.preview.cards || []).filter(card => request.ids.includes(card.id))
            if (rows.length !== request.ids.length) return fail(qsTr("Deck could not check these cards."), request.id)
            const issues = rows.filter(row => row.issues.length > 0)
            if (check.print) {
                if (issues.length) return fail(cardIssue(issues[0]), request.id)
                return runPrintPreflight(check.print.action, request, check.print.scope)
            }
            reportReview(request, rows, issues)
        } finally {
            if (pendingCheck === check) pendingCheck = null
        }
    }
    function reportReview(request, rows, issues) {
        let summary = qsTr("Checked %n card(s).", "", rows.length)
        if (issues.length) {
            for (const row of issues.slice(0, 6)) summary += "\n" + cardIssue(row)
            if (issues.length > 6) summary += "\n" + qsTr("%n more card(s) need attention.", "", issues.length - 6)
        } else summary += " " + qsTr("Deck found no card content or layout issues.")
        reportRecentAction(request, ["review"], request.ids)
        appendOutcome("assistant", summary, request.id, "checked", request.ids)
    }
    function cardIssue(row) {
        const card = workspace.cards.find(card => card.id === row.id)
        return qsTr("%1 · %2").arg(workspace.cardName(card)).arg(reviewIssue(row.issues))
    }
    function reviewIssue(issues) {
        if (issues.includes("image_crop_limit")) return qsTr("Use the full image or artwork with different proportions.")
        if (issues.includes("layout_overflow")) return qsTr("Shorten the text or adjust its layout.")
        if (issues.includes("missing_artwork")) return qsTr("Add artwork.")
        if (issues.includes("missing_title")) return qsTr("Add a title.")
        if (issues.includes("missing_text") || issues.includes("missing_body")) return qsTr("Add text.")
        return qsTr("Check the card’s content and layout.")
    }
    function beginPreflight(action, request, printScope) {
        if (action.sides !== "backs") return beginReview(request, {action, scope: printScope})
        return runPrintPreflight(action, request, printScope)
    }
    function printSelectionChanged(request) {
        return fail(qsTr("The chat selection changed. Run print preflight again."), request.id)
    }
    function runPrintPreflight(action, request, printScope) {
        if (request.selectionGeneration !== selectionGeneration) return printSelectionChanged(request)
        if (workspace.cardPrint.running || workspace.cardPrint.preparing)
            return fail(qsTr("Print preflight was superseded by another print request."), request.id)
        const paper = action.paper === "letter" ? qsTr("US Letter") : qsTr("A4")
        const options = {paper: action.paper, margin_mm: 5, cut_line_style: "dashed_grid", gap_mm: 0.2, stroke_width_mm: 0.2}
        const imposition = Object.assign({sides: action.sides, content: "quantities"}, action.rear)
        const size = (snapshotPreview().template || {}).print_size_mm
        let layout
        if (action.columns === null && size) {
            options.card_width_mm = size.width
            options.card_height_mm = size.height
            layout = qsTr("%1 × %2 mm").arg(size.width).arg(size.height)
        } else {
            imposition.columns = action.columns === null ? 3 : action.columns
            imposition.rows = action.rows === null ? 3 : action.rows
            layout = qsTr("%1 columns × %2 rows").arg(imposition.columns).arg(imposition.rows)
        }
        if (printScope === "single") {
            const card = workspace.cards.find(card => card.id === request.ids[0])
            imposition.content = "repeat"
            imposition.card_id = card.id
            imposition.copies = card.quantity
        }
        const sides = action.sides === "duplex" ? qsTr("double-sided")
            : action.sides === "backs" ? qsTr("backs only") : qsTr("fronts only")
        const target = {artifact_id: workspace.draftSnapshot.artifact_id, draft_digest: request.digest}
        if (!workspace.cardPrint.preflightDraft(target, options, imposition))
            return fail(qsTr("Deck could not start print preflight."), request.id)
        const intent = Object.assign({operation: "print_preflight", scope: printScope, paper: action.paper, sides: action.sides,
            columns: imposition.columns || null, rows: imposition.rows || null}, action.rear)
        pendingCheck = {kind: "print", request, version: workspace.cardPrint.version, paper, sides, layout, intent,
            options, imposition}
        return true
    }
    function finishPreflight(version, success) {
        const check = pendingCheck
        if (!check || check.kind !== "print" || check.version !== version) return
        try {
            if (!currentTarget(check.request)) return stale(check.request)
            if (check.request.selectionGeneration !== selectionGeneration) return printSelectionChanged(check.request)
            if (!success) return fail(workspace.cardPrint.error || qsTr("Print preflight found a problem with these cards."), check.request.id)
            const scope = check.intent.scope === "all" ? qsTr("all cards")
                : workspace.cardName(workspace.cards.find(card => card.id === check.request.ids[0]))
            reportRecentAction(check.request, ["print_preflight"], check.request.ids, [], [check.intent])
            const printPreview = {request: check.request, options: check.options, imposition: check.imposition}
            let summary = qsTr("Print preflight passed for %1 · %2 · %3 · %4.").arg(scope)
                .arg(check.paper).arg(check.layout).arg(check.sides)
            if (check.imposition.sides !== "fronts") {
                const edge = check.imposition.flip_edge === "short" ? qsTr("Short edge") : qsTr("Long edge")
                summary += "\n" + qsTr("Back bleed %1 mm · %2 · Back offset X %3 mm, Y %4 mm.")
                    .arg(check.imposition.back_bleed_mm).arg(edge).arg(check.imposition.back_offset_x_mm).arg(check.imposition.back_offset_y_mm)
            }
            appendOutcome("assistant", summary, check.request.id, "checked", check.request.ids, printPreview)
        } finally {
            if (pendingCheck === check) pendingCheck = null
        }
    }
    function printPreviewCurrent(message) {
        const preview = message && message.printPreview
        return !!preview && preview.request.selectionGeneration === selectionGeneration && currentTarget(preview.request)
    }
    function openPrintPreview(message) {
        if (!canSend || chat.busy || !printPreviewCurrent(message)) return false
        if (workspace.openPrintLayout(message.printPreview)) return true
        append("error", workspace.cardPrint.error || qsTr("Deck could not open the print preview."), message.requestId)
        return false
    }
    function artworkPrompt(action) {
        const preview = snapshotPreview()
        const opening = (preview.template || {}).artwork_window || (
            workspace.selectedCardId === action.card_id && preview.selected_card_id === action.card_id
                && workspace.currentLayout.mode === "image" ? workspace.previewCanvasSize : null)
        const prompt = action.prompt.trim()
        if (!opening || !Number.isFinite(opening.width) || !Number.isFinite(opening.height)
            || opening.width <= 0 || opening.height <= 0) return prompt
        return prompt + "\n\nThe card's artwork opening is " + opening.width + " × " + opening.height
            + ". Compose the illustration to fit this aspect ratio."
    }
    function artworkInputs(reference, request) {
        if (reference !== "attachment" && reference !== "use_attachment") return []
        const images = request.artworkReferences.map(url => chat.artworkReference(request.id, url))
        return images.length > 0 && images.every(image => image.length > 0) ? images : null
    }
    function releaseDiscardableArtwork(replaceCard = "") {
        const previous = pendingArtwork
        const orphaned = !previous && !!artworkController.chatRequestId
        const replacesPreview = previous && !previous.batch && previous.cardId === replaceCard
        if (!artworkController.busy && artworkController.ready
            && (orphaned || (previous && !artworkTargetCurrent) || replacesPreview)) {
            pendingArtwork = null
            artworkController.discard()
            if (previous?.batch) finishArtworkBatch(previous.batch, true)
            else if (previous) appendOutcome("assistant", qsTr("Set aside the previous artwork preview."),
                previous.request.id, "declined", [previous.cardId])
        }
        return !artworkController.busy && !artworkController.ready
    }
    function startArtworkBatchStep(batch) {
        const job = batch.jobs[batch.index]
        if (!job) return finishArtworkBatch(batch, false)
        const card = workspace.cards.find(item => item.id === job.card_id)
        if (!workspaceReady || documentIdentity !== batch.request.document || workspace.dirty
            || !card || card.artwork || card.art_prompt !== job.prompt)
            return finishArtworkBatch(batch, true)
        const request = Object.assign({}, batch.request, {id: newIdentity("card-art"),
            digest: workspace.draftSnapshot.draft_digest, expectedHead: workspace.draftSnapshot.expected_head,
            acceptedVersion: workspace.controller.source.revision_id, draftGeneration: workspace.controller.draftGeneration,
            focusGeneration, selectionGeneration})
        return beginArtwork(job, request, "", batch)
    }
    function finishArtworkBatch(batch, stopped) {
        const count = qsTr("Used artwork on %1 of %2 cards.").arg(batch.applied).arg(batch.jobs.length)
        const summary = stopped ? qsTr("Artwork generation stopped.") + " " + count : count
        appendOutcome("assistant", summary, batch.request.id, "applied", batch.jobs.map(job => job.card_id))
        return true
    }
    function beginArtwork(action, request, followUp, batch = null) {
        if (request.selectionGeneration !== selectionGeneration)
            return fail(qsTr("The chat selection changed. Send the artwork request again."), request.id)
        const inputs = batch ? batch.inputs : artworkInputs(action.reference, request)
        if (!inputs) return fail(qsTr("Deck could not read the selected artwork references."), request.id)
        const styleImages = (action.style_card_ids || []).map(id => request.stylePreviews.get(id).data)
        if (!releaseDiscardableArtwork(action.card_id))
            return fail(qsTr("Finish the other artwork task before starting a new one."), request.id)
        const name = workspace.cardName(workspace.cards.find(card => card.id === action.card_id))
        const started = artworkController.startFromChat(request.id, action.card_id, request.digest,
            action.type === "use_attached_artwork" ? "" : artworkPrompt(action), action.reference, inputs, styleImages)
        if (artworkController.chatRequestId !== request.id) {
            if (batch) return finishArtworkBatch(batch, true)
            return fail(qsTr("Deck could not start artwork generation for this card."), request.id)
        }
        pendingArtwork = {request, name, cardId: action.card_id, operation: action.type, batch}
        const outcomeId = batch ? batch.request.id : request.id
        recordOutcome(outcomeId, "artwork_pending", qsTr("Artwork generation is pending review."),
            batch ? batch.jobs.map(job => job.card_id) : [action.card_id])
        if (started && followUp.length) append("assistant", followUp, request.id)
        const heading = batch && batch.jobs.length > 1
            ? qsTr("Artwork %1 of %2 · %3").arg(batch.index + 1).arg(batch.jobs.length).arg(name)
            : qsTr("Artwork for %1").arg(name)
        append("assistant", heading, request.id, null, true)
        refreshArtworkOutcome()
        return started
    }
    function refreshArtworkOutcome() {
        if (decidingArtwork || !artworkRequestId) return
        const requestId = artworkRequestId
        const batch = pendingArtwork.batch
        const outcomeId = batch ? batch.request.id : requestId
        const current = recovery.find(turn => turn.id === outcomeId)
        if (!current || !["artwork_pending", "artwork_review"].includes(current.status)) return
        let status, text
        if (artworkReady) {
            status = "artwork_review"
            text = qsTr("An artwork candidate is ready for review.")
        } else if (artworkController.error.length) {
            status = "failed"
            text = qsTr("Artwork generation failed.")
        } else if (!artworkController.busy) {
            status = "cancelled"
            text = qsTr("Artwork generation was cancelled.")
        } else return
        if (status === current.status) return
        recordOutcome(outcomeId, status, text)
        if (status === "failed" || status === "cancelled") {
            const message = messages.find(item => item.artwork && item.requestId === requestId)
            if (message) message.artworkNote = text
            if (batch) return finishArtworkBatch(batch, true)
        }
        saveConversation()
    }
    function ownsArtwork(message) {
        return !!artworkRequestId && message && message.artwork && message.requestId === artworkRequestId
    }
    function cancelArtwork(message) {
        if (!ownsArtwork(message)) return false
        if (artworkReady && pendingArtwork.batch) {
            const batch = pendingArtwork.batch
            pendingArtwork = null
            artworkController.discard()
            return finishArtworkBatch(batch, true)
        }
        if (!artworkBusy) return false
        artworkController.cancel()
        return true
    }
    function discardArtwork(message) {
        if (!ownsArtwork(message) || !artworkReady) return false
        const batch = pendingArtwork.batch
        const targetCurrent = artworkTargetCurrent
        pendingArtwork = null
        artworkController.discard()
        if (batch) return targetCurrent
            ? startArtworkBatchStep(Object.assign({}, batch, {index: batch.index + 1}))
            : finishArtworkBatch(batch, true)
        appendOutcome("assistant", qsTr("Kept the card unchanged."), message.requestId, "declined")
        return true
    }
    function applyArtwork(message) {
        if (!ownsArtwork(message) || !artworkCanApply) return false
        const {request, name, cardId, operation, batch} = pendingArtwork
        const before = workspace.composition
        decidingArtwork = true
        let applied
        try { applied = workspace.applyCodexArtwork() } finally { decidingArtwork = false }
        if (!applied) {
            if (artworkError.length) return false
            append("error", workspace.localError || workspace.controller.error || qsTr("Deck could not save these edits."), request.id)
            return false
        }
        pendingArtwork = null
        const changes = Plan.cardChanges(before, workspace.composition)
        if (batch) {
            reportRecentAction(batch.request, [operation], [cardId], changes)
            append("assistant", qsTr("Updated the artwork for %1.").arg(name), batch.request.id)
            return startArtworkBatchStep(Object.assign({}, batch, {index: batch.index + 1, applied: batch.applied + 1}))
        }
        reportRecentAction(request, [operation], [cardId], changes)
        appendOutcome("assistant", qsTr("Updated the artwork for %1.").arg(name), request.id, "applied", [cardId])
        return true
    }
    function beginFrame(action, request, prepared) {
        const preview = prepared || workspace.controller.previewFrame(request.referenceId, action.patches)
        if (!preview.preview_digest || !preview.image)
            return fail(workspace.controller.error || qsTr("Deck could not preview the shared frame."), request.id, "rejected")
        pendingFrame = {request, patches: action.patches, digest: preview.preview_digest, image: preview.image}
        const heading = qsTr("Shared frame preview · %n card(s)", "", workspace.cards.length)
        const detail = Plan.portableText(action.summary, 500)
        recordOutcome(request.id, "replied", heading, [])
        appendMessage({role: "assistant", text: detail ? heading + "\n" + detail : heading,
            requestId: request.id, frame: true})
        return true
    }
    function frameFor(message) {
        return message?.frame && pendingFrame?.request.id === message.requestId ? pendingFrame : null
    }
    function frameCanApply(message) {
        const candidate = frameFor(message)
        return !!candidate && !working && workspaceReady && currentDraftTarget(candidate.request)
    }
    function discardFrame(message) {
        if (!frameFor(message)) return false
        pendingFrame = null
        appendOutcome("assistant", qsTr("Kept the previous shared frame."), message.requestId, "declined")
        return true
    }
    function applyFrame(message) {
        if (!frameCanApply(message)) return false
        const candidate = pendingFrame
        if (!workspace.applySharedFrame(candidate.request.digest, candidate.digest, candidate.patches, message.requestId))
            return fail(workspace.controller.error || qsTr("Deck could not save the shared frame."), message.requestId)
        pendingFrame = null
        const ids = workspace.cards.map(card => card.id)
        reportRecentAction(candidate.request, ["edit_shared_frame"], ids)
        appendOutcome("assistant", qsTr("Updated the shared frame for %n card(s).", "", workspace.cards.length),
            message.requestId, "applied", ids)
        return true
    }
    function beginDraftEdit(plan, request) {
        if (!request.toolPlan && !workspace.controller.validateDraft(plan.next))
            return fail(workspace.controller.error || failureMessage("draft_edit"), request.id, "rejected")
        pendingDraftEdit = {plan, request}
        const changes = Plan.cardChanges(workspace.composition, plan.next)
        const lines = [summarizeChanges(qsTr("Review card set edits"), changes)]
        if (plan.shared.length) lines.push(qsTr("Shared settings affect all %n card(s).", "", workspace.cards.length))
        if (plan.reordered) lines.push(qsTr("Card order will change."))
        const summary = lines.join("\n")
        recordOutcome(request.id, "replied", summary, [])
        appendMessage({role: "assistant", text: summary, requestId: request.id, draftProposal: true})
        return true
    }
    function draftFor(message) {
        return message?.draftProposal && pendingDraftEdit?.request.id === message.requestId ? pendingDraftEdit : null
    }
    function draftCanApply(message) {
        const candidate = draftFor(message)
        return !!candidate && !working && !chat.busy && workspaceReady && currentTarget(candidate.request)
    }
    function discardDraftEdit(message) {
        if (!draftFor(message)) return false
        pendingDraftEdit = null
        appendOutcome("assistant", qsTr("Kept the card set unchanged."), message.requestId, "declined")
        return true
    }
    function applyDraftEdit(message) {
        if (!draftCanApply(message)) return false
        const {plan, request} = pendingDraftEdit
        if (plan.kind === "edit") {
            if (!workspace.controller.validateDraft(plan.next))
                return fail(workspace.controller.error || failureMessage("draft_edit"), request.id)
            pendingDraftEdit = null
            return applyEdit(plan, request)
        }
        const before = workspace.composition
        if (!workspace.controller.validateDraft(plan.next) || !workspace.saveEdit(plan.next, request.id))
            return fail(workspace.localError || workspace.controller.error || failureMessage("draft_edit"), request.id)
        pendingDraftEdit = null
        insertedCardIds = [...new Set([...insertedCardIds, ...plan.inserted])].slice(-64)
        const ids = [...new Set([...plan.affected, ...plan.inserted, ...(plan.shared.length ? workspace.cards.map(card => card.id) : [])])]
        reportRecentAction(request, ["edit_card_set"], ids, Plan.cardChanges(before, workspace.composition))
        appendOutcome("assistant", qsTr("Applied the reviewed card set edits."), message.requestId, "applied", ids)
        return true
    }
    function finish(requestId, result) {
        const request = activeRequest
        if (!request || request.id !== requestId) return
        try {
            if (request.cancelled) return fail(qsTr("Stopped waiting for Codex."), request.id, "cancelled")
            const usage = typeof chat.completedUsage === "function" ? chat.completedUsage() : null
            if (usage && Object.keys(usage).length) pendingUsage = {id: requestId, values: usage}
            return applyResponse(request, result)
        } finally {
            if (activeRequest === request) activeRequest = null
        }
    }
    function applyResponse(request, result) {
        if (!currentSetTarget(request)
            || (request.toolPlan?.kind !== "edit_shared_frame" && focusGeneration !== request.focusGeneration))
            return stale(request)
        let plan
        try {
            const response = Plan.decodeResponse(result, request.id)
            if (!request.toolPlan && ["edit_card_set", "edit_shared_frame"].includes(response.actions[0]?.type))
                throw new Error("editor_tool")
            plan = request.toolPlan || Plan.prepare(response, request, workspace.composition, request.sourceColors,
                ids => workspace.nextCardId(ids))
            if (plan.artworkJobs?.length) {
                plan.artworkInputs = artworkInputs(plan.artworkJobs[0].reference, request)
                if (!plan.artworkInputs)
                    return fail(qsTr("Deck could not read the selected artwork references."), request.id)
            }
        } catch (error) {
            return fail(failureMessage(error.message), request.id, "rejected")
        }
        if (!workspaceReady && !["answer", "edit", "edit_shared_frame", "edit_card_set"].includes(plan.kind))
            return fail(qsTr("Deck is still finishing another operation. Try again when it completes."), request.id)
        switch (plan.kind) {
        case "answer":
            const answer = Plan.portableText(plan.text, 1200)
            if (request.question.length && answer.length) recentQuestions = [...recentQuestions.slice(-3), {ids: request.ids,
                scope: request.scopeKey, digest: request.digest, question: request.question, answer}]
            appendOutcome("assistant", plan.text, request.id, "replied")
            return
        case "edit": {
            const wholeSet = workspace.cards.length > 1 && Plan.printScope(workspace.cards, request) === "all"
            const addsCards = plan.operations.some(operation => operation === "add_cards" || operation === "add_illustrated_cards")
            if ((!workspaceReady || (request.toolPlan && wholeSet && !addsCards))
                && !Plan.equal(workspace.composition, plan.next)) {
                plan.shared = plan.operations.includes("set_shared_back") ? ["back"] : []
                return beginDraftEdit(plan, request)
            }
            return applyEdit(plan, request)
        }
        case "undo": return restore(false, request)
        case "redo": return restore(true, request)
        case "review": return beginReview(request)
        case "print_preflight": return beginPreflight(plan.action, request, plan.printScope)
        case "generate_artwork":
        case "use_attached_artwork": return beginArtwork(plan.action, request, plan.followUp)
        case "edit_shared_frame": return beginFrame(plan.action, request, plan.preview)
        case "edit_card_set": return beginDraftEdit(plan, request)
        }
    }

    property Connections conversationSignals: Connections {
        target: root.chat
        function onCompleted(requestId, result) { root.finish(requestId, result) }
        function onFailed(requestId, message) {
            if (!root.activeRequest || root.activeRequest.id !== requestId) return
            const cancelled = root.activeRequest.cancelled
            root.activeRequest = null
            root.fail(message, requestId, cancelled ? "cancelled" : "failed", false)
        }
    }
    property Connections artworkSignals: Connections {
        target: root.artworkController
        function onChanged() { root.refreshArtworkOutcome() }
    }
    property Connections workspaceSignals: Connections {
        target: root.workspace
        function onSelectedCardIdChanged() { ++root.focusGeneration }
    }
    property Connections reviewSignals: Connections {
        target: root.workspace ? root.workspace.controller : null
        function onReviewFinished(artifactId, draftDigest, success) {
            root.finishReview(artifactId, draftDigest, success)
        }
    }
    property Connections printSignals: Connections {
        target: root.workspace ? root.workspace.cardPrint : null
        function onDraftPreflightFinished(version, success) { root.finishPreflight(version, success) }
        function onDocumentChanged() {
            const check = root.pendingCheck
            if (check && check.kind === "print" && check.version !== root.workspace.cardPrint.version) {
                root.pendingCheck = null
                root.fail(qsTr("Print preflight was superseded by another print request."), check.request.id)
            }
        }
    }
}
