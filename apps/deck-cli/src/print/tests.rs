use super::*;
use std::{fs, path::PathBuf};

struct Fixture {
    root: PathBuf,
    project: ShapeProject,
    source: WorkingInput,
}
impl Fixture {
    fn new() -> Self {
        Self::with_composition(json!({
            "name":"Sheet fixture", "layout":{"mode":"text"},
            "cards":[{"id":"a","title":"A","quantity":6},
                     {"id":"b","title":"B","quantity":4},
                     {"id":"c","title":"C","quantity":2}]
        }))
    }
    fn with_composition(value: Value) -> Self {
        let root = std::env::temp_dir().join(format!("deck-sheet-{}", uuid::Uuid::now_v7()));
        let mut project = ShapeProject::create(root.join("cards.deck"), "Sheet fixture").unwrap();
        let composition: CardKitRequest = serde_json::from_value(value).unwrap();
        let draft = project.create_card_kit_draft(&composition).unwrap();
        let candidate = project
            .propose_card_kit(draft.artifact_id, &draft.draft_digest)
            .unwrap();
        let accepted = project.accept_card_kit(candidate).unwrap();
        Self {
            root,
            project,
            source: WorkingInput {
                artifact_id: accepted.artifact_id,
                revision_id: accepted.id,
            },
        }
    }
    fn plan(&self, imposition: Value) -> Value {
        plan(
            &self.project,
            self.source,
            CardPrintRequestOptions::default(),
            Some(serde_json::from_value(imposition).unwrap()),
        )
        .unwrap()
    }
}
impl Drop for Fixture {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.root);
    }
}

#[test]
fn print_preflight_checks_the_selected_saved_draft_without_adopting_it() {
    let mut f = Fixture::new();
    let draft = f.project.open_card_kit_draft(f.source.artifact_id).unwrap();
    let mut composition = draft.composition;
    composition.cards[0].quantity = 300;
    let draft = f
        .project
        .save_card_kit_draft(f.source.artifact_id, &draft.draft_digest, &composition)
        .unwrap();
    let mut request = json!({
        "action": "print_preflight", "artifact_id": draft.artifact_id, "draft_digest": draft.draft_digest,
        "imposition": {"columns": 1, "rows": 1},
    });
    let overflow = action(&f.project, &request.to_string()).unwrap_err();
    assert!(overflow.to_string().contains("card_print.page_limit"));
    request["imposition"]["content"] = json!("repeat");
    request["imposition"]["card_id"] = json!("b");
    let result = action(&f.project, &request.to_string()).unwrap();
    assert_eq!(
        result["print_preflight"]["draft_digest"],
        draft.draft_digest
    );
    let current = f
        .project
        .checked_card_kit_draft(draft.artifact_id, &draft.draft_digest)
        .unwrap();
    assert_eq!(current.expected_head, Some(f.source.revision_id));
    assert_eq!(current.composition.cards[0].quantity, 300);
    request["draft_digest"] = json!("stale");
    assert!(
        action(&f.project, &request.to_string())
            .unwrap_err()
            .to_string()
            .contains("draft changed")
    );
}

fn n(value: &Value, key: &str) -> f64 {
    value[key].as_f64().unwrap()
}

