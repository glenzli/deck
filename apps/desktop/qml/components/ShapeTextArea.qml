import QtQuick
import QtQuick.Controls
import Deck.Desktop

TextArea {
    id: control
    font.pixelSize: Theme.fontEditor
    color: enabled ? Theme.text : Theme.disabled
    placeholderTextColor: Theme.textPlaceholder
    selectionColor: Theme.accentSoft
    selectedTextColor: Theme.text
    selectByMouse: true
    wrapMode: TextEdit.Wrap
    padding: 10
    background: Rectangle {
        radius: Theme.controlRadius
        color: control.enabled ? Theme.control : Theme.controlQuiet
        border.color: control.activeFocus ? Theme.focusRing : Theme.border
    }
}
