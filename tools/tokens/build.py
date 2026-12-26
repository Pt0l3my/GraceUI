#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tools/tokens/build.py: the Grace theme's tokens, from tokens/grace.toml to both views (GraceUI DESIGN §3.15, D108,
D157; invariants 13 and 14).

    python3 -I tools/tokens/build.py            write web/src/tokens.css and src/grace-tokens/include/grace/tokens.h,
                                                and the line icons: web/src/icons.ts and .../grace/icons.h (D277)
    python3 -I tools/tokens/build.py --check    fail if either is not what the tokens build, or a check fails
    python3 -I tools/tokens/build.py --table    print §3.3's contrast table, as the tokens give it

Before anything is written, the tokens pass four checks, each failure printed with what failed:
  1. Contrast (§3.3, U7): every text token on every ground at `text_min` (4.5:1) or better, every edge token at
     `edge_min` (3:1), and each named pair at `text_min`, in every variant; text tokens are opaque; a token listed as
     never text is not listed as text.
  2. Type (§3.4, §3.5, D23): display faces at 20 px or more, serif text at the prose minimum, capitals at the eyebrow
     minimum, every other size at the UI minimum; every line at least its size.
  3. Motion (§3.10, invariant 14): each duration a fade, a transition, a hold or instant, 0 to 2,000 ms, instant
     exactly 0, nothing that repeats.
  4. The stylesheets (invariant 14): no CSS or script under web/src asks for a looping animation (`infinite` in an
     animation, `iterations: Infinity`). The web app's own CSS (D166) writes no colour, type size or duration as a
     literal, only the tokens' custom properties, redefines no font or type token, and has no url(), @import or
     @font-face (invariant 6); no component sets an inline style, which the page's CSP refuses.
  5. The icons (tokens/icons.toml, §3.8, D277): each a polyline of two points or more, a ring or an arc, every point
     and every ring within the square's margin (the stroke's width from its edge), and the names exactly the
     protocol's `icon` values (1.22's, then 1.29's for a graph's kinds, D363), in their order.
