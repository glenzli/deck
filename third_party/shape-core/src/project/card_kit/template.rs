//! Passive SVG sources and field binding shared by the authoring, export, and print paths.
mod frame;
mod visibility;
pub use frame::CardFramePatch;

use super::{CardKitError, Material, invalid, layout, preview::escape};
use roxmltree::{Document, Node, ParsingOptions};
use shape_domain::{
    CARD_TEMPLATE_MAX_BYTES, CardImageFit, CardKitCard, CardKitRequest, CardTemplateBindings,
    CardTemplatePalettes,
};
use std::collections::{BTreeMap, BTreeSet};
use std::fmt::Write as _;
use visibility::{Decision, Visibility};

const SVG: &str = "http://www.w3.org/2000/svg";
const XLINK: &str = "http://www.w3.org/1999/xlink";
const XML: &str = "http://www.w3.org/XML/1998/namespace";
const ELEMENTS: &[&str] = &[
    "svg",
    "g",
    "defs",
    "title",
    "desc",
    "style",
    "path",
    "rect",
    "circle",
    "ellipse",
    "line",
    "polyline",
    "polygon",
    "text",
    "tspan",
    "image",
    "clipPath",
    "linearGradient",
    "radialGradient",
    "stop",
];
const GEOMETRY: &[&str] = &[
    "viewBox",
    "version",
    "width",
    "height",
    "x",
    "y",
    "x1",
    "y1",
    "x2",
    "y2",
    "cx",
    "cy",
    "r",
    "rx",
    "ry",
    "fx",
    "fy",
    "fr",
    "d",
    "points",
    "dx",
    "dy",
    "rotate",
    "transform",
    "gradientUnits",
    "gradientTransform",
    "spreadMethod",
    "offset",
    "clipPathUnits",
    "preserveAspectRatio",
    "pathLength",
];
const PRESENTATION: &[&str] = &[
    "fill",
    "fill-opacity",
    "fill-rule",
    "stroke",
    "stroke-width",
    "stroke-linecap",
    "stroke-linejoin",
    "stroke-miterlimit",
    "stroke-dasharray",
    "stroke-dashoffset",
    "stroke-opacity",
    "opacity",
    "color",
    "stop-color",
    "stop-opacity",
    "clip-path",
    "clip-rule",
    "font-family",
    "font-size",
    "font-style",
    "font-weight",
    "letter-spacing",
    "word-spacing",
    "text-anchor",
    "dominant-baseline",
    "display",
    "visibility",
];

/// Parsed source and the information needed to author a card set with it.
#[derive(Debug)]
pub struct CardTemplateSvg<'a> {
    document: Document<'a>,
    pub canvas_width: u32,
    pub canvas_height: u32,
    pub bindings: CardTemplateBindings,
    pub defaults: BTreeMap<String, String>,
    pub colors: BTreeSet<String>,
    artwork_rect: [f64; 4],
    fit: CardImageFit,
    image_namespace: String,
    visibility: Visibility,
}

