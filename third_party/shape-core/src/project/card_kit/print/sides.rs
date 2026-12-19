//! Duplex placement and bleed reflect sheet coordinates while retaining upright card artwork.
use super::{
    CardKitError, CardPrintCutLineStyle, CardPrintLine, CardPrintPage, CardPrintRect, Layout,
    micrometres, mm, print_invalid,
};
use serde::{Deserialize, Serialize};

pub const CARD_BACK_RESOURCE_ID: &str = "@deck/back";
const SHEET_EPSILON_MM: f64 = 1e-6;

#[derive(Debug, Clone, Copy, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum CardPrintSides {
    #[default]
    Fronts,
    Duplex,
    Backs,
}
impl CardPrintSides {
    pub fn is_fronts(&self) -> bool {
        *self == Self::Fronts
    }
}

#[derive(Debug, Clone, Copy, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum CardPrintFlipEdge {
    #[default]
    Long,
    Short,
}
impl CardPrintFlipEdge {
    pub fn is_long(&self) -> bool {
        *self == Self::Long
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize)]
#[serde(rename_all = "snake_case")]
pub enum CardPrintSide {
    Front,
    Back,
}

#[derive(Debug, Clone, Copy, PartialEq, Serialize, Deserialize)]
#[serde(default, deny_unknown_fields)]
pub struct CardPrintSidesOptions {
    pub sides: CardPrintSides,
    pub flip_edge: CardPrintFlipEdge,
    pub back_offset_x_mm: f64,
    pub back_offset_y_mm: f64,
    pub back_bleed_mm: f64,
}

impl Default for CardPrintSidesOptions {
    fn default() -> Self {
        Self {
            sides: CardPrintSides::default(),
            flip_edge: CardPrintFlipEdge::default(),
            back_offset_x_mm: 0.0,
            back_offset_y_mm: 0.0,
            back_bleed_mm: 1.0,
        }
    }
}

impl CardPrintSidesOptions {
    /// Returns the admitted bleed amount in millimetres, normalized to individual micrometres.
    /// # Errors
    /// Rejects nonfinite amounts, values outside 0–3 mm and more than three decimal places.
    pub fn resolved_back_bleed_mm(&self) -> Result<f64, CardKitError> {
        micrometres(self.back_bleed_mm, 0.0, 3.0)
            .map(mm)
            .map_err(|_| {
                print_invalid(
                    "card_print.back_bleed",
                    "back bleed needs a finite 0 to 3 mm value with 0.001 mm precision",
                )
            })
    }

    pub(super) fn validate(&self) -> Result<f64, CardKitError> {
        for value in [self.back_offset_x_mm, self.back_offset_y_mm] {
            micrometres(value, -10.0, 10.0).map_err(|_| {
                print_invalid(
                    "card_print.back_offset",
                    "back offsets need finite -10 to 10 mm values with 0.001 mm precision",
                )
            })?;
        }
        self.resolved_back_bleed_mm()
    }
}

pub(super) fn apply(
    fronts: Vec<CardPrintPage>,
    layout: &Layout,
    stroke_width_mm: f64,
    options: &CardPrintSidesOptions,
) -> Result<Vec<CardPrintPage>, CardKitError> {
    let bleed_mm = options.validate()?;
    if options.sides == CardPrintSides::Fronts {
        return Ok(fronts);
    }
    let mut pages = Vec::with_capacity(
        fronts.len()
            * if options.sides == CardPrintSides::Duplex {
                2
            } else {
                1
            },
    );
    let sheet = (mm(layout.sheet_width), mm(layout.sheet_height));
    for (sheet_index, mut front) in fronts.into_iter().enumerate() {
        let mut back = front.clone();
        back.side = Some(CardPrintSide::Back);
        back.sheet_index = Some(sheet_index);
        for slot in &mut back.slots {
            let old = slot.rect_mm;
            slot.rect_mm = reflect_rect(old, sheet, options);
            slot.content_rect_mm.x += slot.rect_mm.x - old.x;
            slot.content_rect_mm.y += slot.rect_mm.y - old.y;
            slot.face = Some(CardPrintSide::Back);
            slot.resource_id = Some(CARD_BACK_RESOURCE_ID.into());
        }
        for line in &mut back.crop_marks {
            *line = reflect_line(*line, sheet, options);
        }
        admit_back(&back, sheet, stroke_width_mm)?;
        if bleed_mm > 0.0 {
            add_back_bleed(&mut back, layout, options.flip_edge, bleed_mm)?;
        }
        if options.sides == CardPrintSides::Duplex {
            front.index = pages.len();
            front.side = Some(CardPrintSide::Front);
            front.sheet_index = Some(sheet_index);
            for slot in &mut front.slots {
                slot.face = Some(CardPrintSide::Front);
            }
            pages.push(front);
        }
        back.index = pages.len();
        pages.push(back);
    }
    Ok(pages)
}

