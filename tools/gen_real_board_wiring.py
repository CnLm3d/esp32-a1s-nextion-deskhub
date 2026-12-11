#!/usr/bin/env python3
"""
Generate pixel-accurate wiring overlay directly on the user's actual
Ai-Thinker ESP32-Audio-Kit V2.2 (A247) board photograph (800x694), including:
  - Exact 2x7 dual-row header pin positions (IO22, IO19 WLED, IO23 TX, GND, 3V3 x2)
  - Onboard +5V solder point option (SL diode left pad / VBUS right of POWER USB)
  - 3x zoomed close-up of the +5V solder pad + 2.2x zoomed close-up of the 2x7 header
  - DIP Switch setting for KEY2 + 1-bit SD_MMC (1:ON, 2:OFF, 3:ON, 4:OFF, 5:OFF)
"""

import os
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

W, H = 1680, 990

ROOT = Path(__file__).resolve().parent.parent
SRC_PHOTO = ROOT / "docs" / "media" / "source_a1s_v22_board.jpg"
OUT_REPO = ROOT / "docs" / "media" / "a1s_real_board_wiring.png"
OUT_BRAIN = Path(
    r"C:\Users\CASPER\.gemini\antigravity\brain\6f38939c-3c60-4e84-8bb1-fab8a0659dec\mockups\a1s_real_board_wiring.png"
)

# Theme
BG = (13, 17, 23)
PANEL = (22, 27, 34)
PANEL_ALT = (28, 34, 44)
BORDER = (52, 61, 74)
GOLD = (234, 179, 8)
TEXT = (240, 244, 250)
MUTED = (156, 170, 190)

C_RED = (239, 68, 68)       # +5V
C_BLUE = (59, 130, 246)     # Nextion TX -> IO23
C_YELLOW = (250, 204, 21)   # Nextion RX <- IO22
C_GND = (203, 213, 225)     # Common GND (silver-white on black PCB)
C_PURPLE = (192, 132, 252)  # WLED IO19
C_ORANGE = (249, 115, 22)   # DIP warning
C_GREEN = (34, 197, 94)


def load_font(size: int, bold: bool = False, mono: bool = False):
    if mono:
        candidates = [
            "C:/Windows/Fonts/consolab.ttf" if bold else "C:/Windows/Fonts/consola.ttf",
            "C:/Windows/Fonts/segoeuib.ttf" if bold else "C:/Windows/Fonts/segoeui.ttf",
        ]
    else:
        candidates = [
            "C:/Windows/Fonts/segoeuib.ttf" if bold else "C:/Windows/Fonts/segoeui.ttf",
            "C:/Windows/Fonts/arialbd.ttf" if bold else "C:/Windows/Fonts/arial.ttf",
        ]
    for path in candidates:
        if os.path.exists(path):
            return ImageFont.truetype(path, size=size)
    return ImageFont.load_default()


F_TITLE = load_font(26, bold=True)
F_SUB = load_font(14, bold=False)
F_H2 = load_font(17, bold=True)
F_H3 = load_font(14, bold=True)
F_BODY = load_font(13, bold=False)
F_SMALL = load_font(12, bold=False)
F_SMALL_B = load_font(12, bold=True)
F_XS_B = load_font(10, bold=True)
F_MONO = load_font(13, bold=True, mono=True)
F_MONO_SM = load_font(11, bold=True, mono=True)


def rrect(d, box, r=12, fill=PANEL, outline=BORDER, width=2):
    d.rounded_rectangle(box, radius=r, fill=fill, outline=outline, width=width)


def text_c(d, xy, s: str, font, fill=TEXT):
    bb = d.textbbox((0, 0), s, font=font)
    tw, th = bb[2] - bb[0], bb[3] - bb[1]
    d.text((xy[0] - tw / 2 - bb[0], xy[1] - th / 2 - bb[1]), s, font=font, fill=fill)


def pill(d, box, label: str, fill, text_col=TEXT, font=F_SMALL_B, outline=None):
    d.rounded_rectangle(
        box,
        radius=(box[3] - box[1]) // 2,
        fill=fill,
        outline=outline,
        width=2 if outline else 0,
    )
    text_c(d, ((box[0] + box[2]) / 2, (box[1] + box[3]) / 2), label, font, fill=text_col)


