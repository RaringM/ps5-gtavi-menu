#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) RaringM
"""Generate the menu's languages (menu_languages.h) and their tables (menu_locale_tables.h) from
config/menu-locale/*.tsv.

The menu keys display text by its English form (menu_format.h gtavi_tr): a table maps the FNV-1a hash of an
English string to its translation, ascending by hash, so the worker finds one with a binary search and
stores no English keys. A string missing from a table stays English.

Input: one TSV per language, `English<TAB>Translation` per line; `#` starts a comment line. Both columns are
UTF-8. The translation `@english` explicitly keeps the English wording. The first line names the language:
`#language<TAB>code<TAB>English name<TAB>own name`,
for example `#language\t1\tSpanish\tEspa\u00f1ol`. The code is what the preferences store, so it never changes
once a build has shipped with it; 0 is English and 2 is Test Text, both built in.

dcat_heading_words.h gives the catalog service each wardrobe heading's word in each language, so Search matches a
heading as the menu shows it.

menu_languages.h lists the languages in the order Settings > Language shows them: English, each file by its code,
Test Text last (a layout-check build alone offers it). GTAVI_LANG_<NAME> is a language's position there, from its
English name; GTAVI_LANG_CODES and GTAVI_LANG_NAMES are each position's code and own name.

Checks (a failure stops the generator, writing nothing):

- every English key is a string literal in the menu's sources (every .c and .h under src/, adjacent
  literals joined as C joins them, a macro that stands for a string included), so a renamed row cannot
  keep a stale translation (a released copy knows the keys of the sources it leaves out: ELSEWHERE);
- no key appears twice, and no translation is empty;
- no other literal in those sources has the same hash as a key (it would be shown translated);
- every file has its language line, with a code of its own (not 0 or 2, at most 255) and an English name of its own;
- a translation has the placeholders of its English ({0} to {9}, gtavi_put_fmt's), each as often, in any order;
- an English pattern's placeholders run from {0} with no gap (ten at most, since a slot is one digit).

`--untranslated LANG` lists the literals that look like display text (a capital or a space, two letters) and
have no translation in LANG: a starting point for a translator, not an exact list (ids and ini keys
appear too, and composed text is not keyed at all).
"""

from __future__ import annotations

import json
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from gtavi_tools import generator, licence
from gtavi_tools.locale_inventory import COUNT_CONTEXTS, SLOT

ROOT = Path(__file__).resolve().parents[2]
SOURCES = ROOT / "src"
GENERATED = ROOT / "src/generated"
LOCALE_DIR = ROOT / "config/menu-locale"
OUT_NAME = "menu_locale_tables.h"
LANGUAGES_NAME = "menu_languages.h"
HEADINGS_NAME = "dcat_heading_words.h"
HEADINGS_CONTEXT = "Wardrobe"  # studio_pages.c cs_heading_word
USE_ENGLISH = "@english"
ENGLISH, TEST = (0, "English", "English"), (2, "Test", "Test Text")  # built in: (code, English name, own name)
LANGUAGE_RE = re.compile(r"#language\t([0-9]+)\t([^\t]+)\t([^\t]+)")
LOCALE_FILENAME = re.compile(r"[a-z]{2,8}(?:-[a-z0-9]{1,8})*\.tsv")
ENGLISH_NAME = re.compile(r"[A-Za-z][A-Za-z0-9]*(?:[ -][A-Za-z0-9]+)*")
DISPLAY_NAME_BYTES = 47  # GTAVI_SCENE_VALUE minus its terminator

# The sources a released copy leaves out, and the keys that only they hold. Where such a source is absent, its keys count
# as present, so their lines stay in the table and every other line is still held to the sources that are there.
ELSEWHERE = {
    "menu/features/studio/studio_pages_fitting.c": (
        "Subject",
        "Return to Captured Look",
        "Who the fitting room dresses. Its card says what it can wear.",
        "Left/Right: the garments this subject can wear.",
        "Left/Right: how the garment is worn. A proposal only.",
        "Puts the proposed state on the subject, then reads it back.",
        "Puts back the look captured before, then reads it back.",
        "Fitting",
        "Fitting Room",
        "No subject to fit",
        "Capture the current look first, so there is one to return to",
        "No captured look to return to",
        "The subject changed. Open the fitting room again.",
        "Nothing this subject can wear here",
        "Fitting room",
        "Captured look",
        "Garments this subject cannot take are left out of the list. Nothing here changes the subject.",
        "A proposal only. Returned means read back as the captured look, not a garment taken off.",
        "Because",
        "Can wear",
        "Layer",
        "Left out",
        "Not worn",
        "Proposed",
        "Worn now",
    ),
    # A weather type has this name too, but in a table that joins its names into one string, which is not split here.
    "generated/catalog_paint_names_text.h": ("Misty",),
}

# A comment and a line continuation are no token (neither group matches).
TOKEN_RE = re.compile(r'//[^\n]*|/\*.*?\*/|\\\n|\'(?:\\.|[^\'\\\n])*\'|"((?:\\.|[^"\\\n])*)"|(\w+|\S)', re.S)
DEFINE_RE = re.compile(r"^[ \t]*#[ \t]*define[ \t]+(\w+)(\([^)\n]*\))?((?:\\\n|[^\n])*)", re.M)
ESC_RE = re.compile(r"\\(x[0-9a-fA-F]+|[0-7]{1,3}|.)", re.S)
SIMPLE = {"n": "\n", "t": "\t", "r": "\r", "0": "\0", "\\": "\\", '"': '"', "'": "'", "a": "\a", "?": "?"}


def fnv1a(data: bytes) -> int:
    h = 2166136261
    for b in data:
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def unescape(body: str) -> bytes:
    out = bytearray()
    pos = 0
    for m in ESC_RE.finditer(body):
        out += body[pos : m.start()].encode()
        e = m.group(1)
        if e[0] == "x":
            out.append(int(e[1:], 16) & 0xFF)
        elif e[0] in "01234567":
            out.append(int(e, 8) & 0xFF)
        else:
            out += SIMPLE.get(e, e).encode()
        pos = m.end()
    out += body[pos:].encode()
    return bytes(out)


