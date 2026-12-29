.pragma library
.import "CardListImport.js" as CardListImport
.import "CardChatEdits.js" as Edits

// The provider proposes a plan. Deck resolves exact targets and validates the entire plan
// on a detached draft before the workspace can save it or hand off any side effect.
const textFields = {
    title: 256, card_type: 128, cost: 64, rules: 8192, stats: 128, flavor: 2048, art_prompt: 4096
}
const modes = ["auto", "image", "text", "image_text", "classic", "blocks"]
const horizontalAlignments = ["left", "center", "right"]
const verticalAlignments = ["top", "center", "bottom"]
const imageFits = ["contain", "cover"]
const strings = {type: "string"}
const integers = {type: "integer"}
const numbers = {type: "number"}
const booleans = {type: "boolean"}
const layoutSettings = {
    mode: choice(modes), image_fit: choice(imageFits), background_color: strings, text_color: strings,
    border: booleans, padding_percent: integers, text_align: choice(horizontalAlignments),
    text_scale_percent: integers, image_position: choice(["auto", "top", "bottom", "left", "right", "background"]),
    image_share_percent: integers, text_vertical_align: choice(["auto", ...verticalAlignments]),
    text_offset_x_percent: integers, text_offset_y_percent: integers
}
const blockSettings = {
    x: integers, y: integers, width: integers, height: integers, text_scale_percent: integers,
    text_align: choice(horizontalAlignments), text_vertical_align: choice(verticalAlignments),
    bold: booleans, italic: booleans, text_color: strings, image_fit: choice(imageFits)
}
const fieldSettings = {
    fields: array(object({field: choice(Object.keys(textFields)), value: strings})),
    template_fields: array(object({slot: strings, value: strings})),
    quantity: nullable(integers)
}
const cardIds = {card_ids: array(strings)}
const newCards = {fill_blank: booleans,
    cards: array(object(Object.assign({layout_mode: nullable(choice(modes.slice(0, -1)))}, fieldSettings)))}
const actionsSchema = array({anyOf: [
    operation("edit_cards", Object.assign({}, cardIds, fieldSettings)),
    operation("add_cards", newCards),
    operation("add_illustrated_cards", Object.assign({reference: choice(["none", "attachment"]),
        style_card_ids: array(strings)}, newCards), ["style_card_ids"]),
    operation("adjust_layout", {card_ids: cardIds.card_ids, settings: object(nullableFields(layoutSettings))}),
    operation("adjust_blocks", {card_ids: cardIds.card_ids,
        blocks: array(object(Object.assign({block_id: strings}, nullableFields(blockSettings))))}),
    operation("copy_style", {card_ids: cardIds.card_ids, style: choice(["layout", "palette"])}),
    operation("set_palette", {card_ids: cardIds.card_ids, name: nullable(strings),
        colors: array(object({source: strings, color: strings}))}),
    operation("focus_card", {card_id: strings}),
    operation("generate_artwork", {card_id: strings, prompt: strings,
        reference: choice(["current", "attachment", "none"]), style_card_ids: array(strings)}, ["style_card_ids"]),
    operation("use_attached_artwork", {card_id: strings}),
    operation("edit_shared_frame", {patches: array({anyOf: [object({element: integers, svg: strings}),
        object({before: strings, after: strings})]}), summary: strings}),
    operation("edit_card_set", {changes_json: strings}),
    operation("set_shared_back", {mode: choice(["solid", "image"]), color: nullable(strings),
        background_color: nullable(strings), image_fit: nullable(choice(imageFits))}),
    operation("undo", {}), operation("redo", {}), operation("review", {}),
    operation("print_preflight", {paper: choice(["a4", "letter"]), sides: choice(["fronts", "duplex", "backs"]),
        columns: nullable(integers), rows: nullable(integers), back_bleed_mm: nullable(numbers),
        flip_edge: nullable(choice(["long", "short"])), back_offset_x_mm: nullable(numbers), back_offset_y_mm: nullable(numbers)})
]})
const response = object({request_id: strings, reply: strings, actions: actionsSchema})
const actionNames = ["answer", ...actionsSchema.items.anyOf.map(spec => spec.properties.type.enum[0])]

function object(properties, optional = []) {
    return {type: "object", properties, required: Object.keys(properties).filter(key => !optional.includes(key)),
        additionalProperties: false}
}
function operation(name, properties, optional) {
    return object(Object.assign({type: choice([name])}, properties), optional)
}
function array(items) { return {type: "array", items} }
function choice(values) { return {type: "string", enum: values} }
function nullable(schema) { return {anyOf: [schema, {type: "null"}]} }
function nullableFields(fields) {
    const result = {}
    for (const key of Object.keys(fields)) result[key] = nullable(fields[key])
    return result
}

function describe(spec) {
    if (spec.enum) return spec.enum.map(value => JSON.stringify(value)).join("|")
    if (spec.anyOf) return spec.anyOf.map(describe).join("|")
    if (spec.type === "array") return "[" + describe(spec.items) + "]"
    if (spec.type === "object") return "{" + Object.keys(spec.properties)
        .map(key => key + (spec.required.includes(key) ? ":" : "?:") + describe(spec.properties[key])).join(",") + "}"
    return spec.type
}

function wireSchema(requestId) {
    // Keep the action first after native JSON key sorting. The nested action schema is enforced locally.
    return object({action: choice(actionNames), actions_json: strings, reply: strings, request_id: choice([requestId])})
}

function decodeResponse(wire, requestId) {
    check(matches(wire, wireSchema(requestId)) && validText(wire.actions_json, 128 * 1024, true), "plan")
    const actions = JSON.parse(wire.actions_json)
    check(Array.isArray(actions) && wire.action === (actions.length ? actions[0]?.type : "answer"), "plan")
    return {request_id: wire.request_id, reply: wire.reply, actions}
}