fn safe_geometry(plan: &Value) {
    let margin = n(&plan["options"], "margin_mm");
    let half = n(&plan["options"], "stroke_width_mm") / 2.0;
    let w = n(plan, "sheet_width_mm");
    let h = n(plan, "sheet_height_mm");
    for page in plan["pages"].as_array().unwrap() {
        let slots = page["slots"].as_array().unwrap();
        if plan["options"]["cut_line_style"] != "dashed_grid" {
            assert_eq!(
                page["crop_marks"].as_array().unwrap().len(),
                slots.len() * 8
            );
        }
        for (i, slot) in slots.iter().enumerate() {
            let r = &slot["rect_mm"];
            let content = &slot["content_rect_mm"];
            assert!(n(content, "x") >= n(r, "x") - 1e-6 && n(content, "y") >= n(r, "y") - 1e-6);
            assert!(n(content, "x") + n(content, "width") <= n(r, "x") + n(r, "width") + 1e-6);
            assert!(n(content, "y") + n(content, "height") <= n(r, "y") + n(r, "height") + 1e-6);
            for other in &slots[i + 1..] {
                let o = &other["rect_mm"];
                assert!(
                    n(r, "x") + n(r, "width") <= n(o, "x") + 1e-6
                        || n(o, "x") + n(o, "width") <= n(r, "x") + 1e-6
                        || n(r, "y") + n(r, "height") <= n(o, "y") + 1e-6
                        || n(o, "y") + n(o, "height") <= n(r, "y") + 1e-6
                );
            }
        }
        for mark in page["crop_marks"].as_array().unwrap() {
            let left = n(mark, "x1").min(n(mark, "x2")) - half;
            let right = n(mark, "x1").max(n(mark, "x2")) + half;
            let top = n(mark, "y1").min(n(mark, "y2")) - half;
            let bottom = n(mark, "y1").max(n(mark, "y2")) + half;
            assert!(
                left >= margin - 1e-6 && top >= margin - 1e-6,
                "grid {}x{}: left {left}, top {top}, margin {margin}",
                plan["columns"],
                plan["rows"]
            );
            assert!(right <= w - margin + 1e-6 && bottom <= h - margin + 1e-6);
            for slot in slots {
                let r = &slot["rect_mm"];
                assert!(
                    right <= n(r, "x") + 1e-6
                        || left >= n(r, "x") + n(r, "width") - 1e-6
                        || bottom <= n(r, "y") + 1e-6
                        || top >= n(r, "y") + n(r, "height") - 1e-6
                );
            }
        }
    }
}

#[test]
fn legacy_plan_is_unchanged_without_imposition() {
    let f = Fixture::new();
    let actual = plan(
        &f.project,
        f.source,
        CardPrintRequestOptions::default(),
        None,
    )
    .unwrap();
    let original = serde_json::to_value(
        f.project
            .plan_card_print_request(f.source, &CardPrintRequestOptions::default())
            .unwrap(),
    )
    .unwrap();
    assert_eq!(actual, original);
}

#[test]
fn quick_grids_reuse_admitted_faces_and_keep_crop_marks_clear() {
    let f = Fixture::new();
    for (c, r) in [(1, 1), (2, 2), (2, 3), (3, 3), (3, 4), (4, 4), (4, 2)] {
        let plan = f.plan(json!({"columns":c,"rows":r}));
        assert_eq!(plan["columns"], c);
        assert_eq!(plan["rows"], r);
        assert_eq!(plan["slots_per_page"], c * r);
        assert_eq!(plan["total_copies"], 12);
        assert_eq!(plan["source"], json!(f.source));
        safe_geometry(&plan);
        let options = serde_json::from_value(plan["options"].clone()).unwrap();
        let original = serde_json::to_value(
            f.project
                .plan_card_print_request(f.source, &options)
                .unwrap(),
        )
        .unwrap();
        assert_eq!(
            plan["cards"], original["cards"],
            "faces never get independently rendered"
        );
    }
}

#[test]
fn mixed_and_repeat_modes_preserve_copy_identity_and_authored_state() {
    let mut f = Fixture::new();
    let before = f.project.open_card_kit_draft(f.source.artifact_id).unwrap();
    let mixed = f.plan(json!({"columns":2,"rows":3}));
    assert_eq!(mixed["page_count"], 2);
    assert_eq!(mixed["pages"][0]["slots"][5]["card_id"], "a");
    assert_eq!(mixed["pages"][1]["slots"][0]["card_id"], "b");
    let each = f.plan(json!({"columns":3,"rows":3,"content":"one_each"}));
    assert_eq!(each["total_copies"], 3);
    assert_eq!(each["page_count"], 1);
    assert_eq!(each["pages"][0]["slots"][2]["card_id"], "c");
    let fill = f.plan(json!({"columns":3,"rows":4,"content":"repeat","card_id":"b"}));
    assert_eq!(fill["total_copies"], 12);
    assert_eq!(fill["cards"].as_array().unwrap().len(), 1);
    assert!(
        fill["pages"][0]["slots"]
            .as_array()
            .unwrap()
            .iter()
            .all(|s| s["card_id"] == "b")
    );
    let repeat = f.plan(json!({"columns":3,"rows":4,"content":"repeat","card_id":"b","copies":13}));
    assert_eq!(repeat["pages"][1]["slots"][0]["copy_index"], 13);
    safe_geometry(&repeat);
    let after = f.project.open_card_kit_draft(f.source.artifact_id).unwrap();
    assert_eq!(before.draft_digest, after.draft_digest);
    assert_eq!(before.expected_head, after.expected_head);
}

