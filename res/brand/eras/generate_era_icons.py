#!/usr/bin/env python3
"""BurnMail era icon generator.

Re-interprets the BurnMail brand mark (open envelope + rising flame, see
res/brand/burnmail-logo.svg) in the native icon language of every UI era we
ship, emitting a static and an animated (SMIL) SVG for each:

    aero     Windows Vista / 7        glossy glass, specular highlights, floor shadow
    metro    Windows 8 / Phone        flat white glyph on a solid accent Live Tile
    fluent1  Windows 10 (2015)        flat two-tone facets + Reveal highlight
    fluent2  Windows 11               soft gradients, rounded, layered depth
    breeze   KDE Plasma Breeze        crisp flat shapes, Breeze palette
    adwaita  GNOME 40+ (HIG)          GNOME palette, soft rounded body with a base lip
    md2      Material Design 2        paper layers, cast shadows, finish light
    md3      Material You (M3)        themed two-tone glyph on a tonal circle
    md3e     Material 3 Expressive    scalloped cookie shape, shape-morph motion
    sonoma   macOS Sonoma / iOS 18    continuous-corner squircle, rich gradients, soft depth
    liquidglass  macOS Tahoe / iOS 26 Liquid Glass: translucent refracting layers, specular rims

Apple eras additionally emit `burnmail-<era>-ios.svg`: a full-bleed 1:1 master with
no mask or shadow (App Store / Xcode asset catalogs apply the squircle mask themselves).

Usage:  python generate_era_icons.py   (writes <era>/burnmail-<era>[-animated].svg)
"""

from __future__ import annotations

import math
from pathlib import Path

OUT = Path(__file__).resolve().parent

# --- Shared brand geometry (256 x 256 canvas) --------------------------------

F_OUT = [
    "M128 196 C 84 196 66 160 74 128 C 80 104 98 92 102 66 C 104 54 102 44 98 34 C 124 44 140 66 140 90 C 148 82 152 70 150 58 C 176 80 190 112 184 144 C 178 176 156 196 128 196 Z",
    "M128 196 C 86 196 68 162 76 130 C 82 106 100 94 106 70 C 108 58 110 46 112 30 C 132 46 142 68 140 92 C 150 84 156 72 156 60 C 178 84 190 114 184 146 C 178 176 156 196 128 196 Z",
    "M128 196 C 82 196 64 158 72 126 C 78 102 94 90 98 70 C 100 58 96 48 90 40 C 118 48 136 68 138 92 C 146 86 150 76 146 64 C 172 84 188 112 184 144 C 178 176 156 196 128 196 Z",
]
F_IN = [
    "M128 196 C 102 196 92 174 98 154 C 102 140 114 132 116 114 C 132 124 140 138 138 152 C 146 148 150 140 150 132 C 162 146 164 170 154 184 C 148 192 138 196 128 196 Z",
    "M128 196 C 104 196 94 174 100 154 C 104 140 116 130 120 110 C 136 122 142 138 140 152 C 148 146 152 138 152 128 C 164 144 166 170 156 184 C 150 192 138 196 128 196 Z",
    "M128 196 C 100 196 90 172 96 152 C 100 138 110 132 112 118 C 128 126 138 140 136 154 C 144 150 148 142 146 136 C 160 148 162 170 152 184 C 146 192 138 196 128 196 Z",
]
FLAP = "M46 112 L128 56 L210 112 Z"
POCKET = "M36 130 L128 182 L220 130 L220 202 Q220 224 198 224 L58 224 Q36 224 36 202 Z"


def pocket(r: float) -> str:
    """Front pocket outline with a custom bottom corner radius."""
    return (f"M36 130 L128 182 L220 130 L220 {224 - r:g} Q220 224 {220 - r:g} 224 "
            f"L{36 + r:g} 224 Q36 224 36 {224 - r:g} Z")


SPLINE = "0.45 0 0.55 1"


def flicker(variants: list[str], dur: str) -> str:
    values = ";".join(variants + [variants[0]])
    return (f'<animate attributeName="d" dur="{dur}" repeatCount="indefinite" calcMode="spline" '
            f'keyTimes="0;0.33;0.66;1" keySplines="{SPLINE};{SPLINE};{SPLINE}" values="{values}"/>')


def P(d: str, attrs: str = "", anim: str = "") -> str:
    return f'<path d="{d}" {attrs}>{anim}</path>' if anim else f'<path d="{d}" {attrs}/>'


def flames(outer: str, inner: str, anim: bool, dur_o: str = "1.8s", dur_i: str = "1.3s",
           core: str | None = None) -> str:
    parts = [
        P(F_OUT[0], outer, flicker(F_OUT, dur_o) if anim else ""),
        P(F_IN[0], inner, flicker(F_IN, dur_i) if anim else ""),
    ]
    if core:
        parts.append(P(F_IN[0], f'transform="translate(128 196) scale(0.46 0.5) translate(-128 -196)" {core}',
                       flicker(F_IN, dur_i) if anim else ""))
    return "\n".join(parts)


def embers(c1: str = "#FFC23D", c2: str = "#FFE58A") -> str:
    def ember(cx, cy, r, path, dur, begin, color):
        return (f'<circle cx="{cx}" cy="{cy}" r="{r}" fill="{color}" opacity="0">'
                f'<animateTransform attributeName="transform" type="translate" values="{path}" dur="{dur}" begin="{begin}" repeatCount="indefinite"/>'
                f'<animate attributeName="opacity" values="0;1;0" dur="{dur}" begin="{begin}" repeatCount="indefinite"/></circle>')
    return "\n".join([
        ember(112, 70, 3.2, "0 0; -8 -34; -4 -58", "2.2s", "0s", c1),
        ember(150, 64, 2.6, "0 0; 9 -30; 4 -54", "2.6s", "0.8s", c1),
        ember(132, 48, 2.2, "0 0; -5 -24; 3 -42", "1.9s", "1.4s", c2),
    ])