impl<'a> CardTemplateSvg<'a> {
    /// Parses an SVG with local vector art, one empty image slot and plain-text bindings.
    /// # Errors
    /// Rejects active or externally linked content, invalid geometry and unresolved bindings.
    pub fn parse(
        source: &'a str,
        bindings: Option<&CardTemplateBindings>,
    ) -> Result<Self, CardKitError> {
        if source.len() as u64 > CARD_TEMPLATE_MAX_BYTES {
            return Err(invalid("SVG card template exceeds 128 KiB"));
        }
        let document = Document::parse_with_options(
            source,
            ParsingOptions {
                nodes_limit: 4096,
                ..ParsingOptions::default()
            },
        )
        .map_err(|_| invalid("card template must be well-formed XML without a DTD"))?;
        let root = document.root_element();
        if !root.has_tag_name((SVG, "svg")) || document.descendants().any(|node| node.is_pi()) {
            return Err(invalid(
                "expected an SVG root without processing instructions",
            ));
        }
        let (canvas_width, canvas_height) = canvas(root)?;
        let mut ids = BTreeMap::new();
        let mut colors = BTreeSet::new();
        let mut images = Vec::new();
        let mut text_ids = Vec::new();
        for node in root.descendants().filter(Node::is_element) {
            validate_element(node, &mut colors)?;
            if let Some(id) = node.attribute("id") {
                if !identifier(id) || ids.insert(id, node).is_some() {
                    return Err(invalid(
                        "SVG template IDs must be unique simple identifiers",
                    ));
                }
                if node.has_tag_name("text") && plain_text(node) {
                    text_ids.push(id.to_owned());
                }
            }
            if node.has_tag_name("image") {
                images.push(node);
            }
        }
        let [image] = images.as_slice() else {
            return Err(invalid(
                "SVG template requires exactly one artwork image element",
            ));
        };
        let Some(image_id) = image.attribute("id") else {
            return Err(invalid("SVG artwork image element needs an ID"));
        };
        let bindings = match bindings {
            Some(bindings) => bindings.clone(),
            None => CardTemplateBindings {
                artwork: image_id.to_owned(),
                title: ["title", "name", "name-cn", "name-en"]
                    .into_iter()
                    .find_map(|name| text_ids.iter().find(|id| id == &name))
                    .or_else(|| text_ids.first())
                    .cloned(),
                text: text_ids,
            },
        };
        bindings.validate().map_err(invalid)?;
        if bindings.artwork != image_id {
            return Err(invalid(
                "SVG template is missing its bound artwork image ID",
            ));
        }
        let mut defaults = BTreeMap::new();
        for id in &bindings.text {
            let node = ids
                .get(id.as_str())
                .filter(|node| node.has_tag_name("text") && plain_text(**node))
                .ok_or_else(|| invalid("SVG template is missing a bound plain-text element ID"))?;
            let value = contents(*node)
                .split_whitespace()
                .collect::<Vec<_>>()
                .join(" ");
            defaults.insert(id.clone(), value);
        }
        let visibility = Visibility::parse(root, &ids, &bindings)?;
        let artwork_rect = artwork_rect(*image)?;
        let fit = match image.attribute("preserveAspectRatio").map(str::trim) {
            None | Some("xMidYMid" | "xMidYMid meet") => CardImageFit::Contain,
            Some("xMidYMid slice") => CardImageFit::Cover,
            _ => {
                return Err(invalid(
                    "use centered meet or slice fitting for SVG artwork",
                ));
            }
        };
        let image_namespace = (1..)
            .map(|i| format!("deck-artwork-{i}"))
            .find(|name| {
                !ids.contains_key(name.as_str())
                    && !ids.contains_key(format!("{name}-viewport").as_str())
            })
            .expect("bounded template IDs");
        Ok(Self {
            document,
            canvas_width,
            canvas_height,
            bindings,
            defaults,
            colors,
            artwork_rect,
            fit,
            image_namespace,
            visibility,
        })
    }

    pub(super) fn visibility_rules(&self) -> Option<serde_json::Value> {
        self.visibility.rules()
    }

    /// # Errors
    /// Rejects palettes referring to colors missing from this exact SVG.
    pub fn validate_palettes(&self, palettes: &CardTemplatePalettes) -> Result<(), CardKitError> {
        if palettes
            .values()
            .flatten()
            .any(|(source, _)| !self.colors.contains(source))
        {
            return Err(invalid(
                "palette names a source color that does not occur in the SVG template",
            ));
        }
        Ok(())
    }

    pub(super) fn crop_limited(&self, artwork: Option<&Material>) -> bool {
        artwork.is_some_and(|artwork| {
            layout::template_crop_limited(self.artwork_rect, artwork, self.fit)
        })
    }