#[test]
fn selected_content_admits_the_requested_job_instead_of_authored_quantities() {
    let f = Fixture::with_composition(json!({
        "name":"Large authored quantity", "layout":{"mode":"text"},
        "cards":[{"id":"a","title":"A","quantity":300},
                 {"id":"b","title":"B","quantity":1}]
    }));
    let each = f.plan(json!({"columns":1,"rows":1,"content":"one_each"}));
    assert_eq!(each["total_copies"], 2);
    assert_eq!(each["page_count"], 2);
    let repeat = f.plan(json!({"columns":1,"rows":1,"content":"repeat","card_id":"b","copies":1}));
    assert_eq!(repeat["total_copies"], 1);
    assert_eq!(repeat["page_count"], 1);
    let fill = f.plan(json!({"content":"repeat","card_id":"b"}));
    assert_eq!(fill["total_copies"], fill["slots_per_page"]);
    assert_eq!(fill["page_count"], 1);
    assert!(
        plan(
            &f.project,
            f.source,
            CardPrintRequestOptions::default(),
            Some(serde_json::from_value(json!({"columns":1,"rows":1})).unwrap()),
        )
        .is_err(),
        "authored quantities still exceed the chosen 256-page limit"
    );
}

#[test]
fn repeating_a_readable_card_ignores_unselected_face_overflow() {
    let mut f = Fixture::with_composition(json!({
        "name":"Selected face", "layout":{"mode":"text"},
        "cards":[{"id":"overflow","title":"Long card","rules":"Long text. ".repeat(700)},
                 {"id":"readable","title":"Readable card"}]
    }));
    let before = f.project.open_card_kit_draft(f.source.artifact_id).unwrap();
    let repeated = f.plan(json!({"columns":3,"rows":3,"content":"repeat","card_id":"readable"}));
    assert_eq!(repeated["cards"].as_array().unwrap().len(), 1);
    assert_eq!(repeated["cards"][0]["id"], "readable");
    assert_eq!(repeated["total_copies"], 9);
    safe_geometry(&repeated);
    let all = plan(
        &f.project,
        f.source,
        CardPrintRequestOptions::default(),
        Some(serde_json::from_value(json!({"columns":3,"rows":3,"content":"one_each"})).unwrap()),
    )
    .unwrap_err();
    assert!(
        all.to_string()
            .contains("card_print.text_overflow: card overflow")
    );
    let after = f.project.open_card_kit_draft(f.source.artifact_id).unwrap();
    assert_eq!(before.draft_digest, after.draft_digest);
    assert_eq!(before.expected_head, after.expected_head);
}

#[test]
fn selected_copy_service_keeps_transient_counts_separate_from_authored_limits() {
    let f = Fixture::new();
    let selected = f
        .project
        .plan_card_print_selection_request(
            f.source,
            &CardPrintRequestOptions::default(),
            &[("b".into(), 1000), ("a".into(), 1)],
        )
        .unwrap();
    assert_eq!(selected.total_copies, 1001);
    assert_eq!(selected.cards[0].id, "a", "retain authored card ordering");
    assert_eq!(selected.cards[1].id, "b");
    assert_eq!(
        selected
            .pages
            .last()
            .unwrap()
            .slots
            .last()
            .unwrap()
            .copy_index,
        1000
    );
    assert_eq!(
        f.project.read_card_kit(f.source).unwrap().cards[1].quantity,
        4
    );
    for selection in [
        vec![],
        vec![("a".into(), 0)],
        vec![("a".into(), 1), ("a".into(), 2)],
        vec![("absent".into(), 1)],
        vec![("a".into(), 4097)],
    ] {
        assert!(
            f.project
                .plan_card_print_selection_request(
                    f.source,
                    &CardPrintRequestOptions::default(),
                    &selection,
                )
                .is_err()
        );
    }
}

