pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import Deck.Desktop

ShapeDialog {
    id: root
    objectName: "cardPrintDialog"
    required property DesktopBackend backend
    required property CardPrintController controller
    required property var acceptDraft
    signal editCardRequested(string cardId)
    property var sourcePin: ({})
    property var pendingDraft: null
    property var draftPreflight: null
    property var draftAcceptance: null
    property string draftError: ""
    property var options: ({})
    property var cardChoices: []
    property string selectedCardId: ""
    property string projectIdentity: ""
    property string layoutIdentity: ""
    property var sessionLayouts: []
    property var rejectedLayouts: []
    property var sourceDefaults: ({})
    property var authoredPrintSize: null
    property string sizeAnchor: ""
    property bool keepProportions: true
    property int gridColumns: 3
    property int gridRows: 3
    property int contentMode: 0
    property bool fillSheet: true
    property int repeatCopies: 9
    property int sideMode: 0
    property int flipEdge: 0
    property real backOffsetX: 0
    property real backOffsetY: 0
    property real backBleed: 1
    property bool advanced: false
    readonly property bool adoptingDraft: draftAcceptance !== null
    readonly property bool busy: adoptingDraft || controller.running
    readonly property bool currentProject: projectIdentity === JSON.stringify([backend.projectId, backend.bundlePath])
    readonly property string problemTitle: {
        const card = cardChoices.find(c => c.id === controller.problemCardId)
        return card ? card.title || card.id : ""
    }
    anchors.centerIn: parent
    width: parent ? Math.min(1180, parent.width - 40) : 1100
    height: parent ? Math.min(840, parent.height - 40) : 780
    title: qsTr("Arrange & export PDF")
    modal: true
    closePolicy: busy ? Popup.NoAutoClose : Popup.CloseOnEscape
    header: Item {
        implicitHeight: 44
        Shortcut {
            sequences: [StandardKey.Close]
            enabled: root.visible && !root.busy
            autoRepeat: false
            onActivated: root.closeLayout()
        }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: root.leftPadding
            anchors.rightMargin: root.rightPadding
            anchors.topMargin: 8
            Label {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: root.title
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.text
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
            }
            ShapeIconButton {
                objectName: "cardPrintCloseHeader"
                source: "../../icons/close.svg"
                buttonSize: 30
                iconSize: 16
                toolTipText: qsTr("Close print preview")
                enabled: !root.busy
                onClicked: root.closeLayout()
            }
        }
    }
    onAboutToHide: {
        rememberLayout()
        layoutIdentity = ""
        refreshTimer.stop()
        pendingDraft = null; draftPreflight = null; draftAcceptance = null; draftError = ""
        destination.close()
        controller.closePreview()
    }
    function printOptions() {
        const request = Object.assign({}, options, {cut_line_style: "dashed_grid", gap_mm: options.stroke_width_mm})
        delete request.crop_mark_offset_mm
        delete request.crop_mark_length_mm
        // Grid-generated dimensions are preview results, not fixed-size choices.
        if (gridColumns > 0 || sizeAnchor === "" || sizeAnchor === "height") delete request.card_width_mm
        if (gridColumns > 0 || sizeAnchor === "" || sizeAnchor === "width") delete request.card_height_mm
        return request
    }
    function printImposition() {
        const imposition = {content: ["quantities", "one_each", "repeat"][contentMode]}
        if (sideMode > 0) {
            imposition.sides = ["fronts", "duplex", "backs"][sideMode]
            imposition.flip_edge = flipEdge === 1 ? "short" : "long"
            imposition.back_offset_x_mm = backOffsetX
            imposition.back_offset_y_mm = backOffsetY
            imposition.back_bleed_mm = backBleed
        }
        if (gridColumns > 0) { imposition.columns = gridColumns; imposition.rows = gridRows }
        if (contentMode === 2) {
            imposition.card_id = selectedCardId
            if (!fillSheet) imposition.copies = repeatCopies
        }
        return imposition
    }
    function requestIdentity(options, imposition) {
        const revision = pendingDraft ? pendingDraft.draft_digest : sourcePin.revision_id
        return JSON.stringify([layoutIdentity, revision,
            Object.keys(options).sort().map(key => [key, options[key]]), imposition])
    }
    function rejectLayout() {
        if (!controller.layoutRejected() || !layoutIdentity.length) return
        const identity = requestIdentity(printOptions(), printImposition())
        rejectedLayouts = [identity, ...rejectedLayouts.filter(item => item !== identity)].slice(0, 24)
        sessionLayouts = sessionLayouts.filter(item => item.key !== layoutIdentity)
    }
    function rememberLayout(persist = false) {
        if (!layoutIdentity.length) return
        const request = printOptions()
        if (!persist && rejectedLayouts.includes(requestIdentity(request, printImposition()))) return
        const settings = {options: request, sizeAnchor: sizeAnchor, keepProportions: keepProportions,
            gridColumns: gridColumns, gridRows: gridRows, contentMode: contentMode, fillSheet: fillSheet,
            repeatCopies: repeatCopies, selectedCardId: selectedCardId, advanced: advanced,
            sideMode: sideMode, flipEdge: flipEdge, backOffsetX: backOffsetX, backOffsetY: backOffsetY,
            backBleed: backBleed}
        const next = sessionLayouts.filter(item => item.key !== layoutIdentity)
        next.unshift({key: layoutIdentity, settings: settings})
        sessionLayouts = next.slice(0, 24)
        if (persist) controller.saveLayout(layoutIdentity, settings)
    }
    function restoreLayout(settings, selectedId) {
        const authored = authoredPrintSize && !settings
        const next = Object.assign({}, sourceDefaults,
            authored ? {card_width_mm: authoredPrintSize.width, card_height_mm: authoredPrintSize.height} : {},
            settings ? settings.options : {}, {cut_line_style: "dashed_grid"})
        next.gap_mm = next.stroke_width_mm
        options = next
        sizeAnchor = settings ? settings.sizeAnchor : authored ? "both" : ""
        keepProportions = settings ? settings.keepProportions : true
        gridColumns = settings ? settings.gridColumns : authored ? 0 : 3
        gridRows = settings ? settings.gridRows : authored ? 0 : 3
        contentMode = settings ? settings.contentMode : 0; fillSheet = settings ? settings.fillSheet : true
        repeatCopies = settings ? settings.repeatCopies : 9; advanced = settings ? settings.advanced : false
        sideMode = settings ? settings.sideMode || 0 : 0
        flipEdge = settings ? settings.flipEdge || 0 : 0
        backOffsetX = settings ? settings.backOffsetX || 0 : 0
        backOffsetY = settings ? settings.backOffsetY || 0 : 0
        backBleed = settings && Number.isFinite(settings.backBleed) ? settings.backBleed : 1
        const preferred = settings ? settings.selectedCardId : selectedId
        selectedCardId = cardChoices.some(c => c.id === preferred) ? preferred
            : cardChoices.some(c => c.id === selectedId) ? selectedId : cardChoices.length ? cardChoices[0].id : ""
    }
    function openForSource(source, defaults, cards, selectedId, physicalSize = null, preflight = null) {
        return openLayout(source, null, defaults, cards, selectedId, physicalSize, preflight)
    }
    function openForDraft(draft, defaults, cards, selectedId, physicalSize = null, preflight = null) {
        return openLayout(null, draft, defaults, cards, selectedId, physicalSize, preflight)
    }
    function openLayout(source, draft, defaults, cards, selectedId, physicalSize, preflight) {
        if (busy) return false
        rememberLayout()
        destination.close()
        sourcePin = source ? JSON.parse(JSON.stringify(source)) : ({})
        pendingDraft = draft ? JSON.parse(JSON.stringify(draft)) : null
        draftPreflight = null
        draftError = ""
        projectIdentity = JSON.stringify([backend.projectId, backend.bundlePath])
        const artifact = (source || draft).artifact_id
        layoutIdentity = artifact ? JSON.stringify([backend.projectId, backend.bundlePath, artifact]) : ""
        cardChoices = (cards || []).map(c => ({id: c.id, title: c.title}))
        sourceDefaults = Object.assign({paper: "a4", margin_mm: 5}, defaults || {},
            {cut_line_style: "dashed_grid", gap_mm: 0.2, stroke_width_mm: 0.2})
        authoredPrintSize = physicalSize || null
        if (preflight) {
            const imposition = preflight.imposition
            restoreLayout({options: preflight.options, sizeAnchor: imposition.columns ? "" : "both",
                keepProportions: true, gridColumns: imposition.columns || 0, gridRows: imposition.rows || 0,
                contentMode: ["quantities", "one_each", "repeat"].indexOf(imposition.content),
                fillSheet: imposition.copies === undefined, repeatCopies: imposition.copies || 9,
                selectedCardId: imposition.card_id || selectedId, advanced: false,
                sideMode: ["fronts", "duplex", "backs"].indexOf(imposition.sides),
                flipEdge: imposition.flip_edge === "short" ? 1 : 0,
                backOffsetX: imposition.back_offset_x_mm, backOffsetY: imposition.back_offset_y_mm,
                backBleed: imposition.back_bleed_mm}, selectedId)
        } else {
            const saved = sessionLayouts.find(item => item.key === layoutIdentity)
            const stored = saved ? saved.settings : controller.savedLayout(layoutIdentity)
            restoreLayout(stored && stored.options ? stored : null, selectedId)
            if (rejectedLayouts.includes(requestIdentity(printOptions(), printImposition())))
                restoreLayout(null, selectedId)
        }
        controller.closePreview()
        open(); return refresh(false, preflight)
    }
    function closeLayout() {
        if (busy) return false
        close(); return true
    }
    function queueRefresh() {
        if (busy || !visible) return
        draftPreflight = null; draftError = ""
        controller.invalidatePreparation()
        rememberLayout(); refreshTimer.restart()
    }
    function resetLayout() {
        if (busy || !visible) return false
        restoreLayout(null, selectedCardId)
        return refresh(false)
    }
    function useFixedSize() {
        if (busy || gridColumns === 0) return
        gridColumns = 0; gridRows = 0; advanced = true
        sizeAnchor = authoredPrintSize ? "both" : "width"
        if (authoredPrintSize) {
            options = Object.assign({}, options, {
                card_width_mm: authoredPrintSize.width, card_height_mm: authoredPrintSize.height
            })
        }
        queueRefresh()
    }
    function beginExport() {
        if (!visible || !controller.ready || busy || refreshTimer.running) return false
        destination.selectedFile = controller.suggestedPdfDestination(destination.currentFolder)
        destination.planVersion = controller.version
        destination.open(); return true
    }
    function chooseGrid(columns, rows) {
        if (busy) return
        gridColumns = columns; gridRows = rows; queueRefresh()
    }
    function setOption(key, value) {
        if (busy || options[key] === value) return
        const next = Object.assign({}, options, {[key]: value})
        if (key === "stroke_width_mm") next.gap_mm = value
        options = next
        if (key === "card_width_mm" || key === "card_height_mm") {
            gridColumns = 0; gridRows = 0
            sizeAnchor = keepProportions ? (key === "card_width_mm" ? "width" : "height") : "both"
        }
        queueRefresh()
    }
    function refresh(keepPreviewPage = true, preflight = null) {
        if (busy || !visible || !currentProject) return false
        refreshTimer.stop()
        draftPreflight = null; draftError = ""
        rememberLayout()
        const settings = printOptions()
        const placement = printImposition()
        const request = preflight ? preflight.options : settings
        const imposition = preflight ? preflight.imposition : placement
        if (pendingDraft) {
            if (!controller.preflightDraft(pendingDraft, request, imposition)) return false
            draftPreflight = {version: controller.version, draft: pendingDraft, request: request,
                identity: requestIdentity(settings, placement), imposition: imposition}
            return true
        }
        return controller.prepareAsync(sourcePin, request, imposition, keepPreviewPage)
    }
    function isCurrentPreflight(check) {
        return !!check && visible && currentProject && check.version === controller.version
            && pendingDraft === check.draft && !refreshTimer.running
            && check.identity === requestIdentity(printOptions(), printImposition())
    }
    function finishDraftAcceptance(artifactId, draftDigest, source, errorMessage = "") {
        const check = draftAcceptance
        if (!check || check.draft.artifact_id !== artifactId || check.draft.draft_digest !== draftDigest) return
        draftAcceptance = null
        if (!isCurrentPreflight(check)) return
        if (!source || source.artifact_id !== artifactId || !source.revision_id) {
            draftError = errorMessage || qsTr("The draft could not be adopted. Return to the card set and check the saved draft.")
            return
        }
        sourcePin = Object.assign({}, source)
        pendingDraft = null
        controller.prepareAsync(sourcePin, check.request, check.imposition, false)
    }
    Timer { id: refreshTimer; interval: 180; onTriggered: root.refresh() }
    Connections {
        target: root.backend
        function onProjectChanged() {
            if (!root.currentProject) {
                destination.close(); root.close()
            }
        }
    }
    Connections {
        target: root.controller
        function onDraftPreflightFinished(version, success) {
            const check = root.draftPreflight
            if (!check || check.version !== version) return
            root.draftPreflight = null
            if (!root.isCurrentPreflight(check)) return
            if (!success) {
                root.rejectLayout()
                return
            }
            root.draftAcceptance = check
            if (!root.acceptDraft(check.draft))
                root.finishDraftAcceptance(check.draft.artifact_id, check.draft.draft_digest, null)
        }
        function onPreparationFinished(success) {
            if (!root.visible || !root.currentProject || refreshTimer.running) return
            if (success) {
                root.options = Object.assign({}, root.controller.plan.options)
                root.rememberLayout(true)
            } else root.rejectLayout()
        }
    }
    FileDialog {
        id: destination
        objectName: "cardPrintDestination"
        property int planVersion: -1
        title: qsTr("Export card print PDF")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "pdf"
        nameFilters: [qsTr("PDF documents (*.pdf)")]
        onAccepted: {
            if (!root.visible || !root.currentProject || root.busy || planVersion !== root.controller.version)
                return
            root.controller.exportPdf(selectedFile, planVersion)
        }
    }
    contentItem: ColumnLayout {
        spacing: 12
        RowLayout {
            Layout.fillWidth: true; Layout.fillHeight: true; spacing: 20
            ScrollView {
                id: settingsScroll
                Layout.preferredWidth: 264; Layout.fillHeight: true
                contentWidth: availableWidth; clip: true; ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ColumnLayout {
                    width: settingsScroll.availableWidth; spacing: 10
                    enabled: !root.busy
                    Label { text: qsTr("Paper"); color: Theme.text; font.weight: Font.DemiBold }
                    ShapeComboBox {
                        objectName: "cardPrintPaper"; Layout.fillWidth: true
                        model: [qsTr("A4 · 210 × 297 mm"), qsTr("US Letter · 8.5 × 11 in")]
                        selectedIndex: root.options.paper === "letter" ? 1 : 0
                        onActivated: index => root.setOption("paper", index === 1 ? "letter" : "a4")
                    }
                    RowLayout {
                        Layout.fillWidth: true; spacing: 8
                        Label {
                            id: paperMarginLabel
                            Layout.fillWidth: true
                            text: qsTr("Minimum paper margin (mm)")
                            color: Theme.textSoft; font.pixelSize: 11; wrapMode: Text.WordWrap
                        }
                        ShapeSpinBox {
                            objectName: "cardPrint-margin_mm"
                            Accessible.name: paperMarginLabel.text
                            from: 0; to: 500; stepSize: 10
                            value: Math.round((root.options.margin_mm || 0) * 10)
                            validator: DoubleValidator { bottom: 0; top: 50; decimals: 1; notation: DoubleValidator.StandardNotation }
                            textFromValue: (value, locale) => Number(value / 10).toLocaleString(locale, 'f', 1)
                            valueFromText: (text, locale) => Math.round(Number.fromLocaleString(locale, text) * 10)
                            onValueModified: root.setOption("margin_mm", value / 10)
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true; spacing: 6
                        ShapeButton {
                            objectName: "cardPrintFitPaper"
                            Layout.preferredWidth: 1
                            expanded: true; quiet: true; compact: true
                            text: qsTr("Fit to paper")
                            selected: root.gridColumns > 0
                            onClicked: if (!selected) root.chooseGrid(printColumns.value, printRows.value)
                        }
                        ShapeButton {
                            objectName: "cardPrintActualSize"
                            Layout.preferredWidth: 1
                            expanded: true; quiet: true; compact: true
                            text: qsTr("Fixed card size")
                            selected: root.gridColumns === 0
                            onClicked: root.useFixedSize()
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: root.gridColumns > 0
                            ? qsTr("Cards scale proportionally to fill the available space for the chosen grid.")
                            : qsTr("Fixed-size cards stay centered. Larger margins may fit fewer cards on a sheet.")
                        color: Theme.muted; font.pixelSize: 11; wrapMode: Text.WordWrap
                    }
                    Label { text: qsTr("Print sides"); color: Theme.text; font.weight: Font.DemiBold; Layout.topMargin: 4 }
                    ShapeComboBox {
                        objectName: "cardPrintSides"; Layout.fillWidth: true
                        model: [qsTr("Fronts only"), qsTr("Fronts & backs"), qsTr("Backs only")]
                        selectedIndex: root.sideMode
                        onActivated: index => { root.sideMode = index; root.queueRefresh() }
                    }
                    RowLayout {
                        visible: root.sideMode > 0; Layout.fillWidth: true; spacing: 8
                        Label { text: qsTr("Flip edge"); color: Theme.textSoft; font.pixelSize: 11 }
                        ShapeComboBox {
                            objectName: "cardPrintFlipEdge"; Layout.fillWidth: true
                            model: [qsTr("Long edge"), qsTr("Short edge")]
                            selectedIndex: root.flipEdge
                            onActivated: index => { root.flipEdge = index; root.queueRefresh() }
                        }
                    }
                    Label { Layout.fillWidth: true; visible: root.sideMode === 1; text: qsTr("Use the same flip edge when printing both sides of the PDF."); color: Theme.muted; font.pixelSize: 11; wrapMode: Text.WordWrap }
                    RowLayout {
                        visible: root.sideMode > 0; Layout.fillWidth: true; spacing: 8
                        Label { Layout.fillWidth: true; text: qsTr("Back bleed (mm)"); color: Theme.textSoft; font.pixelSize: 11; wrapMode: Text.WordWrap }
                        ShapeSpinBox {
                            objectName: "cardPrintBackBleed"
                            from: 0; to: 3000; stepSize: 100
                            value: Math.round(root.backBleed * 1000)
                            validator: DoubleValidator { bottom: 0; top: 3; decimals: 3; notation: DoubleValidator.StandardNotation }
                            textFromValue: (value, locale) => Number(value / 1000).toLocaleString(locale, 'f', 3)
                            valueFromText: (text, locale) => Math.round(Number.fromLocaleString(locale, text) * 1000)
                            onValueModified: { root.backBleed = value / 1000; root.queueRefresh() }
                        }
                    }
                    Label {
                        Layout.fillWidth: true; visible: root.sideMode > 0
                        text: qsTr("Bleed extends artwork beyond the trim. Set to 0 to disable. With bleed, cut along the front guides. Back guides appear only in the preview.")
                        color: Theme.muted; font.pixelSize: 11; wrapMode: Text.WordWrap
                    }
                    Label { text: qsTr("Cards on the sheet"); color: Theme.text; font.weight: Font.DemiBold; Layout.topMargin: 4 }
                    ShapeComboBox {
                        objectName: "cardPrintContent"; Layout.fillWidth: true
                        model: [qsTr("Mix cards · use their quantities"), qsTr("Mix cards · one of each"), qsTr("Repeat one card")]
                        selectedIndex: root.contentMode
                        onActivated: index => { root.contentMode = index; root.queueRefresh() }
                    }
                    ColumnLayout {
                        visible: root.contentMode === 2; Layout.fillWidth: true; spacing: 7
                        ShapeComboBox {
                            objectName: "cardPrintSelectedCard"; Layout.fillWidth: true
                            model: root.cardChoices.map(c => c.title || c.id)
                            selectedIndex: Math.max(0, root.cardChoices.findIndex(c => c.id === root.selectedCardId))
                            onActivated: index => { root.selectedCardId = root.cardChoices[index].id; root.queueRefresh() }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            ShapeCheckBox { objectName: "cardPrintFillSheet"; Layout.fillWidth: true; text: qsTr("Fill one sheet"); checked: root.fillSheet; onToggled: { root.fillSheet = checked; root.queueRefresh() } }
                            ShapeSpinBox { objectName: "cardPrintCopies"; visible: !root.fillSheet; from: 1; to: 4096; value: root.repeatCopies; onValueModified: { root.repeatCopies = value; root.queueRefresh() } }
                        }
                    }
                    Label { text: qsTr("Quick arrangement"); color: Theme.text; font.weight: Font.DemiBold; Layout.topMargin: 4 }
                    CardSheetPresets {
                        Layout.fillWidth: true
                        selectedColumns: root.gridColumns; selectedRows: root.gridRows
                        onChosen: (columns, rows) => root.chooseGrid(columns, rows)
                    }
                    RowLayout {
                        Layout.fillWidth: true; spacing: 7
                        ColumnLayout {
                            Layout.fillWidth: true; spacing: 3
                            Label { text: qsTr("Columns"); color: Theme.muted; font.pixelSize: 11 }
                            ShapeSpinBox { id: printColumns; objectName: "cardPrintColumns"; Layout.fillWidth: true; from: 1; to: 8; value: root.gridColumns || root.controller.plan.columns || 3; onValueModified: root.chooseGrid(value, printRows.value) }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true; spacing: 3
                            Label { text: qsTr("Rows"); color: Theme.muted; font.pixelSize: 11 }
                            ShapeSpinBox { id: printRows; objectName: "cardPrintRows"; Layout.fillWidth: true; from: 1; to: 8; value: root.gridRows || root.controller.plan.rows || 3; onValueModified: root.chooseGrid(printColumns.value, value) }
                        }
                    }
                    Label { Layout.fillWidth: true; text: qsTr("Cards sit together with a thin seam for light gray dashed cut lines."); color: Theme.muted; font.pixelSize: 11; wrapMode: Text.WordWrap }
                    Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }
                    ShapeButton { objectName: "cardPrintAdvanced"; compact: true; quiet: true; iconSize: 15; iconSource: "../../icons/sliders-horizontal.svg"; text: root.advanced ? qsTr("Hide fine adjustments") : qsTr("Fine adjustments…"); onClicked: root.advanced = !root.advanced }
                    ColumnLayout {
                        visible: root.advanced; Layout.fillWidth: true; spacing: 8
                        ShapeCheckBox {
                            objectName: "cardPrintKeepProportions"
                            text: qsTr("Keep the card proportions"); checked: root.keepProportions; enabled: root.gridColumns === 0
                            onToggled: { root.keepProportions = checked; root.sizeAnchor = checked ? "width" : "both"; root.queueRefresh() }
                        }
                        Repeater {
                            model: [
                                {key: "card_width_mm", label: qsTr("Card width (mm)"), min: 100, max: 3000, step: 10},
                                {key: "card_height_mm", label: qsTr("Card height (mm)"), min: 100, max: 3000, step: 10},
                                {key: "stroke_width_mm", label: qsTr("Cut line width (mm)"), min: 1, max: 5, step: 1}
                            ]
                            delegate: RowLayout {
                                id: optionRow
                                required property var modelData
                                Layout.fillWidth: true; spacing: 8
                                Label { Layout.fillWidth: true; text: optionRow.modelData.label; color: Theme.textSoft; font.pixelSize: 11; wrapMode: Text.WordWrap }
                                ShapeSpinBox {
                                    id: dimension
                                    objectName: "cardPrint-" + optionRow.modelData.key
                                    from: optionRow.modelData.min; to: optionRow.modelData.max; stepSize: optionRow.modelData.step
                                    value: Math.round((root.options[optionRow.modelData.key] || 0) * 10)
                                    enabled: root.gridColumns === 0 || !optionRow.modelData.key.startsWith("card_")
                                    validator: DoubleValidator { bottom: dimension.from / 10; top: dimension.to / 10; decimals: 1; notation: DoubleValidator.StandardNotation }
                                    textFromValue: (value, locale) => Number(value / 10).toLocaleString(locale, 'f', 1)
                                    valueFromText: (text, locale) => Math.round(Number.fromLocaleString(locale, text) * 10)
                                    onValueModified: root.setOption(optionRow.modelData.key, value / 10)
                                }
                            }
                        }
                        ColumnLayout {
                            visible: root.sideMode > 0; Layout.fillWidth: true; spacing: 8
                            Label { text: qsTr("Back alignment"); color: Theme.text; font.weight: Font.DemiBold }
                            Repeater {
                                model: [
                                    {key: "backOffsetX", objectName: "cardPrintBackOffsetX", label: qsTr("Back horizontal offset (mm)")},
                                    {key: "backOffsetY", objectName: "cardPrintBackOffsetY", label: qsTr("Back vertical offset (mm)")}
                                ]
                                delegate: RowLayout {
                                    id: backOffsetRow
                                    required property var modelData
                                    Layout.fillWidth: true; spacing: 8
                                    Label { Layout.fillWidth: true; text: backOffsetRow.modelData.label; color: Theme.textSoft; font.pixelSize: 11; wrapMode: Text.WordWrap }
                                    ShapeSpinBox {
                                        objectName: backOffsetRow.modelData.objectName
                                        from: -10000; to: 10000; stepSize: 100
                                        value: Math.round(root[backOffsetRow.modelData.key] * 1000)
                                        validator: DoubleValidator { bottom: -10; top: 10; decimals: 3; notation: DoubleValidator.StandardNotation }
                                        textFromValue: (value, locale) => Number(value / 1000).toLocaleString(locale, 'f', 3)
                                        valueFromText: (text, locale) => Math.round(Number.fromLocaleString(locale, text) * 1000)
                                        onValueModified: { root[backOffsetRow.modelData.key] = value / 1000; root.queueRefresh() }
                                    }
                                }
                            }
                            Label { Layout.fillWidth: true; text: qsTr("Positive offsets move the back right or down on the preview."); color: Theme.muted; font.pixelSize: 11; wrapMode: Text.WordWrap }
                        }
                        ShapeButton { objectName: "cardPrintReset"; text: qsTr("Reset layout"); quiet: true; onClicked: root.resetLayout() }
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true; Layout.fillHeight: true; spacing: 8
                RowLayout {
                    Layout.fillWidth: true
                    Label { Layout.fillWidth: true; text: qsTr("Sheet preview"); color: Theme.text; font.weight: Font.DemiBold }
                    Label { objectName: "cardPrintSizeSummary"; text: root.controller.ready ? qsTr("%1 × %2 mm per card").arg(Number(root.options.card_width_mm).toFixed(1)).arg(Number(root.options.card_height_mm).toFixed(1)) : qsTr("Layout guide"); color: Theme.muted; font.pixelSize: 11 }
                }
                Label {
                    objectName: "cardPrintSheetSide"; visible: root.controller.ready
                    opacity: sheetImage.visible ? 1 : 0
                    text: root.controller.pageSide === "back" ? qsTr("Sheet %1 · Back").arg(root.controller.sheetIndex + 1) : qsTr("Sheet %1 · Front").arg(root.controller.sheetIndex + 1)
                    color: Theme.textSoft; font.pixelSize: 11
                }
                Rectangle {
                    Layout.fillWidth: true; Layout.fillHeight: true
                    color: Theme.panelInset; radius: Theme.panelRadius; border.color: Theme.border
                    Image {
                        id: sheetImage
                        objectName: "cardPrintSheetPreview"; anchors.fill: parent; anchors.margins: 16
                        source: root.controller.previewSource; fillMode: Image.PreserveAspectFit
                        asynchronous: true; cache: false
                        visible: root.controller.ready && !root.controller.loadingPage
                            && !root.controller.pagePreviewError.length && status === Image.Ready
                    }
                    Item {
                        id: marginGuide
                        objectName: "cardPrintMarginGuide"
                        readonly property real sheetWidthMm: Number(root.controller.plan.sheet_width_mm) || 0
                        readonly property real sheetHeightMm: Number(root.controller.plan.sheet_height_mm) || 0
                        readonly property real marginMm: Number(root.controller.plan.options?.margin_mm) || 0
                        readonly property real horizontalInset: sheetWidthMm > 0 ? marginMm * sheetImage.paintedWidth / sheetWidthMm : 0
                        readonly property real verticalInset: sheetHeightMm > 0 ? marginMm * sheetImage.paintedHeight / sheetHeightMm : 0
                        x: sheetImage.x + (sheetImage.width - sheetImage.paintedWidth) / 2 + horizontalInset
                        y: sheetImage.y + (sheetImage.height - sheetImage.paintedHeight) / 2 + verticalInset
                        width: Math.max(0, sheetImage.paintedWidth - 2 * horizontalInset)
                        height: Math.max(0, sheetImage.paintedHeight - 2 * verticalInset)
                        visible: sheetImage.visible && sheetWidthMm > 0 && sheetHeightMm > 0
                            && root.controller.pageSide !== "back"
                        Repeater {
                            objectName: "cardPrintMarginCorners"
                            model: [Qt.TopLeftCorner, Qt.TopRightCorner, Qt.BottomLeftCorner, Qt.BottomRightCorner]
                            delegate: Item {
                                id: corner
                                required property int modelData
                                readonly property bool atRight: modelData === Qt.TopRightCorner || modelData === Qt.BottomRightCorner
                                readonly property bool atBottom: modelData === Qt.BottomLeftCorner || modelData === Qt.BottomRightCorner
                                readonly property color lineColor: "#7e828a"
                                x: atRight ? marginGuide.width : 0
                                y: atBottom ? marginGuide.height : 0
                                Rectangle {
                                    x: corner.atRight ? -1 : 1 - width
                                    y: corner.atBottom ? -1 : 0
                                    width: Theme.spaceSm + 1; height: 1
                                    color: corner.lineColor
                                }
                                Rectangle {
                                    x: corner.atRight ? -1 : 0
                                    y: corner.atBottom ? -1 : 1 - height
                                    width: 1; height: Theme.spaceSm + 1
                                    color: corner.lineColor
                                }
                            }
                        }
                    }
                    Rectangle {
                        visible: !sheetImage.source.toString().length
                        width: Math.min(parent.width - 40, (parent.height - 40) * 210 / 297); height: width * 297 / 210
                        anchors.centerIn: parent; color: "#ffffff"; border.color: "#d0d0d0"
                        Grid {
                            anchors.fill: parent; anchors.margins: 16; spacing: 1
                            columns: root.gridColumns || 3
                            Repeater {
                                model: (root.gridColumns || 3) * (root.gridRows || 3)
                                Rectangle { width: (parent.width - ((root.gridColumns || 3) - 1)) / (root.gridColumns || 3); height: (parent.height - ((root.gridRows || 3) - 1)) / (root.gridRows || 3); color: "#f2f2f2"; border.color: "#d0d0d0"; border.width: 1 }
                            }
                        }
                    }
                    BusyIndicator {
                        anchors.centerIn: parent; width: 32; height: 32; visible: running
                        running: root.adoptingDraft || root.controller.preparing || root.controller.loadingPage
                            || sheetImage.status === Image.Loading
                    }
                    ColumnLayout {
                        anchors.centerIn: parent; width: Math.min(320, parent.width - 32)
                        visible: root.controller.ready && root.controller.pagePreviewError.length > 0
                        Label {
                            Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap
                            text: root.controller.pagePreviewError; color: Theme.danger
                        }
                        ShapeButton {
                            Layout.alignment: Qt.AlignHCenter; text: qsTr("Retry preview")
                            onClicked: root.controller.showPage(root.controller.requestedPageIndex)
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        objectName: "cardPrintSummary"; Layout.fillWidth: true; Layout.minimumWidth: 0
                        text: root.controller.ready ? qsTr("Cards per sheet %1 · Copies %2 · Sheets %3 · Pages %4")
                            .arg(root.controller.plan.slots_per_page).arg(root.controller.plan.total_copies)
                            .arg(root.controller.plan.sheet_count).arg(root.controller.plan.page_count) : ""
                        color: Theme.muted; font.pixelSize: 11; wrapMode: Text.Wrap
                    }
                    ShapeIconButton {
                        objectName: "cardPrintPrevious"; source: "../../icons/back.svg"; toolTipText: qsTr("Previous page")
                        enabled: root.controller.ready && root.controller.requestedPageIndex > 0
                        onClicked: root.controller.showPage(root.controller.requestedPageIndex - 1)
                    }
                    Label { text: root.controller.ready ? (root.controller.requestedPageIndex + 1) + " / " + root.controller.plan.page_count : "—"; color: Theme.text; font.pixelSize: 11 }
                    ShapeIconButton {
                        objectName: "cardPrintNext"; source: "../../icons/back.svg"; iconRotation: 180; toolTipText: qsTr("Next page")
                        enabled: root.controller.ready && root.controller.requestedPageIndex + 1 < (root.controller.plan.page_count || 0)
                        onClicked: root.controller.showPage(root.controller.requestedPageIndex + 1)
                    }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true; visible: (root.draftError || root.controller.error).length > 0
            Label { Layout.fillWidth: true; text: (root.problemTitle.length ? qsTr("Card: %1").arg(root.problemTitle) + " · " : "") + (root.draftError || root.controller.error); textFormat: Text.PlainText; color: Theme.danger; wrapMode: Text.Wrap; font.pixelSize: 11 }
            ShapeButton {
                objectName: "cardPrintFixCard"; visible: root.problemTitle.length > 0; enabled: !root.busy
                text: qsTr("Edit this card")
                onClicked: {
                    const cardId = root.controller.problemCardId
                    if (root.closeLayout()) root.editCardRequested(cardId)
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true; spacing: 14
            ShapeButton { objectName: "cardPrintClose"; text: qsTr("Back to cards"); enabled: !root.busy; onClicked: root.closeLayout() }
            Label {
                Layout.fillWidth: true
                text: root.adoptingDraft ? qsTr("Accepting the card version…")
                    : root.controller.preparing ? (root.pendingDraft ? qsTr("Checking the draft for printing…") : qsTr("Preparing print preview…"))
                    : root.controller.running ? root.controller.status
                    : root.controller.loadingPage || sheetImage.status === Image.Loading
                        ? qsTr("Rendering page %1…").arg(root.controller.requestedPageIndex + 1)
                    : root.controller.status || (root.controller.ready ? qsTr("Export the PDF, then print at 100% / Actual size.") : "")
                color: Theme.muted; wrapMode: Text.Wrap; font.pixelSize: 11
            }
            ShapeButton { objectName: "cardPrintOpenPdf"; text: qsTr("Open PDF"); visible: root.controller.exportedPdf.toString().length > 0 && !refreshTimer.running; enabled: !root.controller.running; onClicked: root.controller.openExportedPdf() }
            ShapeButton { objectName: "cardPrintExport"; iconSource: "../../icons/export.svg"; text: root.controller.running ? qsTr("Exporting…") : qsTr("Export PDF…"); primary: true; enabled: root.controller.ready && !root.busy && !refreshTimer.running; onClicked: root.beginExport() }
        }
    }
}
