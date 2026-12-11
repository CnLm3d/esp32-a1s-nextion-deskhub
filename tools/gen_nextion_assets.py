#!/usr/bin/env python3
"""Generate 4-Tube Hot-Plasma IN-18 Nixie PNG pack (14..24, 40..74) for Nextion NX4827K043.

Outputs directly into ../nextion/pics/ so Nextion Editor imports 00..74 in exact ID order:
  14_nixie_bg.png          (480x272 walnut plinth + dark studio backdrop)
  15..24_nixie_0..9_f0.png (94x162 Frame 0 - normal hot plasma, backward-compatible IDs)
  40..49_nixie_0..9_f1.png (94x162 Frame 1 - hot plasma surge)
  50..59_nixie_0..9_f2.png (94x162 Frame 2 - micro dip revealing front unlit filaments)
  60..69_nixie_0..9_f3.png (94x162 Frame 3 - warm ion drift shimmer)
  70..73_nixie_colon_f0..3.png (34x130 INS-1 dual-neon colon 4 frames)
  74_nixie_colon_off.png   (34x130 unlit INS-1 colon)
"""

from pathlib import Path
import math
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parent.parent
OUT_PICS = ROOT / "nextion" / "pics"
OUT_DOCS = ROOT / "docs" / "media"
OUT_BRAIN_PREVIEW = Path(
    r"C:\Users\CASPER\.gemini\antigravity\brain\6f38939c-3c60-4e84-8bb1-fab8a0659dec\nixie_demo\nixie_4tube_hot_preview.png"
)

OUT_PICS.mkdir(parents=True, exist_ok=True)
OUT_DOCS.mkdir(parents=True, exist_ok=True)

# Physical IN-18 cathode depth stacking order (back -> front)
DEPTH_ORDER = [1, 6, 2, 7, 5, 0, 4, 9, 8, 3]

DIGIT_CTRL = {
    0: [[(0.50, 0.04), (0.78, 0.05), (0.90, 0.24), (0.90, 0.76), (0.78, 0.95), (0.50, 0.96),
         (0.22, 0.95), (0.10, 0.76), (0.10, 0.24), (0.22, 0.05), (0.50, 0.04)]],
    1: [[(0.32, 0.22), (0.53, 0.05), (0.53, 0.95)],
        [(0.34, 0.95), (0.72, 0.95)]],
    2: [[(0.16, 0.25), (0.25, 0.08), (0.50, 0.04), (0.76, 0.08), (0.86, 0.24), (0.82, 0.42),
         (0.56, 0.62), (0.15, 0.94), (0.88, 0.94)]],
    3: [[(0.18, 0.06), (0.84, 0.06), (0.46, 0.44), (0.68, 0.46), (0.86, 0.58), (0.88, 0.76),
         (0.76, 0.92), (0.48, 0.96), (0.20, 0.90), (0.14, 0.80)]],
    4: [[(0.72, 0.95), (0.72, 0.05), (0.13, 0.66), (0.89, 0.66)]],
    5: [[(0.83, 0.06), (0.25, 0.06), (0.21, 0.44), (0.52, 0.40), (0.79, 0.48), (0.88, 0.68),
         (0.79, 0.88), (0.50, 0.96), (0.22, 0.90), (0.14, 0.78)]],
    6: [[(0.72, 0.06), (0.48, 0.05), (0.24, 0.18), (0.12, 0.46), (0.12, 0.74), (0.26, 0.92),
         (0.52, 0.96), (0.79, 0.90), (0.88, 0.70), (0.78, 0.51), (0.50, 0.45), (0.22, 0.52), (0.13, 0.65)]],
    7: [[(0.15, 0.14), (0.15, 0.06), (0.87, 0.06), (0.58, 0.44), (0.42, 0.72), (0.38, 0.95)]],
    8: [[(0.50, 0.46), (0.24, 0.40), (0.17, 0.24), (0.25, 0.08), (0.50, 0.04), (0.75, 0.08),
         (0.83, 0.24), (0.74, 0.40), (0.50, 0.46), (0.20, 0.54), (0.12, 0.73), (0.22, 0.91),
         (0.50, 0.96), (0.78, 0.91), (0.88, 0.73), (0.79, 0.54), (0.50, 0.46)]],
    9: [[(0.85, 0.36), (0.74, 0.51), (0.48, 0.56), (0.22, 0.49), (0.13, 0.30), (0.22, 0.11),
         (0.50, 0.04), (0.77, 0.11), (0.88, 0.32), (0.84, 0.62), (0.68, 0.86), (0.42, 0.95), (0.22, 0.91)]],
}

