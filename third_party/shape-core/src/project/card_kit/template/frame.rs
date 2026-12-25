//! Bounded, draft-bound inspections and edits of a shared passive SVG frame.
use super::{CardKitError, CardTemplateSvg, Document, Node, SVG, invalid};
use crate::project::{ShapeProject, card_kit::CardKitDraft};
use roxmltree::ParsingOptions;
use serde::Deserialize;
use serde_json::{Value, json};
use shape_domain::{ArtifactId, CardTemplate, WorkingInput};
use std::collections::BTreeMap;
use std::io::Cursor;

const PROJECTION_BYTES: usize = 11 * 1024;
const FRAGMENT_BYTES: usize = 3 * 1024;
const MAX_PATCHES: usize = 12;
const PREVIEW_ART_SIDE: u32 = 384;

#[derive(Debug, Deserialize)]
#[serde(untagged, deny_unknown_fields)]
pub enum CardFramePatch {
    Element { element: usize, svg: String },
    Text { before: String, after: String },
}

fn frame(draft: &CardKitDraft) -> Result<&CardTemplate, CardKitError> {
    draft
        .composition
        .front_template
        .as_ref()
        .ok_or_else(|| invalid("card kit has no shared frame"))
}

fn svg_document(source: &str) -> Result<Document<'_>, CardKitError> {
    Document::parse_with_options(
        source,
        ParsingOptions {
            nodes_limit: 4096,
            ..Default::default()
        },
    )
    .map_err(|_| invalid("shared frame edit must be passive SVG"))
}

fn editable_element(node: Node<'_, '_>) -> bool {
    node.is_element()
        && node.tag_name().namespace() == Some(SVG)
        && matches!(
            node.tag_name().name(),
            "rect" | "line" | "path" | "circle" | "ellipse" | "polyline" | "polygon" | "image"
        )
        && !node.children().any(|child| child.is_element())
}

fn edits(source: &str, patches: &[CardFramePatch]) -> Result<String, CardKitError> {
    if patches.is_empty() || patches.len() > MAX_PATCHES {
        return Err(invalid("choose 1 to 12 shared frame edits"));
    }
    let svg = svg_document(source)?;
    let nodes: Vec<_> = svg
        .root_element()
        .descendants()
        .filter(|node| node.is_element())
        .collect();
    let mut replacements = BTreeMap::new();
    for patch in patches {
        let CardFramePatch::Element { element, svg } = patch else {
            let CardFramePatch::Text { before, after } = patch else {
                unreachable!()
            };
            if before.is_empty() || before.len() > 6 * 1024 || after.len() > 6 * 1024 {
                return Err(invalid("use a short exact shared frame source fragment"));
            }
            let mut matches = source.match_indices(before);
            let (start, _) = matches
                .next()
                .ok_or_else(|| invalid("shared frame source fragment was not found"))?;
            if matches.next().is_some()
                || replacements
                    .insert(start, (start + before.len(), after.as_str()))
                    .is_some()
            {
                return Err(invalid(
                    "shared frame source fragment must match exactly once",
                ));
            }
            continue;
        };
        let node = nodes
            .get(*element)
            .copied()
            .filter(|node| editable_element(*node))
            .ok_or_else(|| invalid("shared frame edit target must be a shape or artwork slot"))?;
        let replacement = svg.trim();
        if replacement.len() > FRAGMENT_BYTES || node.range().len() > FRAGMENT_BYTES {
            return Err(invalid("shared frame element exceeds the edit budget"));
        }
        if replacement.is_empty() {
            if node.attribute("id").is_some() || node.attribute("data-deck-placeholder").is_some() {
                return Err(invalid(
                    "shared frame edits must preserve named and bound elements",
                ));
            }
        } else {
            let prefix = r#"<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink">"#;
            let wrapper = format!("{prefix}{replacement}</svg>");
            let fragment = svg_document(&wrapper)?;
            let candidate = fragment
                .root_element()
                .first_element_child()
                .filter(|item| {
                    editable_element(*item)
                        && item.has_tag_name("image") == node.has_tag_name("image")
                        && item.range() == (prefix.len()..prefix.len() + replacement.len())
                })
                .ok_or_else(|| {
                    invalid(
                        "replace each frame element with one matching SVG shape or artwork slot",
                    )
                })?;
            if candidate.attribute("id") != node.attribute("id")
                || candidate.attribute("data-deck-placeholder")
                    != node.attribute("data-deck-placeholder")
            {
                return Err(invalid(
                    "shared frame edits must preserve named and bound elements",
                ));
            }
        }
        let range = node.range();
        if replacements
            .insert(range.start, (range.end, replacement))
            .is_some()
        {
            return Err(invalid("shared frame edit repeats an element"));
        }
    }
    let mut result = source.to_owned();
    let mut next_start = source.len();
    for (start, (end, replacement)) in replacements.into_iter().rev() {
        if end > next_start {
            return Err(invalid("shared frame edits overlap"));
        }
        next_start = start;
        result.replace_range(start..end, replacement);
    }
    Ok(result)
}

impl ShapeProject {
    fn card_frame_source(&self, draft: &CardKitDraft) -> Result<String, CardKitError> {
        let source = frame(draft)?.source;
        let content = self.read_revision_content(source.revision_id)?;
        if content.revision.artifact_id != source.artifact_id
            || !content.revision.content.media_type.starts_with("text/")
        {
            return Err(invalid("shared frame pin does not match its text source"));
        }
        std::str::from_utf8(&content.bytes)
            .map(str::to_owned)
            .map_err(|_| invalid("shared frame is not UTF-8"))
    }

