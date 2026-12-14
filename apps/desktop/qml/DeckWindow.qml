pragma ComponentBehavior: Bound
import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtQuick.Window
import Shape.Desktop

ApplicationWindow {
    id: window
    objectName: "deckWindow"
    required property DesktopBackend backend
    required property CardKitController cardKit
    required property CardLayoutPresetStore layoutPresets
    required property CardPrintController cardPrint
    required property CardPreviewController cardPreviews
    required property CodexArtworkController codexArtwork
    required property CodexChatController codexChat
    required property MaterialEditController materialEdit
    required property UiPreferences preferences
    required property DeckDocumentController documents
    required property DeckExchangeController exchange
    required property ExternalImageTaskController imageTask
    required property CardDraftAssistant assistant
    required property url settingsLocation
    property string initialProject: ""
    property string initialKit: ""
    property bool smokeMode: false
    property bool closeAfterAssistant: false
    property string templateExportStatus: ""
    property string projectOpenNotice: ""
    property string openingImageRequest: ""
    readonly property bool projectWorkActive: documents.importingTemplate || cards.versionSaving
        || cardKit.reviewing || cardPrint.running || assistant.busy || codexArtwork.busy || materialEdit.running
    readonly property string projectOpenError: [projectOpenNotice || documents.error,
        documents.failedProjectPath].filter(value => value.length).join("\n")
    width: 1280; height: 840
    minimumWidth: 980; minimumHeight: 680
    visible: true
    title: Qt.platform.os === "osx" ? "" : backend.projectOpen ? backend.projectName + " — Deck" : "Deck"
    flags: Qt.Window | Qt.ExpandedClientAreaHint | Qt.NoTitleBarBackgroundHint
    color: Theme.window
    palette.window: Theme.window; palette.windowText: Theme.text; palette.text: Theme.text
    palette.button: Theme.buttonSurface; palette.buttonText: Theme.text
    palette.base: Theme.control; palette.highlight: Theme.accent; palette.highlightedText: Theme.accentText

    Settings {
        id: chatSettings
        location: window.settingsLocation
        category: "ui"
        property bool chatReturnSends: true
    }

    function openDocument(path, kit) {
        if (!cards.flush()) return false
        if (!documents.openLocalProject(path)) return false
        cards.openWorkspace(kit || "")
        if (exchange.active && !exchange.needsImport) exchange.bindCurrent(cardKit.draft.artifact_id || "")
        return true
    }
    function showProjects() {
        if (!exchange.active && !documents.openingProject) projectsDialog.open()
    }
    function showCodexSettings() {
        settingsDialog.open()
        Qt.callLater(settingsDialog.showCodexSection)
    }
    function selectCodexExecutable(file) {
        if (codexArtwork.setExecutable(file) && cards.chatOpen) codexChat.refreshModels()
    }
    function prepareProjectSwitch() {
        if (!exchange.active && !projectWorkActive && !newProjectDialog.visible
            && !settingsDialog.visible && cards.flush()) return true
        projectOpenNotice = qsTr("Finish the current operation before opening another project.")
        return false
    }
    function requestDocument(path, imageRequest) {
        if (documents.openingProject) return
        projectOpenNotice = ""
        documents.clearError()
        if (!prepareProjectSwitch()) return
        openingImageRequest = imageRequest || ""
        if (!documents.checkOpenProject(path, imageRequest ? imageTask.target.project_id : ""))
            openingImageRequest = ""
    }
    function finishDocumentOpen() {
        const task = openingImageRequest
        openingImageRequest = ""
        if ((task && (!imageTask.canOpenTarget || imageTask.requestId !== task)) || !prepareProjectSwitch()) {
            documents.cancelOpenProject()
            return
        }
        if (!documents.finishOpenProject()) return
        if (task) showImageTarget(task)
        else cards.openWorkspace("")
        projectsDialog.close()
    }
    function showImageTarget(task) {
        if (imageTask.requestId !== task || !imageTask.canOpenTarget || !imageTask.targetProjectCurrent) return
        const target = imageTask.target
        if (cards.sessionProject !== backend.projectId || cards.sessionPath !== backend.bundlePath
            || cardKit.draft.artifact_id !== target.kit_id)
            cards.openWorkspace(target.kit_id)
        if (cardKit.draft.artifact_id !== target.kit_id || !cards.cards.some(card => card.id === target.card_id)) {
            projectOpenNotice = qsTr("The original card is unavailable.")
            return
        }
        cards.clearCardFilter()
        cards.selectedCardId = target.card_id
        cards.openArtworkGeneration()
    }
    function openImageTarget() {
        if (!imageTask.canOpenTarget || documents.openingProject) return
        const task = imageTask.requestId
        if (!imageTask.targetProjectCurrent) {
            requestDocument(documents.localProjectUrl(imageTask.projectPath), task)
            return
        }
        projectOpenNotice = ""
        if (prepareProjectSwitch()) showImageTarget(task)
    }
    function startProject(mode) {
        if (exchange.active || documents.openingProject || !cards.flush()) return
        newProjectDialog.startMode = mode
        newName.text = ""
        newProjectDialog.open()
    }
    component RecentProjectRow: Item {
        id: row
        required property string path
        signal openRequested()
        readonly property string cleanPath: path.replace(/[/\\]+$/, "")
        readonly property int separator: Math.max(cleanPath.lastIndexOf("/"), cleanPath.lastIndexOf("\\"))
        readonly property string projectName: cleanPath.slice(separator + 1).replace(/\.deck$/i, "")
        readonly property string location: separator < 0 ? "" : cleanPath.slice(0, Math.max(1, separator))
        implicitHeight: 50
        Rectangle {
            anchors.fill: parent
            radius: Theme.controlRadius
            border.color: openRecent.visualFocus ? Theme.focusRing : Theme.border
            color: openRecent.hovered || openRecent.visualFocus ? Theme.surfaceSelected : Theme.panelRaised
        }
        RowLayout {
            anchors.fill: parent; anchors.rightMargin: Theme.spaceSm
            spacing: Theme.spaceXs
            ItemDelegate {
                id: openRecent
                objectName: "deckRecentProjectOpen"
                Layout.fillWidth: true; Layout.fillHeight: true
                padding: 10; hoverEnabled: true; focusPolicy: Qt.StrongFocus
                enabled: !window.documents.openingProject
                Accessible.name: row.projectName
                Accessible.description: row.path
                ToolTip.visible: (hovered || visualFocus) && locationLabel.truncated
                ToolTip.delay: 500
                ToolTip.text: row.path
                background: Item {}
                contentItem: RowLayout {
                    spacing: 12
                    ShapeIcon { Layout.alignment: Qt.AlignVCenter; source: "qrc:/qt/qml/Shape/Desktop/icons/layout.svg"; size: 18 }
                    ColumnLayout {
                        Layout.fillWidth: true; Layout.minimumWidth: 0; spacing: 2
                        Label { Layout.fillWidth: true; text: row.projectName; textFormat: Text.PlainText; font.pixelSize: Theme.fontBody; font.weight: Font.DemiBold; color: Theme.text; elide: Text.ElideRight }
                        Label { id: locationLabel; Layout.fillWidth: true; visible: text.length > 0; text: row.location; textFormat: Text.PlainText; font.pixelSize: Theme.fontSection; color: Theme.muted; elide: Text.ElideLeft }
                    }
                    ShapeIcon { Layout.alignment: Qt.AlignVCenter; source: "qrc:/qt/qml/Shape/Desktop/icons/open.svg"; size: 15; color: Theme.muted }
                }
                onClicked: row.openRequested()
            }
            ShapeIconButton {
                objectName: "deckRemoveRecentProject"
                buttonSize: Theme.compactControlHeight; iconSize: 14
                source: "qrc:/qt/qml/Shape/Desktop/icons/close.svg"
                toolTipText: qsTr("Remove from recent projects")
                Accessible.description: row.projectName
                enabled: !window.documents.openingProject
                onClicked: window.documents.removeRecentProject(row.path)
            }
        }
    }
    component ProjectOpenProgress: RowLayout {
        Layout.fillWidth: true
        Label {
            Layout.fillWidth: true
            text: qsTr("Checking project…"); color: Theme.muted
        }
        ShapeButton {
            objectName: "deckCancelProjectOpen"
            text: qsTr("Cancel"); compact: true; quiet: true
            onClicked: window.documents.cancelOpenProject()
        }
    }
    component WelcomeAction: ShapeButton {
        expanded: true; compact: true; alignContentLeft: true; iconSize: 16
        Layout.preferredHeight: 36
    }
    function openTemplateFile() {
        if (!window.exchange.active && !window.documents.importingTemplate && !window.documents.openingProject && cards.flush())
            templateFile.open()
    }
    function openTemplateOutput(dialog) {
        if (!cards.frontTemplate || !cards.flush()) return
        templateExportStatus = ""
        window.documents.clearError()
        dialog.identity = cards.layoutContextIdentity()
        dialog.open()
    }
    Component.onCompleted: {
        Theme.mode = Theme.AppearanceMode.System; Theme.systemDark = preferences.dark
        if (exchange.active && !exchange.needsImport) openDocument(exchange.projectPath, exchange.kitId)
        else if (initialProject.length) openDocument(initialProject, initialKit)
    }
    Connections { target: window.preferences; function onDarkChanged() { Theme.systemDark = window.preferences.dark } }
    Connections { target: window.exchange; function onCompleted() { window.close() } }
    Connections {
        target: window.documents
        function onProjectInspectionReady() { window.finishDocumentOpen() }
        function onTemplateImported(kit) {
            cards.openWorkspace(kit)
            newProjectDialog.close()
        }
    }
    Connections {
        target: window.backend
        function onProjectChanged() { window.templateExportStatus = ""; window.projectOpenNotice = "" }
    }
    onClosing: close => {
        documents.cancelOpenProject()
        if (assistant.running) { closeAfterAssistant = true; assistant.discard(); close.accepted = false; return }
        if (codexArtwork.busy) { codexArtwork.cancel(); close.accepted = false; return }
        if (cardPrint.running || documents.importingTemplate || !cards.flush()) { close.accepted = false; return }
        if (exchange.active && !exchange.cancel()) close.accepted = false
        if (close.accepted) codexChat.reset()
    }
    Connections { target: window.assistant; function onChanged() { if (window.closeAfterAssistant && !window.assistant.busy) window.close() } }
    Shortcut { sequences: [StandardKey.Open]; enabled: !window.exchange.active && !window.documents.openingProject; onActivated: window.showProjects() }
    Shortcut { sequences: [StandardKey.New]; enabled: !window.exchange.active && !cards.versionSaving && !window.documents.openingProject; onActivated: window.startProject("blank") }
    Shortcut {
        id: saveShortcut
        sequences: [StandardKey.Save]
        enabled: cards.canSaveVersion && !window.documents.openingProject
        onActivated: cards.saveVersion()
    }
    Shortcut { sequences: [StandardKey.Print]; enabled: window.backend.projectOpen && !window.cardPrint.running && !cards.versionSaving && !window.cardKit.reviewing && !window.documents.openingProject; onActivated: cards.acceptAndPrint() }
    Shortcut {
        id: codexChatShortcut
        sequence: "Ctrl+K"
        enabled: cards.chatAvailable && !cards.chatPresentationBusy && !cards.chatPromptComposing
            && !window.documents.openingProject
        autoRepeat: false
        onActivated: if (cards.chatPromptFocused) cards.toggleCodexChat(); else cards.focusCodexChat()
    }
    Shortcut { sequence: "Ctrl+,"; onActivated: settingsDialog.open() }
    component TitleBarButton: ShapeIconButton {
        Layout.alignment: Qt.AlignVCenter
        buttonSize: Theme.compactControlHeight
        iconSize: 16
    }
    header: ToolBar {
        id: titleBar
        objectName: "titleToolBar"
        implicitHeight: Theme.toolbarHeight
        topPadding: 0; bottomPadding: 0
        leftPadding: Math.max(SafeArea.margins.left, Qt.platform.os === "osx" && window.visibility !== Window.FullScreen ? 96 : 16)
        rightPadding: Math.max(SafeArea.margins.right, Qt.platform.os === "windows" ? 152 : 16)
        background: Rectangle {
            color: Theme.chrome
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
        }
        contentItem: Item {
            RowLayout {
                anchors.fill: parent
                spacing: 8
                Label {
                    objectName: "deckTitleWordmark"
                    Layout.alignment: Qt.AlignVCenter
                    text: "Deck"; font.pixelSize: Theme.fontHeading; font.weight: Font.DemiBold; color: Theme.text
                    DragHandler {
                        target: null
                        acceptedButtons: Qt.LeftButton
                        onActiveChanged: if (active) window.startSystemMove()
                    }
                }
                Rectangle { implicitWidth: 1; implicitHeight: 16; color: Theme.border; Layout.alignment: Qt.AlignVCenter; Layout.leftMargin: 4; Layout.rightMargin: 4 }
                ToolButton {
                    id: projectButton
                    objectName: "deckProjectMenuButton"
                    readonly property string heading: {
                        if (!window.backend.projectOpen) return qsTr("Projects")
                        const name = window.backend.projectName
                        const setName = cards.composition.name || qsTr("Card set")
                        return name === setName ? name : name + " / " + setName
                    }
                    Layout.fillWidth: true
                    Layout.minimumWidth: 116
                    Layout.preferredWidth: Math.min(320, Math.max(116, Math.ceil(headingText.implicitWidth) + 42))
                    Layout.maximumWidth: Layout.preferredWidth
                    Layout.alignment: Qt.AlignVCenter
                    implicitHeight: Theme.compactControlHeight; leftPadding: 8; rightPadding: 8
                    topPadding: 0; bottomPadding: 0
                    Accessible.name: qsTr("Project menu")
                    Accessible.description: heading
                    contentItem: RowLayout {
                        spacing: 6
                        Label {
                            id: headingText
                            objectName: "deckProjectHeading"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Layout.alignment: Qt.AlignVCenter
                            text: projectButton.heading; textFormat: Text.PlainText; color: Theme.text
                            font.pixelSize: Theme.fontBody; font.weight: Font.Medium
                            elide: Text.ElideRight; maximumLineCount: 1; wrapMode: Text.NoWrap
                        }
                        ShapeIcon { Layout.alignment: Qt.AlignVCenter; source: "qrc:/qt/qml/Shape/Desktop/icons/chevron-down.svg"; size: 14 }
                    }
                    ToolTip.visible: hovered
                    ToolTip.delay: 450
                    ToolTip.text: heading
                    background: Rectangle { radius: 8; color: projectButton.hovered ? Theme.surfaceSubtle : "transparent" }
                    onClicked: projectMenu.popup(projectButton, 0, projectButton.height)
                }
                ShapeButton {
                    objectName: "deckProjectSettingsButton"
                    visible: window.backend.projectOpen
                    enabled: !cards.versionSaving
                    compact: true; quiet: true; selected: cards.projectSettingsOpen
                    Layout.alignment: Qt.AlignVCenter
                    topPadding: 0; bottomPadding: 0
                    iconSource: "qrc:/qt/qml/Shape/Desktop/icons/layout.svg"; iconSize: 16
                    text: qsTr("Project settings")
                    onClicked: cards.openProjectSettings()
                }
                RowLayout {
                    visible: window.backend.projectOpen
                    Layout.alignment: Qt.AlignVCenter
                    spacing: 2
                    TitleBarButton {
                        objectName: "deckUndoDraft"
                        source: "qrc:/qt/qml/Shape/Desktop/icons/undo.svg"
                        toolTipText: qsTr("Undo")
                        enabled: cards.canUndoDraft
                        onClicked: cards.restoreDraft(false)
                    }
                    TitleBarButton {
                        objectName: "deckRedoDraft"
                        source: "qrc:/qt/qml/Shape/Desktop/icons/redo.svg"
                        toolTipText: qsTr("Redo")
                        enabled: cards.canRedoDraft
                        onClicked: cards.restoreDraft(true)
                    }
                }
                Item {
                    Layout.fillWidth: true; Layout.fillHeight: true
                    DragHandler {
                        target: null
                        acceptedButtons: Qt.LeftButton
                        onActiveChanged: if (active) window.startSystemMove()
                    }
                }
                TitleBarButton {
                    id: languageButton
                    objectName: "deckLanguageButton"
                    source: "qrc:/qt/qml/Shape/Desktop/icons/language.svg"
                    toolTipText: qsTr("Language")
                    onClicked: languageMenu.popup(languageButton, 0, languageButton.height)
                }
                TitleBarButton {
                    id: appearanceButton
                    objectName: "deckAppearanceButton"
                    source: window.preferences.dark ? "qrc:/qt/qml/Shape/Desktop/icons/moon.svg" : "qrc:/qt/qml/Shape/Desktop/icons/sun.svg"
                    toolTipText: qsTr("Appearance")
                    onClicked: appearanceMenu.popup(appearanceButton, 0, appearanceButton.height)
                }
                TitleBarButton {
                    objectName: "deckSettingsButton"
                    source: "qrc:/qt/qml/Shape/Desktop/icons/settings.svg"
                    toolTipText: qsTr("Deck preferences")
                    onClicked: settingsDialog.open()
                }
                Rectangle { visible: window.backend.projectOpen; implicitWidth: 1; implicitHeight: 16; color: Theme.border; Layout.alignment: Qt.AlignVCenter; Layout.leftMargin: 4; Layout.rightMargin: 4 }
                Label {
                    objectName: "deckSaveStatus"
                    readonly property bool draftSaveFailed: cards.dirty && (window.cardKit.error.length || cards.templateDraftError.length)
                    visible: window.backend.projectOpen
                    Layout.alignment: Qt.AlignVCenter
                    text: draftSaveFailed ? qsTr("Not saved")
                        : cards.versionSaving ? qsTr("Saving version…")
                        : window.cardKit.reviewing ? qsTr("Checking cards…")
                        : cards.dirty ? qsTr("Saving…")
                        : window.cardKit.currentAccepted ? qsTr("Version saved") : qsTr("Draft saved")
                    color: draftSaveFailed || window.cardKit.error.length ? Theme.danger : Theme.muted; font.pixelSize: Theme.fontSection
                }
                ShapeButton {
                    objectName: "cardKitAccept"
                    visible: window.backend.projectOpen
                    enabled: cards.canSaveVersion && !window.documents.openingProject
                    busy: cards.versionSaving
                    Layout.alignment: Qt.AlignVCenter
                    compact: true; primary: true
                    text: qsTr("Save")
                    ToolTip.visible: hovered || visualFocus
                    ToolTip.text: qsTr("Save this version") + " (" + saveShortcut.nativeText + ")"
                    onClicked: cards.saveVersion()
                }
                TitleBarButton {
                    objectName: "cardKitPrint"
                    visible: window.backend.projectOpen
                    toolTipText: !cards.dirty && window.cardKit.currentAccepted ? qsTr("Print…") : qsTr("Accept & print…")
                    enabled: !window.cardPrint.running && !cards.versionSaving && !window.cardKit.reviewing && !window.documents.openingProject
                    source: "qrc:/qt/qml/Shape/Desktop/icons/print.svg"
                    onClicked: cards.acceptAndPrint()
                }
                TitleBarButton {
                    id: moreButton
                    objectName: "deckMoreMenuButton"
                    source: "qrc:/qt/qml/Shape/Desktop/icons/more.svg"
                    toolTipText: qsTr("More actions")
                    enabled: window.backend.projectOpen
                    onClicked: moreMenu.popup(moreButton, moreButton.width - moreMenu.width, moreButton.height)
                }
            }
        }
    }
    ShapeMenu {
        id: languageMenu; objectName: "deckLanguageMenu"; popupType: Popup.Item
        ShapeMenuItem { text: qsTr("Follow system"); checkable: true; checked: window.preferences.languageMode === "system"; onTriggered: window.preferences.languageMode = "system" }
        ShapeMenuItem { objectName: "deckEnglish"; text: "English"; checkable: true; checked: window.preferences.languageMode === "en"; onTriggered: window.preferences.languageMode = "en" }
        ShapeMenuItem { objectName: "deckChinese"; text: "简体中文"; checkable: true; checked: window.preferences.languageMode === "zh_CN"; onTriggered: window.preferences.languageMode = "zh_CN" }
    }
    ShapeMenu {
        id: appearanceMenu; objectName: "deckAppearanceMenu"; popupType: Popup.Item
        ShapeMenuItem { objectName: "deckAppearanceSystem"; text: qsTr("Follow system"); icon.source: "qrc:/qt/qml/Shape/Desktop/icons/monitor.svg"; icon.color: Theme.text; checkable: true; checked: window.preferences.appearanceMode === 0; onTriggered: window.preferences.appearanceMode = 0 }
        ShapeMenuItem { objectName: "deckAppearanceLight"; text: qsTr("Light"); icon.source: "qrc:/qt/qml/Shape/Desktop/icons/sun.svg"; icon.color: Theme.text; checkable: true; checked: window.preferences.appearanceMode === 1; onTriggered: window.preferences.appearanceMode = 1 }
        ShapeMenuItem { objectName: "deckAppearanceDark"; text: qsTr("Dark"); icon.source: "qrc:/qt/qml/Shape/Desktop/icons/moon.svg"; icon.color: Theme.text; checkable: true; checked: window.preferences.appearanceMode === 2; onTriggered: window.preferences.appearanceMode = 2 }
    }
    ShapeMenu {
        popupType: Popup.Item
        id: projectMenu; objectName: "deckProjectMenu"
        ShapeMenuItem { objectName: "deckNewProject"; icon.source: "qrc:/qt/qml/Shape/Desktop/icons/add.svg"; icon.color: Theme.text; text: qsTr("New project…"); enabled: !window.exchange.active && !window.documents.openingProject; onTriggered: window.startProject("blank") }
        ShapeMenuItem { objectName: "deckOpenProject"; icon.source: "qrc:/qt/qml/Shape/Desktop/icons/open.svg"; icon.color: Theme.text; text: qsTr("Open project…"); enabled: !window.exchange.active && !window.documents.openingProject; onTriggered: window.showProjects() }
        ShapeMenuItem { objectName: "deckImportTemplate"; text: qsTr("Create from template…"); enabled: !window.exchange.active && !window.documents.importingTemplate && !window.documents.openingProject; onTriggered: window.openTemplateFile() }
        ShapeMenuSeparator {}
        ShapeMenuItem { objectName: "cardKitNew"; icon.source: "qrc:/qt/qml/Shape/Desktop/icons/add.svg"; icon.color: Theme.text; text: qsTr("New card set"); enabled: window.backend.projectOpen; onTriggered: cards.newKit() }
        ShapeMenu {
        popupType: Popup.Item
            id: setsMenu; title: qsTr("Switch card set"); enabled: window.backend.projectOpen && cards.savedKits.length > 1
            Instantiator {
                model: cards.savedKits.slice(1)
                delegate: ShapeMenuItem { required property var modelData; text: modelData.name; checkable: true; checked: modelData.id === (window.cardKit.draft.artifact_id || ""); onTriggered: cards.selectKit(modelData.id) }
                onObjectAdded: (index, object) => setsMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => setsMenu.removeItem(object)
            }
        }
        ShapeMenuItem { text: qsTr("Project settings…"); enabled: window.backend.projectOpen; onTriggered: cards.openProjectSettings() }
        ShapeMenuSeparator {}
        ShapeMenuItem { objectName: "deckSettings"; icon.source: "qrc:/qt/qml/Shape/Desktop/icons/settings.svg"; icon.color: Theme.text; text: qsTr("Deck preferences…"); onTriggered: settingsDialog.open() }
    }
    ShapeMenu {
        popupType: Popup.Item
        id: moreMenu; objectName: "deckMoreMenu"
        ShapeMenuItem { objectName: "cardKitExport"; icon.source: "qrc:/qt/qml/Shape/Desktop/icons/export.svg"; icon.color: Theme.text; text: qsTr("Export card files…"); enabled: !cards.dirty && window.cardKit.canExport; onTriggered: cards.exportAcceptedFiles() }
        ShapeMenuItem { objectName: "deckExportTemplate"; text: qsTr("Export template sources…"); visible: !!cards.frontTemplate; onTriggered: window.openTemplateOutput(exportTemplateFile) }
        ShapeMenuSeparator {}
        ShapeMenuItem { objectName: "cardKitReview"; icon.source: "qrc:/qt/qml/Shape/Desktop/icons/search.svg"; icon.color: Theme.text; text: qsTr("Check cards"); enabled: !cards.versionSaving && !window.cardKit.reviewing && !window.documents.openingProject; onTriggered: cards.checkCards() }
        ShapeMenuSeparator {}
        ShapeMenuItem { objectName: "cardKitCopyDraft"; icon.source: "qrc:/qt/qml/Shape/Desktop/icons/duplicate.svg"; icon.color: Theme.text; text: qsTr("Copy complete draft"); onTriggered: window.cardKit.copyDraft(cards.composition) }
        ShapeMenuItem { objectName: "cardKitReloadDraft"; icon.source: "qrc:/qt/qml/Shape/Desktop/icons/back.svg"; icon.color: Theme.text; text: qsTr("Reload saved draft…"); enabled: !cards.versionSaving; onTriggered: cards.requestReloadDraft() }
    }
    ColumnLayout {
        anchors.fill: parent; spacing: 0
        Rectangle {
            visible: window.exchange.active
            Layout.fillWidth: true; implicitHeight: exchangeBar.implicitHeight + 20
            color: Theme.accentSoft
            RowLayout {
                id: exchangeBar
                anchors.fill: parent; anchors.margins: 10; spacing: 12
                Label { Layout.fillWidth: true; text: window.exchange.needsImport ? qsTr("Cards from Shape · Save a local Deck project to continue. The original stays in Shape.") : (!window.cardKit.currentAccepted || cards.dirty ? qsTr("Finish and accept the current cards, then export a PDF or archive to return to Shape.") : qsTr("Editing cards for Shape · Export a PDF or archive, then return the outputs.")); color: Theme.text; wrapMode: Text.WordWrap }
                ShapeButton { objectName: "deckSaveTransferredCards"; visible: window.exchange.needsImport; text: qsTr("Save cards in Deck…"); primary: true; onClicked: { newName.text = qsTr("Cards from Shape"); newProjectDialog.open() } }
                ShapeButton { objectName: "deckReturnOutputs"; visible: !window.exchange.needsImport; text: qsTr("Return outputs"); primary: true; enabled: window.exchange.outputCount > 0 && !cards.dirty && window.cardKit.currentAccepted && window.exchange.outputRevision === window.cardKit.source.revision_id; onClicked: if (cards.flush()) window.exchange.finish(window.cardKit.source) }
                ShapeButton { text: qsTr("Cancel return"); onClicked: window.exchange.cancel() }
            }
        }
        RowLayout {
            Layout.fillWidth: true; Layout.margins: 10
            visible: !projectsDialog.visible && !newProjectDialog.visible && documentError.text.length > 0
            Label {
                id: documentError
                Layout.fillWidth: true
                text: [window.projectOpenError || window.exchange.error, window.documents.templateErrorDetail].filter(value => value.length).join("\n")
                textFormat: Text.PlainText; color: Theme.danger; wrapMode: Text.Wrap
            }
            ShapeIconButton {
                visible: window.projectOpenError.length > 0
                buttonSize: Theme.compactControlHeight; iconSize: 14
                source: "qrc:/qt/qml/Shape/Desktop/icons/close.svg"
                toolTipText: qsTr("Dismiss")
                onClicked: { window.projectOpenNotice = ""; window.documents.clearError() }
            }
        }
        ProjectOpenProgress {
            objectName: "deckProjectOpenPending"
            Layout.margins: 10
            visible: window.documents.openingProject && !projectsDialog.visible
        }
        Label {
            Layout.fillWidth: true; Layout.margins: 10
            visible: text.length > 0
            text: window.templateExportStatus; textFormat: Text.PlainText
            color: Theme.textSoft; wrapMode: Text.WordWrap
        }
        CardKitWorkspace {
            id: cards
            Layout.fillWidth: true; Layout.fillHeight: true
            visible: window.backend.projectOpen
            backend: window.backend; controller: window.cardKit; cardPrint: window.cardPrint
            previews: window.cardPreviews
            codexArtwork: window.codexArtwork
            codexChat: window.codexChat
            codexChatShortcutText: codexChatShortcut.nativeText
            chatReturnSends: chatSettings.chatReturnSends
            materialEdit: window.materialEdit; audioPreview: null; imageTask: window.imageTask
            assistant: window.assistant
            layoutPresets: window.layoutPresets
            assistantLanguage: window.preferences.languageMode === "zh_CN" || (window.preferences.languageMode === "system" && Qt.locale().name.startsWith("zh")) ? "zh_CN" : "en"
            onAssistantSettingsRequested: settingsDialog.open()
            onCodexSettingsRequested: window.showCodexSettings()
            onProjectsRequested: window.showProjects()
            onCopyProjectPathRequested: window.documents.copyText(window.backend.bundlePath)
            onReplaceTemplateRequested: window.openTemplateOutput(replaceTemplateFile)
            onExportTemplateRequested: window.openTemplateOutput(exportTemplateFile)
            onFileExported: (path, kind, source) => window.exchange.recordOutput(path, kind, source)
        }
        Item {
            id: welcomePage
            objectName: "deckWelcomePage"
            visible: !window.backend.projectOpen && !window.exchange.active
            Layout.fillWidth: true; Layout.fillHeight: true
            ColumnLayout {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.top: parent.top; anchors.topMargin: Math.min(64, welcomePage.height * 0.1)
                anchors.bottom: parent.bottom; anchors.bottomMargin: Theme.spaceXl
                width: Math.max(0, Math.min(720, welcomePage.width - 64))
                spacing: Theme.spaceSm
                Label { text: qsTr("Start a card project"); font.pixelSize: Theme.fontBody; font.weight: Font.DemiBold; color: Theme.text }
                RowLayout {
                    Layout.fillWidth: true
                    enabled: !window.documents.openingProject
                    uniformCellSizes: true
                    spacing: Theme.spaceSm
                    WelcomeAction { objectName: "deckWelcomeNew"; iconSource: "qrc:/qt/qml/Shape/Desktop/icons/add.svg"; text: qsTr("Blank project…"); onClicked: window.startProject("blank") }
                    WelcomeAction { objectName: "deckWelcomeImages"; iconSource: "qrc:/qt/qml/Shape/Desktop/icons/image.svg"; text: qsTr("From images…"); onClicked: window.startProject("images") }
                    WelcomeAction { objectName: "deckWelcomeList"; iconSource: "qrc:/qt/qml/Shape/Desktop/icons/edit.svg"; text: qsTr("From a list…"); onClicked: window.startProject("list") }
                    WelcomeAction { objectName: "deckWelcomeTemplate"; iconSource: "qrc:/qt/qml/Shape/Desktop/icons/layout.svg"; text: qsTr("Create from template…"); onClicked: window.openTemplateFile() }
                }
                RowLayout {
                    Layout.fillWidth: true; Layout.topMargin: Theme.spaceLg; spacing: Theme.spaceMd
                    Label { Layout.fillWidth: true; text: qsTr("Recent projects"); font.pixelSize: Theme.fontBody; font.weight: Font.DemiBold; color: Theme.text }
                    ShapeButton { objectName: "deckWelcomeOpen"; enabled: !window.documents.openingProject; compact: true; quiet: true; iconSize: 15; iconSource: "qrc:/qt/qml/Shape/Desktop/icons/open.svg"; text: qsTr("Open project…"); onClicked: window.showProjects() }
                }
                Label { visible: recentProjects.count === 0; text: qsTr("No recent projects"); font.pixelSize: Theme.fontSection; color: Theme.muted }
                ListView {
                    id: recentProjects
                    objectName: "deckWelcomeRecent"
                    Layout.fillWidth: true; Layout.fillHeight: true; clip: true; spacing: Theme.spaceXs
                    boundsBehavior: Flickable.StopAtBounds
                    model: window.documents.recentProjects
                    delegate: RecentProjectRow { required property string modelData; path: modelData; width: ListView.view.width; onOpenRequested: window.requestDocument(window.documents.localProjectUrl(path)) }
                    ScrollBar.vertical: ScrollBar {}
                }
            }
        }
        Item { visible: !window.backend.projectOpen && window.exchange.active; Layout.fillHeight: true }
        RowLayout {
            objectName: "deckImageTaskStatus"
            Layout.fillWidth: true; Layout.leftMargin: 16; Layout.rightMargin: 16; Layout.bottomMargin: 8
            visible: !window.exchange.active && (window.imageTask.running || window.imageTask.resultReady || window.imageTask.error.length > 0)
            Label {
                Layout.fillWidth: true
                text: window.imageTask.error || window.imageTask.status
                textFormat: Text.PlainText
                color: window.imageTask.error.length ? Theme.danger : Theme.muted; wrapMode: Text.WordWrap
            }
            ShapeButton {
                objectName: "deckOpenImageTarget"
                compact: true
                text: window.imageTask.resultReady && window.imageTask.targetCurrent
                    ? qsTr("Review image…") : qsTr("Open original card")
                visible: window.imageTask.canOpenTarget
                enabled: !window.documents.openingProject
                onClicked: window.openImageTarget()
            }
            ShapeButton {
                objectName: "deckOpenReturnedImageFile"
                compact: true; quiet: true
                text: qsTr("Open returned image file")
                visible: window.imageTask.resultReady && !window.imageTask.targetCurrent
                onClicked: Qt.openUrlExternally(window.imageTask.previewSource)
            }
            ShapeIconButton {
                objectName: "deckDismissImageTaskError"
                visible: window.imageTask.error.length > 0
                buttonSize: Theme.compactControlHeight; iconSize: 14
                source: "qrc:/qt/qml/Shape/Desktop/icons/close.svg"
                toolTipText: qsTr("Dismiss")
                onClicked: window.imageTask.dismissError()
            }
        }
    }
    ShapeDialog {
        id: newProjectDialog
        objectName: "deckNewProjectDialog"
        parent: Overlay.overlay; anchors.centerIn: parent; width: Math.min(540, parent.width - 40)
        modal: true
        closePolicy: window.documents.importingTemplate ? Popup.NoAutoClose : Popup.CloseOnEscape
        title: window.exchange.needsImport ? qsTr("Save cards from Shape")
            : templateSource.toString().length ? qsTr("Create a template project")
            : startMode === "images" ? qsTr("New project from images")
            : startMode === "list" ? qsTr("New project from a list")
            : qsTr("New Deck project")
        onAboutToShow: window.documents.clearError()
        onOpened: newName.forceActiveFocus()
        onClosed: { templateSource = ""; startMode = "" }
        property url folder: window.documents.defaultProjectFolder
        property url templateSource: ""
        property string startMode: ""
        contentItem: ColumnLayout {
            spacing: 12
            ColumnLayout {
                Layout.fillWidth: true; spacing: 5
                Label { text: qsTr("Project name"); color: Theme.textSoft; font.pixelSize: Theme.fontSection }
                ShapeTextField { id: newName; objectName: "deckProjectName"; Layout.fillWidth: true; placeholderText: qsTr("Project name"); Accessible.name: placeholderText; enabled: !window.documents.importingTemplate }
            }
            ColumnLayout {
                Layout.fillWidth: true; spacing: 5
                Label { text: qsTr("Save location"); color: Theme.textSoft; font.pixelSize: Theme.fontSection }
                RowLayout {
                    Layout.fillWidth: true; spacing: 10
                    Label {
                        Layout.fillWidth: true; textFormat: Text.PlainText; color: Theme.text
                        font.pixelSize: Theme.fontBody; elide: Text.ElideLeft
                        text: window.documents.displayPath(newProjectDialog.folder)
                    }
                    ShapeButton { compact: true; text: qsTr("Choose project folder…"); enabled: !window.documents.importingTemplate; onClicked: newFolder.open() }
                }
            }
            ColumnLayout {
                visible: newProjectDialog.templateSource.toString().length > 0
                Layout.fillWidth: true; spacing: 5
                Label { text: qsTr("Template source"); color: Theme.textSoft; font.pixelSize: Theme.fontSection }
                Label {
                    Layout.fillWidth: true; textFormat: Text.PlainText; color: Theme.text
                    font.pixelSize: Theme.fontBody; elide: Text.ElideLeft
                    text: window.documents.displayPath(newProjectDialog.templateSource)
                }
            }
            Label { Layout.fillWidth: true; visible: text.length > 0; text: [window.documents.error || window.exchange.error, window.documents.templateErrorDetail].filter(value => value.length).join("\n"); textFormat: Text.PlainText; color: Theme.danger; wrapMode: Text.WordWrap }
            RowLayout {
                Layout.fillWidth: true
                ShapeButton { quiet: true; text: qsTr("Cancel"); enabled: !window.documents.importingTemplate; onClicked: newProjectDialog.close() }
                Item { Layout.fillWidth: true }
                ShapeButton { objectName: "deckCreateProject"; text: qsTr("Create project"); primary: true; busy: window.documents.importingTemplate; enabled: !window.documents.importingTemplate && newName.text.trim().length > 0 && newProjectDialog.folder.toString().length > 0
                    onClicked: {
                        if (!cards.flush()) return
                        const mode = newProjectDialog.startMode
                        if (window.exchange.needsImport) {
                            if (!window.exchange.importTo(newProjectDialog.folder, newName.text)) return
                            cards.openWorkspace(window.exchange.kitId)
                        } else if (newProjectDialog.templateSource.toString().length) {
                            window.documents.importTemplate(newProjectDialog.templateSource, newProjectDialog.folder, newName.text)
                            return
                        } else {
                            if (!window.documents.createProject(newProjectDialog.folder, newName.text)) return
                            cards.openWorkspace("")
                        }
                        newProjectDialog.close()
                        if (mode === "images") Qt.callLater(cards.beginCardImages)
                        if (mode === "list") Qt.callLater(cards.openCardList)
                    }
                }
            }
        }
    }
    FileDialog {
        id: templateFile
        objectName: "deckTemplateFile"
        title: qsTr("Choose a template SVG or cards.json")
        nameFilters: [qsTr("Card template sources (*.svg *.json)")]
        onAccepted: {
            newProjectDialog.templateSource = selectedFile
            newName.text = decodeURIComponent(selectedFile.toString().split("/").pop()).replace(/\.(svg|json)$/i, "")
            newProjectDialog.open()
        }
    }
    FileDialog {
        id: replaceTemplateFile
        title: qsTr("Choose a replacement SVG frame")
        nameFilters: [qsTr("SVG frames (*.svg)")]
        property string identity: ""
        onAccepted: {
            if (identity !== cards.layoutContextIdentity()) return
            if (window.documents.replaceTemplate(selectedFile, window.cardKit.draft.artifact_id, window.cardKit.draft.draft_digest))
                cards.reloadSavedDraft()
        }
    }
    FileDialog {
        id: exportTemplateFile
        title: qsTr("Export to a new source folder")
        fileMode: FileDialog.SaveFile
        options: FileDialog.DontConfirmOverwrite
        property string identity: ""
        onAccepted: {
            if (identity !== cards.layoutContextIdentity()) return
            if (window.documents.exportTemplate(selectedFile, window.cardKit.draft.artifact_id, window.cardKit.draft.draft_digest))
                window.templateExportStatus = qsTr("Exported template sources to %1").arg(decodeURIComponent(selectedFile.toString()))
        }
    }
    FolderDialog { id: newFolder; title: qsTr("Choose a folder for the project"); currentFolder: newProjectDialog.folder; onAccepted: newProjectDialog.folder = selectedFolder }
    FolderDialog {
        id: openFolder
        title: qsTr("Open a Deck project folder")
        onAccepted: if (projectsDialog.opened) window.requestDocument(selectedFolder)
    }
    ShapeDialog {
        id: projectsDialog
        objectName: "deckProjectsDialog"
        parent: Overlay.overlay; anchors.centerIn: parent; width: Math.min(680, parent.width - 40); height: Math.min(520, parent.height - 40)
        modal: true; title: qsTr("Open a Deck project")
        onAboutToShow: { window.projectOpenNotice = ""; window.documents.clearError() }
        onAboutToHide: window.documents.cancelOpenProject()
        contentItem: ColumnLayout {
            ShapeButton { objectName: "deckChooseProjectFolder"; text: qsTr("Choose a project folder…"); enabled: !window.documents.openingProject; onClicked: openFolder.open() }
            ProjectOpenProgress { objectName: "deckProjectPickerPending"; visible: window.documents.openingProject }
            Label {
                objectName: "deckProjectOpenError"
                Layout.fillWidth: true
                visible: text.length > 0
                text: window.projectOpenError; textFormat: Text.PlainText
                color: Theme.danger; wrapMode: Text.Wrap
            }
            ListView {
                objectName: "deckPickerRecent"
                Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                spacing: Theme.spaceXs; boundsBehavior: Flickable.StopAtBounds
                model: window.documents.recentProjects
                delegate: RecentProjectRow { required property string modelData; path: modelData; width: ListView.view.width; onOpenRequested: window.requestDocument(window.documents.localProjectUrl(path)) }
                ScrollBar.vertical: ScrollBar {}
            }
            ShapeButton { Layout.alignment: Qt.AlignRight; text: qsTr("Close"); onClicked: projectsDialog.close() }
        }
    }
    ShapeDialog {
        id: settingsDialog
        objectName: "deckSettingsDialog"
        parent: Overlay.overlay; anchors.centerIn: parent
        width: Math.min(620, parent.width - 40)
        height: Math.min(implicitHeight, parent.height - 40)
        spacing: Theme.spaceMd
        modal: true; title: qsTr("Deck preferences")
        function showCodexSection() {
            const page = settingsScroll.contentItem
            page.contentY = Math.min(codexSettingsHeading.y, Math.max(0, page.contentHeight - page.height))
        }

        component SettingsAction: ShapeButton {
            compact: true
            Layout.alignment: Qt.AlignLeft | Qt.AlignVCenter
        }
        component SectionDivider: Rectangle {
            Layout.columnSpan: 3
            Layout.fillWidth: true
            Layout.topMargin: Theme.spaceXs
            implicitHeight: 1
            color: Theme.border
        }
        component SectionHeading: Label {
            Layout.columnSpan: 3
            Layout.fillWidth: true
            color: Theme.textSoft
            font.pixelSize: Theme.fontSection
            font.weight: Font.DemiBold
        }
        component SettingsNote: Label {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            color: Theme.muted
            font.pixelSize: Theme.fontSection
            textFormat: Text.PlainText
            wrapMode: Text.WordWrap
        }

        contentItem: ScrollView {
            id: settingsScroll
            implicitHeight: settingsForm.implicitHeight
            contentWidth: availableWidth
            contentHeight: settingsForm.implicitHeight
            clip: true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            GridLayout {
                id: settingsForm
                width: settingsScroll.availableWidth
                columns: 3
                rowSpacing: Theme.spaceSm
                columnSpacing: Theme.spaceSm

                RowLayout {
                    Layout.columnSpan: 3
                    Layout.fillWidth: true; spacing: Theme.spaceLg
                    ColumnLayout {
                        Layout.fillWidth: true; Layout.preferredWidth: 1; spacing: 6
                        Label { text: qsTr("Language"); color: Theme.textSoft; font.pixelSize: Theme.fontSection }
                        ShapeComboBox { objectName: "deckLanguage"; Layout.fillWidth: true; model: [qsTr("Follow system"), "English", "简体中文"]; selectedIndex: window.preferences.languageMode === "zh_CN" ? 2 : window.preferences.languageMode === "en" ? 1 : 0; onActivated: index => window.preferences.languageMode = ["system", "en", "zh_CN"][index] }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true; Layout.preferredWidth: 1; spacing: 6
                        Label { text: qsTr("Appearance"); color: Theme.textSoft; font.pixelSize: Theme.fontSection }
                        ShapeComboBox { objectName: "deckAppearance"; Layout.fillWidth: true; model: [qsTr("Follow system"), qsTr("Light"), qsTr("Dark")]; selectedIndex: window.preferences.appearanceMode; onActivated: index => window.preferences.appearanceMode = index }
                    }
                }

                SectionDivider {}
                SectionHeading { text: qsTr("Card text · Infer Runtime") }
                SettingsNote {
                    Layout.columnSpan: 3
                    text: qsTr("Generate card text with local models. Deck uses its own access; requests stay local with no cloud fallback.")
                }
                SettingsNote {
                    text: window.assistant.credentialFile.length
                        ? qsTr("Deck credential selected") : qsTr("Connect a Deck credential from Infer Runtime Apps & Access.")
                }
                SettingsAction {
                    objectName: "deckInferCredential"
                    text: qsTr("Connect access…")
                    enabled: !window.assistant.busy
                    onClicked: inferCredential.open()
                }
                SettingsAction {
                    objectName: "deckInferCheck"
                    text: qsTr("Check connection")
                    enabled: !window.assistant.busy; busy: window.assistant.busy
                    onClicked: window.assistant.probe()
                }
                SettingsNote {
                    Layout.columnSpan: 3
                    visible: window.assistant.busy || window.assistant.connected || window.assistant.error.length > 0
                    text: window.assistant.error || window.assistant.status
                    color: window.assistant.error.length ? Theme.danger : Theme.muted
                }

                SectionDivider {}
                SectionHeading { id: codexSettingsHeading; text: qsTr("Codex CLI") }
                SettingsNote {
                    text: window.codexArtwork.executable || qsTr("Codex CLI was not found.")
                    wrapMode: Text.WrapAnywhere
                }
                SettingsAction {
                    objectName: "deckChooseCodex"
                    text: qsTr("Choose Codex CLI…")
                    enabled: !window.codexArtwork.busy && !window.codexChat.busy && !window.codexChat.loadingModels
                    onClicked: codexExecutable.open()
                }
                SettingsAction {
                    objectName: "deckDetectCodex"
                    text: qsTr("Detect automatically")
                    enabled: !window.codexArtwork.busy && !window.codexChat.busy && !window.codexChat.loadingModels
                    onClicked: window.selectCodexExecutable("")
                }
                SettingsNote {
                    Layout.columnSpan: 3
                    visible: text.length > 0; text: window.codexArtwork.error; color: Theme.danger
                }
                ShapeCheckBox {
                    objectName: "deckCodexReturnSends"
                    Layout.columnSpan: 3
                    Layout.fillWidth: true
                    text: qsTr("Press Return to send Codex messages")
                    checked: chatSettings.chatReturnSends
                    onToggled: chatSettings.chatReturnSends = checked
                }

                SectionDivider {}
                SectionHeading { text: qsTr("Companion apps") }
                SettingsNote {
                    Layout.columnSpan: 3
                    text: qsTr("Choose Shape to create images. Model and generation access are configured in Shape.")
                }
                SettingsNote {
                    text: window.documents.shapeExecutable || qsTr("Shape has not been selected.")
                    wrapMode: Text.NoWrap; elide: Text.ElideLeft
                }
                SettingsAction {
                    objectName: "deckChooseShape"
                    text: qsTr("Choose Shape…"); onClicked: shapeExecutable.open()
                }
                SettingsAction {
                    objectName: "deckOpenShape"
                    text: qsTr("Open Shape")
                    enabled: window.documents.shapeExecutable.length > 0
                    onClicked: window.documents.openShape()
                }
                SettingsNote {
                    text: window.materialEdit.shadowExecutable || qsTr("Shadow has not been selected.")
                    wrapMode: Text.NoWrap; elide: Text.ElideLeft
                }
                SettingsAction {
                    objectName: "deckChooseShadow"
                    text: qsTr("Choose Shadow…"); onClicked: shadowExecutable.open()
                }
            }
        }
        footer: Item {
            implicitHeight: 48
            Rectangle {
                anchors.top: parent.top
                anchors.left: parent.left; anchors.leftMargin: settingsDialog.leftPadding
                anchors.right: parent.right; anchors.rightMargin: settingsDialog.rightPadding
                height: 1; color: Theme.border
            }
            SettingsAction {
                objectName: "deckSettingsDone"
                anchors.right: parent.right; anchors.rightMargin: settingsDialog.rightPadding
                anchors.verticalCenter: parent.verticalCenter
                primary: true; text: qsTr("Done"); onClicked: settingsDialog.close()
            }
        }
    }
    FileDialog { id: shapeExecutable; title: qsTr("Choose Shape application or executable"); onAccepted: window.documents.setShapeExecutable(selectedFile) }
    FileDialog { id: codexExecutable; title: qsTr("Choose the Codex CLI executable"); onAccepted: window.selectCodexExecutable(selectedFile) }
    FileDialog { id: inferCredential; title: qsTr("Choose Deck's Infer Runtime credential file"); onAccepted: if (window.assistant.setCredentialFile(selectedFile)) window.assistant.probe() }
    FileDialog { id: shadowExecutable; title: qsTr("Choose Shadow application or executable"); onAccepted: window.materialEdit.setShadowExecutable(selectedFile) }
}
