//! Deck project admission and direct use of the existing `CardKit` actions.
use crate::{Result, fail, files::ProjectStage};
use base64::{Engine as _, engine::general_purpose::STANDARD};
use serde::Deserialize;
use serde_json::{Value, json};
use shape_core::ShapeProject;
use shape_domain::{
    ArtifactContentContract, ArtifactId, ArtifactKind, CARD_KIT_DATA_TYPE, CARD_KIT_OPERATOR_TYPE,
    CardKitRequest, ContentDigest, MaterialEditConfiguration, ProjectId, WorkingInput,
};
use std::path::Path;

pub fn require_deck_bundle(path: &Path) -> Result<()> {
    if path
        .extension()
        .and_then(|extension| extension.to_str())
        .is_some_and(|extension| extension.eq_ignore_ascii_case("deck"))
    {
        return Ok(());
    }
    Err(fail(
        "project_format",
        "Choose a local .deck project folder.",
    ))
}

pub fn status(path: &Path) -> Result<Value> {
    require_deck_bundle(path)?;
    let path = path.canonicalize()?;
    require_deck_bundle(&path)?;
    let state = ShapeProject::inspect(&path)?;
    let mut unsupported_artifacts = Vec::new();
    let mut unsupported_operators = Vec::new();
    for artifact in &state.snapshot.artifacts {
        if !matches!(
            artifact.kind,
            ArtifactKind::CardKit | ArtifactKind::ImageRaster | ArtifactKind::TextDocument
        ) {
            unsupported_artifacts.push(json!({"artifact_id":artifact.id,"kind":artifact.kind}));
        }
    }
    for graph in &state.working_graphs {
        let kind = state
            .snapshot
            .artifacts
            .iter()
            .find(|a| a.id == graph.context_artifact_id())
            .map(|a| a.kind);
        for node in graph.operators() {
            let card = kind == Some(ArtifactKind::CardKit)
                && node.operator_type().as_str() == CARD_KIT_OPERATOR_TYPE
                && node.output_data_type().as_str() == CARD_KIT_DATA_TYPE
                && graph.operators().len() == 1
                && node
                    .configuration()
                    .is_some_and(|c| CardKitRequest::from_configuration(c).is_ok());
            // Older Deck files can have an inactive external edit graph. Keep it and all
            // material pins opaque to Deck; the editor only exposes card operations now.
            let legacy_material = kind == Some(ArtifactKind::ImageRaster)
                && MaterialEditConfiguration::from_draft(node).is_ok_and(|c| {
                    c.editor == shape_domain::MaterialEditor::Shadow && graph.operators().len() == 1
                });
            if !card && !legacy_material {
                unsupported_operators.push(json!({"artifact_id":graph.context_artifact_id(),"id":node.id(),"operator_type":node.operator_type()}));
            }
        }
    }
    let mut kits = Vec::new();
    for artifact in state
        .snapshot
        .artifacts
        .iter()
        .filter(|a| a.kind == ArtifactKind::CardKit)
    {
        let mut draft = Value::Null;
        if let Some(graph) = state
            .working_graphs
            .iter()
            .find(|g| g.context_artifact_id() == artifact.id)
            && let [node] = graph.operators()
            && node.operator_type().as_str() == CARD_KIT_OPERATOR_TYPE
            && let Some(composition) = node
                .configuration()
                .and_then(|c| CardKitRequest::from_configuration(c).ok())
        {
            let digest = ContentDigest::from_bytes(&serde_json::to_vec(graph)?).to_string();
            let mut blockers = Vec::new();
            if graph.expected_revision_id() != artifact.accepted_revision {
                blockers.push("output_head_changed");
            }
            let inputs = input_versions(&composition, &state.snapshot.artifacts, &mut blockers);
            draft = json!({"draft_digest":digest,"expected_head":graph.expected_revision_id(),"current_head":artifact.accepted_revision,
                "card_ids":composition.cards.iter().map(|c|&c.id).collect::<Vec<_>>(),"inputs":inputs,"blockers":blockers,
                "requests":{"load":{"action":"draft_load","artifact_id":artifact.id},
                    "check":{"action":"preview","artifact_id":artifact.id,"draft_digest":digest}},
                "accept_requires":["draft_digest from current load/save","review_digest from exact preview","explicit accept request"]});
        }
        kits.push(json!({"artifact_id":artifact.id,"name":artifact.name,
            "source":artifact.accepted_revision.map(|revision_id|WorkingInput{artifact_id:artifact.id,revision_id}),"draft":draft}));
    }
    let allowed = unsupported_artifacts.is_empty() && unsupported_operators.is_empty();
    let mut report = json!({"schema":"deck.project-status/1","read_only":true,
        "project":state.snapshot.metadata,"artifacts":state.snapshot.artifacts,"kits":kits,
        "open_guard":{"allowed":allowed,"unsupported_artifacts":unsupported_artifacts,"unsupported_operators":unsupported_operators},
        "observed":{"scope":"saved_metadata","payloads_checked":false,"transient_candidates":"not_observed","runtime_checked":false}});
    report["snapshot_digest"] = ContentDigest::from_bytes(&serde_json::to_vec(&report)?)
        .to_string()
        .into();
    Ok(report)
}

