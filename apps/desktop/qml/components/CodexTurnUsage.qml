pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Deck.Desktop

Column {
    id: root
    objectName: "deckCodexChatTurnUsage"
    property var usage
    readonly property var counts: usage || ({})
    readonly property real contextTokens: counts.contextTokens ?? counts.totalTokens ?? -1
    readonly property int contextPercent: counts.contextWindow > 0 && contextTokens >= 0
        ? Math.min(100, Math.round(100 * contextTokens / counts.contextWindow)) : -1
    readonly property var fields: [
        [qsTr("Input"), counts.inputTokens], [qsTr("Cached input"), counts.cachedInputTokens],
        [qsTr("Cache writes"), counts.cacheWriteInputTokens],
        [qsTr("Output"), counts.outputTokens], [qsTr("Reasoning"), counts.reasoningOutputTokens],
        [qsTr("Context window"), counts.contextWindow, contextPercent >= 0
            ? number(contextTokens) + " / " + number(counts.contextWindow) : ""],
        [qsTr("Quota remaining"), counts.quotaRemaining,
            Number.isFinite(counts.quotaRemaining) ? Math.floor(counts.quotaRemaining) + "%" : ""],
        [qsTr("Quota window"), counts.windowDurationMins, counts.windowDurationMins > 0
            ? qsTr("%n minute(s)", "", counts.windowDurationMins) : ""],
        [qsTr("Quota resets"), counts.resetsAt, counts.resetsAt > 0
            ? new Date(counts.resetsAt * 1000).toLocaleString(Qt.locale(), Locale.ShortFormat) : ""]
    ].filter(field => Number.isFinite(field[1]))
    readonly property string summary: [
        Number.isFinite(counts.totalTokens) ? qsTr("%1 tokens").arg(number(counts.totalTokens)) : qsTr("Token usage"),
        contextPercent >= 0 ? qsTr("Context %1%").arg(contextPercent) : ""
    ].filter(Boolean).join(" · ")

    visible: fields.length > 0 || Number.isFinite(counts.totalTokens)
    spacing: 2

    function number(value) { return Number(value).toLocaleString(Qt.locale(), "f", 0) }

    Button {
        id: disclosure
        objectName: "deckCodexChatUsageDisclosure"
        width: Math.min(implicitWidth, parent.width)
        implicitWidth: implicitContentWidth + 4
        implicitHeight: 19
        padding: 0
        checkable: true
        enabled: root.fields.length > 0
        focusPolicy: Qt.StrongFocus
        hoverEnabled: true
        text: root.summary
        Accessible.name: qsTr("Token usage")
        Accessible.description: text
        contentItem: RowLayout {
            spacing: 3
            ShapeIcon {
                visible: disclosure.enabled
                source: "../../icons/chevron-right.svg"
                size: 10
                rotation: disclosure.checked ? 90 : 0
                color: disclosure.hovered ? Theme.text : Theme.muted
            }
            Label {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: disclosure.text
                color: disclosure.hovered ? Theme.text : Theme.muted
                font.pixelSize: 11
                elide: Text.ElideRight
            }
        }
        background: Rectangle {
            radius: 4
            color: "transparent"
            border.width: disclosure.visualFocus ? 1 : 0
            border.color: Theme.chatFocus
        }
    }
    Column {
        objectName: "deckCodexChatUsageBreakdown"
        visible: disclosure.checked && disclosure.enabled
        x: 12
        width: Math.max(0, parent.width - x)
        spacing: 3
        Repeater {
            model: root.fields
            RowLayout {
                id: field
                required property var modelData
                width: parent.width
                spacing: 5
                Label {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: field.modelData[0]
                    color: Theme.muted
                    font.pixelSize: 11
                    wrapMode: Text.Wrap
                }
                Label {
                    text: field.modelData[2] || root.number(field.modelData[1])
                    color: Theme.muted
                    font.pixelSize: 11
                }
            }
        }
    }
}
