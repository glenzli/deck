#!/usr/bin/env python3
"""Extract Deck's actual sources and restore supplied and Deck-owned translations."""
import json, subprocess, xml.etree.ElementTree as ET
from pathlib import Path
root=Path(__file__).resolve().parents[1]
path=root/"apps/desktop/translations/shape_zh_CN.ts"
upstream=ET.parse(root/"third_party/shape-ui/upstream_zh_CN.ts").getroot()
known={}
for context in upstream.findall("context"):
    for m in context.findall("message"):
        t=m.find("translation")
        if t is not None and t.get("type") not in ("unfinished","obsolete","vanished"):
            known[(context.findtext("name"),m.findtext("source"))]="".join(t.itertext())
local=json.loads((root/"apps/desktop/translations/deck_zh_CN.json").read_text())
subprocess.run([
    "lupdate", str(root / "apps/desktop/qml"), str(root / "apps/desktop/src"),
    "-no-obsolete", "-locations", "none", "-ts", str(path)
], check=True)
tree=ET.parse(path)
for context in tree.getroot().findall("context"):
    for message in context.findall("message"):
        source=message.findtext("source");translation=message.find("translation")
        value=local.get(source) or known.get((context.findtext("name"),source))
        if value:
            if translation is None:translation=ET.SubElement(message,"translation")
            translation.attrib.pop("type", None)
            if message.get("numerus") == "yes":
                translation.text = None
                for form in translation.findall("numerusform"):
                    translation.remove(form)
                ET.SubElement(translation, "numerusform").text = value
            else:
                translation.text = value
ET.indent(tree,space="    ")
tree.write(path,encoding="utf-8",xml_declaration=True)
subprocess.run(["python3",str(root/"scripts/check_translations.py")],check=True)
