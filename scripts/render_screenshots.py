#!/usr/bin/env python3
"""
Pixel-accurate 240x135 M5Stack Cardputer-Adv UI simulator for Mini-QMX-ADV (v1.3.0.2).
Uses the exact RGB565 palette, Classic (WSJT-X) waterfall colormap, layout coordinates,
and 6x8 bitmap font metrics from src/config.h and src/ui_display.cpp, then upscales 3x
(720x405) with crisp nearest-neighbor pixels for GitHub README documentation.
Zero third-party dependencies (stdlib only: math, os, random, struct, zlib).
"""

import math
import os
import random
import struct
import zlib

W, H = 240, 135
SCALE = 3


def rgb565_to_rgb(c):
    r = ((c >> 11) & 0x1F) * 255 // 31
    g = ((c >> 5) & 0x3F) * 255 // 63
    b = (c & 0x1F) * 255 // 31
    return (r, g, b)


COL_BG      = rgb565_to_rgb(0x0000)
COL_TOPBAR  = rgb565_to_rgb(0x10A4)
COL_BOTBAR  = rgb565_to_rgb(0x1082)
COL_BORDER  = rgb565_to_rgb(0x39E7)
COL_TEXT    = rgb565_to_rgb(0xEF7D)
COL_DIM     = rgb565_to_rgb(0x8410)
COL_B4      = rgb565_to_rgb(0x94B2)
COL_CYAN    = rgb565_to_rgb(0x07FF)
COL_GREEN   = rgb565_to_rgb(0x07E0)
COL_YELLOW  = rgb565_to_rgb(0xFFE0)
COL_ORANGE  = rgb565_to_rgb(0xFD20)
COL_MAGENTA = rgb565_to_rgb(0xF81F)
COL_RED     = rgb565_to_rgb(0xF800)
COL_SEL_BG  = rgb565_to_rgb(0x19E9)
COL_WHITE   = (255, 255, 255)
COL_SPEC_BG = rgb565_to_rgb(0x0008)
COL_SPEC_FG = rgb565_to_rgb(0x05BF)
COL_OV_BG   = rgb565_to_rgb(0x0861)
COL_TAB_OFF = rgb565_to_rgb(0x18E3)
COL_TX_BG   = rgb565_to_rgb(0x3000)


# Exact Classic (WSJT-X high-contrast) 256-entry waterfall LUT from src/ui_display.cpp
def build_wf_lut_classic():
    lut = []
    for i in range(256):
        if i < 48:
            r, g, b = 0, 0, (i * 42) // 48
        elif i < 120:
            t = i - 48
            r = (t * 215) // 72
            g = (t * 145) // 72
            b = 42 - (t * 42) // 72
        elif i < 192:
            t = i - 120
            r = 215 + (t * 40) // 72
            g = 145 + (t * 105) // 72
            b = 0
        elif i < 236:
            t = i - 192
            r = 255
            g = 250 - (t * 210) // 44
            b = 0
        else:
            t = i - 236
            r = 255
            g = 40 + (t * 215) // 20
            b = (t * 255) // 20
        lut.append((r, g, b))
    return lut


WF_LUT = build_wf_lut_classic()