Exit status 0 when all pass (and, with --check, nothing has drifted).
"""
import argparse
import math
import pathlib
import re
import sys
import tomllib

ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
SOURCE = ROOT / "tokens" / "grace.toml"
CSS_OUT = ROOT / "web" / "src" / "tokens.css"
HEADER_OUT = ROOT / "src" / "grace-tokens" / "include" / "grace" / "tokens.h"
ICONS_SOURCE = ROOT / "tokens" / "icons.toml"
ICONS_HEADER_OUT = ROOT / "src" / "grace-tokens" / "include" / "grace" / "icons.h"
ICONS_TS_OUT = ROOT / "web" / "src" / "icons.ts"
PROTOCOL = ROOT / "src" / "grace-protocol" / "protocol.toml"
ARC_STEP_DEGREES = 15
WEB_SRC = ROOT / "web" / "src"

HEX = re.compile(r"^#[0-9A-Fa-f]{6}$")
KINDS = ("fade", "transition", "hold", "instant")
DUR_MAX_MS = 2000
DISPLAY_MIN_PX = 20
LOOPING = (
    re.compile(r"animation(?:-iteration-count)?\s*:[^;{}]*\binfinite\b", re.IGNORECASE),
    re.compile(r"\biterations\s*:\s*Infinity\b"),
)
# The web app's own stylesheets (D166): colours, type sizes and durations only through the tokens' custom properties.
DECLARATION = re.compile(r"(--?[A-Za-z][\w-]*|[a-z-]+)\s*:\s*([^;{}]*)(?=[;}])")
COLOUR_LITERAL = re.compile(r"#[0-9A-Fa-f]{3,8}\b|\b(?:rgba?|hsla?|hwb|lab|lch|oklab|oklch|color-mix|color)\(|"
                            r"\b(?:white|black|red|green|blue|grey|gray|yellow|orange|purple|silver)\b", re.IGNORECASE)
TYPE_PROPERTIES = ("font-size", "line-height", "letter-spacing", "font")
MOTION_PROPERTIES = ("transition", "transition-duration", "transition-delay", "animation", "animation-duration",
                     "animation-delay")
TIME_LITERAL = re.compile(r"(?<![\w-])\d*\.?\d+m?s\b")
INLINE_STYLE = re.compile(r"\sstyle=\{")


class TokenError(Exception):
    pass


# ---- Colours.

def parse_hex(text):
    return (int(text[1:3], 16), int(text[3:5], 16), int(text[5:7], 16))


def resolve_colours(raw, name):
    """Each colour token of a variant as (r, g, b, alpha): a hex is opaque; a mix is another token's colour, or a hex,
    at an alpha. Composited over a ground only where it is drawn, as both views do."""
    out = {}

    def one(token, seen):
        if token in out:
            return out[token]
        if token in seen:
            raise TokenError(f"{name}: colour {token} mixes itself")
        value = raw.get(token)
        if value is None:
            raise TokenError(f"{name}: no colour named {token}")
        if isinstance(value, str):
            if not HEX.match(value):
                raise TokenError(f"{name}: colour {token} is not #RRGGBB: {value}")
            result = (*parse_hex(value), 1.0)
        elif isinstance(value, dict) and set(value) == {"mix", "alpha"}:
            alpha = value["alpha"]
            if not isinstance(alpha, (int, float)) or not 0 < alpha < 1:
                raise TokenError(f"{name}: colour {token}'s alpha is not between 0 and 1")
            base = value["mix"]
            if isinstance(base, str) and HEX.match(base):
                rgb = parse_hex(base)
            else:
                r, g, b, a = one(base, seen | {token})
                if a != 1.0:
                    raise TokenError(f"{name}: colour {token} mixes {base}, which is not opaque")
                rgb = (r, g, b)
            result = (*rgb, float(alpha))
        else:
            raise TokenError(f"{name}: colour {token} is neither #RRGGBB nor a mix of a token at an alpha")
        out[token] = result
        return result

    for token in raw:
        one(token, frozenset())
    return out


def alpha_byte(alpha):
    return int(math.floor(alpha * 255 + 0.5))


def over(top, ground):
    """`top` (r, g, b, alpha) composited over an opaque ground, as both views draw it, with the alpha as a byte."""
    a = alpha_byte(top[3]) / 255
    return tuple(int(math.floor(t * a + g * (1 - a) + 0.5)) for t, g in zip(top[:3], ground[:3]))


def luminance(rgb):
    def channel(c):
        c /= 255
        return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4
    r, g, b = (channel(c) for c in rgb)
    return 0.2126 * r + 0.7152 * g + 0.0722 * b


def contrast(a, b):
    la, lb = luminance(a), luminance(b)
    hi, lo = max(la, lb), min(la, lb)
    return (hi + 0.05) / (lo + 0.05)


# ---- Loading.

def load(text=None):
    data = tomllib.loads(text if text is not None else SOURCE.read_text(encoding="utf-8"))
    if data.get("schema") != 1:
        raise TokenError("tokens: schema is not 1")
    raw_variants = data.get("variant", {})
    if "grace" not in raw_variants:
        raise TokenError("tokens: no variant named grace, the default")
    variants = {}
    for key, variant in raw_variants.items():
        colours = dict(variant.get("colour", {}))
        sizes = dict(variant.get("size", {}))
        base = variant.get("base")
        if base is not None:
            if base not in raw_variants or raw_variants[base].get("base") is not None:
                raise TokenError(f"variant {key}: its base {base} is not a variant without a base of its own")
            extra = set(colours) - set(raw_variants[base].get("colour", {}))
            extra |= set(sizes) - set(raw_variants[base].get("size", {}))
            if extra:
                raise TokenError(f"variant {key}: {', '.join(sorted(extra))} not in its base {base}")
            colours = {**raw_variants[base].get("colour", {}), **colours}
            sizes = {**raw_variants[base].get("size", {}), **sizes}
        variants[key] = {"name": variant.get("name", key), "colour": resolve_colours(colours, f"variant {key}"),
                         "size": sizes}
    return data, variants


# ---- The checks.

def check_contrast(data, variants):
    rules = data["contrast"]
    failures = []
    overlap = set(rules["text"]) & set(rules["never_text"])
    if overlap:
        failures.append(f"contrast: {', '.join(sorted(overlap))} listed both as text and as never text")
    for key, variant in variants.items():
        colours = variant["colour"]
        for token in [*rules["text"], *rules["grounds"], *rules["edges"]]:
            if token not in colours:
                failures.append(f"{key}: no colour named {token}")
            elif colours[token][3] != 1.0:
                failures.append(f"{key}: {token} is not opaque, so its contrast depends on what is under it")
        if failures:
            continue
        for token in rules["text"]:
            for ground in rules["grounds"]:
                ratio = contrast(colours[token][:3], colours[ground][:3])
                if ratio < rules["text_min"]:
                    failures.append(f"{key}: {token} on {ground} is {ratio:.2f}:1, below {rules['text_min']}:1")
        for token in rules["edges"]:
            for ground in rules["grounds"]:
                ratio = contrast(colours[token][:3], colours[ground][:3])
                if ratio < rules["edge_min"]:
                    failures.append(f"{key}: {token} on {ground} is {ratio:.2f}:1, below {rules['edge_min']}:1")
        for text, ground in rules["pairs"]:
            ratio = contrast(colours[text][:3], colours[ground][:3])
            if ratio < rules["text_min"]:
                failures.append(f"{key}: {text} on {ground} is {ratio:.2f}:1, below {rules['text_min']}:1")
    return failures


def check_type(data):
    failures = []
    fonts = data["font"]
    minimum = data["type_min"]
    for token, entry in data["type"].items():
        font = entry.get("font")
        if font not in fonts:
            failures.append(f"type {token}: no font role {font}")
            continue
        size, line = entry["size"], entry["line"]
        upper = entry.get("case", "none") == "upper"
        if entry.get("case", "none") not in ("none", "upper"):
            failures.append(f"type {token}: case is neither none nor upper")
        if entry.get("style", "normal") not in ("normal", "italic"):
            failures.append(f"type {token}: style is neither normal nor italic")
        elif entry.get("style") == "italic" and font != "serif":
            failures.append(f"type {token}: only the serif has an italic (EB Garamond Italic, D241)")
        if font == "display":
            floor, why = DISPLAY_MIN_PX, "display faces at 20 px or more"
        elif font == "serif":
            floor, why = minimum["prose"], "serif text at the prose minimum"
        elif upper:
            floor, why = minimum["eyebrow"], "capitals at the eyebrow minimum"
        else:
            floor, why = minimum["ui"], "UI text at its minimum"
        if size < floor:
            failures.append(f"type {token}: {size} px is below {floor} px ({why})")
        if line < size:
            failures.append(f"type {token}: its line, {line} px, is shorter than its size, {size} px")
    return failures


def check_motion(data):
    failures = []
    durations = data["dur"]
    for token, entry in durations.items():
        if token == "reduced_fade_max":
            continue
        if not isinstance(entry, dict) or set(entry) - {"ms", "kind"}:
            failures.append(f"dur {token}: only ms and kind are taken (nothing repeats)")
            continue
        ms, kind = entry.get("ms"), entry.get("kind")
        if kind not in KINDS:
            failures.append(f"dur {token}: kind {kind} is not one of {', '.join(KINDS)}")
        if not isinstance(ms, int) or not 0 <= ms <= DUR_MAX_MS:
            failures.append(f"dur {token}: {ms} is not a whole number of ms from 0 to {DUR_MAX_MS}")
        elif kind == "instant" and ms != 0:
            failures.append(f"dur {token}: instant, but {ms} ms")
    return failures


def _declarations(text):
    """A stylesheet's declarations, comments removed: (line, property, value)."""
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    for match in DECLARATION.finditer(text):
        yield text.count("\n", 0, match.start()) + 1, match.group(1).lower(), match.group(2)