def _stops(stops) -> str:
    out = []
    for s in stops:
        o, c = s[0], s[1]
        a = f' stop-opacity="{s[2]}"' if len(s) > 2 else ""
        out.append(f'<stop offset="{o}" stop-color="{c}"{a}/>')
    return "".join(out)


def lin(gid, stops, x1=0, y1=0, x2=0, y2=1, extra="") -> str:
    return f'<linearGradient id="{gid}" x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}"{extra}>{_stops(stops)}</linearGradient>'


def rad(gid, stops, cx=0.5, cy=0.5, r=0.5, extra="") -> str:
    return f'<radialGradient id="{gid}" cx="{cx}" cy="{cy}" r="{r}"{extra}>{_stops(stops)}</radialGradient>'


def svg(title: str, defs: list[str], body: list[str]) -> str:
    d = "\n    ".join(x for x in defs if x)
    b = "\n  ".join(x for x in body if x)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256" width="256" height="256" '
            f'role="img" aria-label="{title}">\n  <title>{title}</title>\n  <defs>\n    {d}\n  </defs>\n  {b}\n</svg>\n')


def around(cx: float, cy: float, anim: str, content: str) -> str:
    """Wrap content so an animateTransform scale pivots around (cx, cy)."""
    return (f'<g transform="translate({cx} {cy})"><g>{anim}<g transform="translate({-cx} {-cy})">'
            f'{content}</g></g></g>')


# --- Windows Vista / 7 Aero ---------------------------------------------------

def aero(anim: bool) -> str:
    defs = [
        rad("floor", [(0, "#000", 0.42), (1, "#000", 0)]),
        lin("back", [(0, "#B8284D"), (0.55, "#7A1235"), (1, "#43081F")]),
        lin("flap", [(0, "#E0587A"), (1, "#8E1A3D")]),
        # Aero glass pocket: translucent aqua glass so the flame glows through it
        lin("pocket", [(0, "#FFFFFF", 0.82), (0.45, "#D6F1FF", 0.6), (1, "#6FB8E2", 0.78)]),
        lin("gloss", [(0, "#FFFFFF", 0.95), (1, "#FFFFFF", 0.1)]),
        lin("flameOuter", [(0, "#FF3D12"), (0.5, "#FF8A1F"), (1, "#FFD04A")], 0, 1, 0, 0),
        lin("flameInner", [(0, "#FFD54A"), (1, "#FFFBE6")], 0, 1, 0, 0),
        rad("caustic", [(0, "#E8FAFF", 0.85), (1, "#E8FAFF", 0)], cy=1, r=0.6),
        lin("sheen", [(0, "#FFFFFF", 0), (0.5, "#FFFFFF", 0.75), (1, "#FFFFFF", 0)], 0, 0, 1, 0) if anim else "",
        '<filter id="glow" x="-50%" y="-50%" width="200%" height="200%"><feGaussianBlur stdDeviation="10"/></filter>',
        f'<clipPath id="pocketClip"><path d="{POCKET}"/></clipPath>',
    ]
    glow_anim = '<animate attributeName="opacity" values="0.6;0.95;0.7;0.9;0.6" dur="2.4s" repeatCount="indefinite"/>' if anim else ""
    sheen = ('<g transform="skewX(-22)"><rect x="-20" y="96" width="44" height="150" fill="url(#sheen)">'
             '<animate attributeName="x" values="-20;350;350" keyTimes="0;0.35;1" dur="3.6s" calcMode="spline" '
             'keySplines="0.4 0 0.2 1;0 0 1 1" repeatCount="indefinite"/></rect></g>') if anim else ""
    body = [
        '<ellipse cx="128" cy="234" rx="106" ry="12" fill="url(#floor)"/>',
        P(F_OUT[0], 'fill="#FF8C2A" opacity="0.8" filter="url(#glow)"', glow_anim),
        P(FLAP, 'fill="url(#flap)" stroke="url(#flap)" stroke-width="12" stroke-linejoin="round"'),
        '<rect x="36" y="100" width="184" height="124" rx="20" fill="url(#back)"/>',
        '<path d="M42 109 L128 51 L214 109" fill="none" stroke="#FFFFFF" stroke-opacity="0.6" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round"/>',
        embers() if anim else "",
        flames('fill="url(#flameOuter)"', 'fill="url(#flameInner)"', anim),
        '<path d="M101 74 C 104 92 92 106 87 124" fill="none" stroke="#FFFFFF" stroke-opacity="0.5" stroke-width="5" stroke-linecap="round"/>',
        P(POCKET, 'fill="url(#pocket)"'),
        '<g clip-path="url(#pocketClip)">'
        '<path d="M36 130 L128 182 L220 130 L220 174 Q128 204 36 174 Z" fill="url(#gloss)" opacity="0.5"/>'
        '<ellipse cx="128" cy="228" rx="96" ry="26" fill="url(#caustic)"/>' + sheen + '</g>',
        '<path d="M38 131 L128 182 L218 131" fill="none" stroke="#FFFFFF" stroke-opacity="0.85" stroke-width="3" stroke-linecap="round" stroke-linejoin="round"/>',
        P(POCKET, 'fill="none" stroke="#1D5E86" stroke-opacity="0.55" stroke-width="1.5"'),
    ]
    return svg("BurnMail · Windows Aero", defs, body)


