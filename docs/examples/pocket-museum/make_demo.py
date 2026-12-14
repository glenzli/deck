"""Build the editable Pocket Museum set and its one-sheet PDF using packaged Deck."""

import argparse
import json
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path, help="deck-cli next to the deck-desktop executable")
    parser.add_argument("output", type=Path, help="new directory for the project and PDF")
    args = parser.parse_args()
    cli = args.cli.resolve(strict=True)
    output = args.output.resolve()
    if output.exists():
        parser.error("Choose a new output directory to keep existing projects and files intact.")
    output.mkdir()
    project = output / "Pocket Museum.deck"
    pdf = output / "Pocket Museum.pdf"
    manifest = Path(__file__).resolve().with_name("cards.json")

    def run(command, path):
        result = subprocess.run(
            [cli, command, project, path], stdout=subprocess.PIPE, check=False
        )
        response = json.loads(result.stdout)
        if result.returncode or response["status"] != "ok":
            raise SystemExit(response.get("message", "Deck command failed"))
        return response["result"]

    draft = run("import-template", manifest)["draft"]
    identity = {key: draft[key] for key in ("artifact_id", "draft_digest")}
    layout = {
        "options": {
            "paper": "a4",
            "margin_mm": 5,
            "cut_line_style": "dashed_grid",
            "stroke_width_mm": 0.2,
            "gap_mm": 0.2,
        },
        "imposition": {"columns": 2, "rows": 3, "content": "quantities"},
    }
    with tempfile.TemporaryDirectory() as work:
        request = Path(work) / "request.json"

        def send(command, **fields):
            request.write_text(json.dumps(fields), encoding="utf-8")
            return run(command, request)

        review = send("card-kit", action="preview", **identity)
        if not review["preview"]["ready_to_export"]:
            raise SystemExit(f"Review the imported cards in {project} before printing.")
        send("card-kit", action="print_preflight", **identity, **layout)
        version = send(
            "card-kit", action="accept", review_digest=review["review_digest"], **identity
        )
        receipt = send(
            "print-pdf",
            schema="deck.pdf-export/1",
            project=str(project),
            source=version["source"],
            destination=str(pdf),
            **layout,
        )
        if not receipt["independently_verified"]:
            raise SystemExit("Deck could not verify the PDF.")
    print(project)
    print(pdf)


if __name__ == "__main__":
    main()
