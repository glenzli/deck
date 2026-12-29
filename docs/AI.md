# Deck CLI and AI calls

## Edit cards in Codex chat

Open a card set and choose **Chat** beside **Content** and **Layout** in the right
inspector. Press **⌘K** on macOS or **Ctrl+K** elsewhere to focus the message box.
The conversation scrolls above the composer while the card keeps its full preview area.
On the welcome screen, choose **Create with chat…** to create a project from a creative
brief. Choose the project name and save location, then send the prepared brief from Chat.
The Chat menu also opens or creates another project directly in the conversation view.
Chat uses the CLI's existing account and may use its quota.
On macOS, automatic discovery looks for the desktop app's bundled Codex before searching
the shell path. An explicit choice in **Settings → Codex CLI** takes priority. If a model
is missing, check that selection and refresh the model list from the chat menu.

Click the model and effort beside the send button. Use the slider to change reasoning
effort, or click the model name above it to choose another model. The available stops
come from the selected model. Deck starts with GPT-6.2 Sol when the catalog offers it,
with High effort when supported. Saved model and effort choices take priority.
Reset restores the starting effort for the selected model.

Press **Return** to send or **Shift+Return** for a line break. To use Return for line
breaks, turn off **Press Return to send Codex messages** under **Deck preferences → Codex CLI**.
**⌘Return** on macOS and **Ctrl+Enter** elsewhere send in either mode. Switch to **Content**
or **Layout** to edit by hand. Returning to **Chat** in the same card set restores the
conversation and any unsent text. Reopening a project restores its saved transcript on
this Mac. The New conversation button begins a fresh logical conversation for that set.

### Try it with [Pocket Museum](examples/pocket-museum/README.md)

1. Open the sample as a new project. Select the Lantern Fox and ask “Shorten the note to
   one sentence. Keep the title, picture and colors.” Check the result on the canvas.
2. Select a different named palette manually. Keep that card on the canvas as the reference, tick two other
   cards in the left list, then choose **Selected** and ask “Use this card's palette on
   those two cards.” The two changes share one entry in the draft undo history.
3. Choose **All** and ask “Check these cards for layout problems.” Follow up with “Check
   whether these cards fit on A4, two columns by three rows.” Print preflight accepts one
   card or the complete set. Selecting every card works too. Fronts and duplex jobs check
   the relevant card faces before checking the sheet. Backs-only jobs check the shared
   back and the sheet. The check never adopts a draft, creates a PDF or operates a printer.
4. In the successful reply, choose **Adopt and preview** to accept the checked draft
   and open the sheet with the requested layout. An already accepted version offers
   **Print preview**. If you change the selection or edit the cards, ask for another
   preview so Deck can check the new contents.

For a new text set, paste notes or attach a text file and ask for one study card per topic.
For example, use **Create with chat…** and send “Create six text-only cards about cloud types,
with one observation prompt on each card.” A request can draft multiple cards in one turn, up
to the set's remaining capacity of 64. Illustration generation offers one card candidate at a time.
The separate **Draft with Infer…** command is available from the card list's **+** menu.
On flexible cards, ask for changes to type size, alignment, image placement or existing
blocks. Shared SVG cards expose their bound text slots and palettes. Their frame stays
shared. Ask for a new illustration or a redraw to start generation from the conversation.
For example, select the Lantern Fox and ask “Redraw this card's illustration at dusk.
Keep the fox and its lantern.” Deck uses the card's pinned illustration as the image
reference. To match the style of another illustration, name one or more cards in the
same set. Chat can look up and compare their artwork even in **Current card** scope.
For a redraw, Deck can pass the saved references to image generation without adding
their previews to the conversation. Double-click the candidate or choose the magnifying glass to inspect the
original image. Back in Chat, choose **Use artwork** to put it in the draft. If the
request includes other card edits, review the image first and ask for those edits in a
follow-up. Questions, advice and requests to write a prompt receive a text reply.

For double-sided cards, select **All** and ask “Give the set a solid #28485A back.” Then ask
“Check A4, two columns and two rows, duplex, short-edge flip, with 1.5 mm back bleed.” A successful
reply includes the checked rear settings and offers the normal print preview. You can follow up
with “Increase the bleed to 2 mm and keep the rest of the layout.” The whole-set action can also
adjust the background color or fit of an existing image back while retaining its accepted image.
For good trimming results, use a back design with similar edge colors and keep details inward.
Bleed accommodates small registration differences; offsets calibrate the back position. Print one
sheet and refer to the front cut guides when trimming with bleed enabled.

### What goes to Codex