pub fn require_card_project(path: &Path) -> Result<()> {
    if status(path)?["open_guard"]["allowed"] != true {
        return Err(fail(
            "unsupported_project",
            "This project contains workflows that Deck cannot edit.",
        ));
    }
    Ok(())
}

#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
struct Create {
    name: String,
    composition: CardKitRequest,
}
pub fn create(destination: &Path, request: &Path) -> Result<Value> {
    require_deck_bundle(destination)?;
    let request: Create = serde_json::from_slice(&crate::files::read(request, 96 * 1024)?)?;
    request
        .composition
        .validate()
        .map_err(|e| fail("invalid_composition", e))?;
    if !request.composition.inputs().is_empty() {
        return Err(fail(
            "create_inputs",
            "new projects cannot resolve existing material pins; import the materials before saving",
        ));
    }
    let stage = ProjectStage::new(destination)?;
    let mut project = ShapeProject::create(&stage.path, request.name)?;
    let draft = project.create_card_kit_draft(&request.composition)?;
    let project_id = project.snapshot()?.metadata.id;
    drop(project);
    stage.publish()?;
    Ok(json!({"project_id":project_id,"project":destination.canonicalize()?,"draft":draft}))
}

pub fn card_action(path: &Path, request: &Path) -> Result<Value> {
    let bytes = crate::files::read(request, 96 * 1024)?;
    let text = std::str::from_utf8(&bytes)?;
    require_card_project(path)?;
    let mut project = ShapeProject::open(path)?;
    if matches!(
        serde_json::from_str::<Value>(text)?["action"].as_str(),
        Some("print_plan" | "print_preflight")
    ) {
        return crate::print::action(&project, text);
    }
    Ok(serde_json::from_str(&project.card_kit_action_json(text)?)?)
}

#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
struct ImportRaster {
    name: String,
    path: std::path::PathBuf,
    target: Option<ArtworkTarget>,
}