def literals(text: str) -> list[bytes]:
    """Every string literal in a C file, adjacent literals joined (comments between them allowed)."""
    found: list[bytes] = []
    cur: bytearray | None = None
    for m in TOKEN_RE.finditer(text):
        if m.group(1) is not None:
            part = unescape(m.group(1))
            cur = bytearray(part) if cur is None else cur + part
        elif m.group(2) is not None or m.group(0).startswith("'"):
            if cur is not None:
                found.append(bytes(cur))
                cur = None
        # comments neither end nor start a literal run
    if cur is not None:
        found.append(bytes(cur))
    return found


def string_macros(texts) -> dict[str, str]:
    """The macros of these C sources that stand for a string, each as the literal it stands for: `"..."`, a run of
    literals and other such macros, or a number made a string (`TEXT(LIMIT)`, where TEXT reaches `#x`)."""
    plain, makers = {}, {}
    for text in texts:
        for name, params, body in DEFINE_RE.findall(text):
            if params:
                makers[name] = (params.strip("()"), body.strip())
            else:
                plain[name] = [m[0] for m in TOKEN_RE.finditer(body) if m[1] is not None or m[2]]

    def quotes(maker: str) -> bool:
        """Whether maker(x) is x made a string, itself or through another macro."""
        param, body = makers.get(maker, ("", ""))
        through = re.fullmatch(rf"(\w+)\({param}\)", body)
        return bool(param) and (body == f"#{param}" or (bool(through) and through[1] != maker and quotes(through[1])))

    def written(name: str, seen: tuple[str, ...]) -> str | None:
        tokens = plain.get(name)
        if not tokens or name in seen:
            return None
        if len(tokens) == 4 and tokens[1] == "(" and tokens[3] == ")" and quotes(tokens[0]):
            value = plain.get(tokens[2], [])
            return f'"{value[0]}"' if len(value) == 1 and value[0].isdecimal() else None
        parts = [t if t[0] == '"' else written(t, (*seen, name)) for t in tokens]
        return None if None in parts else " ".join(parts)

    found = {name: written(name, ()) for name in plain}
    return {name: text for name, text in found.items() if text}


def write_out(text: str, macros: dict[str, str]) -> str:
    """C source with each string macro written out as its literal, so that a sentence joined by one is read whole.
    Lines keep their numbers."""
    if not any(name in text for name in macros):
        return text
    out, at, before = [], 0, ""
    for m in TOKEN_RE.finditer(text):
        if m[2] in macros and before != "define":
            out += [text[at : m.start()], macros[m[2]]]
            at = m.end()
        before = m[2] or before
    return "".join([*out, text[at:]])


def read_sources(menu: Path, glob: str = "*.[ch]") -> dict[Path, str]:
    """The C sources under a folder that match glob, their string macros written out."""
    texts = {f: f.read_text(encoding="utf-8") for f in sorted(menu.rglob("*.[ch]"))}
    macros = string_macros(texts.values())
    return {f: write_out(text, macros) for f, text in texts.items() if f.match(glob)}


def elsewhere() -> set[bytes]:
    """The keys of the sources this tree does not have (ELSEWHERE)."""
    return {key.encode() for source, keys in ELSEWHERE.items() if not (SOURCES / source).exists() for key in keys}


def corpus(probes: Path | None = None) -> set[bytes]:
    """String literals from C sources, release and held names, or the supplied probes alone."""
    if probes is None:
        files = [*SOURCES.rglob("*.[ch]"), SOURCES / "menu/core/units.def", SOURCES / "menu/core/worker_held.def"]
    else:
        files = list(probes.glob("*.[ch]"))
    out: set[bytes] = set()
    own = (OUT_NAME, LANGUAGES_NAME, HEADINGS_NAME)
    texts = {f: f.read_text(encoding="utf-8", errors="replace") for f in sorted(files) if f.name not in own}
    macros = string_macros(texts.values())
    for f, text in texts.items():
        out.update(literals(text))  # as it stands too: the load tip looks up what follows its opening macro
        whole = write_out(text, macros)
        if whole != text:
            out.update(literals(whole))
        if f.name == "catalog_vehicles.c":
            m = re.search(r"\bgtavi_vehicle_fact_strings\s*\[[^\]]*\]\s*=\s*(.*?);", text, re.S)
            if m:
                for raw in literals(m.group(1)):
                    out.update(part for part in raw.split(b"\0") if part)
    return out


def read_tsv(path: Path, *, resolve_identity: bool = True) -> list[tuple[str, str]]:
    """(key, translation) per line. A line with a third column is a context line: its key is the context, the
    byte 0x04 and the English (gettext's convention), looked up by gtavi_tr_in."""
    rows: list[tuple[str, str]] = []
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        parts = line.split("\t")
        if len(parts) not in (2, 3) or not all(p.strip() for p in parts):
            raise SystemExit(f"{path.name}:{n}: expected 'English<TAB>Translation[<TAB>context]'")
        value = parts[0] if resolve_identity and parts[1] == USE_ENGLISH else parts[1]
        rows.append((f"{parts[2]}\x04{parts[0]}" if len(parts) == 3 else parts[0], value))
    return rows


def word_contexts(files) -> set[str]:
    """The titles of the catalogs whose names are menu words (`.menu_words = 1`): the contexts a line may name."""
    out = set()
    for f in files:
        text = _blank_comments(f.read_text(encoding="utf-8", errors="replace"))
        for m in re.finditer(r"\.menu_words\s*=\s*1\b", text):
            depth, i = 0, m.start()
            while i > 0 and depth >= 0:
                i -= 1
                depth += (text[i] in ")}]") - (text[i] in "({[")
            t = re.search(r'\.title\s*=\s*"((?:\\.|[^"\\])*)"', text[i : m.start()])
            if t:
                out.add(t.group(1))
    return out


def locale_files(locale_dir: Path) -> list[Path]:
    """The tracked inputs in a checkout, or all files in an explicit fixture or source archive."""
    if locale_dir != LOCALE_DIR or not (ROOT / ".git").exists():
        return sorted(locale_dir.glob("*.tsv"))
    paths = subprocess.check_output(
        ["git", "ls-files", "-z", "--", ":(glob)config/menu-locale/*.tsv"], cwd=ROOT, text=True
    )
    return [ROOT / path for path in paths.split("\0") if path]


def language_symbol(name: str) -> str:
    return name.upper().replace(" ", "_").replace("-", "_")