BG_STUDIO = (14, 11, 10)
TUBE_W, TUBE_H = 94, 162
COLON_W, COLON_H = 34, 130
TUBE_XS = [16, 118, 268, 370]
TUBE_Y = 32
COLON_X, COLON_Y = 223, 63


def catmull_rom(pts: list[tuple[float, float]], subdiv: int = 6) -> list[tuple[float, float]]:
    if len(pts) < 3:
        return pts
    out = []
    ext = [pts[0]] + pts + [pts[-1]]
    for i in range(1, len(ext) - 2):
        p0, p1, p2, p3 = ext[i - 1], ext[i], ext[i + 1], ext[i + 2]
        for s in range(subdiv):
            t = s / subdiv
            t2 = t * t
            t3 = t2 * t
            x = 0.5 * ((2 * p1[0]) + (-p0[0] + p2[0]) * t +
                       (2 * p0[0] - 5 * p1[0] + 4 * p2[0] - p3[0]) * t2 +
                       (-p0[0] + 3 * p1[0] - 3 * p2[0] + p3[0]) * t3)
            y = 0.5 * ((2 * p1[1]) + (-p0[1] + p2[1]) * t +
                       (2 * p0[1] - 5 * p1[1] + 4 * p2[1] - p3[1]) * t2 +
                       (-p0[1] + 3 * p1[1] - 3 * p2[1] + p3[1]) * t3)
            out.append((x, y))
    out.append(pts[-1])
    return out


def digit_strokes(digit: int, ox: float, oy: float, w: float, h: float) -> list[list[tuple[float, float]]]:
    res = []
    for st in DIGIT_CTRL[digit]:
        smooth = catmull_rom(st, subdiv=5) if len(st) >= 4 else st
        res.append([(ox + px * w, oy + py * h) for px, py in smooth])
    return res


def draw_hex_mesh(img_size: tuple[int, int], box: tuple[int, int, int, int],
                  radius: float, col: tuple[int, int, int, int], stroke_w: int) -> Image.Image:
    w, h = img_size
    x0, y0, x1, y1 = box
    layer = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    dx = 1.5 * radius
    dy = math.sqrt(3.0) * radius
    cols_n = int((x1 - x0) / dx) + 3
    rows_n = int((y1 - y0) / dy) + 3
    for ci in range(-1, cols_n):
        cx = x0 + ci * dx
        y_off = (dy * 0.5) if (ci % 2) else 0.0
        for ri in range(-1, rows_n):
            cy = y0 + ri * dy + y_off
            pts = []
            for k in range(7):
                ang = math.radians(60 * (k % 6))
                pts.append((cx + radius * math.cos(ang), cy + radius * math.sin(ang)))
            d.line(pts, fill=col, width=stroke_w)

    mask = Image.new("L", (w, h), 0)
    md = ImageDraw.Draw(mask)
    md.rounded_rectangle([x0, y0, x1, y1], radius=int(radius * 2.2), fill=255)
    r, g, b, a = layer.split()
    a_np = (np.array(a, dtype=np.float32) * (np.array(mask, dtype=np.float32) / 255.0)).astype(np.uint8)
    return Image.merge("RGBA", (r, g, b, Image.fromarray(a_np)))


