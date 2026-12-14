pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Effects
import QtQuick.Layouts
import Shape.Desktop

Button {
    id: root
    objectName: "deckCodexChatModel"
    required property CodexChatController chat
    property bool showHiddenModels: false
    property real popupRightOffset: 0

    readonly property var models: Array.from(chat.models)
    readonly property var visibleModels: models.filter(entry =>
        showHiddenModels || !entry.hidden || entry.model === chat.model)
    readonly property var selectedModel: models.find(entry => entry.model === chat.model)
    readonly property bool hiddenModelsAvailable: models.some(entry => entry.hidden)
    readonly property var effortChoices: Array.from(chat.efforts)
    readonly property int effortIndex: effortChoices.indexOf(chat.effort)
    readonly property string modelLabel: selectedModel ? displayName(selectedModel) : qsTr("Model")
    readonly property string effortLabel: effortName(chat.effort)
    readonly property bool loading: chat.loadingModels
    readonly property string loadingLabel: qsTr("Loading models…")
    readonly property color blue: Theme.effectiveDark ? "#80b5ff" : "#2667c8"

    text: loading ? loadingLabel : (effortLabel.length ? modelLabel + " " + effortLabel : modelLabel)
    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    implicitHeight: Theme.controlHeight
    leftPadding: Theme.spaceSm
    rightPadding: Theme.spaceSm
    topPadding: 0
    bottomPadding: 0
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    Accessible.name: qsTr("Model and reasoning effort")
    Accessible.description: text
    onClicked: picker.open()
    onEnabledChanged: if (!enabled && picker) closePopup()

    function closePopup() { picker.close() }
    function displayName(entry) {
        return entry.displayName.replace(/^(GPT-\d+(?:\.\d+)*)-([A-Za-z][A-Za-z0-9]*)$/, "$1 $2")
    }
    function effortName(value) {
        switch (value) {
        case "none": return qsTr("None")
        case "minimal": return qsTr("Minimal")
        case "low": return qsTr("Low")
        case "medium": return qsTr("Medium")
        case "high": return qsTr("High")
        case "xhigh": return qsTr("Extra high")
        case "max": return "Max"
        case "ultra": return qsTr("Ultra")
        default: return value.length ? value.charAt(0).toLocaleUpperCase() + value.slice(1) : ""
        }
    }
    function chooseEffort(index) {
        if (enabled && index >= 0 && index < effortChoices.length)
            chat.selectEffort(effortChoices[index])
    }

    contentItem: Item {
        implicitWidth: Math.max(modelContents.implicitWidth, loadingContents.implicitWidth)
        implicitHeight: Math.max(modelContents.implicitHeight, loadingContents.implicitHeight)

        RowLayout {
            id: modelContents
            anchors.centerIn: parent
            width: Math.min(implicitWidth, parent.width)
            spacing: Theme.spaceXs
            visible: !root.loading
            Text {
                id: modelText
                objectName: "deckCodexChatModelLabel"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: root.modelLabel
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: root.enabled ? Theme.text : Theme.disabled
                font.pixelSize: Theme.fontBody
            }
            Text {
                id: effortText
                objectName: "deckCodexChatEffortLabel"
                visible: text.length > 0
                Layout.maximumWidth: 78
                text: root.effortLabel
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: root.enabled ? Theme.muted : Theme.disabled
                font.pixelSize: Theme.fontBody
            }
        }
        RowLayout {
            id: loadingContents
            anchors.centerIn: parent
            width: Math.min(implicitWidth, parent.width)
            spacing: Theme.spaceXs
            visible: root.loading
            BusyIndicator {
                objectName: "deckCodexChatModelsBusy"
                Layout.preferredWidth: 16
                Layout.preferredHeight: 16
                padding: 0
                palette.dark: root.blue
                running: visible
                Accessible.ignored: true
            }
            Text {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: root.loadingLabel
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.textSoft
                font.pixelSize: Theme.fontBody
            }
        }
    }
    background: Rectangle {
        radius: Theme.controlRadius
        color: root.down || picker.visible ? Theme.buttonGhostPressed
            : root.hovered ? Theme.buttonGhostHover : "transparent"
        border.width: root.visualFocus ? 1 : 0
        border.color: Theme.focusRing
    }
    ToolTip {
        visible: root.hovered && !root.loading && !picker.visible && (modelText.truncated || effortText.truncated)
        delay: 500
        contentItem: Label {
            text: root.text
            textFormat: Text.PlainText
            color: Theme.text
        }
        background: Rectangle {
            radius: Theme.controlRadius
            color: Theme.panelRaised
            border.color: Theme.border
        }
    }

    Popup {
        id: picker
        objectName: "deckCodexChatModelPopup"
        parent: root
        popupType: Popup.Item
        modal: true
        dim: false
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        x: root.width + root.popupRightOffset - width
        y: -height - Theme.spaceSm
        width: 258
        padding: Theme.spaceMd
        topPadding: browsing ? padding : 6
        bottomPadding: topPadding
        margins: 8
        implicitHeight: topPadding + bottomPadding
            + (browsing ? modelPage.implicitHeight : effortPage.implicitHeight)

        property bool browsing: false

        function showEffort() {
            browsing = false
            if (slider.enabled) slider.forceActiveFocus(Qt.OtherFocusReason)
            else browseButton.forceActiveFocus(Qt.OtherFocusReason)
        }
        function browseModels() {
            browsing = true
            const selected = root.visibleModels.findIndex(entry => entry.model === root.chat.model)
            modelList.currentIndex = Math.max(0, selected)
            modelList.forceActiveFocus(Qt.OtherFocusReason)
            Qt.callLater(() => {
                if (picker.visible && browsing)
                    modelList.positionViewAtIndex(modelList.currentIndex, ListView.Contain)
            })
        }
        function chooseModel(entry) {
            if (!root.enabled || !entry) return
            root.chat.selectModel(entry.model)
            showEffort()
        }

        onOpened: showEffort()
        onClosed: browsing = false

        background: Item {
            RectangularShadow {
                anchors.fill: parent
                radius: 16
                blur: 18
                offset: Qt.vector2d(0, 5)
                color: Theme.shadow
            }
            Rectangle {
                anchors.fill: parent
                radius: 16
                color: Theme.panelRaised
                border.color: Theme.border
            }
        }

        contentItem: Item {
            ColumnLayout {
                id: effortPage
                anchors.fill: parent
                visible: !picker.browsing
                spacing: 2

                Item {
                    Layout.fillWidth: true
                    implicitHeight: Theme.compactControlHeight
                    visible: root.effortChoices.length > 0
                    Label {
                        anchors.centerIn: parent
                        width: Math.max(0, parent.width - 2 * reset.width)
                        text: slider.pressed && slider.enabled
                            ? root.effortName(root.effortChoices[Math.round(slider.position * slider.to)])
                            : root.effortLabel
                        textFormat: Text.PlainText
                        horizontalAlignment: Text.AlignHCenter
                        elide: Text.ElideRight
                        color: root.blue
                        font.pixelSize: Theme.fontBody
                        font.weight: Font.DemiBold
                    }
                    ShapeIconButton {
                        id: reset
                        objectName: "deckCodexChatResetEffort"
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        visible: root.chat.canResetEffort
                        source: "../../icons/rotate-ccw.svg"
                        iconSize: 15
                        buttonSize: Theme.compactControlHeight
                        toolTipText: qsTr("Reset to default effort")
                        onClicked: {
                            root.chat.resetEffort()
                            picker.showEffort()
                        }
                    }
                }
                Button {
                    id: browseButton
                    objectName: "deckCodexChatBrowseModels"
                    Layout.alignment: Qt.AlignHCenter
                    Layout.maximumWidth: picker.availableWidth
                    implicitHeight: Theme.compactControlHeight
                    leftPadding: Theme.spaceSm
                    rightPadding: Theme.spaceSm
                    topPadding: 0
                    bottomPadding: 0
                    text: root.modelLabel
                    hoverEnabled: true
                    focusPolicy: Qt.StrongFocus
                    Accessible.name: qsTr("Choose model")
                    Accessible.description: text
                    onClicked: picker.browseModels()
                    contentItem: RowLayout {
                        spacing: 2
                        Label {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: browseButton.text
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            color: Theme.muted
                            font.pixelSize: Theme.fontSection
                        }
                        ShapeIcon {
                            source: "../../icons/chevron-right.svg"
                            size: 12
                            color: Theme.muted
                        }
                    }
                    background: Rectangle {
                        radius: Theme.compactControlRadius
                        color: browseButton.down ? Theme.buttonGhostPressed
                            : browseButton.hovered ? Theme.buttonGhostHover : "transparent"
                        border.width: browseButton.visualFocus ? 1 : 0
                        border.color: Theme.focusRing
                    }
                }
                Slider {
                    id: slider
                    objectName: "deckCodexChatEffort"
                    Layout.fillWidth: true
                    implicitHeight: Theme.compactControlHeight
                    padding: 0
                    visible: root.effortChoices.length > 1
                    enabled: visible
                    focusPolicy: Qt.StrongFocus
                    from: 0
                    to: Math.max(1, root.effortChoices.length - 1)
                    stepSize: 1
                    value: Math.max(0, root.effortIndex)
                    live: false
                    snapMode: Slider.SnapAlways
                    readonly property int knobSize: 22
                    readonly property real travel: Math.max(0, availableWidth - knobSize)

                    Accessible.name: qsTr("Reasoning effort · %1").arg(root.effortLabel)
                    Accessible.onIncreaseAction: root.chooseEffort(root.effortIndex + 1)
                    Accessible.onDecreaseAction: root.chooseEffort(root.effortIndex - 1)
                    Keys.onPressed: event => {
                        if (event.key === Qt.Key_Home) {
                            root.chooseEffort(0)
                            event.accepted = true
                        } else if (event.key === Qt.Key_End) {
                            root.chooseEffort(root.effortChoices.length - 1)
                            event.accepted = true
                        }
                    }
                    onMoved: if (!pressed) root.chooseEffort(Math.round(value))
                    onPressedChanged: if (!pressed && picker.visible && !picker.browsing && enabled)
                        root.chooseEffort(Math.round(value))

                    background: Rectangle {
                        id: track
                        x: slider.leftPadding
                        y: (slider.height - height) / 2
                        width: slider.availableWidth
                        height: 16
                        radius: height / 2
                        color: Theme.surfaceSubtle
                        border.color: Theme.border
                        Rectangle {
                            width: slider.position >= 1 ? track.width : slider.knobSize / 2 + slider.travel * slider.position
                            height: track.height
                            x: slider.mirrored ? track.width - width : 0
                            radius: track.radius
                            color: root.blue
                        }
                        Repeater {
                            model: slider.visible ? root.effortChoices.length : 0
                            Rectangle {
                                required property int index
                                readonly property real fraction: index / slider.to
                                x: slider.knobSize / 2 + slider.travel * (slider.mirrored ? 1 - fraction : fraction) - width / 2
                                anchors.verticalCenter: parent.verticalCenter
                                width: 4
                                height: width
                                radius: width / 2
                                color: fraction <= slider.position ? "#99ffffff" : Theme.disabled
                            }
                        }
                    }
                    handle: Rectangle {
                        x: slider.leftPadding + slider.travel * slider.visualPosition
                        y: (slider.height - height) / 2
                        width: slider.knobSize
                        height: width
                        radius: width / 2
                        color: "#ffffff"
                        border.width: slider.visualFocus ? 2 : 1
                        border.color: slider.visualFocus ? Theme.focusRing : "#d5dbe3"
                    }
                }
            }

            ColumnLayout {
                id: modelPage
                anchors.fill: parent
                visible: picker.browsing
                spacing: Theme.spaceXs
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spaceXs
                    ShapeIconButton {
                        objectName: "deckCodexChatModelBack"
                        source: "../../icons/back.svg"
                        iconSize: 16
                        buttonSize: Theme.compactControlHeight
                        toolTipText: qsTr("Back to reasoning effort")
                        onClicked: picker.showEffort()
                    }
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Model")
                        color: Theme.text
                        font.pixelSize: Theme.fontBody
                        font.weight: Font.DemiBold
                    }
                    Label {
                        objectName: "deckCodexChatModelCount"
                        Layout.rightMargin: 2
                        text: modelList.count
                        color: Theme.muted
                        font.pixelSize: Theme.fontSection
                        Accessible.name: qsTr("%n model(s)", "", modelList.count)
                    }
                }
                ListView {
                    id: modelList
                    objectName: "deckCodexChatModelList"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredHeight: Math.min(count, 6) * Theme.controlHeight
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    keyNavigationEnabled: true
                    activeFocusOnTab: true
                    model: root.visibleModels
                    Accessible.name: qsTr("Available models")
                    Keys.onReturnPressed: picker.chooseModel(root.visibleModels[currentIndex])
                    Keys.onEnterPressed: picker.chooseModel(root.visibleModels[currentIndex])
                    Keys.onSpacePressed: picker.chooseModel(root.visibleModels[currentIndex])
                    ScrollBar.vertical: ScrollBar {
                        id: modelScroll
                        objectName: "deckCodexChatModelScroll"
                        policy: modelList.count > 6 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                        width: 9
                        padding: 2
                        hoverEnabled: true
                        background: Rectangle {
                            radius: width / 2
                            color: Theme.controlQuiet
                        }
                        contentItem: Rectangle {
                            radius: width / 2
                            color: modelScroll.pressed ? Theme.muted : Theme.borderStrong
                        }
                    }
                    delegate: ItemDelegate {
                        id: option
                        required property var modelData
                        readonly property bool chosen: modelData.model === root.chat.model
                        readonly property bool keyboardCurrent: ListView.isCurrentItem && modelList.activeFocus
                        objectName: "deckCodexChatModelOption-" + modelData.model
                        width: modelList.width - (modelScroll.visible ? modelScroll.width : 0)
                        height: Theme.controlHeight
                        leftPadding: Theme.spaceSm
                        rightPadding: Theme.spaceSm
                        hoverEnabled: true
                        focusPolicy: Qt.ClickFocus
                        text: root.displayName(modelData)
                        Accessible.role: Accessible.RadioButton
                        Accessible.name: text
                        Accessible.checkable: true
                        Accessible.checked: chosen
                        onClicked: picker.chooseModel(modelData)

                        contentItem: RowLayout {
                            spacing: Theme.spaceXs
                            Label {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                color: Theme.text
                                text: option.text
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                            }
                            ShapeIcon {
                                visible: option.chosen
                                source: "../../icons/verified.svg"
                                size: 15
                                color: root.blue
                            }
                        }
                        background: Rectangle {
                            radius: Theme.controlRadius
                            color: option.chosen ? Theme.surfaceSelected
                                : option.hovered || option.keyboardCurrent ? Theme.raisedHover : "transparent"
                            border.width: option.keyboardCurrent ? 1 : 0
                            border.color: Theme.focusRing
                        }
                    }
                }
            }
        }
    }
}
