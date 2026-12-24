//! Portable editable template projects. CardKit remains the owner of durable revisions.
use crate::{Result, fail, files, project};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use shape_core::{CardKitDraft, CardTemplateSvg, ShapeProject};
use shape_domain::{
    ArtifactId, ArtifactRevision, CARD_TEMPLATE_MAX_BYTES, CardImageFit, CardKitBack,
    CardKitRequest, CardTemplate, CardTemplateBindings, CardTemplatePalettes, WorkingInput,
};
use std::{
    collections::BTreeMap,
    fs,
    path::{Path, PathBuf},
};

const SCHEMA: &str = "deck.template-project/1";
const MAX_IMAGE_BYTES: u64 = 20 * 1024 * 1024;
const MAX_SOURCE_BYTES: u64 = 128 * 1024 * 1024;

#[derive(Deserialize, Serialize)]
#[serde(deny_unknown_fields)]
struct Manifest {
    schema: String,
    name: String,
    template: String,
    #[serde(default, skip_serializing_if = "String::is_empty")]
    brief: String,
    #[serde(default, skip_serializing_if = "String::is_empty")]
    style: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    bindings: Option<CardTemplateBindings>,
    #[serde(default, skip_serializing_if = "BTreeMap::is_empty")]
    palettes: CardTemplatePalettes,
    cards: Vec<SourceCard>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    back: Option<SourceBack>,
}

#[derive(Deserialize, Serialize)]
#[serde(deny_unknown_fields)]
struct SourceCard {
    id: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    artwork: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    palette: Option<String>,
    #[serde(default)]
    fields: BTreeMap<String, String>,
    #[serde(default, skip_serializing_if = "String::is_empty")]
    art_prompt: String,
    #[serde(default = "one")]
    quantity: u16,
}

fn one() -> u16 {
    1
}

#[derive(Deserialize, Serialize)]
#[serde(tag = "mode", rename_all = "snake_case", deny_unknown_fields)]
enum SourceBack {
    Solid {
        color: String,
    },
    Image {
        artwork: Option<String>,
        image_fit: CardImageFit,
        background_color: String,
    },
}

fn pin(revision: &ArtifactRevision) -> WorkingInput {
    WorkingInput {
        artifact_id: revision.artifact_id,
        revision_id: revision.id,
    }
}

struct Intake<'a> {
    root: &'a Path,
    project: &'a mut ShapeProject,
    images: BTreeMap<String, WorkingInput>,
    remaining: u64,
}

impl Intake<'_> {
    fn artwork(&mut self, relative: Option<&str>) -> Result<Option<WorkingInput>> {
        let Some(relative) = relative else {
            return Ok(None);
        };
        if let Some(source) = self.images.get(relative) {
            return Ok(Some(*source));
        }
        let bytes = files::read_material(self.root, relative, MAX_IMAGE_BYTES.min(self.remaining))?;
        let label = relative.rsplit('/').next().unwrap_or(relative);
        let revision = self.project.import_raster_bytes(bytes, label.to_owned())?;
        let length = revision.content.byte_length;
        if length > MAX_IMAGE_BYTES || length > self.remaining {
            return Err(fail(
                "template_artwork_limit",
                "imported artwork exceeds the card material limits",
            ));
        }
        self.remaining -= length;
        let source = pin(&revision);
        self.images.insert(relative.to_owned(), source);
        Ok(Some(source))
    }
}

