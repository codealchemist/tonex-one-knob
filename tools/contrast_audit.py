#!/usr/bin/env python3
"""Contrast audit of the knob UI and the phone app (stdlib only).

Reads the colours from the sources (src/ui/theme.h, the block colours in
src/tonex/params.cpp, the preset colour table in src/ui/ui.cpp, the CSS
variables in web/src/styles.css), applies the same colour rules the UIs use
(readable() / onColor()), and checks every foreground/background pairing
against WCAG 2 contrast:

  text up to 20 px       >= 7.0  (AAA)
  text 24 px and larger  >= 4.5
  non-text marks         >= 3.0  (dots, outlines, tracks)

    python3 -I tools/contrast_audit.py [--current]

--current checks the rules as they were before this audit (visible() lift
of dark colours, YIQ black/white text). Exit status 1 if anything fails.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def src(path):
    with open(os.path.join(ROOT, path)) as f:
        return f.read()


def lum(c):
    def ch(v):
        v /= 255
        return v / 12.92 if v <= 0.03928 else ((v + 0.055) / 1.055) ** 2.4
    return 0.2126 * ch(c >> 16) + 0.7152 * ch((c >> 8) & 255) + 0.0722 * ch(c & 255)


def ratio(a, b):
    la, lb = lum(a), lum(b)
    return (max(la, lb) + 0.05) / (min(la, lb) + 0.05)


def mix(c, t, k):  # k/256 of the way from c to t
    out = 0
    for s in (16, 8, 0):
        a, b = (c >> s) & 255, (t >> s) & 255
        out |= (a + (b - a) * k // 256) << s
    return out


# --- the rules, as in src/ui/theme.h and web/src/lib/color.ts ---------------------
def readable(fg, bg, target):
    """fg moved towards white (dark bg) or black (light bg) until it reaches target."""
    t = 0xFFFFFF if lum(bg) < 0.18 else 0x000000
    k = 0
    c = fg
    while ratio(c, bg) < target and k < 256:
        k += 8
        c = mix(fg, t, k)
    return c


def on_color(bg):
    return 0x000000 if ratio(0x000000, bg) >= ratio(0xFFFFFF, bg) else 0xFFFFFF


def fill_for_text(fill, target):
    """A fill that black or white text reaches target on, and that stands out
    3:1 from the black background: lightened if needed."""
    k, c = 0, fill
    while (ratio(on_color(c), c) < target or ratio(c, 0) < 3.0) and k < 256:
        k += 8
        c = mix(fill, 0xFFFFFF, k)
    return c


def main():
    raw = "--current" in sys.argv
    th = src("src/ui/theme.h")
    T = {m[0]: int(m[1], 16) for m in re.findall(r"constexpr uint32_t (k\w+) = 0x([0-9A-Fa-f]{6});", th)}
    slots = [int(x, 16) for x in re.search(r"kSlotColor\[3\] = \{([^}]*)\}", th).group(1).replace("0x", "").split(",")]
    blocks = {m[0]: int(m[1], 16) for m in re.findall(r'\{"([^"]+)", "\w+", 0x([0-9A-Fa-f]{6})', src("src/tonex/params.cpp"))}
    presets = sorted({int(m, 16) for m in re.findall(r"\{0x[0-9A-F]{6}, 0x([0-9A-F]{6})\}", src("src/ui/ui.cpp"))})
    css = {}
    for name, hx in re.findall(r"--([\w-]+): #([0-9a-fA-F]{6}|[0-9a-fA-F]{3})\b", src("web/src/styles.css")):
        css[name] = int(hx if len(hx) == 6 else "".join(ch * 2 for ch in hx), 16)

    def visible(c):  # the old lift: dark colours scaled up to a 230 peak
        r, g, b = c >> 16, (c >> 8) & 255, c & 255
        m = max(r, g, b)
        if m >= 200 or m == 0:
            return c if m else 0xC3CAD5
        k = 230 * 256 // m
        return (min(255, r * k // 256) << 16) | (min(255, g * k // 256) << 8) | min(255, b * k // 256)

    def yiq(bg):
        return 0x000000 if ((bg >> 16) * 299 + ((bg >> 8) & 255) * 587 + (bg & 255) * 114) // 1000 > 140 else 0xFFFFFF

    # ink(): measured against the lightest dark background (surface2) in use.
    read = (lambda fg, bg, t: visible(fg)) if raw else (lambda fg, bg, t: readable(fg, T["kSurface2"], t))
    onc = yiq if raw else on_color
    fillt = (lambda f, t: visible(f)) if raw else fill_for_text

    accents = [("slot " + "ABC"[i], c) for i, c in enumerate(slots)] + \
              [("block " + n, c) for n, c in blocks.items()] + \
              [("preset #%06X" % c, c) for c in presets] + \
              [("accent", T["kAccent"]), ("good", T["kGood"]), ("warn", T["kWarn"]), ("bad", T["kBad"])]

    checks = []  # (where, fg, bg, need)

    def text(where, fg, bg, px):
        checks.append((where, fg, bg, 7.0 if px < 24 else 4.5))

    def mark(where, fg, bg):
        checks.append((where, fg, bg, 3.0))

    # ---- knob ------------------------------------------------------------
    bg, s1, s2 = T["kBg"], T["kSurface"], T["kSurface2"]
    for b in (bg, s1, s2):
        text("knob text on %06X" % b, T["kText"], b, 16)
        text("knob muted on %06X" % b, T["kMuted"], b, 16)
    mark("knob dim mark on bg", T["kDim"], bg)
    mark("knob border on bg", T["kBorder"], bg)
    for name, c in accents:
        # coloured text on black/surface: section headers (16), status, letters (28)
        text("knob %s text on bg" % name, read(c, bg, 7.0), bg, 16)
        text("knob %s text on surface" % name, read(c, s1, 7.0), s1, 16)
        text("knob %s letter on surface" % name, read(c, s1, 4.5), s1, 28)
        mark("knob %s dot on bg" % name, read(c, bg, 3.0), bg)
        # filled: focus rows, chips, live tab (text 16-28 px on it)
        f = fillt(c, 7.0)
        text("knob %s fill + text" % name, onc(f), f, 16)
        mark("knob %s fill vs bg" % name, f, bg)
        # live slot tab: only 24-28 px text on it
        fl = fillt(c, 4.5)
        text("knob %s tab fill + large text" % name, onc(fl), fl, 28)
        mark("knob %s tab fill vs bg" % name, fl, bg)

    # ---- phone app -------------------------------------------------------
    pbg, ps1, ps2 = css["bg"], css["surface"], css["surface2"]
    for b in (pbg, ps1, ps2):
        text("app text on %06X" % b, css["text"], b, 16)
        text("app muted on %06X" % b, css["muted"], b, 15)
    text("app error text on bg", css["bad-ink"], pbg, 17)
    text("app bypass label on fill", 0x000000, css["bad-fill"], 15)
    text("app Revert label on fill", 0x000000, css["bad-fill"], 17)
    text("app primary button", 0x000000, css["accent"], 17)
    text("app warn banner", css["warn"], 0x2A1D05, 17)
    for b in (pbg, ps1, ps2):
        mark("app border on %06X" % b, css["border"], b)
        mark("app slider thumb on %06X" % b, 0xFFFFFF, b)
    # amp card: knob pointer on its cap, the value ring on the panel (the
    # knob's skirt, the tolex and the grille are decoration, like the track)
    mark("app knob pointer on cap", 0xFFFFFF, css["knob-cap"])
    mark("app chosen look outline on surface", css["accent"], ps1)
    for name, c in accents:
        mark("app %s knob ring on panel" % name, read(c, ps2, 3.0), ps2)
        text("app %s amp title on panel" % name, read(c, ps2, 4.5), ps2, 24)
        text("app %s look picker name on panel" % name, read(c, ps2, 7.0), ps2, 15)
    for name, c in accents:
        f = fillt(c, 7.0)
        text("app %s fill + text" % name, onc(f), f, 15)
        text("app %s outlined tag text" % name, read(c, ps1, 7.0), ps1, 13)
        mark("app %s slider fill on surface" % name, read(c, ps2, 3.0), ps1)
        mark("app %s toggle knob on fill" % name, onc(f), f)

    if not raw:
        # The unfilled part of a slider track is decorative: the value is the
        # filled part, the white thumb and the number. Reported, not enforced.
        print("note: unfilled slider track #%06X on #%06X is %.2f:1 (decorative)"
              % (css["track"], ps1, ratio(css["track"], ps1)))
    fails = [c for c in checks if ratio(c[1], c[2]) < c[3] - 1e-9]
    print("%d pairs checked%s, %d below target" % (len(checks), " (rules before the audit)" if raw else "", len(fails)))
    for where, fg, bg2, need in fails:
        print("  FAIL %-46s #%06X on #%06X  %5.2f < %.1f" % (where, fg, bg2, ratio(fg, bg2), need))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
