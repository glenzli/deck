//! Transient sheet choices over Shape's admitted card faces and crop-mark geometry.
//! No project writes, second card renderer, or per-copy image payloads.
use crate::{Result, fail};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use shape_core::{
    CardPrintFlipEdge, CardPrintPlan, CardPrintRequestOptions, CardPrintSides,
    CardPrintSidesOptions, ShapeProject,
};
use shape_domain::{ArtifactId, CardKitRequest, WorkingInput};
use std::collections::BTreeMap;

#[derive(Debug, Clone, Copy, Default, Deserialize, Serialize, PartialEq, Eq)]
#[serde(rename_all = "snake_case")]
pub enum Content {
    #[default]
    Quantities,
    OneEach,
    Repeat,
}

#[derive(Debug, Clone, Default, Deserialize, Serialize)]
#[serde(default, deny_unknown_fields)]
pub struct Imposition {
    pub columns: Option<u8>,
    pub rows: Option<u8>,
    pub content: Content,
    pub card_id: Option<String>,
    pub copies: Option<u16>,
    #[serde(skip_serializing_if = "CardPrintSides::is_fronts")]
    pub sides: CardPrintSides,
    #[serde(skip_serializing_if = "CardPrintFlipEdge::is_long")]
    pub flip_edge: CardPrintFlipEdge,
    #[serde(skip_serializing_if = "is_zero")]
    pub back_offset_x_mm: f64,
    #[serde(skip_serializing_if = "is_zero")]
    pub back_offset_y_mm: f64,
    #[serde(
        default,
        skip_serializing_if = "Option::is_none",
        deserialize_with = "deserialize_back_bleed"
    )]
    pub back_bleed_mm: Option<f64>,
}
fn is_zero(value: &f64) -> bool {
    *value == 0.0
}

fn deserialize_back_bleed<'de, D>(deserializer: D) -> std::result::Result<Option<f64>, D::Error>
where
    D: serde::Deserializer<'de>,
{
    f64::deserialize(deserializer)
        .map(Some)
        .map_err(|_| {
            serde::de::Error::custom(
                "card_print.back_bleed: back bleed needs a finite 0 to 3 mm value with 0.001 mm precision",
            )
        })
}

#[derive(Deserialize)]
#[serde(tag = "action", rename_all = "snake_case", deny_unknown_fields)]
enum Request {
    PrintPlan {
        source: WorkingInput,
        #[serde(default)]
        options: CardPrintRequestOptions,
        #[serde(default)]
        imposition: Option<Imposition>,
    },
    PrintPreflight {
        artifact_id: ArtifactId,
        draft_digest: String,
        #[serde(default)]
        options: CardPrintRequestOptions,
        #[serde(default)]
        imposition: Imposition,
    },
}

pub fn action(project: &ShapeProject, text: &str) -> Result<Value> {
    match serde_json::from_str(text)? {
        Request::PrintPlan {
            source,
            options,
            imposition,
        } => {
            let mut result = json!({});
            result["print_plan"] = plan(project, source, options, imposition)?;
            Ok(result)
        }
        Request::PrintPreflight {
            artifact_id,
            draft_digest,
            options,
            imposition,
        } => {
            let draft = project.checked_card_kit_draft(artifact_id, &draft_digest)?;
            let job = imposed_job(&draft.composition, options, &imposition)?;
            project.preflight_card_print_job_request(
                draft.composition,
                &job.options,
                &job.selection,
                job.dimensions,
                &job.sides,
            )?;
            Ok(
                json!({"print_preflight": {"artifact_id": artifact_id, "draft_digest": draft_digest}}),
            )
        }
    }
}

fn grid(imposition: &Imposition) -> Result<Option<(usize, usize)>> {
    match (imposition.columns, imposition.rows) {
        (None, None) => Ok(None),
        (Some(c), Some(r)) if (1..=8).contains(&c) && (1..=8).contains(&r) => {
            Ok(Some((usize::from(c), usize::from(r))))
        }
        _ => Err(fail(
            "print_grid",
            "deck.print.grid: choose 1 to 8 columns and rows",
        )),
    }
}

