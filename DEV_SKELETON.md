# Deck source boundaries

Deck is a dedicated card authoring and print-layout application. The locally maintained core
owns its layout, material-version checks, project format and PDF geometry.

The README describes verified user-facing behavior. Source, adjacent tests and build evidence
own implementation facts. This initial repository is under active development.

## Ownership

- Deck's application shell owns card navigation, project selection, user settings and presentation.
  The icon image provider rasterizes packaged UI vectors at physical pixel density with theme
  tinting; it is independent of the card artwork preview and print owners.
  The document controller owns recent paths and a single cancellable admission check for interactive
  opens. The shell rechecks pending edits before switching sessions. Removing a recent entry touches
  only local settings. Closing a project releases the native session after the draft is saved.
- `CardLayoutPresetStore` owns the personal layout library beside application settings, with
  bounded JSON, atomic writes and a short file lock. Presets contain resolved layout settings,
  never card text or material pins. Workspace batch application uses stable card IDs and one
  draft save; its local undo checks the target state before restoring layouts. The workspace also
  restores the latest removed card by stable ID and saves it through the same draft service.
  The workbench keeps a bounded session undo/redo history of draft edits. Restoring an entry uses
  the same exact-draft save as editing, including its stale-draft checks.
  The application preference for automatic version saving is off by default. The workspace waits
  for a settled draft and any active conversation or current proposal, then uses the toolbar's
  version acceptance path once for that draft.
- Block layouts extend the existing CardKit layout contract. Ordered, bounded rectangles bind
  to card fields rather than copying content. The domain validates geometry and styles, and the
  core renders both the authoring SVG and physical PDF faces. The QML editor owns selection,
  transient gestures and guarded commits; it does not introduce another card renderer or store.
- The local CardKit domain and core own card data, recoverable drafts, preview, accepted versions and
  card-face and sheet geometry. The Qt print owner paints both preview and PDF.
- `CardPreviewController` browses the saved draft off the interface thread. The selected face and
  viewport thumbnails have independent queues. The main canvas uses the full face preview.
  A separate read slot preloads up to two neighboring faces into the bounded exact-draft cache.
  Thumbnail reuse depends on the card's exact pins, frame and effective palette. Browsing never
  creates the full review used to accept a version.
  The local CXX bridge exposes the Deck session and CardKit owns the saved graph.
  The session projects the project identity and accepted catalog. When opening a project, the desktop reuses the material
  identities and pinned heads from its read-only admission check. The native session still owns
  reads and writes, and can resolve detailed material history when needed. A separate desktop
  session checks or accepts an exact draft for the toolbar and print dialog. An edit invalidates
  any outstanding review even if the user later returns to the same draft. The GUI adopts the saved kit's
  catalog entry and derivation only for the matching open project and draft.
- The CardKit template owner validates passive SVGs, binds card fields and named palettes, and
  supplies the same SVG face to preview and print. A kit pins one exact template revision with its
  per-card artwork. Deck CLI stages portable source folders through the existing project publisher.
  Optional field-driven visibility rules live in a versioned SVG description and select local
  drawable elements during the same render; exact text fields own the selection and palettes own
  paints. The preview exposes the rule choices with its exact frame pin. The workspace caches that
  metadata by frame identity for both the field inspector and scoped chat; both edit the same
  saved field without a second icon state. The document controller calls the portable source service.
  Frame inspection returns bounded geometry and optional passive SVG source pages for an exact saved draft.
  The one bound artwork slot, its crop and its clipping geometry can be reviewed together.
  Shared frame edits are previewed through the same SVG renderer. The reviewed frame digest and
  saved-draft comparison fence the replacement, which reuses the manual SVG replacement service.
- The Codex artwork controller owns one local App Server task at a time, validated temporary
  images and the explicit apply action for manual and chat requests. Chat can reference
  the card's pinned original or up to four attached raster images. Creation of illustrated
  cards saves the card draft, then generates reviewable candidates in card order. The CLI previews one candidate through
  the existing CardKit renderer at the captured draft digest. Deck imports the chosen PNG
  through its normal material intake and uses CardKit's saved-draft check for the change
  to the card.
- The workspace switches the right inspector between Content, Layout and Chat while
  keeping the canvas geometry independent of the conversation. The Codex chat panel owns
  the message view, composer, chat selection and temporary attachment previews. The card
  under the pointer, the card on the canvas and the cards selected for editing can differ.
  `CardChatActions` captures the requested scope and current draft before sending, checks
  the target again on return and records the actual outcome for follow-up messages.
  `CardChatPlan` defines the model's allowed operations and the routing between a text reply,
  a card operation and an artwork request. An artwork request starts the controller and
  returns a candidate to chat for review. An edit goes through the workbench's existing save
  and history path as one change. A restored draft can have the same digest as an earlier
  draft, so an outstanding turn also depends on the editing generation. Preview invalidation has
  a separate generation. A shared SVG proposal stays bound to the exact card set and can use
  its original reference preview while the user browses another card.
  `CardChatEdits` prepares detached layout, content, material and card-order changes for review.
  Native CardKit validates the resulting draft before the existing exact-digest save.
  Chat preflight must never enter the print dialog's automatic draft adoption path.