    pub(super) fn artwork_size(&self) -> [f64; 2] {
        [self.artwork_rect[2], self.artwork_rect[3]]
    }

    pub(super) fn print_size_mm(&self) -> Option<[f64; 2]> {
        let root = self.document.root_element();
        let dimension = |name| {
            let length = root.attribute(name)?.trim();
            let (number, factor) = [("mm", 1.0), ("cm", 10.0), ("in", 25.4)]
                .into_iter()
                .find_map(|(unit, factor)| Some((length.strip_suffix(unit)?, factor)))?;
            let mm = number.trim().parse::<f64>().ok()? * factor;
            (10.0..=300.0)
                .contains(&mm)
                .then(|| (mm * 1000.0).round() / 1000.0)
        };
        Some([dimension("width")?, dimension("height")?])
    }

    pub(super) fn render(
        &self,
        request: &CardKitRequest,
        card: &CardKitCard,
        artwork: Option<&Material>,
    ) -> String {
        let palette = card
            .palette
            .as_ref()
            .and_then(|name| request.front_template.as_ref()?.palettes.get(name));
        let mut svg = String::new();
        self.render_element(
            self.document.root_element(),
            card,
            request.card_title(card),
            artwork,
            palette,
            &mut svg,
        );
        svg
    }

    fn render_element(
        &self,
        node: Node<'_, '_>,
        card: &CardKitCard,
        title: &str,
        artwork: Option<&Material>,
        palette: Option<&Paint>,
        out: &mut String,
    ) {
        let visibility = self
            .visibility
            .decision(node.attribute("id"), &card.template_fields);
        if visibility == Decision::Hide {
            return;
        }
        if node.attribute("data-deck-placeholder") == Some("true") && artwork.is_some() {
            return;
        }
        let tag = node.tag_name().name();
        let root = node == self.document.root_element();
        let image = tag == "image";
        if image && artwork.is_none() {
            return;
        }
        let element = if image { "g" } else { tag };
        write!(out, "<{element}").expect("writing SVG string");
        if root {
            write!(
                out,
                r#" xmlns="{SVG}" xmlns:xlink="{XLINK}" width="{}" height="{}""#,
                self.canvas_width, self.canvas_height
            )
            .expect("writing SVG string");
        }
        for attr in node.attributes() {
            let name = attr.name();
            if (root && matches!(name, "width" | "height"))
                || (image
                    && matches!(
                        name,
                        "href" | "x" | "y" | "width" | "height" | "preserveAspectRatio"
                    ))
                || name == "data-deck-placeholder"
                || (visibility == Decision::Show && name == "display")
            {
                continue;
            }
            let prefix = if attr.namespace() == Some(XML) {
                "xml:"
            } else {
                ""
            };
            let value = if name == "style" {
                rewrite_declarations(attr.value(), palette)
            } else {
                replace_paint(name, attr.value(), palette).to_owned()
            };
            write!(out, " {prefix}{name}=\"{}\"", escape(&value)).expect("writing SVG string");
        }
        out.push('>');
        if let Some(artwork) = artwork.filter(|_| image) {
            layout::render_template_artwork(
                out,
                self.artwork_rect,
                artwork,
                self.fit,
                &self.image_namespace,
            );
        } else if tag == "style" {
            let rules = contents(node);
            for (selector, declarations) in rules.split('}').filter_map(|rule| rule.split_once('{'))
            {
                write!(
                    out,
                    "{}{{{}}}",
                    escape(selector),
                    escape(&rewrite_declarations(declarations, palette))
                )
                .expect("writing SVG string");
            }
        } else if tag == "text"
            && let Some(id) = node
                .attribute("id")
                .filter(|id| self.defaults.contains_key(*id))
        {
            out.push_str(&escape(
                card.template_fields.get(id).map_or("", String::as_str),
            ));
        } else if tag == "title"
            && node.parent_element() == Some(self.document.root_element())
            && !title.trim().is_empty()
        {
            out.push_str(&escape(title));
        } else {
            for child in node.children() {
                if let Some(text) = child.text().filter(|_| child.is_text()) {
                    out.push_str(&escape(text));
                } else if child.is_element() {
                    self.render_element(child, card, title, artwork, palette, out);
                }
            }
        }
        write!(out, "</{element}>").expect("writing SVG string");
    }
}