fn select_copies(
    composition: &CardKitRequest,
    imposition: &Imposition,
    capacity: usize,
) -> Result<Vec<(String, u16)>> {
    let mut copies = Vec::new();
    match imposition.content {
        Content::Quantities | Content::OneEach => {
            for card in &composition.cards {
                let count = if imposition.content == Content::OneEach {
                    1
                } else {
                    card.quantity
                };
                for i in 1..=count {
                    copies.push((card.id.clone(), i));
                }
            }
        }
        Content::Repeat => {
            let card = composition
                .cards
                .iter()
                .find(|c| Some(&c.id) == imposition.card_id.as_ref())
                .ok_or_else(|| {
                    fail(
                        "print_card",
                        "deck.print.card: choose a card from this accepted version",
                    )
                })?;
            let count = imposition.copies.map_or(capacity, usize::from);
            if !(1..=4096).contains(&count) {
                return Err(fail(
                    "print_copies",
                    "card_print.quantity_limit: choose 1 to 4096 copies",
                ));
            }
            for i in 1..=count {
                copies.push((card.id.clone(), u16::try_from(i)?));
            }
        }
    }
    if capacity == 0 || copies.is_empty() || copies.len() > 4096 {
        return Err(fail(
            "print_pages",
            "card_print.page_limit: too many copies or pages",
        ));
    }
    Ok(copies)
}

struct ImposedJob {
    options: CardPrintRequestOptions,
    selection: Vec<(String, u16)>,
    dimensions: Option<(usize, usize)>,
    sides: CardPrintSidesOptions,
}

fn imposed_job(
    composition: &CardKitRequest,
    mut options: CardPrintRequestOptions,
    imposition: &Imposition,
) -> Result<ImposedJob> {
    let dimensions = grid(imposition)?;
    if let Some((columns, rows)) = dimensions {
        options.fit_grid(composition, columns, rows)?;
    }
    // Resolve capacity with geometry alone, then admit the exact requested copies before resources.
    let (columns, rows) = match dimensions {
        Some(grid) => grid,
        None => options.grid_dimensions(composition)?,
    };
    let copies = select_copies(composition, imposition, columns * rows)?;
    if copies.len().div_ceil(columns * rows) > 256 {
        return Err(fail(
            "print_pages",
            "card_print.page_limit: too many copies or pages",
        ));
    }
    let mut selected_quantities = BTreeMap::<String, u16>::new();
    for (id, _) in &copies {
        *selected_quantities.entry(id.clone()).or_default() += 1;
    }
    Ok(ImposedJob {
        options,
        dimensions,
        selection: selected_quantities.into_iter().collect(),
        sides: CardPrintSidesOptions {
            sides: imposition.sides,
            flip_edge: imposition.flip_edge,
            back_offset_x_mm: imposition.back_offset_x_mm,
            back_offset_y_mm: imposition.back_offset_y_mm,
            back_bleed_mm: imposition
                .back_bleed_mm
                .unwrap_or(CardPrintSidesOptions::default().back_bleed_mm),
        },
    })
}

fn plan(
    project: &ShapeProject,
    source: WorkingInput,
    options: CardPrintRequestOptions,
    imposition: Option<Imposition>,
) -> Result<Value> {
    let Some(mut imposition) = imposition else {
        return plan_value(project.plan_card_print_request(source, &options)?);
    };
    let composition = project.read_card_kit(source)?;
    let job = imposed_job(&composition, options, &imposition)?;
    let plan = project.plan_card_print_job_request(
        source,
        &job.options,
        &job.selection,
        job.dimensions,
        &job.sides,
    )?;
    let mut plan = plan_value(plan)?;
    if !imposition.sides.is_fronts() || imposition.back_bleed_mm.is_some() {
        imposition.back_bleed_mm = Some(job.sides.resolved_back_bleed_mm()?);
    }
    plan["imposition"] = json!(imposition);
    Ok(plan)
}

fn plan_value(mut plan: CardPrintPlan) -> Result<Value> {
    // Serde owns the plan's wire shape. Move the large SVG strings into its projection.
    let faces: Vec<_> = plan
        .cards
        .iter_mut()
        .map(|card| std::mem::take(&mut card.svg))
        .collect();
    let mut value = serde_json::to_value(plan)?;
    let cards = value["cards"]
        .as_array_mut()
        .filter(|cards| cards.len() == faces.len())
        .ok_or_else(|| fail("operation_failed", "invalid card resources in print plan"))?;
    for (card, svg) in cards.iter_mut().zip(faces) {
        card["svg"] = Value::String(svg);
    }
    Ok(value)
}

#[cfg(test)]
mod tests;