def draw_wire(d, pts, color, width=4, outline=(10, 12, 16), dashed=False):
    if not dashed:
        d.line(pts, fill=outline, width=width + 4, joint="curve")
        d.line(pts, fill=color, width=width, joint="curve")
        for x, y in pts[1:-1]:
            r = width // 2
            d.ellipse((x - r, y - r, x + r, y + r), fill=color)
    else:
        for i in range(len(pts) - 1):
            x0, y0 = pts[i]
            x1, y1 = pts[i + 1]
            dist = max(abs(x1 - x0), abs(y1 - y0))
            if dist == 0:
                continue
            dx, dy = (x1 - x0) / dist, (y1 - y0) / dist
            t = 0
            while t < dist:
                t2 = min(t + 9, dist)
                d.line(
                    [(x0 + dx * t, y0 + dy * t), (x0 + dx * t2, y0 + dy * t2)],
                    fill=color,
                    width=width,
                )
                t += 16


def draw_target_ring(d, cx, cy, r, color, inner_fill=None):
    d.ellipse((cx - r - 2, cy - r - 2, cx + r + 2, cy + r + 2), outline=(10, 12, 16), width=5)
    d.ellipse((cx - r, cy - r, cx + r, cy + r), outline=color, width=3, fill=inner_fill)


def draw_x_mark(d, cx, cy, half=7, color=C_RED, width=3):
    d.line([(cx - half, cy - half), (cx + half, cy + half)], fill=(10, 12, 16), width=width + 2)
    d.line([(cx - half, cy + half), (cx + half, cy - half)], fill=(10, 12, 16), width=width + 2)
    d.line([(cx - half, cy - half), (cx + half, cy + half)], fill=color, width=width)
    d.line([(cx - half, cy + half), (cx + half, cy - half)], fill=color, width=width)


