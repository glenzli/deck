# Deck source boundaries

Deck is a dedicated card authoring and print-layout application. The first extraction reuses
Shape's accepted CardKit implementation at a fixed source revision instead of rewriting its
layout, material-version checks or PDF painter.

The README describes verified user-facing behavior. Source, adjacent tests and build evidence
own implementation facts. This initial repository is under active development.

## Ownership

- Deck's application shell owns card navigation, project selection, user settings and presentation.
  The icon image provider rasterizes packaged UI vectors at physical pixel density with theme
  tinting; it is independent of the card artwork preview and print owners.
  The document controller owns recent paths and a single cancellable admission check for interactive
  opens. The shell rechecks pending edits before switching sessions. Removing a recent entry touches
  only local settings. A terminal Shape task error belongs to its original project while live tasks
  and reviewable returns retain their captured targets.
- `CardLayoutPresetStore` owns the personal layout library beside application settings, with
  bounded JSON, atomic writes and a short file lock. Presets contain resolved layout settings,
  never card text or material pins. Workspace batch application uses stable card IDs and one
  draft save; its local undo checks the target state before restoring layouts. The workspace also
  restores the latest removed card by stable ID and saves it through the same draft service.
  The workbench keeps a bounded session undo/redo history of draft edits. Restoring an entry uses
  the same exact-draft save as editing, including its stale-draft checks.
- Block layouts extend the existing CardKit layout contract. Ordered, bounded rectangles bind
  to card fields rather than copying content. The domain validates geometry and styles, and the
  core renders both the authoring SVG and physical PDF faces. The QML editor owns selection,
  transient gestures and guarded commits; it does not introduce another card renderer or store.
- The pinned CardKit domain/core owners, adapted under `third_party/shape-domain` and
  `third_party/shape-core`, own card data, recoverable drafts, preview, accepted versions and
  card-face/print geometry. The reused Qt print owner paints both preview and PDF.
- `CardPreviewController` browses the saved draft off the interface thread. The selected face and
  viewport thumbnails have independent queues. The main canvas uses the full face preview.
  A separate read slot preloads up to two neighboring faces into the bounded exact-draft cache.
  Thumbnail reuse depends on the card's exact pins, frame and effective palette. Browsing never
  creates the full review used to accept a version.
  Deck stages the pinned Shape desktop adapter in the build tree. CardKit owns the saved graph,
  and draft edits refresh its projection. When opening a project, the desktop reuses the material
  identities and pinned heads from its read-only admission check. The native session still owns
  reads and writes, and can resolve detailed material history when needed. A separate desktop
  session checks or accepts an exact draft for the toolbar and print dialog. An edit invalidates
  any outstanding review even if the user later returns to the same draft. The GUI adopts the saved kit's
  catalog entry and derivation only for the matching open project and draft.
- The CardKit template owner validates passive SVGs, binds card fields and named palettes, and
  supplies the same SVG face to preview and print. A kit pins one exact template revision with its
  per-card artwork. Deck CLI stages portable source folders through the existing project publisher.
  The document controller calls that service and the workspace edits the same saved draft.
- The Codex artwork controller owns a single local App Server task, validated temporary
  images and the explicit apply action for manual and chat requests. Chat can reference
  the card's pinned original or a selected image. The CLI previews one candidate through
  the existing CardKit renderer at the captured draft digest. Deck imports the chosen PNG
  through its normal material intake and uses CardKit's saved-draft check for the change
  to the card.
- The workspace switches the right inspector between Content, Layout and Chat while
  keeping the canvas geometry independent of the conversation. The Codex chat panel owns
  the message view, composer, chat selection and attachment choices. The card
  under the pointer, the card on the canvas and the cards selected for editing can differ.
  `CardChatActions` captures the requested scope and current draft before sending, checks
  the target again on return and records the actual outcome for follow-up messages.
  `CardChatPlan` defines the model's allowed operations and the routing between a text reply,
  a card operation and an artwork request. An artwork request starts the controller and
  returns a candidate to chat for review. An edit goes through the workbench's existing save
  and history path as one change. A restored draft can have the same digest as an earlier
  draft, so an outstanding turn also depends on the editing generation.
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
  share the installed CLI selection. A chat
  response carries data for Deck to validate. Only Deck can save a card, start artwork
  generation, adopt a version or export a file. Keep file selection and attachment decoding
  separate from model-proposed operations.
- Explicit integration adapters exchange selected material snapshots and receipts with Shape and
  Shadow. A connection must not become a second writable owner of either application's project.
- CLI/AI actions use the same card services as the desktop. Actual PDF export must consume the
  existing print plan and writer; a plan or material ZIP is not a PDF.
- Upstream dependency pins, imported source provenance and licenses remain reviewable. The
  vendored owners retain their complete crate boundaries and MIT licenses; `shape-cardkit-provenance.json`
  lists base file hashes and intentional adaptations. CLI and native bridge resolve the same Cargo
  patches. Image placeholders are authoring aids; missing artwork still blocks printing.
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
solid card backs with adjustable back bleed; single-sided or duplex PDF; independent open/save; selected-material integration;
machine-readable actions and output verification.

Front bleed, mixed-size packing, per-card backs, a game engine, a general plugin SDK and a professional
desktop publishing engine are separate future decisions. Back offsets aid physical calibration;
the PDF workflow does not operate printers or guarantee their mechanical alignment.

## Compatibility

Keep old Shape card projects readable. Any extraction or migration must carry referenced image
bytes, unaccepted work and relevant identities, and must leave the original project intact.
Do not reinterpret historical layouts or rewrite accepted revisions during ordinary opening.