def build_brass_collar(w: int, h: int, top_y: int, bot_y: int,
                       top_half_w: float, bot_half_w: float, glow_tint: float = 1.0) -> Image.Image:
    arr = np.zeros((h, w, 4), dtype=np.uint8)
    cx = w * 0.5
    yy, xx = np.mgrid[0:h, 0:w]

    t_y = (yy - top_y) / max(1.0, float(bot_y - top_y))
    inside_y = (yy >= top_y) & (yy <= bot_y)
    half_w = top_half_w + (bot_half_w - top_half_w) * np.clip(t_y, 0.0, 1.0)
    dx_norm = (xx - cx) / np.maximum(1.0, half_w)
    inside = inside_y & (np.abs(dx_norm) <= 1.0)

    u = np.clip((dx_norm + 1.0) * 0.5, 0.0, 1.0)
    spec1 = np.exp(-((u - 0.28) / 0.11) ** 2)
    spec2 = 0.45 * np.exp(-((u - 0.72) / 0.14) ** 2)
    edge_dark = 0.25 + 0.75 * np.sin(u * math.pi) ** 0.55
    valley = 1.0 - 0.28 * np.exp(-((u - 0.55) / 0.09) ** 2)

    rng = np.random.default_rng(42)
    brush = (0.94 + 0.12 * rng.random(h))[:, None]
    top_lip = np.exp(-((t_y - 0.06) / 0.07) ** 2)
    bot_lip = np.exp(-((t_y - 0.94) / 0.06) ** 2)

    lum = edge_dark * valley * brush * (0.48 + 0.72 * spec1 + 0.35 * spec2)
    lum = lum * (1.0 - 0.25 * bot_lip) + 0.24 * top_lip

    # Stronger warm plasma reflection on top brass bevel
    r = np.clip(182 * lum + 55 * spec1 + 52 * glow_tint * top_lip, 0, 255)
    g = np.clip(142 * lum + 48 * spec1 + 22 * glow_tint * top_lip, 0, 255)
    b = np.clip(74 * lum + 35 * spec1, 0, 255)

    ring = inside_y & (t_y > 0.88) & (np.abs(dx_norm) <= 1.01)
    r = np.where(ring, r * 0.42, r)
    g = np.where(ring, g * 0.40, g)
    b = np.where(ring, b * 0.38, b)

    arr[..., 0] = np.where(inside, r, 0).astype(np.uint8)
    arr[..., 1] = np.where(inside, g, 0).astype(np.uint8)
    arr[..., 2] = np.where(inside, b, 0).astype(np.uint8)
    arr[..., 3] = np.where(inside, 255, 0).astype(np.uint8)
    return Image.fromarray(arr, mode="RGBA")