def build_diagram():
    photo = Image.open(SRC_PHOTO).convert("RGB")
    assert photo.size == (800, 694), f"Unexpected photo size: {photo.size}"

    canvas = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(canvas)

    # 1. TOP BANNER
    rrect(d, (28, 18, W - 28, 88), r=14, fill=PANEL, outline=BORDER, width=2)
    d.text((48, 26), "ESP32-Audio-Kit V2.2 (Gerçek Kart)  ->  Nextion NX4827K043 + 5V Lehim Noktası", font=F_TITLE, fill=TEXT)
    d.text(
        (48, 59),
        "Sağ üst 2x7 Header Alt Sıra (IO22, IO19 WLED, IO23, GND)  •  POWER USB yanı SL Diyotu (+5V Lehim)  •  DIP 1:ON, 3:ON",
        font=F_SUB,
        fill=MUTED,
    )
    pill(d, (W - 242, 34, W - 48, 70), "2x7 HEADER + 5V LEHİM", (153, 27, 27), text_col=TEXT, font=F_SMALL_B, outline=C_RED)

    # 2. CENTER: USER'S ACTUAL PHOTO (800x694) AT 1:1
    PX, PY = 436, 108
    rrect(d, (PX - 8, PY - 8, PX + 808, PY + 702), r=14, fill=(10, 12, 16), outline=GOLD, width=2)
    canvas.paste(photo, (PX, PY))

    # Helper to transform photo coords -> canvas coords
    def pc(x, y):
        return (PX + x, PY + y)

    # Exact calibrated pixel positions on 800x694 photo
    # Bottom row of 2x7 header (y=94 tips)
    p_io22 = pc(576, 94)   # Yellow <- Nextion RX
    p_io19 = pc(599, 94)   # Purple -> WLED DIN (330 ohm)
    p_io23 = pc(622, 94)   # Blue   -> Nextion TX
    p_gnd  = pc(690, 94)   # Silver -> Common GND

    # Top row of 2x7 header: 3V3 x2 (y=74 tips)
    p_3v3_a = pc(667, 74)
    p_3v3_b = pc(689, 74)

    # +5V Solder point: left pad of horizontal SL Schottky diode next to POWER Micro-USB Pin 1
    p_5v_pad = pc(110, 440)

    # Draw DIP Switch note box (x=282..406, y=338..422) — 1:ON (KEY2), 2:OFF, 3:ON (SD_CMD), 4-5:OFF
    dip_box = (PX + 278, PY + 336, PX + 408, PY + 422)
    d.rounded_rectangle(dip_box, radius=6, outline=C_ORANGE, width=3)
    pill(d, (PX + 210, PY + 426, PX + 478, PY + 450), "DIP: 1:ON  2:OFF  3:ON  4:OFF  5:OFF (SD+KEY2)", (154, 52, 18), text_col=TEXT, font=F_XS_B, outline=C_ORANGE)

    # Draw highlight on POWER Micro-USB (x=32..96, y=412..486)
    d.rounded_rectangle((PX + 32, PY + 412, PX + 96, PY + 486), radius=6, outline=C_RED, width=3)

    # Draw 3V3 DO NOT CONNECT marks on top-right pair of 2x7 header
    draw_x_mark(d, p_3v3_a[0], p_3v3_a[1], half=7, color=C_RED, width=3)
    draw_x_mark(d, p_3v3_b[0], p_3v3_b[1], half=7, color=C_RED, width=3)

    # Draw target rings on the active pins on center photo
    draw_target_ring(d, p_5v_pad[0], p_5v_pad[1], 10, C_RED)
    draw_target_ring(d, p_io22[0], p_io22[1], 9, C_YELLOW)
    draw_target_ring(d, p_io19[0], p_io19[1], 9, C_PURPLE)
    draw_target_ring(d, p_io23[0], p_io23[1], 9, C_BLUE)
    draw_target_ring(d, p_gnd[0], p_gnd[1], 9, C_GND)

    # =========================================================================
    # 3. LEFT COLUMN: NEXTION 4-PIN CONNECTOR + 3X ZOOM OF +5V SOLDER PAD
    # =========================================================================
    LX0, LX1 = 28, 404

    # Top-Left Card: Nextion 4-Pin JST Cable
    rrect(d, (LX0, 104, LX1, 412), r=14, fill=PANEL, outline=BORDER, width=2)
    d.text((LX0 + 18, 118), "1. Nextion NX4827K043 Kablosu", font=F_H2, fill=TEXT)
    d.text((LX0 + 18, 142), "4-Pin JST (Kırmızı, Mavi, Sarı, Siyah)", font=F_SMALL, fill=MUTED)

    wires = [
        ("+5V (VCC)", "Kırmızı", C_RED, "SL diyot SOL bacağı (VBUS +5V)", 178),
        ("TX", "Mavi", C_BLUE, "2x7 Alt Sıra -> IO23 (4. Pin)", 234),
        ("RX", "Sarı", C_YELLOW, "2x7 Alt Sıra <- IO22 (2. Pin)", 290),
        ("GND", "Siyah", C_GND, "2x7 Alt Sıra -> GND (7. Pin)", 346),
    ]
    for wpin, wcol_name, wcol, wtarget, wy in wires:
        rrect(d, (LX0 + 18, wy, LX1 - 18, wy + 46), r=8, fill=PANEL_ALT, outline=wcol, width=2)
        d.ellipse((LX0 + 30, wy + 13, LX0 + 50, wy + 33), fill=wcol, outline=(12, 15, 20), width=2)
        d.text((LX0 + 60, wy + 6), f"{wpin} ({wcol_name})", font=F_H3, fill=TEXT)
        d.text((LX0 + 60, wy + 25), wtarget, font=F_SMALL, fill=wcol if wcol != C_GND else MUTED)

    # Bottom-Left Card: 3X ZOOM OF +5V SOLDER PAD
    ZY0 = 432
    rrect(d, (LX0, ZY0, LX1, 804), r=14, fill=PANEL, outline=C_RED, width=2)
    d.text((LX0 + 18, ZY0 + 14), "2. +5V Lehim Noktası (3x Yakın Çekim)", font=F_H2, fill=C_RED)
    d.text((LX0 + 18, ZY0 + 38), "POWER Micro-USB sağındaki SL diyotu SOL bacağı", font=F_SMALL, fill=MUTED)

    # Crop region around POWER USB & SL diode from original photo: (30, 392, 168, 496) -> 138x104 -> 2.4x = 332x250
    crop_5v = photo.crop((30, 392, 168, 496)).resize((332, 250), Image.Resampling.LANCZOS)
    CX_5V, CY_5V = LX0 + 22, ZY0 + 62
    canvas.paste(crop_5v, (CX_5V, CY_5V))
    d.rectangle((CX_5V, CY_5V, CX_5V + 332, CY_5V + 250), outline=C_RED, width=2)

    # Map (110, 440) into crop coords:
    pad_zx = CX_5V + int((110 - 30) * (332 / 138))
    pad_zy = CY_5V + int((440 - 392) * (250 / 104))
    draw_target_ring(d, pad_zx, pad_zy, 14, C_RED)
    # Arrow pointing from top-right inside crop to the red pad
    d.line([(pad_zx + 62, pad_zy - 48), (pad_zx + 14, pad_zy - 12)], fill=(10, 12, 16), width=6)
    d.line([(pad_zx + 62, pad_zy - 48), (pad_zx + 14, pad_zy - 12)], fill=C_RED, width=3)
    pill(d, (pad_zx - 12, pad_zy - 76, pad_zx + 132, pad_zy - 50), "BURAYA LEHİMLE (+5V)", (153, 27, 27), text_col=TEXT, font=F_XS_B, outline=C_RED)

    # Label POWER USB inside 3x crop
    pill(d, (CX_5V + 8, CY_5V + 216, CX_5V + 146, CY_5V + 240), "POWER 5V/2A USB", (30, 41, 59), text_col=TEXT, font=F_XS_B, outline=C_RED)

    # Multimeter warning under 3x crop
    rrect(d, (LX0 + 18, ZY0 + 322, LX1 - 18, ZY0 + 362), r=8, fill=(55, 22, 26), outline=C_RED, width=1)
    text_c(
        d,
        ((LX0 + LX1) / 2, ZY0 + 342),
        "ÖNCE ÖLÇ: POWER USB takılıyken SL <-> GND = +5.0V!",
        F_SMALL_B,
        fill=(254, 226, 226),
    )

    # =========================================================================
    # 4. RIGHT COLUMN: 2.2X ZOOM OF 2X7 HEADER + ALTERNATIVES & NOTES
    # =========================================================================
    RX0, RX1 = 1266, 1652

    # Top-Right Card: 2x7 Header 2.2x Zoom
    rrect(d, (RX0, 104, RX1, 496), r=14, fill=PANEL, outline=GOLD, width=2)
    d.text((RX0 + 18, 118), "3. Sağ Üst 2x7 Header (Yakın Çekim)", font=F_H2, fill=GOLD)
    d.text((RX0 + 18, 142), "Alt sıra silkscreen soldan sağa okunur:", font=F_SMALL, fill=MUTED)

    # Crop (528, 56, 718, 144) -> 190x88 -> scale 1.84 -> 350x162
    crop_hdr = photo.crop((528, 56, 718, 144)).resize((350, 162), Image.Resampling.LANCZOS)
    CX_H, CY_H = RX0 + 18, 166
    canvas.paste(crop_hdr, (CX_H, CY_H))
    d.rectangle((CX_H, CY_H, CX_H + 350, CY_H + 162), outline=GOLD, width=2)

    def hc(px, py):
        return (CX_H + int((px - 528) * (350 / 190)), CY_H + int((py - 56) * (162 / 88)))

    # Mark 3V3 prohibited pins on top row inside zoom
    h_3v3a = hc(667, 74)
    h_3v3b = hc(689, 74)
    draw_x_mark(d, h_3v3a[0], h_3v3a[1], half=8, color=C_RED, width=3)
    draw_x_mark(d, h_3v3b[0], h_3v3b[1], half=8, color=C_RED, width=3)

    # Mark active bottom row pins inside zoom
    zoom_pins = [
        (576, 94, C_YELLOW, "IO22"),
        (599, 94, C_PURPLE, "IO19"),
        (622, 94, C_BLUE, "IO23"),
        (690, 94, C_GND, "GND"),
    ]
    for zpx, zpy, zcol, zname in zoom_pins:
        hx, hy = hc(zpx, zpy)
        draw_target_ring(d, hx, hy, 11, zcol)

    # Legend pills directly below zoom image
    rrect(d, (RX0 + 18, 338, RX1 - 18, 480), r=10, fill=PANEL_ALT, outline=BORDER, width=1)
    d.text((RX0 + 30, 348), "ALT SIRA (Kablolar buraya):", font=F_SMALL_B, fill=GOLD)
    rows_z = [
        ("2. Pin: IO22", "Sarı  -> Nextion RX", C_YELLOW, 370),
        ("3. Pin: IO19", "Mor   -> Harici WLED (330Ω)", C_PURPLE, 392),
        ("4. Pin: IO23", "Mavi  -> Nextion TX", C_BLUE, 414),
        ("7. Pin: GND",  "Siyah -> Nextion GND", C_GND, 436),
    ]
    for k_left, k_right, k_col, ky in rows_z:
        d.ellipse((RX0 + 30, ky + 3, RX0 + 40, ky + 13), fill=k_col)
        d.text((RX0 + 48, ky), k_left, font=F_MONO_SM, fill=TEXT)
        d.text((RX0 + 158, ky), k_right, font=F_SMALL_B, fill=k_col if k_col != C_GND else MUTED)
    d.text((RX0 + 30, 459), "ÜST SIRA sağdaki 2 pin 3V3'tür -> +5V TAKMA!", font=F_XS_B, fill=C_RED)

    # Middle-Right Card: Lehimsiz +5V Alternatifi
    rrect(d, (RX0, 514, RX1, 650), r=14, fill=PANEL, outline=C_GREEN, width=2)
    d.text((RX0 + 18, 528), "4. Lehim Yapmadan +5V Seçeneği", font=F_H2, fill=C_GREEN)
    d.text((RX0 + 18, 554), "• 5V/2A USB Y-kablo veya çift çıkışlı adaptör kullan:", font=F_BODY, fill=TEXT)
    d.text((RX0 + 28, 576), "1. Uç -> Audio Kit POWER Micro-USB", font=F_SMALL, fill=MUTED)
    d.text((RX0 + 28, 595), "2. Uç -> Nextion +5V (Kırmızı) & GND (Siyah)", font=F_SMALL, fill=MUTED)
    d.text((RX0 + 18, 618), "• GND yine de Header Pin 7 (GND) ile birleşmeli!", font=F_SMALL_B, fill=C_GND)

    # Bottom-Right Card: Kritik Kart Uyarıları
    rrect(d, (RX0, 668, RX1, 804), r=14, fill=PANEL, outline=C_ORANGE, width=2)
    d.text((RX0 + 18, 682), "5. Önemli Uyarılar (V2.2 A237 / A247)", font=F_H2, fill=C_ORANGE)
    d.text((RX0 + 18, 708), "• DIP 1:ON (KEY2), 2:OFF, 3:ON (SD_CMD), 4-5:OFF!", font=F_SMALL_B, fill=C_YELLOW)
    d.text((RX0 + 28, 726), "(Fotoğrafta 2 ON görünüyor — 2'yi aşağı/OFF indir)", font=F_SMALL, fill=TEXT)
    d.text((RX0 + 18, 748), "• 1-bit microSD (.mp3) destekli! USB flash'ta kartı çıkar.", font=F_SMALL, fill=MUTED)
    d.text((RX0 + 18, 768), "• KEY3 (IO19 WLED) ve KEY4 (IO23 TX) basılmamalı.", font=F_SMALL, fill=MUTED)

    # =========================================================================
    # 5. CLEAN LEADER WIRES CONNECTING REAL PHOTO PINS TO LEFT & RIGHT CARDS
    # =========================================================================
    # +5V (Red) from Nextion card -> route cleanly above POWER USB (y=PY+396) down to SL left pad (p_5v_pad)
    draw_wire(d, [(LX1 - 4, 201), (420, 201), (420, PY + 396), (p_5v_pad[0], PY + 396), (p_5v_pad[0], p_5v_pad[1] - 10)], C_RED, width=4)

    # Nextion TX (Blue) -> p_io23 (PX+622, PY+94) — route OVER top of board margin (y=114) cleanly!
    draw_wire(d, [(LX1 - 4, 257), (414, 257), (414, 114), (p_io23[0], 114), (p_io23[0], p_io23[1] - 10)], C_BLUE, width=4)

    # Nextion RX (Yellow) <- p_io22 (PX+576, PY+94)
    draw_wire(d, [(LX1 - 4, 313), (424, 313), (424, 128), (p_io22[0], 128), (p_io22[0], p_io22[1] - 10)], C_YELLOW, width=4)

    # Nextion GND (Silver) -> p_gnd (PX+690, PY+94)
    draw_wire(d, [(LX1 - 4, 369), (406, 369), (406, 98), (p_gnd[0], 98), (p_gnd[0], p_gnd[1] - 10)], C_GND, width=4)

    # Optional WLED (Purple dashed) from p_io19 up to Right Panel header legend
    draw_wire(d, [(p_io19[0], p_io19[1] - 10), (p_io19[0], 144), (RX0 + 4, 144)], C_PURPLE, width=3, dashed=True)

    # =========================================================================
    # 6. BOTTOM CHECKLIST BAR
    # =========================================================================
    rrect(d, (28, 822, W - 28, 968), r=14, fill=PANEL, outline=BORDER, width=2)
    cols = [
        (
            "Adım 1 — +5V Lehim & Güç Doğrulama",
            C_RED,
            [
                "1) POWER USB'ye 5V/2A adaptörü tak (3V3 pinine KESİNLİKLE +5V bağlama!).",
                "2) Multimetre ile SL diyotu SOL bacağı <-> GND arasını +5.0V (±0.2V) ölç.",
                "3) Kırmızı +5V kabloyu ince uçlu havyayla SL diyotunun SOL pedine lehimle.",
            ],
        ),
        (
            "Adım 2 — Header Dişi Jumper Bağlantısı",
            C_BLUE,
            [
                "• 2x7 Header ALT SIRADA soldan sayarak:",
                "  2. pin (IO22) = Sarı RX   |  3. pin (IO19) = Mor WLED (+330Ω)",
                "  4. pin (IO23) = Mavi TX   |  7. pin (GND)  = Siyah GND",
            ],
        ),
        (
            "Adım 3 — DIP Ayarı & Tuşlar (SD MP3 + KEY2)",
            C_GREEN,
            [
                "• DIP Switch: 1:ON (KEY2), 2:OFF, 3:ON (SD_CMD), 4:OFF, 5:OFF.",
                "• KEY1: AI Bas-Konuş • KEY2: Çal/Dur (uzun: Gece) • KEY5/6: Ses & Parça.",
                "• İlk USB yazılım yüklerken microSD kartı çıkar (IO2 boot strapping pini).",
            ],
        ),
    ]
    cw = 528
    cgap = 20
    for ci, (ctitle, ccol, clines) in enumerate(cols):
        cx0 = 42 + ci * (cw + cgap)
        rrect(d, (cx0, 834, cx0 + cw, 956), r=10, fill=PANEL_ALT, outline=ccol, width=2)
        d.text((cx0 + 14, 844), ctitle, font=F_H3, fill=ccol)
        for li, line in enumerate(clines):
            d.text((cx0 + 14, 872 + li * 25), line, font=F_BODY, fill=TEXT)

    OUT_REPO.parent.mkdir(parents=True, exist_ok=True)
    OUT_BRAIN.parent.mkdir(parents=True, exist_ok=True)
    canvas.save(OUT_REPO, "PNG", optimize=True)
    canvas.save(OUT_BRAIN, "PNG", optimize=True)
    print(f"Saved: {OUT_REPO} ({OUT_REPO.stat().st_size} bytes)")
    print(f"Saved: {OUT_BRAIN} ({OUT_BRAIN.stat().st_size} bytes)")


if __name__ == "__main__":
    build_diagram()