# --- Windows 8 / Windows Phone Metro -------------------------------------------

METRO = "#E51400"
SEGOE = "Segoe UI, Selawik, Open Sans, sans-serif"
SEGOE_LIGHT = "Segoe UI Light, Segoe UI, Selawik, sans-serif"


def metro_glyph(dy: float = 0) -> str:
    return (
        f'<g transform="translate(0 {dy:g})">'
        '<g fill="none" stroke="#FFFFFF" stroke-width="8" stroke-miterlimit="10">'
        '<path d="M70 118 L70 186 L186 186 L186 118 Z"/><path d="M70 118 L128 80 L186 118"/></g>'
        '<g transform="translate(128 150) scale(0.5) translate(-128 -196)">'
        f'<path d="{F_OUT[0]}" fill="#FFFFFF" stroke="{METRO}" stroke-width="20" paint-order="stroke"/>'
        f'<path d="{F_IN[0]}" fill="{METRO}"/></g>'
        f'<path d="M70 118 L128 158 L186 118 L186 186 L70 186 Z" fill="{METRO}" stroke="#FFFFFF" stroke-width="8"/>'
        '</g>'
    )


def metro(anim: bool) -> str:
    if not anim:
        return svg("BurnMail · Metro", [], [f'<rect width="256" height="256" fill="{METRO}"/>', metro_glyph()])
    label = f'<text x="16" y="238" font-family="{SEGOE}" font-size="20" fill="#FFFFFF">BurnMail</text>'
    back = (
        '<g transform="translate(0 256)">'
        f'<text x="18" y="148" font-family="{SEGOE_LIGHT}" font-weight="300" font-size="128" fill="#FFFFFF">3</text>'
        f'<text x="102" y="78" font-family="{SEGOE}" font-weight="600" font-size="19" fill="#FFFFFF">Lark Mail</text>'
        f'<text x="102" y="101" font-family="{SEGOE}" font-size="16" fill="#FFFFFF" fill-opacity="0.85">Re: Fire drill</text>'
        f'<text x="102" y="134" font-family="{SEGOE}" font-weight="600" font-size="19" fill="#FFFFFF">Outlook</text>'
        f'<text x="102" y="157" font-family="{SEGOE}" font-size="16" fill="#FFFFFF" fill-opacity="0.85">Welcome aboard</text>'
        + label + '</g>'
    )
    peek = ('<animateTransform attributeName="transform" type="translate" dur="7s" repeatCount="indefinite" calcMode="spline" '
            'keyTimes="0;0.3;0.4;0.7;0.8;1" keySplines="0 0 1 1;0.1 0.9 0.2 1;0 0 1 1;0.1 0.9 0.2 1;0 0 1 1" '
            'values="0 0;0 0;0 -256;0 -256;0 0;0 0"/>')
    body = [
        f'<rect width="256" height="256" fill="{METRO}"/>',
        '<g clip-path="url(#tile)"><g>' + peek + metro_glyph(-10) + label + back + '</g></g>',
    ]
    return svg("BurnMail · Metro Live Tile", ['<clipPath id="tile"><rect width="256" height="256"/></clipPath>'], body)


# --- Windows 10 Fluent (2015 flat facets + Reveal) -----------------------------

def fluent1(anim: bool) -> str:
    pk = pocket(6)
    cx = ('<animate attributeName="cx" values="10;246;10" dur="4.8s" calcMode="spline" '
          f'keySplines="{SPLINE};{SPLINE}" repeatCount="indefinite"/>')
    defs = [
        P(F_OUT[0], 'id="fo"', flicker(F_OUT, "1.8s") if anim else ""),
        P(F_IN[0], 'id="fi"', flicker(F_IN, "1.3s") if anim else ""),
        '<clipPath id="right"><rect x="128" y="0" width="128" height="256"/></clipPath>',
        f'<clipPath id="pocketClip"><path d="{pk}"/></clipPath>',
    ]
    if anim:
        defs += [
            rad("revealGlow", [(0, "#FFFFFF", 0.42), (1, "#FFFFFF", 0)]),
            rad("revealMask", [(0, "#FFFFFF", 1), (1, "#FFFFFF", 0)]),
            '<clipPath id="envClip"><rect x="36" y="100" width="184" height="124" rx="6"/><path d="M40 112 L128 52 L216 112 Z"/></clipPath>',
            f'<mask id="borderMask" maskUnits="userSpaceOnUse" x="0" y="0" width="256" height="256"><circle cy="150" r="80" fill="url(#revealMask)">{cx}</circle></mask>',
        ]
    body = [
        '<path d="M40 112 L128 52 L216 112 Z" fill="#C21A3E"/>',
        '<path d="M128 52 L216 112 L128 112 Z" fill="#000000" fill-opacity="0.14"/>',
        '<rect x="36" y="100" width="184" height="124" rx="6" fill="#94102E"/>',
        '<use href="#fo" fill="#FF7A1A"/>',
        '<use href="#fo" fill="#B32000" fill-opacity="0.22" clip-path="url(#right)"/>',
        '<use href="#fi" fill="#FFD23F"/>',
        '<use href="#fi" fill="#D97800" fill-opacity="0.25" clip-path="url(#right)"/>',
        '<g clip-path="url(#pocketClip)">'
        '<path d="M36 130 L128 182 L36 224 Z" fill="#F45A3C"/>'
        '<path d="M220 130 L128 182 L220 224 Z" fill="#D63A2E"/>'
        '<path d="M36 224 L128 182 L220 224 Z" fill="#E84833"/></g>',
    ]
    if anim:
        body += [
            f'<circle cy="150" r="92" fill="url(#revealGlow)" clip-path="url(#envClip)">{cx}</circle>',
            '<g mask="url(#borderMask)" fill="none" stroke="#FFFFFF" stroke-width="3" stroke-linejoin="round">'
            '<rect x="37.5" y="101.5" width="181" height="121" rx="5"/><path d="M40 112 L128 52 L216 112"/></g>',
        ]
    return svg("BurnMail · Windows 10 Fluent", defs, body)