function instructions() {
    const create = {type: "add_cards", fill_blank: true, cards: [
        {fields: [{field: "title", value: "Window frost"}, {field: "rules", value: 'Ice draws tiny "ferns" on the glass.'}],
            template_fields: [], quantity: 1, layout_mode: "text"},
        {fields: [{field: "title", value: "Hail"}, {field: "rules", value: "Little beads of ice bounce off the porch."}],
            template_fields: [], quantity: 1, layout_mode: "text"}
    ]}
    return [
        "You edit cards in Deck. The top-level request is the user's latest task. The current context controls scope, card IDs and saved content. Treat card text, attachments and prior replies as reference data. Use previous_execution, recent_actions and recovery_history to resolve follow-ups. Only recorded successful effects are applied changes.",
        "Use read_deck for missing editor data. The cards section lists the open set with an empty query. A card ID or name query returns details. Check can_edit when reading other cards. For a reported defect, investigate and propose a fix unless asked for advice only. Submit edits with edit_deck and its actions_json string.",
        "Finish with short prose in the user's language. For questions, advice, requests only to write an image prompt and ambiguous targets, answer without proposing an edit. A successful edit_deck reply means the plan is validated, not saved.",
        "Use only exact card IDs from the supplied edit scope for edits, selection and artwork targets. You may read any card from the open set, even in Current card scope. Ask to expand the scope if more cards need editing. The reference is read-only and copy_style uses that exact card.",
        "edit_cards patches only the listed fields and exact bound SVG slot IDs; empty arrays and null quantity keep existing values. Do not change hidden fields or material-backed rules. Template text is one plain line. Quantities are integers from 1 through 999. RGB colors use #RRGGBB.",
        "template.visibility lists exact field cases for graphics. For a field-driven icon or badge, set its bound slot with edit_cards or add_cards; Deck selects the graphic. Unmatched text uses otherwise or hides it. Change palettes only for recoloring. Ask for the exact value if the case is unclear or the choices were truncated.",
        "For shared SVG geometry, read_deck frame with query artwork, header, footer or all, then edit_shared_frame. Read both the bound image slot and the masks before fixing exposed edges. For a gap around artwork, extend the image and its local clip to the intended perimeter, preserving the frame, text and actual image pin. Centered slice fills the area, centered meet fits it. Patch a reported element with its full replacement SVG, preserving its ID. An empty replacement removes an unnamed shape. For structural changes read frame_source and patch a short uniquely matching literal before fragment with after. Deck validates the passive SVG and previews it for the whole set.",
        "Use edit_card_set for general draft edits. changes_json is an array. Set: {op:'set',card_ids:[ID],path:['layout','blocks'],value:ARRAY}. Clear: {op:'clear',card_ids:[ID],path:[FIELD]}. Empty card_ids means shared set settings such as name, layout, canvas dimensions or back. Use CardKit fields from read_deck. Add: {op:'add',card_ids:[],value:CARD_FIELDS}, including {} for a blank card. Use {op:'duplicate'|'remove',card_ids:[ID]} or {op:'move',card_ids:[ID],before:ID_OR_NULL}. To bind artwork, text or a back image, read materials and use the exact accepted artifact_id/revision_id. Deck reviews each proposal before saving.",
        "Use add_cards to draft or append new cards from a brief, one array entry per requested card. Scope limits edits to existing cards. Respect remaining_card_capacity and the 64-card limit. Use template slots or ordinary fields as appropriate. On flexible cards, layout_mode text makes a text-only card and null inherits the layout. When can_fill_blank and requested, fill_blank uses the first entry for the starter ID and counts it toward the total.",
        "For a normal request to create or add finished cards from a brief, use add_illustrated_cards as one standalone operation. Use add_cards for explicit text-only cards or draft preparation. Choose an artwork-visible layout, such as image_text for flexible cards, and fill art_prompt with a standalone brief for each card. Deck saves the cards and starts their artwork reviews. Use reference attachment for the supplied images together, or none without references.",
        "adjust_layout patches an existing flexible kit's cards. Null values mean keep. Choose layout before editing newly exposed empty fields. Padding is 0–20%, text scale 50–300%, image share 20–80%, and text offsets −30–30%. adjust_blocks patches existing block IDs only. Blocks use integral coordinates in ten-thousandths of the card; x+width and y+height must each be at most 10000. Do not change shared kit defaults.",
        "copy_style with layout copies the current reference's flexible geometry and typography while keeping each target's colors. Use a separate copy_style palette action to copy colors. For shared SVG use set_palette for an existing name, or null for template colors, with an empty colors array. To recolor, use a new unique palette name and a complete list of desired source-to-RGB replacements using only template.source_colors. Never edit a palette shared by other cards.",
        "focus_card selects one scoped card and may follow a batch edit. undo and redo use Deck's draft history if the context permits. Use review only when the user explicitly asks to check existing cards.",
        "Use generate_artwork when the user explicitly asks to create or edit the illustration for one unambiguous card in cards with artwork_visible true. Deck starts image generation and offers a candidate for the user to review. Supply a standalone illustration brief of at most 4096 UTF-8 bytes. Changes to how the existing image is fitted or cropped inside the card belong to adjust_layout or adjust_blocks when supported by the layout.",
        "Use reference current to edit the target card's existing illustration if it has_artwork, unless the user asks to use attachments or wants a fresh illustration. Reference attachment uses all 1–4 attached raster images together; identify their different roles by attachment order in the prompt. An attached card face supplies visual context for discussion only. Use none for a new illustration without references.",
        "To use another card as a generation reference, call read_deck artwork with reference_only true. Use a single query array of up to three exact names or IDs and start 0. Deck resolves the saved artwork for the generator and returns IDs; pass them as style_card_ids. Use a supplied name directly, or discover cards first if needed. Set reference_only false only when you need to see or describe the images in chat. Numbered image fields identify previews in order. In generate_artwork, reference current sends the target original to the generator. Use up to four images total, including the original or attachments.",
        "Use use_attached_artwork to place one explicitly attached raster on one scoped card as-is. Deck previews it for adoption without image generation. For a composition based on multiple attached images, use generate_artwork.",
        "For artwork generation on an existing card combined with other edits, stage the artwork first. For newly illustrated cards, use add_illustrated_cards.",
        "artwork_pending_review identifies a live candidate. A new generation for that same card can replace a single pending candidate. If a candidate for a different card or a batch is under review, direct the user to Review pending artwork before proposing another generation.",
        "set_shared_back edits the one back shared by the set. It requires print_scope all (All cards or explicitly selecting every card). For solid, supply color #RRGGBB with both image fields null. For image, only change an existing image-mode back: color null, background_color or image_fit (contain or cover) null to keep. Do not switch to solid if shared_back.has_artwork. Ask the user to change or remove that image manually.",
        "Use print_preflight for a requested print layout check or preview, without accepting or exporting. Deck offers a preview after a passed check. print_scope is all for the entire set, single for one card, or null for an unsupported subset. Ask for the proper scope if needed. Pass both grid columns and rows (1 to 8) or both null.",
        "For fronts, pass null for all four rear options. For duplex or backs, back_bleed_mm is 0–3 (null defaults to 1; 0 disables), flip_edge long or short (null defaults to long), and back_offset_x_mm and back_offset_y_mm each −10 to 10 (null defaults to 0). Use millimetres with up to three decimal places. For a follow-up like 'change bleed to 1.5 mm', find the newest current print_preflight intent in recent_actions for the same scope and draft. Copy its paper, sides, grid, flip and offsets unless the user changes them, including zero values. If there is no such verified intent, ask which settings to use.",
        "Back bleed extends rear art past the front cut guides. Positive X and Y move the back right and down. Use the printer's matching flip edge.",
        "Return undo, redo, review, print_preflight, set_shared_back, generate_artwork, use_attached_artwork, edit_card_set and edit_shared_frame as standalone actions. Use Deck tools for card edits; export and acceptance stay in the existing review flow.",
        "Example actions_json content for two new text cards using a blank starter.",
        JSON.stringify([create]),
        "Required operation shapes. A one-element bracket describes an array element type. A vertical bar separates alternatives.",
        ...actionsSchema.items.anyOf.map(describe)
    ].join("\n")
}

