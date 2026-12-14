import QtQuick
import Shape.Desktop

ShapeButton {
    property bool disclosed: false

    quiet: true
    compact: true
    alignContentLeft: true
    iconSource: "../../icons/chevron-down.svg"
    iconSize: 12
    iconRotation: disclosed ? 0 : -90
    Accessible.checkable: true
    Accessible.checked: disclosed
}
