#!/usr/bin/env python3
"""Every option the app offers must be read by something: a variable of the engine by the engine's sources, a word of the title's graphics
settings by the table of them, and one of the app's own by the app."""
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ENGINE = ["include", "host", "metal", "d3d12_metal", "d3d12_vulkan", "os", "shims_core", "shims_gdk", "isa", "portable"]


def sources(folders):
    names = subprocess.run(["git", "ls-files", "--", *folders], cwd=ROOT, capture_output=True, text=True, check=True).stdout.split("\n")
    return {n: (ROOT / n).read_text(errors="replace") for n in names if re.search(r"\.(c|cc|cpp|h|hpp|mm|m|inc)$", n) and "/tests/" not in n and (ROOT / n).is_file()}


def main():
    options = (ROOT / "ios/App/Options.cpp").read_text()
    engine = sources(ENGINE)
    app = {n: t for n, t in sources(["ios/App"]).items() if not n.endswith("Options.cpp")}
    table = (ROOT / "host/src/title_graphics.cpp").read_text() + (ROOT / "host/src/title_values.cpp").read_text()

    variables = sorted(set(re.findall(r'"((?:GTA6RT|LEONIDA|PORTBETA)_[A-Z0-9_]+)"', options)))
    words = sorted(set(re.findall(r'\.word = "([a-z_]+)"', options)) | set(re.findall(r'\b(?:levels|quality|on_off)\("([a-z_]+)"', options)))
    own = ["metal_hud", "hud", "hud_side", "awake", "recover"]  # the app itself acts on these
    bad = []
    for v in variables:
        readers = [n for n, t in engine.items() if f'"{v}"' in t]
        print(f"{v:36} {readers[0] if readers else 'NOTHING READS IT'}")
        bad += [v] * (not readers)
    for w in words:
        if f'"{w}"' not in table and f'"{w}=' not in table:
            bad.append(w)
    for k in own:
        if not any(f'"{k}"' in t for t in app.values()):
            bad.append(k)
    print(f"{len(variables)} variables, {len(words)} words of the title's graphics settings, {len(own)} of the app; without effect: {', '.join(bad) or 'none'}")
    return bool(bad) or len(variables) < 20 or len(words) < 25


if __name__ == "__main__":
    sys.exit(main())