The scope picker determines which existing cards can change. Deck supplies their card data,
the current card's reference style, relevant layout and template settings, and bounded recent
context. A card's image is optional. Use the attachment menu to send the current rendered
face when discussing a visual issue. You can also select PNG, JPEG or UTF-8 text files
(`.txt`, `.md`, `.markdown`, `.csv`, `.tsv` or `.json`). A message can have up to four attachments
including the rendered face. Text attachments share a 64 KiB budget. Selected image files
can be up to 5 MiB each and 4,096 pixels on either axis, with an 8 MiB combined image
budget. Choose files with **+**, drop files on the composer, or paste an image into the
message. Deck sends the image pixels and strips file metadata. Review the attachments
and scope before sending. Write the intended changes in the message itself.

The ring beside the model picker shows the lowest reported account allowance. Click it to see
each quota window, its remaining percentage and reset time, or refresh the account reading.
Expand a reply's token usage for its input, output, caching, context and quota at the time of
that turn.

Codex can use Deck's editor tools to inspect the current draft and submit an edit. It reads
only the requested card details, frame geometry or project materials. For example, ask “The
illustration still leaves a thin gap around the edge. Fill it and let me preview the result.”
The model can inspect the shared image slot and its clips, then propose a frame change.
Choose **Apply to all cards** after comparing the candidate. Deck keeps the original artwork
version and saves the new frame to the draft. Other card sets keep their own frame pins.
Use the save icon in the toolbar to save a version. Enable **Automatically save card versions**
in **Deck preferences → Saving** to save after editing pauses. Deck waits for the response and
any pending approval on the current draft.

Use the same conversation to rename the set, edit its default layout or back, replace a card's
artwork with an accepted project image, or duplicate, move and remove cards. General set edits
show a review with the affected cards, shared settings and order changes. Applying the reviewed
proposal makes one draft edit that can be undone from the workbench.

The model picker reads the CLI catalog. Refresh it from the chat menu after an account
change. Hidden entries can be displayed separately. A catalog entry does not establish
account access. Deck checks the model and effort when the thread starts and rejects a
reported model change. The artwork service is available through Chat.
It prefers GPT-6.2 Sol with High effort when available for
image requests. The image generation tool receives the image brief and the artwork
reference when needed.

Deck keeps the verified temporary App Server thread for successive compatible turns.
The current scope and draft are supplied for each turn. Switching scope or model, adding
attachments, or reopening the application creates a fresh isolated thread with bounded
app-owned recovery context. Prior attachments are supplied again only by explicit selection.
Deck validates the structured action and rechecks the captured project, draft and scope
before running it. Card edits use the same draft service as manual edits. If the draft
has changed while waiting, review the latest state and send a new request. Use the
workbench's **Undo** to take a completed edit back during the editing session.
Saved conversations live beside Deck's local settings, separated by project identity,
canonical path and card set. Current candidate and print controls are tied to their
original editing context.
When the set is opened again, Deck restores the previous target selection if the cards
are still present. Selecting another scope sets the targets for the next request.

For an opt-in live regression, run the development bundle's `--smoke-native` with
`DECK_LIVE_CHAT_DEMO` set to the absolute path of a signed-in Codex CLI and an isolated
`--settings` file and `--evidence` directory. The test creates a small card set and
explicitly selects GPT-6.2 Sol Max. A second process can use the first report's project
and kit with the same settings file and `DECK_LIVE_CHAT_RESUME_REPORT` pointing to that
report to verify restoration, a follow-up edit and PDF export. The opt-in test uses
actual model quota. The regular native regression uses a local simulated App Server.
Set `DECK_LIVE_CHAT_BLEED=1` together with `DECK_LIVE_CHAT_DEMO` to exercise a separate Chinese
conversation with three fictional front cards. It checks a shared solid back, duplex bleed and
offsets, a follow-up changing only the bleed, the checked preview and the exported PDF.

## Card text suggestions

`deck-cli assist request.json` uses the official Infer Runtime SDK at the existing locked
revision `c74c503a27b74d76ab01bc1d9990d56e21c45969`. It discovers the dated Consumer Core and
Responses capability and uses Deck’s own credential.
Set `DECK_INFER_CREDENTIAL_FILE` to Deck's own owner-only token file. The desktop selects this
file in Settings or discovers `infer.token` beside its own settings file. Configure an independent
Deck identity in Infer Runtime Apps & Access with `text.edit`, local-only placement, no fallback,
zero cost, interactive priority, and the foundational capability floor. Console identity changes
require restarting its managed Runtime before the identity can be used.

```json
{"schema":"deck.assistant/1","operation":"start","prompt":"Six nature observation cards for children","count":6,"language":"en"}
```

