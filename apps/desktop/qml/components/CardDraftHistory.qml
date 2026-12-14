import QtQml

QtObject {
    property var undoStack: []
    property var redoStack: []
    property string editGroup: ""
    readonly property bool canUndo: undoStack.length > 0
    readonly property bool canRedo: redoStack.length > 0

    function remember(composition, cardId, group = "", batchId = "") {
        const previous = undoStack[undoStack.length - 1]
        const grouped = batchId ? previous && previous.batchId === batchId : group && group === editGroup
        if (!grouped)
            undoStack = undoStack.slice(-47).concat([{composition, cardId, batchId}])
        redoStack = []
        editGroup = group
    }

    function restore(redo, current, cardId, apply) {
        const entries = redo ? redoStack : undoStack
        if (!entries.length) return false
        const previous = entries[entries.length - 1]
        if (!apply(previous.composition, previous.cardId)) return false
        const here = {composition: current, cardId}
        if (redo) {
            redoStack = entries.slice(0, -1)
            undoStack = undoStack.concat([here])
        } else {
            undoStack = entries.slice(0, -1)
            redoStack = redoStack.concat([here])
        }
        editGroup = ""
        return true
    }

    function clear() {
        undoStack = []
        redoStack = []
        editGroup = ""
    }
}
