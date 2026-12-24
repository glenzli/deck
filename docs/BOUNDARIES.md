# Application boundaries

Deck owns card content, layout, quantities, local materials, and print output. Its Rust store,
CardKit and Qt host build from this repository. Deck opens .deck bundles and checks the saved
content before admitting an editing session. Older Deck files keep their material pins,
accepted history and saved drafts, including historical artwork made in an external editor.

Local images and portable card sources are the file inputs. Shared SVG templates, card-face
archives and print PDFs are explicit outputs. Artwork from Codex is a temporary candidate until
the user chooses to apply it to its captured project, card set, and draft.

The desktop and CLI use the same card services. Accepted source identity and exact saved-draft
checks govern changes, previews and export. MIT source provenance for the imported engine and
desktop components lives in the repository's provenance manifests.