`operation:"probe"` checks Core/Responses availability and, when credentials are configured,
authenticated access. A start uses foreground SSE without requiring durable background storage. Its stdout is newline-delimited
JSON: a `deck.assistant.progress/1` receipt exposes the job identity, followed by one terminal
`deck.cli.result/1` envelope containing the validated suggestions. `operation:"cancel"` uses Core Job
cancellation for that identity and reports the actual confirmed
`cancelled` flag. A stopped wait is never reported as confirmed provider cancellation.

Suggestions are strictly bounded JSON with `title`, `rules` and optional `art_prompt`; counts
are 1–16 per request. They never contain trusted card IDs, material pins or automatic acceptance.
The desktop retains the project, kit and complete draft snapshot, previews the suggestions, and
appends fresh card IDs only after explicit review while that snapshot is still current. Existing
card data and accepted history remain owned by the CardKit draft service. AI callers likewise
apply reviewed text through the normal exact-digest `draft_save` action.

## Card authoring and printing

Deck's CLI and the desktop use the same locally maintained CardKit and project store.
The Qt painter consumes the core's admitted print geometry. Source and license
provenance is recorded in [the CardKit manifest](../third_party/shape-cardkit-provenance.json).

## Discover before acting

```sh
deck-cli capabilities
deck-cli status /absolute/words.deck
```

Every command writes one JSON object to stdout with `schema: "deck.cli.result/1"`. A successful
command has `status: "ok", result: ...` and exits 0. A rejected command has `status: "error", code,
message` and exits 1. Request examples in capabilities contain clearly marked placeholders;
replace those values, not the action names. `argv` arrays are arguments, not shell programs.

Status uses the existing current-schema, read-only inspection transaction. It never migrates a
project, reads material payloads, initializes speech defaults or changes a saved draft. It reports
project and kit identities, exact accepted source pins, saved draft digests, all bound material
pins/current heads, version blockers and concrete load/check requests. `observed` explicitly says
that Runtime readiness, material bytes and other sessions' Candidates were not checked.

Deck first checks the .deck bundle path, then inspects the saved content. Unsupported artifact
families or operators produce `result.open_guard.allowed: false` and identify the unsupported
items. Older Deck projects keep their authored layouts, accepted material pins and saved drafts.

## Create, patch, review and explicitly accept

Save this as `create.json`:

```json
{"name":"Words","composition":{"name":"Words","canvas_width":750,"canvas_height":1050,"layout":{"mode":"auto"},"cards":[{"id":"spring","rules":"SPRING\n春"},{"id":"summer","rules":"SUMMER\n夏"}]}}
```

```sh
deck-cli create /absolute/words.deck create.json
deck-cli status /absolute/words.deck
```

Creation atomically publishes a new project and saved draft, and requires a new destination.
To use artwork, import the local image and bind its returned pin in a saved draft.

Use `result.kits[].draft.requests.load` from status as a `card-kit` request:

```json
{"action":"draft_load","artifact_id":"<kit UUID>"}
```

```sh
deck-cli card-kit /absolute/words.deck load.json
```

The result contains `draft.artifact_id`, `draft.expected_head`, `draft.draft_digest` and the complete
`draft.composition`. Patch that complete composition; preserve stable card ids, hidden fields,
unselected cards and exact source pins. Then submit:

```json
{"action":"draft_save","artifact_id":"<kit UUID>","draft_digest":"<last loaded/saved digest>","composition":"<the complete patched composition object>"}
```

The composition placeholder above must become an object, not a string. Saving requires the exact
last observed draft and output head. Repeating an unchanged save with the current digest is safe;
a stale save fails instead of overwriting newer work. Do not add layout to an old composition that
has none unless the author explicitly chooses to upgrade its appearance.

Use `card-kit` to browse a saved draft.

```json
{"action":"preview_draft_card","artifact_id":"<kit UUID>","draft_digest":"<current saved digest>","card_id":"spring"}
```

```json
{"action":"preview_thumbnails","artifact_id":"<kit UUID>","draft_digest":"<current saved digest>","card_ids":["spring","summer"]}
```

Both actions require the exact saved draft and stable card IDs. The first returns the selected
face SVG and card metadata in `result.preview`. It verifies the selected front artwork and uses
pinned metadata for other fronts. The second accepts 1–12 distinct card IDs and returns a map
from each requested ID to an SVG string in `result.thumbnails`, with artwork sized for browsing.
These read-only actions issue no review receipt. Use `preview` for the full check and the
`review_digest` required by `accept`.

Check the saved draft:

```json
{"action":"preview","artifact_id":"<kit UUID>","draft_digest":"<current saved digest>","card_id":"spring"}
```