#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
struct ArtworkTarget {
    artifact_id: ArtifactId,
    draft_digest: String,
    card_id: String,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct ArtworkReference {
    project_id: ProjectId,
    target: ArtworkTarget,
}

/// Reads the original raster on one exact saved card, including historical pins.
pub fn artwork_reference(path: &Path, request: &Path) -> Result<Value> {
    let request: ArtworkReference =
        serde_json::from_slice(&crate::files::read(request, 64 * 1024)?)?;
    // Admission uses the non-migrating inspector before opening the current-schema project.
    require_card_project(path)?;
    let project = ShapeProject::open(path)?;
    let snapshot = project.snapshot()?;
    if snapshot.metadata.id != request.project_id {
        return Err(fail("card_target", "the project identity changed"));
    }
    let draft =
        project.checked_card_kit_draft(request.target.artifact_id, &request.target.draft_digest)?;
    let source = draft
        .composition
        .cards
        .iter()
        .find(|card| card.id == request.target.card_id)
        .and_then(|card| card.artwork)
        .ok_or_else(|| fail("artwork_reference", "the saved card has no artwork pin"))?;
    let revision = project.revision(source.revision_id)?;
    if revision.id != source.revision_id
        || revision.artifact_id != source.artifact_id
        || !snapshot.artifacts.iter().any(|artifact| {
            artifact.id == source.artifact_id && artifact.kind == ArtifactKind::ImageRaster
        })
        || revision.content.media_type != "image/png"
        || revision.content.byte_length > 20 * 1024 * 1024
        || !matches!(revision.content_contract, Some(ArtifactContentContract::ImageRaster(raster))
            if (1..=4096).contains(&raster.width) && (1..=4096).contains(&raster.height))
    {
        return Err(fail(
            "artwork_reference",
            "the pinned artwork exceeds the reference image limits or has an invalid raster contract",
        ));
    }
    let content = project.read_revision_content(source.revision_id)?;
    Ok(json!({"source":source,"png":STANDARD.encode(content.bytes)}))
}

pub fn import_raster(path: &Path, request: &Path) -> Result<Value> {
    let request: ImportRaster = serde_json::from_slice(&crate::files::read(request, 64 * 1024)?)?;
    let bytes = crate::files::read(&request.path, 128 * 1024 * 1024)?;
    require_card_project(path)?;
    let mut project = ShapeProject::open(path)?;
    if let Some(target) = request.target {
        let draft = project.checked_card_kit_draft(target.artifact_id, &target.draft_digest)?;
        if !draft
            .composition
            .cards
            .iter()
            .any(|card| card.id == target.card_id)
        {
            return Err(fail(
                "card_target",
                "the target card is absent from the saved draft",
            ));
        }
    }
    let revision = project.import_raster_bytes(bytes, request.name)?;
    Ok(
        json!({"source":WorkingInput{artifact_id:revision.artifact_id,revision_id:revision.id},"revision":revision}),
    )
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct ArtworkPreview {
    artifact_id: ArtifactId,
    draft_digest: String,
    card_id: String,
    png: std::path::PathBuf,
}

pub fn preview_artwork(path: &Path, request: &Path) -> Result<Value> {
    let request: ArtworkPreview = serde_json::from_slice(&crate::files::read(request, 64 * 1024)?)?;
    require_card_project(path)?;
    Ok(ShapeProject::open(path)?.preview_card_artwork(
        request.artifact_id,
        &request.draft_digest,
        &request.card_id,
        &crate::files::read(&request.png, 20 * 1024 * 1024)?,
    )?)
}

fn input_versions(
    composition: &CardKitRequest,
    artifacts: &[shape_domain::Artifact],
    blockers: &mut Vec<&'static str>,
) -> Vec<Value> {
    composition.inputs().into_iter().map(|source| {
        let artifact = artifacts.iter().find(|a|a.id == source.artifact_id);
        let head = artifact.and_then(|a|a.accepted_revision);
        let status = match head {
            None => "missing",
            Some(head) if head == source.revision_id => "current",
            Some(_) => "changed",
        };
        let artwork = composition.uses_artwork(source);
        let text = composition.cards.iter().any(|c|c.text_material == Some(source))
            || composition.front_template.as_ref().is_some_and(|template| template.source == source);
        let expected_kind = match (artwork,text) {
            (true,false) => Some(ArtifactKind::ImageRaster),
            (false,true) => Some(ArtifactKind::TextDocument),
            _ => None,
        };
        let kind_status = match (artifact,expected_kind) {
            (_,None) => "ambiguous_role",
            (None,_) => "not_observed",
            (Some(a),Some(expected)) if a.kind == expected => "compatible",
            _ => "incompatible",
        };
        for (applies,code) in [
            (status == "missing","input_missing"),(status == "changed","input_head_changed"),
            (kind_status == "incompatible","input_kind_mismatch"),(kind_status == "ambiguous_role","input_role_ambiguous"),
        ] {
            if applies && !blockers.contains(&code) { blockers.push(code); }
        }
        json!({"source":source,"current_revision":head,"status":status,"expected_kind":expected_kind,
            "observed_kind":artifact.map(|a|a.kind),"kind_status":kind_status})
    }).collect()
}