# Standard Adafruit/M5GFX 5x7 column-major bitmap font (ASCII 32..126)
FONT_5X7 = {
    ' ': (0x00,0x00,0x00,0x00,0x00), '!': (0x00,0x00,0x5F,0x00,0x00),
    '"': (0x00,0x07,0x00,0x07,0x00), '#': (0x14,0x7F,0x14,0x7F,0x14),
    '$': (0x24,0x2A,0x7F,0x2A,0x12), '%': (0x23,0x13,0x08,0x64,0x62),
    '&': (0x36,0x49,0x55,0x22,0x50), "'": (0x00,0x05,0x03,0x00,0x00),
    '(': (0x00,0x1C,0x22,0x41,0x00), ')': (0x00,0x41,0x22,0x1C,0x00),
    '*': (0x14,0x08,0x3E,0x08,0x14), '+': (0x08,0x08,0x3E,0x08,0x08),
    ',': (0x00,0x50,0x30,0x00,0x00), '-': (0x08,0x08,0x08,0x08,0x08),
    '.': (0x00,0x60,0x60,0x00,0x00), '/': (0x20,0x10,0x08,0x04,0x02),
    '0': (0x3E,0x51,0x49,0x45,0x3E), '1': (0x00,0x42,0x7F,0x40,0x00),
    '2': (0x42,0x61,0x51,0x49,0x46), '3': (0x21,0x41,0x45,0x4B,0x31),
    '4': (0x18,0x14,0x12,0x7F,0x10), '5': (0x27,0x45,0x45,0x45,0x39),
    '6': (0x3C,0x4A,0x49,0x49,0x30), '7': (0x01,0x71,0x09,0x05,0x03),
    '8': (0x36,0x49,0x49,0x49,0x36), '9': (0x06,0x49,0x49,0x29,0x1E),
    ':': (0x00,0x36,0x36,0x00,0x00), ';': (0x00,0x56,0x36,0x00,0x00),
    '<': (0x08,0x14,0x22,0x41,0x00), '=': (0x14,0x14,0x14,0x14,0x14),
    '>': (0x00,0x41,0x22,0x14,0x08), '?': (0x02,0x01,0x51,0x09,0x06),
    '@': (0x32,0x49,0x79,0x41,0x3E),
    'A': (0x7E,0x11,0x11,0x11,0x7E), 'B': (0x7F,0x49,0x49,0x49,0x36),
    'C': (0x3E,0x41,0x41,0x41,0x22), 'D': (0x7F,0x41,0x41,0x22,0x1C),
    'E': (0x7F,0x49,0x49,0x49,0x41), 'F': (0x7F,0x09,0x09,0x09,0x01),
    'G': (0x3E,0x41,0x49,0x49,0x7A), 'H': (0x7F,0x08,0x08,0x08,0x7F),
    'I': (0x00,0x41,0x7F,0x41,0x00), 'J': (0x20,0x40,0x41,0x3F,0x01),
    'K': (0x7F,0x08,0x14,0x22,0x41), 'L': (0x7F,0x40,0x40,0x40,0x40),
    'M': (0x7F,0x02,0x0C,0x02,0x7F), 'N': (0x7F,0x04,0x08,0x10,0x7F),
    'O': (0x3E,0x41,0x41,0x41,0x3E), 'P': (0x7F,0x09,0x09,0x09,0x06),
    'Q': (0x3E,0x41,0x51,0x21,0x5E), 'R': (0x7F,0x09,0x19,0x29,0x46),
    'S': (0x46,0x49,0x49,0x49,0x31), 'T': (0x01,0x01,0x7F,0x01,0x01),
    'U': (0x3F,0x40,0x40,0x40,0x3F), 'V': (0x1F,0x20,0x40,0x20,0x1F),
    'W': (0x3F,0x40,0x38,0x40,0x3F), 'X': (0x63,0x14,0x08,0x14,0x63),
    'Y': (0x07,0x08,0x70,0x08,0x07), 'Z': (0x61,0x51,0x49,0x45,0x43),
    '[': (0x00,0x7F,0x41,0x41,0x00), '\\':(0x02,0x04,0x08,0x10,0x20),
    ']': (0x00,0x41,0x41,0x7F,0x00), '^': (0x04,0x02,0x01,0x02,0x04),
    '_': (0x40,0x40,0x40,0x40,0x40), '`': (0x00,0x01,0x02,0x04,0x00),
    'a': (0x20,0x54,0x54,0x54,0x78), 'b': (0x7F,0x48,0x44,0x44,0x38),
    'c': (0x38,0x44,0x44,0x44,0x20), 'd': (0x38,0x44,0x44,0x48,0x7F),
    'e': (0x38,0x54,0x54,0x54,0x18), 'f': (0x08,0x7E,0x09,0x01,0x02),
    'g': (0x0C,0x52,0x52,0x52,0x3E), 'h': (0x7F,0x08,0x04,0x04,0x78),
    'i': (0x00,0x44,0x7D,0x40,0x00), 'j': (0x20,0x40,0x44,0x3D,0x00),
    'k': (0x7F,0x10,0x28,0x44,0x00), 'l': (0x00,0x41,0x7F,0x40,0x00),
    'm': (0x7C,0x04,0x18,0x04,0x78), 'n': (0x7C,0x08,0x04,0x04,0x78),
    'o': (0x38,0x44,0x44,0x44,0x38), 'p': (0x7C,0x14,0x14,0x14,0x08),
    'q': (0x08,0x14,0x14,0x18,0x7C), 'r': (0x7C,0x08,0x04,0x04,0x08),
    's': (0x48,0x54,0x54,0x54,0x20), 't': (0x04,0x3F,0x44,0x40,0x20),
    'u': (0x3C,0x40,0x40,0x20,0x7C), 'v': (0x1C,0x20,0x40,0x20,0x1C),
    'w': (0x3C,0x40,0x30,0x40,0x3C), 'x': (0x44,0x28,0x10,0x28,0x44),
    'y': (0x0C,0x50,0x50,0x50,0x3C), 'z': (0x44,0x64,0x54,0x4C,0x44),
    '{': (0x00,0x08,0x36,0x41,0x00), '|': (0x00,0x00,0x7F,0x00,0x00),
    '}': (0x00,0x41,0x36,0x08,0x00), '~': (0x10,0x08,0x08,0x10,0x08),
}