    pub(in crate::project::card_kit) fn card_frame_geometry(
        &self,
        artifact: ArtifactId,
        digest: &str,
    ) -> Result<Value, CardKitError> {
        let draft = self.checked_card_kit_draft(artifact, digest)?;
        let source = self.card_frame_source(&draft)?;
        let parsed = CardTemplateSvg::parse(&source, Some(&frame(&draft)?.bindings))?;
        let svg = svg_document(&source)?;
        let mut elements = Vec::new();
        let mut available = 0;
        let mut budget = PROJECTION_BYTES;
        let mut nodes: Vec<_> = svg
            .root_element()
            .descendants()
            .filter(|node| node.is_element())
            .enumerate()
            .collect();
        nodes.sort_by_key(|(element, node)| (!node.has_tag_name("image"), *element));
        for (element, node) in nodes {
            if !editable_element(node) {
                continue;
            }
            available += 1;
            if node.range().len() > FRAGMENT_BYTES {
                continue;
            }
            let item = json!({"element":element, "svg":&source[node.range()],
                "parent":node.parent_element().and_then(|parent| parent.attribute("id")),
                "clip_ancestors":node.ancestors().skip(1).filter_map(|parent| parent.attribute("clip-path")).take(6).collect::<Vec<_>>()});
            let bytes = serde_json::to_vec(&item)?.len() + 1;
            if bytes <= budget {
                budget -= bytes;
                elements.push(item);
            }
        }
        Ok(json!({"canvas":[parsed.canvas_width,parsed.canvas_height],
            "truncated":elements.len() != available,"elements":elements}))
    }

    pub(in crate::project::card_kit) fn card_frame_source_page(
        &self,
        artifact: ArtifactId,
        digest: &str,
        offset: usize,
    ) -> Result<Value, CardKitError> {
        let draft = self.checked_card_kit_draft(artifact, digest)?;
        let source = self.card_frame_source(&draft)?;
        if offset > source.len() || !source.is_char_boundary(offset) {
            return Err(invalid(
                "use the next byte offset returned by the shared frame source",
            ));
        }
        let end = source.floor_char_boundary(source.len().min(offset + 3500));
        Ok(json!({"source": &source[offset..end], "offset": offset,
            "next_offset": (end < source.len()).then_some(end)}))
    }

    pub(in crate::project::card_kit) fn patched_card_frame(
        &self,
        draft: &CardKitDraft,
        patches: &[CardFramePatch],
    ) -> Result<String, CardKitError> {
        let source = self.card_frame_source(draft)?;
        let svg = edits(&source, patches)?;
        if source == svg {
            return Err(invalid("shared frame edit makes no changes"));
        }
        Ok(svg)
    }

    pub(in crate::project::card_kit) fn preview_card_frame(
        &self,
        artifact: ArtifactId,
        digest: &str,
        card_id: &str,
        patches: &[CardFramePatch],
    ) -> Result<Value, CardKitError> {
        let draft = self.checked_card_kit_draft(artifact, digest)?;
        let svg = self.patched_card_frame(&draft, patches)?;
        let original = frame(&draft)?;
        let parsed = CardTemplateSvg::parse(&svg, Some(&original.bindings))?;
        parsed.validate_palettes(&original.palettes)?;
        let mut subset = draft.composition;
        subset.canvas_width = parsed.canvas_width;
        subset.canvas_height = parsed.canvas_height;
        subset.cards.retain(|card| card.id == card_id);
        subset.back = None;
        let card = subset
            .cards
            .first()
            .ok_or_else(|| invalid("frame preview card does not exist"))?;
        let mut materials = self.card_kit_visible_materials(&subset)?;
        let mut artwork = materials
            .iter_mut()
            .find(|material| Some(material.source) == card.artwork);
        if let Some(image) = artwork.as_deref_mut()
            && image
                .image_dimensions
                .is_some_and(|(w, h)| w.max(h) > PREVIEW_ART_SIDE)
        {
            let original =
                image::load_from_memory_with_format(&image.bytes, image::ImageFormat::Png)
                    .map_err(|_| invalid("frame preview artwork could not be decoded"))?;
            let mut bytes = Cursor::new(Vec::new());
            original
                .thumbnail(PREVIEW_ART_SIDE, PREVIEW_ART_SIDE)
                .write_to(&mut bytes, image::ImageFormat::Png)
                .map_err(|_| invalid("frame preview artwork could not be encoded"))?;
            image.bytes = bytes.into_inner();
        }
        Ok(
            json!({"preview_digest":blake3::hash(svg.as_bytes()).to_hex().as_str(),
            "svg":parsed.render(&subset, card, artwork.as_deref())}),
        )
    }

    /// Replaces the frame through the same saved-draft service for file imports and reviewed edits.
    /// # Errors
    /// Rejects a changed draft, incompatible bindings, unsafe SVG, and missing palette colors.
    pub fn replace_card_frame(
        &mut self,
        artifact: ArtifactId,
        digest: &str,
        svg: String,
    ) -> Result<CardKitDraft, CardKitError> {
        let mut draft = self.checked_card_kit_draft(artifact, digest)?;
        let saved = self.card_frame_source(&draft)?;
        let template = draft
            .composition
            .front_template
            .as_mut()
            .ok_or_else(|| invalid("card kit has no shared frame"))?;
        let parsed = CardTemplateSvg::parse(&svg, Some(&template.bindings))?;
        parsed.validate_palettes(&template.palettes)?;
        draft.composition.canvas_width = parsed.canvas_width;
        draft.composition.canvas_height = parsed.canvas_height;
        if saved != svg {
            let revision = self.create_text_document("Card front SVG", svg)?;
            template.source = WorkingInput {
                artifact_id: revision.artifact_id,
                revision_id: revision.id,
            };
        }
        self.save_card_kit_draft(artifact, digest, &draft.composition)
    }
}
