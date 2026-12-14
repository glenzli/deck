import QtQml
import "CardChatPlan.js" as Plan
import "CardListImport.js" as CardListImport

QtObject {
    id: root
    objectName: "deckCardChatActions"
    required property var workspace
    required property var chat
    required property var draftHistory
    required property string selectionIdentity
    property var messages: []
    property var activeRequest: null
    property var pendingCheck: null
    property var pendingArtwork: null
    property var recentActions: []
    property var recentQuestions: []
    property var insertedCardIds: []
    property int requestSequence: 0
    property int focusGeneration: 0
    property int selectionGeneration: 0
    readonly property bool working: activeRequest !== null || pendingCheck !== null
    readonly property string documentIdentity: workspace ? workspace.menuIdentity(false) : ""
    readonly property bool workspaceReady: !!workspace && workspace.visible && workspace.currentSession
        && !!workspace.draftSnapshot.artifact_id && !workspace.versionSaving && !workspace.controller.reviewing
        && !workspace.cardPrint.running && !workspace.cardPrint.preparing && !workspace.chatPresentationBusy
    readonly property bool canSend: workspaceReady && !working
    readonly property bool printPreviewNeedsAdoption: !!workspace && !workspace.controller.currentAccepted
    readonly property var artworkController: workspace ? workspace.codexArtwork : null
    readonly property string artworkRequestId: pendingArtwork && artworkController
        && artworkController.chatRequestId === pendingArtwork.request.id ? pendingArtwork.request.id : ""
    readonly property bool artworkBusy: !!artworkRequestId && artworkController.busy
        && !artworkController.ready && !artworkController.error.length
    readonly property bool artworkReady: !!artworkRequestId && artworkController.ready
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
    onDocumentIdentityChanged: {
        if (messages.length || working || pendingArtwork) clear()
    }
    function clear() {
        activeRequest = null
        cancelCheck()
        const artworkId = artworkRequestId
        pendingArtwork = null
        if (artworkId) artworkController.discard()
        messages = []
        recentActions = []
        recentQuestions = []
        insertedCardIds = []
        if (chat) chat.reset()
    }
    function cancelCheck() {
        const check = pendingCheck
        if (!check) return false
        pendingCheck = null
        if (check.kind === "review" && workspace.controller.reviewing && currentTarget(check.request))
            workspace.controller.invalidateReview()
        if (check.kind === "print" && check.version === workspace.cardPrint.version)
            workspace.cardPrint.closePreview()
        return true
    }
    function append(role, text, requestId = "", printPreview = null, artwork = false) {
        appendMessage({role, text, requestId, printPreview, artwork})
    }
    function appendMessage(message) {
        const kept = messages.slice(-99)
        const artworkEntry = messages.find(entry => entry.artwork && entry.requestId === artworkRequestId)
        if (artworkEntry && !kept.includes(artworkEntry)) {
            kept.shift()
            kept.unshift(artworkEntry)
        }
        messages = [...kept, message]
    }
    function fail(text, requestId = "") {
        append("error", text, requestId)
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
        case "artwork_attachment": return qsTr("Attach exactly one PNG or JPEG for the artwork reference.")
        case "print_scope": return qsTr("Choose one card or All cards to run print preflight.")
        case "print_grid": return qsTr("Print preflight needs both rows and columns between 1 and 8.")
        default: return qsTr("Deck could not validate this response. Try again with a more specific request.")
        }
    }
    function stale(request) {
        return fail(qsTr("The card or draft changed while Codex was working. Send the request again for the current draft."), request.id)
    }
    function currentTarget(request) {
        return workspace.visible && !workspace.chatPresentationBusy && currentDraftTarget(request)
            && focusGeneration === request.focusGeneration
    }
    function currentDraftTarget(request) {
        return workspace.currentSession && !workspace.dirty && !workspace.versionSaving
            && documentIdentity === request.document
            && workspace.draftSnapshot.draft_digest === request.digest
            && workspace.draftSnapshot.expected_head === request.expectedHead
            && workspace.controller.source.revision_id === request.acceptedVersion
            && workspace.controller.reviewGeneration === request.editGeneration
    }
    function reportRecentAction(request, operations, ids, changes = [], intent = null) {
        const intentBytes = request.allowIntent && intent ? CardListImport.utf8Length(JSON.stringify(intent)) : 0
        recentActions = [...recentActions.slice(-9), {operations, ids, changes, scopeIds: request.ids,
            intent: intentBytes > 0 && intentBytes <= 768 ? intent : null, intentBytes,
            digest: workspace.draftSnapshot.draft_digest, focus: workspace.selectedCardId}]
    }
    function recentContext(request) {
        const inScope = new Set(request.ids)
        const allowed = new Set(inScope)
        // Whole-set history may refer to chat-created cards currently in the redo stack.
        if (request.scope === "all") for (const id of insertedCardIds) allowed.add(id)
        const actions = []
        let remainingIntents = 3, remainingBytes = 768
        for (const item of recentActions.slice().reverse()) {
            const ids = item.ids.filter(id => allowed.has(id))
            if (!ids.length) continue
            const effects = Plan.presentEffects(item, workspace.composition, allowed)
            const current = effects.length ? effects.every(effect => effect.status === "current")
                : item.digest === request.digest
                    && (!item.operations.includes("focus_card") || item.focus === request.referenceId)
            const record = {operations: item.operations, card_ids: ids, effects,
                status: current ? "current" : "changed_since"}
            // Carry only locally validated settings, never the previous prompt or attachment.
            if (item.intent && current && remainingIntents > 0 && item.intentBytes <= remainingBytes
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
        return recentQuestions.filter(turn => turn.digest === request.digest
            && turn.ids.every(id => request.ids.includes(id))).slice(-2)
            .map(turn => ({question: turn.question, answer: turn.answer}))
    }
    function snapshotPreview() {
        // The browse controller may still be rendering a prior draft. The primary controller
        // clears its own review whenever a draft edit or document change invalidates it.
        return workspace.browseDraftCurrent ? workspace.previewSnapshot : workspace.reviewedPreview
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
            } else files.push(attachment)
        }
        return files
    }
    function historySnapshot(redo, request) {
        const next = Plan.restoreTarget(draftHistory, redo, workspace.composition, request, insertedCardIds)
        return next && !workspace.templateTextError(next).length ? next : null
    }
    function submit(text, scope, selectedIds = [], attachments = []) {
        if (!canSend || !chat || chat.busy || chat.loadingModels) return false
        if (!text.trim().length) return false
        const bytes = CardListImport.utf8Length(text)
        if (bytes < 0 || bytes > 64 * 1024)
            return fail(qsTr("This message is too large or contains unsupported characters. Try sending a shorter message."))
        if (!workspace.flush())
            return fail(workspace.templateDraftError || workspace.controller.error || qsTr("Save the current changes before sending a message."))
        const ids = Plan.targets(workspace.cards, scope, workspace.selectedCardId, selectedIds)
        if (!ids.length) return fail(qsTr("Choose at least one card before sending a message."))
        const request = {
            id: "card-chat-" + Date.now().toString(36) + "-" + (++requestSequence).toString(36),
            scope, ids, referenceId: workspace.selectedCardId, document: documentIdentity,
            digest: workspace.draftSnapshot.draft_digest, expectedHead: workspace.draftSnapshot.expected_head,
            acceptedVersion: workspace.controller.source.revision_id, editGeneration: workspace.controller.reviewGeneration,
            focusGeneration, selectionGeneration, allowIntent: attachments.length === 0,
            question: attachments.length ? "" : Plan.excerpt(text, 800)
        }
        const files = resolveAttachments(request, attachments)
        if (!files) return fail(qsTr("The current card face is still updating. Wait for its preview and send again."))
        request.artworkReferences = files.filter(file => /^file:\/\/\/.*\.(png|jpe?g)$/i.test(String(file)))
        const preview = snapshotPreview()
        const rows = Plan.byId(preview.cards || [])
        request.sourceColors = (preview.template || {}).colors || []
        const context = Plan.context(workspace.composition, request, rows, request.sourceColors,
            !!historySnapshot(false, request), !!historySnapshot(true, request),
            recentContext(request), previousQuestions(request))
        const targetNames = workspace.cards.filter(card => ids.includes(card.id)).map(card => workspace.cardName(card))
        appendMessage({role: "user", text, scope, selectedIds: [...selectedIds],
            attachments: [...attachments], targetNames, requestId: request.id})
        activeRequest = request
        if (chat.send(request.id, text, Plan.copy(context), Plan.wireSchema(request.id), Plan.instructions(), files)) return true
        activeRequest = null
        return fail(chat.error || qsTr("Deck could not send this message to Codex."), request.id)
    }
    function applyEdit(plan, request) {
        const before = workspace.composition
        const edited = !Plan.equal(before, plan.next)
        if (edited && !workspace.saveEdit(plan.next))
            return fail(workspace.localError || workspace.controller.error || qsTr("Deck could not save these edits."), request.id)
        if (plan.focusId) workspace.revealCard(plan.focusId)
        if (edited) {
            insertedCardIds = [...new Set([...insertedCardIds, ...plan.inserted])].slice(-64)
            const changes = Plan.cardChanges(before, workspace.composition)
            const ids = changes.map(change => change.id)
            if (plan.focusId && !ids.includes(plan.focusId)) ids.push(plan.focusId)
            reportRecentAction(request, plan.operations, ids, changes, plan.intent)
            if (plan.createdFromStarter) {
                append("assistant", qsTr("Created %n card(s).", "", changes.length), request.id)
                return true
            }
            const count = changes.length - plan.inserted.length
            const added = plan.inserted.length ? qsTr("Added %n card(s).", "", plan.inserted.length) : ""
            const updated = count ? qsTr("Updated %n card(s).", "", count) : ""
            append("assistant", [added, updated].filter(text => text.length).join(" "), request.id)
        } else if (plan.focusId) {
            reportRecentAction(request, ["focus_card"], [plan.focusId])
            append("assistant", qsTr("Selected %1.").arg(workspace.cardName(workspace.currentCard)), request.id)
        } else append("assistant", qsTr("The cards already match these edits."), request.id)
        return true
    }
    function restore(redo, request) {
        const before = workspace.composition
        if (!historySnapshot(redo, request))
            return fail(qsTr("The latest history entry cannot be restored for these cards. Check the scope or use the workbench’s Undo and Redo controls."), request.id)
        if (!workspace.restoreDraft(redo))
            return fail(workspace.controller.error || qsTr("Deck could not restore this draft edit."), request.id)
        const changes = Plan.cardChanges(before, workspace.composition)
        reportRecentAction(request, [redo ? "redo" : "undo"], changes.length ? changes.map(change => change.id) : request.ids, changes)
        append("assistant", redo ? qsTr("Redid the latest draft edit.") : qsTr("Undid the latest draft edit."), request.id)
        return true
    }
    function beginReview(request, print = null) {
        const primary = request.ids.includes(request.referenceId) ? request.referenceId : request.ids[0]
        if (!workspace.controller.reviewAsync(primary))
            return fail(qsTr("Deck could not start checking these cards."), request.id)
        pendingCheck = {kind: "review", request, kitId: workspace.draftSnapshot.artifact_id, print}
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
        append("assistant", summary, request.id)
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
        const imposition = {sides: action.sides, content: "quantities"}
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
        const intent = {operation: "print_preflight", scope: printScope, paper: action.paper, sides: action.sides,
            columns: imposition.columns || null, rows: imposition.rows || null}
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
            append("assistant", qsTr("Print preflight passed for %1 · %2 · %3 · %4.").arg(scope)
                .arg(check.paper).arg(check.layout).arg(check.sides), check.request.id, printPreview)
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
        return fail(workspace.cardPrint.error || qsTr("Deck could not open the print preview."), message.requestId)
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
    function beginArtwork(action, request, followUp) {
        if (request.selectionGeneration !== selectionGeneration)
            return fail(qsTr("The chat selection changed. Send the artwork request again."), request.id)
        if (artworkController.busy || artworkController.ready)
            return fail(qsTr("Finish the other artwork task before starting a new one."), request.id)
        const reference = action.reference === "attachment"
            ? chat.artworkReference(request.id, request.artworkReferences[0]) : ""
        const name = workspace.cardName(workspace.cards.find(card => card.id === action.card_id))
        const started = artworkController.startFromChat(request.id, action.card_id, request.digest,
            artworkPrompt(action), action.reference, reference)
        if (artworkController.chatRequestId !== request.id)
            return fail(qsTr("Deck could not start artwork generation for this card."), request.id)
        pendingArtwork = {request, name, cardId: action.card_id}
        if (started && followUp.length) append("assistant", followUp, request.id)
        append("assistant", qsTr("Artwork for %1").arg(name), request.id, null, true)
        return started
    }
    function ownsArtwork(message) {
        return !!artworkRequestId && message && message.artwork && message.requestId === artworkRequestId
    }
    function cancelArtwork(message) {
        if (!ownsArtwork(message) || !artworkBusy) return false
        artworkController.cancel()
        return true
    }
    function discardArtwork(message) {
        if (!ownsArtwork(message) || !artworkReady) return false
        artworkController.discard()
        pendingArtwork = null
        append("assistant", qsTr("Kept the card unchanged."), message.requestId)
        return true
    }
    function applyArtwork(message) {
        if (!ownsArtwork(message) || !artworkCanApply) return false
        const {request, name, cardId} = pendingArtwork
        const before = workspace.composition
        if (!workspace.applyCodexArtwork()) {
            if (artworkError.length) return false
            return fail(workspace.localError || workspace.controller.error || qsTr("Deck could not save these edits."), request.id)
        }
        pendingArtwork = null
        const changes = Plan.cardChanges(before, workspace.composition)
        reportRecentAction(request, ["generate_artwork"], [cardId], changes)
        append("assistant", qsTr("Updated the artwork for %1.").arg(name), request.id)
        return true
    }
    function finish(requestId, result) {
        const request = activeRequest
        if (!request || request.id !== requestId) return
        try {
            return applyResponse(request, result)
        } finally {
            if (activeRequest === request) activeRequest = null
        }
    }
    function applyResponse(request, result) {
        if (!currentTarget(request) || !workspaceReady) return stale(request)
        let plan
        try {
            const response = Plan.decodeResponse(result, request.id)
            plan = Plan.prepare(response, request, workspace.composition, request.sourceColors,
                ids => workspace.nextCardId(ids))
        } catch (error) {
            return fail(failureMessage(error.message), request.id)
        }
        switch (plan.kind) {
        case "answer":
            if (request.question.length) recentQuestions = [...recentQuestions.slice(-3), {ids: request.ids,
                digest: request.digest, question: request.question, answer: Plan.excerpt(plan.text, 1200)}]
            append("assistant", plan.text, request.id)
            return
        case "edit": return applyEdit(plan, request)
        case "undo": return restore(false, request)
        case "redo": return restore(true, request)
        case "review": return beginReview(request)
        case "print_preflight": return beginPreflight(plan.action, request, plan.printScope)
        case "generate_artwork": return beginArtwork(plan.action, request, plan.followUp)
        }
    }

    property Connections conversationSignals: Connections {
        target: root.chat
        function onCompleted(requestId, result) { root.finish(requestId, result) }
        function onFailed(requestId, message) {
            if (!root.activeRequest || root.activeRequest.id !== requestId) return
            root.activeRequest = null
            root.fail(message, requestId)
        }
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