def check_stylesheets():
    failures = []
    if not WEB_SRC.is_dir():
        return failures
    for path in sorted(WEB_SRC.rglob("*")):
        if path.suffix not in (".css", ".ts", ".tsx", ".js") or not path.is_file():
            continue
        rel = path.relative_to(ROOT).as_posix()
        text = path.read_text(encoding="utf-8")
        for number, line in enumerate(text.splitlines(), 1):
            if any(pattern.search(line) for pattern in LOOPING):
                failures.append(f"{rel}:{number}: a looping animation (invariant 14)")
            if path.suffix == ".tsx" and INLINE_STYLE.search(line):
                failures.append(f"{rel}:{number}: an inline style, which the page's CSP refuses (D166)")
        if path.suffix != ".css" or path == CSS_OUT:
            continue
        # The web app's own stylesheets: every colour, type size and duration from tokens.css (D157, D166).
        for number, prop, value in _declarations(text):
            if prop.startswith("--font-") or prop.startswith("--type-"):
                failures.append(f"{rel}:{number}: {prop} redefines a token")
            if COLOUR_LITERAL.search(value):
                failures.append(f"{rel}:{number}: a colour written as a literal; use a colour token")
            if prop in TYPE_PROPERTIES and not re.fullmatch(r"\s*(var\(--type-[a-z0-9-]+\)|inherit|0)\s*", value):
                failures.append(f"{rel}:{number}: {prop} not from a type token")
            if prop in MOTION_PROPERTIES and TIME_LITERAL.search(re.sub(r"var\([^)]*\)", "", value)):
                failures.append(f"{rel}:{number}: a duration written as a literal; use a dur token")
            if "url(" in value.lower() or prop == "@import":
                failures.append(f"{rel}:{number}: a url() in a stylesheet (invariant 6)")
        if re.search(r"@import|@font-face", text):
            failures.append(f"{rel}: @import or @font-face in a stylesheet (invariant 6; fonts come with the folder)")
    return failures


