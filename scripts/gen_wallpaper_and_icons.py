#!/usr/bin/env python3
"""Generate SharkyBootWallpaper.h (1524x1016 baseline JPEG) and crisp 64x64 mono AA icons
in SharkyBootMenuIcons.h, plus a pixel-accurate 3048x2032 UI mockup preview."""
import io
import math
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(r"C:\Windows11轻松设置\豆包生成\uefi_apple_work")
WALLPAPER_SRC = Path(r"C:\Users\Administrator\Desktop\新建文件夹\系统切换.jpg")
OUT_WALLPAPER_H = ROOT / "Include" / "SharkyBootWallpaper.h"
OUT_ICONS_H = ROOT / "Include" / "SharkyBootMenuIcons.h"
OUT_PREVIEW = ROOT / "out_local" / "preview_3048x2032.png"


def fmt_c_u8(name: str, data: bytes) -> str:
    lines = [f"static const sharky_u8 {name}[{len(data)}] = {{"]
    for i in range(0, len(data), 16):
        lines.append("  " + ", ".join(f"0x{b:02X}u" for b in data[i:i + 16]) + ",")
    lines.append("};")
    return "\n".join(lines)


def generate_wallpaper_header() -> Image.Image:
    im = Image.open(WALLPAPER_SRC).convert("RGB")
    tw, th = 1524, 1016
    # Center-crop to exact 3:2 aspect ratio
    sw, sh = im.size
    target_ratio = tw / th
    src_ratio = sw / sh
    if src_ratio > target_ratio:
        nw = int(round(sh * target_ratio))
        x0 = (sw - nw) // 2
        im = im.crop((x0, 0, x0 + nw, sh))
    elif src_ratio < target_ratio:
        nh = int(round(sw / target_ratio))
        y0 = (sh - nh) // 2
        im = im.crop((0, y0, sw, y0 + nh))
    im = im.resize((tw, th), Image.Resampling.LANCZOS)

    # Encode as Baseline 4:2:0 JPEG (progressive=False, subsampling=2)
    buf = io.BytesIO()
    im.save(buf, format="JPEG", quality=78, optimize=True, progressive=False, subsampling=2)
    jpg_bytes = buf.getvalue()

    header = (
        "// SPDX-License-Identifier: MIT\n"
        "// Auto-generated embedded 1524x1016 Baseline 4:2:0 JPEG wallpaper for System OS77.\n"
        "#ifndef SHARKY_BOOT_WALLPAPER_H\n"
        "#define SHARKY_BOOT_WALLPAPER_H\n\n"
        f"#define SHARKY_WALLPAPER_WIDTH   {tw}u\n"
        f"#define SHARKY_WALLPAPER_HEIGHT  {th}u\n"
        f"#define SHARKY_WALLPAPER_BYTES   {len(jpg_bytes)}u\n\n"
        + fmt_c_u8("gSharkyWallpaperJpeg", jpg_bytes)
        + "\n\n#endif /* SHARKY_BOOT_WALLPAPER_H */\n"
    )
    OUT_WALLPAPER_H.write_text(header, encoding="utf-8")
    print(f"[OK] Wallpaper: {tw}x{th} baseline JPEG = {len(jpg_bytes)} bytes ({len(jpg_bytes)/1024:.1f} KB)")
    return Image.open(io.BytesIO(jpg_bytes)).convert("RGB")


def render_aa_mask(size: int, draw_fn) -> Image.Image:
    ss = 4
    big = Image.new("L", (size * ss, size * ss), 0)
    d = ImageDraw.Draw(big)
    draw_fn(d, size * ss)
    return big.resize((size, size), Image.Resampling.LANCZOS)


