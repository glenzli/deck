pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Deck.Desktop
import "CardListImport.js" as CardListImport
import "CardPalette.js" as Palette

ColumnLayout {
    id: root
    objectName: "cardTemplateFields"
    required property var template
    required property var card
    required property var cards
    required property var colors
    required property var visibilityRules
    required property string identity
    required property var savePalette
    property string error: ""
    readonly property var palettes: template.palettes || ({})
    readonly property var names: Object.keys(palettes)
    readonly property string templateVersion: JSON.stringify(template.source || null)
    property string cachedColorVersion: ""
    property var cachedSourceColors: []
    readonly property var sourceColors: cachedColorVersion === templateVersion ? cachedSourceColors : []
    readonly property string accentSource: Palette.accentSource(sourceColors)
    readonly property string paletteLabel: card.palette || qsTr("Template colors")
    readonly property string paletteColor: Palette.effectiveColor(valueIn(palettes, card.palette), accentSource)
    readonly property string fieldKey: JSON.stringify((template.bindings || {}).text || [])
    readonly property var fields: JSON.parse(fieldKey)
    readonly property string visibilityKey: JSON.stringify(visibilityRules || [])
    readonly property var stableVisibilityRules: JSON.parse(visibilityKey)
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
        case "attribute": return qsTr("Attribute")
        case "stage": return qsTr("Stage")
        case "attacks": return qsTr("Special moves")
        default:
            if (slot === (root.template.bindings || {}).title) return qsTr("Title")
            return slot === "note" ? qsTr("Note") : slot
        }
    }
    function choicesFor(slot) {
        const rule = stableVisibilityRules.find(rule => rule.field === slot)
        return rule ? rule.cases.map(option => option.value) : []
    }
    function textError(value) {
        const bytes = CardListImport.utf8Length(value)
        if (bytes < 0 || /[\u0000-\u001f\u007f-\u009f]/.test(value))
            return qsTr("Remove unsupported characters to save this field.")
        return bytes > 2048 ? qsTr("Shorten this field to 2,048 bytes to save it.") : ""
    }
    function editPalette(expectedIdentity) {
        if (expectedIdentity !== identity || !sourceColors.length) return
        paletteDialog.openFor(card.palette || "", valueIn(palettes, card.palette) || ({}))
    }
    function rememberSourceColors() {
        // The SVG's color slots survive edits to card text, artwork and palette mappings.
        if (!template.source || !colors.length) return
        cachedSourceColors = colors
        cachedColorVersion = templateVersion
    }
    onColorsChanged: rememberSourceColors()
    Component.onCompleted: rememberSourceColors()
    onIdentityChanged: if (palettePicker.visible) palettePicker.close()
    onTemplateVersionChanged: if (paletteDialog && paletteDialog.visible) paletteDialog.close()

    RowLayout {
        Layout.fillWidth: true
        Label { Layout.fillWidth: true; text: qsTr("Palette"); color: Theme.textSoft; font.pixelSize: Theme.fontSection; font.weight: Font.DemiBold }
        ShapeButton {
            id: paletteChip
            objectName: "cardTemplatePalette"
            compact: true; quiet: true; selected: palettePicker.visible
            Accessible.name: qsTr("Choose palette")
            Accessible.description: root.paletteLabel
            ToolTip.visible: (hovered || visualFocus) && !palettePicker.visible
            ToolTip.text: root.paletteColor ? root.paletteLabel + "  " + root.paletteColor : root.paletteLabel
            onClicked: {
                if (palettePicker.visible) palettePicker.close()
                else palettePicker.openForCurrentCard()
            }
            Rectangle {
                anchors.centerIn: parent
                width: 19; height: 19; radius: 4
                color: root.paletteColor || Theme.control
                border.color: Theme.borderStrong
            }
        }
    }
    Repeater {
        model: root.fields
        delegate: ColumnLayout {
            id: field
            required property string modelData
            readonly property var choices: root.choicesFor(modelData)
            Layout.fillWidth: true; spacing: 4
            Label { text: root.fieldLabel(field.modelData); textFormat: Text.PlainText; color: Theme.textSoft; font.pixelSize: Theme.fontSection }
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                ShapeTextField {
                    id: input
                    objectName: "cardTemplateField-" + field.modelData
                    Layout.fillWidth: true
                    Accessible.name: root.fieldLabel(field.modelData)
                    Accessible.description: fieldError.text
                    text: root.valueIn(root.card.template_fields, field.modelData)
                    onTextEdited: root.textEdited(field.modelData, text)
                }
                ShapeIconButton {
                    id: choiceButton
                    objectName: "cardTemplateChoices-" + field.modelData
                    visible: field.choices.length > 0
                    enabled: root.identity.length > 0
                    selected: choicePicker.visible
                    readonly property bool pickerOpened: choicePicker.opened
                    source: "../../icons/chevron-down.svg"
                    buttonSize: input.implicitHeight
                    toolTipText: qsTr("Choose a field value")
                    onClicked: {
                        choicePicker.targetIdentity = root.identity
                        choicePicker.open()
                    }
                }
            }
            Popup {
                id: choicePicker
                objectName: "cardTemplateChoiceMenu-" + field.modelData
                parent: choiceButton
                popupType: Popup.Item
                x: choiceButton.width - width; y: choiceButton.height + 4
                width: 236; padding: 6; margins: 8
                focus: true
                closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
                background: Rectangle { radius: Theme.panelRadius; color: Theme.panelRaised; border.color: Theme.borderStrong }
                property string targetIdentity: ""
                function choose(value) {
                    if (targetIdentity === root.identity) root.textEdited(field.modelData, value)
                    close()
                }
                onOpened: {
                    choiceList.currentIndex = Math.max(0, field.choices.indexOf(input.text))
                    choiceList.forceActiveFocus()
                }
                Connections {
                    target: root
                    function onIdentityChanged() { if (choicePicker.visible) choicePicker.close() }
                }
                contentItem: ListView {
                    id: choiceList
                    implicitHeight: Math.max(1, Math.min(6, count)) * (Theme.compactControlHeight + spacing)
                    model: field.choices
                    clip: true; spacing: 2
                    keyNavigationEnabled: true
                    ScrollBar.vertical: ScrollBar {}
                    Keys.onReturnPressed: if (currentIndex >= 0) choicePicker.choose(field.choices[currentIndex])
                    Keys.onEnterPressed: if (currentIndex >= 0) choicePicker.choose(field.choices[currentIndex])
                    delegate: ItemDelegate {
                        id: choice
                        required property string modelData
                        objectName: "cardTemplateChoice-" + field.modelData + "-" + choice.modelData
                        width: ListView.view.width
                        implicitHeight: Theme.compactControlHeight
                        highlighted: choice.ListView.isCurrentItem || input.text === choice.modelData
                        text: choice.modelData === "" ? qsTr("Empty") : choice.modelData
                        Accessible.name: text
                        contentItem: RowLayout {
                            spacing: 9
                            Label {
                                Layout.preferredWidth: 18
                                text: input.text === choice.modelData ? "✓" : ""
                                color: Theme.text
                            }
                            Label {
                                Layout.fillWidth: true
                                text: choice.text; textFormat: Text.PlainText
                                font: choice.font; color: Theme.text; elide: Text.ElideRight
                            }
                        }
                        background: Rectangle {
                            radius: Theme.compactControlRadius
                            color: choice.highlighted ? Theme.accentSoft : choice.hovered || choice.visualFocus ? Theme.surfaceSubtle : "transparent"
                        }
                        onClicked: choicePicker.choose(choice.modelData)
                    }
                }
            }
            Label {
                id: fieldError
                objectName: "cardTemplateFieldError-" + field.modelData
                Layout.fillWidth: true
                visible: text.length > 0
                text: root.textError(input.text)
                color: Theme.danger
                font.pixelSize: Theme.fontSection
                wrapMode: Text.WordWrap
            }
        }
    }
    CardPaletteEditor {
        id: paletteDialog
        colors: root.sourceColors
        cards: root.cards
        accentSource: root.accentSource
        activeIdentity: root.identity
        savePalette: root.savePalette
        error: root.error
    }
    Popup {
        id: palettePicker
        objectName: "deckPalettePicker"
        parent: paletteChip
        popupType: Popup.Item
        x: paletteChip.width - width; y: paletteChip.height + 4
        width: 248; padding: 8; margins: 10
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        background: Rectangle { radius: Theme.panelRadius; color: Theme.panelRaised; border.color: Theme.borderStrong }
        property string targetIdentity: ""
        readonly property var rows: {
            if (!visible) return []
            const selected = root.card.palette || ""
            const query = paletteSearch.text.trim().toLocaleLowerCase()
            return [""].concat(root.names).map(name => ({
                name,
                title: name || qsTr("Template colors"),
                color: Palette.effectiveColor(root.valueIn(root.palettes, name), root.accentSource),
                selected: name === selected
            })).filter(row => row.title.toLocaleLowerCase().includes(query)
                || row.color.toLocaleLowerCase().includes(query))
              .sort((a, b) => Number(b.selected) - Number(a.selected))
        }
        function openForCurrentCard() {
            targetIdentity = root.identity
            paletteSearch.clear()
            open()
        }
        function choose(row) {
            if (!row || targetIdentity !== root.identity) return
            root.paletteSelected(row.name)
            close()
        }
        onOpened: paletteSearch.forceActiveFocus()
        contentItem: ColumnLayout {
            spacing: 8
            ShapeTextField {
                id: paletteSearch
                objectName: "deckPaletteSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("Search palettes…")
                Accessible.name: placeholderText
                onAccepted: if (palettePicker.rows.length === 1) palettePicker.choose(palettePicker.rows[0])
            }
            ListView {
                id: paletteList
                objectName: "deckPaletteList"
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(1, Math.min(6, count)) * (Theme.compactControlHeight + spacing)
                clip: true; spacing: 2
                model: palettePicker.rows
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    id: entry
                    required property var modelData
                    width: ListView.view.width
                    implicitHeight: Theme.compactControlHeight
                    highlighted: modelData.selected
                    Accessible.name: modelData.title
                    onClicked: palettePicker.choose(modelData)
                    background: Rectangle {
                        radius: Theme.compactControlRadius
                        color: entry.highlighted ? Theme.accentSoft
                            : entry.hovered || entry.visualFocus ? Theme.surfaceSubtle : "transparent"
                    }
                    contentItem: RowLayout {
                        spacing: 10
                        Rectangle {
                            implicitWidth: 15; implicitHeight: 15; radius: 3
                            color: entry.modelData.color || Theme.control; border.color: Theme.borderStrong
                        }
                        Label {
                            Layout.fillWidth: true; text: entry.modelData.title; textFormat: Text.PlainText
                            elide: Text.ElideRight; color: Theme.text; font.pixelSize: Theme.fontBody
                        }
                        Label { text: entry.modelData.color; color: Theme.muted; font.pixelSize: Theme.fontMeta }
                    }
                }
                Label {
                    anchors.centerIn: parent; visible: paletteList.count === 0
                    text: qsTr("No matching palettes"); color: Theme.muted
                }
            }
            ShapeButton {
                objectName: "cardTemplateEditPalette"
                Layout.fillWidth: true; expanded: true; compact: true; quiet: true; alignContentLeft: true
                iconSource: "../../icons/edit.svg"; iconSize: 15
                text: root.card.palette ? qsTr("Edit palette…") : qsTr("New palette…")
                enabled: root.sourceColors.length > 0
                onClicked: {
                    palettePicker.close()
                    Qt.callLater(root.editPalette, palettePicker.targetIdentity)
                }
            }
        }
    }
}
