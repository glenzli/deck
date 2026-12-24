# Deck development conventions

Read DEV_SKELETON.md before changing ownership, persistence or integration boundaries.

- Deck owns card authoring and printing. Its card engine, local project store, and native bridge
  build from checked-in source. Preserve MIT attribution and the exact imported source provenance.
- Ship independent Deck project and local material workflows. Protect existing project bundles
  from writes through unrelated applications or file export routes.
- Apply maintain-source-cohesion when moving responsibilities. Keep models, lifecycle, validation
  and adjacent tests together; application entry points assemble those owners.
- Preserve old card IDs, accepted material versions, flexible/legacy layouts and unaccepted drafts.
  Report unsupported saved workflows during admission and preserve their original data.
- AI and desktop actions use the same services. Requests name the exact target and expected
  version; execution returns a reviewable result and does not silently replace an accepted image.
- Canonical UI strings are English with finished Simplified Chinese translations.
- Build products and test projects stay outside the checkout, normally in ../.deck-local-build
  or a task-private temporary directory. Build native tests before running them.
- Use managed Dev Mesh claims and publication when agents share this repository. Preserve peer
  changes, and designate one native build steward.