type Paint = BTreeMap<String, String>;

pub(super) fn for_request<'a>(
    request: &CardKitRequest,
    materials: &'a [Material],
) -> Result<Option<CardTemplateSvg<'a>>, CardKitError> {
    let Some(template) = &request.front_template else {
        return Ok(None);
    };
    let source = materials
        .iter()
        .find(|material| material.source == template.source)
        .ok_or_else(|| invalid("SVG card template source is unavailable"))?;
    let parsed = CardTemplateSvg::parse(
        std::str::from_utf8(&source.bytes)
            .map_err(|_| invalid("SVG template source must be UTF-8"))?,
        Some(&template.bindings),
    )?;
    if (parsed.canvas_width, parsed.canvas_height) != (request.canvas_width, request.canvas_height)
    {
        return Err(invalid("card canvas must match the SVG template viewBox"));
    }
    parsed.validate_palettes(&template.palettes)?;
    Ok(Some(parsed))
}

fn canvas(root: Node<'_, '_>) -> Result<(u32, u32), CardKitError> {
    let bad = || invalid("use a zero-origin SVG viewBox with integral dimensions from 240 to 2400");
    let view_box = root.attribute("viewBox").ok_or_else(bad)?;
    let numbers = view_box
        .split(|c: char| c.is_ascii_whitespace() || c == ',')
        .filter(|part| !part.is_empty())
        .map(str::parse::<u32>)
        .collect::<Result<Vec<_>, _>>()
        .map_err(|_| bad())?;
    match numbers.as_slice() {
        [0, 0, width, height] if (240..=2400).contains(width) && (240..=2400).contains(height) => {
            Ok((*width, *height))
        }
        _ => Err(bad()),
    }
}

fn artwork_rect(image: Node<'_, '_>) -> Result<[f64; 4], CardKitError> {
    let bad =
        || invalid("SVG artwork needs numeric x, y, width and height within the canvas scale");
    let parse = |name, fallback| {
        image
            .attribute(name)
            .or(fallback)
            .and_then(|value| value.parse::<f64>().ok())
            .filter(|value| value.abs() <= 2400.0)
            .ok_or_else(bad)
    };
    let width = parse("width", None)?;
    let height = parse("height", None)?;
    if width < 1.0 || height < 1.0 {
        return Err(bad());
    }
    Ok([
        parse("x", Some("0"))?,
        parse("y", Some("0"))?,
        width,
        height,
    ])
}

fn plain_text(node: Node<'_, '_>) -> bool {
    node.children()
        .all(|child| child.is_text() || child.is_comment())
}

fn contents(node: Node<'_, '_>) -> String {
    node.children()
        .filter(Node::is_text)
        .filter_map(|node| node.text())
        .collect()
}

fn identifier(value: &str) -> bool {
    !value.is_empty()
        && value
            .bytes()
            .all(|byte| byte.is_ascii_alphanumeric() || matches!(byte, b'_' | b'-' | b'.'))
}