def reduced(entry, fade_max):
    return min(entry["ms"], fade_max) if entry["kind"] == "fade" else 0


# ---- The outputs.

def css_name(token):
    return token.replace(".", "-")


def css_colour(value):
    r, g, b, a = value
    if a == 1.0:
        return f"#{r:02X}{g:02X}{b:02X}"
    return f"rgb({r} {g} {b} / {round(a * 100, 2):g}%)"


def number(value):
    return f"{value:g}"


def build_css(data, variants):
    lines = ["/* Generated by tools/tokens/build.py from tokens/grace.toml: do not edit (GraceUI D108, D157). */", ""]
    fonts = data["font"]
    common = []
    for role, family in fonts.items():
        common.append(f'  --font-{role}: "{family}";')
    for token, entry in data["type"].items():
        name = css_name(token)
        common.append(f"  --type-{name}-family: var(--font-{entry['font']});")
        em = data["font_em"][entry["font"]]
        common.append(f"  --type-{name}-size: {number(round(entry['size'] * em, 2))}px;")
        common.append(f"  --type-{name}-line: {number(entry['line'])}px;")
        common.append(f"  --type-{name}-weight: {entry['weight']};")
        common.append(f"  --type-{name}-tracking: {number(round(entry.get('tracking', 0) / em, 3))}em;")
        common.append(f"  --type-{name}-case: {'uppercase' if entry.get('case') == 'upper' else 'none'};")
        common.append(f"  --type-{name}-style: {entry.get('style', 'normal')};")
    for step in data["space"]["steps"]:
        common.append(f"  --space-{step}: {step}px;")
    for token, value in data["size"].items():
        common.append(f"  --size-{css_name(token)}: {number(value)}px;")
    for token, value in data["radius"].items():
        common.append(f"  --radius-{css_name(token)}: {number(value)}px;")
    durations = {k: v for k, v in data["dur"].items() if k != "reduced_fade_max"}
    for token, entry in durations.items():
        common.append(f"  --dur-{css_name(token)}: {entry['ms']}ms;")
    fade_max = data["dur"]["reduced_fade_max"]
    for key, variant in variants.items():
        selector = f':root, [data-theme="{key}"]' if key == "grace" else f'[data-theme="{key}"]'
        lines.append(f"/* {variant['name']} */")
        lines.append(selector + " {")
        if key == "grace":
            lines.extend(common)
        for token, value in variant["colour"].items():
            lines.append(f"  --{css_name(token)}: {css_colour(value)};")
        for token, value in variant["size"].items():
            lines.append(f"  --size-{css_name(token)}: {number(value)}px;")
        lines.append("}")
        lines.append("")
    lines.append("/* On a phone, held in the hand and read at arm's length, a size is the em, larger (D482). */")
    lines.append("@media (max-width: 600px) {")
    lines.append("  :root {")
    for token, entry in data["type"].items():
        lines.append(f"    --type-{css_name(token)}-size: {number(entry['size'])}px;")
        if entry.get("tracking", 0):
            lines.append(f"    --type-{css_name(token)}-tracking: {number(entry['tracking'])}em;")
    lines.append("  }")
    lines.append("}")
    reduced_lines = [f"  --dur-{css_name(t)}: {reduced(e, fade_max)}ms;" for t, e in durations.items()]
    lines.append("/* Reduced motion (§3.10): every duration 0, but a fade, which is at most "
                 f"{fade_max} ms. */")
    lines.append("@media (prefers-reduced-motion: reduce) {")
    lines.append("  :root, [data-theme] {")
    lines.extend("  " + line for line in reduced_lines)
    lines.append("  }")
    lines.append("}")
    lines.append("[data-reduce-motion] {")
    lines.extend(reduced_lines)
    lines.append("}")
    return "\n".join(lines) + "\n"


