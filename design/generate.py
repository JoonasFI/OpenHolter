#!/usr/bin/env python3
"""Writes the app's CSS and the recorder's C header from tokens.json.

    python3 design/generate.py           write openholter/static/tokens.css and device/ui/oh_tokens.h
    python3 design/generate.py --check   write nothing; fail if a file is out of date

Either way it stops if a text colour misses WCAG AA. Standard library only.
"""
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
T = json.loads((HERE / "tokens.json").read_text(encoding="utf-8"))
NOTE = "Generated from design/tokens.json by design/generate.py. Do not edit."
FAMILIES = list(T["metrics"])
SELECTORS = {
    "dark": ":root",
    "light": ':root[data-theme="light"]',
    "eyesaver": "html.eyesaver",
    "eyesaver-light": 'html.eyesaver[data-theme="light"]',
}


def rgb(h):
    return [int(h[i:i + 2], 16) for i in (1, 3, 5)]


def mix(over, under, share):
    return "#" + "".join(f"{round(a * share + b * (1 - share)):02x}" for a, b in zip(rgb(over), rgb(under)))


def contrast(a, b):
    def lum(h):
        c = [v / 255 for v in rgb(h)]
        c = [v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4 for v in c]
        return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]
    x, y = sorted((lum(a), lum(b)))
    return (y + 0.05) / (x + 0.05)


def subtle(theme):
    """Tile colours of the subtle style: the family colour mixed into the panel."""
    out = {"tile-ink": theme["text"], "tile-edge": "#00000000"}
    for f in FAMILIES:
        for end in ("hi", "lo"):
            out[f"{f}-{end}"] = mix(theme[f"{f}-{end}"], theme["panel"], T["subtle-tiles"][end])
    return out


def contrast_errors():
    pairs = []
    for name, t in T["themes"].items():
        for style, v in (("full", t), ("subtle", {**t, **subtle(t)})):
            pairs += [(f"{name}/{style}: tile-ink on {f}-{e}", v["tile-ink"], v[f"{f}-{e}"]) for f in FAMILIES for e in ("hi", "lo")]
        pairs += [(f"{name}: {k} on {s}", t[k], t[s]) for k in ("text", "muted", "ves", "sves", "sym", "good", "fair", "poor", *FAMILIES)
                  for s in ("bg", "panel")]
        pairs += [(f"{name}: white on {k}", "#ffffff", t[k]) for k in ("danger-hi", "danger-lo", "symptom-hi", "symptom-lo")]
    for name, d in T["device"].items():
        pairs += [(f"device/{name}: {k} on bg", d[k], d["bg"]) for k in ("text", "dim", "ecg", "symptom", "rec", "warn", "ok")]
        pairs += [(f"device/{name}: {k} on {s}", d[k], d[s])
                  for k, s in (("text", "panel_hi"), ("symptom", "panel_hi"), ("on_primary", "primary"), ("on_danger", "danger"))]
    return [f"{what}: {contrast(a, b):.2f} < 4.5" for what, a, b in pairs if contrast(a, b) < 4.5]


def css_block(selector, values):
    return selector + " {\n" + "".join(f"  --{k}: {v};\n" for k, v in values.items()) + "}\n"


def css():
    shared = {"font": f'"{T["font"]["family"]}", system-ui, sans-serif'}
    shared.update({f"type-{k}": f"{v}px" for k, v in T["type"]["web"].items()})
    shared.update({f"space-{k}": f"{v}px" for k, v in T["space"].items()})
    shared.update({f"radius-{k}": f"{v}px" for k, v in T["radius"].items()})
    shared.update({f"ms-{k}": f"{v}ms" for k, v in T["motion"]["ms"].items()})
    shared.update({f"curve-{k}": f"cubic-bezier({', '.join(map(str, v))})" for k, v in T["motion"]["curve"].items()})
    out = f"/* {NOTE} */\n" + css_block(":root", shared)
    for name, t in T["themes"].items():
        sel = SELECTORS[name]
        out += css_block(sel, t) + css_block(sel + '[data-tiles="subtle"]', subtle(t))
    return out


def c_header():
    first = T["device"]["normal"]
    colours = [k for k in first if k not in ("ecg_width", "zones")]
    out = f"/* {NOTE} */\n#pragma once\n#include <stdint.h>\n\n"
    out += "typedef struct {\n    uint32_t " + ", ".join(colours) + ";\n    uint32_t zones[6];\n    int ecg_width;\n} oh_theme_t;\n\n"
    for name, d in T["device"].items():
        out += f"static const oh_theme_t OH_THEME_{name.upper()} = {{\n"
        out += "".join(f"    .{k} = 0x{d[k][1:].upper()},\n" for k in colours)
        out += "    .zones = {" + ", ".join("0x" + z[1:].upper() for z in d["zones"]) + f"}},\n    .ecg_width = {d['ecg_width']},\n}};\n\n"
    out += "".join(f"#define OH_FONT_{k.upper()} {v}\n" for k, v in T["type"]["device"].items())
    out += "".join(f"#define OH_MS_{k.upper().replace('-', '_')} {v}\n" for k, v in T["motion"]["ms"].items())
    # device battery: percent limits (shown at <= low, hidden again at >= low + hysteresis) and the one-off wake
    out += "".join(f"#define OH_BATTERY_{k.upper()} {v}\n" for k, v in T["battery"].items())
    # rest while recording: the dot and duration drift slowly so no AMOLED pixel stays lit
    out += "".join(f"#define OH_REST_{k.upper()} {v}\n" for k, v in T["rest"].items())
    # background scenes (dusk, lake) use the dark theme's family colours on black, as in the apps
    dark = T["themes"]["dark"]
    return out + "".join(f"#define OH_SCENE_{k.upper().replace('-', '_')} 0x{dark[k][1:].upper()}\n" for k in ("heart", "hrv", "breath", "posture-hi", "text"))


def main():
    errors = contrast_errors()
    files = {"openholter/static/tokens.css": css(), "device/ui/oh_tokens.h": c_header()}
    for name, text in files.items():
        path = ROOT / name
        if "--check" in sys.argv:
            if not path.exists() or path.read_text(encoding="utf-8") != text:
                errors.append(f"{name} is out of date: run python3 design/generate.py")
        elif not errors:
            path.write_text(text, encoding="utf-8")
    if errors:
        sys.exit("\n".join(errors))


if __name__ == "__main__":
    main()