def languages(locale_dir: Path) -> list[tuple[int, str, str, Path]]:
    """Each language file's (code, English name, own name, path), by code."""
    found: list[tuple[int, str, str, Path]] = []
    displays = {ENGLISH[2].casefold(), TEST[2].casefold()}
    for path in locale_files(locale_dir):
        if not LOCALE_FILENAME.fullmatch(path.name):
            raise SystemExit(f"{path.name}: expected a lowercase language tag filename, such as es.tsv or pt-br.tsv")
        lines = path.read_text(encoding="utf-8").splitlines()
        m = LANGUAGE_RE.fullmatch(lines[0]) if lines else None
        if not m:
            raise SystemExit(f"{path.name}:1: expected '#language<TAB>code<TAB>English name<TAB>own name'")
        code, name, own = int(m.group(1)), m.group(2), m.group(3)
        if code in (ENGLISH[0], TEST[0]) or code > 255:
            raise SystemExit(f"{path.name}: code {code} is not free (0 is English, 2 is Test Text; at most 255)")
        if not ENGLISH_NAME.fullmatch(name):
            raise SystemExit(f"{path.name}: English name must use words separated by a space or hyphen")
        if not own.isprintable() or own.strip() != own or len(own.encode()) > DISPLAY_NAME_BYTES:
            raise SystemExit(
                f"{path.name}: display name must be printable, trimmed and at most {DISPLAY_NAME_BYTES} UTF-8 bytes"
            )
        symbol = language_symbol(name)
        for other in found:
            if other[0] == code or language_symbol(other[1]) == symbol:
                raise SystemExit(f"{path.name}: code {code} or name {name} is also {other[3].name}'s")
        if symbol in (language_symbol(ENGLISH[1]), language_symbol(TEST[1])):
            raise SystemExit(f"{path.name}: the name {name} is built in")
        if own.casefold() in displays:
            raise SystemExit(f"{path.name}: duplicate display name {own!r}")
        displays.add(own.casefold())
        found.append((code, name, own, path))
    return sorted(found)


def c_literal(s: str) -> str:
    """ASCII C literal; a \\x escape followed by a hex digit closes and reopens the literal."""
    out = ['"']
    prev_hex = False
    for b in s.encode():
        ch = chr(b)
        if b >= 0x80 or b < 0x20:
            out.append(f"\\x{b:02x}")
            prev_hex = True
            continue
        if prev_hex and ch in "0123456789abcdefABCDEF":
            out.append('" "')
        prev_hex = False
        out.append("\\" + ch if ch in '"\\' else ch)
    out.append('"')
    return "".join(out)


def pattern_problems(texts: list[str]) -> list[str]:
    """English patterns (gtavi_put_fmt's) whose placeholders are not {0} up to some {k} without a gap: a
    miscounted site is caught here rather than shown with a slot that writes nothing. And any text written in
    Test Text's own form, "[...]", which Test Text passes unchanged as an already-written sentence."""
    out = []
    for t in texts:
        if len(t) > 1 and t[0] == "[" and t[-1] == "]":
            out.append(f"the text '{t}' is written in Test Text's form [...], which Test Text would not mark")
        used = sorted({int(x[1]) for x in SLOT.findall(t)})
        if used and used != list(range(len(used))):
            out.append(
                f"the pattern '{t}' uses {{{'}, {'.join(map(str, used))}}}: its placeholders start at {{0}} with no gap"
            )
    return out


def count_formats(files) -> set[str]:
    "The English keys explicitly declared to take a one/other form."
    counted = set()
    for path in files:
        text = _blank_comments(path.read_text(encoding="utf-8", errors="replace"))
        for marker in re.finditer(r"\bGTAVI_COUNT_FORMAT\s*\(", text):
            counted.update(word.decode() for word in literals(_args(text, marker.end())[0]))
    return counted


def heading_words(langs) -> str:
    """The header of the wardrobe headings' words, each beside its English heading."""
    headings = [h.decode() for h in literals((GENERATED / "dcat_wardrobe.c").read_text(encoding="utf-8")) if h]
    lines = [
        *licence.header("//"),
        "// Generated by tools/gen/gen_gtavi_menu_locale.py from config/menu-locale/*.tsv; do not edit.",
        "// Each wardrobe heading with a word in a menu language (its Language code), for the catalog service's Search.",
        "#pragma once",
        "",
        "static const struct {",
        "  int language;",
        "  const char* heading;",
        "  const char* word;",
        "} k_heading_words[] = {",
    ]
    for code, _, _, path in langs:
        words = dict(read_tsv(path))
        for h in headings:
            word = words.get(f"{HEADINGS_CONTEXT}\x04{h}", words.get(h, h))
            if word != h:
                lines.append(f"    {{{code}, {c_literal(h)}, {c_literal(word)}}},")
    return "\n".join([*lines, "};", ""])


