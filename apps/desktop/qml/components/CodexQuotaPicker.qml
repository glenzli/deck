pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Deck.Desktop

Button {
    id: root
    objectName: "deckCodexChatQuota"
    required property CodexChatController chat
    property real popupRightOffset: 0
    property real popupMaximumWidth: 280
    property real popupMaximumHeight: 320
    readonly property var snapshot: chat.quota
    readonly property var windows: snapshot.windows || []
    readonly property var limiting: snapshot.limiting || ({})
    readonly property real remaining: snapshot.failed ? -1 : (limiting.remaining ?? -1)
    readonly property string caption: remaining >= 0
        ? qsTr("%1 · %2 · %3 remaining").arg(limiting.group).arg(windowLabel(limiting)).arg(percent(remaining))
        : qsTr("Codex quota unavailable")

    implicitWidth: 26
    implicitHeight: 28
    padding: 0
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    Accessible.name: qsTr("View Codex quota")
    Accessible.description: caption

    function closePopup() { details.close() }
    function percent(value) {
        return Number(value).toLocaleString(Qt.locale(), "f", value % 1 === 0 ? 0 : 2) + "%"
    }
    function windowLabel(window) {
        const duration = window.minutes
        if (duration === 300) return qsTr("5-hour limit")
        if (duration === 10080) return qsTr("Weekly limit")
        if (duration && duration % 1440 === 0) return qsTr("%n-day limit", "", duration / 1440)
        if (duration && duration % 60 === 0) return qsTr("%n-hour limit", "", duration / 60)
        if (duration) return qsTr("%n-minute limit", "", duration)
        return window.slot === "secondary" ? qsTr("Secondary limit") : qsTr("Primary limit")
    }
    function localTime(seconds) {
        return new Date(seconds * 1000).toLocaleString(Qt.locale(), Locale.ShortFormat)
    }
    onClicked: {
        if (details.visible) closePopup()
        else {
            chat.refreshQuota(false)
            details.open()
        }
    }
    contentItem: Item {
        Canvas {
            anchors.centerIn: parent
            width: 16; height: 16
            Accessible.ignored: true
            readonly property color ink: Theme.muted
            readonly property color fill: Theme.chatText
            readonly property real available: root.remaining
            onInkChanged: requestPaint()
            onFillChanged: requestPaint()
            onAvailableChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.scale(width / 20, height / 20)
                if (available >= 0) {
                    ctx.lineWidth = 2
                    ctx.strokeStyle = Qt.rgba(ink.r, ink.g, ink.b, available === 0 ? 0.83 : 0.25)
                    ctx.beginPath()
                    ctx.arc(10, 10, 7.5, 0, 2 * Math.PI)
                    ctx.stroke()
                    if (available > 0) {
                        ctx.strokeStyle = fill
                        ctx.beginPath()
                        ctx.arc(10, 10, 7.5, -Math.PI / 2, -Math.PI / 2 + 2 * Math.PI * available / 100)
                        ctx.stroke()
                    }
                }
                ctx.lineWidth = 1.5
                ctx.lineJoin = "round"
                ctx.strokeStyle = ink
                ctx.beginPath()
                ctx.moveTo(10, 6.65)
                ctx.lineTo(13.35, 10)
                ctx.lineTo(10, 13.35)
                ctx.lineTo(6.65, 10)
                ctx.closePath()
                ctx.stroke()
            }
        }
    }
    background: Rectangle {
        radius: 8
        color: root.hovered || root.down || details.visible ? Theme.controlQuiet : "transparent"
        border.width: root.visualFocus ? 1 : 0
        border.color: Theme.chatFocus
    }
    ToolTip.visible: (hovered || visualFocus) && !details.visible
    ToolTip.delay: 450
    ToolTip.text: caption

    CodexComposerPopup {
        id: details
        objectName: "deckCodexChatQuotaPopup"
        trigger: root
        anchorRight: root.width + root.popupRightOffset
        maximumWidth: root.popupMaximumWidth
        implicitHeight: topPadding + bottomPadding + header.implicitHeight + 4
            + Math.min(body.implicitHeight, Math.max(48, root.popupMaximumHeight - topPadding - bottomPadding - header.implicitHeight - 4))
        onClosed: root.forceActiveFocus(Qt.OtherFocusReason)
        contentItem: ColumnLayout {
            spacing: 4
            RowLayout {
                id: header
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    objectName: "deckCodexChatQuotaHeading"
                    text: qsTr("Codex quota")
                    color: Theme.text
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                ShapeIconButton {
                    id: refresh
                    objectName: "deckCodexChatQuotaRefresh"
                    source: "../../icons/refresh-cw.svg"
                    iconSize: 14
                    buttonSize: 24
                    toolTipText: qsTr("Refresh quota")
                    enabled: !root.snapshot.loading && !root.chat.busy && !root.chat.loadingModels
                    NumberAnimation on iconRotation {
                        from: 0
                        to: 360
                        duration: 850
                        loops: Animation.Infinite
                        running: root.snapshot.loading && details.visible
                        onStopped: refresh.iconRotation = 0
                    }
                    onClicked: root.chat.refreshQuota(true)
                }
            }
            ScrollView {
                id: scroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: availableWidth
                contentHeight: body.implicitHeight
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                Column {
                    id: body
                    width: scroll.availableWidth
                    spacing: 6
                    Label {
                        width: parent.width
                        visible: !root.windows.length
                        text: root.snapshot.loading ? qsTr("Loading quota…") : qsTr("Codex quota unavailable")
                        color: Theme.muted
                        font.pixelSize: 11
                        wrapMode: Text.Wrap
                    }
                    Repeater {
                        model: root.windows
                        Column {
                            id: windowRow
                            required property int index
                            required property var modelData
                            objectName: "deckCodexChatQuotaWindow"
                            width: parent.width
                            spacing: 3
                            Label {
                                width: parent.width
                                visible: windowRow.modelData.groupId !== "codex" &&
                                    (windowRow.index === 0
                                     || root.windows[windowRow.index - 1]?.groupId !== windowRow.modelData.groupId)
                                text: windowRow.modelData.group
                                textFormat: Text.PlainText
                                font.pixelSize: 11
                                font.weight: Font.DemiBold
                                color: Theme.muted
                                elide: Text.ElideRight
                            }
                            RowLayout {
                                width: parent.width
                                Label {
                                    Layout.fillWidth: true
                                    text: root.windowLabel(windowRow.modelData)
                                    color: Theme.text
                                    font.pixelSize: 12
                                    elide: Text.ElideRight
                                }
                                Label {
                                    objectName: "deckCodexChatQuotaRemaining"
                                    text: root.percent(windowRow.modelData.remaining)
                                    color: Theme.chatText
                                    font.pixelSize: 12
                                    font.weight: Font.DemiBold
                                }
                            }
                            Rectangle {
                                width: parent.width
                                height: 3
                                radius: height / 2
                                color: Theme.chatTrack
                                Rectangle {
                                    height: parent.height
                                    width: parent.width * windowRow.modelData.remaining / 100
                                    radius: height / 2
                                    color: Theme.chatFill
                                }
                            }
                            Label {
                                width: parent.width
                                visible: Number.isFinite(windowRow.modelData.resetsAt)
                                text: visible ? qsTr("Resets %1").arg(root.localTime(windowRow.modelData.resetsAt)) : ""
                                color: Theme.muted
                                font.pixelSize: 11
                                elide: Text.ElideRight
                            }
                        }
                    }
                    Label {
                        width: parent.width
                        visible: root.windows.length > 0 && root.snapshot.failed
                        text: qsTr("Could not refresh quota. Showing the last reading.")
                        color: Theme.muted
                        font.pixelSize: 11
                        wrapMode: Text.Wrap
                    }
                    Label {
                        width: parent.width
                        visible: Number.isFinite(root.snapshot.observedAt)
                        text: visible ? qsTr("Updated %1").arg(root.localTime(root.snapshot.observedAt)) : ""
                        color: Theme.muted
                        font.pixelSize: 11
                        elide: Text.ElideRight
                    }
                }
            }
        }
    }
}