#[test]
fn invalid_grid_selection_quantity_and_readability_are_rejected() {
    let f = Fixture::new();
    for value in [
        json!({"columns":0,"rows":2}),
        json!({"columns":2}),
        json!({"columns":9,"rows":2}),
        json!({"content":"repeat","card_id":"absent"}),
        json!({"content":"repeat","card_id":"a","copies":0}),
        json!({"content":"repeat","card_id":"a","copies":4097}),
    ] {
        let result = plan(
            &f.project,
            f.source,
            CardPrintRequestOptions::default(),
            Some(serde_json::from_value(value).unwrap()),
        );
        assert!(result.is_err());
    }
    let options = CardPrintRequestOptions {
        gap_mm: 0.0,
        ..Default::default()
    };
    assert!(plan(&f.project, f.source, options, Some(Imposition::default())).is_err());
    assert!(
        serde_json::from_value::<Imposition>(json!({"columns":2,"rows":2,"unknown":true})).is_err()
    );
}

#[test]
fn tight_selected_sheets_share_core_geometry_for_margins_and_partial_pages() {
    let mut f = Fixture::new();
    let before = f.project.open_card_kit_draft(f.source.artifact_id).unwrap();
    let mut widths = Vec::new();
    for margin in [0.0, 5.0, 12.0] {
        let options: CardPrintRequestOptions = serde_json::from_value(json!({
            "cut_line_style":"dashed_grid","gap_mm":0.2,"margin_mm":margin
        }))
        .unwrap();
        let actual = plan(
            &f.project,
            f.source,
            options,
            Some(
                serde_json::from_value(json!({
                    "columns":3,"rows":3,"content":"repeat","card_id":"b","copies":13
                }))
                .unwrap(),
            ),
        )
        .unwrap();
        assert_eq!(actual["source"], json!(f.source));
        assert_eq!(actual["cards"].as_array().unwrap().len(), 1);
        assert_eq!(actual["cards"][0]["id"], "b");
        assert_eq!(
            actual["pages"][0]["crop_marks"].as_array().unwrap().len(),
            8
        );
        assert_eq!(
            actual["pages"][1]["crop_marks"].as_array().unwrap().len(),
            7
        );
        assert_eq!(actual["pages"][1]["slots"][3]["copy_index"], 13);
        safe_geometry(&actual);
        widths.push(n(&actual["options"], "card_width_mm"));
        let mut core = f
            .project
            .plan_card_print_selection_request(
                f.source,
                &serde_json::from_value(actual["options"].clone()).unwrap(),
                &[("b".into(), 13)],
            )
            .unwrap();
        core.impose_grid(3, 3, &(1..=13).map(|i| ("b".into(), i)).collect::<Vec<_>>())
            .unwrap();
        assert_eq!(
            actual["pages"],
            serde_json::to_value(core).unwrap()["pages"]
        );
    }
    assert!(
        widths[0] > widths[1] && widths[1] > widths[2],
        "larger paper margins reduce the actual card faces"
    );
    let after = f.project.open_card_kit_draft(f.source.artifact_id).unwrap();
    assert_eq!(before.draft_digest, after.draft_digest);
    assert_eq!(before.expected_head, after.expected_head);
}

fn back_fixture() -> Fixture {
    Fixture::with_composition(json!({"name":"Two sides","layout":{"mode":"text"},
        "cards":[{"id":"a","title":"A","quantity":6},{"id":"b","title":"B","quantity":4},{"id":"c","title":"C","quantity":3}],
        "back":{"mode":"solid","color":"#123456"}}))
}
fn tight_options(margin: f64) -> CardPrintRequestOptions {
    serde_json::from_value(json!({"cut_line_style":"dashed_grid","gap_mm":0.2,"margin_mm":margin}))
        .unwrap()
}
fn output(fixture: &Fixture, options: CardPrintRequestOptions, imposition: Value) -> Result<Value> {
    plan(
        &fixture.project,
        fixture.source,
        options,
        Some(serde_json::from_value(imposition).unwrap()),
    )
}

