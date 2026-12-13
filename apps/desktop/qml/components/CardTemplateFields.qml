pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Shape.Desktop
import "CardListImport.js" as CardListImport

ColumnLayout {
    id: root
    objectName: "cardTemplateFields"
    required property var template
    required property var card
    required property var colors
    required property string identity
    required property var savePalette
    property string error: ""
    readonly property var palettes: template.palettes || ({})
    readonly property var names: Object.keys(palettes)
    signal textEdited(string slot, string value)
    signal paletteSelected(string name)
    spacing: 8

    function valueIn(object, key) {
        return object && Object.prototype.hasOwnProperty.call(object, key) ? object[key] : ""
    }
    function fieldLabel(slot) {
        switch (slot) {
        case "number": return qsTr("Card number")
        case "name-cn": return qsTr("Chinese name")
        case "name-en": return qsTr("English name")
        case "stage": return qsTr("Stage")
        case "attacks": return qsTr("Special moves")
        default: return slot === (root.template.bindings || {}).title ? qsTr("Title") : slot
        }
    }
    function editPalette() {
        paletteDialog.targetIdentity = identity
        paletteName.text = card.palette || ""
        paletteDialog.swatches = JSON.parse(JSON.stringify(valueIn(palettes, card.palette) || {}))
        paletteDialog.open()
    }
    onIdentityChanged: if (paletteDialog.opened) paletteDialog.close()

    Label { text: qsTr("Palette"); color: Theme.textSoft; font.pixelSize: 11; font.weight: Font.DemiBold }
    RowLayout {
        Layout.fillWidth: true
        ShapeComboBox {
            objectName: "cardTemplatePalette"
            Layout.fillWidth: true
            model: [qsTr("Template colors")].concat(root.names)
            selectedIndex: root.names.indexOf(root.card.palette) + 1
            onActivated: index => root.paletteSelected(index ? root.names[index - 1] : "")
        }
        ShapeButton {
            objectName: "cardTemplateEditPalette"
            text: root.card.palette ? qsTr("Edit palette…") : qsTr("New palette…")
            enabled: root.colors.length > 0
            onClicked: root.editPalette()
        }
    }
    Repeater {
        model: root.template.bindings ? root.template.bindings.text : []
        delegate: ColumnLayout {
            id: field
            required property string modelData
            Layout.fillWidth: true; spacing: 4
            Label { text: root.fieldLabel(field.modelData); textFormat: Text.PlainText; color: Theme.textSoft; font.pixelSize: 11 }
            ShapeTextField {
                objectName: "cardTemplateField-" + field.modelData
                Layout.fillWidth: true
                maximumLength: 2048
                Accessible.name: root.fieldLabel(field.modelData)
                text: root.valueIn(root.card.template_fields, field.modelData)
                onTextEdited: root.textEdited(field.modelData, text)
            }
        }
    }
    ShapeDialog {
        id: paletteDialog
        objectName: "cardTemplatePaletteDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(460, parent.width - 40)
        height: Math.min(510, parent.height - 40)
        modal: true
        property string targetIdentity: ""
        property var swatches: ({})
        readonly property bool validSwatches: Object.values(swatches).every(color => /^#[0-9a-fA-F]{6}$/.test(color))
        title: qsTr("Shared palette")
        contentItem: ColumnLayout {
            spacing: 12
            ShapeTextField {
                id: paletteName
                objectName: "cardTemplatePaletteName"
                Layout.fillWidth: true
                maximumLength: 64
                placeholderText: qsTr("Palette name")
            }
            ScrollView {
                id: swatchScroll
                Layout.fillWidth: true; Layout.fillHeight: true
                contentWidth: availableWidth; clip: true
                ColumnLayout {
                    width: swatchScroll.availableWidth
                    Repeater {
                        model: root.colors
                        delegate: RowLayout {
                            id: swatch
                            required property string modelData
                            readonly property string current: root.valueIn(paletteDialog.swatches, modelData)
                            Layout.fillWidth: true
                            Rectangle { implicitWidth: 18; implicitHeight: 18; radius: 3; color: swatch.modelData; border.color: Theme.borderStrong }
                            Label { text: swatch.modelData; color: Theme.muted }
                            ShapeTextField {
                                objectName: "cardTemplateSwatch-" + swatch.modelData
                                Layout.fillWidth: true
                                text: swatch.current; placeholderText: swatch.modelData
                                maximumLength: 7
                                onTextEdited: {
                                    const next = JSON.parse(JSON.stringify(paletteDialog.swatches))
                                    if (text.length) next[swatch.modelData] = text
                                    else delete next[swatch.modelData]
                                    paletteDialog.swatches = next
                                }
                            }
                            Rectangle {
                                implicitWidth: 18; implicitHeight: 18; radius: 3; border.color: Theme.borderStrong
                                color: /^#[0-9a-fA-F]{6}$/.test(swatch.current) ? swatch.current : swatch.modelData
                            }
                        }
                    }
                }
            }
            Label { visible: root.error.length > 0; Layout.fillWidth: true; text: root.error; textFormat: Text.PlainText; wrapMode: Text.WordWrap; color: Theme.danger }
            RowLayout {
                Layout.fillWidth: true
                ShapeButton { text: qsTr("Cancel"); onClicked: paletteDialog.close() }
                Item { Layout.fillWidth: true }
                ShapeButton {
                    objectName: "cardTemplateSavePalette"
                    text: qsTr("Save palette")
                    primary: true
                    enabled: paletteName.text.trim().length > 0 && CardListImport.utf8Length(paletteName.text.trim()) <= 64
                        && paletteDialog.validSwatches && paletteDialog.targetIdentity === root.identity
                    onClicked: {
                        if (root.savePalette(paletteName.text.trim(), paletteDialog.swatches, paletteDialog.targetIdentity))
                            paletteDialog.close()
                    }
                }
            }
        }
    }
}