def build(locale_dir: Path = LOCALE_DIR, probes: Path | None = None) -> tuple[dict[str, str], dict]:
    """Both headers' text by file name, and a summary."""
    langs = languages(locale_dir)
    order = [ENGLISH] + [(c, n, o) for c, n, o, _ in langs] + [TEST]
    # the languages' own names are menu text too (Settings > Language), written to menu_languages.h below
    lits = corpus(probes) | {o.encode() for _, _, o in order}
    if probes is None:
        lits |= elsewhere()
    files = sorted(SOURCES.rglob("*.c") if probes is None else probes.glob("*.c"))
    contexts = word_contexts(files)
    counted = count_formats(files)
    bad = pattern_problems(sorted(x.decode("utf-8", "replace") for x in lits))
    if bad:
        raise SystemExit(bad[0])
    by_hash: dict[int, set[bytes]] = {}
    for lit in lits:
        by_hash.setdefault(fnv1a(lit), set()).add(lit)
    head = [
        *licence.header("//"),
        "// Generated by tools/gen/gen_gtavi_menu_locale.py from config/menu-locale/*.tsv;",
        "// do not edit. FNV-1a of the English text -> its translation, ascending by hash (menu_format.c gtavi_tr).",
        "#pragma once",
        "",
        "#include <stdint.h>",
        "",
    ]
    lines = list(head)
    summary: dict = {"literals": len(lits)}
    tables = []
    for code, name, _, path in langs:
        lang = path.stem
        ident = lang.replace("-", "_")
        rows = read_tsv(path, resolve_identity=False)
        seen: dict[int, str] = {}
        table: list[tuple[int, str | None, str]] = []
        plain = {en for en, _ in rows}
        for en, tr in rows:
            ctx, _, word = en.rpartition("\x04")
            identity = tr == USE_ENGLISH
            if not identity and sorted(SLOT.findall(word)) != sorted(SLOT.findall(tr)):
                raise SystemExit(f"{path.name}: '{tr}' does not have the placeholders of '{en}'")
            key = en.encode()
            if ctx:
                if word not in plain:
                    raise SystemExit(f"{path.name}: '{word}' in context '{ctx}' has no plain line")
                if ctx in COUNT_CONTEXTS:
                    if word not in counted:
                        raise SystemExit(f"{path.name}: '{word}' has no declared count forms")
                elif ctx not in contexts:
                    raise SystemExit(f"{path.name}: context '{ctx}' of '{word}' is no menu_words catalog's title")
                if not identity and tr.encode() in lits:
                    raise SystemExit(f"{path.name}: '{tr}' (context '{ctx}') is also English the menu looks up")
                key = word.encode()
            if key not in lits:
                raise SystemExit(f"{path.name}: '{en}' is not a string in the menu's sources (stale?)")
            key = en.encode()
            h = fnv1a(key)
            if h in seen:
                raise SystemExit(f"{path.name}: '{en}' twice" if seen[h] == en else f"{path.name}: hash clash '{en}'")
            others = by_hash.get(h, set()) - {key}
            if others:
                raise SystemExit(f"{path.name}: '{en}' shares its hash with {sorted(others)!r}")
            seen[h] = en
            if ctx or not identity:
                table.append((h, None if identity else tr, en))
        table.sort(key=lambda row: row[0])
        growth = max(((len(tr) / len(en), en) for _, tr, en in table if tr is not None), default=(1.0, ""))
        summary[lang] = {"code": code, "entries": len(rows), "most_growth": f"{growth[0]:.2f}x {growth[1]!r}"}
        if not table:
            continue
        up = ident.upper()
        lines.append(f"#define GTAVI_LOCALE_{up}_COUNT {len(table)}u")
        lines.append(f"static const uint32_t k_locale_{ident}_keys[GTAVI_LOCALE_{up}_COUNT] = {{")
        lines += [f"    0x{h:08x}u,  // {en.replace(chr(4), ': ')}" for h, _, en in table]
        lines.append("};")
        lines.append(f"static const char* const k_locale_{ident}_text[GTAVI_LOCALE_{up}_COUNT] = {{")
        lines += [f"    {c_literal(tr) if tr is not None else '0'}," for _, tr, _ in table]
        lines.append("};")
        lines.append("")
        tables.append(
            f"[GTAVI_LANG_{language_symbol(name)}] = {{k_locale_{ident}_keys, k_locale_{ident}_text, GTAVI_LOCALE_{up}_COUNT}}"
        )
    lines.append("// Each language's table by its position (menu_languages.h); English and Test Text have none.")
    lines.append(f"#define GTAVI_LANG_TABLES {{{', '.join(tables)}}}")
    lines.append("")
    languages_h = [
        *licence.header("//"),
        "// Generated by tools/gen/gen_gtavi_menu_locale.py from the language line of config/menu-locale/*.tsv;",
        "// do not edit. The order Settings > Language shows: English, each file by its code, Test Text last (offered",
        "// only in a layout-check build). GTAVI_LANG_<NAME> is a position; the preferences store its code.",
        "#pragma once",
        "",
    ]
    languages_h += [f"#define GTAVI_LANG_{language_symbol(name)} {i}" for i, (_, name, _) in enumerate(order)]
    languages_h += [
        f"#define GTAVI_LANGS {len(order)}",
        f"#define GTAVI_LANG_CODES {{{', '.join(str(c) for c, _, _ in order)}}}",
        f"#define GTAVI_LANG_NAMES {{{', '.join(c_literal(o) for _, _, o in order)}}}",
        "",
    ]
    return {
        OUT_NAME: "\n".join(lines),
        LANGUAGES_NAME: "\n".join(languages_h),
        HEADINGS_NAME: heading_words(langs),
    }, summary


def untranslated(lang: str) -> list[str]:
    done = {en for en, _ in read_tsv(LOCALE_DIR / f"{lang}.tsv")}
    text = re.compile(r"^(?=.*[A-Za-z]{2})(?=.*[A-Z ]).{2,}$")
    out = []
    for lit in sorted(corpus()):
        s = lit.decode("utf-8", "replace")
        if s not in done and text.match(s) and "%" not in s and "\n" not in s:
            out.append(s)
    return out


# --- Coverage of the text the menu walk does not reach: run only by --coverage and its test. ---
#
# The scan finds every array of src/menu whose initializer holds a string literal and every place a listed writer is
# handed text. ARRAY_CLASSES must classify each array the walk misses or the coverage check fails.
# A key is a file (every array in it), (file, name) at file scope, or
# (file, function, name) in a block. A class is "shown" (the player reads its texts), "keywords: <whose>" (words of a
# file, never shown) or "walked: <how>" (the walk reaches its rows another way).