Review `result.preview`, its card issues, `ready_to_export`, and `result.review_digest`. Matching
versions alone do not establish printable content. A checklist can be incomplete; image/text mode,
hidden content, typography and print requirements remain owned by the existing CardKit validator.

Adoption is a separate request:

```json
{"action":"accept","artifact_id":"<kit UUID>","draft_digest":"<current saved digest>","review_digest":"<digest from the exact reviewed preview>"}
```

Accept returns `result.source = {artifact_id, revision_id}` and a rebased draft. Use the returned
draft digest for subsequent edits. Old accepted revisions and their pinned inputs remain immutable.
An accepted checklist is still not necessarily export-ready.

## Codex artwork in Deck

Open **Content → Codex…** on a card with an artwork layout. Review or edit the prompt and
optionally choose a PNG or JPEG reference before generating. Deck starts a temporary conversation
with the installed Codex CLI through App Server on standard input and output. The request sends
the displayed prompt and the selected reference. Deck uses the existing Codex sign-in and
selects an image-capable model from that account's model catalog.
Generation may use image quota. Choose a CLI executable under **Settings → Codex CLI**
if Deck cannot find it automatically.

The prompt includes the template's display title, stage and actual SVG image-window ratio where
available. Early-stage subjects get more room around their silhouette. The review compares the
current card to the candidate in the same layout and can show the uncropped illustration.
**Use in this draft** imports the chosen image and changes the artwork binding on the original card.
The accepted kit revision remains available for printing until you accept another version.

`preview-artwork <project.deck> <request.json>` is the read-only step used for that comparison.
It takes the exact kit `artifact_id`, saved `draft_digest`, stable `card_id`, and local `png` path.
The result supplies `svg` and `crop_limited`. This operation creates neither project materials nor
a review receipt. The PNG limit is 20 MiB and 4096 pixels per axis.

## SVG template projects

**Create from template…** opens a template SVG or the cards.json from a portable source folder.
An SVG alone starts one card with its sample text. A manifest builds all of its cards in a new
editable .deck project, keeping the shared SVG and each artwork revision inside the project.
Use **Content** to edit the fields, bind artwork and create or choose a palette. Saving a palette
with the same name updates every card that uses it. **Whole set** can replace the SVG with one
that preserves the bound IDs and referenced source colors. **Export template sources…** writes the
current draft as a new editable source folder. Printing uses the existing review and acceptance flow.

This cards.json reads frame.svg from the same directory and the two illustrations from artwork/.

```json
{
  "schema": "deck.template-project/1",
  "name": "Trail companions",
  "template": "frame.svg",
  "style": "Clean ink lines and muted woodland colors",
  "palettes": {
    "Harbor": {"#FFA516": "#236CA8"},
    "Forest": {"#FFA516": "#36784E"}
  },
  "cards": [
    {
      "id": "ripple", "palette": "Harbor", "artwork": "artwork/ripple.png",
      "fields": {"number": "01", "name-cn": "水纹", "name-en": "RIPPLE", "attacks": "潮汐"}
    },
    {
      "id": "moss", "palette": "Forest", "artwork": "artwork/moss.jpg", "quantity": 2,
      "fields": {"number": "02", "name-cn": "山苔", "name-en": "MOSS", "attacks": "复苏"}
    }
  ]
}
```

- The root uses the SVG namespace and a zero-origin viewBox with integral axes from 240 to 2400.
  Use a single named image element with an empty link and numeric x, y, width and height. Centered
  meet and slice fitting preserve the artwork ratio. Add `data-deck-placeholder="true"` to unnamed
  artwork hints that should disappear when a card has an image.
- Every named, plain-text `text` element becomes an editable slot by default. Its field value is
  single-line text. Missing values are blank and the template controls positioning and font size.
  Add optional `bindings` with `artwork`, ordered `text` IDs, and `title` to choose a subset and the
  card-list display name. An omitted palette uses the template colors.
- Palette keys are source hex colors in SVG fills, strokes, gradient stops, and color declarations.
  A palette can replace one color or several. Local vector shapes, gradients and simple class or ID
  styles are supported. SVG scripting, external assets and linked fonts are outside the format.
- Artwork paths are relative to cards.json. PNG and JPEG inputs become accepted PNG artwork in Deck.
  Source export includes the exact SVG, PNG materials, current text, palette assignments, copies and
  any shared back. Missing artwork is a valid draft and blocks printing that front.
- Optional `brief` and `style` preserve creative direction for the whole set when exporting and
  reimporting. A card can also carry its own `art_prompt`.
- Source paths stay within the folder and cannot traverse symbolic links. The existing CardKit
  limits apply, including 64 records, 64 material pins and 128 MiB of template and artwork together.

### Field-driven vector visibility

