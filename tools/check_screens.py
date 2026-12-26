#!/usr/bin/env python3
"""Verify 3-way screenshot sync, render determinism, bezel masking, and pixel parity.

Usage:
    python3 tools/check_screens.py              # check all SHOTS against docs/screens/*.png
    python3 tools/check_screens.py --self-test  # verify mismatch detection & diff PNG writer

Requires unpacked sprite bundles (python3 tools/unpack_bundle.py) and a built
emulator binary (bash tools/emu/build.sh).
"""
from concurrent.futures import ThreadPoolExecutor
import os
import pathlib
import re
import struct
import subprocess
import sys
import tempfile
import zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
EMU_BIN = ROOT / "tools" / "emu" / "tamapoke-emu"
MONS_DIR = ROOT / "tools" / "sdcard" / "mons"
SCREENS_DIR = ROOT / "docs" / "screens"
DIFF_DIR = pathlib.Path(os.environ.get("TAMA_TEST_LOG_DIR") or "/tmp") / "visual-diffs"


def png_chunk(tag: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)


def write_png_rgb(path: pathlib.Path, w: int, h: int, rgb: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    raw = b"".join(b"\x00" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    png = b"\x89PNG\r\n\x1a\n" + png_chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += png_chunk(b"IDAT", zlib.compress(raw, 6)) + png_chunk(b"IEND", b"")
    path.write_bytes(png)


def read_png_rgb(path: pathlib.Path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG")
    pos = 8
    w = h = bit_depth = color_type = 0
    idat = bytearray()
    plte = None
    while pos < len(data):
        ln, tag = struct.unpack(">I4s", data[pos:pos + 8])
        chunk = data[pos + 8:pos + 8 + ln]
        pos += 12 + ln
        if tag == b"IHDR":
            w, h, bit_depth, color_type, _, _, _ = struct.unpack(">IIBBBBB", chunk)
        elif tag == b"PLTE":
            plte = chunk
        elif tag == b"IDAT":
            idat.extend(chunk)
        elif tag == b"IEND":
            break
    if bit_depth != 8 or color_type not in (2, 6, 3):
        raise ValueError(f"{path}: unsupported PNG depth={bit_depth} type={color_type}")
    raw = zlib.decompress(bytes(idat))
    channels = {2: 3, 6: 4, 3: 1}[color_type]
    bpp = channels
    stride = w * channels
    out = bytearray(h * w * 3)
    prev = bytearray(stride)
    at = 0
    for y in range(h):
        filt = raw[at]
        at += 1
        row = bytearray(raw[at:at + stride])
        at += stride
        if filt == 1:
            for i in range(bpp, stride):
                row[i] = (row[i] + row[i - bpp]) & 0xFF
        elif filt == 2:
            for i in range(stride):
                row[i] = (row[i] + prev[i]) & 0xFF
        elif filt == 3:
            for i in range(stride):
                a = row[i - bpp] if i >= bpp else 0
                row[i] = (row[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif filt == 4:
            for i in range(stride):
                a = row[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                row[i] = (row[i] + pr) & 0xFF
        elif filt != 0:
            raise ValueError(f"{path}: unknown PNG filter {filt}")
        prev = row
        if color_type == 2:
            out[y * w * 3:(y + 1) * w * 3] = row
        elif color_type == 6:
            for x in range(w):
                out[(y * w + x) * 3:(y * w + x) * 3 + 3] = row[x * 4:x * 4 + 3]
        elif color_type == 3:
            assert plte is not None
            for x in range(w):
                idx = row[x] * 3
                out[(y * w + x) * 3:(y * w + x) * 3 + 3] = plte[idx:idx + 3]
    return w, h, bytes(out)


def read_ppm_rgb(path: pathlib.Path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    i = 0
    tokens = []
    while len(tokens) < 4:
        while i < len(data) and data[i] in b" \t\r\n":
            i += 1
        if data[i:i + 1] == b"#":
            while i < len(data) and data[i] != 10:
                i += 1
            continue
        j = i
        while j < len(data) and data[j] not in b" \t\r\n":
            j += 1
        tokens.append(data[i:j].decode())
        i = j
    if tokens[0] != "P6" or tokens[3] != "255":
        raise ValueError(f"{path}: unsupported PPM header {tokens}")
    i += 1
    w, h = int(tokens[1]), int(tokens[2])
    rgb = data[i:i + w * h * 3]
    if len(rgb) != w * h * 3:
        raise ValueError(f"{path}: truncated PPM body")
    return w, h, rgb


def compare_images(committed: bytes, rendered: bytes, w: int, h: int) -> tuple[int, tuple[int, int, int, int] | None, bytes]:
    diff_count = 0
    min_x, min_y, max_x, max_y = w, h, -1, -1
    out = bytearray(w * 3 * h * 3)
    row_stride = w * 3
    out_stride = w * 3 * 3
    for y in range(h):
        in_off = y * row_stride
        out_off = y * out_stride
        out[out_off:out_off + row_stride] = committed[in_off:in_off + row_stride]
        out[out_off + row_stride:out_off + 2 * row_stride] = rendered[in_off:in_off + row_stride]
        for x in range(w):
            p = in_off + x * 3
            cr, cg, cb = committed[p], committed[p + 1], committed[p + 2]
            rr, rg, rb = rendered[p], rendered[p + 1], rendered[p + 2]
            op = out_off + 2 * row_stride + x * 3
            if cr != rr or cg != rg or cb != rb:
                diff_count += 1
                if x < min_x: min_x = x
                if x > max_x: max_x = x
                if y < min_y: min_y = y
                if y > max_y: max_y = y
                out[op] = 255
                out[op + 1] = 32
                out[op + 2] = 32
            else:
                gray = (rr + rg + rb) // 6
                out[op] = gray
                out[op + 1] = gray
                out[op + 2] = gray
    bbox = (min_x, min_y, max_x, max_y) if diff_count else None
    return diff_count, bbox, bytes(out)


def check_frame_sanity(name: str, w: int, h: int, rgb: bytes) -> list[str]:
    errs = []
    if w != 466 or h != 466:
        errs.append(f"{name}: expected 466x466, got {w}x{h}")
        return errs
    # Ensure the interior is not blank/flat.
    colors = set()
    for y in range(80, 386, 6):
        for x in range(80, 386, 6):
            p = (y * w + x) * 3
            colors.add((rgb[p], rgb[p + 1], rgb[p + 2]))
    if len(colors) < 3:
        errs.append(f"{name}: interior looks blank ({len(colors)} unique sampled colors)")
    # Ensure off-bezel corners stay dimmed (<= 64 per channel because writePPM divides by 4).
    for cx, cy in ((2, 2), (463, 2), (2, 463), (463, 463)):
        p = (cy * w + cx) * 3
        if max(rgb[p], rgb[p + 1], rgb[p + 2]) > 64:
            errs.append(f"{name}: corner ({cx},{cy}) is not dimmed off-bezel: {rgb[p:p+3]!r}")
    return errs


def render_shot(name: str, out_ppm: pathlib.Path) -> None:
    res = subprocess.run(
        [str(EMU_BIN), "--shot", name, "--out", str(out_ppm)],
        cwd=ROOT,
        capture_output=True,
        text=True,
        timeout=30,
    )
    if res.returncode != 0 or not out_ppm.is_file():
        raise RuntimeError(f"render failed for '{name}': {res.stderr.strip()}")


def self_test() -> int:
    w, h = 466, 466
    a = bytes([40, 80, 120] * (w * h))
    b = bytearray(a)
    idx = (200 * w + 200) * 3
    b[idx] = 250
    diff_count, bbox, side = compare_images(a, bytes(b), w, h)
    if diff_count != 1 or bbox != (200, 200, 200, 200):
        print(f"FAIL screenshot diff self-test: count={diff_count} bbox={bbox}")
        return 1
    with tempfile.TemporaryDirectory() as tmp:
        out = pathlib.Path(tmp) / "self-diff.png"
        write_png_rgb(out, w * 3, h, side)
        dw, dh, drgb = read_png_rgb(out)
        if dw != 1398 or dh != 466 or drgb[(200 * dw + (2 * w + 200)) * 3] != 255:
            print(f"FAIL screenshot diff self-test PNG roundtrip: {dw}x{dh}")
            return 1
    print("PASS screenshot diff negative control: mismatch detected and 1398x466 diff PNG written")
    return 0


def main() -> int:
    if len(sys.argv) == 2 and sys.argv[1] == "--self-test":
        return self_test()
    if len(sys.argv) != 1:
        print("usage: python3 tools/check_screens.py [--self-test]", file=sys.stderr)
        return 2

    if not (MONS_DIR / "thumbs.bin").is_file() or not (MONS_DIR / "p001.bin").is_file():
        print("FAIL screenshot check: unpacked sprites missing; run python3 tools/unpack_bundle.py", file=sys.stderr)
        return 1
    if not EMU_BIN.is_file():
        print(f"FAIL screenshot check: emulator binary missing ({EMU_BIN}); run bash tools/emu/build.sh", file=sys.stderr)
        return 1

    # 1. 3-way sync check (AGENTS.md §2.4)
    ms_text = (ROOT / "tools" / "make_screens.sh").read_text()
    m = re.search(r'SHOTS="([^"]+)"', ms_text)
    if not m:
        print("FAIL screenshot check: could not parse SHOTS in tools/make_screens.sh", file=sys.stderr)
        return 1
    shots = m.group(1).split()
    if len(shots) != len(set(shots)):
        print("FAIL screenshot check: duplicate entries in make_screens.sh SHOTS", file=sys.stderr)
        return 1

    readme_refs = set(re.findall(r"docs/screens/([a-zA-Z0-9_-]+)\.png", (ROOT / "README.md").read_text()))
    sdl_text = (ROOT / "tools" / "emu" / "main_sdl.cpp").read_text()
    sdl_names = set(re.findall(r'strcmp\(screen,\s*"([a-zA-Z0-9_-]+)"\)', sdl_text))

    sync_errors = []
    if set(shots) != readme_refs:
        missing_in_readme = sorted(set(shots) - readme_refs)
        extra_in_readme = sorted(readme_refs - set(shots))
        if missing_in_readme:
            sync_errors.append(f"in make_screens.sh but missing from README.md: {missing_in_readme}")
        if extra_in_readme:
            sync_errors.append(f"in README.md but missing from make_screens.sh: {extra_in_readme}")
    missing_sdl = sorted(set(shots) - sdl_names)
    if missing_sdl:
        sync_errors.append(f"in make_screens.sh but missing --shot handler in main_sdl.cpp: {missing_sdl}")
    missing_png = sorted(s for s in shots if not (SCREENS_DIR / f"{s}.png").is_file())
    if missing_png:
        sync_errors.append(f"missing committed docs/screens/*.png: {missing_png}")
    if sync_errors:
        for err in sync_errors:
            print(f"FAIL screenshot 3-way sync: {err}", file=sys.stderr)
        return 1
    print(f"PASS screenshot 3-way sync: {len(shots)} shots match make_screens.sh, main_sdl.cpp, README.md")

    with tempfile.TemporaryDirectory(prefix="tamapoke-screens-") as tmpdir:
        tmp = pathlib.Path(tmpdir)

        # 2. Run-to-run determinism check
        for det in ("main", "dance"):
            a = tmp / f"{det}_a.ppm"
            b = tmp / f"{det}_b.ppm"
            render_shot(det, a)
            render_shot(det, b)
            if a.read_bytes() != b.read_bytes():
                print(f"FAIL screenshot determinism: '{det}' differed between back-to-back renders", file=sys.stderr)
                return 1
        print("PASS screenshot determinism: main and dance are byte-identical across runs")

        # 3. Full pixel parity & bezel check across all SHOTS
        def job(name: str):
            ppm = tmp / f"{name}.ppm"
            render_shot(name, ppm)
            return name, ppm

        workers = min(4, max(1, os.cpu_count() or 2))
        results = {}
        with ThreadPoolExecutor(max_workers=workers) as ex:
            for name, ppm in ex.map(lambda s: job(s), shots):
                results[name] = ppm

        mismatches = []
        sanity_errors = []
        for name in shots:
            w2, h2, rendered = read_ppm_rgb(results[name])
            sanity_errors.extend(check_frame_sanity(name, w2, h2, rendered))
            w1, h1, committed = read_png_rgb(SCREENS_DIR / f"{name}.png")
            if (w1, h1) != (w2, h2) or committed != rendered:
                diff_count, bbox, side = compare_images(committed, rendered, w2, h2)
                diff_path = DIFF_DIR / f"{name}-diff.png"
                write_png_rgb(diff_path, w2 * 3, h2, side)
                mismatches.append((name, diff_count, bbox, diff_path))

        if sanity_errors:
            for err in sanity_errors:
                print(f"FAIL screenshot sanity: {err}", file=sys.stderr)
            return 1

        if mismatches:
            for name, count, bbox, path in mismatches:
                print(f"FAIL screenshot drift: {name}.png ({count} px differ, bbox={bbox}) -> {path}", file=sys.stderr)
            print("Re-run bash tools/make_screens.sh after inspecting visual diffs.", file=sys.stderr)
            return 1

    print(f"PASS screenshot contract and pixel parity: {len(shots)} screens verified")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