# The functions that put menu text in front of the player, and which argument (from 0) is the text.
TEXT_WRITERS = {
    "gtavi_worker_toast": 2,
    "gtavi_menu_core_toast": 2,
    "gtavi_toast_push": 3,
    "gtavi_keyboard_toast": 1,
    "gtavi_op_set": 2,
    "gtavi_tk_fail": 2,
    "gtavi_detail_word_add": 2,
    "gtavi_detail_word": 1,
    "gtavi_put_fmt": 1,
    "gtavi_put_count_fmt": 1,
    "gtavi_toast_push_formatted": 3,
    "gtavi_worker_toast_formatted": 2,
    "gtavi_course_end": 2,
    "people_all_count": 0,
    "gtavi_tp_not_ready": 1,
}
# A detail card's value is shown as written (menu_detail.h): a literal handed to these is a menu word that is never
# looked up, so the test refuses it unless listed here by (file, function) with why.
VALUE_WRITERS = {"gtavi_detail_field_add": 2, "gtavi_detail_name_add": 2, "gtavi_detail_meter_add": 2}
VALUE_LITERALS: dict[tuple[str, str], str] = {}
# A detail card's field label is looked up as written (menu_detail.h): the label argument of each.
LABEL_WRITERS = {"gtavi_detail_field_add": 1, "gtavi_detail_word_add": 1, "gtavi_detail_meter_add": 1}
CARD_LABEL = 19  # a detail card's label (menu_detail.h GTAVI_DETAIL_LABEL 20): what a label's line must fit
CARD_VALUE = 27  # a detail card's value (menu_detail.h GTAVI_DETAIL_VALUE 28): what a word's line must fit
TOAST_FIELD = 55  # the scene's toast field (menu_scene.h text[56], GTAVI_TOAST_TEXT): what a Spanish line must fit
SHOWN = "shown"
KEYED_PROSE = {
    "features/mod_shop/mod_shop_pages_builds.c": {
        "bld_apply_reason",
        "bld_batch_tail",
        "bld_batch_text",
        "bld_page_title",
        "bld_save_describe",
        "bld_save_op",
    },
    "features/mod_shop/mod_shop_pages_parts.c": {
        "parts_notice",
        "parts_publish",
        "parts_unnamed_describe",
    },
    "features/people/people_pages_animations.c": {"areg_dict_card"},
    "features/player/player_pages.c": {"cash_op", "cash_typed_status"},
    "features/player/player_telekinesis.c": {"gtavi_tk_hint"},
    "features/spawning/spawning_objects.c": {"gtavi_obj_batch_finish"},
    "features/spawning/spawning_play_as.c": {"gtavi_play_as_model_unavailable", "gtavi_play_as_op"},
    "features/spawning/spawning_worker.c": {"gtavi_del_finish"},
    "features/studio/studio_pages.c": {"cs_disp_row"},
    "features/teleport/teleport_course.c": {
        "gtavi_course_begin",
        "gtavi_course_distance_text",
        "gtavi_course_end",
        "gtavi_course_notice_name",
        "gtavi_course_score",
    },
    "features/teleport/teleport_pages.c": {"saved_count_text"},
    "features/teleport/teleport_pages_stunts.c": {"gtavi_stunt_take_op"},
    "features/vehicle/vehicle_pages_towing.c": {"tow_carriers_row"},
    "features/weapons/weapons_pages_loadouts.c": {"gtavi_weapon_kit_names", "lo_page_title"},
    "features/world/world_pages.c": {"atmo_desc"},
    "ui/menu_catalog.c": {"cat_find_run", "cat_kb_status"},
    "ui/menu_core.c": {"fav_press"},
}
_WALKED_PERSON = "walked: a person's page, test_spanish_covers_every_row_of_a_persons_page"
_KEYWORDS_THEME = "keywords: menu-theme.ini's words"
# Every other array the scan finds and the walk does not reach is shown text, listed by file.
_SHOWN = {
    "core/worker_held.c": "k_held_names restore_all_report.groups restore_all_report.names",
    "core/worker_tick.c": "gtavi_release_entries",
    "features/menu_pages.c": "k_ghost_steps",
    "features/mod_shop/mod_shop_pages_builds.c": "bld_batch_tail.k_cause bld_put_compare_body.heads bld_put_report.rows",
    "features/mod_shop/mod_shop_pages_paint_palette.c": "k_family_names",
    "features/mod_shop/mod_shop_pages_parts.c": "k_parts_shop",
    "features/mod_shop/mod_shop_paint_requests.c": "k_paint_why",
    "features/mod_shop/mod_shop_parts.c": "k_vp_lv_warning k_vp_why",
    "features/mod_shop/mod_shop_parts_list.c": "k_vp_group_names k_vp_names",
    "features/people/people_orders.c": "gtavi_actor_result_text.k",
    "features/people/people_anim.c": "gtavi_anim_entries",
    "features/people/people_chauffeur.c": "gtavi_chauffeur_op.k",
    "features/people/people_looked_at.c": "gtavi_launch_looked_at_op.k_text",
    "features/people/people_pages.c": "k_wheel_descs k_wheel_words s_kit_desc",
    "features/people/people_pages_animations.c": "k_perf_groups",
    "features/people/people_pages_nearby.c": "k_np_person_items np_call_off_row.who",
    "features/people/people_styles.c": "gtavi_actor_fight_op.k gtavi_actor_front_op.k gtavi_drunk_op.k "
    "gtavi_drunk_table gtavi_fight_table",
    "features/people/people_tasks.c": "gtavi_actor_attack_op.k gtavi_actor_face_me_op.k gtavi_actor_go_there_op.k",
    "features/player/player_money.c": "k_cash_why k_stats_why",
    "features/player/player_noclip.c": "gtavi_nc_move.k_nc_hints k_nc_title",
    "features/player/player_self.c": "gtavi_focus_refill_op.k",
    "features/player/player_telekinesis.c": "gtavi_tk_hint.k_hold gtavi_tk_hint.k_ready gtavi_tk_op.k_text",
    "features/player/player_wanted.c": "gtavi_wanted_report.k_text",
    "features/settings/settings_pages_appearance.c": "ap_cust_detail.names",
    "features/spawning/spawning_list.c": "k_spawn_why",
    "features/spawning/spawning_pages.c": "k_fact_names k_obj_items k_spawn_speed_names k_spawn_view_none "
    "s_spawn_views spawn_card_body.k_names",
    "features/spawning/spawning_objects.c": "gtavi_obj_batch_finish.k_obj_templates gtavi_obj_preset_labels k_obj_why",
    "features/spawning/spawning_play_as.c": "k_pa_results",
    "features/spawning/spawning_worker.c": "gtavi_del_finish.k_del_templates k_spawn_color",
    "features/studio/studio_outfits.c": "gtavi_of_report.k_toast",
    "features/studio/studio_pages.c": "csw_cmp_desc.k_ch k_wr_head",
    "features/studio/studio_witness.c": "gtavi_cs_witness_op.k_done gtavi_cs_witness_op.k_pending",
    "features/teleport/teleport_map.c": "gtavi_map_reveal_op.k k_blip_styles k_icon_cat_names k_msw_end",
    "features/teleport/teleport_pages.c": "return_detail.k_src",
    "features/teleport/teleport_pages_activities.c": "dive_detail.k_body",
    "features/teleport/teleport_pages_places.c": "gtavi_place_views k_near_names",
    "features/vehicle/vehicle_body.c": "k_door_cancelled gtavi_vehicle_halt_op.k",
    "features/vehicle/vehicle_enter.c": "gtavi_enter_op.k_text gtavi_enter_report.k_why",
    "features/vehicle/vehicle_handling.c": "hdl_toast.args k_hdl_cue_text k_hdl_missed k_hdl_names",
    "features/vehicle/vehicle_pages.c": "k_vctl_gear_words k_vctl_roof_words tyre_text.words",
    "features/vehicle/vehicle_pages_towing.c": "k_tow_subject_rows s_tow_level_pages",
    "features/vehicle/vehicle_weapons.c": "gtavi_vw_hint.k_hints k_vw_preset",
    "features/weapons/weapons_give.c": "gtavi_weapon_equip_op.k k_wgive_why",
    "features/weapons/weapons_loadouts.c": "gtavi_lo_report.k_toast",
    "features/weapons/weapons_pages.c": "k_weapon_top_names k_weapon_yours_names s_weapon_views "
    "weapon_browse_detail.k_names weapon_browse_detail.k_where weapon_state_page.k_body",
    "features/weapons/weapons_pages_loadouts.c": "gtavi_weapon_add_words.k gtavi_weapon_kit_names.k_list",
    "features/weapons/weapons_pickup.c": "gtavi_pickup_op.k",
    "features/weapons/weapons_return.c": "gtavi_weapon_return_op.k",
    "features/weapons/weapons_shot_effects.c": "k_shot",
    "present/hud_page.c": "draw_confirm.labels draw_desc.lead",
    "ui/menu_browser.c": "k_dv_ctl",
    "ui/menu_favorites.c": "k_wheel_slot",
    "ui/menu_info.h": "k_dir",
    "ui/menu_item.h": "kinds",
    "ui/menu_scene.c": "gtavi_scene_build.tags",
    "features/world/world_pages.c": "k_clear_asks",
}
ARRAY_CLASSES: dict = {
    "core/menu_prefs.c": "keywords: the prefs.ini file's words",
    "core/menu_prefs_write.h": "keywords: the prefs.ini file's words",
    "ui/menu_theme_ini.c": _KEYWORDS_THEME,
    ("features/settings/settings_pages_appearance.c", "ap_density_ini"): _KEYWORDS_THEME,
    ("features/settings/settings_pages_appearance.c", "ap_text_ini"): _KEYWORDS_THEME,
    ("features/settings/settings_pages_appearance.c", "ap_theme_ini"): _KEYWORDS_THEME,
    ("features/people/people_pages.c", "s_people_items"): _WALKED_PERSON,
    ("core/worker_notify.c", "k_tip_text"): "the tip is translated after its fixed opening",
    ("ui/menu_keyboard.c", "k_layouts"): "walked: the keyboard's key rows, shown as written",
    **{(f, *n.split(".")): SHOWN for f, names in _SHOWN.items() for n in names.split()},
}