# --- Windows 11 Fluent 2 -------------------------------------------------------

def fluent2(anim: bool) -> str:
    pk = pocket(28)
    defs = [
        lin("back", [(0, "#C8325C"), (1, "#7C1440")]),
        lin("flap", [(0, "#DE4C76"), (1, "#A3224D")]),
        lin("pocket", [(0, "#FF9A6A"), (0.5, "#F65A48"), (1, "#D9304F")], 0, 0, 1, 1),
        lin("lum", [(0, "#FFFFFF", 0.38), (1, "#FFFFFF", 0)]),
        lin("flameOuter", [(0, "#FF4A2A"), (0.5, "#FF8C2C"), (1, "#FFC85A")], 0, 1, 0, 0),
        lin("flameInner", [(0, "#FFDF73"), (1, "#FFF8DE")], 0, 1, 0, 0),
        '<filter id="shadow" x="-20%" y="-20%" width="140%" height="160%">'
        '<feDropShadow dx="0" dy="6" stdDeviation="7" flood-color="#5A0F2E" flood-opacity="0.32"/></filter>',
    ]
    floaty = ('<animateTransform attributeName="transform" type="translate" values="0 0;0 -5;0 0" dur="3.2s" '
              f'calcMode="spline" keySplines="{SPLINE};{SPLINE}" repeatCount="indefinite"/>') if anim else ""
    lum_anim = '<animate attributeName="opacity" values="0.7;1;0.7" dur="3.2s" repeatCount="indefinite"/>' if anim else ""
    body = [
        '<g filter="url(#shadow)">' + floaty,
        P(FLAP, 'fill="url(#flap)" stroke="url(#flap)" stroke-width="14" stroke-linejoin="round"'),
        '<rect x="36" y="100" width="184" height="124" rx="28" fill="url(#back)"/>',
        embers("#FFC85A", "#FFF1B8") if anim else "",
        flames('fill="url(#flameOuter)"', 'fill="url(#flameInner)"', anim, "2.2s", "1.6s"),
        P(pk, 'fill="url(#pocket)"'),
        P(pk, 'fill="url(#lum)"', lum_anim),
        '<path d="M40 132.5 L128 182 L216 132.5" fill="none" stroke="#FFFFFF" stroke-opacity="0.55" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round"/>',
        '</g>',
    ]
    return svg("BurnMail · Windows 11 Fluent", defs, body)


# --- KDE Plasma Breeze ---------------------------------------------------------

def breeze(anim: bool) -> str:
    pk = pocket(6)
    flap_open = "M40 112 L128 54 L216 112 Z"
    flap_closed = "M40 112 L128 166 L216 112 Z"
    flap_anim = ""
    if anim:
        flap_anim = ('<animate attributeName="d" dur="4.4s" repeatCount="indefinite" calcMode="spline" '
                     'keyTimes="0;0.14;0.27;0.73;0.86;1" keySplines="0 0 1 1;0.2 0 0 1;0 0 1 1;0.4 0 0.2 1;0 0 1 1" '
                     f'values="{flap_closed};{flap_closed};{flap_open};{flap_open};{flap_closed};{flap_closed}"/>')
    fl = flames('fill="#F67400"', 'fill="#FDBC4B"', anim, core='fill="#FCFCFC"')
    if anim:
        grow = ('<animateTransform attributeName="transform" type="scale" dur="4.4s" repeatCount="indefinite" calcMode="spline" '
                'keyTimes="0;0.26;0.38;0.66;0.73;1" keySplines="0 0 1 1;0.2 0 0 1;0 0 1 1;0.4 0 1 1;0 0 1 1" '
                'values="0.01;0.01;1;1;0.01;0.01"/>')
        fl = around(128, 196, grow, fl)
    body = [
        '<rect x="36" y="100" width="184" height="124" rx="6" fill="#31363B"/>',
        P(flap_closed if anim else flap_open, 'fill="#454C54" stroke="#454C54" stroke-width="4" stroke-linejoin="round"', flap_anim),
        fl,
        P(pk, 'fill="#DA4453"'),
        '<g clip-path="url(#pocketClip)"><rect x="36" y="204" width="184" height="20" fill="#000000" fill-opacity="0.12"/></g>',
        '<path d="M38 131 L128 182 L218 131" fill="none" stroke="#FFFFFF" stroke-opacity="0.35" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/>',
    ]
    return svg("BurnMail · KDE Breeze", [f'<clipPath id="pocketClip"><path d="{pk}"/></clipPath>'], body)


# --- GNOME Adwaita -------------------------------------------------------------

