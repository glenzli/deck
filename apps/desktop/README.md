# Deck desktop

Deck owns the card editor, project admission, settings, native chat, and print output.

The card face occupies the main canvas. A compact card list and one Add menu sit on the left;
the right inspector switches between content and layout without leaving the card. Image-only
cards start with their image and copy count; preserved hidden text stays expandable. Whole-set
proportions, defaults and creative direction are edited in the same inspector. The top bar keeps
printing prominent, while project, version, inspection and archive actions live in named menus.
Drafts save automatically. Adopting a version or a chat-generated image is an explicit action.
Interactive opens inspect a single requested project in the background. Cancelling the inspection
leaves the current document open. Removing a recent entry changes local settings only.
Both layout inspectors put the layout type before the collapsible preset browser. Built-in layouts
expand from six to twelve. The personal library only creates tiles for the current page.

## Built-in components

Cargo builds the local engine, store and CXX bridge from this checkout. CMake links the bridge
into the desktop and packages the companion Deck CLI from the same Cargo invocation.
The bridge exposes project sessions, CardKit operations and local raster intake. Its catalog
carries exact accepted material IDs and revision pins.

The [source record](../../third_party/shape-cardkit-provenance.json) and
[UI source record](../../third_party/shape-ui/sources.json) retain the original MIT attribution
and the exact imported revision. Preview and PDF share the painter in src/card_print_export.*.
Exports and receipts are written to new files outside project bundles.

## Build and run

```sh
cmake --preset desktop-dev
cmake --build ../.deck-local-build/desktop-dev --parallel 2
ctest --test-dir ../.deck-local-build/desktop-dev --output-on-failure
scripts/build_and_promote_debug.sh --app /path/to/validated.app --evidence /path/to/passed-smoke
scripts/run_debug.sh
```

`deck-package-cli` refreshes the bundled CLI even after a CLI-only rebuild. Promotion checks the
exact application and packaged CLI hashes against passed native evidence, copies an immutable
release, then atomically advances `current-debug`. It does not rebuild a supplied validated app.

## macOS release build

Build and test the Apple silicon release on an arm64 Mac with Qt installed.

```sh
cmake --preset desktop-release
cmake --build --preset desktop-release --parallel 2
ctest --preset desktop-release
```

The bundle is `../.deck-local-build/desktop-release/apps/desktop/deck-desktop.app`.
CMake supplies both the bundle version and the desktop executable's `--version` from the project
version. Keep the packaged `deck-cli` beside `deck-desktop` in `Contents/MacOS`.
For distribution, deploy the Qt frameworks and QML plugins into a staged copy of the bundle,
including the offscreen platform plugin used by headless PDF export. Run `--smoke-native` from
the app extracted from the final archive before uploading it.

## Application entry points

- `--project <project.deck> --kit <id>` opens a selected Deck card set after read-only content admission.
- `--export-pdf <request.json> --result <new-result.json>` is file-only and uses the same Qt painter.
  Its request schema is `deck.pdf-export/1`. The packaged CLI independently verifies the completed
  PDF bytes and receipt.

## Localization and verification

`scripts/update_translations.py` extracts actual QML/C++ identities and restores the supplied and
Deck-owned Simplified Chinese catalog. `scripts/check_translations.py` rejects unfinished entries.
The linked `--smoke-native` consumer creates and reopens real projects, checks a Unicode/space/#
path, saves/accepts cards, produces multi-page PDFs through GUI and CLI, and captures 1280px,
1120px and 980px English/Chinese workbenches. Actual pointer interactions cover adding, stable-ID row
reordering/removal, inline layout scopes, artwork chat and project menus, hidden text and printing.
It also exercises keyboard paging of personal layouts, late imports, preview recovery, UTF-8 field
limits, candidate and image batch undo, superseded print checks and page requests, removal from
recent projects, and rejection of external project folders. The default smoke uses isolated
settings and a simulated Codex App Server. Evidence is written outside the checkout.

## Application icon

[Icon assets and provenance](assets/README.md) own the selected imagegen artwork, exact source
hashes and mechanical PNG/ICNS conversion commands. CMake embeds the PNG for Qt window branding
and copies the matching ICNS into the macOS bundle; no developer-local image path is used at runtime.