_ARRAY_RE = re.compile(r"\b(\w+)\s*(?:\[[^\]\n;]*\])+\s*=\s*\{")
_DEF_INCLUDE = re.compile(r'#include "(\w+\.def)"')
_OP_STATE_RE = re.compile(r"\bgtavi_op_state\s*\*?\s*(?:const\s+)?(\w+)")
_LITERALS_ONLY = re.compile(r'^(?:[^"?]*\?\s*)?(?:"(?:\\.|[^"\\])*"\s*)+(?::\s*(?:"(?:\\.|[^"\\])*"\s*)+)?$', re.S)
# Display text as `untranslated` reads it, and not a hash written as one ("0x7408B51726CF6CC1:27263").
_DISPLAY = re.compile(r"^(?!0x[0-9A-Fa-f]+\b)(?=.*[A-Za-z]{2})(?=.*[A-Z ]).{2,}$")
_ELEMENT = re.compile(r"^&?(\w+)\s*\[[^\]]*\](?:\s*(?:\.|->)\s*\w+)?$", re.S)


def _blank_comments(text: str) -> str:
    return re.sub(r"//[^\n]*|/\*.*?\*/", lambda m: re.sub(r"[^\n]", " ", m.group()), text, flags=re.S)


def _string_end(text: str, i: int) -> int:
    """The index of the quote that closes the string literal opening at i."""
    i += 1
    while text[i] != '"':
        i += 2 if text[i] == "\\" else 1
    return i


def _close(text: str, i: int) -> int:
    """The index just past the bracket that closes the one before i."""
    depth = 1
    while depth and i < len(text):
        if text[i] == '"':
            i = _string_end(text, i)
        depth += (text[i] in "({[") - (text[i] in ")}]")
        i += 1
    return i


def _args(text: str, start: int) -> list[str]:
    """The top-level arguments of the call whose '(' ends just before start."""
    end = _close(text, start)
    args, depth, cur, i = [], 0, "", start
    while i < end - 1:
        c = text[i]
        if c == '"':
            j = _string_end(text, i)
            cur += text[i : j + 1]
            i = j + 1
            continue
        depth += (c in "({[") - (c in ")}]")
        if c == "," and depth == 0:
            args.append(cur.strip())
            cur = ""
        else:
            cur += c
        i += 1
    return [*args, cur.strip()]


def _stmt_end(text: str, start: int) -> int:
    """Index of the first unquoted ';' at or after ``start`` (or ``len(text)`` if none)."""
    i = start
    n = len(text)
    while i < n:
        c = text[i]
        if c == '"':
            i = _string_end(text, i) + 1
            continue
        if c == "'":
            i += 1
            while i < n and text[i] != "'":
                i += 2 if text[i] == "\\" else 1
            i += 1
            continue
        if c == ";":
            return i
        i += 1
    return n


def _functions(code: str) -> list[tuple[int, int, str, str]]:
    """(body start, body end, name, header) of every function definition."""
    out, depth, last, i = [], 0, 0, 0
    while i < len(code):
        c = code[i]
        if c == '"':
            i = _string_end(code, i) + 1
            continue
        if c == "{" and depth == 0:
            header = re.sub(r"(?m)^\s*#[^\n]*(?:\\\n[^\n]*)*", "", code[last:i])
            header = re.sub(r"__attribute__\s*\(\(.*?\)\)", "", header)  # not the function's name
            m = re.search(r"(\w+)\s*\(([^(){};]*)\)\s*$", header)
            if m and not header.rstrip().endswith("="):
                end = _close(code, i + 1)
                out.append((i, end, m.group(1), m.group(2)))
                last = i = end
                continue
        depth += (c == "{") - (c == "}")
        if depth == 0 and c in ";}":
            last = i + 1
        i += 1
    return out