def cpp_name(token):
    return token.replace(".", "_")


def cpp_float(value):
    text = f"{float(value):g}"
    return text + ("f" if "." in text or "e" in text else ".0f")


def build_header(data, variants):
    colours = list(variants["grace"]["colour"])
    sizes = list(variants["grace"]["size"])
    out = [
        "// SPDX-License-Identifier: MIT",
        "// Generated by tools/tokens/build.py from tokens/grace.toml: do not edit (GraceUI D108, D157). The Grace theme's",
        "// tokens for the in-game view, the same values the browser's tokens.css holds (invariant 13).",
        "#pragma once",
        "",
        "#include <cstdint>",
        "",
        "namespace grace::tokens {",
        "",
        "// A colour, its alpha as a byte: 255 for an opaque token, less for a mix drawn over whatever ground is under it.",
        "struct Rgba {",
        "  std::uint8_t r = 0;",
        "  std::uint8_t g = 0;",
        "  std::uint8_t b = 0;",
        "  std::uint8_t a = 255;",
        "  constexpr std::uint32_t rgb() const noexcept {",
        "    return (std::uint32_t{r} << 16) | (std::uint32_t{g} << 8) | std::uint32_t{b};",
        "  }",
        "  constexpr bool operator==(const Rgba&) const noexcept = default;",
        "};",
        "",
        "// `top` composited over an opaque `ground`, rounded as tools/tokens/build.py rounds it.",
        "constexpr Rgba over(Rgba top, Rgba ground) noexcept {",
        "  const auto mix = [&](std::uint8_t t, std::uint8_t g) {",
        "    return static_cast<std::uint8_t>((t * top.a + g * (255 - top.a) + 127) / 255);",
        "  };",
        "  return Rgba{mix(top.r, ground.r), mix(top.g, ground.g), mix(top.b, ground.b), 255};",
        "}",
        "",
        "struct Palette {",
    ]
    out += [f"  Rgba {cpp_name(token)};" for token in colours]
    out += ["};", "", "struct Sizes {"]
    out += [f"  float {cpp_name(token)};" for token in sizes]
    out += ["};", "", "struct Variant {", "  const char* id;", "  const char* name;", "  Palette colour;",
            "  Sizes size;", "};", ""]
    for key, variant in variants.items():
        out.append(f"inline constexpr Variant k{key.capitalize()}{{")
        out.append(f'    "{key}",')
        out.append(f'    "{variant["name"]}",')
        out.append("    {")
        for token in colours:
            r, g, b, a = variant["colour"][token]
            out.append(f"        Rgba{{{r}, {g}, {b}, {alpha_byte(a)}}},  // {token}")
        out.append("    },")
        out.append("    {" + ", ".join(cpp_float(variant["size"][t]) for t in sizes) + "},")
        out.append("};")
    out += ["", "// Every colour token by its role, so a laid-out view names its colours and redraws in another variant as it is.",
            "enum class Colour : std::uint8_t {"]
    out += [f"  {cpp_name(token)}," for token in colours]
    out += ["};", f"inline constexpr int kColourCount = {len(colours)};", "",
            "constexpr Rgba colour(const Palette& palette, Colour role) noexcept {", "  switch (role) {"]
    out += [f"    case Colour::{cpp_name(token)}: return palette.{cpp_name(token)};" for token in colours]
    out += ["  }", "  return Rgba{};", "}", "", "inline constexpr const char* kColourName[] = {"]
    out += [f'    "{token}",' for token in colours]
    out += ["};"]
    out += ["", "enum class Font : std::uint8_t {"]
    out += [f"  {role}," for role in data["font"]]
    out += ["};", "", "inline constexpr const char* kFontFamily[] = {"]
    out += [f'    "{family}",' for family in data["font"].values()]
    out += ["};", "", "struct Type {", "  Font font;", "  float size;", "  float line;", "  int weight;",
            "  float tracking;  // in em", "  bool upper;", "  bool italic = false;  // the serif's italic alone",
            "};", "", "namespace type {"]
    for token, entry in data["type"].items():
        out.append(f"inline constexpr Type {cpp_name(token)}{{Font::{entry['font']}, {cpp_float(entry['size'])}, "
                   f"{cpp_float(entry['line'])}, {entry['weight']}, {cpp_float(entry.get('tracking', 0))}, "
                   f"{'true' if entry.get('case') == 'upper' else 'false'}, "
                   f"{'true' if entry.get('style') == 'italic' else 'false'}}};")
    out += ["}  // namespace type", "", "// Every type token by its role, in the order of kTypes.", "enum class TypeRole : std::uint8_t {"]
    out += [f"  {cpp_name(token)}," for token in data["type"]]
    out += ["};", f"inline constexpr int kTypeCount = {len(data['type'])};",
            "inline constexpr Type kTypes[] = {" + ", ".join(f"type::{cpp_name(t)}" for t in data["type"]) + "};",
            "inline constexpr const char* kTypeName[] = {" + ", ".join(f'"{t}"' for t in data["type"]) + "};"]
    out += ["", "inline constexpr float kSpace[] = {"
            + ", ".join(cpp_float(s) for s in data["space"]["steps"]) + "};", "", "namespace size {"]
    out += [f"inline constexpr float {cpp_name(t)} = {cpp_float(v)};" for t, v in data["size"].items()]
    out += ["}  // namespace size", "", "namespace radius {"]
    out += [f"inline constexpr float {cpp_name(t)} = {cpp_float(v)};" for t, v in data["radius"].items()]
    out += ["}  // namespace radius", "",
            "// A duration in ms, and what it becomes with reduced motion (§3.10). Nothing loops (invariant 14).",
            "struct Duration {", "  int ms;", "  int reduced_ms;", "};", "", "namespace dur {"]
    fade_max = data["dur"]["reduced_fade_max"]
    for token, entry in data["dur"].items():
        if token != "reduced_fade_max":
            out.append(f"inline constexpr Duration {cpp_name(token)}{{{entry['ms']}, {reduced(entry, fade_max)}}};")
    out += ["}  // namespace dur", "", "}  // namespace grace::tokens", ""]
    return "\n".join(out)


