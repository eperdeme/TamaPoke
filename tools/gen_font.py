#!/usr/bin/env python3
"""Rasterise the UI font (SIL OFL, tools/fonts/) into uifont.h.

ASCII 32..126 only; zh/ko keep using the 12x12 table in cjkfont.h. Each glyph
is a 4-bit coverage mask (two pixels per byte) that the firmware blends
against whatever is already in the framebuffer, so edges are antialiased
without needing to know the background colour.

Uses Pillow when installed, or falls back to libfreetype.so.6 via ctypes so
environments without Pillow can still regenerate uifont.h identically.

    python3 tools/gen_font.py [nunito|fredoka]
"""
import ctypes
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
CHOICE = sys.argv[1] if len(sys.argv) > 1 else "fredoka"
TTF = os.path.join(HERE, "fonts", "Nunito.ttf" if CHOICE == "nunito" else "Fredoka.ttf")
OUT = os.path.join(HERE, "..", "uifont.h")

# (name, px, {"wght": ..., "wdth": ...})
TIERS = [
    ("UIF_MICRO", 12, {"wght": 560, "wdth": 90}),
    ("UIF_TINY",  16, {"wght": 530, "wdth": 96}),
    ("UIF_SMALL", 22, {"wght": 540, "wdth": 98}),
    ("UIF_MID",   28, {"wght": 600, "wdth": 100}),
    ("UIF_BIG",   36, {"wght": 600, "wdth": 100}),
    ("UIF_HUGE",  64, {"wght": 600, "wdth": 100}),
]


def _pack_nibbles(vals):
    px_ = [v >> 4 for v in vals]
    if len(px_) % 2:
        px_.append(0)
    out = bytearray()
    for i in range(0, len(px_), 2):
        out.append((px_[i] << 4) | px_[i + 1])
    return out


def _build_pil(ttf, px, axes_req):
    from PIL import Image, ImageDraw, ImageFont
    font = ImageFont.truetype(ttf, px)
    try:
        axes = font.get_variation_axes()
        coords = []
        for ax in axes:
            name = ax.get("name", b"")
            if isinstance(name, bytes):
                name = name.decode("ascii", "ignore")
            tag = "wght" if "weight" in name.lower() else "wdth" if "width" in name.lower() else ""
            coords.append(axes_req.get(tag, ax["default"]))
        if coords:
            font.set_variation_by_axes(coords)
    except Exception:
        pass
    glyphs, blob = [], bytearray()
    for cp in range(32, 127):
        ch = chr(cp)
        adv = round(font.getlength(ch))
        bb = font.getbbox(ch, anchor="ls")
        w, h = bb[2] - bb[0], bb[3] - bb[1]
        if cp == 32 or w <= 0 or h <= 0:
            glyphs.append((len(blob), 0, 0, 0, 0, adv))
            continue
        img = Image.new("L", (w, h), 0)
        ImageDraw.Draw(img).text((-bb[0], -bb[1]), ch, font=font, fill=255, anchor="ls")
        off = len(blob)
        blob.extend(_pack_nibbles(img.getdata()))
        glyphs.append((off, w, h, bb[0], bb[1], adv))
    asc = -min(g[4] for g in glyphs if g[2])
    desc = max(g[4] + g[2] for g in glyphs if g[2])
    return glyphs, blob, asc, desc


class _FT_Vector(ctypes.Structure):
    _fields_ = [("x", ctypes.c_long), ("y", ctypes.c_long)]


class _FT_Bitmap(ctypes.Structure):
    _fields_ = [
        ("rows", ctypes.c_uint), ("width", ctypes.c_uint), ("pitch", ctypes.c_int),
        ("buffer", ctypes.POINTER(ctypes.c_ubyte)), ("num_grays", ctypes.c_ushort),
        ("pixel_mode", ctypes.c_ubyte), ("palette_mode", ctypes.c_ubyte),
        ("palette", ctypes.c_void_p),
    ]


class _FT_Glyph_Metrics(ctypes.Structure):
    _fields_ = [
        ("width", ctypes.c_long), ("height", ctypes.c_long),
        ("horiBearingX", ctypes.c_long), ("horiBearingY", ctypes.c_long), ("horiAdvance", ctypes.c_long),
        ("vertBearingX", ctypes.c_long), ("vertBearingY", ctypes.c_long), ("vertAdvance", ctypes.c_long),
    ]