- `CodexConversationStore` owns bounded, atomic local chat records beside Deck settings,
  keyed by project identity, canonical bundle path and card set. CardChatActions attaches
  the saved transcript, recovery context and actual execution receipts to that identity.
  The inspector restores the last valid target selection against the current card IDs.
  Temporary artwork candidates, attachment paths and ready-to-execute print actions belong
  to the live workbench. On reopening the current draft establishes mutation authority.
- `CodexChatController` owns App Server discovery, the model and effort choices, request
  transport, verified thread continuity and cancellation. Native threads stay isolated and
  follow the matching logical conversation, predecessor and scope. A fresh verified
  thread can use a bounded transcript supplied by Deck after reopening. Chat and artwork
  share the installed CLI selection. The App Server can dispatch the bounded `read_deck` and
  `edit_deck` tools in the matching turn. Their inputs are scoped to the captured draft and
  their results are local editor data or a validated, unapplied plan. Reads can browse the
  open set while edits follow the selected scope. An artwork read resolves several exact card
  names or IDs together. A comparison returns compact previews of their saved revisions. A
  generation request can resolve the same references without adding previews to the chat context.
  A tool acknowledgement never performs an edit.
  The conversation enables Codex web search for public reference
  material with shell commands and sandboxed network access disabled. Only Deck can save a card, start artwork
  generation, adopt a version or export a file. Keep file selection and attachment decoding
  separate from model-proposed operations. The native composer stages clipboard images as
  temporary attachments. Replies may record only the numeric usage and quota metadata reported
  by the matching App Server turn and account. The composer reads account quota
  without starting a model turn. Its most recent account snapshot and the historical
  readings attached to replies have separate lifetimes.
- CLI/AI actions use the same card services as the desktop. Actual PDF export must consume the
  existing print plan and writer; a plan or material ZIP is not a PDF.
- The engine, storage and native bridge compile from local Cargo packages. The original
  MIT attribution, file hashes and adaptations are in `shape-cardkit-provenance.json`.
  Missing artwork can show a placeholder during authoring and blocks printing.
- Deck's sheet choices are admitted by the CLI print owner. The desktop remembers each set's last
  valid layout in local settings. Draft preflight uses the same copy selection, geometry and
  artwork budget as accepted print jobs. The core planner fits a chosen grid and supplies shared dashed cut guides for
  tightly packed sheets, alongside compatible corner marks. It owns duplex slot reflection, empty
  slot preservation, back calibration, back bleed and front/back page order. The preflight and
  accepted print plan admit the same reflected ink geometry. Shared-cut backs meet at occupied
  trim edges and extend into available waste. Back artwork uses a proportional render rectangle
  clipped to the admitted ink rectangle. Authored shared backs belong to
  the CardKit domain and accepted material lifecycle; they are separate from sheet choices.
  Qt validates the plan and paints its coordinates without a second layout calculation. For positive
  bleed, the native consumer normalizes the shared back's full-canvas SVG clipping and image background
  at the accepted raster's resolution. A bounded underpaint within adjacent admitted back ink prevents
  antialiasing seams in vector PDF viewers. It draws back cut guides in previews and omits them from
  PDFs when back bleed is enabled. Card
  rendering, readable text checks and the single preview/PDF painter stay reused.
  The print controller serializes draft preflight and sheet preparation on a worker with one
  pending replacement. The dialog admits only the current options and exact source. Closing it
  invalidates pending checks. Once adoption starts, settings and dismissal stay locked until the
  result is known. Sheet preparation then resumes with the accepted pin.
  A cache miss during page navigation renders in the background. Only the latest page request
  for the current document can replace the displayed page. Export consumes the prepared document.
  Historical card browsing verifies the selected image and uses pinned metadata for other card
  fronts. Draft review and acceptance still verify the requested material payloads.
- The card draft assistant owns asynchronous text-candidate lifecycle and cancellation. The
  packaged CLI's assistant owner uses the pinned official Infer Runtime SDK for discovery,
  authentication, exact contracts and local-only requests. It never writes project content;
  explicit candidate application uses the existing CardKit draft service with a captured target.

## Initial scope

Flexible text, image and field-bound block cards; quantities; image/table intake; card-size settings;
home-print sheets with shared cut guides; personal presets and batch layouts; shared image or
solid card backs with adjustable back bleed; single-sided or duplex PDF; local open/save and portable source folders;
machine-readable actions and output verification.

Front bleed, mixed-size packing, per-card backs, a game engine, a general plugin SDK and a professional
desktop publishing engine are separate future decisions. Back offsets aid physical calibration;
the PDF workflow does not operate printers or guarantee their mechanical alignment.

## Compatibility

Deck reads existing .deck bundles with their image bytes, material pins, and unaccepted drafts.
Legacy artwork provenance remains readable in the project store. CardKit remains the editing
authority for cards. A project containing unsupported workflows is rejected during inspection.
Do not reinterpret historical layouts or rewrite accepted revisions during ordinary opening.