def render_nixie_tube(digit: int, target_w: int = TUBE_W, target_h: int = TUBE_H,
                      flicker_phase: int = 0, ss: int = 3) -> Image.Image:
    """Render 4-tube hot-plasma IN-18 Nixie sprite with depth-ordered front/rear filaments."""
    W, H = target_w * ss, target_h * ss

    halo_scales = [1.00, 1.32, 0.72, 1.18]
    core_scales = [1.00, 1.10, 0.90, 1.06]
    drift_xy = [(0.0, 0.0), (1.8 * ss, -1.2 * ss), (-1.4 * ss, 1.0 * ss), (0.8 * ss, 1.4 * ss)]
    h_mod = halo_scales[flicker_phase % 4]
    c_mod = core_scales[flicker_phase % 4]
    dx_f, dy_f = drift_xy[flicker_phase % 4]

    im = Image.new("RGBA", (W, H), (*BG_STUDIO, 255))

    # Hotter studio ambient plasma halo inside sprite boundaries (zero rectangular seam)
    outer_glow = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    ogd = ImageDraw.Draw(outer_glow)
    ogd.ellipse([int(W * 0.12), int(H * 0.22), int(W * 0.88), int(H * 0.85)],
                fill=(255, 84, 8, int(min(125, 72 * h_mod))))
    outer_glow = outer_glow.filter(ImageFilter.GaussianBlur(7.8 * ss))
    im = Image.alpha_composite(im, outer_glow)

    gx0, gx1 = int(W * 0.08), int(W * 0.92)
    gy_dome_top = int(H * 0.07)
    gy_bot = int(H * 0.86)
    dome_r = (gx1 - gx0) // 2

    glass_bg = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    gd = ImageDraw.Draw(glass_bg)
    gd.polygon([(int(W * 0.40), gy_dome_top + 4 * ss),
                (int(W * 0.47), int(H * 0.018)),
                (int(W * 0.53), int(H * 0.018)),
                (int(W * 0.60), gy_dome_top + 4 * ss)],
               fill=(26, 22, 22, 240), outline=(145, 148, 155, 220))
    gd.ellipse([int(W * 0.46), int(H * 0.008), int(W * 0.54), int(H * 0.032)],
               fill=(34, 30, 30, 235), outline=(170, 175, 185, 220), width=max(1, ss // 2))
    gd.rounded_rectangle([gx0, gy_dome_top, gx1, gy_bot], radius=dome_r,
                         fill=(18, 10, 8, 245), outline=(118, 122, 130, 210), width=max(1, ss))
    gd.rounded_rectangle([gx0 + 2 * ss, gy_dome_top + 2 * ss, gx1 - 2 * ss, gy_bot - 2 * ss],
                         radius=max(4, dome_r - 2 * ss), fill=(15, 7, 5, 255))
    im = Image.alpha_composite(im, glass_bg)

    cx0, cy0 = int(W * 0.16), int(H * 0.24)
    cx1, cy1 = int(W * 0.84), int(H * 0.81)
    cw, ch = cx1 - cx0, cy1 - cy0

    hd = ImageDraw.Draw(im)
    hd.rounded_rectangle([cx0 - 2 * ss, cy0 - 5 * ss, cx1 + 2 * ss, cy0], radius=2 * ss,
                         fill=(68, 60, 56, 255), outline=(120, 108, 98, 220), width=max(1, ss // 2))
    hd.rectangle([cx0 + 3 * ss, cy0 - 10 * ss, cx1 - 3 * ss, cy0 - 5 * ss], fill=(42, 36, 34, 255))
    hd.ellipse([int(W * 0.22), cy0 - 9 * ss, int(W * 0.31), cy0 - 3 * ss],
               fill=(175, 170, 162, 230), outline=(90, 84, 78, 255))
    hd.line([(cx0 + 2 * ss, cy0), (cx0 + 2 * ss, cy1 + 4 * ss)], fill=(86, 74, 66, 255), width=max(1, ss))
    hd.line([(cx1 - 2 * ss, cy0), (cx1 - 2 * ss, cy1 + 4 * ss)], fill=(86, 74, 66, 255), width=max(1, ss))
    hd.rectangle([cx0, cy1, cx1, gy_bot], fill=(24, 18, 16, 255))
    for px in np.linspace(cx0 + 4 * ss, cx1 - 4 * ss, 8):
        hd.line([(int(px), cy1 - 2 * ss), (int(px), cy1 + 5 * ss)], fill=(70, 56, 48, 220), width=max(1, ss // 2))

    hex_r = max(2.8, target_w * 0.056) * ss
    rear_mesh = draw_hex_mesh((W, H), (cx0 + ss, cy0 + ss, cx1 - ss, cy1 - ss),
                              hex_r, (68, 28, 16, 138), max(1, int(0.9 * ss)))
    im = Image.alpha_composite(im, rear_mesh)

    dw, dh = cw * 0.72, ch * 0.80
    dox, doy = cx0 + (cw - dw) * 0.5, cy0 + (ch - dh) * 0.5

    # Rear unlit filaments
    active_depth = DEPTH_ORDER.index(digit)
    rear_layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    rd = ImageDraw.Draw(rear_layer)
    for idx in range(active_depth):
        u_dig = DEPTH_ORDER[idx]
        px_off = ((idx % 3) - 1) * 1.1 * ss
        py_off = (((idx + 1) % 3) - 1) * 0.8 * ss
        for st in digit_strokes(u_dig, dox + px_off, doy + py_off, dw, dh):
            rd.line(st, fill=(76, 32, 16, 102), width=max(1, int(1.25 * ss)), joint="curve")
    im = Image.alpha_composite(im, rear_layer)

    # Hotter 4-pass plasma discharge
    lit_strokes = digit_strokes(digit, dox, doy, dw, dh)
    lit_shifted = digit_strokes(digit, dox + dx_f * 0.55, doy + dy_f * 0.55, dw, dh)

    cloud = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    cd = ImageDraw.Draw(cloud)
    for st in lit_shifted:
        cd.line(st, fill=(255, 58, 4, int(min(255, 202 * h_mod))), width=int(24 * ss), joint="curve")
    cloud = cloud.filter(ImageFilter.GaussianBlur(10.8 * ss * (0.90 + 0.14 * h_mod)))
    im = Image.alpha_composite(im, cloud)

    corona = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    cod = ImageDraw.Draw(corona)
    for st in lit_shifted:
        cod.line(st, fill=(255, 118, 16, int(min(255, 242 * h_mod))), width=int(10.5 * ss), joint="curve")
    corona = corona.filter(ImageFilter.GaussianBlur(3.8 * ss * (0.85 + 0.22 * h_mod)))
    im = Image.alpha_composite(im, corona)

    sheath = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    sd = ImageDraw.Draw(sheath)
    for st in lit_strokes:
        sd.line(st, fill=(255, 198, 46, int(min(255, 252 * c_mod))), width=int(4.8 * ss), joint="curve")
    sheath = sheath.filter(ImageFilter.GaussianBlur(1.35 * ss))
    im = Image.alpha_composite(im, sheath)

    core = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    krd = ImageDraw.Draw(core)
    for st in lit_strokes:
        krd.line(st, fill=(255, 252, 226, int(min(255, 255 * c_mod))), width=max(1, int(2.2 * ss)), joint="curve")
        step = max(2, len(st) // 7)
        for j in range(0, len(st), step):
            if (j + flicker_phase) % 3 == 0:
                px, py = st[j]
                br = 1.3 * ss
                krd.ellipse([px - br, py - br, px + br, py + br], fill=(255, 255, 236, int(min(255, 190 * c_mod))))
    im = Image.alpha_composite(im, core)

    plasma_luma = np.array(corona.convert("L"), dtype=np.float32) / 255.0

    # Front unlit cathode filaments (in front of active digit)
    front_layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    fd = ImageDraw.Draw(front_layer)
    front_indices = list(range(active_depth + 1, len(DEPTH_ORDER)))
    if not front_indices:
        front_indices = [active_depth - 1]
    for rank, idx in enumerate(front_indices):
        u_dig = DEPTH_ORDER[idx]
        px_off = ((idx % 3) - 1) * 1.4 * ss
        py_off = (((idx + 2) % 3) - 1) * 0.9 * ss
        alpha = 195 if rank >= len(front_indices) - 2 else 138
        for st in digit_strokes(u_dig, dox + px_off, doy + py_off, dw, dh):
            fd.line(st, fill=(26, 10, 6, alpha), width=max(1, int(1.15 * ss)), joint="curve")
    im = Image.alpha_composite(im, front_layer)

    # Front hexagonal honeycomb mesh lit by warmer plasma
    front_mesh_mask = draw_hex_mesh((W, H), (cx0, cy0, cx1, cy1),
                                    hex_r, (255, 255, 255, 255), max(1, int(0.95 * ss)))
    m_alpha = np.array(front_mesh_mask.split()[3], dtype=np.float32) / 255.0
    mesh_arr = np.zeros((H, W, 4), dtype=np.uint8)
    lit_factor = np.clip(plasma_luma * 1.75, 0.0, 1.0)
    mesh_arr[..., 0] = np.clip(38 + 128 * lit_factor, 0, 255).astype(np.uint8)
    mesh_arr[..., 1] = np.clip(26 + 44 * lit_factor, 0, 255).astype(np.uint8)
    mesh_arr[..., 2] = np.clip(24 + 6 * lit_factor, 0, 255).astype(np.uint8)
    mesh_arr[..., 3] = np.clip(m_alpha * (145 + 58 * lit_factor), 0, 255).astype(np.uint8)
    im = Image.alpha_composite(im, Image.fromarray(mesh_arr, mode="RGBA"))

    # Glass specular highlights
    glass_hi = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    ghd = ImageDraw.Draw(glass_hi)
    ghd.rounded_rectangle([gx0 + int(W * 0.055), gy_dome_top + dome_r // 2,
                           gx0 + int(W * 0.095), gy_bot - int(H * 0.05)],
                          radius=2 * ss, fill=(230, 240, 250, 95))
    ghd.arc([gx0 + ss, gy_dome_top + ss, gx1 - ss, gy_dome_top + 2 * dome_r - ss],
            start=190, end=255, fill=(245, 248, 255, 130), width=max(1, int(1.3 * ss)))
    ghd.arc([gx0 + ss, gy_dome_top + ss, gx1 - ss, gy_dome_top + 2 * dome_r - ss],
            start=290, end=345, fill=(220, 232, 245, 75), width=max(1, ss))
    ghd.line([(gx1 - int(W * 0.045), gy_dome_top + dome_r // 2),
              (gx1 - int(W * 0.045), gy_bot - int(H * 0.06))],
             fill=(210, 224, 240, 65), width=max(1, ss))
    ghd.ellipse([int(W * 0.475), int(H * 0.015), int(W * 0.505), int(H * 0.032)],
                fill=(255, 255, 255, 165))
    glass_hi = glass_hi.filter(ImageFilter.GaussianBlur(0.5 * ss))
    im = Image.alpha_composite(im, glass_hi)

    brass = build_brass_collar(
        W, H,
        top_y=int(H * 0.845),
        bot_y=int(H * 0.968),
        top_half_w=W * 0.435,
        bot_half_w=W * 0.485,
        glow_tint=h_mod,
    )
    im = Image.alpha_composite(im, brass)
    return im.resize((target_w, target_h), Image.Resampling.LANCZOS).convert("RGB")


def render_colon_tube(target_w: int = COLON_W, target_h: int = COLON_H,
                      flicker_phase: int = 0, on: bool = True, ss: int = 3) -> Image.Image:
    W, H = target_w * ss, target_h * ss
    im = Image.new("RGBA", (W, H), (*BG_STUDIO, 255))
    d = ImageDraw.Draw(im)

    gx0, gx1 = int(W * 0.16), int(W * 0.84)
    gy0, gy1 = int(H * 0.05), int(H * 0.86)
    rad = (gx1 - gx0) // 2
    d.rounded_rectangle([gx0, gy0, gx1, gy1], radius=rad,
                        fill=(20, 12, 10, 245), outline=(128, 134, 142, 215), width=max(1, ss))
    d.line([(W // 2, gy0 + rad), (W // 2, gy1 - 2 * ss)], fill=(70, 56, 48, 220), width=max(1, ss))

    if on:
        h_mod = [1.0, 1.24, 0.78, 1.12][flicker_phase % 4]
        beads = [int(H * 0.34), int(H * 0.62)]
        glow = Image.new("RGBA", (W, H), (0, 0, 0, 0))
        gd = ImageDraw.Draw(glow)
        for by in beads:
            r_out = int(W * 0.30)
            gd.ellipse([W // 2 - r_out, by - r_out * 1.45, W // 2 + r_out, by + r_out * 1.45],
                       fill=(255, 96, 10, int(min(255, 228 * h_mod))))
        glow = glow.filter(ImageFilter.GaussianBlur(3.4 * ss))
        im = Image.alpha_composite(im, glow)

        core = Image.new("RGBA", (W, H), (0, 0, 0, 0))
        kd = ImageDraw.Draw(core)
        for by in beads:
            r_mid = max(2, int(W * 0.17))
            kd.ellipse([W // 2 - r_mid, by - r_mid * 1.5, W // 2 + r_mid, by + r_mid * 1.5],
                       fill=(255, 185, 36, 250))
            r_in = max(1, int(W * 0.085))
            kd.ellipse([W // 2 - r_in, by - r_in * 1.6, W // 2 + r_in, by + r_in * 1.6],
                       fill=(255, 252, 222, 255))
        im = Image.alpha_composite(im, core)

    gd = ImageDraw.Draw(im)
    gd.line([(gx0 + 2 * ss, gy0 + rad), (gx0 + 2 * ss, gy1 - 4 * ss)],
            fill=(230, 240, 250, 100), width=max(1, ss))
    brass = build_brass_collar(W, H, int(H * 0.84), int(H * 0.96), W * 0.36, W * 0.42, 0.95)
    im = Image.alpha_composite(im, brass)
    return im.resize((target_w, target_h), Image.Resampling.LANCZOS).convert("RGB")


def make_walnut_plinth(w: int, h: int, tube_centers_x: list[int], y_top: int, y_bot: int) -> Image.Image:
    arr = np.zeros((h, w, 4), dtype=np.uint8)
    yy, xx = np.mgrid[0:h, 0:w]
    x0, x1 = 10, w - 10
    inside = (yy >= y_top) & (yy <= y_bot) & (xx >= x0) & (xx <= x1)
    ty = np.clip((yy - y_top) / max(1.0, float(y_bot - y_top)), 0.0, 1.0)

    grain = (
        0.5 + 0.25 * np.sin(yy * 0.65 + 2.5 * np.sin(xx * 0.025))
        + 0.15 * np.sin(yy * 1.7 + xx * 0.04)
        + 0.10 * np.cos(xx * 0.012 + yy * 0.3)
    )
    deck = np.where(ty < 0.32, 1.18 - 0.3 * (ty / 0.32), 0.72 - 0.26 * ((ty - 0.32) / 0.68))
    r = (68 + 34 * grain) * deck
    g = (34 + 18 * grain) * deck
    b = (16 + 8 * grain) * deck

    for cx in tube_centers_x:
        dist_x = (xx - cx) / 36.0
        dist_y = (ty - 0.18) / 0.24
        glow_pool = np.exp(-(dist_x ** 2 + dist_y ** 2))
        shadow = np.exp(-((xx - cx) / 26.0) ** 2 - ((ty - 0.05) / 0.07) ** 2)
        r = r * (1.0 - 0.45 * shadow) + 64 * glow_pool
        g = g * (1.0 - 0.45 * shadow) + 24 * glow_pool
        b = b * (1.0 - 0.45 * shadow)

    bevel = (yy == y_top + int((y_bot - y_top) * 0.32)) & (xx >= x0 + 2) & (xx <= x1 - 2)
    r = np.where(bevel, np.minimum(255, r * 1.25), r)
    g = np.where(bevel, np.minimum(255, g * 1.25), g)
    b = np.where(bevel, np.minimum(255, b * 1.25), b)

    arr[..., 0] = np.where(inside, np.clip(r, 0, 255), 0).astype(np.uint8)
    arr[..., 1] = np.where(inside, np.clip(g, 0, 255), 0).astype(np.uint8)
    arr[..., 2] = np.where(inside, np.clip(b, 0, 255), 0).astype(np.uint8)
    arr[..., 3] = np.where(inside, 255, 0).astype(np.uint8)
    return Image.fromarray(arr, mode="RGBA")


def make_nixie_bg() -> Image.Image:
    base = Image.new("RGBA", (480, 272), (*BG_STUDIO, 255))
    plinth = make_walnut_plinth(480, 272, [x + TUBE_W // 2 for x in TUBE_XS], 188, 211)
    base = Image.alpha_composite(base, plinth).convert("RGB")
    return base


def draw_preview_chrome(im: Image.Image) -> None:
    d = ImageDraw.Draw(im)
    f13b = ImageFont.truetype(r"C:\Windows\Fonts\segoeuib.ttf", 13)
    f12b = ImageFont.truetype(r"C:\Windows\Fonts\segoeuib.ttf", 12)
    f12 = ImageFont.truetype(r"C:\Windows\Fonts\segoeui.ttf", 12)
    f11b = ImageFont.truetype(r"C:\Windows\Fonts\segoeuib.ttf", 11)
    f14b = ImageFont.truetype(r"C:\Windows\Fonts\segoeuib.ttf", 14)

    d.rectangle([0, 0, 480, 28], fill=(18, 25, 38))
    d.line([0, 28, 480, 28], fill=(44, 58, 84))
    d.ellipse([10, 10, 18, 18], fill=(45, 210, 100))
    d.text((24, 14), "DeskHub", font=f13b, fill=(245, 247, 250), anchor="lm")
    d.rounded_rectangle([346, 4, 388, 24], radius=5, fill=(42, 26, 74), outline=(168, 112, 255))
    d.text((367, 14), "AI", font=f12b, fill=(36, 230, 255), anchor="mm")
    d.rounded_rectangle([394, 4, 472, 24], radius=5, fill=(24, 33, 50), outline=(44, 58, 84))
    d.text((433, 14), "Nixie", font=f11b, fill=(56, 147, 255), anchor="mm")

    d.rounded_rectangle([10, 213, 470, 237], radius=5, fill=(20, 13, 10), outline=(74, 42, 22))
    d.text((22, 225), "11 Ara 2026 • Cuma", font=f12, fill=(242, 226, 204), anchor="lm")
    d.rounded_rectangle([344, 216, 400, 234], radius=4, fill=(36, 22, 16), outline=(92, 54, 28))
    d.text((372, 225), "Gece", font=f11b, fill=(36, 230, 255), anchor="mm")
    d.text((460, 225), "12°C", font=f14b, fill=(255, 160, 48), anchor="rm")

    tabs = ["Saat", "Hava", "Piyasa", "Haber", "Radyo", "Menü"]
    d.rectangle([0, 240, 480, 272], fill=(18, 25, 38))
    d.line([0, 240, 480, 240], fill=(44, 58, 84))
    for i, lbl in enumerate(tabs):
        x0, x1 = i * 80, (i + 1) * 80
        if i > 0:
            d.line([x0, 244, x0, 268], fill=(44, 58, 84))
        if i == 0:
            d.rectangle([x0 + 3, 240, x1 - 3, 242], fill=(255, 164, 0))
            d.rounded_rectangle([x0 + 4, 244, x1 - 4, 268], radius=5, fill=(56, 147, 255))
            d.text((x0 + 40, 256), lbl, font=f12b, fill=(11, 15, 23), anchor="mm")
        else:
            d.text((x0 + 40, 256), lbl, font=f12, fill=(148, 163, 184), anchor="mm")


def main():
    print("Generating 14_nixie_bg.png...")
    bg = make_nixie_bg()
    bg.save(OUT_PICS / "14_nixie_bg.png", optimize=True)

    f_bases = [15, 40, 50, 60]
    tubes_f = [[None] * 10 for _ in range(4)]
    for ph in range(4):
        print(f"Rendering 10 IN-18 Nixie tubes for plasma phase f{ph}...")
        for dig in range(10):
            im = render_nixie_tube(dig, TUBE_W, TUBE_H, flicker_phase=ph, ss=3)
            tubes_f[ph][dig] = im
            fname = f"{f_bases[ph] + dig:02d}_nixie_{dig}_f{ph}.png"
            im.save(OUT_PICS / fname, optimize=True)

    print("Rendering INS-1 colon tubes (70..74)...")
    colons = []
    for ph in range(4):
        cim = render_colon_tube(COLON_W, COLON_H, flicker_phase=ph, on=True, ss=3)
        colons.append(cim)
        cim.save(OUT_PICS / f"{70 + ph:02d}_nixie_colon_f{ph}.png", optimize=True)
    coff = render_colon_tube(COLON_W, COLON_H, flicker_phase=0, on=False, ss=3)
    coff.save(OUT_PICS / "74_nixie_colon_off.png", optimize=True)

    # Compose 480x272 hot-plasma preview frame
    prev = bg.copy()
    for tx, dig, ph in zip(TUBE_XS, [1, 9, 1, 6], [1, 0, 3, 1]):
        prev.paste(tubes_f[ph][dig], (tx, TUBE_Y))
    prev.paste(colons[1], (COLON_X, COLON_Y))
    # Restore bottom plinth seam over collar base cleanly
    pl = make_walnut_plinth(480, 272, [x + TUBE_W // 2 for x in TUBE_XS], 190, 211)
    prev = Image.alpha_composite(prev.convert("RGBA"), pl).convert("RGB")
    draw_preview_chrome(prev)
    prev.save(OUT_DOCS / "nixie_4tube_hot_preview.png", optimize=True)
    OUT_BRAIN_PREVIEW.parent.mkdir(parents=True, exist_ok=True)
    prev.save(OUT_BRAIN_PREVIEW, optimize=True)

    total_bytes = sum(p.stat().st_size for p in OUT_PICS.glob("*.png"))
    nixie_bytes = sum(p.stat().st_size for p in OUT_PICS.glob("*nixie*.png"))
    print(f"Done! Total pics: {len(list(OUT_PICS.glob('*.png')))} files, "
          f"all={total_bytes/1024:.1f} KB, nixie={nixie_bytes/1024:.1f} KB")


if __name__ == "__main__":
    main()