def load_icons(text=None, protocol_text=None):
    """The icons as segments and rings, in the protocol's order, and the failures of check 5."""
    raw = tomllib.loads(text if text is not None else ICONS_SOURCE.read_text(encoding="utf-8"))
    proto = tomllib.loads(protocol_text if protocol_text is not None else PROTOCOL.read_text(encoding="utf-8"))
    names = list(proto.get("enums", {}).get("icon", {}).get("values", []))
    stroke = float(raw["stroke"])
    size = float(raw["size"])
    low, high = stroke, size - stroke
    failures = []
    icons = []
    if list(raw.get("icon", {})) != names:
        failures.append(f"icons: {list(raw.get('icon', {}))} are not the protocol's icon values {names}, in order")

    def within(where, x, y):
        if not (low <= x <= high and low <= y <= high):
            failures.append(f"icon {where}: the point {x:g},{y:g} is outside {low:g} to {high:g}")

    for name, body in raw.get("icon", {}).items():
        segments, rings = [], []
        for line in body.get("lines", []):
            if len(line) < 4 or len(line) % 2 != 0:
                failures.append(f"icon {name}: a line needs two points or more, as x, y pairs")
                continue
            points = [(float(line[i]), float(line[i + 1])) for i in range(0, len(line), 2)]
            for x, y in points:
                within(name, x, y)
            segments += [(a[0], a[1], b[0], b[1]) for a, b in zip(points, points[1:])]
        for ring in body.get("rings", []):
            cx, cy, r = (float(v) for v in ring)
            if r <= 0 or cx - r < low or cx + r > high or cy - r < low or cy + r > high:
                failures.append(f"icon {name}: the ring at {cx:g},{cy:g} of {r:g} is not within the margin")
            rings.append((cx, cy, r))
        for arc in body.get("arcs", []):
            cx, cy, r, start, end = (float(v) for v in arc)
            if r <= 0 or end <= start or end - start > 360:
                failures.append(f"icon {name}: an arc runs from its start to a later end, at most 360 degrees")
                continue
            steps = max(1, math.ceil((end - start) / ARC_STEP_DEGREES))
            points = []
            for i in range(steps + 1):
                a = math.radians(start + (end - start) * i / steps)
                points.append((round(cx + r * math.cos(a), 3), round(cy + r * math.sin(a), 3)))
            for x, y in points:
                within(name, x, y)
            segments += [(a[0], a[1], b[0], b[1]) for a, b in zip(points, points[1:])]
        if not segments and not rings:
            failures.append(f"icon {name}: nothing to draw")
        icons.append((name, segments, rings))
    return {"stroke": stroke, "size": size, "icons": icons}, failures


