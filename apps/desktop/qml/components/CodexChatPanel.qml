pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Effects
import QtQuick.Layouts
import QtQuick.Window
import Deck.Desktop

Item {
    id: root
    objectName: "deckCodexChatPanel"
    required property CodexChatController chat
    required property CardChatActions actions
    required property string identity
    required property var cards
    required property string currentCardId
    required property string currentCardName
    property bool open: false
    property bool returnSends: true
    property bool showHiddenModels: false
    property string scope: "current"
    property var selection: []
    property var attachments: []
    property string notice: ""
    property string draftIdentity: ""
    // Unsent input stays in this window and is restored only for the same card set.
    property var unsentDrafts: new Map()
    property var composerTarget: null
    property var restoredDraftTarget: null
    property string restoredDraftIdentity: ""
    property bool restoredDraftNeedsTarget: false
    readonly property bool hasRestoredUnsentDraft: restoredDraftIdentity.length > 0
        && restoredDraftIdentity === identity && (prompt.text.length > 0 || attachments.length > 0)
    property var displayedMessages: []
    property var messagesByIndex: ({})
    property int nextMessageIndex: 0
    readonly property var inputMethod: Qt.inputMethod
    signal settingsRequested()
    signal newProjectRequested()
    signal openProjectRequested()
    signal focusReturned()
    signal artworkPreviewRequested(var reply, Item focusItem)
    signal attachmentPreviewRequested(url source, string name, Item focusItem)

    readonly property bool promptFocused: open && prompt.activeFocus
    readonly property bool promptComposing: promptFocused && prompt.inputMethodComposing
    readonly property bool usesPromptUndo: promptFocused && (prompt.canUndo || prompt.inputMethodComposing)
    readonly property bool usesPromptRedo: promptFocused && (prompt.canRedo || prompt.inputMethodComposing)
    readonly property var selectedCardIds: cards.map(card => card.id).filter(id => selection.includes(id))
    readonly property string selectionIdentity: JSON.stringify([scope, selectedCardIds])
    readonly property bool hasCardText: cards.some(card => [card.title, card.rules, card.flavor]
        .concat(Object.values(card.template_fields || {})).some(value => String(value || "").trim().length > 0))
    readonly property var scopes: [
        {value: "current", label: currentCardId.length
            ? qsTr("Current card · %1").arg(currentCardName) : qsTr("No current card")},
        {value: "selected", label: qsTr("Selected · %1").arg(selectedCardIds.length)},
        {value: "all", label: qsTr("All · %1").arg(cards.length)}
    ]
    readonly property var selectedModel: modelPicker.selectedModel
    readonly property string attachmentError: selectedModel && selectedModel.acceptsImages === false
        && attachments.some(isImageAttachment)
        ? qsTr("The selected model does not support image attachments.") : ""
    readonly property var latestReply: lastMessage(false)
    readonly property var lastUserMessage: lastMessage(true)
    readonly property bool mayRetry: !!lastUserMessage && !chat.busy && !actions.working
        && !prompt.text.length && !attachments.length && !prompt.inputMethodComposing
        && (!lastUserMessage.hadAttachments || (lastUserMessage.attachments || []).length > 0)
    readonly property bool maySend: actions.canSend && !actions.working && !actions.artworkBusy
        && !chat.busy && !chat.loadingModels
        && !!chat.model && prompt.text.trim().length > 0 && !prompt.inputMethodComposing
        && !attachmentError.length && (scope === "current" ? currentCardId.length > 0
            : scope === "selected" ? selectedCardIds.length > 0 : cards.length > 0)
    readonly property int promptContentHeight: Math.max(41, Math.ceil(prompt.contentHeight + prompt.topPadding + prompt.bottomPadding))
    readonly property int promptHeight: Math.min(108, promptContentHeight)
    readonly property string sendHint: returnSends ? qsTr("Return to send · Shift+Return for a new line")
        : qsTr("%1 to send · Return for a new line").arg(Qt.platform.os === "osx" ? qsTr("⌘+Return") : qsTr("Ctrl+Return"))
    readonly property bool quotaVisible: open && !!chat.model && !chat.loadingModels
    readonly property string workStatus: chat.busy ? (chat.status || qsTr("Codex is working…"))
        : actions.artworkBusy ? qsTr("Generating artwork…") : actions.working ? qsTr("Checking the draft…") : ""
    onQuotaVisibleChanged: if (quotaVisible) Qt.callLater(() => {
        if (root.quotaVisible) root.chat.refreshQuota(false)
    })

    function lastMessage(user) {
        const messages = actions.messages
        for (let i = messages.length - 1; i >= 0; --i) {
            if ((messages[i].role === "user") === user) return messages[i]
        }
        return null
    }
    function scopeCaption(message) {
        const names = message.targetNames || []
        if (message.scope === "current") return names.length ? qsTr("Current card · %1").arg(names[0]) : ""
        if (message.scope === "all") return qsTr("All · %1").arg(names.length)
        if (message.scope !== "selected") return ""
        const count = qsTr("Selected · %1").arg(names.length)
        if (!names.length) return count
        return count + " · " + names.slice(0, 3).join(qsTr(", ")) + (names.length > 3 ? "…" : "")
    }
    function syncMessages() {
        const messages = actions.messages
        const start = messages.length ? displayedMessages.indexOf(messages[0]) : -1
        let retained = 0
        // The action transcript appends entries and may drop the oldest one at its limit.
        // Keep the shared rows in place so appending a reply leaves the reader's view intact.
        while (start >= 0 && messages[retained] && displayedMessages[start + retained] === messages[retained])
            ++retained
        if (!retained) {
            if (!messages.length && open && conversation.activeFocus)
                prompt.forceActiveFocus(Qt.OtherFocusReason)
            historyRows.clear()
            conversation.followingLatest = true
        } else {
            if (start) historyRows.remove(0, start)
            if (historyRows.count > retained) historyRows.remove(retained, historyRows.count - retained)
        }

        const indexed = {}
        for (let index = 0; index < retained; ++index)
            indexed[historyRows.get(index).messageIndex] = messages[index]
        const added = []
        for (let index = retained; index < messages.length; ++index) {
            const messageIndex = nextMessageIndex++
            indexed[messageIndex] = messages[index]
            added.push({messageIndex})
        }
        messagesByIndex = indexed
        if (added.length) historyRows.append(added)
        displayedMessages = messages
        Qt.callLater(conversation.scrollToLatest)
    }
    function isCardFace(file) { return file && file.includeCurrentFace === true }
    function isImageAttachment(file) {
        return isCardFace(file) || /\.(png|jpe?g)$/i.test(String(actions.attachmentUrl(file)))
    }
    function attachmentImage(file) {
        return !isCardFace(file) && isImageAttachment(file) ? actions.attachmentUrl(file) : ""
    }
    function displayFileName(file) {
        if (isCardFace(file)) return qsTr("Card face · %1").arg(currentCardName)
        if (file && file.clipboardUrl) return qsTr("Pasted image")
        const name = String(file).split("/").pop()
        try { return decodeURIComponent(name) } catch (error) { return name }
    }
    function show() {
        if (!identity.length) return
        open = true
        prompt.forceActiveFocus(Qt.ShortcutFocusReason)
        Qt.callLater(rememberComposerTarget)
        if (!modelPicker.models.length && !chat.busy && !chat.loadingModels) chat.refreshModels()
    }
    function startWithBrief(text) {
        if (!open || !identity.length || !text.trim().length) return false
        scope = "current"
        selection = []
        attachments = []
        prompt.text = text
        prompt.forceActiveFocus(Qt.OtherFocusReason)
        prompt.cursorPosition = prompt.length
        return true
    }
    function restoreScope(value, ids) {
        selection = value === "selected" ? ids.slice() : []
        scope = value
        notice = ""
    }
    function requireNewTarget() {
        selection = []
        scope = "selected"
        notice = qsTr("The previous target is unavailable. Choose the cards to continue.")
    }
    function hide() {
        rememberComposerTarget()
        if (prompt.inputMethodComposing) inputMethod.commit()
        options.close()
        attachmentOptions.close()
        attachmentDialog.close()
        scopePicker.popup.close()
        modelPicker.closePopup()
        quotaPicker.closePopup()
        open = false
    }
    function rememberComposerTarget() {
        // Bind only after the current card and project identities have settled.
        if (!open || !identity.length || identity !== draftIdentity || restoredDraftNeedsTarget) return
        const ids = scope === "current" ? [currentCardId]
            : scope === "selected" ? selectedCardIds.slice() : cards.map(card => card.id)
        composerTarget = currentCardId.length && ids.length
            ? {document: identity, scope, ids, referenceId: currentCardId} : null
    }
    function restoreArtworkPreviewFocus(focusItem) {
        if (focusItem && focusItem.visible && focusItem.enabled)
            focusItem.forceActiveFocus(Qt.OtherFocusReason)
        else if (conversation.count)
            conversation.forceActiveFocus(Qt.OtherFocusReason)
        else
            prompt.forceActiveFocus(Qt.OtherFocusReason)
    }
    function switchDraft() {
        if (!prompt || identity === draftIdentity) return
        hide()
        const restored = unsentDrafts.get(identity)
        unsentDrafts.delete(identity)
        let replacedUnsentDraft = false
        if (draftIdentity.length) {
            const files = attachments.filter(file => !isCardFace(file))
            unsentDrafts.delete(draftIdentity)
            if (prompt.text.length || files.length) {
                const target = composerTarget && composerTarget.document === draftIdentity
                    ? composerTarget
                    : restoredDraftNeedsTarget && restoredDraftIdentity === draftIdentity
                        ? restoredDraftTarget : null
                unsentDrafts.set(draftIdentity, {text: prompt.text, attachments: files, target})
                if (unsentDrafts.size > 8) {
                    unsentDrafts.delete(unsentDrafts.keys().next().value)
                    replacedUnsentDraft = true
                }
            }
        }
        prompt.text = restored ? restored.text : ""
        attachments = restored ? restored.attachments : []
        draftIdentity = identity
        composerTarget = null
        restoredDraftTarget = restored ? restored.target : null
        restoredDraftIdentity = restored ? identity : ""
        restoredDraftNeedsTarget = !!restored
        scope = restored ? "selected" : "current"
        selection = []
        notice = replacedUnsentDraft ? qsTr("Deck keeps unsent chat drafts for eight other card sets.") : ""
    }
    function setCardSelected(id, selected) {
        if (selected) {
            addCards([id])
        } else {
            selection = selectedCardIds.filter(cardId => cardId !== id)
            if (!selection.length && scope === "selected") scope = "current"
        }
    }
    function addCards(ids) {
        selection = Array.from(new Set(selectedCardIds.concat(ids)))
        scope = "selected"
        if (selection.length) notice = ""
    }
    function clearSelection() {
        selection = []
        if (scope === "selected") scope = "current"
    }
    function addAttachments(files) {
        const next = attachments.slice()
        for (const file of files) {
            const url = String(actions.attachmentUrl(file))
            if (!/^file:\/\/\/.*\.(png|jpe?g|txt|md|markdown|csv|tsv|json)$/i.test(url)) {
                notice = qsTr("Choose PNG, JPEG, or supported text files.")
                return
            }
            if (!next.some(existing => String(actions.attachmentUrl(existing)) === url)) next.push(file)
        }
        if (next.length > 4) {
            notice = qsTr("You can attach up to four files.")
            return
        }
        notice = ""
        attachments = next
    }
    function pasteImage(reportEmpty) {
        const image = chat.clipboardImage()
        if (!image.clipboardUrl && !image.error) {
            if (reportEmpty) notice = qsTr("The clipboard does not contain an image.")
            return false
        }
        if (image.error) notice = image.error
        else addAttachments([image])
        return true
    }
    function attachCurrentFace() {
        if (!currentCardId.length || attachments.length >= 4 || attachments.some(isCardFace)) return
        attachments = attachments.concat([{includeCurrentFace: true, cardId: currentCardId}])
    }
    function removeAttachment(index) {
        attachments = attachments.filter((_, at) => at !== index)
        notice = ""
    }
    function submit() {
        if (!maySend) return
        if (actions.submit(prompt.text, scope, selectedCardIds.slice(), attachments.slice())) {
            prompt.clear()
            attachments = []
            restoredDraftIdentity = ""
            restoredDraftTarget = null
            restoredDraftNeedsTarget = false
            notice = ""
        }
        prompt.forceActiveFocus(Qt.OtherFocusReason)
    }
    function reuseLastMessage() {
        if (!mayRetry) return
        prompt.text = lastUserMessage.text
        attachments = Array.from(lastUserMessage.attachments || []).filter(file => !isCardFace(file)
            || file.cardId === currentCardId)
        if (scopes.some(option => option.value === lastUserMessage.scope)) {
            scope = lastUserMessage.scope
            if (scope === "selected") selection = Array.from(lastUserMessage.selectedIds || [])
        }
        notice = ""
        prompt.forceActiveFocus(Qt.OtherFocusReason)
        prompt.cursorPosition = prompt.length
    }
    onIdentityChanged: switchDraft()
    onCurrentCardIdChanged: {
        if (attachments.some(file => isCardFace(file) && file.cardId !== currentCardId))
            attachments = attachments.filter(file => !isCardFace(file) || file.cardId === currentCardId)
        Qt.callLater(rememberComposerTarget)
    }
    onScopeChanged: Qt.callLater(rememberComposerTarget)
    onSelectionChanged: Qt.callLater(rememberComposerTarget)
    onCardsChanged: Qt.callLater(rememberComposerTarget)
    Component.onCompleted: {
        switchDraft()
        syncMessages()
    }

    Connections {
        target: root.actions
        function onMessagesChanged() { root.syncMessages() }
    }
    ListModel { id: historyRows }

    Timer {
        id: turnClock
        property int seconds: 0
        interval: 1000
        repeat: true
        running: root.open && root.visible && root.chat.busy
        onRunningChanged: seconds = running ? root.chat.elapsedSeconds() : 0
        onTriggered: seconds = root.chat.elapsedSeconds()
    }

    component PrintPreviewButton: ShapeButton {
        required property var reply
        compact: true
        visible: root.actions.printPreviewCurrent(reply)
        enabled: root.actions.canSend && !root.chat.busy
        text: root.actions.printPreviewNeedsAdoption ? qsTr("Adopt and preview") : qsTr("Print preview")
        onClicked: root.actions.openPrintPreview(reply)
    }

    component AttachmentPreviewButton: Button {
        id: preview
        required property url imageSource
        required property string imageName
        objectName: "deckCodexChatAttachmentPreview"
        implicitWidth: 24; implicitHeight: 24
        padding: 2
        hoverEnabled: true
        Accessible.name: qsTr("Preview %1").arg(imageName)
        onClicked: root.attachmentPreviewRequested(imageSource, imageName, preview)
        ToolTip.visible: hovered || visualFocus
        ToolTip.delay: 450
        ToolTip.text: Accessible.name
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        background: Rectangle {
            radius: Theme.compactControlRadius
            color: preview.hovered ? Theme.buttonHoverSurface : Theme.panelInset
            border.color: Theme.focusRing
            border.width: preview.visualFocus ? 1 : 0
        }
        contentItem: Item {
            Image {
                id: thumbnail
                objectName: "deckCodexChatAttachmentThumbnail"
                anchors.fill: parent
                source: preview.imageSource
                sourceSize: Qt.size(Math.ceil(width * Screen.devicePixelRatio), Math.ceil(height * Screen.devicePixelRatio))
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                autoTransform: true
            }
            ShapeIcon {
                anchors.centerIn: parent
                visible: thumbnail.status !== Image.Ready
                source: "../../icons/image.svg"
                size: 14; color: Theme.muted
            }
        }
    }
    component ArtworkReview: Column {
        id: review
        required property var reply
        readonly property bool generating: root.actions.artworkBusy
        readonly property bool ready: root.actions.artworkReady
        readonly property string error: root.actions.artworkError
        readonly property string status: root.actions.artworkStatus
        readonly property bool showsCard: ready && root.actions.artworkCardSource.toString().length > 0
        readonly property bool canEnlarge: ready && root.actions.artworkImageSource.toString().length > 0
        spacing: Theme.spaceXs
        visible: generating || ready || error.length > 0 || status.length > 0

        Rectangle {
            visible: review.ready
            width: parent.width
            height: Math.min(184, Math.round(width * 0.8))
            radius: Theme.controlRadius
            color: Theme.panelInset

            Image {
                id: candidate
                objectName: "deckCodexChatArtworkPreview"
                anchors.fill: parent
                anchors.margins: Theme.spaceXs
                source: !review.ready ? "" : review.showsCard ? root.actions.artworkCardSource
                    : root.actions.artworkImageSource
                sourceSize.height: Math.ceil(height * Screen.devicePixelRatio)
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                cache: false
                Accessible.name: review.showsCard ? qsTr("Candidate card") : qsTr("Candidate artwork")
            }
            MouseArea {
                anchors.fill: candidate
                enabled: review.canEnlarge
                cursorShape: Qt.PointingHandCursor
                onDoubleClicked: root.artworkPreviewRequested(review.reply, enlarge)
            }
            Label {
                anchors.centerIn: parent
                visible: candidate.status === Image.Error || candidate.status === Image.Null
                text: qsTr("Preview unavailable")
                color: Theme.muted
                font.pixelSize: Theme.fontSection
            }
            Rectangle {
                anchors.top: parent.top
                anchors.right: parent.right
                anchors.margins: Theme.spaceXs
                width: enlarge.width
                height: enlarge.height
                visible: review.canEnlarge
                radius: Theme.compactControlRadius
                color: Theme.panelRaised
                border.color: Theme.border

                ShapeIconButton {
                    id: enlarge
                    objectName: "deckCodexChatArtworkEnlarge"
                    enabled: review.canEnlarge
                    buttonSize: Theme.compactControlHeight
                    iconSize: 16
                    source: "../../icons/zoom-in.svg"
                    toolTipText: qsTr("Enlarge artwork")
                    onClicked: root.artworkPreviewRequested(review.reply, enlarge)
                }
            }
        }
        RowLayout {
            width: parent.width
            spacing: Theme.spaceXs
            visible: detail.text.length > 0
            BusyIndicator {
                Layout.preferredWidth: 14
                Layout.preferredHeight: 14
                padding: 0
                palette.dark: Theme.muted
                running: review.generating && root.visible && review.visible
                visible: running
                Accessible.ignored: true
            }
            Label {
                id: detail
                objectName: "deckCodexChatArtworkStatus"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: review.error || review.status || (review.generating ? qsTr("Generating artwork…") : "")
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSection
                color: review.error.length ? Theme.danger : Theme.muted
            }
        }
        RowLayout {
            width: parent.width
            spacing: Theme.spaceXs
            visible: review.ready || review.generating

            ShapeButton {
                objectName: "deckCodexChatArtworkApply"
                text: qsTr("Use artwork")
                compact: true
                primary: true
                visible: review.ready
                enabled: review.ready && root.actions.artworkCanApply && candidate.status === Image.Ready
                onClicked: {
                    root.actions.applyArtwork(review.reply)
                    prompt.forceActiveFocus(Qt.OtherFocusReason)
                }
            }
            ShapeButton {
                objectName: "deckCodexChatArtworkDiscard"
                text: root.actions.artworkInBatch ? qsTr("Skip") : qsTr("Keep current")
                compact: true
                quiet: true
                visible: review.ready
                onClicked: {
                    root.actions.discardArtwork(review.reply)
                    prompt.forceActiveFocus(Qt.OtherFocusReason)
                }
            }
            ShapeButton {
                objectName: "deckCodexChatArtworkCancel"
                text: review.ready ? qsTr("Stop") : qsTr("Cancel")
                compact: true
                quiet: true
                visible: review.generating || (review.ready && root.actions.artworkInBatch)
                onClicked: root.actions.cancelArtwork(review.reply)
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.spaceMd
        anchors.topMargin: Theme.spaceSm
        spacing: Theme.spaceXs
        visible: root.open

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceXs

            Label {
                id: chatStatus
                objectName: "deckCodexChatStatus"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.leftMargin: Theme.spaceXs
                readonly property string issue: root.notice || root.attachmentError
                    || (root.chat.error.length && (!root.latestReply || root.latestReply.text !== root.chat.error)
                        ? root.chat.error : "") || root.actions.conversationError
                text: {
                    if (issue.length) return issue
                    if (root.chat.loadingModels) return ""
                    if (root.chat.sessionState === "continued") return qsTr("Conversation continued")
                    if (root.chat.sessionState === "restored" || root.actions.restoredConversation)
                        return qsTr("Conversation restored")
                    return root.chat.model.length ? qsTr("Ready") : ""
                }
                color: issue.length ? Theme.danger : Theme.muted
                font.pixelSize: Theme.fontSection
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                maximumLineCount: 3
                elide: Text.ElideRight
                HoverHandler { id: statusHover }
                ToolTip.visible: statusHover.hovered && truncated
                ToolTip.text: text
                ToolTip.delay: 450
            }
            ShapeIconButton {
                objectName: "deckCodexChatNewConversation"
                buttonSize: Theme.compactControlHeight
                iconSize: 17
                source: "../../icons/edit.svg"
                toolTipText: qsTr("New conversation")
                enabled: root.actions.messages.length > 0 || root.chat.busy || root.actions.working
                onClicked: {
                    root.actions.clear()
                    prompt.forceActiveFocus(Qt.OtherFocusReason)
                }
            }
            ShapeIconButton {
                id: moreButton
                objectName: "deckCodexChatMore"
                buttonSize: Theme.compactControlHeight
                iconSize: 15
                source: "../../icons/more.svg"
                toolTipText: qsTr("Chat options")
                onClicked: options.popup(moreButton, moreButton.width - options.width, moreButton.height)
            }
        }

        Item {
            Layout.fillHeight: true
            Layout.fillWidth: true
            Layout.minimumHeight: 60

            ListView {
                id: conversation
                objectName: "deckCodexChatMessages"
                anchors.fill: parent
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                spacing: Theme.spaceSm
                model: historyRows
                activeFocusOnTab: count > 0 || activeFocus
                keyNavigationEnabled: false
                Accessible.name: qsTr("Conversation history")
                property bool followingLatest: true
                property bool scrollingByInput: false

                function rememberPosition() {
                    const last = itemAtIndex(count - 1)
                    followingLatest = !count || !!last && last.y + last.height <= contentY + height + Theme.spaceXs
                }
                function beginUserScroll() {
                    scrollingByInput = true
                    followingLatest = false
                }
                function finishUserScroll() {
                    if (!scrollingByInput || moving || historyScroll.pressed) return
                    scrollingByInput = false
                    rememberPosition()
                    if (followingLatest) Qt.callLater(scrollToLatest)
                }
                function scrollToLatest() {
                    if (!visible || !followingLatest || scrollingByInput || !count) return
                    forceLayout()
                    positionViewAtIndex(count - 1, ListView.End)
                }
                onContentHeightChanged: Qt.callLater(scrollToLatest)
                onHeightChanged: Qt.callLater(scrollToLatest)
                onVisibleChanged: {
                    if (visible) Qt.callLater(scrollToLatest)
                    else scrollingByInput = false
                }
                onDragStarted: beginUserScroll()
                onDragEnded: Qt.callLater(finishUserScroll)
                onMovementEnded: Qt.callLater(finishUserScroll)

                Keys.onPressed: event => {
                    const page = Math.max(24, height - 24)
                    let change = 0
                    switch (event.key) {
                    case Qt.Key_Up: change = -24; break
                    case Qt.Key_Down: change = 24; break
                    case Qt.Key_PageUp: change = -page; break
                    case Qt.Key_PageDown: change = page; break
                    case Qt.Key_Home:
                    case Qt.Key_End: break
                    default: return
                    }
                    cancelFlick()
                    scrollingByInput = false
                    if (event.key === Qt.Key_End) {
                        followingLatest = true
                        scrollToLatest()
                    } else {
                        if (change)
                            contentY = Math.max(originY, Math.min(contentY + change, originY + contentHeight - height))
                        else positionViewAtBeginning()
                        rememberPosition()
                    }
                    event.accepted = true
                }
                WheelHandler {
                    target: null
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    blocking: false
                    onWheel: event => {
                        if (!event.angleDelta.y && !event.pixelDelta.y) return
                        conversation.beginUserScroll()
                        Qt.callLater(conversation.finishUserScroll)
                    }
                }
                ScrollBar.vertical: ScrollBar {
                    id: historyScroll
                    width: Theme.spaceSm
                    policy: ScrollBar.AsNeeded
                    onPressedChanged: {
                        if (pressed) conversation.beginUserScroll()
                        else Qt.callLater(conversation.finishUserScroll)
                    }
                }
                delegate: Rectangle {
                    id: message
                    required property int messageIndex
                    readonly property var entry: root.messagesByIndex[messageIndex]
                    readonly property bool user: entry?.role === "user"
                    readonly property bool failed: entry?.role === "error"
                    readonly property string author: user ? qsTr("You") : failed ? qsTr("Chat error") : "Codex"
                    x: user ? Theme.spaceMd : 0
                    width: Math.max(0, conversation.width - Theme.spaceMd - historyScroll.width - Theme.spaceXs)
                    height: messageBody.implicitHeight + 2 * Theme.spaceSm
                    radius: Theme.panelRadius
                    color: user ? Theme.surfaceSubtle : failed ? Theme.dangerSoft : Theme.panelRaised
                    border.color: user || failed ? "transparent" : Theme.border
                    onHeightChanged: Qt.callLater(conversation.scrollToLatest)

                    Column {
                        id: messageBody
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: Theme.spaceSm
                        spacing: Theme.spaceXs
                        Label {
                            width: parent.width
                            text: message.author
                            color: message.failed ? Theme.danger : Theme.textSoft
                            font.pixelSize: Theme.fontSection
                            font.weight: Font.DemiBold
                        }
                        Label {
                            id: sentScope
                            objectName: "deckCodexChatSentScope"
                            width: parent.width
                            visible: text.length > 0
                            text: message.user ? root.scopeCaption(message.entry) : ""
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                            color: Theme.muted
                            font.pixelSize: Theme.fontSection
                            HoverHandler { id: scopeHover }
                            ToolTip.visible: scopeHover.hovered && truncated
                            ToolTip.text: text
                            ToolTip.delay: 450
                        }
                        TextEdit {
                            width: parent.width
                            Accessible.name: message.author
                            Accessible.description: sentScope.text
                            readOnly: true
                            selectByMouse: true
                            textFormat: TextEdit.PlainText
                            wrapMode: TextEdit.Wrap
                            text: message.entry?.text || ""
                            color: message.failed ? Theme.danger : Theme.text
                            selectionColor: Theme.accentSoft
                            selectedTextColor: Theme.text
                            font.pixelSize: Theme.fontBody
                        }
                        Flow {
                            width: parent.width
                            spacing: Theme.spaceXs
                            visible: attachmentPreviews.count > 0
                            Repeater {
                                id: attachmentPreviews
                                model: message.user
                                    ? (message.entry?.attachments || []).filter(file => String(root.attachmentImage(file)).length > 0)
                                    : []
                                AttachmentPreviewButton {
                                    required property var modelData
                                    width: 32; height: 32
                                    imageSource: root.attachmentImage(modelData)
                                    imageName: root.displayFileName(modelData)
                                }
                            }
                        }
                        PrintPreviewButton {
                            objectName: "deckCodexChatHistoryPrintPreview"
                            reply: message.entry
                        }
                        Loader {
                            width: parent.width
                            active: !!message.entry?.artwork && message.entry.requestId === root.actions.artworkRequestId
                            visible: active
                            sourceComponent: ArtworkReview { reply: message.entry }
                        }
                        Column {
                            readonly property var candidate: root.actions.frameFor(message.entry)
                            width: parent.width
                            visible: !!candidate
                            spacing: Theme.spaceXs
                            Image {
                                objectName: "deckCodexChatFramePreview"
                                width: parent.width
                                height: parent.visible ? Math.min(260, Math.round(width * 1.05)) : 0
                                source: parent.candidate?.image || ""
                                sourceSize: Qt.size(420, 560)
                                fillMode: Image.PreserveAspectFit
                                asynchronous: true
                                Accessible.name: qsTr("Proposed shared frame")
                            }
                            Flow {
                                width: parent.width
                                spacing: Theme.spaceXs
                                ShapeButton {
                                    objectName: "deckCodexChatApplyFrame"
                                    compact: true
                                    text: qsTr("Apply to all cards")
                                    enabled: root.actions.frameCanApply(message.entry)
                                    onClicked: root.actions.applyFrame(message.entry)
                                }
                                ShapeButton {
                                    objectName: "deckCodexChatDiscardFrame"
                                    compact: true
                                    text: qsTr("Keep original")
                                    onClicked: root.actions.discardFrame(message.entry)
                                }
                            }
                        }
                        Flow {
                            width: parent.width
                            visible: !!root.actions.draftFor(message.entry)
                            spacing: Theme.spaceXs
                            ShapeButton {
                                objectName: "deckCodexChatApplyDraft"
                                compact: true
                                text: qsTr("Apply edits")
                                enabled: root.actions.draftCanApply(message.entry)
                                onClicked: root.actions.applyDraftEdit(message.entry)
                            }
                            ShapeButton {
                                objectName: "deckCodexChatDiscardDraft"
                                compact: true
                                text: qsTr("Keep original")
                                onClicked: root.actions.discardDraftEdit(message.entry)
                            }
                        }
                        CodexTurnUsage {
                            width: parent.width
                            usage: message.entry?.usage
                        }
                    }
                }
            }
            Column {
                anchors.centerIn: parent
                width: Math.min(222, Math.max(0, parent.width - 2 * Theme.spaceSm))
                visible: !conversation.count
                spacing: Theme.spaceSm
                ShapeIcon {
                    anchors.horizontalCenter: parent.horizontalCenter
                    source: "../../icons/chat.svg"
                    size: 20
                    color: Theme.muted
                }
                Label {
                    width: parent.width
                    text: qsTr("Edit cards, create artwork or check a print sheet")
                    color: Theme.textSoft
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                }
                Label {
                    width: parent.width
                    text: qsTr("Codex uses the selected cards and attachments. Draft edits can be undone.")
                    color: Theme.muted
                    font.pixelSize: Theme.fontSection
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                }
            }
        }

        Rectangle {
            id: composer
            objectName: "deckCodexChatComposer"
            Layout.fillWidth: true
            implicitHeight: 17 + fields.implicitHeight
            color: Theme.panelRaised
            border.color: attachmentDrop.containsDrag ? Theme.chatFocus
                : prompt.activeFocus ? Qt.tint(Theme.border, Qt.rgba(Theme.chatFocus.r, Theme.chatFocus.g, Theme.chatFocus.b, 0.35))
                : Theme.border
            radius: 23

            RectangularShadow {
                anchors.fill: parent
                z: -1
                radius: composer.radius
                blur: 14
                offset: Qt.vector2d(0, 3)
                color: Theme.shadowSoft
            }

            ColumnLayout {
                id: fields
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                anchors.topMargin: 9
                anchors.bottomMargin: 8
                spacing: 2
                ShapeButton {
                    objectName: "deckCodexChatReviewPendingArtwork"
                    visible: root.actions.artworkReady
                    text: qsTr("Review pending artwork")
                    iconSource: "../../icons/image.svg"
                    quiet: true; compact: true
                    onClicked: {
                        const index = root.actions.messages.findIndex(message => root.actions.ownsArtwork(message))
                        if (index < 0) return
                        conversation.forceActiveFocus(Qt.ShortcutFocusReason)
                        conversation.positionViewAtIndex(index, ListView.End)
                    }
                }
                Flow {
                    id: attachmentList
                    visible: root.attachments.length > 0
                    Layout.fillWidth: true
                    spacing: Theme.spaceXs
                    readonly property real maximumChipWidth: root.attachments.length > 1
                        ? Math.floor((width - spacing) / 2) : width
                    Repeater {
                        model: root.attachments
                        Rectangle {
                            id: attachment
                            required property int index
                            required property var modelData
                            height: 24
                            width: Math.max(0, Math.min(attachmentList.maximumChipWidth,
                                attachmentName.implicitWidth + remove.width + 2 * Theme.spaceSm
                                    + (attachmentPreview.visible ? attachmentPreview.implicitWidth + Theme.spaceXs : 0)))
                            radius: Theme.compactControlRadius
                            border.color: Theme.border
                            color: Theme.controlQuiet
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: Theme.spaceSm
                                spacing: Theme.spaceXs
                                AttachmentPreviewButton {
                                    id: attachmentPreview
                                    imageSource: root.attachmentImage(attachment.modelData)
                                    imageName: root.displayFileName(attachment.modelData)
                                    visible: imageSource.toString().length > 0
                                }
                                Label {
                                    id: attachmentName
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: root.displayFileName(attachment.modelData)
                                    textFormat: Text.PlainText
                                    elide: Text.ElideMiddle
                                    font.pixelSize: Theme.fontSection
                                    color: Theme.textSoft
                                    HoverHandler { id: attachmentHover }
                                    ToolTip.visible: attachmentHover.hovered && truncated
                                    ToolTip.text: text
                                    ToolTip.delay: 450
                                }
                                ShapeIconButton {
                                    id: remove
                                    objectName: "deckCodexChatRemoveAttachment"
                                    buttonSize: 24
                                    iconSize: 12
                                    source: "../../icons/close.svg"
                                    toolTipText: qsTr("Remove %1").arg(attachmentName.text)
                                    onClicked: root.removeAttachment(attachment.index)
                                }
                            }
                        }
                    }
                }
                ShapeComboBox {
                    id: scopePicker
                    objectName: "deckCodexChatScope"
                    Layout.alignment: Qt.AlignLeft
                    Layout.leftMargin: 4
                    Layout.maximumWidth: Math.max(0, fields.width - 8)
                    implicitWidth: Math.ceil(scopeMetrics.advanceWidth + leftPadding + rightPadding)
                    implicitHeight: 24
                    leftPadding: 7
                    rightPadding: 23
                    font.pixelSize: 12
                    model: root.scopes
                    textRole: "label"
                    valueRole: "value"
                    selectedIndex: root.scopes.findIndex(option => option.value === root.scope)
                    Accessible.name: qsTr("Card scope")
                    Accessible.description: displayText
                    ToolTip.visible: (hovered || visualFocus) && scopeMetrics.advanceWidth > availableWidth
                    ToolTip.text: displayText
                    ToolTip.delay: 500
                    minimumPopupWidth: Math.min(fields.width - 4, 205)
                    popup.y: -popup.height - 4
                    popup.margins: Theme.spaceSm
                    TextMetrics {
                        id: scopeMetrics
                        font: scopePicker.font
                        text: scopePicker.displayText
                    }
                    contentItem: Text {
                        text: scopePicker.displayText
                        textFormat: Text.PlainText
                        font: scopePicker.font
                        color: root.scope === "current" ? Theme.muted : Theme.chatText
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                    }
                    indicator: ShapeIcon {
                        x: scopePicker.width - width - 6
                        y: (scopePicker.height - height) / 2
                        source: "../../icons/chevron-down.svg"
                        size: 11
                        color: root.scope === "current" ? Theme.muted : Theme.chatText
                    }
                    background: Rectangle {
                        radius: 7
                        color: scopePicker.hovered || scopePicker.down ? Theme.buttonGhostHover
                            : root.scope === "current" ? Theme.controlQuiet : Theme.chatSelection
                        border.width: scopePicker.visualFocus ? 1 : 0
                        border.color: Theme.chatFocus
                    }
                    onActivated: { root.scope = currentValue; root.notice = "" }
                }
                ScrollView {
                    id: promptScroll
                    Layout.fillWidth: true
                    implicitHeight: root.promptHeight
                    clip: true
                    contentWidth: availableWidth
                    contentHeight: root.promptContentHeight
                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                    ShapeTextArea {
                        id: prompt
                        objectName: "deckCodexChatPrompt"
                        width: promptScroll.availableWidth
                        height: root.promptContentHeight
                        Accessible.name: qsTr("Message to Codex")
                        Accessible.description: root.sendHint
                        placeholderText: root.hasCardText ? qsTr("Describe an edit…")
                            : qsTr("Paste text to turn it into cards…")
                        textFormat: TextEdit.PlainText
                        leftPadding: 4
                        rightPadding: 4
                        topPadding: 6
                        bottomPadding: 8
                        background: null
                        Keys.onPressed: event => {
                            if (prompt.inputMethodComposing) return
                            if (!event.isAutoRepeat && event.matches(StandardKey.Paste) && root.pasteImage(false)) {
                                event.accepted = true
                                return
                            }
                            if (event.key !== Qt.Key_Return && event.key !== Qt.Key_Enter) return
                            const modifiers = event.modifiers & ~Qt.KeypadModifier
                            // On macOS Qt maps Command to ControlModifier and the physical Control key to MetaModifier.
                            const modifiedSend = modifiers === Qt.ControlModifier
                                || (Qt.platform.os === "osx" && modifiers === Qt.MetaModifier)
                            if (!modifiedSend && !(modifiers === Qt.NoModifier && root.returnSends)) return
                            event.accepted = true
                            if (!event.isAutoRepeat) root.submit()
                        }
                        Keys.onEscapePressed: event => {
                            if (prompt.inputMethodComposing) {
                                event.accepted = false
                                return
                            }
                            event.accepted = true
                            root.hide()
                            root.focusReturned()
                        }
                        onTextChanged: if (root.notice.length) root.notice = ""
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 4
                    Layout.bottomMargin: 2
                    spacing: 5
                    visible: root.workStatus.length > 0 && !chatStatus.issue.length
                    BusyIndicator {
                        objectName: "deckCodexChatTurnBusy"
                        Layout.preferredWidth: 13
                        Layout.preferredHeight: 13
                        padding: 0
                        palette.dark: Theme.muted
                        running: visible && root.open
                        Accessible.ignored: true
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: root.workStatus
                        color: Theme.muted
                        font.pixelSize: 12
                        wrapMode: Text.Wrap
                    }
                    Label {
                        visible: root.chat.busy
                        text: Math.floor(turnClock.seconds / 60) + ":" + String(turnClock.seconds % 60).padStart(2, "0")
                        color: Theme.muted
                        font.pixelSize: 11
                    }
                }
                RowLayout {
                    id: composerControls
                    Layout.fillWidth: true
                    Layout.preferredHeight: 38
                    spacing: 3
                    ShapeIconButton {
                        id: attachmentButton
                        objectName: "deckCodexChatAttach"
                        source: "../../icons/add.svg"
                        iconSize: 20
                        buttonSize: Theme.compactControlHeight
                        toolTipText: qsTr("Attach images or text")
                        enabled: root.attachments.length < 4
                        onClicked: {
                            modelPicker.closePopup()
                            quotaPicker.closePopup()
                            attachmentOptions.popup(attachmentButton, 0,
                                -attachmentOptions.implicitHeight - Theme.spaceXs)
                        }
                    }
                    Item { Layout.fillWidth: true; Layout.minimumWidth: 0 }
                    CodexQuotaPicker {
                        id: quotaPicker
                        chat: root.chat
                        popupRightOffset: modelPicker.width + sendButton.width + 2 * composerControls.spacing
                        popupMaximumWidth: composerControls.width
                        popupMaximumHeight: Math.min(320, root.height - composer.height + composerControls.y - 8)
                    }
                    CodexModelPicker {
                        id: modelPicker
                        Layout.minimumWidth: 76
                        Layout.maximumWidth: 190
                        chat: root.chat
                        showHiddenModels: root.showHiddenModels
                        popupRightOffset: sendButton.width + composerControls.spacing
                        popupMaximumWidth: composerControls.width
                        enabled: !root.chat.busy && !root.actions.working
                    }
                    ShapeIconButton {
                        id: sendButton
                        objectName: "deckCodexChatSend"
                        readonly property bool mayStop: root.chat.busy || !!root.actions.pendingCheck
                        buttonSize: 34
                        iconSize: mayStop ? 20 : 19
                        primary: true
                        source: mayStop ? "../../icons/stop.svg" : "../../icons/arrow-up.svg"
                        toolTipText: mayStop ? qsTr("Stop response") : qsTr("Send message")
                        enabled: mayStop || root.maySend
                        background: Rectangle {
                            radius: width / 2
                            color: !sendButton.enabled ? Theme.chatSendIdle
                                : sendButton.down ? Qt.darker(Theme.chatAccent, 1.12)
                                : sendButton.hovered ? Qt.lighter(Theme.chatAccent, 1.08) : Theme.chatAccent
                            Rectangle {
                                anchors.fill: parent
                                anchors.margins: -2
                                visible: sendButton.visualFocus
                                radius: width / 2
                                color: "transparent"
                                border.color: Theme.chatFocus
                            }
                        }
                        contentItem: ShapeIcon {
                            objectName: "buttonIcon"
                            source: sendButton.source
                            size: sendButton.iconSize
                            color: sendButton.enabled ? "#ffffff" : Theme.chatSendIdleText
                        }
                        onClicked: {
                            if (mayStop) root.actions.stop()
                            else root.submit()
                        }
                    }
                }
            }
            DropArea {
                id: attachmentDrop
                anchors.fill: parent
                enabled: root.open && root.attachments.length < 4
                onEntered: drag => { drag.accepted = drag.hasUrls }
                onDropped: drop => {
                    if (!drop.hasUrls || !(drop.supportedActions & Qt.CopyAction)) return
                    root.addAttachments(drop.urls)
                    drop.accept(Qt.CopyAction)
                    prompt.forceActiveFocus(Qt.OtherFocusReason)
                }
            }
        }
        Label {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spaceXs
            text: root.sendHint
            color: Theme.muted
            font.pixelSize: Theme.fontMeta
            wrapMode: Text.Wrap
            Accessible.ignored: true
        }
    }
    ShapeMenu {
        id: options
        popupType: Popup.Item
        ShapeMenuItem {
            objectName: "deckCodexChatCreateProject"
            icon.source: "../../icons/sparkle.svg"
            text: qsTr("Create with chat…")
            enabled: !root.chat.busy && !root.actions.working && !root.actions.artworkBusy
            onTriggered: root.newProjectRequested()
        }
        ShapeMenuItem {
            objectName: "deckCodexChatOpenProject"
            icon.source: "../../icons/folder.svg"
            text: qsTr("Open project in chat…")
            enabled: !root.chat.busy && !root.actions.working && !root.actions.artworkBusy
            onTriggered: root.openProjectRequested()
        }
        ShapeMenuSeparator {}
        ShapeMenuItem {
            objectName: "deckCodexChatRetry"
            text: qsTr("Reuse last message")
            enabled: root.mayRetry
            onTriggered: root.reuseLastMessage()
        }
        ShapeMenuSeparator {}
        ShapeMenuItem {
            objectName: "deckCodexChatRefreshModels"
            text: qsTr("Refresh models")
            enabled: !root.chat.busy && !root.chat.loadingModels && !root.actions.working
            onTriggered: root.chat.refreshModels()
        }
        ShapeMenuItem {
            objectName: "deckCodexChatShowHiddenModels"
            text: qsTr("Show hidden models")
            checkable: true
            checked: root.showHiddenModels
            enabled: modelPicker.hiddenModelsAvailable
            onTriggered: root.showHiddenModels = checked
        }
        ShapeMenuItem {
            objectName: "deckCodexChatSettings"
            icon.source: "../../icons/settings.svg"
            text: qsTr("CLI settings…")
            onTriggered: root.settingsRequested()
        }
    }
    ShapeMenu {
        id: attachmentOptions
        objectName: "deckCodexChatAttachmentMenu"
        popupType: Popup.Item
        ShapeMenuItem {
            objectName: "deckCodexChatAttachFile"
            text: qsTr("Choose images or text…")
            icon.source: "../../icons/paperclip.svg"
            enabled: root.attachments.length < 4
            onTriggered: { attachmentDialog.draftIdentity = root.identity; attachmentDialog.open() }
        }
        ShapeMenuItem {
            text: qsTr("Paste image")
            icon.source: "../../icons/image.svg"
            enabled: root.attachments.length < 4
            onTriggered: {
                root.pasteImage(true)
                prompt.forceActiveFocus(Qt.OtherFocusReason)
            }
        }
        ShapeMenuItem {
            objectName: "deckCodexChatAttachFace"
            text: qsTr("Attach current card face")
            icon.source: "../../icons/layout.svg"
            enabled: root.currentCardId.length > 0 && root.attachments.length < 4
                && !root.attachments.some(root.isCardFace)
                && (!root.selectedModel || root.selectedModel.acceptsImages !== false)
            onTriggered: root.attachCurrentFace()
        }
    }
    FileDialog {
        id: attachmentDialog
        objectName: "deckCodexChatAttachmentDialog"
        property string draftIdentity: ""
        title: qsTr("Attach images or text")
        fileMode: FileDialog.OpenFiles
        nameFilters: [qsTr("Images and text (*.png *.jpg *.jpeg *.txt *.md *.markdown *.csv *.tsv *.json)")]
        onAccepted: if (root.open && root.identity === draftIdentity) {
            root.addAttachments(selectedFiles)
            prompt.forceActiveFocus(Qt.OtherFocusReason)
        }
    }
}