#[test]
fn back_bleed_defaults_and_explicit_zero_preserve_wire_geometry_and_fronts() {
    let f = back_fixture();
    let options = tight_options(5.0);
    let mut imposition = json!({"columns":3,"rows":3,"sides":"duplex"});
    let default = output(&f, options, imposition.clone()).unwrap();
    assert_eq!(n(&default["imposition"], "back_bleed_mm"), 1.0);
    imposition["back_bleed_mm"] = json!(1.0);
    assert_eq!(default, output(&f, options, imposition.clone()).unwrap());
    imposition["back_bleed_mm"] = json!(0.0);
    let zero = output(&f, options, imposition).unwrap();
    assert_eq!(n(&zero["imposition"], "back_bleed_mm"), 0.0);

    let mut stripped = default;
    for page in stripped["pages"].as_array_mut().unwrap() {
        let back = page["side"] == "back";
        for slot in page["slots"].as_array_mut().unwrap() {
            let object = slot.as_object_mut().unwrap();
            assert_eq!(object.remove("back_ink_rect_mm").is_some(), back);
            assert_eq!(object.remove("back_render_rect_mm").is_some(), back);
        }
    }
    stripped["imposition"]["back_bleed_mm"] = json!(0.0);
    assert_eq!(
        stripped, zero,
        "zero retains every previous coordinate, crop mark and resource"
    );

    let backs = output(&f, options, json!({"sides":"backs"})).unwrap();
    assert_eq!(n(&backs["imposition"], "back_bleed_mm"), 1.0);
    assert!(
        backs["pages"][0]["slots"][0]
            .get("back_ink_rect_mm")
            .is_some()
    );
    let backs_zero = output(&f, options, json!({"sides":"backs","back_bleed_mm":0})).unwrap();
    assert_eq!(n(&backs_zero["imposition"], "back_bleed_mm"), 0.0);
    assert!(
        backs_zero["pages"][0]["slots"][0]
            .get("back_ink_rect_mm")
            .is_none()
    );

    let front = output(&f, options, json!({"columns":3,"rows":3})).unwrap();
    assert!(front["imposition"].get("back_bleed_mm").is_none());
    let mut explicit_front = output(
        &f,
        options,
        json!({"columns":3,"rows":3,"sides":"fronts","back_bleed_mm":3}),
    )
    .unwrap();
    assert_eq!(n(&explicit_front["imposition"], "back_bleed_mm"), 3.0);
    explicit_front["imposition"]
        .as_object_mut()
        .unwrap()
        .remove("back_bleed_mm");
    assert_eq!(front, explicit_front);
}

#[test]
fn exact_draft_preflight_and_accepted_plan_admit_the_same_back_bleed_and_offsets() {
    let mut f = back_fixture();
    let draft = f.project.open_card_kit_draft(f.source.artifact_id).unwrap();
    let mut pending = draft.composition;
    pending.cards[0].title = "Pending edit".into();
    let saved = f
        .project
        .save_card_kit_draft(draft.artifact_id, &draft.draft_digest, &pending)
        .unwrap();
    let cases = [
        (0.0, json!(0), 0.0, None),
        (0.0, json!(0.001), 0.0, None),
        (5.0, json!(3), 0.0, None),
        (1.0, json!(0.5), 0.5, None),
        (0.0, json!(1), 0.0, Some("card_print.back_bleed")),
        (1.0, json!(1), 0.2, Some("card_print.back_bleed")),
        (1.0, json!(0), 1.2, Some("card_print.back_offset")),
        (5.0, json!(-0.001), 0.0, Some("card_print.back_bleed")),
        (5.0, json!(3.001), 0.0, Some("card_print.back_bleed")),
        (5.0, json!(0.0001), 0.0, Some("card_print.back_bleed")),
        (5.0, json!(null), 0.0, Some("card_print.back_bleed")),
        (5.0, json!("1"), 0.0, Some("card_print.back_bleed")),
    ];
    for (sides, edge) in [("duplex", "long"), ("backs", "short")] {
        for (margin, bleed, offset, error) in &cases {
            let options = json!({
                "cut_line_style":"dashed_grid","gap_mm":0.2,"margin_mm":margin
            });
            let imposition = json!({
                "columns":3,"rows":3,"sides":sides,"flip_edge":edge,
                "back_bleed_mm":bleed,"back_offset_x_mm":offset
            });
            let preflight = action(
                &f.project,
                &json!({"action":"print_preflight","artifact_id":saved.artifact_id,
                       "draft_digest":saved.draft_digest,"options":options,
                       "imposition":imposition})
                .to_string(),
            );
            let planned = action(
                &f.project,
                &json!({"action":"print_plan","source":f.source,
                        "options":options,"imposition":imposition})
                .to_string(),
            );
            if let Some(code) = error {
                for result in [preflight, planned] {
                    assert!(
                        result.unwrap_err().to_string().contains(*code),
                        "expected {code}: {imposition}, margin {margin}"
                    );
                }
            } else {
                assert_eq!(
                    preflight.unwrap()["print_preflight"]["draft_digest"],
                    saved.draft_digest
                );
                assert_eq!(planned.unwrap()["print_plan"]["source"], json!(f.source));
            }
        }
    }
    let current = f
        .project
        .checked_card_kit_draft(saved.artifact_id, &saved.draft_digest)
        .unwrap();
    assert_eq!(current.expected_head, Some(f.source.revision_id));
    assert_eq!(current.composition, pending);
}

