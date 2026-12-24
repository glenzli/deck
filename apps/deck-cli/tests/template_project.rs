mod support;

use serde_json::{Value, json};
use std::{fs, path::Path};
use support::{Fixture, decode, png};

const FRAME: &str = r##"<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 630 880">
<style>.accent{fill:#FA5;stroke:#FFAA55}.name{font-size:32}</style>
<rect class="accent" x="0" y="0" width="630" height="880"/>
<image id="artwork" x="20" y="30" width="590" height="600" preserveAspectRatio="xMidYMid slice"/>
<text id="name" class="name" x="25" y="710">Sample</text>
<text id="skill" x="25" y="755">Sample skill</text>
</svg>"##;

fn import(fixture: &Fixture, target: &Path, source: &Path, success: bool) -> Value {
    decode(
        &fixture.raw("import-template", target, None, &[source.to_str().unwrap()]),
        success,
    )
}

fn manifest(fixture: &Fixture) -> Value {
    fs::write(fixture.root.join("frame.svg"), FRAME).unwrap();
    fs::create_dir(fixture.root.join("art")).unwrap();
    fs::write(fixture.root.join("art/one.png"), png(7, 3)).unwrap();
    fs::write(fixture.root.join("art/two.png"), png(3, 7)).unwrap();
    json!({
        "schema":"deck.template-project/1","name":"Two cards","template":"frame.svg",
        "brief":"A small collection of woodland cards","style":"Soft, muted colors",
        "palettes":{"Lake":{"#ffaa55":"#146BA7"}},
        "cards":[
            {"id":"one","artwork":"art/one.png","fields":{"name":"星 & 风","skill":"One"}},
            {"id":"two","artwork":"art/two.png","palette":"Lake","fields":{"name":"<林>","skill":"Two"},"quantity":2}
        ],
        "back":{"mode":"solid","color":"#333333"}
    })
}

fn preview(fixture: &Fixture, draft: &Value, card: &str) -> Value {
    fixture.run("card-kit", Some(&json!({
        "action":"preview","artifact_id":draft["artifact_id"],"draft_digest":draft["draft_digest"],"card_id":card
    })), true)
}

#[test]
fn source_folder_previews_accepts_prints_and_round_trips_an_editable_set() {
    let fixture = Fixture::new();
    let catalog = manifest(&fixture);
    let source = fixture.write("cards.json", &catalog);
    let result = import(&fixture, &fixture.project, &source, true);
    let draft = &result["draft"];
    for file in ["frame.svg", "art/one.png", "art/two.png"] {
        fs::remove_file(fixture.root.join(file)).unwrap();
    }
    let a = preview(&fixture, draft, "one");
    let b = preview(&fixture, draft, "two");
    assert_eq!(a["preview"]["ready_to_export"], true);
    let a_svg = a["preview"]["svg"].as_str().unwrap();
    let b_svg = b["preview"]["svg"].as_str().unwrap();
    assert!(a_svg.contains("星 &amp; 风") && a_svg.contains("fill:#FA5"));
    assert!(b_svg.contains("&lt;林&gt;") && b_svg.contains("fill:#146BA7;stroke:#146BA7;"));
    assert_eq!(
        a["preview"]["template"]["artwork_window"],
        json!({"width":590.0,"height":600.0})
    );
    let candidate = fixture.root.join("candidate.png");
    fs::write(&candidate, png(13, 10)).unwrap();
    let mut request = json!({
        "artifact_id":draft["artifact_id"],"draft_digest":draft["draft_digest"],
        "card_id":"two","png":candidate,
    });
    let before = fixture.run("status", None, true);
    let drawn = fixture.run("preview-artwork", Some(&request), true);
    let candidate_svg = drawn["svg"].as_str().unwrap();
    assert!(candidate_svg.contains("&lt;林&gt;") && candidate_svg.contains("fill:#146BA7"));
    assert_ne!(candidate_svg, b_svg);
    assert_eq!(drawn["crop_limited"], false);
    assert_eq!(before, fixture.run("status", None, true));
    request["draft_digest"] = json!("stale");
    fixture.run("preview-artwork", Some(&request), false);
    fixture.run(
        "import-raster",
        Some(&json!({
            "name":"Rejected candidate","path":candidate,
            "target":{"artifact_id":draft["artifact_id"],"draft_digest":"stale","card_id":"two"}
        })),
        false,
    );
    assert_eq!(before, fixture.run("status", None, true));
    assert_ne!(
        a_svg
            .split("data:image/png;base64,")
            .nth(1)
            .unwrap()
            .split('"')
            .next(),
        b_svg
            .split("data:image/png;base64,")
            .nth(1)
            .unwrap()
            .split('"')
            .next(),
    );
    let accepted = fixture.run("card-kit",Some(&json!({
        "action":"accept","artifact_id":draft["artifact_id"],"draft_digest":draft["draft_digest"],
        "review_digest":b["review_digest"]
    })), true);
    let plan_request = json!({
        "action":"print_plan","source":accepted["source"],
        "imposition":{"columns":2,"rows":2,"sides":"duplex"}
    });
    let plan = fixture.run("card-kit", Some(&plan_request), true);
    assert_eq!(plan["print_plan"]["cards"][0]["svg"], a_svg);
    assert_eq!(plan["print_plan"]["cards"][1]["svg"], b_svg);
    assert_eq!(plan["print_plan"]["cards"][2]["id"], "@deck/back");
    assert_eq!(plan["print_plan"]["total_copies"], 3);

    let copied = fixture.root.join("portable");
    let export = json!({
        "artifact_id":draft["artifact_id"],"draft_digest":accepted["draft"]["draft_digest"],"destination":copied
    });
    fixture.run("export-template", Some(&export), true);
    fixture.run("export-template", Some(&export), false);
    assert_eq!(fs::read_to_string(copied.join("frame.svg")).unwrap(), FRAME);
    let portable = fs::read(copied.join("cards.json")).unwrap();
    let exported: Value = serde_json::from_slice(&portable).unwrap();
    assert_eq!(
        exported["cards"][1]["fields"],
        catalog["cards"][1]["fields"]
    );
    assert_eq!(exported["palettes"]["Lake"]["#FFAA55"], "#146BA7");
    assert_eq!(exported["brief"], catalog["brief"]);
    assert_eq!(exported["style"], catalog["style"]);
    let second = fixture.root.join("reimport.deck");
    let reimported = import(&fixture, &second, &copied.join("cards.json"), true);
    assert_eq!(
        reimported["draft"]["composition"]["style"],
        catalog["style"]
    );

    let replacement = fixture.root.join("replacement.svg");
    fs::write(&replacement, FRAME.replace("y=\"710\"", "y=\"720\"")).unwrap();
    let mut replace = json!({
        "artifact_id":draft["artifact_id"],"draft_digest":draft["draft_digest"],"template":replacement
    });
    fixture.run("replace-template", Some(&replace), false);
    replace["draft_digest"] = accepted["draft"]["draft_digest"].clone();
    let new = fixture.run("replace-template", Some(&replace), true);
    assert_ne!(
        new["draft"]["composition"]["front_template"]["source"],
        draft["composition"]["front_template"]["source"]
    );
    assert_eq!(
        new["draft"]["composition"]["cards"],
        draft["composition"]["cards"]
    );
    assert_eq!(fixture.run("card-kit", Some(&plan_request), true), plan);
}

#[test]
fn template_intake_rejects_invalid_sources_before_publishing_and_starts_from_an_svg() {
    let fixture = Fixture::new();
    let mut catalog = manifest(&fixture);
    catalog["cards"][0]["artwork"] = "../outside.png".into();
    let path = fixture.write("cards.json", &catalog);
    import(&fixture, &fixture.project, &path, false);
    assert!(!fixture.project.exists());
    catalog["cards"][0]["artwork"] = "art/one.png".into();
    let manifest = fixture.write("cards.json", &catalog);
    let frame = fixture.root.join("frame.svg");
    fs::write(&frame, FRAME.replace("</svg>", "<script/></svg>")).unwrap();
    import(&fixture, &fixture.project, &manifest, false);
    assert!(!fixture.project.exists());
    fs::write(&frame, FRAME).unwrap();
    let standalone = import(&fixture, &fixture.project, &frame, true);
    let card = &standalone["draft"]["composition"]["cards"][0];
    assert_eq!(card["template_fields"]["name"], "Sample");
    assert!(card["artwork"].is_null());
    let preview = preview(&fixture, &standalone["draft"], "card-1");
    assert_eq!(preview["preview"]["ready_to_export"], false);
    assert_eq!(preview["preview"]["missing_artwork_ids"], json!(["card-1"]));
}

fn visibility_descriptor() -> Value {
    json!({"schema":"deck.svg-visibility/1","switches":[
        {"field":"attribute","cases":[
            {"value":"疫苗种","show":["shield","accent-mark"]},
            {"value":"数据种","show":["grid"]},
            {"value":"","show":["empty-icon"]},
            {"value":"hide","show":[]}
        ],"otherwise":["empty-icon"]},
        {"field":"rarity","cases":[{"value":"rare","show":["rare-detail","rare-border"]}]}
    ],"legacy":["old-icon"]})
}

fn conditional_frame(descriptor: &Value) -> String {
    let metadata = serde_json::to_string(descriptor)
        .unwrap()
        .replace('&', "&amp;")
        .replace('<', "&lt;");
    FRAME.replace(
        "</svg>",
        &format!(
            r#"
<desc id="deck-visibility">{metadata}</desc>
<g id="old-icon"><circle cx="550" cy="700" r="15"/></g>
<g id="shield" display="none"><path d="M500 660H530V682L515 697L500 682Z"/>
  <g id="rare-detail" display="none"><circle cx="515" cy="676" r="5"/></g>
</g>
<g id="grid" display="none"><rect x="500" y="660" width="20" height="20"/></g>
<circle id="accent-mark" display="none" cx="582" cy="710" r="9"/>
<circle id="empty-icon" display="none" cx="520" cy="675" r="8"/>
<rect id="rare-border" display="none" x="465" y="640" width="130" height="65"/>
<text id="attribute" x="410" y="725">疫苗种</text>
<text id="rarity" x="410" y="755">common</text>
</svg>"#
        ),
    )
}

fn conditional_catalog(fixture: &Fixture) -> Value {
    let mut catalog = manifest(fixture);
    catalog["cards"][0]["fields"]["attribute"] = json!("疫苗种");
    catalog["cards"][0]["fields"]["rarity"] = json!("rare");
    catalog["cards"][0]["palette"] = json!("Lake");
    catalog["cards"][1]["fields"]["attribute"] = json!("数据种");
    catalog["cards"][1]["fields"]["rarity"] = json!("rare");
    catalog
}

fn has_element(svg: &Value, id: &str) -> bool {
    svg.as_str().unwrap().contains(&format!("id=\"{id}\""))
}

#[test]
fn bound_values_select_vector_groups_in_browsing_print_and_portable_sources() {
    let fixture = Fixture::new();
    let catalog = conditional_catalog(&fixture);
    let source = fixture.write("cards.json", &catalog);
    let frame = conditional_frame(&visibility_descriptor());
    fs::write(fixture.root.join("frame.svg"), &frame).unwrap();
    let imported = import(&fixture, &fixture.project, &source, true);
    let draft = &imported["draft"];
    let a = preview(&fixture, draft, "one");
    let b = preview(&fixture, draft, "two");
    let av = &a["preview"]["svg"];
    let bv = &b["preview"]["svg"];
    assert!(
        has_element(av, "shield")
            && has_element(av, "accent-mark")
            && has_element(av, "rare-detail")
    );
    assert!(
        has_element(bv, "grid") && !has_element(bv, "shield") && !has_element(bv, "rare-detail")
    );
    assert!(has_element(av, "rare-border") && has_element(bv, "rare-border"));
    assert!(
        !has_element(av, "old-icon")
            && !has_element(bv, "old-icon")
            && !has_element(av, "deck-visibility")
    );
    assert!(!av.as_str().unwrap().contains("display=\"none\""));
    assert_eq!(
        a["preview"]["template"]["visibility"],
        visibility_descriptor()["switches"]
    );
    assert_eq!(
        a["preview"]["template"]["source"],
        draft["composition"]["front_template"]["source"]
    );
    let browsed = fixture.run("card-kit", Some(&json!({"action":"preview_draft_card","artifact_id":draft["artifact_id"],"draft_digest":draft["draft_digest"],"card_id":"one"})), true);
    assert_eq!(browsed["preview"]["svg"], *av);
    let thumbs = fixture.run("card-kit", Some(&json!({"action":"preview_thumbnails","artifact_id":draft["artifact_id"],"draft_digest":draft["draft_digest"],"card_ids":["one","two"]})), true);
    assert!(
        has_element(&thumbs["thumbnails"]["one"], "shield")
            && has_element(&thumbs["thumbnails"]["two"], "grid")
    );

    let accepted = fixture.run("card-kit", Some(&json!({"action":"accept","artifact_id":draft["artifact_id"],"draft_digest":draft["draft_digest"],"review_digest":a["review_digest"]})), true);
    let old_print = json!({"action":"print_plan","source":accepted["source"]});
    let first_print = fixture.run("card-kit", Some(&old_print), true);
    assert_eq!(first_print["print_plan"]["cards"][0]["svg"], *av);

    let mut current = accepted["draft"].clone();
    for (value, expected) in [
        ("unrecognized", Some("empty-icon")),
        ("", Some("empty-icon")),
        ("hide", None),
        ("数据种", Some("grid")),
    ] {
        let mut composition = current["composition"].clone();
        composition["cards"][0]["template_fields"]["attribute"] = json!(value);
        current = fixture.run("card-kit", Some(&json!({"action":"draft_save","artifact_id":current["artifact_id"],"draft_digest":current["draft_digest"],"composition":composition})), true)["draft"].clone();
        let view = preview(&fixture, &current, "one");
        let svg = &view["preview"]["svg"];
        assert!(!has_element(svg, "shield") && !has_element(svg, "old-icon"));
        assert_eq!(
            has_element(svg, "empty-icon"),
            expected == Some("empty-icon")
        );
        assert_eq!(has_element(svg, "grid"), expected == Some("grid"));
        assert_eq!(current["composition"]["cards"][0]["palette"], "Lake");
        assert_eq!(
            current["composition"]["cards"][1],
            draft["composition"]["cards"][1]
        );
    }
    let changed_preview = preview(&fixture, &current, "one");
    let latest = fixture.run("card-kit", Some(&json!({"action":"accept","artifact_id":current["artifact_id"],"draft_digest":current["draft_digest"],"review_digest":changed_preview["review_digest"]})), true);
    let latest_plan = fixture.run(
        "card-kit",
        Some(&json!({"action":"print_plan","source":latest["source"]})),
        true,
    );
    assert_eq!(
        latest_plan["print_plan"]["cards"][0]["svg"],
        changed_preview["preview"]["svg"]
    );
    assert_eq!(fixture.run("card-kit", Some(&old_print), true), first_print);

    let portable = fixture.root.join("conditional-portable");
    fixture.run("export-template", Some(&json!({"artifact_id":latest["draft"]["artifact_id"],"draft_digest":latest["draft"]["draft_digest"],"destination":portable})), true);
    assert_eq!(
        fs::read_to_string(portable.join("frame.svg")).unwrap(),
        frame
    );
    let second = fixture.root.join("conditional-reimport.deck");
    let restored = import(&fixture, &second, &portable.join("cards.json"), true);
    assert_eq!(
        restored["draft"]["composition"]["cards"][0]["template_fields"],
        latest["draft"]["composition"]["cards"][0]["template_fields"]
    );
    assert_eq!(
        restored["draft"]["composition"]["front_template"]["palettes"],
        latest["draft"]["composition"]["front_template"]["palettes"]
    );
}

#[test]
fn malformed_visibility_rules_reject_import_and_replacement_without_mutating_project() {
    let fixture = Fixture::new();
    let catalog = conditional_catalog(&fixture);
    let source = fixture.write("cards.json", &catalog);
    let frame_path = fixture.root.join("frame.svg");
    for invalid in [
        json!({"schema":"deck.svg-visibility/2","switches":[]}),
        json!({"schema":"deck.svg-visibility/1","switches":[{"field":"unknown","cases":[{"value":"x","show":["shield"]}]}]}),
        json!({"schema":"deck.svg-visibility/1","switches":[{"field":"attribute","cases":[{"value":"x","show":["missing-id"]}]}]}),
        json!({"schema":"deck.svg-visibility/1","switches":[{"field":"attribute","cases":[{"value":"x","show":["old-icon"]}]}]}),
        json!({"schema":"deck.svg-visibility/1","switches":[{"field":"attribute","cases":[{"value":"x","show":["artwork"]}]}]}),
        json!({"schema":"deck.svg-visibility/1","switches":[{"field":"attribute","cases":[{"value":"x","show":["shield"]},{"value":"x","show":["grid"]}]}]}),
        json!({"schema":"deck.svg-visibility/1","switches":[{"field":"attribute","cases":[{"value":"x","show":["shield"]}]},{"field":"rarity","cases":[{"value":"x","show":["shield"]}]}]}),
        json!({"schema":"deck.svg-visibility/1","switches":[{"field":"attribute","cases":[{"value":"x","show":["shield"]}]}],"legacy":["rare-detail"]}),
    ] {
        fs::write(&frame_path, conditional_frame(&invalid)).unwrap();
        import(&fixture, &fixture.project, &source, false);
        assert!(!fixture.project.exists());
    }
    fs::write(&frame_path, conditional_frame(&visibility_descriptor())).unwrap();
    let draft = import(&fixture, &fixture.project, &source, true)["draft"].clone();
    let before = fixture.run("status", None, true);
    let mut invalid = visibility_descriptor();
    invalid["switches"][0]["cases"][0]["show"] = json!(["missing-id"]);
    fs::write(&frame_path, conditional_frame(&invalid)).unwrap();
    fixture.run("replace-template", Some(&json!({"artifact_id":draft["artifact_id"],"draft_digest":draft["draft_digest"],"template":frame_path})), false);
    assert_eq!(fixture.run("status", None, true), before);
}
