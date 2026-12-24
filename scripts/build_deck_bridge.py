#!/usr/bin/env python3
"""Build Deck's CLI and native bridge together, and expose the generated CXX headers."""

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workspace-root", type=Path, required=True)
    parser.add_argument("--target", type=Path, required=True)
    parser.add_argument("--include", type=Path, required=True)
    parser.add_argument("--cargo", default="cargo")
    parser.add_argument("--release", action="store_true")
    args = parser.parse_args()

    command = [
        args.cargo, "build", "--locked", "--manifest-path",
        str(args.workspace_root / "Cargo.toml"), "--package", "deck-cli",
        "--package", "deck-desktop-bridge", "--target-dir", str(args.target),
        "--message-format=json-render-diagnostics",
    ]
    if args.release:
        command.append("--release")
    env = os.environ.copy()
    env.setdefault("CARGO_BUILD_JOBS", "2")

    generated = set()
    with subprocess.Popen(command, stdout=subprocess.PIPE, text=True, env=env) as build:
        for line in build.stdout:
            record = json.loads(line)
            if record["reason"] == "build-script-executed" and (
                "deck-desktop-bridge" in record["package_id"]
            ):
                generated.add(Path(record["out_dir"]) / "cxxbridge/include")
            if record["reason"] == "compiler-message":
                if message := record["message"].get("rendered"):
                    print(message, end="", flush=True)
        if build.wait():
            raise SystemExit("Deck Rust build failed")
    if len(generated) != 1:
        raise SystemExit("Expected one Deck native bridge header directory")

    origin = generated.pop()
    for name in ("rust/cxx.h", "deck-desktop-bridge/src/lib.rs.h"):
        source = origin / name
        destination = args.include / name
        destination.parent.mkdir(parents=True, exist_ok=True)
        if destination.is_symlink():
            destination.unlink()
        if not destination.is_file() or source.read_bytes() != destination.read_bytes():
            shutil.copyfile(source, destination)


if __name__ == "__main__":
    main()