def coverage_scan(menu: Path = SOURCES / "menu") -> dict:
    """What the coverage report and its test read: arrays (key -> texts, line), the walked ones, every text handed
    to a writer (file, line, writer, family, expression, function), the wrappers (file, function, writer) and the
    writers called."""
    files = {f.relative_to(menu).as_posix(): text for f, text in read_sources(menu).items()}
    arrays, walked, texts, wrappers, called, values, labels = {}, set(), [], [], set(), [], set()
    label_uses = []
    unkeyed_prose = []
    for rel, text in files.items():
        code = _blank_comments(text)
        funcs = _functions(code)

        def scope(pos, funcs=funcs):
            return next((f for f in funcs if f[0] < pos < f[1]), None)

        macro_args = set()
        for m in re.finditer(r"\b\w+_F\(", code):
            macro_args.update(_args(code, m.end())[1:])
        for m in _ARRAY_RE.finditer(code):
            body = code[m.end() : _close(code, m.end()) - 1]
            strings = [x.decode() for x in literals(_DEF_INCLUDE.sub("", body))]
            for inc in _DEF_INCLUDE.findall(body):
                inc_text = (menu / rel).parent.joinpath(inc).read_text("utf-8")
                if inc == "worker_held.def":
                    for row in re.finditer(r"\bGTAVI_HELD_BIT(?:_BY)?\s*\(", _blank_comments(inc_text)):
                        args = _args(_blank_comments(inc_text), row.end())
                        if len(args) >= 4:
                            strings.extend(x.decode() for x in literals(args[3]))
                else:
                    strings.extend(x.decode() for x in literals(inc_text))
            if not any(re.search("[A-Za-z]{2}", t) for t in strings):
                continue
            f, name = scope(m.start()), m.group(1)
            key = (rel, f[2], name) if f else (rel, name)
            arrays[key] = (strings, code.count("\n", 0, m.start()) + 1)
            if name in macro_args or re.search(rf"[.>](?:options|items)\s*=\s*&?{name}\b", code):
                walked.add(key)
        family = rel.split("/")[1] if rel.startswith("features/") else rel.split("/")[0]
        for f in funcs:
            body = code[f[0] : f[1]]
            if f[2] in KEYED_PROSE.get(rel, ()):
                for call in re.finditer(r"\bgtavi_put\s*\(", body):
                    args = _args(body, call.end())
                    if (
                        len(args) > 1
                        and re.search(r"[A-Za-z]{2}", " ".join(word.decode() for word in literals(args[1])))
                        and _LITERALS_ONLY.fullmatch(args[1])
                    ):
                        line = code.count("\n", 0, f[0] + call.start()) + 1
                        unkeyed_prose.append(f"{rel}:{line} {f[2]}: prose must use the complete template")
            ops = set(_OP_STATE_RE.findall(f[3] + body))
            params = set(re.findall(r"const char\s*\*\s*(\w+)", f[3]))
            for w, at in TEXT_WRITERS.items():
                for m in re.finditer(rf"\b{w}\s*\(", body):
                    called.add(w)
                    args = _args(body, m.end())
                    expr = args[at] if at < len(args) else ""
                    if expr in params:  # a writer handing on its own text: its callers are counted
                        if f[2] not in TEXT_WRITERS:
                            wrappers.append((rel, f[2], w))
                        continue
                    texts.append((rel, code.count("\n", 0, f[0] + m.start()) + 1, w, family, expr, f[2]))
            for w, at in VALUE_WRITERS.items():
                for m in re.finditer(rf"\b{w}\s*\(", body):
                    args = _args(body, m.end())
                    expr = args[at] if at < len(args) else ""
                    if any(re.search("[A-Za-z]{2}", x.decode()) for x in literals(expr)):
                        values.append((rel, code.count("\n", 0, f[0] + m.start()) + 1, w, f[2], expr))
            for w, at in LABEL_WRITERS.items():
                for m in re.finditer(rf"\b{w}\s*\(", body):
                    args = _args(body, m.end())
                    if at < len(args):
                        if _LITERALS_ONLY.match(args[at]):
                            labels.update(x.decode() for x in literals(args[at]))
                        line = code.count("\n", 0, f[0] + m.start()) + 1
                        label_uses.append((rel, line, w, f[2], args[at]))
            for m in re.finditer(r"\b(\w+)\s*(?:->|\.)\s*(text|cancel_verb)\s*=\s*", body):
                if m.group(1) in ops:
                    end = _stmt_end(body, m.end())
                    line = code.count("\n", 0, f[0] + m.start()) + 1
                    writer = "a result's text" if m.group(2) == "text" else "an op's Cross hint"
                    texts.append((rel, line, writer, family, body[m.end() : end].strip(), f[2]))
            # The question a worker shows in place of a row's own (menu_nav.h confirm_text).
            for m in re.finditer(r"\bstate\.confirm_text\s*=\s*", body):
                end = _stmt_end(body, m.end())
                line = code.count("\n", 0, f[0] + m.start()) + 1
                texts.append((rel, line, "a question", family, body[m.end() : end].strip(), f[2]))
    return {
        "arrays": arrays,
        "walked": walked,
        "texts": texts,
        "wrappers": wrappers,
        "called": called,
        "values": values,
        "labels": labels,
        "label_uses": label_uses,
        "unkeyed_prose": unkeyed_prose,
    }


def coverage_problems(menu: Path = SOURCES / "menu", whole: bool = True) -> list[str]:
    """What the coverage test fails on: an array the list does not class, a function outside the list that hands its
    own text to a listed writer, and (for the whole menu, not a sample) a list line whose array is gone and a listed
    writer with no call left."""
    scan = coverage_scan(menu)
    arrays, files = scan["arrays"], {k[0] for k in scan["arrays"]}
    out = [f"not classed: {'.'.join(k)}" for k in arrays if k not in scan["walked"] and array_class(k) is None]
    out += scan["unkeyed_prose"]
    out += [f"a wrapper not in TEXT_WRITERS: {rel} {f} hands its text to {w}" for rel, f, w in scan["wrappers"]]
    out += [
        f"a literal value never looked up: {rel}:{line} {w}({' '.join(expr.split())}): a menu word goes through gtavi_detail_word_add"
        " (or gtavi_detail_word); data stays, listed in VALUE_LITERALS with why"
        for rel, line, w, f, expr in scan["values"]
        if (rel, f) not in VALUE_LITERALS
    ]
    if whole:
        out += [
            f"stale: {k if isinstance(k, str) else '.'.join(k)}"
            for k in ARRAY_CLASSES
            if k not in arrays and k not in files
        ]
        out += [f"no call left: {w}" for w in TEXT_WRITERS if w not in scan["called"]]
    return sorted(out)


