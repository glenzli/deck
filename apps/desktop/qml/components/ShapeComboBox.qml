pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Shape.Desktop

ComboBox {
    id: control
    // Keep the caller's semantic selection when translated labels rebuild the model.
    property int selectedIndex: 0
    property int minimumPopupWidth: 0
    function restoreSelection() { currentIndex = count > 0 ? Math.max(0, Math.min(selectedIndex, count - 1)) : -1 }
    onSelectedIndexChanged: restoreSelection()
    onModelChanged: Qt.callLater(control.restoreSelection)
    onCountChanged: Qt.callLater(control.restoreSelection)
    Component.onCompleted: restoreSelection()
    implicitHeight: Theme.controlHeight
    implicitWidth: 160
    font.pixelSize: Theme.fontBody
    leftPadding: 11
    rightPadding: 30
    hoverEnabled: true
    contentItem: Text {
        text: control.displayText
        textFormat: Text.PlainText
        font: control.font
        color: control.enabled ? Theme.text : Theme.disabled
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    indicator: Text {
        x: control.width - width - 11
        y: (control.height - height) / 2 - 2
        text: "⌄"
        color: Theme.muted
        font.pixelSize: 16
    }
    background: Rectangle {
        radius: Theme.controlRadius
        color: control.down ? Theme.controlPressed : control.hovered ? Theme.raisedHover : Theme.control
        border.color: control.activeFocus ? Theme.focusRing : Theme.border
    }
    delegate: ItemDelegate {
        id: option
        required property int index
        width: control.popup.availableWidth
        implicitHeight: Theme.controlHeight
        highlighted: control.highlightedIndex === index
        ToolTip.visible: hovered && optionText.truncated
        ToolTip.text: optionText.text
        ToolTip.delay: 500
        contentItem: Text {
            id: optionText
            text: control.textAt(option.index)
            textFormat: Text.PlainText
            color: option.highlighted ? Theme.accentSelectionText : Theme.text
            font.pixelSize: Theme.fontBody
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        background: Rectangle {
            radius: Theme.compactControlRadius
            color: option.highlighted ? Theme.accentSoft : "transparent"
        }
    }
    popup: Popup {
        y: control.height + 4
        width: Math.max(control.width, control.minimumPopupWidth)
        padding: 4
        implicitHeight: Math.min(300, contentItem.implicitHeight + 8)
        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: control.popup.visible ? control.delegateModel : null
            currentIndex: control.highlightedIndex
            ScrollIndicator.vertical: ScrollIndicator {}
        }
        background: Rectangle {
            radius: Theme.controlRadius
            color: Theme.panelRaised
            border.color: Theme.borderStrong
        }
    }
}
