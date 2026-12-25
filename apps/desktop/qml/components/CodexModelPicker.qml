pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Deck.Desktop

Button {
    id: root
    objectName: "deckCodexChatModel"
    required property CodexChatController chat
    property bool showHiddenModels: false
    property real popupRightOffset: 0
    property real popupMaximumWidth: 280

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

    text: loading ? loadingLabel : (effortLabel.length ? modelLabel + " " + effortLabel : modelLabel)
    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    implicitHeight: Theme.controlHeight
    leftPadding: 6
    rightPadding: 6
    topPadding: 0
    bottomPadding: 0
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    Accessible.name: qsTr("Model and reasoning effort")
    Accessible.description: text
    onClicked: picker.visible ? closePopup() : picker.open()
    onEnabledChanged: if (!enabled && picker) closePopup()

    function closePopup() { picker.close() }
    function displayName(entry) {
        return entry.displayName.replace(/^(GPT-\d+(?:\.\d+)*)-([A-Za-z][A-Za-z0-9]*)$/, "$1 $2")
    }
    function effortName(value) {
        if (value === "xhigh") return "XHigh"
        return value.length ? value.charAt(0).toUpperCase() + value.slice(1) : ""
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
                font.pixelSize: 12
                font.weight: Font.Medium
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
                font.pixelSize: 12
            }
            ShapeIcon {
                source: "../../icons/chevron-down.svg"
                size: 11
                rotation: picker.visible ? 180 : 0
                color: Theme.muted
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
                palette.dark: Theme.chatText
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
        border.color: Theme.chatFocus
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

    CodexComposerPopup {
        id: picker
        objectName: "deckCodexChatModelPopup"
        trigger: root
        anchorRight: root.width + root.popupRightOffset
        maximumWidth: root.popupMaximumWidth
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
            if (!root.enabled || root.loading || !entry) return
            root.chat.selectModel(entry.model)
            showEffort()
        }

        onOpened: showEffort()
        onClosed: {
            browsing = false
            if (root.enabled && root.visible) root.forceActiveFocus(Qt.OtherFocusReason)
        }

        contentItem: Item {
            ColumnLayout {
                id: effortPage
                anchors.fill: parent
                visible: !picker.browsing
                spacing: 6

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 5
                    ShapeIconButton {
                        objectName: "deckCodexChatModelRefresh"
                        Layout.alignment: Qt.AlignTop
                        source: "../../icons/refresh-cw.svg"
                        buttonSize: 28
                        iconSize: 15
                        toolTipText: qsTr("Refresh models")
                        enabled: !root.loading
                        onClicked: root.chat.refreshModels()
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: 1
                        Label {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: slider.pressed && slider.enabled
                                ? root.effortName(root.effortChoices[Math.round(slider.position * slider.to)])
                                : root.effortLabel || qsTr("Default")
                            textFormat: Text.PlainText
                            horizontalAlignment: Text.AlignHCenter
                            elide: Text.ElideRight
                            color: Theme.chatText
                            font.pixelSize: Theme.fontEditor
                        }
                        Button {
                            id: browseButton
                            objectName: "deckCodexChatBrowseModels"
                            Layout.alignment: Qt.AlignHCenter
                            Layout.maximumWidth: parent.width
                            implicitHeight: 22
                            leftPadding: 4
                            rightPadding: 4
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
                                    font.pixelSize: 12
                                }
                                ShapeIcon {
                                    source: "../../icons/chevron-right.svg"
                                    size: 12
                                    color: Theme.muted
                                }
                            }
                            background: Rectangle {
                                radius: 6
                                color: browseButton.hovered ? Theme.controlQuiet : "transparent"
                                border.width: browseButton.visualFocus ? 1 : 0
                                border.color: Theme.chatFocus
                            }
                        }
                    }
                    ShapeIconButton {
                        id: reset
                        objectName: "deckCodexChatResetEffort"
                        Layout.alignment: Qt.AlignTop
                        enabled: root.chat.canResetEffort && !root.loading
                        source: "../../icons/rotate-ccw.svg"
                        iconSize: 15
                        buttonSize: 28
                        toolTipText: qsTr("Reset to default effort")
                        onClicked: {
                            root.chat.resetEffort()
                            picker.showEffort()
                        }
                    }
                }
                Slider {
                    id: slider
                    objectName: "deckCodexChatEffort"
                    Layout.fillWidth: true
                    implicitHeight: 28
                    padding: 0
                    visible: root.effortChoices.length > 1
                    enabled: visible && !root.loading
                    focusPolicy: Qt.StrongFocus
                    from: 0
                    to: Math.max(1, root.effortChoices.length - 1)
                    stepSize: 1
                    value: Math.max(0, root.effortIndex)
                    live: false
                    snapMode: Slider.SnapAlways
                    readonly property int knobSize: 17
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
                        height: 13
                        radius: height / 2
                        color: Theme.chatTrack
                        Rectangle {
                            width: slider.position >= 1 ? track.width : slider.knobSize / 2 + slider.travel * slider.position
                            height: track.height
                            x: slider.mirrored ? track.width - width : 0
                            radius: track.radius
                            color: Theme.chatFill
                        }
                        Repeater {
                            model: slider.visible ? root.effortChoices.length : 0
                            Rectangle {
                                required property int index
                                readonly property real fraction: index / slider.to
                                x: slider.knobSize / 2 + slider.travel * (slider.mirrored ? 1 - fraction : fraction) - width / 2
                                anchors.verticalCenter: parent.verticalCenter
                                width: 3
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
                        border.color: slider.visualFocus ? Theme.chatFocus : "#d8dce3"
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
                        text: qsTr("Choose model")
                        horizontalAlignment: Text.AlignHCenter
                        color: Theme.text
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                    }
                    ShapeIconButton {
                        source: "../../icons/refresh-cw.svg"
                        buttonSize: 28
                        iconSize: 15
                        toolTipText: qsTr("Refresh models")
                        enabled: !root.loading
                        onClicked: root.chat.refreshModels()
                    }
                }
                ListView {
                    id: modelList
                    objectName: "deckCodexChatModelList"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredHeight: Math.min(174, count * 32 + 20)
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    keyNavigationEnabled: true
                    activeFocusOnTab: true
                    model: root.visibleModels
                    Accessible.name: qsTr("Available models")
                    visible: count > 0
                    header: Label {
                        width: modelList.width
                        height: 20
                        leftPadding: 7
                        verticalAlignment: Text.AlignVCenter
                        text: qsTr("Codex CLI")
                        color: Theme.muted
                        font.pixelSize: 11
                        font.weight: Font.DemiBold
                    }
                    Keys.onReturnPressed: picker.chooseModel(root.visibleModels[currentIndex])
                    Keys.onEnterPressed: picker.chooseModel(root.visibleModels[currentIndex])
                    Keys.onSpacePressed: picker.chooseModel(root.visibleModels[currentIndex])
                    ScrollBar.vertical: ScrollBar {
                        id: modelScroll
                        objectName: "deckCodexChatModelScroll"
                        policy: modelList.count * 32 + 20 > 174 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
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
                        height: 32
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
                                font.pixelSize: 12
                            }
                            ShapeIcon {
                                visible: option.chosen
                                source: "../../icons/check.svg"
                                size: 15
                                color: Theme.chatText
                            }
                        }
                        background: Rectangle {
                            radius: Theme.controlRadius
                            color: option.chosen ? Theme.controlQuiet
                                : option.hovered || option.keyboardCurrent ? Theme.raisedHover : "transparent"
                            border.width: option.keyboardCurrent ? 1 : 0
                            border.color: Theme.chatFocus
                        }
                    }
                }
                Label {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 25
                    visible: !modelList.count
                    text: root.loading ? root.loadingLabel : qsTr("No models available")
                    horizontalAlignment: Text.AlignHCenter
                    color: Theme.muted
                    font.pixelSize: 12
                }
            }
        }
    }
}
