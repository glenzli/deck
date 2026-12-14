pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Shape.Desktop

Popup {
    id: picker
    property color selectedColor: "#808080"
    property real hue: 0
    signal accepted()

    popupType: Popup.Item
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: parent ? parent.height + 5 : 0
    width: 232
    margins: 10; padding: 10
    modal: true; dim: false; focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
    background: Rectangle { radius: Theme.panelRadius; color: Theme.panelRaised; border.color: Theme.borderStrong }

    onSelectedColorChanged: if (selectedColor.hsvHue >= 0) hue = selectedColor.hsvHue
    onOpened: spectrum.forceActiveFocus()

    function choose(saturation, brightness) {
        selectedColor = Qt.hsva(hue, Math.max(0, Math.min(1, saturation)),
            Math.max(0, Math.min(1, brightness)), 1)
    }
    function accept() {
        if (!opened) return
        close()
        accepted()
    }

    contentItem: ColumnLayout {
        spacing: 8
        Rectangle {
            id: spectrum
            objectName: "deckColorSpectrum"
            Layout.fillWidth: true; Layout.preferredHeight: 112
            color: Qt.hsva(picker.hue, 1, 1, 1)
            activeFocusOnTab: true
            Accessible.name: qsTr("Saturation and brightness")
            Keys.onPressed: event => {
                let saturation = picker.selectedColor.hsvSaturation
                let brightness = picker.selectedColor.hsvValue
                switch (event.key) {
                case Qt.Key_Left: saturation -= 0.02; break
                case Qt.Key_Right: saturation += 0.02; break
                case Qt.Key_Up: brightness += 0.02; break
                case Qt.Key_Down: brightness -= 0.02; break
                default: return
                }
                picker.choose(saturation, brightness)
                event.accepted = true
            }
            Rectangle {
                anchors.fill: parent
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: "white" }
                    GradientStop { position: 1; color: "#00FFFFFF" }
                }
            }
            Rectangle {
                anchors.fill: parent
                gradient: Gradient {
                    GradientStop { position: 0; color: "#00000000" }
                    GradientStop { position: 1; color: "black" }
                }
            }
            Rectangle {
                anchors.fill: parent; color: "transparent"
                border.color: spectrum.activeFocus ? Theme.focusRing : Theme.border
            }
            Rectangle {
                width: 11; height: 11; radius: 6
                x: picker.selectedColor.hsvSaturation * (spectrum.width - width)
                y: (1 - picker.selectedColor.hsvValue) * (spectrum.height - height)
                color: picker.selectedColor; border.color: "white"; border.width: 2
            }
            MouseArea {
                anchors.fill: parent; cursorShape: Qt.CrossCursor
                onPressed: mouse => {
                    spectrum.forceActiveFocus(Qt.MouseFocusReason)
                    picker.choose(mouse.x / width, 1 - mouse.y / height)
                }
                onPositionChanged: mouse => { if (pressed) picker.choose(mouse.x / width, 1 - mouse.y / height) }
            }
        }
        Slider {
            id: hueSlider
            Layout.fillWidth: true
            implicitHeight: 20; leftPadding: 0; rightPadding: 0
            value: picker.hue
            Accessible.name: qsTr("Hue")
            onMoved: {
                picker.hue = value
                picker.choose(picker.selectedColor.hsvSaturation, picker.selectedColor.hsvValue)
            }
            background: Rectangle {
                x: hueSlider.leftPadding; y: (hueSlider.height - height) / 2
                width: hueSlider.availableWidth; height: 8; radius: 4
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: "#FF0000" }
                    GradientStop { position: 1 / 6; color: "#FFFF00" }
                    GradientStop { position: 2 / 6; color: "#00FF00" }
                    GradientStop { position: 3 / 6; color: "#00FFFF" }
                    GradientStop { position: 4 / 6; color: "#0000FF" }
                    GradientStop { position: 5 / 6; color: "#FF00FF" }
                    GradientStop { position: 1; color: "#FF0000" }
                }
            }
            handle: Rectangle {
                x: hueSlider.leftPadding + hueSlider.visualPosition * (hueSlider.availableWidth - width)
                y: (hueSlider.height - height) / 2
                width: 13; height: 13; radius: 7
                color: Qt.hsva(picker.hue, 1, 1, 1)
                border.width: 2; border.color: hueSlider.visualFocus ? Theme.focusRing : "white"
            }
        }
        RowLayout {
            Layout.fillWidth: true; spacing: 5
            Rectangle { implicitWidth: 18; implicitHeight: 18; radius: 4; color: picker.selectedColor; border.color: Theme.borderStrong }
            Item { Layout.fillWidth: true }
            ShapeButton { compact: true; quiet: true; text: qsTr("Cancel"); onClicked: picker.close() }
            ShapeButton { compact: true; primary: true; text: qsTr("Apply"); onClicked: picker.accept() }
        }
    }
}