fn reflect_rect(
    rect: CardPrintRect,
    sheet: (f64, f64),
    options: &CardPrintSidesOptions,
) -> CardPrintRect {
    CardPrintRect {
        x: if options.flip_edge == CardPrintFlipEdge::Long {
            sheet.0 - rect.x - rect.width
        } else {
            rect.x
        } + options.back_offset_x_mm,
        y: if options.flip_edge == CardPrintFlipEdge::Short {
            sheet.1 - rect.y - rect.height
        } else {
            rect.y
        } + options.back_offset_y_mm,
        ..rect
    }
}
fn reflect_line(
    line: CardPrintLine,
    sheet: (f64, f64),
    options: &CardPrintSidesOptions,
) -> CardPrintLine {
    let x = |value| {
        (if options.flip_edge == CardPrintFlipEdge::Long {
            sheet.0 - value
        } else {
            value
        }) + options.back_offset_x_mm
    };
    let y = |value| {
        (if options.flip_edge == CardPrintFlipEdge::Short {
            sheet.1 - value
        } else {
            value
        }) + options.back_offset_y_mm
    };
    CardPrintLine {
        x1: x(line.x1),
        x2: x(line.x2),
        y1: y(line.y1),
        y2: y(line.y2),
    }
}
fn inside_sheet(rect: CardPrintRect, sheet: (f64, f64)) -> bool {
    rect.x >= -SHEET_EPSILON_MM
        && rect.y >= -SHEET_EPSILON_MM
        && rect.x + rect.width <= sheet.0 + SHEET_EPSILON_MM
        && rect.y + rect.height <= sheet.1 + SHEET_EPSILON_MM
}

fn admit_back(
    page: &CardPrintPage,
    sheet: (f64, f64),
    stroke_width_mm: f64,
) -> Result<(), CardKitError> {
    let half = stroke_width_mm / 2.0;
    for rect in page
        .slots
        .iter()
        .flat_map(|slot| [slot.rect_mm, slot.content_rect_mm])
    {
        if !inside_sheet(rect, sheet) {
            return Err(print_invalid(
                "card_print.back_offset",
                "the back offset moves a card outside the sheet",
            ));
        }
    }
    for line in &page.crop_marks {
        if line.x1.min(line.x2) - half < -SHEET_EPSILON_MM
            || line.y1.min(line.y2) - half < -SHEET_EPSILON_MM
            || line.x1.max(line.x2) + half > sheet.0 + SHEET_EPSILON_MM
            || line.y1.max(line.y2) + half > sheet.1 + SHEET_EPSILON_MM
        {
            return Err(print_invalid(
                "card_print.back_offset",
                "the back offset moves a cut line outside the sheet",
            ));
        }
    }
    Ok(())
}

fn add_back_bleed(
    page: &mut CardPrintPage,
    layout: &Layout,
    flip: CardPrintFlipEdge,
    bleed_mm: f64,
) -> Result<(), CardKitError> {
    let half_gap = mm(layout.gap) / 2.0;
    // Shared cuts follow the gap centres, so their finished trim includes half the gap.
    let trim_padding = if layout.cut_line_style == CardPrintCutLineStyle::DashedGrid {
        half_gap
    } else {
        0.0
    };
    let outside = trim_padding + bleed_mm;
    let inside = outside.min(half_gap);
    let padding = |occupied| if occupied { inside } else { outside };
    let sheet = (mm(layout.sheet_width), mm(layout.sheet_height));
    let occupied = page.slots.len();
    for (index, slot) in page.slots.iter_mut().enumerate() {
        // Layout fills the grid in row order, retaining that copy order after reflection.
        let column = index % layout.columns;
        let mut left_neighbor = column > 0;
        let mut right_neighbor = column + 1 < layout.columns && index + 1 < occupied;
        let mut top_neighbor = index >= layout.columns;
        let mut bottom_neighbor = index + layout.columns < occupied;
        if flip == CardPrintFlipEdge::Long {
            std::mem::swap(&mut left_neighbor, &mut right_neighbor);
        } else {
            std::mem::swap(&mut top_neighbor, &mut bottom_neighbor);
        }
        let rect = slot.rect_mm;
        let left = padding(left_neighbor);
        let right = padding(right_neighbor);
        let top = padding(top_neighbor);
        let bottom = padding(bottom_neighbor);
        let ink = CardPrintRect {
            x: rect.x - left,
            y: rect.y - top,
            width: rect.width + left + right,
            height: rect.height + top + bottom,
        };
        if !inside_sheet(ink, sheet) {
            return Err(print_invalid(
                "card_print.back_bleed",
                "back bleed extends outside the paper; reduce bleed, increase sheet clearance, or adjust back offsets",
            ));
        }
        // Remove insignificant floating-point error at an exact physical paper edge.
        let x = ink.x.max(0.0);
        let y = ink.y.max(0.0);
        slot.back_ink_rect_mm = Some(CardPrintRect {
            x,
            y,
            width: (ink.x + ink.width).min(sheet.0) - x,
            height: (ink.y + ink.height).min(sheet.1) - y,
        });

        // Cover the full, symmetric bleed extent even when an individual seam clips the ink.
        // Every copy has the same scale and central framing, including edge and interior cards.
        let content = slot.content_rect_mm;
        let scale = ((rect.width + 2.0 * outside) / content.width)
            .max((rect.height + 2.0 * outside) / content.height);
        let width = content.width * scale;
        let height = content.height * scale;
        slot.back_render_rect_mm = Some(CardPrintRect {
            x: rect.x + (rect.width - width) / 2.0,
            y: rect.y + (rect.height - height) / 2.0,
            width,
            height,
        });
    }
    Ok(())
}