def array_class(key: tuple) -> str | None:
    return ARRAY_CLASSES.get(key) or ARRAY_CLASSES.get(key[0])


def _text_kind(scan: dict, rel: str, func: str, expr: str) -> tuple[str, list[str]]:
    if _LITERALS_ONLY.match(expr):
        return "literal", [x.decode() for x in literals(expr)]
    m = _ELEMENT.match(expr)
    if m:
        for key in ((rel, func, m.group(1)), (rel, m.group(1))):
            if key in scan["arrays"] and array_class(key) == SHOWN:
                return "table", scan["arrays"][key][0]
    return "composed", []


_DIRECT_LOOKUPS = (
    (re.compile(r"\bgtavi_tr\s*\("), 0, "gtavi_tr"),
    (re.compile(r"\bgtavi_put_tr\s*\("), 1, "gtavi_put_tr"),
    (re.compile(r"\bgtavi_tr_copy\s*\("), 2, "gtavi_tr_copy"),
)


def direct_lookup_missing(lang: str, menu: Path = SOURCES / "menu") -> list[str]:
    """Every literal handed straight to gtavi_tr, gtavi_put_tr or gtavi_tr_copy without a `lang` line."""
    table = dict(read_tsv(LOCALE_DIR / f"{lang}.tsv"))
    missing: set[str] = set()
    for path in sorted(menu.rglob("*.[ch]")):
        rel = path.relative_to(menu).as_posix()
        code = _blank_comments(path.read_text(encoding="utf-8"))
        for pattern, arg_index, name in _DIRECT_LOOKUPS:
            for match in pattern.finditer(code):
                args = _args(code, match.end())
                if arg_index >= len(args):
                    continue
                for raw in literals(args[arg_index]):
                    text = raw.decode("utf-8", "replace")
                    if text and re.search(r"[A-Za-z]", text) and text not in table:
                        missing.add(f"{rel} {name}: {text}")
    return sorted(missing)


def coverage(lang: str, menu: Path = SOURCES / "menu") -> list[str]:
    """The report: per family, the shown texts without a `lang` line; every text that is neither a literal nor an
    element of a shown array, with its file and line; the Spanish toast lines longer than the scene's field."""
    table = dict(read_tsv(LOCALE_DIR / f"{lang}.tsv"))
    scan = coverage_scan(menu)
    missing, composed, toasts, values = {}, {}, set(), set()

    def family(rel):
        return rel.split("/")[1] if rel.startswith("features/") else rel.split("/")[0]

    for key, (strings, _line) in scan["arrays"].items():
        if key not in scan["walked"] and array_class(key) == SHOWN:
            for t in strings:
                if _DISPLAY.match(t.strip()) and t.strip() not in table and t not in table:
                    missing.setdefault(family(key[0]), set()).add(f"{key[-1]}: {t}")
    for rel, line, writer, fam, expr, func in scan["texts"]:
        kind, strings = _text_kind(scan, rel, func, expr)
        if kind == "composed" and expr not in ("0", "NULL", ""):
            composed.setdefault(fam, []).append(f"{rel}:{line} {writer}")
        for t in strings:
            if "toast" in writer:
                toasts.add(t)
            if writer.startswith("gtavi_detail_word"):
                values.add(t)
            if kind == "literal" and _DISPLAY.match(t) and t not in table:
                missing.setdefault(fam, set()).add(f"{writer}: {t}")
    out = []
    for fam in sorted(missing):
        out.append(f"{fam}: {len(missing[fam])} shown texts without a {lang} line")
        out.extend(f"  {t}" for t in sorted(missing[fam]))
    out.append(f"composed or through a variable (no single key): {sum(len(v) for v in composed.values())}")
    for fam in sorted(composed):
        out.append(f"  {fam}: {len(composed[fam])}")
        out.extend(f"    {x}" for x in composed[fam])
    long = sorted((len(table[t].encode()), t) for t in toasts if t in table and len(table[t].encode()) > TOAST_FIELD)
    out.append(f"toast lines over the scene's {TOAST_FIELD}-byte field: {len(long)}")
    out.extend(f"  {n} bytes: {t}" for n, t in long)
    long = sorted((len(table[t].encode()), t) for t in values if t in table and len(table[t].encode()) > CARD_VALUE)
    out.append(f"card value lines over the card's {CARD_VALUE}-byte value: {len(long)}")
    out.extend(f"  {n} bytes: {t}" for n, t in long)
    labels = scan["labels"]
    long = sorted((len(table[t].encode()), t) for t in labels if t in table and len(table[t].encode()) > CARD_LABEL)
    out.append(f"card label lines over the card's {CARD_LABEL}-byte label: {len(long)}")
    out.extend(f"  {n} bytes: {t}" for n, t in long)
    return out


def main(argv: list[str] | None = None) -> int:
    parser = generator.parser(__doc__)
    parser.add_argument("--out-dir", type=Path, default=GENERATED)
    parser.add_argument("--untranslated", metavar="LANG", help="list candidate display text missing from LANG")
    parser.add_argument("--coverage", metavar="LANG", help="report the toasts, results and shown arrays LANG lacks")
    args = parser.parse_args(argv)
    if args.check and (args.coverage or args.untranslated):
        parser.error("--check compares the tables; ask for a report without it")
    if args.coverage:
        print("\n".join(coverage(args.coverage)))
        return 0
    if args.untranslated:
        print("\n".join(untranslated(args.untranslated)))
        return 0
    outputs, summary = build()
    print(json.dumps(summary, indent=1, ensure_ascii=False))
    return generator.write_or_check({args.out_dir / name: text for name, text in outputs.items()}, args.check)


if __name__ == "__main__":
    sys.exit(main())
