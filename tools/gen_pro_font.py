#!/usr/bin/env python3
"""
Generate compact 4-bit anti-aliased proportional bitmap fonts (Body 11px + Title 13px Bold)
from Windows Segoe UI TrueType fonts for Project Nexus Pro (PSP-3000 480x272).
Outputs:
  - src/ui/font_pro.h
  - tools/font_preview.png (for visual inspection)
"""

import os
from PIL import Image, ImageDraw, ImageFont

OUT_H = r"C:\Users\user\.gemini\antigravity\scratch\nexus_pro\src\ui\font_pro.h"
OUT_PNG = r"C:\Users\user\.gemini\antigravity\scratch\nexus_pro\tools\font_preview.png"

FONT_BODY_PATH = r"C:\Windows\Fonts\segoeui.ttf"
FONT_BOLD_PATH = r"C:\Windows\Fonts\segoeuib.ttf"

# Glyph set: ASCII 32..126 + degree (0x00B0) + bullet (0x2022) + Cyrillic U+0410..U+044F + Ё/ё
CODEPOINTS = list(range(32, 127)) + [0x00B0, 0x2022, 0x0401, 0x0451] + list(range(0x0410, 0x0450))


def render_font_set(ttf_path: str, px_size: int, line_h: int, baseline_y: int, name: str, gamma: float = 0.85, codepoints=None):
    ss = 4  # 4x supersampling for crisp subpixel-like AA
    font = ImageFont.truetype(ttf_path, px_size * ss)
    cps = codepoints if codepoints is not None else CODEPOINTS

    glyphs = []
    bitmap_bytes = bytearray()

    for cp in cps:
        ch = chr(cp)
        # Measure advance
        adv_ss = font.getlength(ch)
        adv = max(2, int(round(adv_ss / ss)))
        if ch == ' ':
            glyphs.append((cp, 0, 0, 0, 0, 0, adv))
            continue

        # Render onto oversampled canvas
        cw = max(adv_ss + px_size * ss, px_size * ss * 2)
        ch_h = line_h * ss + 16
        img = Image.new("L", (int(cw), int(ch_h)), 0)
        draw = ImageDraw.Draw(img)
        origin_x = 8
        origin_y = 8
        draw.text((origin_x, origin_y), ch, fill=255, font=font, anchor="ls")

        # Shift baseline to target baseline_y
        # Actually render at (origin_x, origin_y + baseline_y * ss) with anchor="ls"
        img = Image.new("L", (int(cw), line_h * ss), 0)
        draw = ImageDraw.Draw(img)
        draw.text((origin_x, baseline_y * ss), ch, fill=255, font=font, anchor="ls")

        # Downsample with LANCZOS
        small = img.resize((img.width // ss, line_h), Image.Resampling.LANCZOS)
        # Find tight bounding box
        bbox = small.getbbox()
        if not bbox:
            glyphs.append((cp, 0, 0, 0, 0, 0, adv))
            continue

        x0, y0, x1, y1 = bbox
        w = x1 - x0
        h = y1 - y0
        xoff = x0 - (origin_x // ss)
        yoff = y0

        offset = len(bitmap_bytes)
        # Pack 4-bit alpha (2 pixels per byte, high nibble first)
        row_bytes = (w + 1) // 2
        for ry in range(y0, y1):
            for rx in range(0, w, 2):
                p0 = small.getpixel((x0 + rx, ry)) / 255.0
                p0 = pow(p0, gamma) if p0 > 0 else 0.0
                v0 = min(15, int(round(p0 * 15.0)))
                if rx + 1 < w:
                    p1 = small.getpixel((x0 + rx + 1, ry)) / 255.0
                    p1 = pow(p1, gamma) if p1 > 0 else 0.0
                    v1 = min(15, int(round(p1 * 15.0)))
                else:
                    v1 = 0
                bitmap_bytes.append((v0 << 4) | v1)

        glyphs.append((cp, offset, w, h, xoff, yoff, adv))

    return {
        "name": name,
        "line_h": line_h,
        "glyphs": glyphs,
        "bitmap": bytes(bitmap_bytes),
    }


def write_header(fonts):
    os.makedirs(os.path.dirname(OUT_H), exist_ok=True)
    with open(OUT_H, "w", encoding="utf-8") as f:
        f.write("/* Auto-generated 4-bit Anti-Aliased Proportional UI Fonts (Segoe UI) */\n")
        f.write("#ifndef NEXUS_FONT_PRO_H\n#define NEXUS_FONT_PRO_H\n\n")
        f.write("#include <stdint.h>\n\n")
        f.write("typedef struct {\n")
        f.write("    uint16_t cp;\n")
        f.write("    uint16_t offset;\n")
        f.write("    uint8_t  w;\n")
        f.write("    uint8_t  h;\n")
        f.write("    int8_t   xoff;\n")
        f.write("    int8_t   yoff;\n")
        f.write("    uint8_t  xadv;\n")
        f.write("    uint8_t  pad;\n")
        f.write("} ProGlyph;\n\n")
        f.write("typedef struct {\n")
        f.write("    uint8_t         line_h;\n")
        f.write("    uint16_t        glyph_count;\n")
        f.write("    const ProGlyph *glyphs;\n")
        f.write("    const uint8_t  *bitmap;\n")
        f.write("} ProFont;\n\n")

        total_bytes = 0
        for ft in fonts:
            n = ft["name"]
            bm = ft["bitmap"]
            gl = ft["glyphs"]
            total_bytes += len(bm) + len(gl) * 10
            f.write(f"static const uint8_t s_{n}_bitmap[{len(bm)}] = {{\n")
            for i in range(0, len(bm), 16):
                chunk = ", ".join(f"0x{b:02X}" for b in bm[i:i+16])
                f.write(f"    {chunk},\n")
            f.write("};\n\n")

            f.write(f"static const ProGlyph s_{n}_glyphs[{len(gl)}] = {{\n")
            for cp, off, w, h, xo, yo, xa in gl:
                f.write(f"    {{ 0x{cp:04X}, {off}, {w}, {h}, {xo}, {yo}, {xa}, 0 }},\n")
            f.write("};\n\n")

            f.write(f"static const ProFont g_font_{n} = {{\n")
            f.write(f"    {ft['line_h']}, {len(gl)}, s_{n}_glyphs, s_{n}_bitmap\n")
            f.write("};\n\n")

        f.write("#endif /* NEXUS_FONT_PRO_H */\n")
    print(f"Generated {OUT_H}: total font data = {total_bytes:,} bytes ({total_bytes/1024:.1f} KiB)")


def render_preview(fonts):
    os.makedirs(os.path.dirname(OUT_PNG), exist_ok=True)
    img = Image.new("RGB", (480, 160), (14, 18, 28))
    samples = [
        (fonts[1], "NEXUS PRO v3.0  •  PSP-3000 09g", 16, 14, (0, 235, 255)),
        (fonts[0], "PERF   DISPLAY   AUDIO   INPUT   SYSTEM", 16, 38, (220, 232, 245)),
        (fonts[0], "Power Mode: SMART AUTO (510/255 MHz)  •  60 FPS  •  16.6 ms", 16, 60, (100, 255, 160)),
        (fonts[0], "Кириллица: Яркость 8/10 • Батарея 87% (4120 mV, 24°C)", 16, 82, (240, 244, 250)),
        (fonts[0], "Analog Anti-Drift: DEADZONE 15%  |  Turbo: X @ 20 Hz", 16, 104, (255, 215, 90)),
        (fonts[0], "[L/R] Tabs   [UP/DN] Select   [X] Apply   [START] Save Profile", 16, 128, (150, 165, 185)),
    ]
    for ft, text, sx, sy, col in samples:
        gmap = {g[0]: g for g in ft["glyphs"]}
        bm = ft["bitmap"]
        cx = sx
        for ch in text:
            g = gmap.get(ord(ch))
            if not g:
                cx += 5
                continue
            cp, off, w, h, xo, yo, xa = g
            row_b = (w + 1) // 2
            for ry in range(h):
                for rx in range(w):
                    b = bm[off + ry * row_b + (rx >> 1)]
                    a = (b >> 4) if (rx & 1) == 0 else (b & 0xF)
                    if a:
                        px, py = cx + xo + rx, sy + yo + ry
                        if 0 <= px < 480 and 0 <= py < 160:
                            br, bg, bb = img.getpixel((px, py))
                            nr = (col[0] * a + br * (15 - a) + 7) // 15
                            ng = (col[1] * a + bg * (15 - a) + 7) // 15
                            nb = (col[2] * a + bb * (15 - a) + 7) // 15
                            img.putpixel((px, py), (nr, ng, nb))
            cx += xa
    img.save(OUT_PNG)
    print(f"Saved preview to {OUT_PNG}")


if __name__ == "__main__":
    ascii_only = list(range(32, 127))
    f_body  = render_font_set(FONT_BODY_PATH, px_size=11, line_h=14, baseline_y=11, name="body",  gamma=0.82)
    f_title = render_font_set(FONT_BOLD_PATH, px_size=13, line_h=16, baseline_y=13, name="title", gamma=0.82, codepoints=ascii_only)
    f_micro = render_font_set(FONT_BOLD_PATH, px_size=9,  line_h=11, baseline_y=9,  name="micro", gamma=0.80)
    write_header([f_body, f_title, f_micro])
    render_preview([f_body, f_title])