fn validate_element(node: Node<'_, '_>, colors: &mut BTreeSet<String>) -> Result<(), CardKitError> {
    let tag = node.tag_name();
    if tag.namespace() != Some(SVG)
        || !ELEMENTS.contains(&tag.name())
        || node.ancestors().count() > 64
    {
        return Err(invalid(
            "SVG template contains unsupported elements or nesting",
        ));
    }
    for attr in node.attributes() {
        let name = attr.name();
        let value = attr.value();
        match (attr.namespace(), name) {
            (None | Some(XLINK), "href") if tag.name() == "image" && value.is_empty() => {}
            (Some(XML), "space" | "lang") => {}
            (None, "id" | "class" | "role" | "aria-label" | "aria-labelledby") => {}
            (None, "data-deck-placeholder")
                if value == "true"
                    && matches!(tag.name(), "g" | "rect" | "text")
                    && node.attribute("id").is_none() => {}
            (None, "style") => validate_declarations(value, colors)?,
            (None, name) if PRESENTATION.contains(&name) => validate_paint(name, value, colors)?,
            (None, name) if GEOMETRY.contains(&name) => {}
            _ => {
                return Err(invalid(
                    "SVG template uses unsupported attributes or nonempty image links",
                ));
            }
        }
    }
    if tag.name() == "style" {
        let css = contents(node);
        if !plain_text(node) || (!css.trim().is_empty() && !css.trim_end().ends_with('}')) {
            return Err(invalid("SVG theme must contain simple class or ID styles"));
        }
        for rule in css.split('}').filter(|rule| !rule.trim().is_empty()) {
            let (selector, values) = rule
                .split_once('{')
                .ok_or_else(|| invalid("SVG theme must contain simple class or ID styles"))?;
            if !selector.split(',').all(|entry| {
                entry
                    .trim()
                    .strip_prefix(['.', '#'])
                    .is_some_and(identifier)
            }) {
                return Err(invalid("SVG theme must contain simple class or ID styles"));
            }
            validate_declarations(values, colors)?;
        }
    }
    Ok(())
}

fn validate_declarations(css: &str, colors: &mut BTreeSet<String>) -> Result<(), CardKitError> {
    for declaration in css.split(';').filter(|value| !value.trim().is_empty()) {
        let (name, value) = declaration
            .split_once(':')
            .ok_or_else(|| invalid("invalid SVG style declaration"))?;
        validate_paint(name.trim(), value.trim(), colors)?;
    }
    Ok(())
}

fn validate_paint(
    name: &str,
    value: &str,
    colors: &mut BTreeSet<String>,
) -> Result<(), CardKitError> {
    let local_url = value
        .strip_prefix("url(#")
        .and_then(|value| value.strip_suffix(')'))
        .is_some_and(identifier);
    if !PRESENTATION.contains(&name)
        || value.contains(['@', '\\', '{', '}'])
        || value.contains("/*")
        || (value.to_ascii_lowercase().contains("url") && !local_url)
    {
        return Err(invalid(
            "SVG styles may use presentation properties and local paint references",
        ));
    }
    if let Some(color) = paint_key(name, value) {
        colors.insert(color);
    }
    Ok(())
}

fn paint_key(name: &str, value: &str) -> Option<String> {
    if !matches!(name, "fill" | "stroke" | "color" | "stop-color") {
        return None;
    }
    let hex = value.trim().strip_prefix('#')?;
    if !hex.bytes().all(|byte| byte.is_ascii_hexdigit()) {
        return None;
    }
    match hex.len() {
        3 => Some(format!(
            "#{}",
            hex.to_ascii_uppercase()
                .chars()
                .flat_map(|c| [c, c])
                .collect::<String>()
        )),
        6 => Some(format!("#{}", hex.to_ascii_uppercase())),
        _ => None,
    }
}

fn replace_paint<'a>(name: &str, value: &'a str, palette: Option<&'a Paint>) -> &'a str {
    palette
        .and_then(|palette| paint_key(name, value).and_then(|key| palette.get(&key)))
        .map_or(value, String::as_str)
}

fn rewrite_declarations(css: &str, palette: Option<&Paint>) -> String {
    let Some(palette) = palette else {
        return css.to_owned();
    };
    css.split(';')
        .filter_map(|entry| entry.split_once(':'))
        .map(|(name, value)| {
            format!(
                "{}:{};",
                name.trim(),
                replace_paint(name.trim(), value.trim(), Some(palette))
            )
        })
        .collect()
}