A shared frame can select local vector shapes, groups or text from the value of an existing bound
text slot. Put a `deck.svg-visibility/1` JSON descriptor inside a root-level SVG `desc` with the ID
`deck-visibility`. For example, an `attribute` field can select a different badge drawing:

```xml
<desc id="deck-visibility">{
  "schema":"deck.svg-visibility/1",
  "switches":[{"field":"attribute","cases":[
    {"value":"Vaccine","show":["shield-icon"]},
    {"value":"Data","show":["grid-icon"]}
  ],"otherwise":["empty-icon"]}]
}</desc>
<g id="shield-icon" display="none"><path d="M510 30H540V48L525 62L510 48Z" fill="#FFFFFF"/></g>
<g id="grid-icon" display="none"><rect x="510" y="30" width="30" height="30" fill="#FFFFFF"/></g>
<circle id="empty-icon" display="none" cx="525" cy="45" r="12" fill="#FFFFFF"/>
<text id="attribute" x="552" y="52">Vaccine</text>
```

- `field` names one declared plain-text slot. Cases use exact, case-sensitive field values. A
  missing field is equivalent to an empty string, and an unmatched value selects `otherwise` if
  supplied. An empty `show` or omitted `otherwise` displays no conditional element.
- Name each controlled drawable with a unique existing SVG ID and put `display="none"` on the
  controlled element. A case can select multiple IDs and an element can be reused across cases of
  the same field. Independent switches can select nested groups, subject to parent visibility.
  Place shared definitions and the artwork slot outside conditional elements.
- Optionally add `"legacy":["fallback-id"]` at the descriptor root for a separate static fallback
  drawing. Current Deck suppresses these elements and renders the selected case; older consumers
  can continue to display the static fallback. Conditions are stored with the exact SVG source,
  and older templates without a descriptor retain their rendering.
- `result.preview.template.visibility` lists the validated switches, and `template.source`
  identifies the exact frame. Deck's Content inspector offers the authored case values beside the
  ordinary field. The chat context carries the same rules: a request to change a badge updates
  the corresponding field via `edit_cards`, with no separate icon or palette mutation. CLI clients
  use the normal exact-draft `draft_save` action before reviewing the new rendering. The same rule
  selects the graphics for thumbnails, accepted previews, export and PDF printing.

```sh
deck-cli import-template /absolute/trail.deck /absolute/trail/cards.json
deck-cli import-template /absolute/blank.deck /absolute/trail/frame.svg --name "Trail cards"
```

`replace-template` takes `artifact_id`, the current `draft_digest`, and `template` with the local SVG
path. `export-template` takes the same draft identity and `destination` with a new folder path. Both
use the existing .deck project as their first argument. Replacing a template preserves earlier
accepted card versions. Source export preserves the draft, including pending changes and cards that
are still missing an image. Use the same accepted source to export PDF or a ZIP of rendered faces.

## One shared card back

The optional composition-level `back` applies to every card in that accepted kit version. Its two
forms are:

```json
{"mode":"solid","color":"#123456"}
```

```json
{"mode":"image","artwork":{"artifact_id":"<local accepted image UUID>","revision_id":"<exact accepted image revision UUID>"},"image_fit":"contain","background_color":"#ffffff"}
```

Colors use `#RRGGBB`. An image uses an exact local accepted material pin; `image_fit` is `contain`
(default) or `cover`, and `background_color` defaults to `#ffffff`. Import an image with
`import-raster` first if needed, then use its returned `source` as `back.artwork`. Removing `back`
or setting it to null selects no shared back. Historical compositions without this field keep
their existing front appearance and serialization.

These snippets are values for `draft.composition.back`, not replacement compositions. Load the
current saved draft, patch its complete composition, and use the exact current digest in
`draft_save`. Preview that saved digest and review both the printed fronts and
`result.preview.back.svg`; `result.preview.back.ready_to_print` reports back readiness separately
from the front `ready_to_export` flag. Submit `accept` with the same saved draft digest and the
returned `review_digest`, then use the newly returned accepted `source` for the print request.
A saved back draft does not change an earlier accepted source.

Image mode with `artwork:null` remains a recoverable saved or accepted state, but cannot print
backs. `duplex` or `backs` rejects an absent back with `card_print.back_required` and an image
without artwork with `card_print.back_incomplete`. Front-only printing ignores an unused back;
back-only printing checks the back without rendering or checking unprinted front text. Back image
pins participate in the same exact-head acceptance checks as front inputs. Historical accepted
versions continue to read their original image revision.
Compositions with a back require a consumer that understands this Deck extension; use exported
PDFs with older consumers.

## Read and publish the accepted version

