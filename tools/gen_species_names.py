#!/usr/bin/env python3
"""Generate tools/dex_species_names.py and species_names.h from PokeAPI CSV.

  python3 tools/gen_species_names.py --import-csv /tmp/pokemon_species_names.csv
  python3 tools/gen_species_names.py
  python3 tools/gen_species_names.py --check
"""
import csv
import os
import pathlib
import re
import sys
import unicodedata

ROOT = pathlib.Path(__file__).resolve().parent.parent
TOOLS_DIR = ROOT / "tools"
DATA_PATH = TOOLS_DIR / "dex_species_names.py"
OUT_PATH = ROOT / "species_names.h"

sys.path.insert(0, str(TOOLS_DIR))
from dex_data import DEX  # noqa: E402

LANGS = ("ES", "EN", "FR", "DE", "IT", "PT", "NL")
CSV_LANG_ID = {
    "FR": 5,
    "DE": 6,
    "ES": 7,
    "IT": 8,
    "EN": 9,
}
MAX_NAME_LEN = 19  # Combatant::name[20] minus NUL terminator


def norm_ascii(text: str) -> str:
    repl = {
        "ß": "SS",
        "ẞ": "SS",
        "œ": "OE",
        "Œ": "OE",
        "æ": "AE",
        "Æ": "AE",
        "’": "'",
        "‘": "'",
        "ʼ": "'",
        "–": "-",
        "—": "-",
        "\u2011": "-",
        "\u00a0": " ",
        "\u202f": " ",
    }
    for src, dst in repl.items():
        text = text.replace(src, dst)
    text = unicodedata.normalize("NFKD", text)
    text = "".join(ch for ch in text if not unicodedata.combining(ch))
    text = text.upper()
    text = re.sub(r"\s+", " ", text).strip()
    return text


def py_repr_str(value: str) -> str:
    escaped = value.replace("\\", "\\\\").replace('"', '\\"')
    return f'"{escaped}"'


def import_csv(csv_path: pathlib.Path) -> None:
    expected = {num: display for num, _slug, display, *_rest in DEX}
    max_dex = len(DEX)
    if sorted(expected.keys()) != list(range(1, max_dex + 1)):
        raise SystemExit("dex_data.py keys must be contiguous 1..DEX_COUNT")

    raw = {}
    with csv_path.open("r", encoding="utf-8", newline="") as f:
        reader = csv.DictReader(f)
        for row in reader:
            sid = int(row["pokemon_species_id"])
            if sid < 1 or sid > max_dex:
                continue
            lid = int(row["local_language_id"])
            if lid in CSV_LANG_ID.values():
                raw[(sid, lid)] = row["name"]

    # Sanity assertions against canonical PokeAPI rows.
    assert raw.get((1, 5)) == "Bulbizarre", f"unexpected FR #1: {raw.get((1, 5))!r}"
    assert raw.get((1, 6)) == "Bisasam", f"unexpected DE #1: {raw.get((1, 6))!r}"
    assert raw.get((1, 9)) == "Bulbasaur", f"unexpected EN #1: {raw.get((1, 9))!r}"
    assert raw.get((772, 7)) == "Código Cero", f"unexpected ES #772: {raw.get((772, 7))!r}"
    assert raw.get((772, 8)) == "Tipo Zero", f"unexpected IT #772: {raw.get((772, 8))!r}"

    missing = []
    for sid in range(1, max_dex + 1):
        for lang, lid in CSV_LANG_ID.items():
            if (sid, lid) not in raw or not raw[(sid, lid)].strip():
                missing.append((sid, lang))
    if missing:
        raise SystemExit(f"missing PokeAPI entries (first 10): {missing[:10]}")

    rows = {}
    for sid in range(1, max_dex + 1):
        en_display = expected[sid]
        en_norm = norm_ascii(raw[(sid, CSV_LANG_ID["EN"])])

        if sid == 29:
            rows[sid] = (
                "NIDORAN H",
                en_display,
                "NIDORAN F",
                "NIDORAN W",
                "NIDORAN F",
                "NIDORAN F",
                "NIDORAN F",
            )
            continue
        if sid == 32:
            rows[sid] = (
                "NIDORAN M",
                en_display,
                "NIDORAN M",
                "NIDORAN M",
                "NIDORAN M",
                "NIDORAN M",
                "NIDORAN M",
            )
            continue

        def pick(lang: str) -> str:
            cand = norm_ascii(raw[(sid, CSV_LANG_ID[lang])])
            return en_display if cand == en_norm else cand

        es_name = pick("ES")
        fr_name = pick("FR")
        de_name = pick("DE")
        it_name = pick("IT")
        pt_name = "TIPO ZERO" if sid == 772 else en_display
        nl_name = en_display

        rows[sid] = (es_name, en_display, fr_name, de_name, it_name, pt_name, nl_name)

    validate_rows(rows)

    out = [
        '"""Localized species display names derived from PokeAPI pokemon_species_names.csv.\n',
        "\n",
        "Tuple order must match enum Lang in i18n.h: ES, EN, FR, DE, IT, PT, NL.\n",
        "Regenerate with:\n",
        "  python3 tools/gen_species_names.py --import-csv <pokemon_species_names.csv>\n",
        "  python3 tools/gen_species_names.py\n",
        '"""\n\n',
        'SPECIES_NAME_LANGS = ("ES", "EN", "FR", "DE", "IT", "PT", "NL")\n\n',
        "SPECIES_NAMES = {\n",
    ]
    for sid in range(1, max_dex + 1):
        vals = ", ".join(py_repr_str(v) for v in rows[sid])
        out.append(f"    {sid}: ({vals}),\n")
    out.append("}\n")
    DATA_PATH.write_text("".join(out), encoding="utf-8")
    print(f"wrote {DATA_PATH} ({max_dex} species)")