class Canvas:
    def __init__(self, w=W, h=H, bg=COL_BG):
        self.w = w
        self.h = h
        self.px = bytearray(w * h * 3)
        self.fill(bg)

    def fill(self, col):
        r, g, b = col
        row = bytes([r, g, b]) * self.w
        for y in range(self.h):
            off = y * self.w * 3
            self.px[off:off + self.w * 3] = row

    def pset(self, x, y, col):
        if 0 <= x < self.w and 0 <= y < self.h:
            off = (y * self.w + x) * 3
            self.px[off]     = col[0]
            self.px[off + 1] = col[1]
            self.px[off + 2] = col[2]

    def rect_fill(self, x, y, w, h, col):
        for yy in range(max(0, y), min(self.h, y + h)):
            for xx in range(max(0, x), min(self.w, x + w)):
                self.pset(xx, yy, col)

    def round_rect_fill(self, x, y, w, h, r, col):
        self.rect_fill(x + 1, y, w - 2, h, col)
        self.rect_fill(x, y + 1, w, h - 2, col)

    def round_rect_stroke(self, x, y, w, h, r, col):
        self.hline(x + 1, y, w - 2, col)
        self.hline(x + 1, y + h - 1, w - 2, col)
        self.vline(x, y + 1, h - 2, col)
        self.vline(x + w - 1, y + 1, h - 2, col)

    def hline(self, x, y, w, col):
        for xx in range(x, x + w):
            self.pset(xx, y, col)

    def vline(self, x, y, h, col):
        for yy in range(y, y + h):
            self.pset(x, yy, col)

    def circle_fill(self, cx, cy, r, col):
        for dy in range(-r, r + 1):
            for dx in range(-r, r + 1):
                if dx * dx + dy * dy <= r * r:
                    self.pset(cx + dx, cy + dy, col)

    def tri_down(self, cx, y0, half_w, h, col):
        for dy in range(h + 1):
            span = max(0, half_w - (dy * half_w) // max(1, h))
            self.hline(cx - span, y0 + dy, span * 2 + 1, col)

    def text(self, s, x, y, col, scale=1):
        cx = x
        for ch in s:
            glyph = FONT_5X7.get(ch, FONT_5X7[' '])
            for col_i in range(5):
                bits = glyph[col_i]
                for row_i in range(7):
                    if bits & (1 << row_i):
                        if scale == 1:
                            self.pset(cx + col_i, y + row_i, col)
                        else:
                            self.rect_fill(cx + col_i * scale, y + row_i * scale, scale, scale, col)
            cx += 6 * scale

    def text_centered(self, s, cx, cy, col, scale=1):
        tw = len(s) * 6 * scale - scale
        th = 7 * scale
        self.text(s, cx - tw // 2, cy - th // 2, col, scale)

    def save_png(self, path, scale=SCALE, frame=True):
        pad = 10 if frame else 0
        out_w = self.w * scale + pad * 2
        out_h = self.h * scale + pad * 2

        raw = bytearray()
        bezel_bg = bytes([24, 27, 33])
        bezel_hi = bytes([56, 62, 74])

        for oy in range(out_h):
            raw.append(0)
            if oy < pad or oy >= out_h - pad:
                if oy == pad - 1 or oy == out_h - pad:
                    raw.extend(bezel_bg * (pad - 1) + bezel_hi * (self.w * scale + 2) + bezel_bg * (pad - 1))
                else:
                    raw.extend(bezel_bg * out_w)
            else:
                sy = (oy - pad) // scale
                row_bytes = bytearray()
                row_bytes.extend(bezel_bg * (pad - 1))
                row_bytes.extend(bezel_hi)
                src_off = sy * self.w * 3
                for sx in range(self.w):
                    rgb = self.px[src_off + sx * 3 : src_off + sx * 3 + 3]
                    row_bytes.extend(rgb * scale)
                row_bytes.extend(bezel_hi)
                row_bytes.extend(bezel_bg * (pad - 1))
                raw.extend(row_bytes)

        def png_chunk(ctype, data):
            c = ctype + data
            return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)

        ihdr = struct.pack(">IIBBBBB", out_w, out_h, 8, 2, 0, 0, 0)
        png = (
            b"\x89PNG\r\n\x1a\n"
            + png_chunk(b"IHDR", ihdr)
            + png_chunk(b"IDAT", zlib.compress(bytes(raw), 9))
            + png_chunk(b"IEND", b"")
        )
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(png)


def hz_to_x(hz):
    return max(0, min(W - 1, int((hz - 199.21875) / 11.71875)))


def draw_top_bar(c, badge, badge_bg, badge_fg, freq_str, telem_str, telem_col, batt_pct, clk_str, clk_col, prog_frac, prog_col):
    c.rect_fill(0, 0, W, 16, COL_TOPBAR)
    c.round_rect_fill(1, 1, 25, 11, 2, badge_bg)
    c.text(badge, 4, 3, badge_fg)
    c.text(freq_str, 29, 3, COL_CYAN)
    c.text(telem_str, 78, 3, telem_col)
    bcol = COL_GREEN if batt_pct > 50 else (COL_YELLOW if batt_pct > 20 else COL_RED)
    c.text(f"{batt_pct:3d}%", 118, 3, bcol)
    c.text(clk_str, 178, 3, clk_col)
    c.rect_fill(0, 14, W, 2, rgb565_to_rgb(0x0841))
    c.rect_fill(0, 14, int(W * prog_frac), 2, prog_col)


def draw_ftx_waterfall(c, signals, tx_hz, rx_hz=None, wspr=False, seed=42):
    rng = random.Random(seed)
    c.rect_fill(0, 16, W, 10, COL_SPEC_BG)

    spec_avg = [0.0] * W
    for r in range(38):
        for x in range(W):
            val = 14 + rng.randint(0, 22)
            for (shz, bw_px, amp, mode_t) in signals:
                sx = hz_to_x(shz)
                dist = abs(x - sx)
                if dist <= bw_px:
                    jitter = 1.0 if mode_t == "wspr" else (0.72 + 0.28 * math.sin(r * 0.9 + x * 1.7 + shz))
                    falloff = max(0.0, 1.0 - (dist / (bw_px + 0.6)) ** 2)
                    val += int(amp * falloff * jitter)
            val = max(0, min(255, val))
            c.pset(x, 26 + r, WF_LUT[val])
            if r < 8:
                spec_avg[x] += val / 8.0

    for x in range(W):
        h = int(spec_avg[x] * 9 / 255)
        if h > 0:
            c.vline(x, 26 - h, h, COL_SPEC_FG)
            c.pset(x, 26 - h, COL_CYAN)

    if wspr:
        x_lo, x_hi = hz_to_x(1400), hz_to_x(1600)
        c.hline(x_lo, 16, x_hi - x_lo + 1, COL_MAGENTA)
        c.vline(x_lo, 16, 48, rgb565_to_rgb(0x6018))
        c.vline(x_hi, 16, 48, rgb565_to_rgb(0x6018))
        tx_x = hz_to_x(tx_hz)
        c.tri_down(tx_x, 16, 3, 4, COL_MAGENTA)
        c.vline(tx_x, 20, 44, COL_MAGENTA)
    else:
        for hz in (500, 1000, 1500, 2000, 2500):
            c.vline(hz_to_x(hz), 24, 3, COL_DIM)
        tx_x = hz_to_x(tx_hz)
        c.tri_down(tx_x, 16, 3, 4, COL_ORANGE)
        c.vline(tx_x, 20, 44, COL_ORANGE)
        c.vline(tx_x + 4, 26, 6, COL_ORANGE)
        if rx_hz is not None:
            rx_x = hz_to_x(rx_hz)
            c.tri_down(rx_x, 25, 2, 3, COL_GREEN)

    c.hline(0, 63, W, COL_BORDER)


def draw_tx_paused_waterfall(c, tone_hz, swr_str):
    c.rect_fill(0, 16, W, 48, COL_TX_BG)
    c.round_rect_stroke(2, 18, W - 4, 44, 3, COL_RED)
    c.text_centered("TX ACTIVE - WATERFALL PAUSED", W // 2, 33, COL_YELLOW)
    c.text_centered(f"Tone:{tone_hz}Hz   SWR:{swr_str}:1", W // 2, 48, COL_TEXT)
    c.hline(0, 63, W, COL_BORDER)


def draw_cw_waterfall(c, seed=77):
    rng = random.Random(seed)
    c.rect_fill(0, 16, W, 10, COL_SPEC_BG)
    cx = W // 2
    pattern  = [1,1,1,0,1,0,1,1,1,0,1,0,0,0,1,1,1,0,1,1,1,0,1,0,1,1,1,0,0,0,1,0,1,0,1,1,1,0]
    side_pat = [0,1,0,1,1,1,0,0,1,1,1,0,1,0,1,0,0,0,1,1,1,0,1,0,1,1,1,0,1,0,0,1,0,1,1,1,0,0]

    spec = [0.0] * W
    for r in range(38):
        on_main = pattern[r]
        on_side = side_pat[r]
        for x in range(W):
            val = 14 + rng.randint(0, 18)
            if on_main and abs(x - cx) <= 4:
                val += int(215 * (1.0 - (abs(x - cx) / 4.8) ** 2))
            if on_side and abs(x - (cx + 46)) <= 3:
                val += int(145 * (1.0 - (abs(x - (cx + 46)) / 3.8) ** 2))
            val = max(0, min(255, val))
            c.pset(x, 26 + r, WF_LUT[val])
            if r < 6:
                spec[x] += val / 6.0

    for x in range(W):
        h = int(spec[x] * 9 / 255)
        if h > 0:
            c.vline(x, 26 - h, h, COL_SPEC_FG)
            c.pset(x, 26 - h, COL_CYAN)

    c.vline(cx - 10, 16, 48, COL_GREEN)
    c.vline(cx + 10, 16, 48, COL_GREEN)
    c.hline(cx - 10, 16, 21, COL_GREEN)
    c.tri_down(cx, 16, 3, 4, COL_GREEN)
    c.hline(0, 63, W, COL_BORDER)


def draw_bottom_bar(c, text, fg=COL_DIM, bg=COL_BOTBAR):
    c.rect_fill(0, 119, W, 16, COL_BOTBAR)
    c.hline(0, 119, W, COL_BORDER)
    if bg != COL_BOTBAR:
        c.rect_fill(0, 120, W, 15, bg)
    c.text(text, 2, 123, fg)


# ----------------------------------------------------------------------------
# 1. FT8 Mode Screenshot (Classic WF + Priority List + Distance/Azimuth + Filter)
# ----------------------------------------------------------------------------
def render_ft8(out_path):
    c = Canvas()
    draw_top_bar(c, "FT8", rgb565_to_rgb(0x03EF), COL_WHITE,
                 "14.0740", "Q:S7", COL_GREEN, 88, "20:32:09 G", COL_GREEN, 0.62, COL_GREEN)

    signals = [
        (520, 3, 130, "ft8"),
        (910, 3, 180, "ft8"),
        (1420, 3, 215, "ft8"),
        (1850, 3, 190, "ft8"),
        (2150, 3, 145, "ft8"),
        (2480, 3, 115, "ft8"),
    ]
    draw_ftx_waterfall(c, signals, tx_hz=1500, rx_hz=1420)

    # Priority-sorted list: Calling Me (Yellow) -> New CQ (Green) -> Worked B4 (Lavender)
    rows = [
        ("-12 1850 TA1QMX W1AW R-09",     COL_YELLOW, False),
        (" -8 1420 CQ POTA DL3XYZ JO52",  COL_GREEN,  True),
        (" -4  910*CQ DX G4ABC IO91",     COL_B4,     False),
        ("-15 2150 CQ OH2BH KP20",        COL_GREEN,  False),
    ]
    for i, (txt, fg, sel) in enumerate(rows):
        y = 66 + i * 13
        if sel:
            c.rect_fill(0, y - 1, W, 13, COL_SEL_BG)
        c.text(txt, 2, y + 1, fg)

    # Active Filter Badge [NEW]
    c.round_rect_fill(204, 65, 34, 11, 2, rgb565_to_rgb(0x0320))
    c.text("NEW", 210, 67, COL_WHITE)

    draw_bottom_bar(c, "1/3 1500Hz 1840km NW  ENT:Rep T:CQ", COL_CYAN)
    c.save_png(out_path)


# ----------------------------------------------------------------------------
# 2. CW Mode Screenshot (Decoder + Live TX WPM Indicator + Paged Keybar)
# ----------------------------------------------------------------------------
def render_cw(out_path):
    c = Canvas()
    draw_top_bar(c, "CW ", rgb565_to_rgb(0x04A0), COL_WHITE,
                 " 7.0300", "Q:S8", COL_GREEN, 87, "20:33:14 G", COL_GREEN, 0.72, COL_GREEN)
    draw_cw_waterfall(c)

    c.text("CW RX:18W P:700Hz S8 SNR:+14dB", 2, 65, COL_CYAN)
    c.circle_fill(232, 69, 3, COL_GREEN)
    c.hline(0, 75, W, rgb565_to_rgb(0x2104))

    c.text("CQ CQ DE DL1QMX DL1QMX PSE K", 2, 78, COL_GREEN)
    c.text("TA1QMX DE DL1QMX UR RST 599 599", 2, 88, COL_GREEN)
    c.text("NAME HANS QTH MUNICH HW? BK", 2, 98, COL_GREEN)

    c.rect_fill(0, 108, W, 11, COL_TOPBAR)
    c.text("TX(18W)> TU HANS UR 599 KN41_", 2, 110, COL_YELLOW)

    draw_bottom_bar(c, "2/3 Fn+;/.:WPM Fn+,//:Ptch Fn+X:Cl", COL_DIM)
    c.save_png(out_path)


# ----------------------------------------------------------------------------
# 3. WSPR-2 Beacon Mode Screenshot (TX Paused Waterfall + Band Hopping + SWR)
# ----------------------------------------------------------------------------
def render_wspr(out_path):
    c = Canvas()
    draw_top_bar(c, "TX!", COL_RED, COL_WHITE,
                 "14.0956", "SW1.1", COL_GREEN, 86, "20:34:58 G", COL_GREEN, 0.49, COL_RED)

    draw_tx_paused_waterfall(c, 1500, "1.14")

    c.text("WSPR-2 BEACON   Hop:40/30/20m", 4, 66, COL_MAGENTA)
    c.hline(0, 76, W, rgb565_to_rgb(0x2104))
    c.text("Msg : TA1QMX  KN41  37 dBm", 4, 80, COL_TEXT)
    c.text("Freq: 14.097100 MHz (1500Hz)", 4, 92, COL_CYAN)
    c.text("TX SYM  84/162  SWR:1.14  Sent:3", 4, 106, COL_RED)

    draw_bottom_bar(c, "1/2 T:Arm P:dBm O:Hop F:Clr ,//:Hz", COL_DIM)
    c.save_png(out_path)


# ----------------------------------------------------------------------------
# 4-7. 4-Tab Categorized Settings Menu (GEN | FTx | CW | STA)
# ----------------------------------------------------------------------------
def render_menu_tab(out_path, active_tab, items, sel_idx):
    c = Canvas()
    draw_top_bar(c, "FT8", rgb565_to_rgb(0x03EF), COL_WHITE,
                 "14.0740", "Q:S7", COL_GREEN, 88, "20:35:22 G", COL_GREEN, 0.35, COL_GREEN)

    signals = [(910, 3, 120, "ft8"), (1420, 3, 145, "ft8"), (1850, 3, 130, "ft8")]
    draw_ftx_waterfall(c, signals, tx_hz=1500, rx_hz=1420)

    ox, oy, ow, oh = 10, 18, 220, 100
    c.round_rect_fill(ox, oy, ow, oh, 4, COL_OV_BG)
    c.round_rect_stroke(ox, oy, ow, oh, 4, COL_CYAN)

    labels = ["GEN", "FTx", "CW", "SSB", "STA"]
    tw = 40
    for t, lbl in enumerate(labels):
        tx = ox + 6 + t * (tw + 2)
        act = (t == active_tab)
        tbg = COL_CYAN if act else COL_TAB_OFF
        tfg = COL_BG   if act else COL_TEXT
        c.round_rect_fill(tx, oy + 3, tw, 13, 2, tbg)
        c.text_centered(lbl, tx + tw // 2, oy + 9, tfg)
    c.hline(ox + 4, oy + 18, ow - 8, COL_BORDER)

    for i, label in enumerate(items[:5]):
        y = oy + 21 + i * 12
        sel = (i == sel_idx)
        if sel:
            c.rect_fill(ox + 4, y - 1, ow - 8, 11, COL_SEL_BG)
        c.text(label, ox + 10, y + 1, COL_YELLOW if sel else COL_TEXT)

    c.hline(ox + 4, oy + 84, ow - 8, COL_BORDER)
    c.text("[1-5/,//]Tab [;/.]Up/Dn [ENT]", ox + 12, oy + 87, COL_DIM)

    draw_bottom_bar(c, "1/3 1500Hz AUTO ENT:Rep T:CQ N:ALL", COL_DIM)
    c.save_png(out_path)


# ----------------------------------------------------------------------------
# 8. QSO Stats Overlay Screenshot
# ----------------------------------------------------------------------------
def render_qso_stats(out_path):
    c = Canvas()
    draw_top_bar(c, "FT8", rgb565_to_rgb(0x03EF), COL_WHITE,
                 "14.0740", "Q:S7", COL_GREEN, 88, "20:36:10 G", COL_GREEN, 0.55, COL_GREEN)

    signals = [(910, 3, 120, "ft8"), (1420, 3, 145, "ft8"), (1850, 3, 130, "ft8")]
    draw_ftx_waterfall(c, signals, tx_hz=1500, rx_hz=1420)

    ox, oy, ow, oh = 10, 18, 220, 100
    c.round_rect_fill(ox, oy, ow, oh, 4, COL_OV_BG)
    c.round_rect_stroke(ox, oy, ow, oh, 4, COL_CYAN)
    c.text("QSO STATS   Total: 35", ox + 8, oy + 5, COL_CYAN)
    c.hline(ox + 4, oy + 15, ow - 8, COL_BORDER)

    c.text("FT8:19 FT4:5 CW:4 SSB:7", ox + 8, oy + 20, COL_YELLOW)
    c.hline(ox + 4, oy + 31, ow - 8, COL_BORDER)

    bands = [("40m :9", 0, 0), ("30m :2", 1, 0), ("20m :14", 2, 0),
             ("15m :2", 0, 1), ("10m :1", 1, 1)]
    for txt, col_i, row_i in bands:
        c.text(txt, ox + 10 + col_i * 68, oy + 36 + row_i * 15, COL_GREEN)

    c.hline(ox + 4, oy + 84, ow - 8, COL_BORDER)
    c.text("[L] View Log    [ENT/`] Close", ox + 18, oy + 87, COL_DIM)

    draw_bottom_bar(c, "3/3 X:Cl B:Bn G:GP V:Au L:Lg W:WF", COL_DIM)
    c.save_png(out_path)


# ----------------------------------------------------------------------------
# 9. SSB Hybrid Screen (Waterfall + Large VFO + 24-Seg Peak-Hold S-Meter)
# ----------------------------------------------------------------------------
def render_ssb_hybrid(out_path):
    c = Canvas()
    draw_top_bar(c, "USB", rgb565_to_rgb(0x0392), COL_WHITE,
                 "14.2000", "Q:S9", COL_GREEN, 89, "19:42:15 C", COL_GREEN, 0.78, COL_CYAN)

    signals = [
        (650, 8, 140, "ft8"), (1100, 12, 185, "ft8"), (1650, 14, 210, "ft8"), (2200, 9, 130, "ft8")
    ]
    draw_ftx_waterfall(c, signals, tx_hz=1500, seed=91)

    c.rect_fill(0, 64, W, 55, rgb565_to_rgb(0x0021))
    c.hline(0, 64, W, COL_BORDER)
    c.text("14.200.00", 4, 68, COL_CYAN, scale=2)
    c.text("MHz", 115, 75, COL_DIM)

    c.round_rect_fill(142, 68, 50, 12, 2, rgb565_to_rgb(0x0320))
    c.text_centered("SSB RX", 167, 74, COL_GREEN)
    c.round_rect_fill(196, 68, 40, 12, 2, rgb565_to_rgb(0x2124))
    c.text_centered("1kHz", 216, 74, COL_YELLOW)

    c.text("20m FLT:2.4k MIC:100% SPK:ON", 4, 88, COL_TEXT)
    c.text("S", 4, 104, COL_DIM)

    mx, my, mw, mh = 14, 102, 186, 13
    c.rect_fill(mx, my, mw, mh, rgb565_to_rgb(0x0841))
    c.round_rect_stroke(mx, my, mw, mh, 1, COL_BORDER)
    for i in range(24):
        sx = mx + 3 + i * 7
        on_c  = COL_RED if i >= 17 else (COL_YELLOW if i >= 11 else COL_GREEN)
        off_c = rgb565_to_rgb(0x2800) if i >= 17 else rgb565_to_rgb(0x10A2)
        c.rect_fill(sx, my + 2, 5, mh - 4, on_c if i < 18 else off_c)
    c.rect_fill(mx + 2 + 148, my + 1, 2, mh - 2, COL_WHITE)
    c.text("S9+", 205, 104, COL_RED)

    draw_bottom_bar(c, "1/3 SPC:PTT 1/2:CQ K:VK Q:Log", COL_DIM)
    c.save_png(out_path)


# ----------------------------------------------------------------------------
# 11. SSB Voice Keyer & 3s Mic DSP Test Overlay
# ----------------------------------------------------------------------------
def render_voice_keyer(out_path):
    c = Canvas()
    draw_top_bar(c, "USB", rgb565_to_rgb(0x0392), COL_WHITE,
                 "14.2000", "Q:S7", COL_GREEN, 89, "19:43:02 C", COL_GREEN, 0.50, COL_CYAN)
    signals = [(950, 10, 130, "ft8"), (1650, 12, 150, "ft8")]
    draw_ftx_waterfall(c, signals, tx_hz=1500, seed=92)

    ox, oy, ow, oh = 10, 18, 220, 100
    c.round_rect_fill(ox, oy, ow, oh, 4, COL_OV_BG)
    c.round_rect_stroke(ox, oy, ow, oh, 4, COL_CYAN)
    c.text("SSB VOICE KEYER (/Mini-QMX-ADV)", ox + 8, oy + 5, COL_CYAN)
    c.hline(ox + 4, oy + 15, ow - 8, COL_BORDER)

    rows = [
        "1: CQ1  (5.4s)  [ENT:TX R:Rec]",
        "2: CQ2  (3.8s)  [ENT:TX R:Rec]",
        "3: Mic DSP Test (3s -> Spk)",
    ]
    for i, r in enumerate(rows):
        y = oy + 21 + i * 16
        sel = (i == 0)
        if sel:
            c.rect_fill(ox + 4, y - 2, ow - 8, 14, COL_SEL_BG)
        c.text(r, ox + 8, y, COL_YELLOW if sel else COL_GREEN)

    c.text("SD 12kHz DSP PCM (No RF on Rec/Test)", ox + 6, oy + 71, COL_DIM)
    c.hline(ox + 4, oy + 84, ow - 8, COL_BORDER)
    c.text("[ENT]Play/Tst [R]Rec [DEL]Clr", ox + 10, oy + 87, COL_DIM)
    draw_bottom_bar(c, "1/3 SPC:PTT 1/2:CQ K:VK Q:Log", COL_DIM)
    c.save_png(out_path)


# ----------------------------------------------------------------------------
# 12. CW Zero-Beat Alignment Needle + Scrolling Dot/Dash Tape
# ----------------------------------------------------------------------------
def render_cw_zerobeat(out_path):
    c = Canvas()
    draw_top_bar(c, "CW ", rgb565_to_rgb(0x04A0), COL_WHITE,
                 " 7.0300", "Q:S8", COL_GREEN, 87, "19:44:10 C", COL_GREEN, 0.72, COL_GREEN)
    draw_cw_waterfall(c)

    c.text("ZERO-BEAT", 2, 65, COL_CYAN)
    c.text(" +4Hz OK", 66, 65, COL_GREEN)
    c.text("P:700Hz", 172, 65, COL_TEXT)
    c.circle_fill(232, 69, 3, COL_GREEN)

    c.text("-80", 1, 78, COL_DIM)
    c.text("+80", 221, 78, COL_DIM)
    c.rect_fill(22, 78, 196, 8, rgb565_to_rgb(0x0841))
    c.rect_fill(102, 79, 37, 6, rgb565_to_rgb(0x0320))
    c.round_rect_stroke(22, 78, 196, 8, 1, COL_BORDER)
    c.vline(120, 77, 10, COL_GREEN)
    c.rect_fill(124, 77, 3, 10, COL_GREEN)
    c.tri_down(125, 74, 3, 3, COL_GREEN)

    c.rect_fill(4, 89, 232, 8, rgb565_to_rgb(0x0841))
    tape = [0,1,1,1,0,1,0,1,1,1,0,1,0,0,0,1,1,1,0,1,1,1,0,1,0,1,1,1,0,0,0,1,0,1,0,1,1,1,0,0,1,1,1,0,1,0,0,1,1,1,0,1,0,1,1,1,0,0]
    for i, v in enumerate(tape):
        if v:
            c.rect_fill(4 + i * 4, 90, 3, 6, COL_GREEN)

    c.text("F1:CQ  F2:599  F3:TU73  F4:DE CALL", 16, 99, COL_CYAN)
    c.rect_fill(0, 108, W, 11, COL_TOPBAR)
    c.text("TX(18W)> CQ CQ DE TA1QMX K_", 2, 110, COL_YELLOW)

    draw_bottom_bar(c, "2/3 Fn+ T:ZB R:Rc S:Sq ;/.:WPM", COL_DIM)
    c.save_png(out_path)


if __name__ == "__main__":
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    out_dir = os.path.join(root, "docs", "screenshots")

    render_ft8(os.path.join(out_dir, "01_ft8_qso.png"))
    render_cw(os.path.join(out_dir, "02_cw_decoder.png"))
    render_wspr(os.path.join(out_dir, "03_wspr_beacon.png"))

    render_menu_tab(
        os.path.join(out_dir, "04_menu_gen.png"), 0,
        ["Band     : 20m", "Mode     : FT8", "Memory Channels (M1-M8)", "WF Color : Classic", "WF Contr : Sharp (G:25)"],
        2
    )
    render_menu_tab(
        os.path.join(out_dir, "05_menu_ftx.png"), 1,
        ["CQ Type  : CQ POTA", "FTx Slot : EVEN", "Auto QSO : ON", "RX Filter: NEW (ALL/CQ/NEW)", "WSPR Hop : 40/30/20m"],
        3
    )
    render_menu_tab(
        os.path.join(out_dir, "06_menu_cw.png"), 2,
        ["CW Macros (1-4)", "Log CW QSO (-> SD ADIF)", "CW View  : Zero-Beat", "CW Squelch: Normal", "CW Speed : 18 WPM"],
        2
    )
    render_menu_tab(
        os.path.join(out_dir, "10_menu_ssb.png"), 3,
        ["Voice Keyer (CQ1/CQ2/Test)", "Log SSB QSO (-> SD ADIF)", "Memory Channels (M1-M8)", "Sideband : USB (MD2)", "TX Comp  : DX (6:1)"],
        0
    )
    render_menu_tab(
        os.path.join(out_dir, "07_menu_sta.png"), 4,
        ["Callsign : TA1QMX", "Grid     : KN41", "GPS Src  : Auto(Cap/QMX)", "Sync GPS Time & Date", "SWR Guard: 2.50:1"],
        2
    )
    render_qso_stats(os.path.join(out_dir, "08_qso_stats.png"))
    render_ssb_hybrid(os.path.join(out_dir, "09_ssb_hybrid.png"))
    render_voice_keyer(os.path.join(out_dir, "11_voice_keyer.png"))
    render_cw_zerobeat(os.path.join(out_dir, "12_cw_zerobeat.png"))
    print("Generated 12 v1.5.0 screenshots in", out_dir)