class _FT_GlyphSlotRec(ctypes.Structure):
    _fields_ = [
        ("library", ctypes.c_void_p), ("face", ctypes.c_void_p), ("next", ctypes.c_void_p),
        ("glyph_index", ctypes.c_uint), ("generic_data", ctypes.c_void_p),
        ("generic_finalizer", ctypes.c_void_p), ("metrics", _FT_Glyph_Metrics),
        ("linearHoriAdvance", ctypes.c_long), ("linearVertAdvance", ctypes.c_long),
        ("advance", _FT_Vector), ("format", ctypes.c_uint), ("bitmap", _FT_Bitmap),
        ("bitmap_left", ctypes.c_int), ("bitmap_top", ctypes.c_int),
    ]


class _FT_FaceRec(ctypes.Structure):
    _fields_ = [
        ("num_faces", ctypes.c_long), ("face_index", ctypes.c_long), ("face_flags", ctypes.c_long),
        ("style_flags", ctypes.c_long), ("num_glyphs", ctypes.c_long),
        ("family_name", ctypes.c_char_p), ("style_name", ctypes.c_char_p),
        ("num_fixed_sizes", ctypes.c_int), ("available_sizes", ctypes.c_void_p),
        ("num_charmaps", ctypes.c_int), ("charmaps", ctypes.c_void_p),
        ("generic_data", ctypes.c_void_p), ("generic_finalizer", ctypes.c_void_p),
        ("bbox", ctypes.c_long * 4), ("units_per_EM", ctypes.c_ushort),
        ("ascender", ctypes.c_short), ("descender", ctypes.c_short), ("height", ctypes.c_short),
        ("max_advance_width", ctypes.c_short), ("max_advance_height", ctypes.c_short),
        ("underline_position", ctypes.c_short), ("underline_thickness", ctypes.c_short),
        ("glyph", ctypes.POINTER(_FT_GlyphSlotRec)),
    ]


class _FT_Var_Axis(ctypes.Structure):
    _fields_ = [
        ("name", ctypes.c_char_p), ("minimum", ctypes.c_long), ("default", ctypes.c_long),
        ("maximum", ctypes.c_long), ("tag", ctypes.c_ulong), ("strid", ctypes.c_uint),
    ]


class _FT_MM_Var(ctypes.Structure):
    _fields_ = [
        ("num_axis", ctypes.c_uint), ("num_designs", ctypes.c_uint),
        ("num_namedstyles", ctypes.c_uint), ("axis", ctypes.POINTER(_FT_Var_Axis)),
        ("namedstyle", ctypes.c_void_p),
    ]


def _build_ft(ttf, px, axes_req):
    ft = ctypes.CDLL("libfreetype.so.6")
    lib = ctypes.c_void_p()
    if ft.FT_Init_FreeType(ctypes.byref(lib)) != 0:
        raise RuntimeError("FT_Init_FreeType failed")
    face = ctypes.c_void_p()
    if ft.FT_New_Face(lib, ttf.encode("utf-8"), 0, ctypes.byref(face)) != 0:
        raise RuntimeError(f"FT_New_Face failed for {ttf}")
    try:
        mm = ctypes.POINTER(_FT_MM_Var)()
        if ft.FT_Get_MM_Var(face, ctypes.byref(mm)) == 0 and mm:
            n = mm.contents.num_axis
            coords = (ctypes.c_long * n)()
            for i in range(n):
                ax = mm.contents.axis[i]
                tag = ax.tag.to_bytes(4, "big").decode("ascii", "ignore")
                if tag in axes_req:
                    val = int(round(axes_req[tag] * 65536.0))
                    val = max(ax.minimum, min(ax.maximum, val))
                    coords[i] = val
                else:
                    coords[i] = ax.default
            ft.FT_Set_Var_Design_Coordinates(face, n, coords)
            ft.FT_Done_MM_Var(lib, mm)
        if ft.FT_Set_Pixel_Sizes(face, 0, px) != 0:
            raise RuntimeError(f"FT_Set_Pixel_Sizes({px}) failed")

        fr = ctypes.cast(face, ctypes.POINTER(_FT_FaceRec)).contents
        glyphs, blob = [], bytearray()
        FT_LOAD_RENDER = 4
        for cp in range(32, 127):
            if ft.FT_Load_Char(face, cp, FT_LOAD_RENDER) != 0:
                raise RuntimeError(f"FT_Load_Char({cp}) failed")
            g = fr.glyph.contents
            adv = int(round(g.advance.x / 64.0))
            bm = g.bitmap
            w, h = int(bm.width), int(bm.rows)
            if cp == 32 or w <= 0 or h <= 0:
                glyphs.append((len(blob), 0, 0, 0, 0, adv))
                continue
            xo = int(g.bitmap_left)
            yo = -int(g.bitmap_top)
            vals = []
            pitch = int(bm.pitch)
            for row in range(h):
                base = row * pitch if pitch >= 0 else (h - 1 - row) * (-pitch)
                for col in range(w):
                    vals.append(bm.buffer[base + col])
            off = len(blob)
            blob.extend(_pack_nibbles(vals))
            glyphs.append((off, w, h, xo, yo, adv))
        asc = -min(g[4] for g in glyphs if g[2])
        desc = max(g[4] + g[2] for g in glyphs if g[2])
        return glyphs, blob, asc, desc
    finally:
        ft.FT_Done_Face(face)
        ft.FT_Done_FreeType(lib)