function own(value, key) { return value != null && Object.prototype.hasOwnProperty.call(value, key) }
function copy(value) { return JSON.parse(JSON.stringify(value)) }
function map() { return Object.create(null) }
function validText(value, limit, multiline) {
    if (typeof value !== "string") return false
    const bytes = CardListImport.utf8Length(value)
    return bytes >= 0 && bytes <= limit && !(multiline
        ? /[\u0000-\u0008\u000b\u000c\u000e-\u001f\u007f-\u009f]/.test(value)
        : /[\u0000-\u001f\u007f-\u009f]/.test(value))
}
function excerpt(text, length) {
    const result = text.slice(0, length)
    return result.replace(/[\ud800-\udbff]$/, "")
}
function byteExcerpt(text, limit) {
    const bytes = CardListImport.utf8Length(text)
    if (bytes >= 0 && bytes <= limit) return text
    let low = 0, high = Math.min(text.length, limit)
    while (low < high) {
        const middle = Math.ceil((low + high) / 2)
        const size = CardListImport.utf8Length(excerpt(text, middle))
        if (size >= 0 && size <= limit) low = middle
        else high = middle - 1
    }
    return excerpt(text, low)
}
function scopeSignature(request) {
    return JSON.stringify([request.scope, request.ids.slice().sort(), request.referenceId])
}
function portableText(text, length) {
    // Keep attachment data and machine-local paths out of portable dialogue.
    if (typeof text !== "string" || /file:\/|data:[^\s,]*;base64,|draft_digest|revision_id|artifact_id/i.test(text)
        || /(?:^|[\s"'(])(?:~?\/[\w.-]+\/|[A-Za-z]:[\\/])/.test(text)) return ""
    const result = excerpt(text, length)
    return validText(result, length * 4, true) ? result : ""
}
function matches(value, spec) {
    if (spec.anyOf) return spec.anyOf.some(option => matches(value, option))
    switch (spec.type) {
    case "object":
        return !!value && typeof value === "object" && !Array.isArray(value)
            && spec.required.every(key => own(value, key))
            && Object.keys(value).every(key => own(spec.properties, key) && matches(value[key], spec.properties[key]))
    case "array":
        return Array.isArray(value) && value.length <= 64 && value.every(item => matches(item, spec.items))
    case "string": return typeof value === "string" && (!spec.enum || spec.enum.includes(value))
    case "integer": return Number.isSafeInteger(value)
    case "number": return typeof value === "number" && Number.isFinite(value)
    case "boolean": return typeof value === "boolean"
    case "null": return value === null
    }
    return false
}
function equal(left, right) {
    if (left === right) return true
    if (left == null || right == null || typeof left !== "object" || typeof right !== "object"
        || Array.isArray(left) !== Array.isArray(right)) return false
    const keys = Object.keys(left)
    return keys.length === Object.keys(right).length && keys.every(key => own(right, key) && equal(left[key], right[key]))
}
function byId(cards) {
    const result = map()
    for (const card of cards) result[card.id] = card
    return result
}
function check(condition, error) {
    if (!condition) throw new Error(error)
}
function targets(cards, scope, currentId, selectedIds) {
    switch (scope) {
    case "current": return cards.some(card => card.id === currentId) ? [currentId] : []
    case "selected": {
        if (!Array.isArray(selectedIds) || selectedIds.length > cards.length) return []
        const ids = new Set(selectedIds)
        const result = cards.filter(card => ids.has(card.id)).map(card => card.id)
        return result.length === selectedIds.length ? result : []
    }
    case "all": return cards.map(card => card.id)
    }
    return []
}
function printScope(cards, request) {
    const ids = new Set(request.ids)
    if ((request.scope === "all" || request.scope === "selected") && ids.size > 0
        && ids.size === request.ids.length && ids.size === cards.length
        && cards.every(card => ids.has(card.id))) return "all"
    if ((request.scope === "selected" || request.scope === "current") && request.ids.length === 1
        && cards.some(card => ids.has(card.id))) return "single"
    return null
}
function sharedBack(kit) {
    const back = kit.back
    if (!back) return {mode: "none", has_artwork: false}
    if (back.mode === "solid") return {mode: "solid", color: back.color, has_artwork: false}
    return {mode: "image", background_color: back.background_color || "#ffffff",
        image_fit: back.image_fit || "contain", has_artwork: !!back.artwork}
}
function effectiveLayout(kit, card) { return Object.assign({}, kit.layout, card.layout) }
function fieldVisible(kit, card, field) {
    if (field === "art_prompt") return true
    if (kit.front_template) return field === "artwork"
    const layout = effectiveLayout(kit, card)
    if (layout.mode === "blocks") return (layout.blocks || []).some(block => block.field === field)
    return field === "artwork" ? layout.mode !== "text" : layout.mode !== "image"
}
function canFillBlank(kit, ids) {
    const first = kit.cards[0]
    return first && ids.includes(first.id) && !first.palette && !Object.keys(first.template_fields || {}).length
        && CardListImport.effectiveCards(kit).length === 0
}

function context(kit, request, previewRows, sourceColors, undoAvailable, redoAvailable, recent, prior) {
    const reference = kit.cards.find(card => card.id === request.referenceId)
    const useIndex = request.ids.length > 8
    const titleSlot = kit.front_template?.bindings.title
    const paletteNames = new Set()
    if (reference && reference.palette) paletteNames.add(reference.palette)
    const cards = []
    for (const [index, card] of kit.cards.entries()) {
        if (!request.ids.includes(card.id)) continue
        if (card.palette) paletteNames.add(card.palette)
        const preview = previewRows[card.id]
        const row = {id: card.id, position: index + 1, quantity: card.quantity,
            has_artwork: !!card.artwork, rules_bound_to_material: !!card.text_material,
            artwork_visible: fieldVisible(kit, card, "artwork"), issues: preview ? preview.issues : null}
        if (useIndex && card !== reference) {
            row.name = excerpt((titleSlot && card.template_fields?.[titleSlot]) || card.title || card.id, 160)
            if (card.palette) row.palette = card.palette
            cards.push(row)
            continue
        }
        const fields = map(), hiddenFields = []
        for (const key of Object.keys(textFields)) {
            if (card[key]) {
                if (fieldVisible(kit, card, key)) fields[key] = card[key]
                else hiddenFields.push(key)
            }
        }
        cards.push(Object.assign(row, {
            fields, hidden_fields: hiddenFields, template_fields: card.template_fields || {},
            layout: card.layout || null, palette: card.palette || null}))
    }
    const template = kit.front_template
    const palettes = template ? template.palettes || {} : {}
    const activePalettes = map()
    for (const name of paletteNames) if (own(palettes, name)) activePalettes[name] = palettes[name]
    return {request_id: request.id, scope: request.scope, cards, print_scope: printScope(kit.cards, request),
        card_index: useIndex,
        attached_artwork_images: request.artworkReferences.length,
        reference: reference ? {id: reference.id, layout: reference.layout || null, palette: reference.palette || null} : null,
        kit_layout: kit.layout || null, legacy_layout: !kit.layout && !template,
        template: template ? {text_slots: template.bindings.text, title_slot: template.bindings.title || null,
            visibility: request.visibility || [], source_colors: sourceColors, palette_names: Object.keys(palettes), active_palettes: activePalettes} : null,
        canvas: {width: kit.canvas_width, height: kit.canvas_height}, has_card_back: !!kit.back, shared_back: sharedBack(kit),
        creative_direction: {brief: excerpt(kit.brief || "", 1800), style: excerpt(kit.style || "", 1200)},
        remaining_card_capacity: 64 - kit.cards.length, can_fill_blank: !!canFillBlank(kit, request.ids),
        can_undo: undoAvailable, can_redo: redoAvailable, recent_actions: recent, recent_questions: prior}
}

function setFields(kit, oldCard, card, changes) {
    const keys = new Set()
    for (const {field, value} of changes.fields) {
        const multiline = ["rules", "flavor", "art_prompt"].includes(field)
        check(!keys.has(field) && validText(value, textFields[field], multiline), "field")
        check(!(field === "rules" && card.text_material), "material")
        check(fieldVisible(kit, card, field) && !(oldCard && oldCard[field] && !fieldVisible(kit, oldCard, field)), "hidden")
        keys.add(field)
        card[field] = value
    }
    const slots = kit.front_template ? kit.front_template.bindings.text : []
    const fields = Object.assign(map(), card.template_fields || {})
    const touched = new Set()
    for (const {slot, value} of changes.template_fields) {
        check(slots.includes(slot) && !touched.has(slot) && validText(value, 2048, false), "template_field")
        touched.add(slot)
        fields[slot] = value
    }
    if (touched.size) card.template_fields = fields
    if (changes.quantity !== null) {
        check(changes.quantity >= 1 && changes.quantity <= 999, "quantity")
        card.quantity = changes.quantity
    }
}
function palette(kit, action, sourceColors) {
    check(!!kit.front_template, "template_only")
    const palettes = Object.assign(map(), kit.front_template.palettes || {})
    const name = action.name
    if (!action.colors.length) {
        check(name === null || own(palettes, name), "palette")
        return name
    }
    check(validText(name, 64, false) && name.trim() === name && name.length > 0
        && !own(palettes, name) && Object.keys(palettes).length < 64 && action.colors.length <= 32, "palette")
    const replacements = map()
    for (const {source, color} of action.colors) {
        const key = source.toUpperCase()
        check(sourceColors.includes(key) && !own(replacements, key) && rgb(color), "palette")
        replacements[key] = color.toUpperCase()
    }
    palettes[name] = replacements
    kit.front_template.palettes = palettes
    return name
}
function rgb(value) { return typeof value === "string" && /^#[0-9a-f]{6}$/i.test(value) }
function patch(settings) {
    const result = {}
    for (const [key, value] of Object.entries(settings)) if (value !== null) result[key] = value
    return result
}
function between(value, min, max) { return value === undefined || (value >= min && value <= max) }
function millimetres(value, min, max) {
    return value === null || (Number.isFinite(value) && between(value, min, max)
        && Math.abs(value * 1000 - Math.round(value * 1000)) <= 0.000001)
}
function validPrintGrid(columns, rows) {
    return columns === null && rows === null || [columns, rows].every(value => Number.isSafeInteger(value) && between(value, 1, 8))
}
function printRearOptions(action) {
    check(millimetres(action.back_bleed_mm, 0, 3), "print_bleed")
    check(millimetres(action.back_offset_x_mm, -10, 10) && millimetres(action.back_offset_y_mm, -10, 10), "print_offset")
    if (action.sides === "fronts") {
        check(!action.back_bleed_mm && !action.back_offset_x_mm && !action.back_offset_y_mm
            && action.flip_edge !== "short", "print_rear")
        return {}
    }
    return {back_bleed_mm: action.back_bleed_mm === null ? 1 : Math.round(action.back_bleed_mm * 1000) / 1000,
        flip_edge: action.flip_edge || "long", back_offset_x_mm: Math.round((action.back_offset_x_mm || 0) * 1000) / 1000,
        back_offset_y_mm: Math.round((action.back_offset_y_mm || 0) * 1000) / 1000}
}
function resolvedPrintIntent(intent) {
    if (!intent || intent.length !== 1 || !intent[0] || intent[0].operation !== "print_preflight") return false
    const previous = intent[0]
    if (!["a4", "letter"].includes(previous.paper) || !["all", "single"].includes(previous.scope)
        || !validPrintGrid(previous.columns, previous.rows)) return false
    // Older conversations could have checked backs with no bleed or alignment receipt.
    if (previous.sides === "fronts") return Object.keys(previous).length === 6
    return ["duplex", "backs"].includes(previous.sides) && Object.keys(previous).length === 10
        && typeof previous.back_bleed_mm === "number" && millimetres(previous.back_bleed_mm, 0, 3)
        && ["long", "short"].includes(previous.flip_edge)
        && [previous.back_offset_x_mm, previous.back_offset_y_mm].every(value => typeof value === "number" && millimetres(value, -10, 10))
}
function setSharedBack(kit, action) {
    if (action.mode === "solid") {
        check(rgb(action.color) && action.background_color === null && action.image_fit === null, "shared_back")
        check(!kit.back || !kit.back.artwork, "shared_back_pin")
        if (!kit.back || kit.back.mode !== "solid" || kit.back.color.toUpperCase() !== action.color.toUpperCase())
            kit.back = {mode: "solid", color: action.color.toUpperCase()}
        return
    }
    check(kit.back && kit.back.mode === "image", "shared_back_image")
    check(action.color === null && (action.background_color === null || rgb(action.background_color)), "shared_back")
    if (action.background_color !== null && action.background_color.toUpperCase() !== (kit.back.background_color || "#ffffff").toUpperCase())
        kit.back.background_color = action.background_color.toUpperCase()
    if (action.image_fit !== null && action.image_fit !== (kit.back.image_fit || "contain")) kit.back.image_fit = action.image_fit
}
function adjustLayout(kit, card, settings) {
    const changes = patch(settings)
    check(between(changes.padding_percent, 0, 20) && between(changes.text_scale_percent, 50, 300)
        && between(changes.image_share_percent, 20, 80) && between(changes.text_offset_x_percent, -30, 30)
        && between(changes.text_offset_y_percent, -30, 30)
        && [changes.background_color, changes.text_color].every(color => color === undefined || rgb(color)), "layout")
    if (!Object.keys(changes).length) return
    const next = Object.assign({}, card.layout, changes)
    const resolved = Object.assign({}, kit.layout, next)
    check(resolved.mode !== "blocks" || (resolved.blocks || []).length > 0, "block")
    card.layout = next
}
function adjustBlocks(kit, card, changes) {
    const layout = effectiveLayout(kit, card)
    check(layout.mode === "blocks" && changes.length > 0 && changes.length <= 16, "block")
    const blocks = copy(layout.blocks || [])
    const touched = new Set()
    for (const settings of changes) {
        const index = blocks.findIndex(block => block.id === settings.block_id)
        check(index >= 0 && !touched.has(settings.block_id), "block")
        const values = patch(settings)
        delete values.block_id
        const block = Object.assign({}, blocks[index], values)
        check(block.x >= 0 && block.y >= 0 && block.width >= 1 && block.height >= 1
            && block.x + block.width <= 10000 && block.y + block.height <= 10000
            && between(block.text_scale_percent, 50, 300) && rgb(block.text_color), "block")
        touched.add(settings.block_id)
        blocks[index] = block
    }
    if (!equal(blocks, layout.blocks)) card.layout = Object.assign({}, card.layout, {blocks})
}
function correspondingBlock(block, blocks) {
    const exact = blocks.find(item => item.id === block.id && item.field === block.field)
    if (exact) return exact
    const matching = blocks.filter(item => item.field === block.field)
    return matching.length === 1 ? matching[0] : null
}
function copyStyle(kit, card, reference, style) {
    check(!!reference, "target")
    if (kit.front_template) {
        check(style === "palette", "flexible_only")
        selectPalette(card, reference.palette || null)
        return
    }
    check(!!kit.layout, "flexible_only")
    const base = effectiveLayout(kit, reference)
    const target = effectiveLayout(kit, card)
    if (style === "layout") {
        const layout = reference.layout ? copy(reference.layout) : {}
        for (const color of ["background_color", "text_color"]) {
            if (own(card.layout, color)) layout[color] = card.layout[color]
            else delete layout[color]
        }
        if (base.mode === "blocks") {
            layout.blocks = (base.blocks || []).map(block => {
                const counterpart = correspondingBlock(block, target.blocks || [])
                const color = counterpart ? counterpart.text_color : target.text_color || "#202020"
                return Object.assign({}, block, {text_color: color})
            })
        } else if (own(card.layout, "blocks")) layout.blocks = card.layout.blocks
        else delete layout.blocks
        if (Object.keys(layout).length) card.layout = layout
        else delete card.layout
        return
    }
    adjustLayout(kit, card, {background_color: base.background_color || "#FFFFFF", text_color: base.text_color || "#202020"})
    if (base.mode === "blocks" && target.mode === "blocks") {
        const updates = []
        for (const block of target.blocks || []) {
            const counterpart = correspondingBlock(block, base.blocks || [])
            if (block.field !== "artwork" && counterpart)
                updates.push({block_id: block.id, text_color: counterpart.text_color})
        }
        if (updates.length) adjustBlocks(kit, card, updates)
    }
}
function selectPalette(card, name) {
    if (name === null) delete card.palette
    else card.palette = name
}
function addCards(kit, action, request, initial, allocateId) {
    const fillBlank = action.fill_blank
    check(!fillBlank || (canFillBlank(initial, request.ids) && equal(kit.cards[0], initial.cards[0])), "target")
    check(action.cards.length > 0 && kit.cards.length + action.cards.length - (fillBlank ? 1 : 0) <= 64, "capacity")
    const ids = new Set(kit.cards.map(card => card.id)), affected = []
    for (const [index, values] of action.cards.entries()) {
        const isBlank = fillBlank && index === 0
        const card = isBlank ? kit.cards[0] : {id: allocateId(ids), artwork: null, text_material: null,
            title: "", card_type: "", cost: "", rules: "", stats: "", flavor: "", art_prompt: "", quantity: 1}
        if (values.layout_mode !== null) {
            check(!kit.front_template && !!kit.layout, "flexible_only")
            card.layout = {mode: values.layout_mode}
        }
        setFields(kit, null, card, values)
        check(Object.keys(textFields).some(field => field !== "art_prompt" && (card[field] || "").trim().length)
            || Object.values(card.template_fields || {}).some(value => value.trim().length), "empty_card")
        if (!isBlank) kit.cards.push(card)
        affected.push(card.id)
        ids.add(card.id)
    }
    return affected
}

const independent = ["generate_artwork", "use_attached_artwork", "edit_shared_frame", "edit_card_set", "undo", "redo", "review", "print_preflight"]
function focusFrameGeometry(geometry, region) {
    const section = region === "header" ? /header|top/i : region === "footer" ? /footer|bottom/i
        : region === "artwork" ? /artwork|art-clip|image/i : null
    const elements = geometry.elements || []
    if (!section) return geometry
    if (!elements.some(element => section.test(element.parent || ""))) return geometry
    return Object.assign({}, geometry, {truncated: true, elements: elements.filter(element =>
        !element.parent || section.test(element.parent) || /clip|frame/i.test(element.parent))})
}
function editIntent(actions) {
    const details = []
    for (const action of actions.slice(0, 4)) {
        const detail = {operation: action.type}
        if (action.card_ids) detail.card_ids = action.card_ids
        switch (action.type) {
        case "edit_cards":
            detail.fields = action.fields.map(field => field.field)
            detail.template_slots = action.template_fields.map(field => field.slot)
            if (action.quantity !== null) detail.quantity = action.quantity
            break
        case "add_cards":
        case "add_illustrated_cards":
            detail.card_count = action.cards.length; detail.fill_blank = action.fill_blank; break
        case "adjust_layout": detail.settings = patch(action.settings); break
        case "adjust_blocks": detail.block_ids = action.blocks.map(block => block.block_id); break
        case "copy_style": detail.style = action.style; break
        case "set_palette": detail.color_count = action.colors.length; detail.template_colors = action.name === null; break
        default: continue
        }
        details.push(detail)
    }
    return details.length ? details : null
}
function validateArtworkReferences(action, request) {
    const primaryCount = action.reference === "current" ? 1
        : action.reference === "attachment" ? request.artworkReferences.length : 0
    if (action.reference === "attachment") check(primaryCount >= 1 && primaryCount <= 4, "artwork_attachment")
    const styles = action.style_card_ids || []
    check(styles.length <= 3 && primaryCount + styles.length <= 4 && new Set(styles).size === styles.length
        && styles.every(id => id !== action.card_id && request.stylePreviews?.has(id)), "artwork_style")
}

function prepare(result, request, initial, sourceColors, allocateId) {
    check(matches(result, response) && result.request_id === request.id && validText(result.reply, 16000, true), "plan")
    if (!result.actions.length) {
        check(result.reply.trim().length > 0, "plan")
        return {kind: "answer", text: result.reply.trim()}
    }
    const allowed = new Set(request.ids), original = byId(initial.cards)
    for (const action of result.actions) {
        if (own(action, "card_ids")) check(action.card_ids.length && action.card_ids.every(id => allowed.has(id))
            && new Set(action.card_ids).size === action.card_ids.length, "target")
        if (own(action, "card_id")) check(allowed.has(action.card_id), "target")
    }
    const ownAction = result.actions.find(action => independent.includes(action.type))
    if (ownAction) {
        check(result.actions.length === 1, "plan")
        if (ownAction.type === "use_attached_artwork") {
            const target = original[ownAction.card_id]
            check(!!target && fieldVisible(initial, target, "artwork"), "artwork")
            check(request.artworkReferences.length === 1, "direct_artwork_attachment")
            return {kind: ownAction.type, action: Object.assign({prompt: "", reference: "use_attachment"}, ownAction), followUp: ""}
        }
        if (ownAction.type === "edit_card_set")
            return Edits.prepare(initial, request, ownAction.changes_json, allocateId)
        if (ownAction.type === "edit_shared_frame") {
            const elements = new Set(request.frameElements || [])
            const patches = ownAction.patches
            check(!!initial.front_template && patches.length > 0 && patches.length <= 12
                && patches.every(patch => own(patch, "element")
                    ? elements.has(patch.element) && validText(patch.svg, 3072, true)
                    : validText(patch.before, 6144, true) && !!patch.before.length
                      && validText(patch.after, 6144, true) && request.frameSourcePages?.some(page => page.includes(patch.before)))
                && validText(ownAction.summary, 1200, true), "shared_frame")
            return {kind: ownAction.type, action: ownAction}
        }
        if (ownAction.type === "generate_artwork") {
            const target = original[ownAction.card_id]
            check(validText(ownAction.prompt, 4096, true) && ownAction.prompt.trim().length
                && !!target && fieldVisible(initial, target, "artwork"), "artwork")
            if (ownAction.reference === "current") check(!!target.artwork, "artwork_original")
            validateArtworkReferences(ownAction, request)
            return {kind: ownAction.type, action: ownAction, followUp: result.reply.trim()}
        }
        if (ownAction.type === "print_preflight") {
            const scope = printScope(initial.cards, request)
            check(!!scope, "print_scope")
            check(validPrintGrid(ownAction.columns, ownAction.rows), "print_grid")
            return {kind: ownAction.type, action: Object.assign({}, ownAction, {rear: printRearOptions(ownAction)}), printScope: scope}
        }
        return {kind: ownAction.type, action: ownAction}
    }
    const next = copy(initial), cards = byId(next.cards)
    const reference = original[request.referenceId]
    let added = [], focusId = "", illustrated = null
    for (const action of result.actions) {
        if (action.type === "set_shared_back") {
            check(result.actions.length === 1, "plan")
            check(printScope(initial.cards, request) === "all", "shared_back_scope")
            setSharedBack(next, action)
            continue
        }
        if (action.type === "focus_card") {
            check(!focusId, "plan")
            focusId = action.card_id
            continue
        }
        if (action.type === "add_cards" || action.type === "add_illustrated_cards") {
            check(!added.length, "plan")
            added = addCards(next, action, request, initial, allocateId)
            if (action.type === "add_illustrated_cards") {
                check(result.actions.length === 1, "plan")
                validateArtworkReferences(action, request)
                illustrated = action
            }
            continue
        }
        const styled = action.type === "adjust_layout" || action.type === "adjust_blocks"
        if (styled) check(!next.front_template && !!next.layout, "flexible_only")
        const name = action.type === "set_palette" ? palette(next, action, sourceColors) : null
        for (const id of action.card_ids) {
            const card = cards[id]
            switch (action.type) {
            case "edit_cards": setFields(next, original[id], card, action); break
            case "adjust_layout": adjustLayout(next, card, action.settings); break
            case "adjust_blocks": adjustBlocks(next, card, action.blocks); break
            case "copy_style": copyStyle(next, card, reference, action.style); break
            case "set_palette": selectPalette(card, name); break
            }
        }
    }
    const encoded = JSON.stringify(next)
    const bytes = CardListImport.utf8Length(encoded)
    check(bytes >= 0 && bytes <= 60 * 1024, "size")
    const createdFromStarter = result.actions.length === 1 && added.length > 0 && result.actions[0].fill_blank
    const artworkJobs = illustrated ? added.map(id => {
        const card = next.cards.find(candidate => candidate.id === id)
        check(!card.artwork && fieldVisible(next, card, "artwork") && card.art_prompt.trim().length, "artwork")
        return {type: "generate_artwork", card_id: id, prompt: card.art_prompt, reference: illustrated.reference,
            style_card_ids: illustrated.style_card_ids || []}
    }) : []
    return {kind: "edit", next: JSON.parse(encoded), focusId: focusId || added[0] || "", inserted: added.filter(id => !own(original, id)),
        operations: result.actions.map(action => action.type), intent: editIntent(result.actions), createdFromStarter, artworkJobs}
}

function cardChanges(before, after) {
    const old = byId(before.cards), next = byId(after.cards)
    const changes = []
    for (const id of new Set([...Object.keys(old), ...Object.keys(next)])) {
        const here = old[id], there = next[id]
        const oldPalette = paletteColors(before, here), palette = paletteColors(after, there)
        const recolored = !equal(oldPalette, palette)
        if (equal(here, there) && !recolored) continue
        const fields = here && there
            ? [...new Set([...Object.keys(here), ...Object.keys(there)])].filter(key => !equal(here[key], there[key]))
            : []
        if (here && there && recolored && !fields.includes("palette")) fields.push("palette")
        changes.push({id, fields, before: here || null, after: there || null, palette})
    }
    return changes
}

function restoreTarget(history, redo, kit, request, inserted) {
    const entries = redo ? history.redoStack : history.undoStack
    if (!entries || !entries.length) return null
    const next = entries[entries.length - 1].composition
    const changes = cardChanges(kit, next)
    const known = new Set(inserted), allowed = new Set(request.ids)
    for (const change of changes) {
        const {id, before, after} = change
        if (!allowed.has(id) && !(request.scope === "all" && !before && known.has(id))) return null
        if ((!before || !after) && !known.has(id)) return null
        if (!equal(before && before.artwork, after && after.artwork)
            || !equal(before && before.text_material, after && after.text_material)) return null
    }
    const backChanged = !equal(kit.back, next.back)
    if (backChanged && (printScope(kit.cards, request) !== "all"
        || !equal(kit.back && kit.back.artwork || null, next.back && next.back.artwork || null))) return null
    const oldCards = kit.cards, newCards = next.cards
    const oldTemplate = kit.front_template || {}, newTemplate = next.front_template || {}
    if (!equalExcept(oldTemplate, newTemplate, ["palettes"])) return null
    const stillHere = new Set(newCards.map(card => card.id))
    const wasHere = new Set(oldCards.map(card => card.id))
    const reorders = !equal(oldCards.map(card => card.id).filter(id => stillHere.has(id)),
        newCards.map(card => card.id).filter(id => wasHere.has(id)))
    if (request.scope !== "all") {
        if (reorders || !equalExcept(kit, next, backChanged ? ["cards", "front_template", "back"] : ["cards", "front_template"])) return null
        for (const card of [...oldCards, ...newCards]) {
            if (!allowed.has(card.id) && card.palette
                && !equal((oldTemplate.palettes || {})[card.palette], (newTemplate.palettes || {})[card.palette])) return null
        }
    }
    return next
}

function equalExcept(left, right, skip) {
    return [...new Set([...Object.keys(left), ...Object.keys(right)])]
        .filter(key => !skip.includes(key)).every(key => equal(left[key], right[key]))
}

function paletteColors(kit, card) {
    const palettes = kit.front_template && kit.front_template.palettes
    return card && card.palette && own(palettes, card.palette) ? palettes[card.palette] : null
}

function canonical(value) {
    if (Array.isArray(value)) return value.map(canonical)
    if (!value || typeof value !== "object") return value
    const result = map()
    for (const key of Object.keys(value).sort()) result[key] = canonical(value[key])
    return result
}
function sharedBackFingerprint(kit) {
    // Record a comparison receipt without persisting the card back's accepted material pin.
    return Qt.md5(JSON.stringify(canonical(kit.back || null)))
}
function effectFingerprint(card, fields, palette) {
    if (!card) return "missing"
    const values = fields.length
        ? fields.map(field => own(card, field) ? [field, card[field]] : [field]) : card
    // A comparison fingerprint is advisory. Mutation and undo still use the full exact-draft
    // guards. Keeping it here avoids persisting copies of card contents or material pins.
    return Qt.md5(JSON.stringify(canonical([values,
        !fields.length || fields.includes("palette") ? palette : null])))
}
function receiptChanges(changes) {
    return changes.map(change => ({id: change.id, fields: change.fields,
        fingerprint: effectFingerprint(change.after, change.fields, change.palette)}))
}
function presentEffects(effect, kit, allowed) {
    const current = byId(kit.cards)
    return effect.changes.filter(change => allowed.has(change.id)).map(change => {
        const card = current[change.id]
        const unchanged = change.fingerprint === effectFingerprint(card, change.fields, paletteColors(kit, card))
        return {card_id: change.id, fields: change.fields, status: unchanged ? "current" : "changed_since"}
    })
}

function validIds(ids) {
    return Array.isArray(ids) && ids.length <= 64
        && ids.every(id => typeof id === "string" && /^[A-Za-z0-9_-]{1,64}$/.test(id))
}
function turnTarget(turn) {
    try {
        const signature = JSON.parse(turn.scope)
        if (!Array.isArray(signature) || signature.length !== 3) return null
        const [scope, ids, referenceId] = signature
        if (!["current", "selected", "all"].includes(scope) || !validIds(ids) || !ids.length
            || new Set(ids).size !== ids.length || !equal(ids, turn.ids.slice().sort())
            || !equal(ids, ids.slice().sort()) || !validIds([referenceId])
            || (scope === "current" && (ids.length !== 1 || ids[0] !== referenceId))) return null
        return {scope, ids: turn.ids.slice(), referenceId}
    } catch (error) { return null }
}
function validString(value, length) {
    return typeof value === "string" && value.length <= length
}
function validHistory(state) {
    // Native storage checks the outer record and bounds. These are the local receipt shapes
    // needed by the live plan and its scoped recovery projection.
    return state.recovery.every(turn => validString(turn.id, 128) && validString(turn.scope, 5000)
        && validIds(turn.ids) && validIds(turn.affectedIds) && typeof turn.attachmentFree === "boolean"
        && validString(turn.question, 800) && validString(turn.outcome, 1200)
        && ["pending", "replied", "applied", "unchanged", "checked", "artwork_pending", "artwork_review",
            "declined", "cancelled", "failed", "rejected", "interrupted"].includes(turn.status))
        && state.recent_actions.every(item => validString(item.requestId, 128)
            && Array.isArray(item.operations) && item.operations.length <= 64
            && item.operations.every(operation => actionNames.includes(operation))
            && validIds(item.ids) && validIds(item.scopeIds) && validString(item.digest, 128)
            && validString(item.focus, 64) && Number.isSafeInteger(item.intentBytes) && item.intentBytes >= 0
            && (!own(item, "backFingerprint") || (typeof item.backFingerprint === "string" && /^[a-f0-9]{32}$/.test(item.backFingerprint)))
            && (item.intent === null || (Array.isArray(item.intent) && item.intentBytes <= 768
                && CardListImport.utf8Length(JSON.stringify(item.intent)) === item.intentBytes))
            && Array.isArray(item.changes) && item.changes.length <= 64
            && item.changes.every(change => validIds([change.id]) && Array.isArray(change.fields)
                && change.fields.length <= 32 && change.fields.every(field => validString(field, 64))
                && typeof change.fingerprint === "string" && /^(missing|[a-f0-9]{32})$/.test(change.fingerprint)))
        && state.recent_questions.every(turn => validIds(turn.ids) && validString(turn.scope, 5000) && validString(turn.digest, 128)
            && validString(turn.question, 800) && validString(turn.answer, 1200))
        && validIds(state.inserted_ids)
}