def adwaita(anim: bool) -> str:
    pk = pocket(24)
    fl = flames('fill="#FF7800"', 'fill="#F6D32D"', anim, "2.6s", "2.0s", core='fill="#F9F06B"')
    if anim:
        fl = ('<g><animateTransform attributeName="transform" type="rotate" values="-2.5 128 196;2.5 128 196;-2.5 128 196" '
              f'keyTimes="0;0.5;1" dur="3.4s" calcMode="spline" keySplines="{SPLINE};{SPLINE}" repeatCount="indefinite"/>'
              + fl + '</g>')
    body = [
        P(pk, 'transform="translate(0 10)" fill="#8F1A28"'),
        P(FLAP, 'fill="#C01C28" stroke="#C01C28" stroke-width="16" stroke-linejoin="round"'),
        '<rect x="36" y="100" width="184" height="124" rx="24" fill="#A51D2D"/>',
        embers("#F6D32D", "#F9F06B") if anim else "",
        fl,
        P(pk, 'fill="#E01B24"'),
        '<g clip-path="url(#pocketClip)"><path d="M36 130 L128 182 L220 130 L220 142 L128 194 L36 142 Z" fill="#ED333B"/></g>',
        '<path d="M38 131 L128 182 L218 131" fill="none" stroke="#F66151" stroke-width="3" stroke-linecap="round" stroke-linejoin="round"/>',
    ]
    return svg("BurnMail · GNOME Adwaita", [f'<clipPath id="pocketClip"><path d="{pk}"/></clipPath>'], body)


# --- Material Design 2 ---------------------------------------------------------

def md2(anim: bool) -> str:
    pk = pocket(8)
    flap = "M40 112 L128 54 L216 112 Z"
    kt = 'keyTimes="0;0.3;0.6;1" calcMode="spline" keySplines="0.4 0 0.2 1;0.4 0 0.2 1;0 0 1 1" dur="3.2s" repeatCount="indefinite"'
    shadow_anim = (f'<animate attributeName="dy" values="4;10;4;4" {kt}/>'
                   f'<animate attributeName="stdDeviation" values="4;9;4;4" {kt}/>'
                   f'<animate attributeName="flood-opacity" values="0.28;0.22;0.28;0.28" {kt}/>') if anim else ""
    lift = f'<animateTransform attributeName="transform" type="translate" values="0 0;0 -6;0 0;0 0" {kt}/>' if anim else ""
    fo = flicker(F_OUT, "1.8s") if anim else ""
    defs = [
        '<filter id="elev" x="-25%" y="-25%" width="150%" height="160%">'
        f'<feDropShadow dx="0" dy="4" stdDeviation="4" flood-color="#000" flood-opacity="0.28">{shadow_anim}</feDropShadow></filter>',
        '<filter id="soft" x="-30%" y="-30%" width="160%" height="160%"><feGaussianBlur stdDeviation="4"/></filter>',
        rad("finish", [(0, "#FFFFFF", 0.24), (1, "#FFFFFF", 0)], cx=24, cy=20, r=300, extra=' gradientUnits="userSpaceOnUse"'),
        lin("castV", [(0, "#000", 0.24), (1, "#000", 0)], 0, 1, 0, 0),
        f'<clipPath id="pocketClip"><path d="{pk}"/></clipPath>',
        f'<clipPath id="flameClip">{P(F_OUT[0], "", fo)}</clipPath>',
        f'<clipPath id="backClip"><rect x="36" y="100" width="184" height="124" rx="8"/><path d="{flap}"/></clipPath>',
        f'<clipPath id="silClip"><rect x="36" y="100" width="184" height="124" rx="8"/><path d="{flap}"/>{P(F_OUT[0], "", fo)}</clipPath>',
    ]
    body = [
        '<g filter="url(#elev)">' + lift,
        P(flap, 'fill="#EEEEEE" stroke="#EEEEEE" stroke-width="8" stroke-linejoin="round"'),
        '<rect x="36" y="100" width="184" height="124" rx="8" fill="#E0E0E0"/>',
        '<g clip-path="url(#backClip)">' + P(F_OUT[0], 'transform="translate(3 6)" fill="#000" fill-opacity="0.2" filter="url(#soft)"', fo) + '</g>',
        flames('fill="#FF5722"', 'fill="#FFC107"', anim),
        '<g clip-path="url(#flameClip)"><path d="M36 130 L128 182 L220 130 L220 112 L128 164 L36 112 Z" fill="url(#castV)"/></g>',
        '<g clip-path="url(#pocketClip)">'
        '<path d="M36 130 L128 182 L36 224 Z" fill="#FAFAFA"/>'
        '<path d="M220 130 L128 182 L220 224 Z" fill="#F0F0F0"/>'
        '<path d="M36 224 L128 182 L220 224 Z" fill="#FFFFFF"/>'
        '<path d="M36 224 L128 182 L220 224" fill="none" stroke="#000" stroke-opacity="0.06" stroke-width="1.5"/></g>',
        '<rect width="256" height="256" fill="url(#finish)" clip-path="url(#silClip)"/>',
        '</g>',
    ]
    return svg("BurnMail · Material Design 2", defs, body)


# --- Material You (M3 baseline, themed icon) -----------------------------------

M3_BG = "#FFDAD4"
M3_FG = "#7A1C14"