def build(ttf, px, axes_req):
    try:
        import PIL  # noqa: F401
        return _build_pil(ttf, px, axes_req)
    except ImportError:
        return _build_ft(ttf, px, axes_req)


def main():
    o = [
        "#pragma once\n#include <stdint.h>\n#include <string.h>\n\n",
        "// GENERATED by tools/gen_font.py from %s (SIL OFL 1.1) -- do not edit.\n\n" % CHOICE,
        "struct UiGlyph { uint32_t off; uint8_t w, h; int8_t xo, yo; uint8_t adv; };\n",
        "struct UiFont { const UiGlyph *g; const uint8_t *bits; int8_t ascent; uint8_t height; };\n\n",
    ]
    for name, px, axes_req in TIERS:
        glyphs, blob, asc, desc = build(TTF, px, axes_req)
        o.append("static const uint8_t %s_BITS[] = {" % name)
        o.append(",".join(str(b) for b in blob) + "};\n")
        o.append("static const UiGlyph %s_G[95] = {\n" % name)
        for off, w, h, xo, yo, adv in glyphs:
            o.append("  {%d,%d,%d,%d,%d,%d},\n" % (off, w, h, xo, yo, adv))
        o.append("};\n")
        o.append("static const UiFont %s = {%s_G, %s_BITS, %d, %d};\n\n" % (name, name, name, asc, asc + desc))
        print(name, px, "px:", len(blob), "bytes, ascent", asc, "height", asc + desc)

    o.append("""enum UiTextTier : uint8_t {
  UIT_MICRO = 0, UIT_TINY = 1, UIT_SMALL = 2,
  UIT_MID = 3, UIT_BIG = 4, UIT_HUGE = 5, UIT_COUNT = 6
};

static inline const UiFont &uiFontForTier(uint8_t tier) {
  static const UiFont *const T[UIT_COUNT] = {
    &UIF_MICRO, &UIF_TINY, &UIF_SMALL, &UIF_MID, &UIF_BIG, &UIF_HUGE
  };
  return *T[tier < UIT_COUNT ? tier : (UIT_COUNT - 1)];
}

static inline int uiFontMeasure(const UiFont &f, const char *s, size_t len) {
  int w = 0;
  for (size_t i = 0; i < len; i++) {
    uint8_t c = (uint8_t)s[i];
    if (c >= 32 && c < 127) w += f.g[c - 32].adv;
  }
  return w;
}

static inline int uiTextWidth(uint8_t tier, const char *s) {
  return s ? uiFontMeasure(uiFontForTier(tier), s, strlen(s)) : 0;
}

static inline uint8_t uiPickTierToFit(uint8_t prefTier, uint8_t minTier, const char *s, int maxW) {
  if (!s) return prefTier;
  if (minTier > prefTier) minTier = prefTier;
  uint8_t t = prefTier;
  while (t > minTier && uiTextWidth(t, s) > maxW) t--;
  return t;
}
""")
    with open(OUT, "w") as f:
        f.write("".join(o))


if __name__ == "__main__":
    main()
