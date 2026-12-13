//! An accepted shared SVG source and the element IDs that cards can populate.
use super::text;
use crate::WorkingInput;
use serde::{Deserialize, Serialize};
use std::collections::{BTreeMap, BTreeSet};

pub const CARD_TEMPLATE_MAX_BYTES: u64 = 128 * 1024;
const MAX_TEXT_SLOTS: usize = 32;
pub type CardTemplatePalettes = BTreeMap<String, BTreeMap<String, String>>;

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct CardTemplate {
    pub source: WorkingInput,
    pub bindings: CardTemplateBindings,
    #[serde(default, skip_serializing_if = "BTreeMap::is_empty")]
    pub palettes: CardTemplatePalettes,
}

impl CardTemplate {
    /// # Errors
    /// Rejects ambiguous bindings or invalid named collections of RGB colors.
    pub fn validate(&self) -> Result<(), &'static str> {
        self.bindings.validate()?;
        if self.palettes.len() > 64
            || self.palettes.iter().any(|(name, colors)| {
                name.trim().is_empty()
                    || name.trim() != name
                    || !text(name, 64, false)
                    || colors.len() > 32
                    || colors.iter().any(|(from, to)| {
                        !rgb(from) || !rgb(to) || from != &from.to_ascii_uppercase()
                    })
            })
        {
            return Err("palettes need unique names and #RRGGBB colors with uppercase source keys");
        }
        Ok(())
    }
}

fn rgb(color: &str) -> bool {
    color.len() == 7
        && color.starts_with('#')
        && color.as_bytes()[1..].iter().all(u8::is_ascii_hexdigit)
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct CardTemplateBindings {
    pub artwork: String,
    pub text: Vec<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub title: Option<String>,
}

impl CardTemplateBindings {
    /// # Errors
    /// Rejects invalid or duplicate slot IDs and a title that is not a text slot.
    pub fn validate(&self) -> Result<(), &'static str> {
        let mut ids = BTreeSet::from([&self.artwork]);
        if !slot_id(&self.artwork)
            || self.text.len() > MAX_TEXT_SLOTS
            || self.text.iter().any(|id| !slot_id(id) || !ids.insert(id))
            || self
                .title
                .as_ref()
                .is_some_and(|title| !self.text.contains(title))
        {
            return Err(
                "template bindings need unique artwork and text IDs and a valid title slot",
            );
        }
        Ok(())
    }
}

pub(super) fn validate_values(
    fields: &BTreeMap<String, String>,
    template: Option<&CardTemplate>,
) -> Result<(), &'static str> {
    if fields.len() > MAX_TEXT_SLOTS
        || fields.iter().any(|(id, value)| {
            !slot_id(id)
                || !text(value, 2048, false)
                || template.is_some_and(|template| !template.bindings.text.contains(id))
        })
    {
        return Err(
            "template fields must use declared ids and contain at most 2048 bytes per line",
        );
    }
    Ok(())
}

fn slot_id(id: &str) -> bool {
    (1..=64).contains(&id.len())
        && id
            .bytes()
            .all(|c| c.is_ascii_alphanumeric() || matches!(c, b'_' | b'-' | b'.'))
}
