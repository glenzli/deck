pragma ComponentBehavior: Bound
import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtQuick.Window
import Deck.Desktop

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
    required property CodexConversationStore conversationStore
    required property UiPreferences preferences
    required property DeckDocumentController documents
    required property CardDraftAssistant assistant
    required property url settingsLocation
    property string initialProject: ""
    property string initialKit: ""
    property bool smokeMode: false
    property bool closeAfterAssistant: false
    property string templateExportStatus: ""
    property string projectOpenNotice: ""
    readonly property bool projectWorkActive: documents.importingTemplate || cards.versionSaving
        || cardKit.reviewing || cardPrint.running || assistant.busy || codexArtwork.busy
    readonly property bool canCloseProject: backend.projectOpen
        && !documents.openingProject && !projectWorkActive
    readonly property string projectOpenError: [projectOpenNotice || documents.error,
        documents.failedProjectPath].filter(value => value.length).join("\n")
    width: 1280; height: 840
    minimumWidth: 980; minimumHeight: 680
    visible: true
    title: Qt.platform.os === "osx" ? "" : backend.projectOpen ? backend.projectName + " — Deck" : "Deck"
    flags: Qt.Window | Qt.ExpandedClientAreaHint | Qt.NoTitleBarBackgroundHint
    color: Theme.window
    font.pixelSize: Theme.fontBody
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
        return true
    }
    function showProjects(withChat = false) {
        if (!documents.openingProject) {
            projectsDialog.openChatAfterSelection = withChat
            projectsDialog.open()
        }
    }
    function closeDocument() {
        if (canCloseProject && cards.flush()) documents.closeProject()
    }
    function showCodexSettings() {
        settingsDialog.open()
        Qt.callLater(settingsDialog.showCodexSection)
    }
    function selectCodexExecutable(file) {
        if (codexArtwork.setExecutable(file) && cards.chatOpen) codexChat.refreshModels()
    }
    function prepareProjectSwitch() {
        if (!projectWorkActive && !newProjectDialog.visible
            && !settingsDialog.visible && cards.flush()) return true
        projectOpenNotice = qsTr("Finish the current operation before opening another project.")
        return false
    }
    function requestDocument(path) {
        if (documents.openingProject) return
        projectOpenNotice = ""
        documents.clearError()
        if (!prepareProjectSwitch()) return
        documents.checkOpenProject(path, "")
    }
    function finishDocumentOpen() {
        if (!prepareProjectSwitch()) {
            documents.cancelOpenProject()
            return
        }
        if (!documents.finishOpenProject()) return
        const showChat = projectsDialog.openChatAfterSelection
        cards.openWorkspace("")
        projectsDialog.close()
        if (showChat) Qt.callLater(cards.focusCodexChat)
    }
    function startProject(mode) {
        if (documents.openingProject
            || (mode === "chat" && projectWorkActive) || !cards.flush()) return
        newProjectDialog.startMode = mode
        newName.text = ""
        newBrief.text = ""
        newProjectDialog.open()
    }
    component RecentProjectRow: Item {
        id: row
        required property string path
        signal openRequested()
        readonly property string cleanPath: path.replace(/[/\\]+$/, "")
        readonly property int separator: Math.max(cleanPath.lastIndexOf("/"), cleanPath.lastIndexOf("\\"))
        readonly property string projectName: cleanPath.slice(separator + 1).replace(/\.deck$/i, "") || qsTr("Untitled")
        readonly property string parentFolder: {
            if (separator < 0) return ""
            if (separator === 0) return cleanPath.charAt(0)
            const parentPath = cleanPath.slice(0, separator)
            const parts = parentPath.split(/[/\\]/).filter(Boolean)
            return parts.length > 2 ? "…/" + parts.slice(-2).join("/") : parentPath
        }
        readonly property bool rowHovered: openRecent.hovered || removeRecent.hovered
        implicitHeight: 46
        Rectangle {
            anchors.fill: parent
            radius: Theme.compactControlRadius
            border.width: openRecent.visualFocus ? 1 : 0
            border.color: Theme.focusRing
            color: openRecent.down ? Theme.controlPressed
                : row.rowHovered || openRecent.visualFocus ? Theme.controlQuiet : Theme.transparent
        }
        RowLayout {
            anchors.fill: parent; anchors.rightMargin: 4
            spacing: 0
            ItemDelegate {
                id: openRecent
                objectName: "deckRecentProjectOpen"
                Layout.fillWidth: true; Layout.fillHeight: true
                Layout.minimumWidth: 0
                padding: 8; hoverEnabled: true; focusPolicy: Qt.StrongFocus
                enabled: !window.documents.openingProject
                text: row.projectName
                Accessible.name: row.projectName
                Accessible.description: row.path
                ToolTip.visible: (hovered || visualFocus) && !down
                ToolTip.delay: 500
                ToolTip.text: row.path
                background: Item {}
                contentItem: RowLayout {
                    spacing: 8
                    ShapeIcon {
                        size: 15
                        color: openRecent.enabled ? Theme.muted : Theme.disabled
                        source: "qrc:/qt/qml/Deck/Desktop/icons/folder.svg"
                    }
                    ColumnLayout {
                        Layout.fillWidth: true; Layout.minimumWidth: 0
                        spacing: 1
                        Label {
                            objectName: "deckRecentProjectName"
                            Layout.fillWidth: true; Layout.minimumWidth: 0
                            text: row.projectName; textFormat: Text.PlainText; elide: Text.ElideRight
                            font.pixelSize: Theme.fontEditor; font.weight: Font.Medium
                            color: openRecent.enabled ? Theme.text : Theme.disabled
                        }
                        Label {
                            objectName: "deckRecentProjectFolder"
                            Layout.fillWidth: true; Layout.minimumWidth: 0
                            visible: text.length > 0
                            text: row.parentFolder; textFormat: Text.PlainText; elide: Text.ElideMiddle
                            font.pixelSize: Theme.fontSection
                            color: openRecent.enabled ? Theme.muted : Theme.disabled
                        }
                    }
                }
                onClicked: row.openRequested()
            }
            ShapeIconButton {
                id: removeRecent
                objectName: "deckRemoveRecentProject"
                buttonSize: 28; iconSize: 13
                source: "qrc:/qt/qml/Deck/Desktop/icons/close.svg"
                toolTipText: qsTr("Remove from recent projects. The project stays on disk.")
                accessibleName: qsTr("Remove %1 from recent projects").arg(row.projectName)
                enabled: !window.documents.openingProject
                onClicked: window.documents.removeRecentProject(row.path)
            }
        }
    }
    component ProjectOpenProgress: RowLayout {
        Layout.fillWidth: true
        Label {
            Layout.fillWidth: true
            text: qsTr("Checking project…"); color: Theme.muted; font.pixelSize: Theme.fontSection
        }
        ShapeButton {
            objectName: "deckCancelProjectOpen"
            text: qsTr("Cancel"); compact: true; quiet: true
            onClicked: window.documents.cancelOpenProject()
        }
    }
    component WelcomeAction: ShapeButton {
        expanded: true; quiet: true; alignContentLeft: true; iconSize: 15
        Layout.minimumWidth: 0; Layout.preferredWidth: 1; Layout.preferredHeight: 30
    }
    component WelcomeTile: Button {
        id: tile
        property bool primary: false
        property url iconSource
        property string subtitle
        Layout.fillWidth: true; Layout.minimumWidth: 0; Layout.preferredHeight: 56
        leftPadding: 11; rightPadding: 12; topPadding: 8; bottomPadding: 8
        focusPolicy: Qt.StrongFocus; hoverEnabled: true
        opacity: enabled ? 1 : 0.5
        Accessible.name: text
        Accessible.description: subtitle
        background: Rectangle {
            radius: Theme.controlRadius
            border.width: tile.primary ? 0 : 1
            border.color: Theme.border
            color: tile.primary ? (tile.down ? Theme.accentPressed : tile.hovered ? Theme.accentHover : Theme.accent)
                : tile.down ? Theme.controlPressed : tile.hovered ? Theme.controlQuiet
                : Theme.effectiveDark ? Theme.panel : Theme.panelRaised
            Rectangle {
                anchors.fill: parent; anchors.margins: -2
                radius: parent.radius + 2
                color: Theme.transparent
                border.width: tile.visualFocus ? 2 : 0
                border.color: Theme.focusRing
            }
        }
        contentItem: RowLayout {
            spacing: 10
            Rectangle {
                Layout.preferredWidth: 30; Layout.preferredHeight: 30
                Layout.alignment: Qt.AlignVCenter
                radius: Theme.compactControlRadius
                color: tile.primary
                    ? Qt.rgba(Theme.accentText.r, Theme.accentText.g, Theme.accentText.b, 0.15)
                    : tile.hovered ? Theme.control : Theme.controlQuiet
                ShapeIcon {
                    anchors.centerIn: parent; size: 18
                    source: tile.iconSource
                    color: tile.primary ? Theme.accentText : Theme.textSoft
                }
            }
            ColumnLayout {
                Layout.fillWidth: true; Layout.minimumWidth: 0; Layout.alignment: Qt.AlignVCenter
                spacing: 2
                Label {
                    Layout.fillWidth: true; Layout.minimumWidth: 0
                    text: tile.text; textFormat: Text.PlainText; elide: Text.ElideRight
                    font.pixelSize: Theme.fontHeading; font.weight: Font.DemiBold
                    color: tile.primary ? Theme.accentText : Theme.text
                }
                Label {
                    Layout.fillWidth: true; Layout.minimumWidth: 0
                    text: tile.subtitle; textFormat: Text.PlainText; elide: Text.ElideRight
                    font.pixelSize: Theme.fontSection
                    color: tile.primary ? Theme.accentText : Theme.muted
                    opacity: tile.primary ? 0.85 : 1
                }
            }
        }
    }
    component ProjectDialog: ShapeDialog {
        id: projectDialog
        property url dialogIconSource: "qrc:/qt/qml/Deck/Desktop/icons/duplicate.svg"
        property bool canDismiss: true
        padding: 20; spacing: 0
        background: Rectangle {
            radius: Theme.controlRadius
            color: Theme.effectiveDark ? Theme.panel : Theme.panelRaised
            border.color: Theme.border
        }
        Overlay.modal: Rectangle { color: "#73000000" }
        header: Item {
            implicitHeight: 50
            RowLayout {
                anchors.fill: parent; anchors.leftMargin: 20; anchors.rightMargin: 16
                spacing: 10
                ShapeIcon {
                    Layout.alignment: Qt.AlignVCenter; size: 18
                    source: projectDialog.dialogIconSource; color: Theme.text
                }
                Label {
                    Layout.fillWidth: true; Layout.minimumWidth: 0
                    text: projectDialog.title; textFormat: Text.PlainText; elide: Text.ElideRight
                    font.pixelSize: Theme.fontTitle; font.weight: Font.DemiBold; color: Theme.text
                }
                ShapeIconButton {
                    buttonSize: 32; iconSize: 16
                    source: "qrc:/qt/qml/Deck/Desktop/icons/close.svg"
                    toolTipText: qsTr("Close")
                    enabled: projectDialog.canDismiss
                    onClicked: projectDialog.close()
                }
            }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
        }
    }
    function openTemplateFile() {
        if (!window.documents.importingTemplate && !window.documents.openingProject && cards.flush())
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
        if (initialProject.length) openDocument(initialProject, initialKit)
    }
    Connections { target: window.preferences; function onDarkChanged() { Theme.systemDark = window.preferences.dark } }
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
        if (cards.dismissPrintLayout()) {
            close.accepted = false
            return
        }
        documents.cancelOpenProject()
        if (assistant.running) { closeAfterAssistant = true; assistant.discard(); close.accepted = false; return }
        if (codexArtwork.busy) { codexArtwork.cancel(); close.accepted = false; return }
        if (cardPrint.running || documents.importingTemplate || !cards.flush()) { close.accepted = false; return }
        if (close.accepted) codexChat.reset()
    }
    Connections { target: window.assistant; function onChanged() { if (window.closeAfterAssistant && !window.assistant.busy) window.close() } }
    Shortcut { sequences: [StandardKey.Open]; enabled: !window.documents.openingProject; onActivated: window.showProjects() }
    Shortcut { sequences: [StandardKey.New]; enabled: !cards.versionSaving && !window.documents.openingProject; onActivated: window.startProject("blank") }
    Shortcut {
        objectName: "deckCloseProjectShortcut"
        sequences: [StandardKey.Close]
        enabled: window.canCloseProject && !projectsDialog.visible && !newProjectDialog.visible
            && !settingsDialog.visible && !cards.chatPresentationBusy
        autoRepeat: false
        onActivated: window.closeDocument()
    }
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
    component TitleBarMenuButton: ToolButton {
        id: trigger
        property alias labelObjectName: menuLabel.objectName
        property bool menuOpen: false
        Layout.fillWidth: true
        Layout.preferredWidth: Math.min(250, Math.max(Layout.minimumWidth,
            Math.ceil(implicitContentWidth) + leftPadding + rightPadding + 6))
        Layout.maximumWidth: Layout.preferredWidth
        Layout.alignment: Qt.AlignVCenter
        implicitHeight: Theme.compactControlHeight
        leftPadding: 8; rightPadding: 8
        topPadding: 0; bottomPadding: 0
        focusPolicy: Qt.StrongFocus
        hoverEnabled: enabled
        contentItem: RowLayout {
            spacing: 6
            Label {
                id: menuLabel
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.alignment: Qt.AlignVCenter
                text: trigger.text; textFormat: Text.PlainText
                color: trigger.enabled ? Theme.text : Theme.disabled
                font.pixelSize: Theme.fontBody; font.weight: Font.Medium
                elide: Text.ElideRight; maximumLineCount: 1; wrapMode: Text.NoWrap
            }
            ShapeIcon {
                Layout.alignment: Qt.AlignVCenter
                source: "qrc:/qt/qml/Deck/Desktop/icons/chevron-down.svg"
                size: 14
                color: trigger.enabled ? Theme.textSoft : Theme.disabled
            }
        }
        ToolTip.visible: !menuOpen && (hovered || (visualFocus && menuLabel.truncated))
        ToolTip.delay: 450
        ToolTip.text: text
        background: Rectangle {
            radius: 8
            color: trigger.down ? Theme.buttonGhostPressed
                : trigger.hovered || trigger.menuOpen ? Theme.surfaceSubtle : Theme.transparent
            border.width: trigger.visualFocus ? 1 : 0
            border.color: Theme.focusRing
        }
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
                TitleBarMenuButton {
                    id: projectButton
                    objectName: "deckProjectMenuButton"
                    labelObjectName: "deckProjectHeading"
                    Layout.minimumWidth: 92
                    text: window.backend.projectOpen ? window.backend.projectName : qsTr("Projects")
                    menuOpen: projectMenu.opened
                    Accessible.name: qsTr("Project menu")
                    Accessible.description: text
                    onClicked: projectMenu.popup(projectButton, 0, projectButton.height)
                }
                TitleBarMenuButton {
                    id: cardSetButton
                    objectName: "deckCardSetButton"
                    readonly property string setName: cards.composition.name || ""
                    visible: window.backend.projectOpen
                    enabled: !cards.versionSaving && !window.documents.openingProject
                    Layout.minimumWidth: 112
                    text: setName ? qsTr("Card set") + " · " + setName : qsTr("Card set")
                    menuOpen: setsMenu.opened
                    Accessible.name: qsTr("Switch card set")
                    Accessible.description: setName
                    onClicked: setsMenu.popup(cardSetButton, 0, cardSetButton.height)
                }
                RowLayout {
                    visible: window.backend.projectOpen
                    Layout.alignment: Qt.AlignVCenter
                    spacing: 2
                    TitleBarButton {
                        objectName: "deckUndoDraft"
                        source: "qrc:/qt/qml/Deck/Desktop/icons/undo.svg"
                        toolTipText: qsTr("Undo")
                        enabled: cards.canUndoDraft
                        onClicked: cards.restoreDraft(false)
                    }
                    TitleBarButton {
                        objectName: "deckRedoDraft"
                        source: "qrc:/qt/qml/Deck/Desktop/icons/redo.svg"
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
                    source: "qrc:/qt/qml/Deck/Desktop/icons/language.svg"
                    toolTipText: qsTr("Language")
                    onClicked: languageMenu.popup(languageButton, 0, languageButton.height)
                }
                TitleBarButton {
                    id: appearanceButton
                    objectName: "deckAppearanceButton"
                    source: window.preferences.dark ? "qrc:/qt/qml/Deck/Desktop/icons/moon.svg" : "qrc:/qt/qml/Deck/Desktop/icons/sun.svg"
                    toolTipText: qsTr("Appearance")
                    onClicked: appearanceMenu.popup(appearanceButton, 0, appearanceButton.height)
                }
                TitleBarButton {
                    objectName: "deckSettingsButton"
                    source: "qrc:/qt/qml/Deck/Desktop/icons/settings.svg"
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
                    HoverHandler { id: saveStatusHover }
                    ToolTip.visible: saveStatusHover.hovered && ToolTip.text.length > 0
                    ToolTip.text: cards.templateDraftError || window.cardKit.error
                }
                TitleBarButton {
                    objectName: "cardKitAccept"
                    visible: window.backend.projectOpen
                    enabled: cards.canSaveVersion && !window.documents.openingProject
                    source: "qrc:/qt/qml/Deck/Desktop/icons/save.svg"
                    accessibleName: qsTr("Save")
                    toolTipText: qsTr("Save this version") + " (" + saveShortcut.nativeText + ")"
                    onClicked: cards.saveVersion()
                }
                TitleBarButton {
                    objectName: "cardKitPrint"
                    visible: window.backend.projectOpen
                    toolTipText: !cards.dirty && window.cardKit.currentAccepted ? qsTr("Print…") : qsTr("Accept & print…")
                    enabled: !window.cardPrint.running && !cards.versionSaving && !window.cardKit.reviewing && !window.documents.openingProject
                    source: "qrc:/qt/qml/Deck/Desktop/icons/print.svg"
                    onClicked: cards.acceptAndPrint()
                }
                TitleBarButton {
                    id: moreButton
                    objectName: "deckMoreMenuButton"
                    source: "qrc:/qt/qml/Deck/Desktop/icons/more.svg"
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
        ShapeMenuItem { objectName: "deckAppearanceSystem"; text: qsTr("Follow system"); icon.source: "qrc:/qt/qml/Deck/Desktop/icons/monitor.svg"; icon.color: Theme.text; checkable: true; checked: window.preferences.appearanceMode === 0; onTriggered: window.preferences.appearanceMode = 0 }
        ShapeMenuItem { objectName: "deckAppearanceLight"; text: qsTr("Light"); icon.source: "qrc:/qt/qml/Deck/Desktop/icons/sun.svg"; icon.color: Theme.text; checkable: true; checked: window.preferences.appearanceMode === 1; onTriggered: window.preferences.appearanceMode = 1 }
        ShapeMenuItem { objectName: "deckAppearanceDark"; text: qsTr("Dark"); icon.source: "qrc:/qt/qml/Deck/Desktop/icons/moon.svg"; icon.color: Theme.text; checkable: true; checked: window.preferences.appearanceMode === 2; onTriggered: window.preferences.appearanceMode = 2 }
    }
    ShapeMenu {
        popupType: Popup.Item
        id: projectMenu; objectName: "deckProjectMenu"
        ShapeMenuItem { objectName: "deckNewProject"; icon.source: "qrc:/qt/qml/Deck/Desktop/icons/add.svg"; icon.color: Theme.text; text: qsTr("New project…"); enabled: !window.documents.openingProject; onTriggered: window.startProject("blank") }
        ShapeMenuItem { objectName: "deckNewChatProject"; icon.source: "qrc:/qt/qml/Deck/Desktop/icons/sparkle.svg"; icon.color: Theme.text; text: qsTr("Create with chat…"); enabled: !window.documents.openingProject && !window.projectWorkActive; onTriggered: window.startProject("chat") }
        ShapeMenuItem { objectName: "deckOpenProject"; icon.source: "qrc:/qt/qml/Deck/Desktop/icons/folder.svg"; icon.color: Theme.text; text: qsTr("Open project…"); enabled: !window.documents.openingProject; onTriggered: window.showProjects() }
        ShapeMenuItem { objectName: "deckCloseProject"; icon.source: "qrc:/qt/qml/Deck/Desktop/icons/close.svg"; text: qsTr("Close project"); visible: window.backend.projectOpen; enabled: window.canCloseProject; onTriggered: window.closeDocument() }
        ShapeMenuItem { objectName: "deckImportTemplate"; text: qsTr("Create from template…"); enabled: !window.documents.importingTemplate && !window.documents.openingProject; onTriggered: window.openTemplateFile() }
        ShapeMenuSeparator {}
        ShapeMenuItem { objectName: "deckProjectSettingsAction"; icon.source: "qrc:/qt/qml/Deck/Desktop/icons/sliders-horizontal.svg"; text: qsTr("Project settings…"); enabled: window.backend.projectOpen && !cards.versionSaving; onTriggered: cards.openProjectSettings() }
        ShapeMenuSeparator {}
        ShapeMenuItem { objectName: "deckSettings"; icon.source: "qrc:/qt/qml/Deck/Desktop/icons/settings.svg"; icon.color: Theme.text; text: qsTr("Deck preferences…"); onTriggered: settingsDialog.open() }
    }
    ShapeMenu {
        id: setsMenu
        objectName: "deckCardSetMenu"
        title: qsTr("Switch card set")
        implicitWidth: 280
        Instantiator {
            model: cards.savedKits.slice(1)
            delegate: ShapeMenuItem {
                required property var modelData
                objectName: "deckCardSetOption-" + modelData.id
                text: modelData.name
                checkable: true
                checked: modelData.id === window.cardKit.draft.artifact_id
                onTriggered: if (modelData.id !== window.cardKit.draft.artifact_id) cards.selectKit(modelData.id)
            }
            onObjectAdded: (index, object) => setsMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => setsMenu.removeItem(object)
        }
        ShapeMenuSeparator { visible: cards.savedKits.length > 1 }
        ShapeMenuItem { objectName: "cardKitNew"; icon.source: "qrc:/qt/qml/Deck/Desktop/icons/add.svg"; text: qsTr("New card set"); onTriggered: cards.newKit() }
    }
    ShapeMenu {
        popupType: Popup.Item
        id: moreMenu; objectName: "deckMoreMenu"
        ShapeMenuItem { objectName: "cardKitExport"; icon.source: "qrc:/qt/qml/Deck/Desktop/icons/export.svg"; icon.color: Theme.text; text: qsTr("Export card files…"); enabled: !cards.dirty && window.cardKit.canExport; onTriggered: cards.exportAcceptedFiles() }
        ShapeMenuItem { objectName: "deckExportTemplate"; icon.source: "qrc:/qt/qml/Deck/Desktop/icons/export.svg"; text: qsTr("Export template sources…"); visible: !!cards.frontTemplate; onTriggered: window.openTemplateOutput(exportTemplateFile) }
        ShapeMenuSeparator {}
        ShapeMenuItem { objectName: "cardKitReview"; icon.source: "qrc:/qt/qml/Deck/Desktop/icons/search.svg"; icon.color: Theme.text; text: qsTr("Check cards"); enabled: !cards.versionSaving && !window.cardKit.reviewing && !window.documents.openingProject; onTriggered: cards.checkCards() }
        ShapeMenuSeparator {}
        ShapeMenuItem { objectName: "cardKitCopyDraft"; icon.source: "qrc:/qt/qml/Deck/Desktop/icons/duplicate.svg"; icon.color: Theme.text; text: qsTr("Copy complete draft"); onTriggered: window.cardKit.copyDraft(cards.composition) }
        ShapeMenuItem { objectName: "cardKitReloadDraft"; icon.source: "qrc:/qt/qml/Deck/Desktop/icons/back.svg"; icon.color: Theme.text; text: qsTr("Reload saved draft…"); enabled: !cards.versionSaving; onTriggered: cards.requestReloadDraft() }
    }
    ColumnLayout {
        anchors.fill: parent; spacing: 0
        RowLayout {
            Layout.fillWidth: true; Layout.margins: 10
            visible: !projectsDialog.visible && !newProjectDialog.visible && documentError.text.length > 0
            Label {
                id: documentError
                Layout.fillWidth: true
                text: [window.projectOpenError, window.documents.templateErrorDetail].filter(value => value.length).join("\n")
                textFormat: Text.PlainText; color: Theme.danger; wrapMode: Text.Wrap
            }
            ShapeIconButton {
                visible: window.projectOpenError.length > 0
                buttonSize: Theme.compactControlHeight; iconSize: 14
                source: "qrc:/qt/qml/Deck/Desktop/icons/close.svg"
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
            conversationStore: window.conversationStore
            codexChatShortcutText: codexChatShortcut.nativeText
            chatReturnSends: chatSettings.chatReturnSends
            autoSaveVersions: window.preferences.autoSaveVersions
            autoSavePaused: settingsDialog.visible || window.documents.openingProject
            assistant: window.assistant
            layoutPresets: window.layoutPresets
            assistantLanguage: window.preferences.languageMode === "zh_CN" || (window.preferences.languageMode === "system" && Qt.locale().name.startsWith("zh")) ? "zh_CN" : "en"
            onAssistantSettingsRequested: settingsDialog.open()
            onCodexSettingsRequested: window.showCodexSettings()
            onProjectsRequested: window.showProjects()
            onNewChatProjectRequested: window.startProject("chat")
            onOpenChatProjectRequested: window.showProjects(true)
            onCopyProjectPathRequested: window.documents.copyText(window.backend.bundlePath)
            onReplaceTemplateRequested: window.openTemplateOutput(replaceTemplateFile)
            onExportTemplateRequested: window.openTemplateOutput(exportTemplateFile)
        }
        Rectangle {
            id: welcomePage
            objectName: "deckWelcomePage"
            visible: !window.backend.projectOpen
            Layout.fillWidth: true; Layout.fillHeight: true
            color: Theme.effectiveDark ? Theme.window : Theme.chrome
            ColumnLayout {
                anchors.centerIn: parent
                width: Math.max(0, Math.min(782, welcomePage.width - 80))
                height: implicitHeight
                spacing: 22
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    Rectangle {
                        Layout.preferredWidth: 42; Layout.preferredHeight: 42
                        Layout.alignment: Qt.AlignVCenter
                        radius: Theme.controlRadius
                        color: Theme.surfaceSubtle
                        ShapeIcon {
                            anchors.centerIn: parent
                            size: 24; color: Theme.text
                            source: "qrc:/qt/qml/Deck/Desktop/icons/duplicate.svg"
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true; spacing: 1
                        Label {
                            objectName: "deckWelcomeWordmark"
                            Layout.fillWidth: true
                            text: "Deck"; color: Theme.text
                            font.pixelSize: Theme.fontDisplay; font.weight: Font.DemiBold
                        }
                        Label {
                            Layout.fillWidth: true; text: qsTr("Card editor & printing")
                            font.pixelSize: Theme.fontEditor; color: Theme.muted
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 24
                    ColumnLayout {
                        id: welcomeActions
                        Layout.fillWidth: true; Layout.minimumWidth: 0; Layout.preferredWidth: 352
                        Layout.alignment: Qt.AlignTop
                        spacing: 8
                        WelcomeTile {
                            objectName: "deckWelcomeChat"
                            primary: true
                            iconSource: "qrc:/qt/qml/Deck/Desktop/icons/sparkle.svg"
                            text: qsTr("Create with chat…")
                            subtitle: qsTr("Start with a brief for your card set")
                            enabled: !window.documents.openingProject && !window.projectWorkActive
                            onClicked: window.startProject("chat")
                        }
                        WelcomeTile {
                            objectName: "deckWelcomeOpen"
                            iconSource: "qrc:/qt/qml/Deck/Desktop/icons/folder.svg"
                            text: qsTr("Open project…")
                            subtitle: qsTr("Local .deck project folder")
                            enabled: !window.documents.openingProject
                            onClicked: openFolder.choose(true)
                        }
                        Label {
                            Layout.fillWidth: true; Layout.leftMargin: 8; Layout.topMargin: 7
                            text: qsTr("Create manually"); font.pixelSize: Theme.fontSection
                            font.weight: Font.Medium; color: Theme.muted
                        }
                        GridLayout {
                            Layout.fillWidth: true
                            columns: 2; uniformCellWidths: true
                            columnSpacing: 4; rowSpacing: 4
                            enabled: !window.documents.openingProject
                            WelcomeAction { objectName: "deckWelcomeNew"; iconSource: "qrc:/qt/qml/Deck/Desktop/icons/add.svg"; text: qsTr("Blank project…"); onClicked: window.startProject("blank") }
                            WelcomeAction { objectName: "deckWelcomeImages"; iconSource: "qrc:/qt/qml/Deck/Desktop/icons/image.svg"; text: qsTr("From images…"); onClicked: window.startProject("images") }
                            WelcomeAction { objectName: "deckWelcomeList"; iconSource: "qrc:/qt/qml/Deck/Desktop/icons/edit.svg"; text: qsTr("From a list…"); onClicked: window.startProject("list") }
                            WelcomeAction { objectName: "deckWelcomeTemplate"; iconSource: "qrc:/qt/qml/Deck/Desktop/icons/layout.svg"; text: qsTr("From template…"); onClicked: window.openTemplateFile() }
                        }
                    }
                    Rectangle {
                        objectName: "deckWelcomeRecentPanel"
                        Layout.fillWidth: true; Layout.minimumWidth: 0; Layout.preferredWidth: 406
                        Layout.preferredHeight: Math.max(welcomeActions.implicitHeight,
                            60 + Math.min(recentProjects.count, 5) * 48)
                        Layout.alignment: Qt.AlignTop
                        radius: Theme.panelRadius; border.color: Theme.border
                        color: Theme.panelRaised
                        ColumnLayout {
                            anchors.fill: parent; anchors.margins: 12
                            spacing: 6
                            RowLayout {
                                Layout.fillWidth: true; Layout.leftMargin: 8; Layout.rightMargin: 8
                                Layout.preferredHeight: 22
                                spacing: 7
                                ShapeIcon {
                                    Layout.alignment: Qt.AlignVCenter
                                    size: 15; color: Theme.muted
                                    source: "qrc:/qt/qml/Deck/Desktop/icons/clock.svg"
                                }
                                Label {
                                    objectName: "deckWelcomeRecentHeading"
                                    Layout.fillWidth: true; text: qsTr("Recent projects")
                                    font.pixelSize: Theme.fontEditor; font.weight: Font.DemiBold; color: Theme.text
                                }
                            }
                            Rectangle {
                                Layout.fillWidth: true; Layout.leftMargin: 8; Layout.rightMargin: 8
                                implicitHeight: 1; color: Theme.border
                            }
                            Item {
                                Layout.fillWidth: true; Layout.fillHeight: true
                                ListView {
                                    id: recentProjects
                                    objectName: "deckWelcomeRecent"
                                    anchors.fill: parent; clip: true; spacing: 2
                                    boundsBehavior: Flickable.StopAtBounds
                                    model: window.documents.recentProjects
                                    delegate: RecentProjectRow {
                                        required property string modelData
                                        path: modelData; width: Math.max(0, ListView.view.width - 6)
                                        onOpenRequested: window.requestDocument(window.documents.localProjectUrl(path))
                                    }
                                    ScrollBar.vertical: ScrollBar { width: 6 }
                                }
                                Label {
                                    anchors.centerIn: parent; visible: recentProjects.count === 0
                                    text: qsTr("No recent projects"); font.pixelSize: Theme.fontBody; color: Theme.muted
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    ProjectDialog {
        id: newProjectDialog
        objectName: "deckNewProjectDialog"
        parent: Overlay.overlay; anchors.centerIn: parent; width: Math.min(520, parent.width - 40)
        modal: true
        canDismiss: !window.documents.importingTemplate
        closePolicy: window.documents.importingTemplate ? Popup.NoAutoClose : Popup.CloseOnEscape
        title: templateSource.toString().length ? qsTr("Create a template project")
            : startMode === "images" ? qsTr("New project from images")
            : startMode === "list" ? qsTr("New project from a list")
            : startMode === "chat" ? qsTr("Create a project with chat")
            : qsTr("New Deck project")
        onAboutToShow: window.documents.clearError()
        onOpened: newName.forceActiveFocus()
        onClosed: { templateSource = ""; startMode = ""; newBrief.text = "" }
        property url folder: window.documents.defaultProjectFolder
        property url templateSource: ""
        property string startMode: ""
        contentItem: ColumnLayout {
            spacing: Theme.spaceLg
            ColumnLayout {
                Layout.fillWidth: true; spacing: 6
                Label { text: qsTr("Project name"); color: Theme.text; font.pixelSize: Theme.fontBody; font.weight: Font.DemiBold }
                ShapeTextField {
                    id: newName; objectName: "deckProjectName"
                    Layout.fillWidth: true; Layout.preferredHeight: 36
                    font.pixelSize: Theme.fontEditor
                    placeholderText: qsTr("Project name"); Accessible.name: placeholderText
                    enabled: !window.documents.importingTemplate
                }
            }
            ColumnLayout {
                Layout.fillWidth: true; spacing: 6
                Label { text: qsTr("Save location"); color: Theme.text; font.pixelSize: Theme.fontBody; font.weight: Font.DemiBold }
                RowLayout {
                    Layout.fillWidth: true; spacing: 10
                    Label {
                        Layout.fillWidth: true; textFormat: Text.PlainText; color: Theme.text
                        font.pixelSize: Theme.fontBody; elide: Text.ElideLeft
                        text: window.documents.displayPath(newProjectDialog.folder)
                    }
                    ShapeButton { Layout.preferredHeight: 36; text: qsTr("Choose project folder…"); enabled: !window.documents.importingTemplate; onClicked: newFolder.open() }
                }
            }
            ColumnLayout {
                visible: newProjectDialog.templateSource.toString().length > 0
                Layout.fillWidth: true; spacing: 6
                Label { text: qsTr("Template source"); color: Theme.text; font.pixelSize: Theme.fontBody; font.weight: Font.DemiBold }
                Label {
                    Layout.fillWidth: true; textFormat: Text.PlainText; color: Theme.text
                    font.pixelSize: Theme.fontBody; elide: Text.ElideLeft
                    text: window.documents.displayPath(newProjectDialog.templateSource)
                }
            }
            ColumnLayout {
                visible: newProjectDialog.startMode === "chat"
                Layout.fillWidth: true; spacing: 6
                Label { text: qsTr("What would you like to create?"); color: Theme.text; font.pixelSize: Theme.fontBody; font.weight: Font.DemiBold }
                ScrollView {
                    Layout.fillWidth: true; Layout.preferredHeight: 112
                    ShapeTextArea {
                        id: newBrief
                        objectName: "deckProjectBrief"
                        placeholderText: qsTr("Describe the card set you want to make…")
                        Accessible.name: placeholderText
                    }
                }
            }
            Label { Layout.fillWidth: true; visible: text.length > 0; text: [window.documents.error, window.documents.templateErrorDetail].filter(value => value.length).join("\n"); textFormat: Text.PlainText; color: Theme.danger; wrapMode: Text.WordWrap }
        }
        footer: Item {
            implicitHeight: 60
            Rectangle { width: parent.width; height: 1; color: Theme.border }
            RowLayout {
                anchors.right: parent.right; anchors.rightMargin: newProjectDialog.rightPadding
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spaceSm
                ShapeButton { Layout.preferredHeight: 36; text: qsTr("Cancel"); enabled: !window.documents.importingTemplate; onClicked: newProjectDialog.close() }
                ShapeButton { objectName: "deckCreateProject"; Layout.preferredHeight: 36; text: newProjectDialog.startMode === "chat" ? qsTr("Create and open chat") : qsTr("Create project"); primary: true; busy: window.documents.importingTemplate; enabled: !window.documents.importingTemplate && newName.text.trim().length > 0 && newProjectDialog.folder.toString().length > 0
                    onClicked: {
                        if (!cards.flush()) return
                        const mode = newProjectDialog.startMode
                        const brief = newBrief.text
                        if (newProjectDialog.templateSource.toString().length) {
                            window.documents.importTemplate(newProjectDialog.templateSource, newProjectDialog.folder, newName.text)
                            return
                        } else {
                            if (!window.documents.createProject(newProjectDialog.folder, newName.text)) return
                            cards.openWorkspace("")
                        }
                        newProjectDialog.close()
                        if (mode === "images") Qt.callLater(cards.beginCardImages)
                        if (mode === "list") Qt.callLater(cards.openCardList)
                        if (mode === "chat") {
                            const identity = cards.menuIdentity(false)
                            Qt.callLater(() => cards.beginChatProject(identity, brief))
                        }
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
        objectName: "deckOpenFolder"
        title: qsTr("Open a Deck project folder")
        property bool openedFromWelcome: false
        function choose(fromWelcome) {
            openedFromWelcome = fromWelcome
            if (fromWelcome) {
                window.projectOpenNotice = ""
                window.documents.clearError()
            }
            open()
        }
        onAccepted: {
            const direct = openedFromWelcome
            openedFromWelcome = false
            if ((direct && welcomePage.visible && !projectsDialog.visible) || (!direct && projectsDialog.opened))
                window.requestDocument(selectedFolder)
        }
        onRejected: openedFromWelcome = false
    }
    ProjectDialog {
        id: projectsDialog
        objectName: "deckProjectsDialog"
        parent: Overlay.overlay; anchors.centerIn: parent; width: Math.min(600, parent.width - 40); height: Math.min(480, parent.height - 40)
        modal: true; title: qsTr("Open a Deck project")
        dialogIconSource: "qrc:/qt/qml/Deck/Desktop/icons/folder.svg"
        property bool openChatAfterSelection: false
        onAboutToShow: { window.projectOpenNotice = ""; window.documents.clearError() }
        onAboutToHide: { window.documents.cancelOpenProject(); openChatAfterSelection = false }
        contentItem: ColumnLayout {
            spacing: Theme.spaceMd
            ShapeButton {
                objectName: "deckChooseProjectFolder"
                expanded: true; alignContentLeft: true; Layout.preferredHeight: 36
                iconSource: "qrc:/qt/qml/Deck/Desktop/icons/folder.svg"
                text: qsTr("Choose a project folder…")
                enabled: !window.documents.openingProject; onClicked: openFolder.choose(false)
            }
            ProjectOpenProgress { objectName: "deckProjectPickerPending"; visible: window.documents.openingProject }
            Label {
                objectName: "deckProjectOpenError"
                Layout.fillWidth: true
                visible: text.length > 0
                text: window.projectOpenError; textFormat: Text.PlainText
                color: Theme.danger; wrapMode: Text.Wrap
            }
            Label {
                Layout.fillWidth: true; text: qsTr("Recent projects")
                color: Theme.text; font.pixelSize: Theme.fontEditor; font.weight: Font.DemiBold
            }
            Item {
                Layout.fillWidth: true; Layout.fillHeight: true
                ListView {
                    id: pickerRecent
                    objectName: "deckPickerRecent"
                    anchors.fill: parent; clip: true
                    spacing: 2; boundsBehavior: Flickable.StopAtBounds
                    model: window.documents.recentProjects
                    delegate: RecentProjectRow {
                        required property string modelData
                        path: modelData; width: Math.max(0, ListView.view.width - 6)
                        onOpenRequested: window.requestDocument(window.documents.localProjectUrl(path))
                    }
                    ScrollBar.vertical: ScrollBar { width: 6 }
                }
                Label {
                    anchors.centerIn: parent; visible: pickerRecent.count === 0
                    text: qsTr("No recent projects"); font.pixelSize: Theme.fontBody; color: Theme.muted
                }
            }
        }
        footer: Item {
            implicitHeight: 60
            Rectangle { width: parent.width; height: 1; color: Theme.border }
            ShapeButton {
                anchors.right: parent.right; anchors.rightMargin: projectsDialog.rightPadding
                anchors.verticalCenter: parent.verticalCenter
                height: 36; text: qsTr("Close"); onClicked: projectsDialog.close()
            }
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
                SectionHeading { text: qsTr("Saving") }
                ShapeCheckBox {
                    objectName: "deckAutoSaveVersions"
                    Layout.columnSpan: 3
                    text: qsTr("Automatically save card versions")
                    checked: window.preferences.autoSaveVersions
                    onToggled: window.preferences.autoSaveVersions = checked
                }
                SettingsNote {
                    Layout.columnSpan: 3
                    text: qsTr("Save the current card set as a version after you pause editing.")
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
    FileDialog { id: codexExecutable; title: qsTr("Choose the Codex CLI executable"); onAccepted: window.selectCodexExecutable(selectedFile) }
    FileDialog { id: inferCredential; title: qsTr("Choose Deck's Infer Runtime credential file"); onAccepted: if (window.assistant.setCredentialFile(selectedFile)) window.assistant.probe() }
}
