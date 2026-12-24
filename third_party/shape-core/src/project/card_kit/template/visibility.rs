//! Declarative selection of passive SVG elements by the card's bound text.
use super::{CardKitError, contents, invalid, plain_text};
use roxmltree::Node;
use serde::{Deserialize, Serialize};
use shape_domain::CardTemplateBindings;
use std::collections::{BTreeMap, BTreeSet};

const DESCRIPTOR: &str = "deck-visibility";
const SCHEMA: &str = "deck.svg-visibility/1";

#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
struct Descriptor {
    schema: String,
    switches: Vec<Switch>,
    #[serde(default)]
    legacy: Vec<String>,
}

#[derive(Debug, Deserialize, Serialize)]
#[serde(deny_unknown_fields)]
struct Switch {
    field: String,
    cases: Vec<Case>,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    otherwise: Vec<String>,
}

#[derive(Debug, Deserialize, Serialize)]
#[serde(deny_unknown_fields)]
struct Case {
    value: String,
    show: Vec<String>,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(super) enum Decision {
    Ordinary,
    Show,
    Hide,
}

#[derive(Debug, Default)]
pub(super) struct Visibility {
    switches: Vec<Switch>,
    targets: BTreeMap<String, usize>,
    legacy: BTreeSet<String>,
}

impl Visibility {
    pub(super) fn parse(
        root: Node<'_, '_>,
        ids: &BTreeMap<&str, Node<'_, '_>>,
        bindings: &CardTemplateBindings,
    ) -> Result<Self, CardKitError> {
        let Some(node) = ids
            .get(DESCRIPTOR)
            .copied()
            .filter(|node| node.has_tag_name("desc"))
        else {
            return Ok(Self::default());
        };
        if node.parent_element() != Some(root) || !plain_text(node) {
            return Err(invalid(
                "SVG visibility descriptor must be a root-level plain-text desc",
            ));
        }
        let descriptor: Descriptor = serde_json::from_str(&contents(node))
            .map_err(|_| invalid("invalid deck.svg-visibility/1 JSON descriptor"))?;
        if descriptor.schema != SCHEMA || descriptor.switches.is_empty() {
            return Err(invalid(
                "SVG visibility requires deck.svg-visibility/1 and a field switch",
            ));
        }
        let mut fields = BTreeSet::new();
        let mut targets = BTreeMap::new();
        for (index, rule) in descriptor.switches.iter().enumerate() {
            if !bindings.text.contains(&rule.field)
                || !fields.insert(&rule.field)
                || rule.cases.is_empty()
            {
                return Err(invalid(
                    "SVG visibility switches need unique bound text fields and cases",
                ));
            }
            let mut values = BTreeSet::new();
            for case in &rule.cases {
                if case.value.len() > 2048
                    || case.value.chars().any(char::is_control)
                    || !values.insert(&case.value)
                {
                    return Err(invalid(
                        "SVG visibility case values must be unique single-line field values",
                    ));
                }
            }
            for shown in rule
                .cases
                .iter()
                .map(|case| &case.show)
                .chain([&rule.otherwise])
            {
                let mut unique = BTreeSet::new();
                for id in shown {
                    let target = drawable(ids, id)?;
                    if target.attribute("display") != Some("none") || !unique.insert(id) {
                        return Err(invalid(
                            "SVG visibility case elements need display=none and unique IDs in each case",
                        ));
                    }
                    if let Some(previous) = targets.insert(id.clone(), index)
                        && previous != index
                    {
                        return Err(invalid(
                            "SVG visibility element cannot belong to two field switches",
                        ));
                    }
                }
            }
        }
        let mut legacy = BTreeSet::new();
        for id in descriptor.legacy {
            let node = drawable(ids, &id)?;
            if !legacy.insert(id)
                || targets.keys().any(|id| {
                    let target = ids[id.as_str()];
                    node.ancestors().any(|ancestor| ancestor == target)
                        || target.ancestors().any(|ancestor| ancestor == node)
                })
            {
                return Err(invalid(
                    "SVG legacy visibility elements must be separate from conditional elements",
                ));
            }
        }
        Ok(Self {
            switches: descriptor.switches,
            targets,
            legacy,
        })
    }

    pub(super) fn decision(&self, id: Option<&str>, fields: &BTreeMap<String, String>) -> Decision {
        let Some(id) = id else {
            return Decision::Ordinary;
        };
        if (!self.switches.is_empty() && id == DESCRIPTOR) || self.legacy.contains(id) {
            return Decision::Hide;
        }
        let Some(&index) = self.targets.get(id) else {
            return Decision::Ordinary;
        };
        let rule = &self.switches[index];
        let value = fields.get(&rule.field).map_or("", String::as_str);
        let shown = rule
            .cases
            .iter()
            .find(|case| case.value == value)
            .map_or(&rule.otherwise, |case| &case.show);
        if shown.iter().any(|target| target == id) {
            Decision::Show
        } else {
            Decision::Hide
        }
    }

    pub(super) fn rules(&self) -> Option<serde_json::Value> {
        (!self.switches.is_empty()).then(|| serde_json::json!(self.switches))
    }
}

fn drawable<'a, 'input>(
    ids: &BTreeMap<&str, Node<'a, 'input>>,
    id: &str,
) -> Result<Node<'a, 'input>, CardKitError> {
    let unsuitable = |node: Node<'_, '_>| {
        node.is_element()
            && matches!(
                node.tag_name().name(),
                "defs" | "style" | "clipPath" | "linearGradient" | "radialGradient" | "image"
            )
    };
    ids.get(id).copied().filter(|node| {
        matches!(node.tag_name().name(),
            "g" | "path" | "rect" | "circle" | "ellipse" | "line" | "polyline" | "polygon" | "text" | "tspan")
            && !node.ancestors().any(unsuitable)
            && !node.descendants().any(unsuitable)
    }).ok_or_else(|| invalid("SVG visibility requires existing drawable IDs outside artwork and shared definitions"))
}