```json
{"action":"read","source":{"artifact_id":"<accepted kit UUID>","revision_id":"<accepted kit revision UUID>"}}
```

Read returns the exact historical composition and previews the selected front and shared back.
Other fronts use pinned metadata for the card list. Review, acceptance and export verify the
material payloads they use. For a ZIP of card materials, use:

```json
{"action":"export","source":{"artifact_id":"<accepted kit UUID>","revision_id":"<accepted kit revision UUID>"},"destination":"/absolute/new-materials.zip"}
```

ZIP export returns its byte length and BLAKE3. It is an offline material package, not a PDF or an
editable project transfer. An existing destination or an incomplete/overflowing kit is rejected.

`print_plan` accepts the same source and optional `options`. It returns unique SVG resources and
physical sheet/crop-mark geometry. It does not create a PDF. To paint a real PDF using the same
desktop Qt writer, save:

```json
{"schema":"deck.pdf-export/1","project":"/absolute/words.deck","source":{"artifact_id":"<accepted kit UUID>","revision_id":"<accepted kit revision UUID>"},"options":{"paper":"a4"},"destination":"/absolute/new-cards.pdf"}
```

```sh
deck-cli print-pdf /absolute/words.deck pdf.json --desktop /path/to/deck-desktop
deck-cli hash-file /absolute/new-cards.pdf
```

Options can be omitted or `{}` for defaults. Letter uses `"paper":"letter"`. Existing optional card
width/height, margin/gap and crop-mark settings retain their Core definitions; a missing axis derives
from the composition ratio. Print options do not rewrite accepted content. The same planner and
Qt painter support front-only, interleaved front/back and back-only home-print PDFs. Back alignment
and bleed use the explicit millimetre settings below. Physical printer calibration and commercial
prepress remain outside this file-export contract.

Both `print_plan` and `deck.pdf-export/1` also accept an optional top-level `imposition`:

```json
{"columns":2,"rows":3,"content":"one_each"}
```

Before adopting a saved draft, run `print_preflight` through `card-kit` with that draft's exact
identity and the same print choices. It checks selection, page geometry, and the artwork budget
without rendering the faces or publishing a revision. Review the card content separately with `preview`.

```json
{"action":"print_preflight","artifact_id":"<kit UUID>","draft_digest":"<current saved digest>","options":{"paper":"a4"},"imposition":{"columns":2,"rows":3,"content":"one_each"}}
```

Columns and rows must both be supplied (1–8 each), or both omitted for fixed-size automatic
packing. An explicit grid proportionally fits the accepted canvas and overrides the optional card
dimensions. `content` is `quantities` (default), `one_each`, or `repeat`. Repeat requires `card_id`
from that exact accepted version; optional `copies` is 1–4096, and omission fills one sheet.
Printed fronts pass the core's resource and readability checks. Deck translates its admitted
slot/crop template and reuses its SVGs; accepted quantities, drafts and history never change.

For a shared back, `imposition.sides` is `fronts` (default), `duplex`, or `backs`. `flip_edge` is
`long` (default) or `short`. Signed `back_offset_x_mm` / `back_offset_y_mm` default to zero and must
be finite values between -10 and 10 mm with at most three decimal places. Positive values move
the back right/down in its page preview. The margin sets the front layout; back offsets may enter
that blank area, but complete cards, content and cut-line strokes must remain on the paper.
An unsafe offset returns `card_print.back_offset`.

`back_bleed_mm` defaults to 1 mm per edge for duplex and backs-only jobs. It accepts values from
0 to 3 mm with at most three decimal places. Positive bleed extends the shared back artwork at the
trim boundary. With a dashed shared grid, adjacent occupied cards meet at their common trim line
and the outer edges extend into the surrounding blank space. The center of each back stays aligned
with its reflected front slot. The back ink must fit inside the paper after applying the offsets.
If the available space is too small, adjust the margin, offset, card size or bleed. Invalid bleed
returns `card_print.back_bleed`. Zero selects the original back geometry and printed cut guides.

For example, after explicitly accepting a kit with its shared back, save this as `duplex-plan.json`:

```json
{"action":"print_plan","source":{"artifact_id":"<accepted kit UUID>","revision_id":"<accepted revision including the shared back UUID>"},"options":{"paper":"a4","margin_mm":5,"cut_line_style":"dashed_grid","gap_mm":0.2,"stroke_width_mm":0.2},"imposition":{"columns":3,"rows":3,"content":"quantities","sides":"duplex","flip_edge":"long","back_offset_x_mm":0,"back_offset_y_mm":0,"back_bleed_mm":1}}
```

```sh
deck-cli card-kit /absolute/words.deck duplex-plan.json
```

