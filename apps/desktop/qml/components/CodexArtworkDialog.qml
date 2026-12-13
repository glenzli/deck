pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Window
import Shape.Desktop

ShapeDialog {
    id: root
    objectName: "deckCodexArtworkDialog"
    required property CodexArtworkController codex
    required property var generate
    required property var applyCandidate
    property string cardId: ""
    property string cardTitle: ""
    property string currentSource: ""
    property size canvasSize: Qt.size(750, 1050)
    property url reference: ""
    property bool showIllustration: false
    signal settingsRequested()

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(850, parent.width - 44)
    height: Math.min(695, parent.height - 44)
    title: qsTr("Generate artwork with Codex")
    modal: true
    closePolicy: Popup.NoAutoClose
    function openFor(id, name, brief, source, size) {
        if (codex.busy) return false
        codex.discard()
        cardId = id; cardTitle = name; currentSource = source; canvasSize = size
        prompt.text = brief; prompt.cursorPosition = 0
        reference = ""; showIllustration = false
        open()
        return true
    }
    onClosed: { referenceFile.close(); codex.discard(); currentSource = "" }

    component ReviewFace: ColumnLayout {
        id: face
        required property string label
        required property url source
        required property size canvasSize
        property bool showsCard: true
        Layout.fillWidth: true; Layout.preferredWidth: 1; Layout.fillHeight: true; spacing: 6
        Label { Layout.fillWidth: true; text: face.label; color: Theme.text; font.weight: Font.DemiBold }
        Rectangle {
            id: well
            Layout.fillWidth: true; Layout.fillHeight: true
            color: Theme.canvas; border.color: Theme.border; radius: 8
            Image {
                anchors.fill: parent; anchors.margins: 10
                readonly property real scaleToFit: Math.min(width / face.canvasSize.width,
                    height / face.canvasSize.height) * Screen.devicePixelRatio
                source: face.source
                sourceSize: face.showsCard ? Qt.size(Math.max(1, Math.ceil(face.canvasSize.width * scaleToFit)),
                    Math.max(1, Math.ceil(face.canvasSize.height * scaleToFit))) : Qt.size(0, 0)
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                cache: false
            }
            Label { anchors.centerIn: parent; visible: !face.source.toString().length; text: qsTr("Preview unavailable"); color: Theme.muted }
        }
    }
    FileDialog {
        id: referenceFile
        title: qsTr("Choose an image reference")
        nameFilters: [qsTr("Images (*.png *.jpg *.jpeg)")]
        onAccepted: root.reference = selectedFile
    }
    contentItem: ColumnLayout {
        spacing: 12
        Label { Layout.fillWidth: true; text: root.cardTitle; textFormat: Text.PlainText; font.pixelSize: 17; font.weight: Font.DemiBold; color: Theme.text; elide: Text.ElideRight }
        ColumnLayout {
            visible: !root.codex.ready
            Layout.fillWidth: true; Layout.fillHeight: true; spacing: 10
            Label { Layout.fillWidth: true; text: qsTr("Image prompt"); color: Theme.textSoft }
            ShapeTextEditor {
                id: prompt
                objectName: "deckCodexPrompt"
                Layout.fillWidth: true; Layout.fillHeight: true
                Accessible.name: qsTr("Image prompt")
                readOnly: root.codex.busy
                wrapMode: TextEdit.Wrap; textFormat: TextEdit.PlainText
            }
            RowLayout {
                Layout.fillWidth: true
                ShapeButton {
                    objectName: "deckCodexChooseReference"
                    iconSource: "../../icons/image.svg"
                    text: root.reference.toString().length ? qsTr("Change reference…") : qsTr("Add reference…")
                    enabled: !root.codex.busy; onClicked: referenceFile.open()
                }
                Label { Layout.fillWidth: true; text: decodeURIComponent(root.reference.toString().split("/").pop()); textFormat: Text.PlainText; color: Theme.muted; elide: Text.ElideMiddle }
                ShapeIconButton {
                    visible: root.reference.toString().length > 0; enabled: !root.codex.busy
                    source: "../../icons/close.svg"; toolTipText: qsTr("Remove reference"); onClicked: root.reference = ""
                }
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Codex receives this prompt and any reference you select. Generation uses your Codex sign-in and may use your image quota.")
                color: Theme.muted; wrapMode: Text.WordWrap
            }
            RowLayout {
                visible: root.codex.executable.length === 0
                Layout.fillWidth: true
                Label { Layout.fillWidth: true; text: qsTr("Codex CLI is needed to generate artwork."); color: Theme.warning; wrapMode: Text.WordWrap }
                ShapeButton { text: qsTr("Deck settings…"); onClicked: root.settingsRequested() }
            }
        }
        RowLayout {
            visible: root.codex.ready
            Layout.fillWidth: true; Layout.fillHeight: true; spacing: 12
            ReviewFace { label: qsTr("Current card"); source: root.currentSource; canvasSize: root.canvasSize }
            ReviewFace {
                label: root.showIllustration ? qsTr("Original illustration") : qsTr("Candidate card")
                source: root.showIllustration ? root.codex.imageSource : root.codex.cardSource
                canvasSize: root.canvasSize; showsCard: !root.showIllustration
            }
        }
        Label {
            objectName: "deckCodexStatus"
            Layout.fillWidth: true; visible: text.length > 0
            text: root.codex.error || root.codex.status
            textFormat: Text.PlainText; color: root.codex.error.length ? Theme.danger : Theme.muted; wrapMode: Text.WordWrap
        }
        RowLayout {
            Layout.fillWidth: true; spacing: 8
            ShapeButton {
                objectName: "deckCodexClose"; text: qsTr("Close"); quiet: true
                enabled: !root.codex.busy; onClicked: root.close()
            }
            ShapeButton {
                visible: root.codex.ready
                text: root.showIllustration ? qsTr("Show card crop") : qsTr("Show uncropped image")
                onClicked: root.showIllustration = !root.showIllustration
            }
            Item { Layout.fillWidth: true }
            ShapeButton {
                objectName: "deckCodexCancel"; visible: root.codex.busy
                text: qsTr("Cancel generation"); onClicked: root.codex.cancel()
            }
            ShapeButton {
                objectName: "deckCodexGenerate"; visible: !root.codex.ready
                primary: true; busy: root.codex.busy; text: qsTr("Generate image")
                enabled: !root.codex.busy && root.codex.executable.length > 0 && prompt.text.trim().length > 0
                onClicked: root.generate(root.cardId, prompt.text, root.reference)
            }
            ShapeButton {
                objectName: "deckCodexApply"; visible: root.codex.ready
                primary: true; text: qsTr("Use in this draft")
                enabled: root.codex.canApply
                onClicked: if (root.applyCandidate()) root.close()
            }
        }
    }
}