def validate_rows(rows: dict) -> None:
    expected = {num: display for num, _slug, display, *_rest in DEX}
    if set(rows.keys()) != set(range(1, len(DEX) + 1)):
        missing = sorted(set(range(1, len(DEX) + 1)) - set(rows.keys()))
        extra = sorted(set(rows.keys()) - set(range(1, len(DEX) + 1)))
        raise SystemExit(f"species keys mismatch: missing={missing[:10]} extra={extra[:10]}")

    for sid in range(1, len(DEX) + 1):
        row = rows[sid]
        if len(row) != len(LANGS):
            raise SystemExit(f"dex {sid}: expected {len(LANGS)} names, got {len(row)}")
        if row[1] != expected[sid]:
            raise SystemExit(f"dex {sid}: EN name {row[1]!r} != DEX_TBL {expected[sid]!r}")
        for lang, name in zip(LANGS, row):
            if not name:
                raise SystemExit(f"dex {sid}/{lang}: empty name")
            if not all(32 <= ord(ch) <= 126 for ch in name):
                raise SystemExit(f"dex {sid}/{lang}: non-printable/non-ASCII name {name!r}")
            if len(name) > MAX_NAME_LEN:
                raise SystemExit(
                    f"dex {sid}/{lang}: name too long ({len(name)} > {MAX_NAME_LEN}): {name!r}"
                )


def render_header() -> str:
    from dex_species_names import SPECIES_NAME_LANGS, SPECIES_NAMES  # noqa: E402

    if tuple(SPECIES_NAME_LANGS) != LANGS:
        raise SystemExit(f"SPECIES_NAME_LANGS mismatch: {SPECIES_NAME_LANGS!r} != {LANGS!r}")
    validate_rows(SPECIES_NAMES)

    max_dex = len(DEX)
    lines = [
        "#pragma once\n",
        "#include <stdint.h>\n",
        '#include "dex.h"\n\n',
        "// GENERATED by tools/gen_species_names.py from tools/dex_species_names.py - do not edit\n\n",
        f"#define SPECIES_NAME_LANG_COUNT {len(LANGS)}\n",
        "static const char *const SPECIES_NAME_TBL[SPECIES_NAME_LANG_COUNT][DEX_COUNT + 1] = {\n",
    ]
    for li, lang in enumerate(LANGS):
        lines.append(f"  {{  // {lang}\n")
        lines.append('    "?",  // 0\n')
        for sid in range(1, max_dex + 1):
            lines.append(f"    {py_repr_str(SPECIES_NAMES[sid][li])},  // {sid}\n")
        lines.append("  },\n")
    lines.append("};\n")
    return "".join(lines)


def main() -> None:
    args = sys.argv[1:]
    if len(args) == 2 and args[0] == "--import-csv":
        import_csv(pathlib.Path(args[1]))
        return
    if args and args != ["--check"]:
        raise SystemExit("usage: gen_species_names.py [--import-csv CSV | --check]")

    text = render_header()
    if args == ["--check"]:
        if not OUT_PATH.is_file() or OUT_PATH.read_text(encoding="utf-8") != text:
            raise SystemExit("species_names.h is stale; run python3 tools/gen_species_names.py")
        print("species_names.h is current")
        return

    OUT_PATH.write_text(text, encoding="utf-8")
    print(f"wrote {OUT_PATH} ({len(DEX)} species x {len(LANGS)} langs)")


if __name__ == "__main__":
    main()
