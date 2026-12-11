#!/usr/bin/env python3
"""
Generate high-resolution physical board-level wiring diagram for:
Ai-Thinker ESP32-Audio-Kit V2.2 <-> Nextion NX4827K043 + Optional WLED (WS2812B).

Verified V2.2 14-pin top header silkscreen (Pin 1 -> Pin 14):
  1:GND | 2:IO0 | 3:RST | 4:TX0 | 5:RX0 | 6:3V3 | 7:3V3 |
  8:IO21 | 9:IO22 | 10:IO19 | 11:IO23 | 12:IO18 | 13:IO5 | 14:GND
"""

import os
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

W, H = 1680, 1060

ROOT = Path(__file__).resolve().parent.parent
OUT_REPO = ROOT / "docs" / "media" / "a1s_nextion_pinout_guide.png"
OUT_BRAIN = Path(
    r"C:\Users\CASPER\.gemini\antigravity\brain\6f38939c-3c60-4e84-8bb1-fab8a0659dec\mockups\a1s_nextion_pinout_guide.png"
)

# Palette
BG = (13, 17, 23)
PANEL = (22, 27, 34)
PANEL_ALT = (28, 34, 44)
BORDER = (48, 56, 68)
PCB_BLACK = (21, 25, 32)
PCB_BLUE = (22, 56, 98)
GOLD = (214, 166, 62)

TEXT = (238, 242, 248)
MUTED = (152, 166, 188)
DIM = (100, 114, 134)

C_RED = (239, 68, 68)       # +5V
C_BLUE = (59, 130, 246)     # Nextion TX -> IO23
C_YELLOW = (245, 158, 11)   # Nextion RX <- IO22
C_GND = (186, 196, 212)     # Common GND
C_PURPLE = (168, 85, 247)   # WLED IO19
C_GREEN = (34, 197, 94)     # Safe / OK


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


F_TITLE = load_font(27, bold=True)
F_SUB = load_font(15, bold=False)
F_H2 = load_font(18, bold=True)
F_H3 = load_font(15, bold=True)
F_BODY = load_font(14, bold=False)
F_SMALL = load_font(12, bold=False)
F_SMALL_B = load_font(12, bold=True)
F_XS_B = load_font(10, bold=True)
F_PIN = load_font(13, bold=True, mono=True)
F_PIN_SM = load_font(11, bold=True, mono=True)


def rrect(d: ImageDraw.ImageDraw, box, r=12, fill=PANEL, outline=BORDER, width=2):
    d.rounded_rectangle(box, radius=r, fill=fill, outline=outline, width=width)


def text_c(d: ImageDraw.ImageDraw, xy, s: str, font, fill=TEXT):
    bb = d.textbbox((0, 0), s, font=font)
    tw, th = bb[2] - bb[0], bb[3] - bb[1]
    d.text((xy[0] - tw / 2 - bb[0], xy[1] - th / 2 - bb[1]), s, font=font, fill=fill)


