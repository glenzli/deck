import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Shape.Desktop

Button {
    id: control

    property bool primary: highlighted
    property bool selected: false
    property bool quiet: false
    property bool busy: false
    property url iconSource
    property url trailingIconSource
    property int iconSize: Theme.compactIconSize
    property real iconRotation: 0
    property bool expanded: false
    property bool compact: false
    property bool alignContentLeft: false

    // Action buttons use their content width; grouped navigation opts into equal widths.
    Layout.fillWidth: expanded
    Layout.maximumWidth: expanded ? 65535 : implicitWidth
    Layout.alignment: Qt.AlignLeft

    implicitHeight: compact ? Theme.compactControlHeight : Theme.controlHeight
    implicitWidth: Math.max(text.length > 0 && !quiet ? 58 : implicitHeight,
                            buttonContent.implicitWidth + leftPadding + rightPadding)
    leftPadding: compact ? 8 : 10
    rightPadding: leftPadding
    focusPolicy: Qt.StrongFocus
    hoverEnabled: enabled
    ToolTip.visible: buttonLabel.truncated && (hovered || visualFocus) && !down
    ToolTip.delay: 500
    ToolTip.text: text

    background: Rectangle {
        radius: Theme.controlRadius
        border.width: control.primary || control.quiet ? 0 : 1
        border.color: control.selected ? Theme.accentBorder : Theme.buttonBorder
        color: {
            if (!control.enabled) {
                return control.quiet ? Theme.transparent : Theme.controlQuiet
            }
            if (control.primary) {
                return control.down ? Theme.accentPressed
                                    : control.hovered ? Theme.accentHover : Theme.accent
            }
            if (control.selected) {
                return Theme.accentSoft
            }
            if (control.quiet) {
                return control.down ? Theme.buttonGhostPressed
                                    : control.hovered ? Theme.buttonGhostHover
                                                      : Theme.transparent
            }
            return control.down ? Theme.buttonPressedSurface
                                : control.hovered ? Theme.buttonHoverSurface
                                                  : Theme.buttonSurface
        }

        Rectangle {
            anchors.fill: parent
            anchors.margins: -2
            radius: parent.radius + 2
            color: "transparent"
            border.width: control.visualFocus ? 1 : 0
            border.color: Theme.focusRing
        }
    }

    contentItem: Item {
        implicitWidth: buttonContent.implicitWidth
        implicitHeight: buttonContent.implicitHeight
        clip: true

        RowLayout {
            id: buttonContent
            opacity: control.busy ? 0 : 1
            anchors.verticalCenter: parent.verticalCenter
            x: control.alignContentLeft ? 0 : Math.round((parent.width - width) / 2)
            width: Math.min(parent.width, implicitWidth)
            spacing: 6

            ShapeIcon {
                Layout.alignment: Qt.AlignVCenter
                visible: control.iconSource.toString().length > 0
                source: control.iconSource
                size: control.iconSize
                rotation: control.iconRotation
                color: !control.enabled ? Theme.disabled
                                        : control.primary ? Theme.accentText
                                                          : control.selected ? Theme.accent
                                                                             : Theme.textSoft
            }

            Text {
                id: buttonLabel
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                visible: control.text.length > 0
                text: control.text
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: !control.enabled ? Theme.disabled
                                        : control.primary ? Theme.accentText
                                                          : control.selected ? Theme.accent
                                                                             : Theme.textSoft
                font.pixelSize: control.compact ? Theme.fontSection : Theme.fontBody
                font.weight: control.primary || control.selected ? Font.Medium : Font.Normal
                verticalAlignment: Text.AlignVCenter
            }

            ShapeIcon {
                Layout.alignment: Qt.AlignVCenter
                visible: control.trailingIconSource.toString().length > 0
                source: control.trailingIconSource
                size: 12
                color: control.enabled ? Theme.muted : Theme.disabled
            }
        }
        BusyIndicator {
            anchors.centerIn: parent
            width: 20
            height: 20
            visible: control.busy
            running: control.busy
        }
    }
}
