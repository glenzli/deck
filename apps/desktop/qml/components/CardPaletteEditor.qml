pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Shape.Desktop
import "CardListImport.js" as CardListImport
import "CardPalette.js" as Palette

ShapeDialog {
    id: root
    objectName: "cardTemplatePaletteDialog"
    required property var colors
    required property var cards
    required property string accentSource
    required property string activeIdentity
    required property var savePalette
    property string error: ""
    property string targetIdentity: ""
    property var swatches: ({})
    property bool advanced: false
    property string pendingTheme: ""
    property int session: 0
    property int samplingSession: -1
    property int colorSession: -1
    property string colorSource: ""
    readonly property bool useCompactPicker: Qt.platform.os === "osx"
    readonly property bool sampling: screenPicker.active && samplingSession === session
    readonly property var previewSources: Palette.relatedSources(colors, accentSource).slice(0, 8)
    readonly property string themeColor: Palette.effectiveColor(swatches, accentSource)
    readonly property bool tooManyReplacements: Object.keys(swatches).length > Palette.replacementLimit
    readonly property int sourceColumnWidth: 100
    readonly property int matchingCards: opened && paletteName.text.trim().length
        ? cards.filter(card => card.palette === paletteName.text.trim()).length : 0

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(480, parent.width - 40)
    height: Math.min(implicitHeight, parent.height - 40)
    spacing: 10
    modal: true
    title: qsTr("Shared palette")
    closePolicy: Popup.CloseOnEscape
    opacity: sampling ? 0 : 1
    Overlay.modal: Rectangle { color: root.sampling ? "transparent" : Theme.shadow }

    function openFor(name, palette) {
        session += 1
        targetIdentity = activeIdentity
        paletteName.text = name
        swatches = Object.assign({}, palette)
        pendingTheme = ""
        advanced = false
        open()
    }
    function chooseTheme(value) {
        const hex = Palette.normalize(value)
        if (!hex || !accentSource) return
        const generated = Palette.generate(colors, accentSource, hex, swatches)
        if (!generated) {
            pendingTheme = hex
            advanced = true
            return
        }
        pendingTheme = ""
        swatches = generated
    }
    function editSwatch(source, input) {
        const hex = Palette.normalize(input)
        const next = Object.assign({}, swatches)
        if (!input.trim() || hex === source) delete next[source]
        else next[source] = hex || input
        swatches = next
        if (pendingTheme) chooseTheme(pendingTheme)
    }
    function openColorDialog(button, source = "") {
        colorSource = source
        colorSession = session
        const color = source ? Palette.effectiveColor(swatches, source) : themeColor
        if (useCompactPicker) {
            compactPicker.parent = button
            compactPicker.selectedColor = color
            compactPicker.open()
        } else {
            colorDialog.selectedColor = color
            colorDialog.open()
        }
    }
    function useColor(color) {
        if (!opened || colorSession !== session || targetIdentity !== activeIdentity) return
        const hex = Palette.colorToHex(color)
        if (colorSource) editSwatch(colorSource, hex)
        else chooseTheme(hex)
    }
    onActiveIdentityChanged: if (visible && targetIdentity !== activeIdentity) close()
    onClosed: {
        samplingSession = -1
        colorSession = -1
        compactPicker.close()
        colorDialog.close()
    }

    ScreenColorPicker {
        id: screenPicker
        onSampled: hex => {
            if (root.opened && root.samplingSession === root.session && root.targetIdentity === root.activeIdentity)
                root.chooseTheme(hex)
        }
    }
    CardColorPicker {
        id: compactPicker
        objectName: root.useCompactPicker ? "deckPaletteColorDialog" : ""
        onAccepted: root.useColor(selectedColor)
    }
    ColorDialog {
        id: colorDialog
        objectName: root.useCompactPicker ? "" : "deckPaletteColorDialog"
        parentWindow: root.parent.Window.window
        options: ColorDialog.DontUseNativeDialog
        Component.onCompleted: if ("popupType" in colorDialog) colorDialog.popupType = Popup.Item
        title: root.colorSource ? qsTr("Choose a replacement color") : qsTr("Choose a theme color")
        onAccepted: root.useColor(selectedColor)
    }

    contentItem: ColumnLayout {
        spacing: 10
        ShapeTextField {
            id: paletteName
            objectName: "cardTemplatePaletteName"
            Layout.fillWidth: true
            maximumLength: 64
            placeholderText: qsTr("Palette name")
            Accessible.name: placeholderText
        }
        Label {
            objectName: "cardTemplatePaletteScope"
            Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.muted; font.pixelSize: Theme.fontSection
            text: root.matchingCards > 0 ? qsTr("Updates all cards using this palette (%1).").arg(root.matchingCards)
                : qsTr("A new palette applies to the current card.")
        }
        Label {
            Layout.topMargin: 6
            text: qsTr("Theme color"); font.weight: Font.DemiBold; color: Theme.text
        }
        Flow {
            Layout.fillWidth: true
            spacing: 8
            ShapeButton {
                id: themeSwatch
                objectName: "deckPaletteChooseColor"
                width: Theme.controlHeight; height: Theme.controlHeight
                Accessible.name: qsTr("Choose color…")
                ToolTip.visible: hovered || visualFocus; ToolTip.delay: 400; ToolTip.text: Accessible.name
                onClicked: root.openColorDialog(themeSwatch)
                Rectangle {
                    anchors.fill: parent; anchors.margins: 2
                    radius: Theme.compactControlRadius - 1
                    color: root.themeColor || Theme.control
                    ShapeIcon {
                        anchors.centerIn: parent; size: 15
                        source: "../../icons/edit.svg"
                        color: root.themeColor && Palette.tone(root.themeColor).lightness < 0.55 ? "white" : "#202B38"
                    }
                }
            }
            ShapeTextField {
                id: themeField
                objectName: "deckPaletteThemeColor"
                width: 96; maximumLength: 7
                text: root.themeColor
                Accessible.name: qsTr("Theme color")
                onTextEdited: root.chooseTheme(text)
            }
            ShapeButton {
                objectName: "deckPalettePickScreen"
                visible: screenPicker.available
                enabled: !screenPicker.active
                quiet: true; text: qsTr("Pick from screen")
                onClicked: {
                    root.samplingSession = root.session
                    screenPicker.start()
                }
            }
        }
        Label {
            Layout.fillWidth: true
            text: qsTr("Changing the theme color also updates matching shades and pale accents.")
            wrapMode: Text.WordWrap; font.pixelSize: Theme.fontSection; color: Theme.muted
        }
        RowLayout {
            Layout.fillWidth: true; spacing: 3
            Repeater {
                model: root.previewSources
                delegate: Rectangle {
                    required property string modelData
                    Layout.fillWidth: true
                    implicitHeight: 14; radius: 3; border.color: Theme.border
                    color: Palette.effectiveColor(root.swatches, modelData)
                }
            }
        }
        ShapeDisclosure {
            objectName: "deckPaletteAdvanced"
            disclosed: root.advanced; text: qsTr("Advanced colors")
            onClicked: root.advanced = !root.advanced
        }
        Label {
            Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.warning
            visible: root.tooManyReplacements || root.pendingTheme.length > 0
            text: qsTr("Clear a replacement in Advanced colors. A palette can replace up to %1 colors.").arg(Palette.replacementLimit)
        }
        ColumnLayout {
            visible: root.advanced
            Layout.fillWidth: true; Layout.fillHeight: true; spacing: 6
            RowLayout {
                Layout.fillWidth: true; Layout.rightMargin: 10; spacing: 8
                Label {
                    Layout.preferredWidth: root.sourceColumnWidth; Layout.fillWidth: false
                    text: qsTr("Template color"); color: Theme.muted; font.pixelSize: Theme.fontSection
                }
                Label { Layout.fillWidth: true; text: qsTr("Replacement"); color: Theme.muted; font.pixelSize: Theme.fontSection }
            }
            ListView {
                id: swatchList
                Layout.fillWidth: true; Layout.fillHeight: true
                Layout.minimumHeight: Math.min(72, Layout.preferredHeight)
                Layout.preferredHeight: Math.max(0, Math.min(210, count * (Theme.controlHeight + spacing) - spacing))
                clip: true; spacing: 5
                model: root.advanced ? root.colors : []
                ScrollBar.vertical: ScrollBar {}
                delegate: RowLayout {
                    id: swatch
                    required property string modelData
                    width: swatchList.width - 10; spacing: 8
                    RowLayout {
                        Layout.preferredWidth: root.sourceColumnWidth; Layout.fillWidth: false
                        spacing: 8
                        Rectangle { implicitWidth: 18; implicitHeight: 18; radius: 3; color: swatch.modelData; border.color: Theme.borderStrong }
                        Label { Layout.fillWidth: true; text: swatch.modelData; color: Theme.muted }
                    }
                    ShapeTextField {
                        objectName: "cardTemplateSwatch-" + swatch.modelData
                        Layout.fillWidth: true; maximumLength: 7
                        leftPadding: 9
                        text: root.swatches[swatch.modelData] || swatch.modelData
                        Accessible.name: qsTr("Replacement for %1").arg(swatch.modelData)
                        onTextEdited: root.editSwatch(swatch.modelData, text)
                    }
                    ShapeButton {
                        id: replacementSwatch
                        objectName: "cardTemplatePickSwatch-" + swatch.modelData
                        Layout.preferredWidth: Theme.controlHeight; Layout.fillWidth: false
                        Accessible.name: qsTr("Choose replacement for %1").arg(swatch.modelData)
                        ToolTip.visible: hovered; ToolTip.delay: 450; ToolTip.text: Accessible.name
                        onClicked: root.openColorDialog(replacementSwatch, swatch.modelData)
                        Rectangle {
                            anchors.centerIn: parent
                            width: 18; height: 18; radius: 3
                            color: Palette.effectiveColor(root.swatches, swatch.modelData)
                            border.color: Theme.borderStrong
                        }
                    }
                }
            }
        }
        Label { visible: root.error.length > 0; Layout.fillWidth: true; text: root.error; textFormat: Text.PlainText; wrapMode: Text.WordWrap; color: Theme.danger }
        RowLayout {
            Layout.fillWidth: true
            ShapeButton { text: qsTr("Cancel"); onClicked: root.close() }
            Item { Layout.fillWidth: true }
            ShapeButton {
                objectName: "cardTemplateSavePalette"
                text: qsTr("Save palette")
                primary: true
                enabled: paletteName.text.trim().length > 0 && CardListImport.utf8Length(paletteName.text.trim()) <= 64
                    && Palette.normalize(themeField.text).length > 0
                        && !root.tooManyReplacements && !root.pendingTheme.length
                    && Object.values(root.swatches).every(value => Palette.normalize(value).length > 0)
                    && root.targetIdentity === root.activeIdentity
                onClicked: {
                    if (root.savePalette(paletteName.text.trim(), root.swatches, root.targetIdentity)) root.close()
                }
            }
        }
    }
}