#[test]
fn duplex_reflects_exact_slots_and_cut_lines_without_reordering_partial_sheets() {
    let f = back_fixture();
    let mut back_svgs = Vec::new();
    for edge in ["long", "short"] {
        let actual = output(
            &f,
            tight_options(5.0),
            json!({"columns":3,"rows":3,"sides":"duplex","flip_edge":edge}),
        )
        .unwrap();
        assert_eq!(actual["total_copies"], 13);
        assert_eq!(actual["total_placements"], 26);
        assert_eq!(actual["sheet_count"], 2);
        assert_eq!(actual["page_count"], 4);
        assert_eq!(actual["duplex"], true);
        let back = actual["cards"]
            .as_array()
            .unwrap()
            .iter()
            .filter(|card| card["id"] == "@deck/back")
            .collect::<Vec<_>>();
        assert_eq!(back.len(), 1);
        back_svgs.push(back[0]["svg"].clone());
        for sheet in 0..2 {
            let front = &actual["pages"][sheet * 2];
            let back = &actual["pages"][sheet * 2 + 1];
            assert_eq!(front["side"], "front");
            assert_eq!(back["side"], "back");
            assert_eq!(front["sheet_index"], sheet);
            assert_eq!(back["sheet_index"], sheet);
            let slots = front["slots"].as_array().unwrap();
            assert_eq!(slots.len(), if sheet == 0 { 9 } else { 4 });
            for (index, slot) in slots.iter().enumerate() {
                let reverse = &back["slots"][index];
                assert_eq!(slot["card_id"], reverse["card_id"]);
                assert_eq!(slot["copy_index"], reverse["copy_index"]);
                assert_eq!(slot["face"], "front");
                assert_eq!(reverse["face"], "back");
                assert_eq!(reverse["resource_id"], "@deck/back");
                let a = &slot["rect_mm"];
                let b = &reverse["rect_mm"];
                let x = if edge == "long" {
                    n(&actual, "sheet_width_mm") - n(a, "x") - n(a, "width")
                } else {
                    n(a, "x")
                };
                let y = if edge == "short" {
                    n(&actual, "sheet_height_mm") - n(a, "y") - n(a, "height")
                } else {
                    n(a, "y")
                };
                assert!((n(b, "x") - x).abs() < 1e-6 && (n(b, "y") - y).abs() < 1e-6);
                assert!(
                    (n(&reverse["content_rect_mm"], "x")
                        - n(b, "x")
                        - (n(&slot["content_rect_mm"], "x") - n(a, "x")))
                    .abs()
                        < 1e-6
                );
            }
            for (index, line) in front["crop_marks"].as_array().unwrap().iter().enumerate() {
                let mirrored = &back["crop_marks"][index];
                for (axis, size) in [
                    ("x1", "sheet_width_mm"),
                    ("x2", "sheet_width_mm"),
                    ("y1", "sheet_height_mm"),
                    ("y2", "sheet_height_mm"),
                ] {
                    let reflect = if edge == "long" {
                        axis.starts_with('x')
                    } else {
                        axis.starts_with('y')
                    };
                    let expected = if reflect {
                        n(&actual, size) - n(line, axis)
                    } else {
                        n(line, axis)
                    };
                    assert!((n(mirrored, axis) - expected).abs() < 1e-6);
                }
            }
        }
    }
    assert_eq!(
        back_svgs[0], back_svgs[1],
        "flip edges never mirror or rotate the shared SVG payload"
    );
}