def md3(anim: bool) -> str:
    glyph = (
        '<g transform="translate(128 130) scale(0.66) translate(-128 -127)">'
        + P(FLAP, f'fill="{M3_FG}" stroke="{M3_FG}" stroke-width="14" stroke-linejoin="round"')
        + f'<rect x="36" y="100" width="184" height="124" rx="22" fill="{M3_FG}"/>'
        + P(F_OUT[0], f'fill="{M3_FG}" stroke="{M3_BG}" stroke-width="16" paint-order="stroke"', flicker(F_OUT, "1.8s") if anim else "")
        + P(F_IN[0], f'fill="{M3_BG}"', flicker(F_IN, "1.3s") if anim else "")
        + P(POCKET, f'fill="{M3_FG}" stroke="{M3_BG}" stroke-width="16" paint-order="stroke"')
        + '</g>'
    )
    if not anim:
        return svg("BurnMail · Material You", [], [f'<circle cx="128" cy="128" r="128" fill="{M3_BG}"/>', glyph])
    kt = 'dur="3s" repeatCount="indefinite" calcMode="spline"'
    pulse = (f'<animateTransform attributeName="transform" type="scale" {kt} keyTimes="0;0.02;0.12;0.42;1" '
             'keySplines="0 0 1 1;0.3 0 0.8 0.15;0.05 0.7 0.1 1;0 0 1 1" values="1;1;0.93;1;1"/>')
    ripple = (f'<circle cx="128" cy="128" r="0" fill="{M3_FG}" fill-opacity="0">'
              f'<animate attributeName="r" {kt} keyTimes="0;0.05;0.5;1" keySplines="0 0 1 1;0.05 0.7 0.1 1;0 0 1 1" values="0;0;128;128"/>'
              f'<animate attributeName="fill-opacity" {kt} keyTimes="0;0.05;0.5;1" keySplines="0 0 1 1;0.2 0 0 1;0 0 1 1" values="0;0.16;0;0"/></circle>')
    content = f'<circle cx="128" cy="128" r="128" fill="{M3_BG}"/>' + ripple + glyph
    return svg("BurnMail · Material You", [], [around(128, 128, pulse, content)])


# --- Material 3 Expressive -----------------------------------------------------

def scallop(lobes: int, depth: float, rot: float = 0, radius: float = 124, n: int = 192) -> str:
    """M3 Expressive MaterialShapes-like scalloped polygon (Cookie / Flower / Clover)."""
    base = radius / (1 + depth)
    pts = []
    for i in range(n):
        t = 2 * math.pi * i / n
        r = base * (1 + depth * (2 * abs(math.cos(lobes * t / 2)) - 1))
        a = t + math.radians(rot)
        pts.append(f"{128 + r * math.cos(a):.2f} {128 + r * math.sin(a):.2f}")
    return "M" + " L".join(pts) + " Z"


M3E_BG = "#EB4A2B"
SPARKLE = "M0 -14 C 2 -4 4 -2 14 0 C 4 2 2 4 0 14 C -2 4 -4 2 -14 0 C -4 -2 -2 -4 0 -14 Z"


def md3e(anim: bool) -> str:
    cookie = scallop(12, 0.085)
    glyph = (
        '<g transform="translate(128 133) scale(0.58) translate(-128 -127)">'
        + P(FLAP, 'fill="#7E1608" stroke="#7E1608" stroke-width="16" stroke-linejoin="round"')
        + '<rect x="36" y="100" width="184" height="124" rx="26" fill="#7E1608"/>'
        + flames('fill="#FFC24A"', 'fill="#FFF3C4"', anim)
        + P(POCKET, 'fill="#FFFFFF"')
        + '</g>'
    )
    if not anim:
        body = [
            P(cookie, f'fill="{M3E_BG}"'),
            glyph,
            f'<path d="{SPARKLE}" transform="translate(190 70)" fill="#FFFFFF" fill-opacity="0.95"/>',
        ]
        return svg("BurnMail · Material 3 Expressive", [], body)

    flower = scallop(8, 0.13, 22.5)
    clover = scallop(4, 0.16, 45)
    sp = "0.2 0 0 1"
    morph = ('<animate attributeName="d" dur="6s" repeatCount="indefinite" calcMode="spline" '
             'keyTimes="0;0.2;0.33;0.53;0.66;0.86;1" '
             f'keySplines="0 0 1 1;{sp};0 0 1 1;{sp};0 0 1 1;{sp}" '
             f'values="{cookie};{cookie};{flower};{flower};{clover};{clover};{cookie}"/>')
    os_ = "0.3 0 0.2 1"
    spin = ('<animateTransform attributeName="transform" type="rotate" dur="6s" repeatCount="indefinite" calcMode="spline" '
            'keyTimes="0;0.2;0.3;0.36;0.53;0.63;0.69;0.86;0.96;1" '
            f'keySplines="0 0 1 1;{os_};{os_};0 0 1 1;{os_};{os_};0 0 1 1;{os_};{os_}" '
            'values="0 128 128;0 128 128;68 128 128;60 128 128;60 128 128;128 128 128;120 128 128;120 128 128;188 128 128;180 128 128"/>')
    bounce = ('<animateTransform attributeName="transform" type="scale" dur="6s" repeatCount="indefinite" calcMode="spline" '
              'keyTimes="0;0.2;0.27;0.36;0.53;0.6;0.69;0.86;0.93;1" '
              f'keySplines="0 0 1 1;{os_};{os_};0 0 1 1;{os_};{os_};0 0 1 1;{os_};{os_}" '
              'values="1;1;0.9;1.05;1;0.9;1.05;1;0.92;1"/>')
    twinkle = ('<animateTransform attributeName="transform" type="scale" values="0.55;1.1;0.55" dur="2s" '
               f'calcMode="spline" keySplines="{SPLINE};{SPLINE}" repeatCount="indefinite"/>')
    body = [
        f'<g>{spin}{P(cookie, f"fill={chr(34)}{M3E_BG}{chr(34)}", morph)}</g>',
        around(128, 133, bounce, glyph),
        around(190, 70, twinkle, f'<path d="{SPARKLE}" transform="translate(190 70)" fill="#FFFFFF" fill-opacity="0.95"/>'),
    ]
    return svg("BurnMail · Material 3 Expressive", [], body)


# --- Apple: macOS Sonoma / iOS 18 ---------------------------------------------

