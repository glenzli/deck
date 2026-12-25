.pragma library
.import "CardListImport.js" as CardListImport

// A chat proposal edits the same detached CardKit composition that the inspector saves.
// Existing card IDs and material versions are never supplied by the model as new identities.
const cardFields = new Set(["title", "card_type", "cost", "rules", "stats", "flavor", "art_prompt",
    "quantity", "artwork", "text_material", "layout", "template_fields", "palette"])
const setFields = new Set(["name", "brief", "style", "canvas_width", "canvas_height", "layout", "back", "front_template"])
const containers = new Set(["layout", "template_fields", "front_template", "back"])
const reserved = new Set(["__proto__", "constructor", "prototype"])

function own(object, key) { return Object.prototype.hasOwnProperty.call(object, key) }
function copy(value) { return JSON.parse(JSON.stringify(value)) }
function requireEdit(condition, code = "draft_edit") { if (!condition) throw new Error(code) }
function exactKeys(object, keys) {
    return Object.keys(object).length === keys.length && keys.every(key => own(object, key))
}
function safeValue(value, depth = 0) {
    if (depth > 12) return false
    if (value === null || typeof value !== "object") return typeof value !== "number" || Number.isFinite(value)
    return Object.keys(value).every(key => !reserved.has(key) && safeValue(value[key], depth + 1))
}

function patch(target, path, value, clear) {
    let holder = target
    for (const key of path.slice(0, -1)) {
        requireEdit(holder && typeof holder === "object", "draft_path")
        if (Array.isArray(holder)) requireEdit(/^(0|[1-9]\d*)$/.test(key) && Number(key) < holder.length, "draft_path")
        if (!own(holder, key)) holder[key] = {}
        holder = holder[key]
    }
    requireEdit(holder && typeof holder === "object", "draft_path")
    const key = path[path.length - 1]
    if (Array.isArray(holder)) requireEdit(!clear && /^(0|[1-9]\d*)$/.test(key) && Number(key) < holder.length, "draft_path")
    if (clear) delete holder[key]
    else holder[key] = copy(value)
}

function refs(composition) {
    const sources = [composition.front_template?.source, composition.back?.artwork]
    for (const card of composition.cards) sources.push(card.artwork, card.text_material)
    return sources.filter(Boolean).map(pin => JSON.stringify([pin.artifact_id, pin.revision_id]))
}

function prepare(initial, request, payload, allocateId) {
    const bytes = CardListImport.utf8Length(payload)
    requireEdit(bytes >= 0 && bytes <= 48 * 1024)
    const changes = JSON.parse(payload)
    requireEdit(Array.isArray(changes) && changes.length > 0 && changes.length <= 64 && safeValue(changes))
    const next = copy(initial)
    const ids = new Set(initial.cards.map(card => card.id))
    const allowed = new Set(request.ids)
    const inserted = [], affected = new Set(), shared = new Set()
    let reordered = false
    for (const change of changes) {
        requireEdit(change && typeof change === "object" && Array.isArray(change.card_ids))
        const targets = new Set(change.card_ids)
        requireEdit(targets.size === change.card_ids.length && [...targets].every(id => allowed.has(id)
            && next.cards.some(card => card.id === id)), "target")
        if (change.op === "set" || change.op === "clear") {
            const clear = change.op === "clear", path = change.path
            requireEdit(exactKeys(change, clear ? ["op", "card_ids", "path"] : ["op", "card_ids", "path", "value"])
                && Array.isArray(path) && path.length >= 1 && path.length <= 8
                && path.every(key => typeof key === "string" && key.length > 0 && key.length <= 128 && !reserved.has(key)), "draft_path")
            const root = path[0]
            requireEdit((targets.size ? cardFields : setFields).has(root)
                && (path.length === 1 || containers.has(root))
                && (root !== "front_template" || path[1] === "palettes"), "draft_path")
            if (targets.size) {
                for (const card of next.cards) {
                    if (!targets.has(card.id)) continue
                    patch(card, path, change.value, clear)
                    affected.add(card.id)
                }
            } else {
                patch(next, path, change.value, clear)
                shared.add(root)
            }
            continue
        }
        if (change.op === "add") {
            requireEdit(exactKeys(change, ["op", "card_ids", "value"]) && !targets.size
                && change.value && typeof change.value === "object" && !Array.isArray(change.value)
                && Object.keys(change.value).every(key => cardFields.has(key)))
            requireEdit(next.cards.length < 64, "capacity")
            const id = allocateId(ids)
            ids.add(id)
            inserted.push(id)
            next.cards.push(Object.assign({id, title: "", rules: "", quantity: 1}, copy(change.value)))
            continue
        }
        requireEdit(targets.size > 0, "target")
        if (change.op === "remove") {
            requireEdit(exactKeys(change, ["op", "card_ids"]) && next.cards.length > targets.size)
            next.cards = next.cards.filter(card => !targets.has(card.id))
        } else if (change.op === "duplicate") {
            requireEdit(exactKeys(change, ["op", "card_ids"]) && next.cards.length + targets.size <= 64, "capacity")
            const copies = []
            for (const card of next.cards) {
                copies.push(card)
                if (!targets.has(card.id)) continue
                const id = allocateId(ids)
                ids.add(id)
                inserted.push(id)
                copies.push(Object.assign(copy(card), {id}))
            }
            next.cards = copies
        } else if (change.op === "move") {
            requireEdit(exactKeys(change, ["op", "card_ids", "before"]) && (change.before === null
                || (!targets.has(change.before) && next.cards.some(card => card.id === change.before))), "target")
            const current = new Map(next.cards.map(card => [card.id, card]))
            next.cards = next.cards.filter(card => !targets.has(card.id))
            const position = change.before === null ? next.cards.length : next.cards.findIndex(card => card.id === change.before)
            next.cards.splice(position, 0, ...change.card_ids.map(id => current.get(id)))
            reordered = true
        } else requireEdit(false)
        for (const id of targets) affected.add(id)
    }
    const known = new Set([...refs(initial), ...(request.materialPins || [])])
    requireEdit(refs(next).every(pin => known.has(pin)), "draft_material")
    requireEdit(JSON.stringify(initial) !== JSON.stringify(next), "draft_no_change")
    return {kind: "edit_card_set", next, inserted, affected: [...affected], shared: [...shared], reordered}
}