Use the same options and imposition to export the real PDF:

```json
{"schema":"deck.pdf-export/1","project":"/absolute/words.deck","source":{"artifact_id":"<accepted kit UUID>","revision_id":"<accepted revision including the shared back UUID>"},"options":{"paper":"a4","margin_mm":5,"cut_line_style":"dashed_grid","gap_mm":0.2,"stroke_width_mm":0.2},"imposition":{"columns":3,"rows":3,"content":"quantities","sides":"duplex","flip_edge":"long","back_offset_x_mm":0,"back_offset_y_mm":0,"back_bleed_mm":1},"destination":"/absolute/new-duplex-cards.pdf"}
```

Save that request as `duplex-pdf.json` and run:

```sh
deck-cli print-pdf /absolute/words.deck duplex-pdf.json --desktop /path/to/deck-desktop
```

Duplex pages are interleaved `front0, back0, front1, back1`. Each page has a zero-based `index`,
`sheet_index` and `side:"front"|"back"`. Slots retain the original `card_id` and one-based
`copy_index`, plus `face`; `resource_id` selects an entry in `cards[]` and falls back to `card_id`
on fronts. Every back references the single resource `@deck/back`. Artwork remains upright;
the planner reflects physical slot and cut-line positions for the selected flip edge. Consumers
paint the returned coordinates directly. Positive-bleed back slots carry `back_ink_rect_mm` for the
paint clip and `back_render_rect_mm` for the proportionally enlarged SVG; the normal `rect_mm` and
`content_rect_mm` still identify their original geometry. Preview uses the reflected `crop_marks`
as references. The positive-bleed back of the exported PDF omits these guides, so the front of
the physical sheet is the cutting reference.

`total_copies` counts physical cards. New back/duplex plans add `total_placements` (twice that count
for duplex, equal for backs) and `sheet_count` (physical sheets); `page_count` counts PDF pages.
The final partial sheet receives backs for its occupied copies, with bleed along the exposed edges.
`sides:"backs"` returns
`back0, back1` without blank front pages or front SVG payloads, using the same physical copy slots.
The job limits are 4096 physical cards, 8192 duplex placements, 256 physical sheets and 512 duplex
PDF pages (256 for a single side). Up to 64 front SVGs and one shared back SVG are retained once,
with at most 512 slots per page.

The plan includes normalized `imposition` settings with its physical geometry, including the effective
bleed for back pages. Omitting `sides` keeps front-only behavior. Legacy requests without `imposition` return the legacy
plan; old plans can omit the new side/resource/count fields. For those plans, placements equal
`total_copies`, and sheets equal `page_count`.

Open the exported PDF in a viewer and print at **100% / Actual size**, with the same long/short
flip edge selected for duplex printing. Print one sheet to check paper feeding and alignment;
adjust the back offsets if needed before exporting the full job. Deck exports the PDF and leaves
printer selection and paper feeding to the printing application.

The CLI canonicalizes the project identity, snapshots the admitted request and invokes
`deck-desktop --export-pdf REQUEST --result NEWRESULT`. A successful native receipt is required.
The CLI then independently reads the regular output, checks its identity/length/PDF header/BLAKE3,
and returns `independently_verified: true`. This verifies the published bytes; native rendering tests
own visual correctness. Select the writer with `--desktop`, `DECK_DESKTOP_EXECUTABLE`, or a packaged
sibling executable. No separate Rust PDF renderer is used.

## Import local artwork

`deck-cli import-raster PROJECT REQUEST` takes
`{"name":"Finished face","path":"/absolute/face.png"}` (PNG or JPEG). It returns a new local accepted
material `source` and revision. It neither binds a card nor accepts a kit. Bind the exact returned pin
with an explicit draft_save. Core owns any canonical PNG materialization.

Use **Content → Generate in chat…** to start an artwork request for the current card. Deck
shows the generated candidate in Chat. **Use artwork** applies it to the captured draft target.

## Deck card-layout extensions

In flexible composition/card `layout`, optional `image_position` is `auto`, `top`, `bottom`,
`left`, `right` or `background`; `image_share_percent` is 20–80. `text_vertical_align` is
`auto`, `top`, `center` or `bottom`. Signed `text_offset_x_percent` / `text_offset_y_percent`
are -30–30, relative to the complete canvas width/height, and move the complete text block.
Readability checks still reject printing when positioned text leaves the card. The same owner
renders draft previews, accepted card files and physical sheets. A missing-image placeholder
exists only in authoring previews; it never substitutes for accepted artwork in a PDF.

Absent fields preserve old layout behavior and serialization. Editable compositions using these
new options are saved by Deck. PDF and card images are the portable rendering outputs.
Opening old Deck projects retains the existing fields and accepted revisions. Local adaptations and exact upstream hashes are in
`third_party/shape-cardkit-provenance.json`.