def icon_number(value):
    text = f"{round(value, 3):.3f}".rstrip("0").rstrip(".")
    return "0" if text == "-0" else text


def icon_float(value):
    """A C++ float literal: always with a point, so that 18 is 18.0f."""
    text = icon_number(value)
    return (text if "." in text else text + ".0") + "f"


def build_icons_header(icons):
    out = [
        "// GENERATED by tools/tokens/build.py from tokens/icons.toml: do not edit.",
        "// The Grace theme's line icons for the rail's categories and a graph's kinds (DESIGN §3.8, D277, D363), as both",
        "// views draw them: segments with round ends and rings, on an 18-unit square, in the protocol's icon order.",
        "#pragma once",
        "",
        "#include <array>",
        "#include <cstdint>",
        "",
        "namespace grace::tokens::icons {",
        "",
        "struct Segment {",
        "  float x0, y0, x1, y1;",
        "};",
        "struct Ring {",
        "  float cx, cy, r;",
        "};",
        "struct Icon {",
        "  const char* name;",
        "  std::uint16_t segment_first, segment_count, ring_first, ring_count;",
        "};",
        "",
        f"inline constexpr float kStroke = {icon_float(icons['stroke'])};",
        f"inline constexpr float kSize = {icon_float(icons['size'])};",
        "",
    ]
    segments, rings, entries = [], [], []
    for name, seg, ring in icons["icons"]:
        entries.append((name, len(segments), len(seg), len(rings), len(ring)))
        segments += seg
        rings += ring
    out.append(f"inline constexpr std::array<Segment, {len(segments)}> kSegments{{{{")
    out += [f"    {{{', '.join(icon_float(v) for v in s)}}}," for s in segments]
    out.append("}};")
    out.append(f"inline constexpr std::array<Ring, {len(rings)}> kRings{{{{")
    out += [f"    {{{', '.join(icon_float(v) for v in r)}}}," for r in rings]
    out.append("}};")
    out.append(f"inline constexpr std::array<Icon, {len(entries)}> kIcons{{{{")
    out += [f'    {{"{n}", {a}, {b}, {c}, {d}}},' for n, a, b, c, d in entries]
    out.append("}};")
    out += ["", "}  // namespace grace::tokens::icons", ""]
    return "\n".join(out)