def pill(d: ImageDraw.ImageDraw, box, label: str, fill, text_col=(15, 20, 28), font=F_SMALL_B, outline=None):
    d.rounded_rectangle(box, radius=(box[3] - box[1]) // 2, fill=fill, outline=outline, width=1 if outline else 0)
    cx = (box[0] + box[2]) / 2
    cy = (box[1] + box[3]) / 2
    text_c(d, (cx, cy), label, font, fill=text_col)


def draw_wire(d: ImageDraw.ImageDraw, pts, color, width=5, outline=(10, 13, 18), dashed=False):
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
            step = 16
            if dist == 0:
                continue
            dx = (x1 - x0) / dist
            dy = (y1 - y0) / dist
            t = 0
            while t < dist:
                t2 = min(t + 9, dist)
                sx, sy = x0 + dx * t, y0 + dy * t
                ex, ey = x0 + dx * t2, y0 + dy * t2
                d.line([(sx, sy), (ex, ey)], fill=color, width=width)
                t += step


def draw_arrow_head(d: ImageDraw.ImageDraw, tip, direction: str, color, size=8):
    x, y = tip
    if direction == "up":
        pts = [(x, y), (x - size, y + size + 3), (x + size, y + size + 3)]
    elif direction == "down":
        pts = [(x, y), (x - size, y - size - 3), (x + size, y - size - 3)]
    elif direction == "right":
        pts = [(x, y), (x - size - 3, y - size), (x - size - 3, y + size)]
    else:
        pts = [(x, y), (x + size + 3, y - size), (x + size + 3, y + size)]
    d.polygon(pts, fill=color)


def draw_x_mark(d: ImageDraw.ImageDraw, cx, cy, half=9, color=C_RED, width=3):
    d.line([(cx - half, cy - half), (cx + half, cy + half)], fill=color, width=width)
    d.line([(cx - half, cy + half), (cx + half, cy - half)], fill=color, width=width)


def build_diagram():
    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)

    # 1. Header Banner
    rrect(d, (32, 20, W - 32, 92), r=14, fill=PANEL, outline=BORDER, width=2)
    d.text((54, 29), "ESP32-Audio-Kit V2.2  +  Nextion NX4827K043  Fiziksel Kablo Bağlantı Şeması", font=F_TITLE, fill=TEXT)
    d.text(
        (54, 63),
        "Üst 14-Pin Header Sırası (Pin 1..14)  •  UART2 Çapraz (TX2:22, RX2:23)  •  5V/2A Besleme + Ortak GND  •  Harici WLED (IO19)",
        font=F_SUB,
        fill=MUTED,
    )
    pill(d, (W - 246, 38, W - 54, 72), "DIP: 1:ON 3:ON", (220, 38, 38), text_col=TEXT, font=F_PIN)

    # =========================================================================
    # 2. LEFT COLUMN: NEXTION NX4827K043 REAR VIEW
    # =========================================================================
    rrect(d, (32, 110, 492, 514), r=14, fill=PANEL, outline=BORDER, width=2)
    d.text((52, 124), "1. Nextion Enhanced NX4827K043 (Arka Yüz)", font=F_H2, fill=TEXT)
    d.text((52, 148), '4.3" 480x272 Dokunmatik  •  4-Pin JST Kablosu', font=F_SMALL, fill=MUTED)

    # Nextion PCB
    rrect(d, (54, 176, 468, 492), r=10, fill=PCB_BLUE, outline=(59, 130, 246), width=2)
    for mx, my in [(66, 188), (456, 188), (66, 480), (456, 480)]:
        d.ellipse((mx - 5, my - 5, mx + 5, my + 5), fill=BG, outline=GOLD, width=2)

    # MicroSD slot (left edge, wider so text fits cleanly)
    rrect(d, (60, 210, 148, 294), r=4, fill=(140, 150, 165), outline=(210, 220, 232), width=2)
    text_c(d, (104, 240), "microSD", F_PIN_SM, fill=(20, 24, 30))
    text_c(d, (104, 260), "FAT32 .tft", F_XS_B, fill=(30, 36, 44))

    # CR1220 Coin Cell (left-middle below microSD, cleanly above bottom text)
    d.ellipse((70, 336, 142, 408), fill=(185, 194, 208), outline=(235, 240, 248), width=2)
    text_c(d, (106, 364), "CR1220", F_PIN_SM, fill=(22, 26, 34))
    text_c(d, (106, 381), "RTC Pil", F_SMALL, fill=(40, 48, 60))

    # Silkscreen Center
    text_c(d, (240, 248), "NEXTION", F_H2, fill=(219, 234, 254))
    text_c(d, (240, 272), "NX4827K043_011R", F_PIN, fill=(147, 197, 253))
    text_c(d, (240, 294), "5V DC  |  921600 baud", F_SMALL, fill=(191, 219, 254))

    # Ribbon flex hint
    rrect(d, (178, 180, 304, 210), r=4, fill=(180, 122, 48), outline=GOLD, width=1)
    text_c(d, (241, 195), "TFT Flex", F_PIN_SM, fill=(20, 15, 10))

    # 4-Pin JST XH2.54 Connector on right edge of Nextion PCB
    rrect(d, (332, 220, 460, 408), r=8, fill=(238, 240, 244), outline=(140, 148, 162), width=2)
    text_c(d, (396, 234), "4-Pin JST", F_SMALL_B, fill=(30, 41, 59))

    nxt_pins = [
        ("+5V", "Kırmızı", C_RED, 264),
        ("TX", "Mavi", C_BLUE, 302),
        ("RX", "Sarı", C_YELLOW, 340),
        ("GND", "Siyah", C_GND, 378),
    ]
    for pname, cname, col, py in nxt_pins:
        rrect(d, (342, py - 14, 452, py + 14), r=5, fill=(32, 38, 48), outline=col, width=2)
        d.text((350, py - 9), pname, font=F_PIN, fill=TEXT)
        d.text((388, py - 8), f"({cname})", font=F_SMALL, fill=col if col != C_GND else TEXT)
        d.ellipse((456, py - 5, 466, py + 5), fill=GOLD, outline=(20, 24, 30), width=1)

    d.text((70, 466), "Not: Kartta +5V, TX, RX, GND (2x TX değil, TX + RX)", font=F_SMALL_B, fill=(191, 219, 254))

    # =========================================================================
    # 3. LEFT BOTTOM: 5V / 2A POWER SUPPLY + COMMON GND BLOCK
    # =========================================================================
    rrect(d, (32, 536, 492, 836), r=14, fill=PANEL, outline=(220, 38, 38), width=2)
    d.text((52, 550), "2. 5V / 2A Besleme & Ortak Şase (GND)", font=F_H2, fill=TEXT)
    pill(d, (52, 580, 472, 612), "UYARI: 14-Pin Header'da 5V YOKTUR! +5V'u 3V3'e BAĞLAMA!", (153, 27, 27), text_col=TEXT, font=F_SMALL_B)

    rrect(d, (56, 628, 468, 818), r=10, fill=PANEL_ALT, outline=BORDER, width=2)
    d.text((74, 640), "Harici 5V / 2A Adaptör (veya Çift USB Y-Kablo)", font=F_H3, fill=TEXT)
    d.text((74, 664), "• Ekran arka ışığı ~250-500mA çeker.", font=F_SMALL, fill=MUTED)
    d.text((74, 682), "• Audio Kit POWER Micro-USB portu da aynı 5V kaynaktan", font=F_SMALL, fill=MUTED)
    d.text((74, 700), "  veya aynı ortak GND'li adaptörden beslenir.", font=F_SMALL, fill=MUTED)

    rrect(d, (318, 730, 458, 762), r=6, fill=(45, 20, 24), outline=C_RED, width=2)
    text_c(d, (388, 746), "+5V ÇIKIŞ (2A)", F_PIN_SM, fill=C_RED)
    d.ellipse((460, 741, 470, 751), fill=C_RED)

    rrect(d, (318, 772, 458, 804), r=6, fill=(32, 38, 46), outline=C_GND, width=2)
    text_c(d, (388, 788), "GND (ORTAK)", F_PIN_SM, fill=TEXT)
    d.ellipse((460, 783, 470, 793), fill=C_GND)

    # =========================================================================
    # 4. RIGHT TOP: AI-THINKER ESP32-AUDIO-KIT V2.2 BOARD (TOP-DOWN PCB)
    # =========================================================================
    rrect(d, (746, 110, 1648, 488), r=14, fill=PANEL, outline=BORDER, width=2)
    d.text((768, 124), "3. Ai-Thinker ESP32-Audio-Kit V2.2 (Kart Üst Görünüm)", font=F_H2, fill=TEXT)
    d.text((768, 148), "Üst 14-Pin Header konumu  •  POWER Micro-USB sağda  •  DIP 1:ON, 2:OFF, 3:ON, 4-5:OFF", font=F_SMALL, fill=MUTED)

    pcb_x0, pcb_y0, pcb_x1, pcb_y1 = 814, 174, 1528, 466
    rrect(d, (pcb_x0, pcb_y0, pcb_x1, pcb_y1), r=12, fill=PCB_BLACK, outline=(75, 85, 102), width=2)

    for hx, hy in [(pcb_x0 + 16, pcb_y0 + 16), (pcb_x1 - 16, pcb_y0 + 16), (pcb_x0 + 16, pcb_y1 - 16), (pcb_x1 - 16, pcb_y1 - 16)]:
        d.ellipse((hx - 5, hy - 5, hx + 5, hy + 5), fill=BG, outline=GOLD, width=2)

    # Top 14-Pin Header representation on PCB
    hdr_x0, hdr_y0, hdr_x1, hdr_y1 = 900, 182, 1438, 210
    rrect(d, (hdr_x0, hdr_y0, hdr_x1, hdr_y1), r=4, fill=(15, 18, 24), outline=GOLD, width=2)
    pin_names_14 = ["GND", "IO0", "RST", "TX0", "RX0", "3V3", "3V3", "IO21", "IO22", "IO19", "IO23", "IO18", "IO5", "GND"]
    for idx, pname in enumerate(pin_names_14):
        px = hdr_x0 + 22 + idx * 36.2
        py = (hdr_y0 + hdr_y1) / 2
        col_pad = GOLD
        if pname == "IO22":
            col_pad = C_YELLOW
        elif pname == "IO19":
            col_pad = C_PURPLE
        elif pname == "IO23":
            col_pad = C_BLUE
        elif pname == "GND":
            col_pad = C_GND
        elif pname == "3V3":
            col_pad = C_RED
        d.rectangle((px - 6, py - 6, px + 6, py + 6), fill=col_pad, outline=(10, 12, 16), width=1)
    text_c(d, ((hdr_x0 + hdr_x1) / 2, 223), "Üst 14-Pin Header (Altta Büyütülmüş Detay)", F_SMALL_B, fill=GOLD)

    # ESP32-A1S Metal Shield in center
    rrect(d, (1032, 244, 1286, 370), r=6, fill=(138, 148, 162), outline=(210, 220, 235), width=2)
    text_c(d, (1159, 280), "Ai-Thinker", F_H3, fill=(22, 28, 36))
    text_c(d, (1159, 302), "ESP32-A1S", F_H2, fill=(15, 20, 28))
    text_c(d, (1159, 328), "ES8388 Codec + 4MB PSRAM", F_SMALL_B, fill=(32, 40, 52))
    text_c(d, (1159, 348), "(GPIO 16/17 DAHİLİ!)", F_SMALL_B, fill=(153, 27, 27))

    # Left Edge Peripherals (Jacks + Mics)
    rrect(d, (pcb_x0 - 10, 236, pcb_x0 + 64, 274), r=4, fill=(38, 44, 54), outline=(140, 150, 168), width=2)
    text_c(d, (pcb_x0 + 27, 255), "LINE IN", F_PIN_SM, fill=TEXT)
    rrect(d, (pcb_x0 - 10, 306, pcb_x0 + 64, 344), r=4, fill=(38, 44, 54), outline=(140, 150, 168), width=2)
    text_c(d, (pcb_x0 + 27, 325), "HP OUT", F_PIN_SM, fill=TEXT)
    d.ellipse((pcb_x0 + 96, 238, pcb_x0 + 124, 266), fill=(175, 182, 195), outline=TEXT, width=1)
    text_c(d, (pcb_x0 + 110, 276), "MIC1", F_SMALL, fill=MUTED)
    d.ellipse((pcb_x0 + 96, 336, pcb_x0 + 124, 364), fill=(175, 182, 195), outline=TEXT, width=1)
    text_c(d, (pcb_x0 + 110, 374), "MIC2", F_SMALL, fill=MUTED)

    # microSD slot (1-bit SD_MMC active)
    rrect(d, (868, 384, 990, 416), r=4, fill=(28, 78, 86), outline=(56, 189, 248), width=1)
    text_c(d, (929, 400), "TF/SD (1-bit MP3)", F_PIN_SM, fill=TEXT)

    # DIP Switch (1:ON, 2:OFF, 3:ON, 4:OFF, 5:OFF)
    rrect(d, (1308, 246, 1420, 308), r=5, fill=(185, 28, 28), outline=(248, 113, 113), width=2)
    text_c(d, (1364, 259), "DIP 1..5", F_SMALL_B, fill=TEXT)
    for di in range(5):
        sx = 1322 + di * 18
        d.rectangle((sx, 270, sx + 12, 290), fill=(245, 245, 245))
        is_on = di in (0, 2)
        ky0 = 272 if is_on else 280
        d.rectangle((sx + 2, ky0, sx + 10, ky0 + 8), fill=(22, 163, 74) if is_on else (24, 24, 28))
    text_c(d, (1364, 299), "1:ON  3:ON", F_SMALL_B, fill=(254, 226, 226))

    # Right Edge Peripherals
    rrect(d, (pcb_x1 - 54, 218, pcb_x1 + 10, 254), r=4, fill=(160, 170, 185), outline=TEXT, width=2)
    text_c(d, (pcb_x1 - 22, 236), "UART", F_PIN_SM, fill=(15, 20, 28))
    d.text((pcb_x1 + 16, 228), "USB-UART", font=F_SMALL_B, fill=MUTED)

    # POWER USB
    rrect(d, (pcb_x1 - 54, 272, pcb_x1 + 10, 312), r=4, fill=(185, 195, 210), outline=C_RED, width=3)
    text_c(d, (pcb_x1 - 22, 292), "POWER", F_PIN_SM, fill=(15, 20, 28))
    d.text((pcb_x1 + 16, 268), "5V/2A USB", font=F_SMALL_B, fill=C_RED)

    # BAT & SPK
    rrect(d, (pcb_x1 - 68, 330, pcb_x1 - 6, 360), r=4, fill=(240, 242, 246), outline=MUTED, width=1)
    text_c(d, (pcb_x1 - 37, 345), "BAT 3.7V", F_SMALL, fill=(20, 24, 30))
    rrect(d, (pcb_x1 - 74, 374, pcb_x1 - 6, 424), r=4, fill=(240, 242, 246), outline=MUTED, width=1)
    text_c(d, (pcb_x1 - 40, 399), "SPK L / R", F_SMALL_B, fill=(20, 24, 30))

    # Bottom Edge Tactile Keys (RST, BOOT, KEY1..KEY6)
    keys = [
        ("RST", (90, 100, 118), False),
        ("BOOT", (90, 100, 118), False),
        ("KEY1", C_GREEN, False),
        ("KEY2", C_GREEN, False),
        ("KEY3*", C_PURPLE, True),
        ("KEY4*", C_BLUE, True),
        ("KEY5", C_GREEN, False),
        ("KEY6", C_GREEN, False),
    ]
    for ki, (kname, kcol, warn) in enumerate(keys):
        kx = 870 + ki * 76
        rrect(d, (kx, 426, kx + 66, 456), r=5, fill=(36, 42, 52), outline=kcol, width=2)
        text_c(d, (kx + 33, 441), kname, F_PIN_SM, fill=C_RED if warn else TEXT)

    d.text((870, 469), "* KEY3 (IO19) ve KEY4 (IO23) paralel bağlıdır — çalışırken basmayın!", font=F_SMALL, fill=C_YELLOW)

    # =========================================================================
    # 5. RIGHT MIDDLE: ENLARGED 14-PIN HEADER PINOUT (Pin 1 -> Pin 14)
    # =========================================================================
    zoom_x0, zoom_y0, zoom_x1, zoom_y1 = 746, 528, 1648, 728
    rrect(d, (zoom_x0, zoom_y0, zoom_x1, zoom_y1), r=14, fill=PANEL, outline=GOLD, width=2)
    d.text((768, 540), "4. Üst 14-Pin Header Yakın Çekim  (Soldan Sağa: Pin 1 -> Pin 14)", font=F_H2, fill=GOLD)
    d.text((768, 563), "Gerçek kart yazısı (silkscreen) sırası birebir gösterilmiştir. Pin 1 ve Pin 14 ikisi de GND'dir.", font=F_SMALL, fill=MUTED)

    # Clean zoom connector bracket lines at left/right outer edges of header (no lines crossing chips)
    draw_wire(d, [(hdr_x0, 210), (hdr_x0 - 150, 528)], GOLD, width=2, dashed=True)
    draw_wire(d, [(hdr_x1, 210), (1642, 528)], GOLD, width=2, dashed=True)

    pin_specs = [
        (1, "GND", C_GND, "Şase GND", True),
        (2, "IO0", DIM, "MCLK", False),
        (3, "RST", DIM, "Reset", False),
        (4, "TX0", DIM, "USB", False),
        (5, "RX0", DIM, "USB", False),
        (6, "3V3", C_RED, "5V YOK!", False),
        (7, "3V3", C_RED, "TAKMA!", False),
        (8, "IO21", DIM, "Amfi", False),
        (9, "IO22", C_YELLOW, "Nxt RX", True),
        (10, "IO19", C_PURPLE, "WLED", True),
        (11, "IO23", C_BLUE, "Nxt TX", True),
        (12, "IO18", DIM, "VOL-", False),
        (13, "IO5", DIM, "VOL+", False),
        (14, "GND", C_GND, "GND(Ydk)", False),
    ]

    pin_w = 57
    pin_step = 62
    start_px = 766
    pin_bot_coords = {}

    for idx, (pnum, pname, pcol, pnote, active) in enumerate(pin_specs):
        bx0 = start_px + idx * pin_step
        bx1 = bx0 + pin_w
        by0 = 590
        by1 = 690
        cx = (bx0 + bx1) / 2

        fill_box = (30, 36, 46) if active else (20, 24, 31)
        out_col = pcol if (active or pcol == C_RED or pnum == 14) else BORDER
        bw = 3 if active else 2 if pcol == C_RED else 1
        rrect(d, (bx0, by0, bx1, by1), r=7, fill=fill_box, outline=out_col, width=bw)

        text_c(d, (cx, by0 + 13), f"#{pnum}", F_SMALL, fill=MUTED)
        pad_col = out_col if (active or pcol == C_RED) else GOLD
        d.rectangle((cx - 8, by0 + 24, cx + 8, by0 + 40), fill=pad_col, outline=(12, 15, 20), width=1)
        text_c(d, (cx, by0 + 55), pname, F_PIN, fill=TEXT if (active or pcol == C_RED or pnum == 14) else MUTED)
        note_col = pcol if (active or pcol == C_RED) else DIM
        text_c(d, (cx, by0 + 78), pnote, F_XS_B if (active or pcol == C_RED) else F_SMALL, fill=note_col)

        if pname == "3V3":
            draw_x_mark(d, cx, by0 + 32, half=12, color=C_RED, width=3)

        d.ellipse((cx - 5, by1 - 5, cx + 5, by1 + 5), fill=out_col if active else BORDER)
        pin_bot_coords[pnum] = (cx, by1)

    # =========================================================================
    # 6. OPTIONAL WLED (WS2812B) BOX (strictly right of Pin 11 x=1415)
    # =========================================================================
    wled_x0, wled_y0, wled_x1, wled_y1 = 1438, 756, 1648, 862
    rrect(d, (wled_x0, wled_y0, wled_x1, wled_y1), r=12, fill=PANEL, outline=C_PURPLE, width=2)
    d.text((1452, 766), "Harici WLED (Opsiyonel)", font=F_H3, fill=C_PURPLE)

    rrect(d, (1448, 802, 1502, 824), r=4, fill=(212, 180, 128), outline=GOLD, width=1)
    text_c(d, (1475, 813), "330 Ω", F_XS_B, fill=(24, 18, 10))

    rrect(d, (1516, 796, 1638, 850), r=6, fill=PANEL_ALT, outline=C_PURPLE, width=1)
    text_c(d, (1577, 812), "WS2812B Şerit", F_SMALL_B, fill=TEXT)
    text_c(d, (1577, 832), "DIN + 5V + GND", F_XS_B, fill=MUTED)

    p10_io19 = pin_bot_coords[10]  # ~1352.5
    draw_wire(d, [(p10_io19[0], p10_io19[1] + 4), (p10_io19[0], 813), (1448, 813)], C_PURPLE, width=4)
    draw_wire(d, [(1502, 813), (1514, 813)], C_PURPLE, width=4)
    draw_arrow_head(d, (1516, 813), "right", C_PURPLE, size=6)

    # =========================================================================
    # 7. MAIN COLOR-CODED WIRING ROUTES (Collision-free orthogonal lanes)
    # =========================================================================
    nxt_5v = (466, 264)
    nxt_tx = (466, 302)
    nxt_rx = (466, 340)
    nxt_gnd = (466, 378)

    psu_5v = (470, 746)
    psu_gnd = (470, 788)

    p1_gnd = pin_bot_coords[1]     # ~794.5
    p9_io22 = pin_bot_coords[9]    # ~1290.5
    p11_io23 = pin_bot_coords[11]  # ~1414.5

    # Vertical lanes in corridor x = 516 .. 622 (left of all horizontal pills!)
    # 7A. RED (+5V): Nextion +5V -> 5V/2A PSU (+ junction) -> Audio Kit POWER USB
    junc_5v = (522, 746)
    draw_wire(d, [psu_5v, junc_5v], C_RED, width=6)
    draw_wire(d, [nxt_5v, (522, 264), junc_5v], C_RED, width=6)
    d.ellipse((junc_5v[0] - 7, junc_5v[1] - 7, junc_5v[0] + 7, junc_5v[1] + 7), fill=C_RED, outline=TEXT, width=2)

    # Horizontal 5V jumper to Audio Kit POWER Micro-USB along gap y=506
    draw_wire(
        d,
        [(522, 506), (1614, 506), (1614, 294), (1542, 294)],
        C_RED,
        width=5,
        dashed=True,
    )
    d.ellipse((522 - 6, 506 - 6, 522 + 6, 506 + 6), fill=C_RED, outline=TEXT, width=2)
    draw_arrow_head(d, (1540, 294), "left", C_RED, size=7)

    # 7B. SILVER (Common GND): Nextion GND + PSU GND -> Audio Kit Pin 1 (#1 GND)
    junc_gnd = (552, 788)
    draw_wire(d, [psu_gnd, junc_gnd], C_GND, width=6)
    draw_wire(d, [nxt_gnd, (552, 378), junc_gnd], C_GND, width=6)
    draw_wire(d, [junc_gnd, (552, 838), (p1_gnd[0], 838), (p1_gnd[0], p1_gnd[1] + 5)], C_GND, width=6)
    d.ellipse((junc_gnd[0] - 7, junc_gnd[1] - 7, junc_gnd[0] + 7, junc_gnd[1] + 7), fill=C_GND, outline=(20, 24, 30), width=2)
    draw_arrow_head(d, (p1_gnd[0], p1_gnd[1] + 5), "up", C_GND, size=6)

    # 7C. YELLOW (Nextion RX <- Audio Kit IO22 Pin 9)
    draw_wire(d, [nxt_rx, (582, 340), (582, 756), (p9_io22[0], 756), (p9_io22[0], p9_io22[1] + 5)], C_YELLOW, width=5)
    draw_arrow_head(d, (468, 340), "left", C_YELLOW, size=6)

    # 7D. BLUE (Nextion TX -> Audio Kit IO23 Pin 11)
    draw_wire(d, [nxt_tx, (612, 302), (612, 792), (p11_io23[0], 792), (p11_io23[0], p11_io23[1] + 5)], C_BLUE, width=5)
    draw_arrow_head(d, (p11_io23[0], p11_io23[1] + 5), "up", C_BLUE, size=6)

    # Draw Pills strictly to the RIGHT of all vertical risers (x >= 632) so NO wire ever crosses a pill!
    pill(d, (634, 492, 838, 520), "+5V (Kırmızı) -> Ortak 5V Hattı", (127, 29, 29), text_col=TEXT, font=F_SMALL_B, outline=C_RED)
    pill(d, (884, 742, 1138, 770), "Sarı: Nextion RX <- IO22 (Pin 9)", (120, 53, 15), text_col=(254, 243, 199), font=F_SMALL_B, outline=C_YELLOW)
    pill(d, (884, 778, 1138, 806), "Mavi: Nextion TX -> IO23 (Pin 11)", (30, 58, 138), text_col=(219, 234, 254), font=F_SMALL_B, outline=C_BLUE)
    pill(d, (578, 824, 776, 852), "Siyah: Ortak GND -> Pin 1", (51, 65, 85), text_col=TEXT, font=F_SMALL_B, outline=C_GND)

    # UART2 Crossover info badge in open upper-middle corridor (x=512..730, y=132..242)
    rrect(d, (512, 132, 730, 240), r=10, fill=PANEL_ALT, outline=C_BLUE, width=2)
    text_c(d, (621, 153), "UART2 Çapraz Bağlantı", F_H3, fill=TEXT)
    text_c(d, (621, 178), "Nextion TX  ->  Audio Kit IO23", F_SMALL_B, fill=C_BLUE)
    text_c(d, (621, 198), "Nextion RX  <-  Audio Kit IO22", F_SMALL_B, fill=C_YELLOW)
    text_c(d, (621, 220), "3.3V TTL uyumlu (Direnç gerekmez)", F_SMALL, fill=MUTED)

    # =========================================================================
    # 8. BOTTOM 4 SUMMARY CARDS
    # =========================================================================
    cards = [
        (
            "1) Güç (+5V ve Ortak GND)",
            C_RED,
            [
                "• Nextion +5V (Kırmızı) -> SL sol bacak / 5V adaptör",
                "• 14-pin header'daki 3V3 pinine BAĞLAMAYIN!",
                "• Nextion GND (Siyah) -> Pin 1 (veya Pin 14) GND",
            ],
        ),
        (
            "2) Seri Haberleşme (UART2)",
            C_BLUE,
            [
                "• Nextion TX (Mavi) -> Audio Kit IO23 (Pin 11)",
                "• Nextion RX (Sarı) <- Audio Kit IO22 (Pin 9)",
                "• GPIO 16 / 17 dahili PSRAM'dir — KULLANMAYIN!",
            ],
        ),
        (
            "3) DIP Ayarı & Tuşlar (SD+KEY2)",
            C_YELLOW,
            [
                "• DIP 1:ON (KEY2), 2:OFF, 3:ON (SD), 4-5:OFF",
                "• 1-bit microSD (.mp3); USB flash'ta kartı çıkarın",
                "• KEY3 (IO19 WLED) ve KEY4 (IO23 TX) basmayın",
            ],
        ),
        (
            "4) Harici WLED (Opsiyonel)",
            C_PURPLE,
            [
                "• Audio Kit IO19 (Pin 10) -> 330Ω direnç -> DIN",
                "• WS2812B şerit +5V ve GND doğrudan 5V/2A'dan",
                "• Web UI'dan pin 19 / 13 / 14 / 4 seçilebilir",
            ],
        ),
    ]

    card_w = 388
    gap = 18
    for ci, (ctitle, ccol, lines) in enumerate(cards):
        cx0 = 32 + ci * (card_w + gap)
        cy0 = 886
        cx1 = cx0 + card_w
        cy1 = 1028
        rrect(d, (cx0, cy0, cx1, cy1), r=12, fill=PANEL, outline=ccol, width=2)
        d.text((cx0 + 16, cy0 + 14), ctitle, font=F_H3, fill=ccol)
        for li, line in enumerate(lines):
            d.text((cx0 + 16, cy0 + 46 + li * 28), line, font=F_BODY, fill=TEXT)

    OUT_REPO.parent.mkdir(parents=True, exist_ok=True)
    OUT_BRAIN.parent.mkdir(parents=True, exist_ok=True)
    img.save(OUT_REPO, "PNG", optimize=True)
    img.save(OUT_BRAIN, "PNG", optimize=True)
    print(f"Saved: {OUT_REPO} ({OUT_REPO.stat().st_size} bytes)")
    print(f"Saved: {OUT_BRAIN} ({OUT_BRAIN.stat().st_size} bytes)")


if __name__ == "__main__":
    build_diagram()