## Field-bound card blocks

`layout.mode:"blocks"` places text and artwork through a bounded `layout.blocks` array. Each
block names a card field; it contains no copied card text, arbitrary text body or material pin.
Applying the same layout to another card reads that card's own fields. A `rules` binding uses the
card's exact `text_material` when present, and an `artwork` binding uses its existing accepted
image pin. Editing blocks leaves those contents and references unchanged.

The array contains 0–16 blocks, in drawing order from back to front. IDs are unique ASCII strings
of 1–64 characters from `[A-Za-z0-9_-]`. Multiple blocks can bind the same field. Every block has
exactly these required fields, including text-style fields on artwork blocks:

| Field | Contract |
| --- | --- |
| `id` | Stable unique block ID within the array. |
| `field` | `title`, `rules`, `artwork`, `card_type`, `cost`, `stats`, or `flavor`. |
| `x`, `y` | Integers 0–10000, measured from the whole canvas's top-left. |
| `width`, `height` | Integers 1–10000; `x + width <= 10000`, `y + height <= 10000`. |
| `text_scale_percent` | Integer 50–300. |
| `text_align` | `left`, `center`, or `right`. |
| `text_vertical_align` | `top`, `center`, or `bottom`; block alignment has no `auto` value. |
| `bold`, `italic` | Booleans. |
| `text_color` | `#RRGGBB`. |
| `image_fit` | `contain` or `cover`. |

Geometry uses integral ten-thousandths: 100 units is 1% of that complete canvas axis. It is
independent of canvas pixels, paper millimetres and the automatic layout's padding. Extra block
keys, numeric strings, fractional geometry, invalid types, duplicate IDs and rectangles outside
the canvas are rejected.

For example, this layout fragment binds a heading and a body to their existing fields:

```json
{"mode":"blocks","blocks":[{"id":"heading","field":"title","x":600,"y":600,"width":8800,"height":1800,"text_scale_percent":110,"text_align":"center","text_vertical_align":"center","bold":true,"italic":false,"text_color":"#202020","image_fit":"contain"},{"id":"body","field":"rules","x":600,"y":2800,"width":8800,"height":6600,"text_scale_percent":100,"text_align":"left","text_vertical_align":"top","bold":false,"italic":false,"text_color":"#202020","image_fit":"contain"}]}
```

Patch it into the complete loaded composition's layout or a card's layout, preserving the other
layout settings and every card field. Use the normal exact-digest `draft_save`, review the new
preview and explicitly `accept` before printing the returned version. Per-card layouts still
require a flexible kit layout. Composition size remains bounded to 60 KiB.

The block list inherits as a whole: an absent per-card `blocks` field inherits the kit list,
`blocks:[]` explicitly clears it, and a supplied list replaces it rather than merging by ID.
Switching to another mode preserves a stored list while that mode ignores it. Returning to
`blocks` reuses the list. Old layouts without blocks retain their previous behavior and do not
gain a block array during ordinary reading. A resolved blocks layout always contains an array,
including `[]` for an unconfigured layout.

An empty array is a valid incomplete draft. Unbound content stays on the card and is reported as
hidden; a block that requests artwork still needs an accepted image. Preview and print retain
the existing missing-content, crop and readable-text checks. The same rendering owner supplies
authoring previews, accepted SVGs and physical print plans.

## Personal layout presets

The desktop's app-local `card-layout-presets.json` library remains
`schema:"deck.card-layout-presets/1"`. A preset contains its ID, name and a complete resolved
`configuration`; it carries layout and field bindings, not card content. The existing 13 fields
are `mode`, `image_fit`, `background_color`, `text_color`, `border`, `padding_percent`,
`text_align`, `text_scale_percent`, `image_position`, `image_share_percent`,
`text_vertical_align`, `text_offset_x_percent`, and `text_offset_y_percent`.

Existing 13-field files remain readable. Configurations can additionally contain the validated
`blocks` array as a fourteenth field. `mode:"blocks"` requires that array, even when empty;
other modes retain it when supplied. Preset projection removes `canvas_width`, `canvas_height`,
`legacy` and card content, while preserving block order, geometry and field names. Every block
retains the strict contract above, which rejects arbitrary text fields and material references.

The library retains its 64-preset and 128 KiB file bounds. Writes use a short lock and atomic
publication. Invalid entries or damaged files are rejected without replacing the saved file or
the last successfully loaded in-memory library. Applying a preset supplies layout settings to
the selected card IDs through the same saved-draft lifecycle; each target keeps its content,
quantities and material pins.