#[test]
fn duplex_copy_modes_back_only_and_offset_page_bounds_are_real() {
    let f = back_fixture();
    for (content, expected) in [
        (json!({"content":"one_each"}), 3),
        (json!({"content":"repeat","card_id":"b","copies":13}), 13),
    ] {
        let mut imposition = content;
        imposition["columns"] = json!(3);
        imposition["rows"] = json!(3);
        imposition["sides"] = json!("duplex");
        let actual = output(&f, tight_options(5.0), imposition).unwrap();
        assert_eq!(actual["total_copies"], expected);
        assert_eq!(actual["total_placements"], expected * 2);
    }
    let backs = output(
        &f,
        tight_options(5.0),
        json!({"columns":3,"rows":3,"sides":"backs"}),
    )
    .unwrap();
    assert_eq!(backs["cards"].as_array().unwrap().len(), 1);
    assert_eq!(backs["total_placements"], 13);
    assert_eq!(backs["page_count"], 2);
    assert_eq!(backs["duplex"], false);
    let shifted = output(
        &f,
        tight_options(5.0),
        json!({"columns":3,"rows":3,"sides":"duplex","back_offset_x_mm":1,"back_offset_y_mm":-1}),
    )
    .unwrap();
    let front = &shifted["pages"][0]["slots"][0]["rect_mm"];
    let back = &shifted["pages"][1]["slots"][0]["rect_mm"];
    assert!((n(back, "x") - (210.0 - n(front, "x") - n(front, "width") + 1.0)).abs() < 1e-6);
    assert!((n(back, "y") - (n(front, "y") - 1.0)).abs() < 1e-6);
    assert!(
        output(
            &f,
            tight_options(0.0),
            json!({"columns":3,"rows":3,"sides":"duplex","back_offset_x_mm":0.1})
        )
        .unwrap_err()
        .to_string()
        .contains("card_print.back_offset")
    );
    for offset in [10.001, -10.001, 0.0001] {
        assert!(
            output(
                &f,
                tight_options(5.0),
                json!({"sides":"backs","back_offset_x_mm":offset})
            )
            .unwrap_err()
            .to_string()
            .contains("card_print.back_offset")
        );
    }
    let maximum=output(&f,tight_options(5.0),json!({"columns":4,"rows":4,"content":"repeat","card_id":"b","copies":4096,"sides":"duplex"})).unwrap();
    assert_eq!(maximum["sheet_count"], 256);
    assert_eq!(maximum["page_count"], 512);
    assert_eq!(maximum["total_placements"], 8192);
    assert!(output(&f,tight_options(5.0),json!({"columns":1,"rows":1,"content":"repeat","card_id":"b","copies":257,"sides":"duplex"})).unwrap_err().to_string().contains("card_print.page_limit"));
}

#[test]
fn back_only_ignores_unprinted_front_readability_and_fronts_ignore_unused_back() {
    let f = Fixture::with_composition(json!({"name":"Back only","layout":{"mode":"text"},
        "cards":[{"id":"long","rules":"Long text. ".repeat(700)}],"back":{"mode":"solid","color":"#ffffff"}}));
    let backs = output(
        &f,
        tight_options(5.0),
        json!({"columns":3,"rows":3,"sides":"backs"}),
    )
    .unwrap();
    assert_eq!(backs["total_copies"], 1);
    assert_eq!(backs["pages"][0]["slots"][0]["card_id"], "long");
    assert!(
        output(
            &f,
            tight_options(5.0),
            json!({"columns":3,"rows":3,"sides":"duplex"})
        )
        .unwrap_err()
        .to_string()
        .contains("text_overflow")
    );
    let mut incomplete = Fixture::with_composition(
        json!({"name":"Missing back image","layout":{"mode":"text"},"cards":[{"id":"a","title":"A"}],"back":{"mode":"image","artwork":null}}),
    );
    output(
        &incomplete,
        tight_options(5.0),
        json!({"columns":3,"rows":3}),
    )
    .unwrap();
    assert!(
        output(&incomplete, tight_options(5.0), json!({"sides":"backs"}))
            .unwrap_err()
            .to_string()
            .contains("card_print.back_incomplete")
    );
    let draft = incomplete
        .project
        .open_card_kit_draft(incomplete.source.artifact_id)
        .unwrap();
    let mut preflight = json!({"action":"print_preflight","artifact_id":draft.artifact_id,
        "draft_digest":draft.draft_digest,"options":tight_options(5.0)});
    assert!(action(&incomplete.project, &preflight.to_string()).is_ok());
    for sides in ["duplex", "backs"] {
        preflight["imposition"] = json!({"sides":sides});
        assert!(
            action(&incomplete.project, &preflight.to_string())
                .unwrap_err()
                .to_string()
                .contains("card_print.back_incomplete")
        );
    }
    let absent = Fixture::new();
    assert!(
        output(&absent, tight_options(5.0), json!({"sides":"duplex"}))
            .unwrap_err()
            .to_string()
            .contains("card_print.back_required")
    );
}
