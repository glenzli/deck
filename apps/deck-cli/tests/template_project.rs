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