def draw_windows(d: ImageDraw.ImageDraw, s: int):
    # Clean Windows 11 four-pane rounded grid
    pad = int(s * 0.16)
    gap = int(s * 0.065)
    cell = (s - 2 * pad - gap) // 2
    r = max(2, int(s * 0.04))
    for gy in range(2):
        for gx in range(2):
            x0 = pad + gx * (cell + gap)
            y0 = pad + gy * (cell + gap)
            d.rounded_rectangle([x0, y0, x0 + cell, y0 + cell], radius=r, fill=255)


def draw_apple(d: ImageDraw.ImageDraw, s: int):
    # Classic Apple silhouette drawn cleanly with supersampled ellipses & bite cutout
    cx = s * 0.50
    # Main body (two slightly overlapping vertical ovals + lower taper)
    # Left lobe
    d.ellipse([s * 0.19, s * 0.30, s * 0.56, s * 0.84], fill=255)
    # Right lobe
    d.ellipse([s * 0.44, s * 0.30, s * 0.81, s * 0.84], fill=255)
    # Center fill
    d.polygon([
        (s * 0.32, s * 0.34), (s * 0.68, s * 0.34),
        (s * 0.76, s * 0.68), (s * 0.63, s * 0.86),
        (s * 0.50, s * 0.82), (s * 0.37, s * 0.86),
        (s * 0.24, s * 0.68)
    ], fill=255)
    # Bottom dimple cutout
    d.ellipse([s * 0.41, s * 0.79, s * 0.59, s * 0.93], fill=0)
    # Top dimple cutout
    d.ellipse([s * 0.42, s * 0.23, s * 0.58, s * 0.36], fill=0)
    # Right bite cutout
    d.ellipse([s * 0.68, s * 0.38, s * 0.96, s * 0.68], fill=0)
    # Leaf (tilted oval)
    leaf = Image.new("L", (s, s), 0)
    ld = ImageDraw.Draw(leaf)
    ld.ellipse([s * 0.46, s * 0.09, s * 0.63, s * 0.30], fill=255)
    leaf = leaf.rotate(-28, center=(s * 0.52, s * 0.22), resample=Image.Resampling.BICUBIC)
    # Composite leaf onto d's image
    base_img = d._image
    base_img.paste(255, (0, 0), leaf)