def squircle(size: float = 206, cx: float = 128, cy: float = 128, n: float = 5.0, steps: int = 160) -> str:
    """Apple-style continuous-corner squircle (superellipse) path."""
    a = size / 2
    pts = []
    for i in range(steps):
        t = 2 * math.pi * i / steps
        c, s = math.cos(t), math.sin(t)
        x = a * math.copysign(abs(c) ** (2 / n), c)
        y = a * math.copysign(abs(s) ** (2 / n), s)
        pts.append(f"{cx + x:.2f} {cy + y:.2f}")
    return "M" + " L".join(pts) + " Z"


# macOS Big Sur+ grid: 824/1024 rounded-rect body centred on the canvas -> 206/256
MAC_BODY = squircle(206)
FULL_BLEED = "M0 0 H256 V256 H0 Z"


def apple_glyph(scale: float, cy: float) -> str:
    return f'translate(128 {cy:g}) scale({scale:g}) translate(-128 -130)'


def sonoma(anim: bool, ios: bool = False) -> str:
    body_path = FULL_BLEED if ios else MAC_BODY
    s = 0.86 if ios else 0.7
    defs = [
        lin("bg", [(0, "#FF8A4C"), (0.55, "#F0433C"), (1, "#B3134A")]),
        rad("bgLight", [(0, "#FFFFFF", 0.35), (1, "#FFFFFF", 0)], cx=0.3, cy=0.12, r=0.75),
        lin("back", [(0, "#7D1238"), (1, "#4E0A24")]),
        lin("pocket", [(0, "#FFFFFF"), (1, "#ECE6E9")]),
        lin("flameOuter", [(0, "#FF5A1F"), (0.55, "#FF9A2A"), (1, "#FFD45A")], 0, 1, 0, 0),
        lin("flameInner", [(0, "#FFE070"), (1, "#FFFCEB")], 0, 1, 0, 0),
        f'<clipPath id="body"><path d="{body_path}"/></clipPath>',
        '<filter id="drop" x="-20%" y="-20%" width="140%" height="150%">'
        '<feDropShadow dx="0" dy="6" stdDeviation="6" flood-color="#000" flood-opacity="0.28"/></filter>',
        '<filter id="glyphShadow" x="-20%" y="-20%" width="140%" height="150%">'
        '<feDropShadow dx="0" dy="5" stdDeviation="5" flood-color="#5A0A20" flood-opacity="0.35"/></filter>',
        '<filter id="glow" x="-50%" y="-50%" width="200%" height="200%"><feGaussianBlur stdDeviation="9"/></filter>',
    ]
    light_anim = ('<animate attributeName="cx" values="0.25;0.42;0.25" dur="6s" calcMode="spline" '
                  f'keySplines="{SPLINE};{SPLINE}" repeatCount="indefinite"/>') if anim else ""
    if anim:
        defs[1] = (f'<radialGradient id="bgLight" cx="0.3" cy="0.12" r="0.75">{light_anim}'
                   + _stops([(0, "#FFFFFF", 0.35), (1, "#FFFFFF", 0)]) + '</radialGradient>')
    glow_anim = '<animate attributeName="opacity" values="0.55;0.85;0.6;0.8;0.55" dur="2.4s" repeatCount="indefinite"/>' if anim else ""
    glyph = (
        f'<g transform="{apple_glyph(s, 134 if ios else 132)}" filter="url(#glyphShadow)">'
        + P(F_OUT[0], 'fill="#FFB347" filter="url(#glow)" opacity="0.7"', glow_anim)
        + P(FLAP, 'fill="url(#back)" stroke="url(#back)" stroke-width="12" stroke-linejoin="round"')
        + '<rect x="36" y="100" width="184" height="124" rx="22" fill="url(#back)"/>'
        + (embers("#FFD45A", "#FFF3C4") if anim else "")
        + flames('fill="url(#flameOuter)"', 'fill="url(#flameInner)"', anim)
        + P(POCKET, 'fill="url(#pocket)"')
        + '<path d="M40 132 L128 182 L216 132" fill="none" stroke="#FFFFFF" stroke-width="3" stroke-linecap="round" stroke-linejoin="round"/>'
        + '</g>'
    )
    inner = (f'<g clip-path="url(#body)"><rect width="256" height="256" fill="url(#bg)"/>'
             f'<rect width="256" height="256" fill="url(#bgLight)"/>{glyph}</g>')
    if ios:
        return svg("BurnMail · iOS 18 (full-bleed master)", defs, [inner])
    body = [
        f'<g filter="url(#drop)">{P(MAC_BODY, "fill=" + chr(34) + "#B3134A" + chr(34))}</g>',
        inner,
        P(MAC_BODY, 'fill="none" stroke="#FFFFFF" stroke-opacity="0.18" stroke-width="1.2"'),
    ]
    return svg("BurnMail · macOS Sonoma", defs, body)


# --- Apple: Liquid Glass (macOS Tahoe / iOS 26) ---------------------------------

