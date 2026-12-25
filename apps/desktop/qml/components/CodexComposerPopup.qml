pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Effects
import Deck.Desktop

Popup {
    id: root
    required property Item trigger
    property real anchorRight: trigger.width
    property real maximumWidth: 280
    parent: trigger
    popupType: Popup.Item
    modal: true
    dim: false
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    width: Math.min(280, maximumWidth)
    x: anchorRight - width
    y: -height - 4
    padding: 10
    topPadding: 9
    bottomPadding: 9
    margins: 8
    background: Item {
        RectangularShadow {
            anchors.fill: parent
            radius: 15
            blur: 17
            offset: Qt.vector2d(0, 4)
            color: Theme.shadow
        }
        Rectangle {
            anchors.fill: parent
            radius: 15
            color: Theme.panelRaised
            border.color: Theme.border
        }
    }
}