def draw_hyperos(d: ImageDraw.ImageDraw, s: int):
    # Clean Xiaomi / HyperOS rounded squircle with stylized 'M' / orbit ring
    pad = int(s * 0.14)
    w = int(s * 0.09)
    d.rounded_rectangle([pad, pad, s - pad, s - pad], radius=int(s * 0.24), outline=255, width=w)
    # Inner Mi-style vertical bars + arch
    x1 = int(s * 0.31)
    x2 = int(s * 0.53)
    x3 = int(s * 0.66)
    yt = int(s * 0.35)
    yb = int(s * 0.66)
    bw = int(s * 0.075)
    d.rounded_rectangle([x1, yt, x1 + bw, yb], radius=bw // 2, fill=255)
    d.rounded_rectangle([x1, yt, x2 + bw, yt + bw], radius=bw // 2, fill=255)
    d.rounded_rectangle([x2, yt, x2 + bw, yb], radius=bw // 2, fill=255)
    d.rounded_rectangle([x3, yt, x3 + bw, yb], radius=bw // 2, fill=255)


def draw_linux(d: ImageDraw.ImageDraw, s: int):
    # Terminal prompt box >_
    pad = int(s * 0.15)
    w = int(s * 0.08)
    d.rounded_rectangle([pad, int(s * 0.20), s - pad, int(s * 0.80)], radius=int(s * 0.12), outline=255, width=w)
    # '>'
    d.line([(s * 0.30, s * 0.39), (s * 0.44, s * 0.50), (s * 0.30, s * 0.61)], fill=255, width=w, joint="curve")
    # '_'
    d.line([(s * 0.50, s * 0.60), (s * 0.68, s * 0.60)], fill=255, width=w)


def draw_recovery(d: ImageDraw.ImageDraw, s: int):
    # Circular refresh / recovery arrow
    pad = int(s * 0.18)
    w = int(s * 0.095)
    d.arc([pad, pad, s - pad, s - pad], start=40, end=330, fill=255, width=w)
    # Arrowhead at ~330 deg
    ax, ay = s * 0.77, s * 0.33
    d.polygon([(ax + s * 0.06, ay + s * 0.05), (ax - s * 0.11, ay + s * 0.02), (ax + s * 0.02, ay - s * 0.12)], fill=255)


def draw_fastboot(d: ImageDraw.ImageDraw, s: int):
    # Crisp lightning bolt
    d.polygon([
        (s * 0.55, s * 0.12),
        (s * 0.26, s * 0.54),
        (s * 0.48, s * 0.54),
        (s * 0.42, s * 0.88),
        (s * 0.74, s * 0.44),
        (s * 0.52, s * 0.44),
    ], fill=255)


def draw_gear(d: ImageDraw.ImageDraw, s: int):
    # Clean 8-tooth settings gear (matching reference bottom-right icon)
    cx = cy = s * 0.5
    r_outer = s * 0.38
    r_inner = s * 0.27
    r_hole = s * 0.14
    teeth = 8
    pts = []
    for i in range(teeth * 4):
        ang = (2.0 * math.pi * i) / (teeth * 4) - math.pi / 2.0
        phase = i % 4
        r = r_outer if phase in (1, 2) else r_inner
        pts.append((cx + r * math.cos(ang), cy + r * math.sin(ang)))
    d.polygon(pts, fill=255)
    d.ellipse([cx - r_hole, cy - r_hole, cx + r_hole, cy + r_hole], fill=0)


def draw_chevron(d: ImageDraw.ImageDraw, s: int):
    w = max(4, int(s * 0.10))
    d.line([(s * 0.34, s * 0.22), (s * 0.64, s * 0.50), (s * 0.34, s * 0.78)], fill=255, width=w, joint="curve")


def draw_back(d: ImageDraw.ImageDraw, s: int):
    w = max(4, int(s * 0.10))
    d.line([(s * 0.64, s * 0.22), (s * 0.34, s * 0.50), (s * 0.64, s * 0.78)], fill=255, width=w, joint="curve")


def rle_encode_alpha(raw: bytes) -> bytes:
    """PackBits RLE for 8-bit alpha mask."""
    res = bytearray()
    n = len(raw)
    i = 0
    while i < n:
        v = raw[i]
        j = i + 1
        while j < n and raw[j] == v and (j - i) < 128:
            j += 1
        rl = j - i
        if rl >= 3:
            res.append(0x80 | (rl - 1))
            res.append(v)
            i = j
        else:
            s = i
            i += rl
            while i < n and (i - s) < 128:
                k = i + 1
                while k < n and raw[k] == raw[i] and (k - i) < 3:
                    k += 1
                if (k - i) >= 3:
                    break
                i += 1
            res.append((i - s) - 1)
            res.extend(raw[s:i])
    return bytes(res)


def generate_icons_header():
    icon_specs = [
        ("Windows",  64, draw_windows),
        ("Macos",    64, draw_apple),
        ("Android",  64, draw_hyperos),
        ("Linux",    64, draw_linux),
        ("Recovery", 64, draw_recovery),
        ("Fastboot", 64, draw_fastboot),
        ("Gear",     64, draw_gear),
        ("Chevron",  48, draw_chevron),
        ("Back",     48, draw_back),
    ]
    parts = [
        "// SPDX-License-Identifier: MIT",
        "// Auto-generated 4x supersampled 8-bit anti-aliased mono icons for System OS77 Glass UI.",
        "#ifndef SHARKY_BOOT_MENU_ICONS_H",
        "#define SHARKY_BOOT_MENU_ICONS_H",
        "",
        "typedef struct {",
        "  sharky_u16       Width;",
        "  sharky_u16       Height;",
        "  sharky_u32       DataSize;",
        "  const sharky_u8 *Data;",
        "} SHARKY_MONO_ICON;",
        "",
    ]
    rendered = {}
    total_bytes = 0
    for name, sz, fn in icon_specs:
        mask = render_aa_mask(sz, fn)
        rendered[name] = mask
        enc = rle_encode_alpha(mask.tobytes())
        total_bytes += len(enc)
        parts.append(fmt_c_u8(f"gSharkyMonoIconData{name}", enc))
        parts.append(f"static const SHARKY_MONO_ICON gSharkyMonoIcon{name} = {{ {sz}u, {sz}u, {len(enc)}u, gSharkyMonoIconData{name} }};")
        parts.append("")
    parts.append("#endif /* SHARKY_BOOT_MENU_ICONS_H */\n")
    OUT_ICONS_H.write_text("\n".join(parts), encoding="utf-8")
    print(f"[OK] Icons: {len(icon_specs)} mono AA icons = {total_bytes} bytes ({total_bytes/1024:.1f} KB)")
    return rendered


def render_preview(wp_small: Image.Image, icons: dict):
    W, H = 3048, 2032
    bg = wp_small.resize((W, H), Image.Resampling.BILINEAR).convert("RGBA")

    # Subtle vignette for legibility (top + bottom-left)
    vig = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    vd = ImageDraw.Draw(vig)
    for y in range(280):
        a = int(68 * (1.0 - y / 280.0))
        vd.line([(0, y), (W, y)], fill=(8, 10, 16, a))
    for y in range(H - 520, H):
        a = int(85 * ((y - (H - 520)) / 520.0))
        vd.line([(0, y), (W, y)], fill=(8, 10, 16, a))
    bg = Image.alpha_composite(bg, vig)

    def draw_glass_rect(base: Image.Image, box, radius: int, tint_rgba, border_rgba, blur_r=26):
        x0, y0, x1, y1 = box
        crop = base.crop((x0, y0, x1, y1)).filter(ImageFilter.GaussianBlur(radius=blur_r))
        tint = Image.new("RGBA", crop.size, tint_rgba)
        glass = Image.alpha_composite(crop, tint)
        mask = Image.new("L", crop.size, 0)
        ImageDraw.Draw(mask).rounded_rectangle([0, 0, crop.size[0] - 1, crop.size[1] - 1], radius=radius, fill=255)
        base.paste(glass, (x0, y0), mask)
        ov = Image.new("RGBA", base.size, (0, 0, 0, 0))
        ImageDraw.Draw(ov).rounded_rectangle(box, radius=radius, outline=border_rgba, width=3)
        return Image.alpha_composite(base, ov)

    # 1. Top-left title: System OS 77
    try:
        f_title = ImageFont.truetype(r"C:\Windows\Fonts\segoeuib.ttf", 104)
        f_num = ImageFont.truetype(r"C:\Windows\Fonts\georgiaz.ttf", 132)
        f_pill = ImageFont.truetype(r"C:\Windows\Fonts\seguisb.ttf", 38)
        f_item = ImageFont.truetype(r"C:\Windows\Fonts\seguisb.ttf", 48)
    except Exception:
        f_title = f_num = f_pill = f_item = ImageFont.load_default()

    ov = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    od = ImageDraw.Draw(ov)
    tx, ty = 110, 74
    od.text((tx + 3, ty + 4), "System OS ", font=f_title, fill=(0, 0, 0, 120))
    od.text((tx, ty), "System OS ", font=f_title, fill=(255, 255, 255, 250))
    w_main = int(od.textlength("System OS ", font=f_title))
    od.text((tx + w_main + 3, ty - 14 + 4), "77", font=f_num, fill=(0, 0, 0, 120))
    od.text((tx + w_main, ty - 14), "77", font=f_num, fill=(255, 255, 255, 255))
    bg = Image.alpha_composite(bg, ov)

    # 2. Top-right device info pill
    pill_text = "Xiaomi Pad 6S Pro  |  12 GB"
    tw_p = int(ImageDraw.Draw(bg).textlength(pill_text, font=f_pill))
    pw, ph = tw_p + 76, 86
    px0, py0 = W - 110 - pw, 84
    bg = draw_glass_rect(bg, (px0, py0, px0 + pw, py0 + ph), ph // 2, (18, 22, 32, 138), (255, 255, 255, 64), blur_r=22)
    ov = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    ImageDraw.Draw(ov).text((px0 + 38, py0 + 21), pill_text, font=f_pill, fill=(242, 245, 250, 235))
    bg = Image.alpha_composite(bg, ov)

    # 3. Bottom-left glass OS card container (matching Luo Boot layout)
    items = [
        ("Windows", "Windows 11"),
        ("Macos",   "macOS 27.3"),
        ("Android", "HyperOS"),
    ]
    sel = 0
    pad_x, pad_y = 24, 24
    row_h, row_gap = 122, 14
    card_w = 880
    card_h = pad_y * 2 + len(items) * row_h + (len(items) - 1) * row_gap
    cx0, cy0 = 110, H - 110 - card_h
    bg = draw_glass_rect(bg, (cx0, cy0, cx0 + card_w, cy0 + card_h), 46, (16, 18, 28, 138), (255, 255, 255, 72), blur_r=28)

    # Selected row glass highlight
    sy0 = cy0 + pad_y + sel * (row_h + row_gap)
    bg = draw_glass_rect(
        bg,
        (cx0 + pad_x, sy0, cx0 + card_w - pad_x, sy0 + row_h),
        30,
        (255, 255, 255, 44),
        (255, 255, 255, 96),
        blur_r=10,
    )

    ov = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    od = ImageDraw.Draw(ov)
    for idx, (ik, lbl) in enumerate(items):
        ry0 = cy0 + pad_y + idx * (row_h + row_gap)
        rcy = ry0 + row_h // 2
        is_sel = (idx == sel)
        alpha = 250 if is_sel else 195
        ic = icons[ik]
        ic_img = Image.new("RGBA", ic.size, (255, 255, 255, 0))
        ic_img.putalpha(ic.point(lambda p: (p * alpha) // 255))
        ov.alpha_composite(ic_img, (cx0 + pad_x + 34, rcy - ic.height // 2))
        od.text((cx0 + pad_x + 126, rcy - 28), lbl, font=f_item, fill=(255, 255, 255, alpha))
        if is_sel:
            ch = icons["Chevron"]
            ch_img = Image.new("RGBA", ch.size, (255, 255, 255, 0))
            ch_img.putalpha(ch.point(lambda p: (p * 235) // 255))
            ov.alpha_composite(ch_img, (cx0 + card_w - pad_x - 34 - ch.width, rcy - ch.height // 2))
    bg = Image.alpha_composite(bg, ov)

    # 4. Bottom-right circular gear button (Tools: Recovery / Fastboot)
    gd = 124
    gx0, gy0 = W - 110 - gd, H - 110 - gd
    bg = draw_glass_rect(bg, (gx0, gy0, gx0 + gd, gy0 + gd), gd // 2, (16, 18, 28, 138), (255, 255, 255, 72), blur_r=22)
    ov = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    gi = icons["Gear"]
    gi_img = Image.new("RGBA", gi.size, (255, 255, 255, 0))
    gi_img.putalpha(gi.point(lambda p: (p * 235) // 255))
    ov.alpha_composite(gi_img, (gx0 + (gd - gi.width) // 2, gy0 + (gd - gi.height) // 2))
    bg = Image.alpha_composite(bg, ov)

    OUT_PREVIEW.parent.mkdir(parents=True, exist_ok=True)
    # Save a half-res PNG (1524x1016) for fast viewing + full 3048x2032
    bg.convert("RGB").save(OUT_PREVIEW, format="PNG")
    bg.resize((1524, 1016), Image.Resampling.LANCZOS).convert("RGB").save(
        OUT_PREVIEW.with_name("preview_1524x1016.jpg"), format="JPEG", quality=92
    )
    print(f"[OK] Saved preview: {OUT_PREVIEW}")


def render_settings_preview(wp_small: Image.Image, icons: dict):
    W, H = 3048, 2032
    bg = wp_small.resize((W, H), Image.Resampling.BILINEAR).convert("RGBA")

    vig = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    vd = ImageDraw.Draw(vig)
    for y in range(280):
        a = int(68 * (1.0 - y / 280.0))
        vd.line([(0, y), (W, y)], fill=(8, 10, 16, a))
    for y in range(H - 520, H):
        a = int(85 * ((y - (H - 520)) / 520.0))
        vd.line([(0, y), (W, y)], fill=(8, 10, 16, a))
    bg = Image.alpha_composite(bg, vig)

    def draw_glass_rect(base: Image.Image, box, radius: int, tint_rgba, border_rgba, blur_r=26):
        x0, y0, x1, y1 = box
        crop = base.crop((x0, y0, x1, y1)).filter(ImageFilter.GaussianBlur(radius=blur_r))
        tint = Image.new("RGBA", crop.size, tint_rgba)
        glass = Image.alpha_composite(crop, tint)
        mask = Image.new("L", crop.size, 0)
        ImageDraw.Draw(mask).rounded_rectangle([0, 0, crop.size[0] - 1, crop.size[1] - 1], radius=radius, fill=255)
        base.paste(glass, (x0, y0), mask)
        ov = Image.new("RGBA", base.size, (0, 0, 0, 0))
        ImageDraw.Draw(ov).rounded_rectangle(box, radius=radius, outline=border_rgba, width=3)
        return Image.alpha_composite(base, ov)

    try:
        f_title = ImageFont.truetype(r"C:\Windows\Fonts\segoeuib.ttf", 104)
        f_num = ImageFont.truetype(r"C:\Windows\Fonts\georgiaz.ttf", 132)
        f_pill = ImageFont.truetype(r"C:\Windows\Fonts\seguisb.ttf", 38)
        f_item = ImageFont.truetype(r"C:\Windows\Fonts\seguisb.ttf", 48)
    except Exception:
        f_title = f_num = f_pill = f_item = ImageFont.load_default()

    # 1. Top-left title
    ov = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    od = ImageDraw.Draw(ov)
    tx, ty = 110, 74
    od.text((tx + 3, ty + 4), "System OS ", font=f_title, fill=(0, 0, 0, 120))
    od.text((tx, ty), "System OS ", font=f_title, fill=(255, 255, 255, 250))
    w_main = int(od.textlength("System OS ", font=f_title))
    od.text((tx + w_main + 3, ty - 14 + 4), "77", font=f_num, fill=(0, 0, 0, 120))
    od.text((tx + w_main, ty - 14), "77", font=f_num, fill=(255, 255, 255, 255))
    bg = Image.alpha_composite(bg, ov)

    # 2. Top-right pill
    pill_text = "Xiaomi Pad 6S Pro  |  12 GB"
    tw_p = int(ImageDraw.Draw(bg).textlength(pill_text, font=f_pill))
    pw, ph = tw_p + 76, 86
    px0, py0 = W - 110 - pw, 84
    bg = draw_glass_rect(bg, (px0, py0, px0 + pw, py0 + ph), ph // 2, (18, 22, 32, 138), (255, 255, 255, 64), blur_r=22)
    ov = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    ImageDraw.Draw(ov).text((px0 + 38, py0 + 21), pill_text, font=f_pill, fill=(242, 245, 250, 235))
    bg = Image.alpha_composite(bg, ov)

    # 3. Bottom-left glass OS card UNCHANGED (stays clean on the left!)
    items = [
        ("Windows", "Windows 11"),
        ("Macos",   "macOS 27.3"),
        ("Android", "HyperOS"),
    ]
    sel = 0
    pad_x, pad_y = 24, 24
    row_h, row_gap = 122, 14
    card_w = 880
    card_h = pad_y * 2 + len(items) * row_h + (len(items) - 1) * row_gap
    cx0, cy0 = 110, H - 110 - card_h
    bg = draw_glass_rect(bg, (cx0, cy0, cx0 + card_w, cy0 + card_h), 46, (16, 18, 28, 138), (255, 255, 255, 72), blur_r=28)

    sy0 = cy0 + pad_y + sel * (row_h + row_gap)
    bg = draw_glass_rect(
        bg,
        (cx0 + pad_x, sy0, cx0 + card_w - pad_x, sy0 + row_h),
        30,
        (255, 255, 255, 44),
        (255, 255, 255, 96),
        blur_r=10,
    )

    ov = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    od = ImageDraw.Draw(ov)
    for idx, (ik, lbl) in enumerate(items):
        ry0 = cy0 + pad_y + idx * (row_h + row_gap)
        rcy = ry0 + row_h // 2
        is_sel = (idx == sel)
        alpha = 250 if is_sel else 195
        ic = icons[ik]
        ic_img = Image.new("RGBA", ic.size, (255, 255, 255, 0))
        ic_img.putalpha(ic.point(lambda p: (p * alpha) // 255))
        ov.alpha_composite(ic_img, (cx0 + pad_x + 34, rcy - ic.height // 2))
        od.text((cx0 + pad_x + 126, rcy - 28), lbl, font=f_item, fill=(255, 255, 255, alpha))
        if is_sel:
            ch = icons["Chevron"]
            ch_img = Image.new("RGBA", ch.size, (255, 255, 255, 0))
            ch_img.putalpha(ch.point(lambda p: (p * 235) // 255))
            ov.alpha_composite(ch_img, (cx0 + card_w - pad_x - 34 - ch.width, rcy - ch.height // 2))
    bg = Image.alpha_composite(bg, ov)

    # 4. Bottom-right gear button (ACTIVE + rotated 45 deg) + Radial Fan-Out 2 Glass Options!
    gd = 124
    gx0, gy0 = W - 110 - gd, H - 110 - gd
    gcx, gcy = gx0 + gd // 2, gy0 + gd // 2

    # Two radial glass pills arranged in a graceful quarter-circle arc around the gear:
    #   - Fastboot: upper arc (~102 deg from +X, above & slightly left of gear)
    #   - Recovery: left-upper arc (~160 deg from +X, left & slightly above gear)
    fan_items = [
        ("Fastboot", "Fastboot", (W - 110 - 306, gy0 - 156, W - 110, gy0 - 52), True),
        ("Recovery", "Recovery", (gx0 - 344, gy0 - 36, gx0 - 38, gy0 + 68), False),
    ]
    for ik, lbl, box, is_hl in fan_items:
        x0, y0, x1, y1 = box
        rad = (y1 - y0) // 2
        tint = (255, 255, 255, 58) if is_hl else (18, 22, 32, 148)
        bdr = (255, 255, 255, 138) if is_hl else (255, 255, 255, 86)
        bg = draw_glass_rect(bg, box, rad, tint, bdr, blur_r=24)

    ov = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    od = ImageDraw.Draw(ov)
    for ik, lbl, box, is_hl in fan_items:
        x0, y0, x1, y1 = box
        rcy = (y0 + y1) // 2
        ic = icons[ik].resize((50, 50), Image.Resampling.LANCZOS)
        ic_img = Image.new("RGBA", ic.size, (255, 255, 255, 0))
        ic_img.putalpha(ic.point(lambda p: (p * (255 if is_hl else 225)) // 255))
        ov.alpha_composite(ic_img, (x0 + 30, rcy - ic.height // 2))
        od.text((x0 + 96, rcy - 24), lbl, font=f_pill, fill=(255, 255, 255, 255 if is_hl else 230))
    bg = Image.alpha_composite(bg, ov)

    # Gear button highlighted & rotated 45 deg to signal open state
    bg = draw_glass_rect(bg, (gx0, gy0, gx0 + gd, gy0 + gd), gd // 2, (255, 255, 255, 64), (255, 255, 255, 168), blur_r=22)
    ov = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    gi = icons["Gear"].rotate(-45, resample=Image.Resampling.BICUBIC)
    gi_img = Image.new("RGBA", gi.size, (255, 255, 255, 0))
    gi_img.putalpha(gi.point(lambda p: (p * 255) // 255))
    ov.alpha_composite(gi_img, (gx0 + (gd - gi.width) // 2, gy0 + (gd - gi.height) // 2))
    bg = Image.alpha_composite(bg, ov)

    out_s = OUT_PREVIEW.with_name("preview_settings_1524x1016.jpg")
    bg.resize((1524, 1016), Image.Resampling.LANCZOS).convert("RGB").save(out_s, format="JPEG", quality=92)
    print(f"[OK] Saved settings preview: {out_s}")


def generate_touch_assets():
    fw_src = Path(r"C:\Windows11轻松设置\豆包生成\UniXNU-sheng\firmware\novatek\novatek_nt36532_n81a_fw_csot.bin")
    fw_out = ROOT / "Include" / "ShengTouchFw.h"
    fw_bytes = fw_src.read_bytes()
    hdr = (
        "// SPDX-License-Identifier: MIT\n"
        "// Auto-generated embedded NT36532E touch firmware (novatek_nt36532_n81a_fw_csot.bin).\n"
        "#ifndef SHENG_TOUCH_FW_H\n"
        "#define SHENG_TOUCH_FW_H\n\n"
        f"#define SHENG_TOUCH_FW_BYTES {len(fw_bytes)}u\n\n"
        + fmt_c_u8("gShengTouchFw", fw_bytes).replace("sharky_u8", "uint8_t")
        + "\n\n#endif /* SHENG_TOUCH_FW_H */\n"
    )
    fw_out.write_text(hdr, encoding="utf-8")
    print(f"[OK] Touch FW header: {len(fw_bytes)} bytes ({len(fw_bytes)/1024:.1f} KB)")

    touch_dir = ROOT / "Include" / "Touch"
    touch_dir.mkdir(parents=True, exist_ok=True)
    srcs = [
        Path(r"C:\Windows11轻松设置\豆包生成\UniXNU-sheng\package\TouchBoard.h"),
        ROOT / "third_party" / "QcomGeniSpi" / "GeniSpi.h",
        ROOT / "third_party" / "QcomGeniSpi" / "GeniSpi.c",
        ROOT / "third_party" / "ShengNovatekTouch" / "NvtProtocol.h",
        ROOT / "third_party" / "ShengNovatekTouch" / "NvtProtocol.c",
        ROOT / "third_party" / "ShengNovatekTouch" / "NvtTouchCore.h",
        ROOT / "third_party" / "ShengNovatekTouch" / "NvtTouchCore.c",
    ]
    for src in srcs:
        txt = src.read_text(encoding="utf-8")
        txt = txt.replace("#include <stdint.h>", '#include "../ShengTouchShim.h"')
        txt = txt.replace("#include <stddef.h>", "/* stddef via ShengTouchShim.h */")
        txt = txt.replace("#include <string.h>", "/* string via ShengTouchShim.h */")
        (touch_dir / src.name).write_text(txt, encoding="utf-8")
    print(f"[OK] Adapted {len(srcs)} UEFI touch source files into {touch_dir}")


if __name__ == "__main__":
    wp = generate_wallpaper_header()
    icons = generate_icons_header()
    render_preview(wp, icons)
    render_settings_preview(wp, icons)
    generate_touch_assets()