pub fn import(destination: &Path, source: &Path, override_name: Option<&str>) -> Result<Value> {
    crate::project::require_deck_bundle(destination)?;
    let root = source
        .parent()
        .filter(|path| !path.as_os_str().is_empty())
        .unwrap_or(Path::new("."));
    let input_is_svg = source
        .extension()
        .is_some_and(|ext| ext.eq_ignore_ascii_case("svg"));
    let (mut manifest, svg) = if input_is_svg {
        let name = source
            .file_stem()
            .and_then(|name| name.to_str())
            .unwrap_or("Template cards");
        let svg = String::from_utf8(files::read(source, CARD_TEMPLATE_MAX_BYTES)?)?;
        (
            Manifest {
                schema: SCHEMA.into(),
                name: name.into(),
                template: String::new(),
                brief: String::new(),
                style: String::new(),
                bindings: None,
                palettes: BTreeMap::new(),
                cards: Vec::new(),
                back: None,
            },
            svg,
        )
    } else {
        let manifest: Manifest = serde_json::from_slice(&files::read(source, 96 * 1024)?)?;
        if manifest.schema != SCHEMA || !(1..=64).contains(&manifest.cards.len()) {
            return Err(fail(
                "template_manifest",
                "expected deck.template-project/1 with 1 to 64 cards",
            ));
        }
        let svg = String::from_utf8(files::read_material(
            root,
            &manifest.template,
            CARD_TEMPLATE_MAX_BYTES,
        )?)?;
        (manifest, svg)
    };
    if let Some(name) = override_name {
        manifest.name = name.to_owned();
    }
    for palette in manifest.palettes.values_mut() {
        for (source, target) in std::mem::take(palette) {
            if palette
                .insert(source.to_ascii_uppercase(), target)
                .is_some()
            {
                return Err(fail(
                    "template_palette",
                    "a palette repeats the same SVG source color",
                ));
            }
        }
    }
    let parsed = CardTemplateSvg::parse(&svg, manifest.bindings.as_ref())?;
    parsed.validate_palettes(&manifest.palettes)?;
    if input_is_svg {
        manifest.cards.push(SourceCard {
            id: "card-1".into(),
            artwork: None,
            palette: None,
            fields: parsed.defaults.clone(),
            art_prompt: String::new(),
            quantity: 1,
        });
    }
    let (width, height) = (parsed.canvas_width, parsed.canvas_height);
    let bindings = parsed.bindings;
    let stage = files::ProjectStage::new(destination)?;
    let mut project = ShapeProject::create(&stage.path, manifest.name.clone())?;
    let svg_length = svg.len() as u64;
    let template = CardTemplate {
        source: pin(&project.create_text_document("Card front SVG", svg)?),
        bindings,
        palettes: manifest.palettes,
    };
    template
        .validate()
        .map_err(|message| fail("template_manifest", message))?;
    let mut intake = Intake {
        root,
        project: &mut project,
        images: BTreeMap::new(),
        remaining: MAX_SOURCE_BYTES - svg_length,
    };
    let cards = manifest.cards.into_iter().map(|card| {
        let artwork = intake.artwork(card.artwork.as_deref())?;
        Ok(json!({"id":card.id,"artwork":artwork,"palette":card.palette,"template_fields":card.fields,
            "art_prompt":card.art_prompt,"quantity":card.quantity}))
    }).collect::<Result<Vec<_>>>()?;
    let back = match manifest.back {
        Some(SourceBack::Solid { color }) => Some(CardKitBack::Solid { color }),
        Some(SourceBack::Image {
            artwork,
            image_fit,
            background_color,
        }) => Some(CardKitBack::Image {
            artwork: intake.artwork(artwork.as_deref())?,
            image_fit,
            background_color,
        }),
        None => None,
    };
    let composition: CardKitRequest = serde_json::from_value(json!({
        "name":manifest.name,"canvas_width":width,"canvas_height":height,
        "brief":manifest.brief,"style":manifest.style,
        "front_template":template,"cards":cards,"back":back
    }))?;
    let draft = project.create_card_kit_draft(&composition)?;
    let _ = project.propose_card_kit(draft.artifact_id, &draft.draft_digest)?;
    let project_id = project.snapshot()?.metadata.id;
    drop(project);
    stage.publish()?;
    Ok(json!({"project":destination.canonicalize()?,"project_id":project_id,"draft":draft}))
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Replace {
    artifact_id: ArtifactId,
    draft_digest: String,
    template: PathBuf,
}

pub fn replace(project_path: &Path, request: &Path) -> Result<Value> {
    let request: Replace = serde_json::from_slice(&files::read(request, 64 * 1024)?)?;
    project::require_card_project(project_path)?;
    let mut project = ShapeProject::open(project_path)?;
    let mut draft = project.checked_card_kit_draft(request.artifact_id, &request.draft_digest)?;
    let template = draft
        .composition
        .front_template
        .as_mut()
        .ok_or_else(no_template)?;
    let svg = String::from_utf8(files::read(&request.template, CARD_TEMPLATE_MAX_BYTES)?)?;
    let parsed = CardTemplateSvg::parse(&svg, Some(&template.bindings))?;
    parsed.validate_palettes(&template.palettes)?;
    draft.composition.canvas_width = parsed.canvas_width;
    draft.composition.canvas_height = parsed.canvas_height;
    let previous = project.read_revision_content(template.source.revision_id)?;
    if previous.bytes.as_slice() != svg.as_bytes() {
        template.source = pin(&project.create_text_document("Card front SVG", svg)?);
    }
    let draft = project.save_card_kit_draft(
        request.artifact_id,
        &request.draft_digest,
        &draft.composition,
    )?;
    Ok(json!({"draft":draft}))
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Export {
    artifact_id: ArtifactId,
    draft_digest: String,
    destination: PathBuf,
}

pub fn export(project_path: &Path, request: &Path) -> Result<Value> {
    let request: Export = serde_json::from_slice(&files::read(request, 64 * 1024)?)?;
    let destination = &request.destination;
    let parent = destination
        .parent()
        .filter(|p| !p.as_os_str().is_empty())
        .unwrap_or(Path::new("."))
        .canonicalize()?;
    if parent.starts_with(project_path.canonicalize()?)
        || parent.ancestors().any(|path| {
            path.extension().is_some_and(|ext| {
                ext.eq_ignore_ascii_case("deck") || ext.eq_ignore_ascii_case("shape")
            })
        })
    {
        return Err(fail(
            "template_output",
            "template sources must be exported outside project bundles",
        ));
    }
    project::require_card_project(project_path)?;
    let project = ShapeProject::open(project_path)?;
    let draft = project.checked_card_kit_draft(request.artifact_id, &request.draft_digest)?;
    let stage = files::ProjectStage::new(destination)?;
    write_sources(&project, draft, &stage.path)?;
    stage.publish()?;
    Ok(json!({"destination":destination.canonicalize()?}))
}

fn write_sources(project: &ShapeProject, draft: CardKitDraft, root: &Path) -> Result<()> {
    let composition = draft.composition;
    let template = composition.front_template.ok_or_else(no_template)?;
    let svg = project.read_revision_content(template.source.revision_id)?;
    if svg.revision.artifact_id != template.source.artifact_id
        || !svg.revision.content.media_type.starts_with("text/")
    {
        return Err(fail(
            "template_pin",
            "SVG source does not match its material pin",
        ));
    }
    let parsed =
        CardTemplateSvg::parse(std::str::from_utf8(&svg.bytes)?, Some(&template.bindings))?;
    parsed.validate_palettes(&template.palettes)?;
    if (parsed.canvas_width, parsed.canvas_height)
        != (composition.canvas_width, composition.canvas_height)
    {
        return Err(fail(
            "template_canvas",
            "card canvas must match the SVG template viewBox",
        ));
    }
    fs::create_dir_all(root.join("artwork"))?;
    fs::write(root.join("frame.svg"), &svg.bytes)?;
    let mut images = BTreeMap::new();
    let mut remaining = MAX_SOURCE_BYTES - svg.bytes.len() as u64;
    let mut artwork = |source: Option<WorkingInput>, name: &str| -> Result<Option<String>> {
        let Some(source) = source else {
            return Ok(None);
        };
        let key = (source.artifact_id, source.revision_id);
        if let Some(path) = images.get(&key) {
            return Ok(Some(String::clone(path)));
        }
        let image = project.read_revision_content(source.revision_id)?;
        if image.revision.artifact_id != source.artifact_id
            || image.revision.content.media_type != "image/png"
            || image.revision.content.byte_length > MAX_IMAGE_BYTES.min(remaining)
        {
            return Err(fail(
                "template_pin",
                "artwork source does not match its PNG material pin",
            ));
        }
        remaining -= image.revision.content.byte_length;
        let path = format!("artwork/{name}.png");
        fs::write(root.join(&path), image.bytes)?;
        images.insert(key, path.clone());
        Ok(Some(path))
    };
    let cards = composition
        .cards
        .into_iter()
        .enumerate()
        .map(|(index, card)| {
            let image_path = artwork(card.artwork, &format!("{:02}-{}", index + 1, card.id))?;
            Ok(SourceCard {
                id: card.id,
                artwork: image_path,
                palette: card.palette,
                fields: card.template_fields,
                art_prompt: card.art_prompt,
                quantity: card.quantity,
            })
        })
        .collect::<Result<Vec<_>>>()?;
    let back = match composition.back {
        Some(CardKitBack::Solid { color }) => Some(SourceBack::Solid { color }),
        Some(CardKitBack::Image {
            artwork: pin,
            image_fit,
            background_color,
        }) => Some(SourceBack::Image {
            artwork: artwork(pin, "shared-back")?,
            image_fit,
            background_color,
        }),
        None => None,
    };
    let manifest = Manifest {
        schema: SCHEMA.into(),
        name: composition.name,
        template: "frame.svg".into(),
        brief: composition.brief,
        style: composition.style,
        bindings: Some(template.bindings),
        palettes: template.palettes,
        cards,
        back,
    };
    fs::write(
        root.join("cards.json"),
        serde_json::to_vec_pretty(&manifest)?,
    )?;
    Ok(())
}

fn no_template() -> Box<dyn std::error::Error> {
    fail(
        "template_required",
        "choose a card set with an SVG front template",
    )
}