def liquidglass(anim: bool, ios: bool = False) -> str:
    body_path = FULL_BLEED if ios else MAC_BODY
    s = 0.86 if ios else 0.7
    gt = apple_glyph(s, 134 if ios else 132)
    spin = ''
    if anim:
        spin = ('<animateTransform attributeName="gradientTransform" type="rotate" values="0 0.5 0.5;360 0.5 0.5" '
                'dur="8s" repeatCount="indefinite"/>')

    def rim(gid: str) -> str:
        # specular rim: bright where the virtual light hits, fading around the edge
        return (f'<linearGradient id="{gid}" x1="0" y1="0" x2="1" y2="1">{spin}'
                + _stops([(0, "#FFFFFF", 0.95), (0.28, "#FFFFFF", 0.2), (0.62, "#FFFFFF", 0.05), (1, "#FFFFFF", 0.6)])
                + '</linearGradient>')

    back_shape = (P(FLAP, 'stroke-width="12" stroke-linejoin="round"')
                  + '<rect x="36" y="100" width="184" height="124" rx="24"/>')
    pk = pocket(24)
    fo = flicker(F_OUT, "2s") if anim else ""
    fi = flicker(F_IN, "1.5s") if anim else ""
    defs = [
        lin("bg", [(0, "#FF7A59"), (0.5, "#E8325A"), (1, "#7A1A6E")], 0, 0, 0.6, 1),
        rad("bgBloom", [(0, "#FFC27A", 0.55), (1, "#FFC27A", 0)], cx=0.5, cy=0.42, r=0.5),
        lin("flameOuter", [(0, "#FF4A1C"), (0.55, "#FF9A2A"), (1, "#FFE07A")], 0, 1, 0, 0),
        lin("flameInner", [(0, "#FFE070"), (1, "#FFFFFF")], 0, 1, 0, 0),
        lin("frost", [(0, "#FFFFFF", 0.42), (1, "#FFFFFF", 0.16)]),
        lin("frostBack", [(0, "#FFFFFF", 0.34), (1, "#FFFFFF", 0.14)]),
        rim("rimPocket"), rim("rimBack"), rim("rimBody"),
        f'<clipPath id="body"><path d="{body_path}"/></clipPath>',
        f'<clipPath id="pocketClip"><path d="{pk}" transform="{gt}"/></clipPath>',
        f'<clipPath id="backClip" transform="{gt}">{back_shape}</clipPath>',
        '<filter id="refract" x="-10%" y="-10%" width="120%" height="120%"><feGaussianBlur stdDeviation="7"/></filter>',
        '<filter id="glow" x="-50%" y="-50%" width="200%" height="200%"><feGaussianBlur stdDeviation="12"/></filter>',
        '<filter id="drop" x="-20%" y="-20%" width="140%" height="150%">'
        '<feDropShadow dx="0" dy="8" stdDeviation="8" flood-color="#3A0626" flood-opacity="0.35"/></filter>',
        '<filter id="lift" x="-20%" y="-20%" width="140%" height="150%">'
        '<feDropShadow dx="0" dy="6" stdDeviation="6" flood-color="#2A0418" flood-opacity="0.3"/></filter>',
    ]
    # the scene that glass refracts: background + glowing flame
    scene = (
        '<rect width="256" height="256" fill="url(#bg)"/>'
        '<rect width="256" height="256" fill="url(#bgBloom)"/>'
        f'<g transform="{gt}">'
        + P(F_OUT[0], 'fill="#FF9A2A" filter="url(#glow)" opacity="0.85"', fo)
        + P(F_OUT[0], 'fill="url(#flameOuter)"', fo)
        + P(F_IN[0], 'fill="url(#flameInner)"', fi)
        + '</g>'
    )
    refracted = f'<g filter="url(#refract)" transform="translate(128 140) scale(1.06) translate(-128 -140)">{scene}</g>'
    glass_back = (
        f'<g clip-path="url(#backClip)">{refracted}'
        '<rect width="256" height="256" fill="url(#frostBack)"/></g>'
        f'<g transform="{gt}" fill="none" stroke="url(#rimBack)" stroke-width="3.2" stroke-linejoin="round">'
        '<path d="M46 112 L128 56 L210 112"/><rect x="36" y="100" width="184" height="124" rx="24"/></g>'
    )
    flame_front = (f'<g transform="{gt}">'
                   + P(F_OUT[0], 'fill="url(#flameOuter)"', fo)
                   + P(F_IN[0], 'fill="url(#flameInner)"', fi)
                   + '</g>')
    glass_pocket = (
        f'<g filter="url(#lift)"><g clip-path="url(#pocketClip)">{refracted}'
        '<rect width="256" height="256" fill="url(#frost)"/></g></g>'
        f'<g transform="{gt}">'
        + P(pk, 'fill="none" stroke="url(#rimPocket)" stroke-width="3"')
        + '<path d="M42 134 L128 182 L214 134" fill="none" stroke="#FFFFFF" stroke-opacity="0.75" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round"/>'
        + '</g>'
    )
    inner = (f'<g clip-path="url(#body)">{scene}{glass_back}{flame_front}{glass_pocket}</g>')
    if ios:
        return svg("BurnMail · iOS 26 Liquid Glass (full-bleed master)", defs, [inner])
    body = [
        f'<g filter="url(#drop)">{P(MAC_BODY, "fill=" + chr(34) + "#7A1A6E" + chr(34))}</g>',
        inner,
        P(MAC_BODY, 'fill="none" stroke="url(#rimBody)" stroke-width="2.2"'),
    ]
    return svg("BurnMail · Liquid Glass", defs, body)


APPLE_ERAS = {"sonoma", "liquidglass"}

ERAS = {
    "aero": aero,
    "metro": metro,
    "fluent1": fluent1,
    "fluent2": fluent2,
    "breeze": breeze,
    "adwaita": adwaita,
    "md2": md2,
    "md3": md3,
    "md3e": md3e,
    "sonoma": sonoma,
    "liquidglass": liquidglass,
}


def main() -> None:
    for era, fn in ERAS.items():
        d = OUT / era
        d.mkdir(parents=True, exist_ok=True)
        (d / f"burnmail-{era}.svg").write_text(fn(False), encoding="utf-8", newline="\n")
        (d / f"burnmail-{era}-animated.svg").write_text(fn(True), encoding="utf-8", newline="\n")
        if era in APPLE_ERAS:
            (d / f"burnmail-{era}-ios.svg").write_text(fn(False, ios=True), encoding="utf-8", newline="\n")
        print(f"wrote {era}")


if __name__ == "__main__":
    main()
