import QtQuick
import QtQuick.Controls
import Deck.Desktop

Dialog {
    id: control
    padding: 18
    spacing: 16
    font.pixelSize: Theme.fontBody
    palette.window: Theme.panelRaised
    palette.windowText: Theme.text
    palette.text: Theme.text
    palette.button: Theme.buttonSurface
    palette.buttonText: Theme.text
    palette.base: Theme.control
    palette.highlight: Theme.accent
    palette.highlightedText: Theme.accentText
    background: Rectangle {
        radius: Theme.panelRadius
        color: Theme.panelRaised
        border.color: Theme.border
    }
    header: Label {
        visible: control.title.length > 0
        text: control.title
        color: Theme.text
        font.pixelSize: Theme.fontTitle
        font.weight: Font.DemiBold
        leftPadding: 18
        rightPadding: 18
        topPadding: 18
        bottomPadding: 4
        elide: Text.ElideRight
    }
    Overlay.modal: Rectangle { color: Theme.shadow }
}