def build_icons_ts(icons):
    out = [
        "// GENERATED by tools/tokens/build.py from tokens/icons.toml: do not edit.",
        "// The Grace theme's line icons for the rail's categories (DESIGN §3.8, D277), as both views draw them: segments",
        "// [x0, y0, x1, y1] with round ends, and rings [cx, cy, r], on an 18-unit square.",
        "",
        f"export const ICON_STROKE = {icon_number(icons['stroke'])};",
        f"export const ICON_SIZE = {icon_number(icons['size'])};",
        "",
        "export const ICONS: Record<string, { segments: readonly (readonly number[])[]; rings: readonly (readonly number[])[] }> = {",
    ]
    for name, seg, ring in icons["icons"]:
        out.append(f"  {name}: {{")
        out.append("    segments: [" + ", ".join("[" + ", ".join(icon_number(v) for v in s) + "]" for s in seg) + "],")
        out.append("    rings: [" + ", ".join("[" + ", ".join(icon_number(v) for v in r) + "]" for r in ring) + "],")
        out.append("  },")
    out += ["};", ""]
    return "\n".join(out)


def table(data, variants):
    rules = data["contrast"]
    colours = variants["grace"]["colour"]
    short = {"ground.well": "well", "ground.0": "g0", "ground.1": "g1", "ground.2": "g2", "ground.3": "g3",
             "ground.4": "g4"}
    lines = ["| Text | " + " | ".join(short.get(g, g) for g in rules["grounds"]) + " |",
             "|---|" + "---|" * len(rules["grounds"])]
    for token in rules["text"]:
        ratios = [contrast(colours[token][:3], colours[g][:3]) for g in rules["grounds"]]
        lines.append(f"| `{token}` | " + " | ".join(f"{r:.1f}" for r in ratios) + " |")
    return "\n".join(lines)


def run(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="fail if an output is not what the tokens build")
    parser.add_argument("--table", action="store_true", help="print §3.3's contrast table")
    args = parser.parse_args(argv)
    try:
        data, variants = load()
    except (TokenError, KeyError, tomllib.TOMLDecodeError) as error:
        print(f"tokens: {error}", file=sys.stderr)
        return 1
    try:
        icons, icon_failures = load_icons()
    except (KeyError, ValueError, TypeError, tomllib.TOMLDecodeError) as error:
        print(f"tokens: tokens/icons.toml: {error}", file=sys.stderr)
        return 1
    failures = (check_contrast(data, variants) + check_type(data) + check_motion(data) + check_stylesheets() +
                icon_failures)
    if failures:
        for failure in failures:
            print(f"tokens: {failure}", file=sys.stderr)
        return 1
    if args.table:
        print(table(data, variants))
        return 0
    outputs = {CSS_OUT: build_css(data, variants), HEADER_OUT: build_header(data, variants),
               ICONS_HEADER_OUT: build_icons_header(icons), ICONS_TS_OUT: build_icons_ts(icons)}
    if args.check:
        stale = [path for path, text in outputs.items()
                 if not path.is_file() or path.read_text(encoding="utf-8") != text]
        for path in stale:
            print(f"tokens: {path.relative_to(ROOT).as_posix()} is not what tokens/ builds: run "
                  "python3 -I tools/tokens/build.py", file=sys.stderr)
        if not stale:
            print("tokens: ok")
        return 1 if stale else 0
    for path, text in outputs.items():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
    print("tokens: wrote " + ", ".join(path.relative_to(ROOT).as_posix() for path in outputs))
    return 0


if __name__ == "__main__":
    sys.exit(run(sys.argv[1:]))
