#!/usr/bin/env python3
"""Wave E3 E-3.1 - one-time i18n bootstrap extractor (src/i18n.cpp -> i18n/strings.json).

WHAT THIS DOES
    Extracts the current hand-written i18n data out of src/i18n.cpp /
    src/i18n.hpp into the UTF-8 source-of-truth i18n/strings.json:
      - the 450 LocalizedStrings fields (149 X-macro + 301 trailing members)
        in declaration order, with the 301 English trailing defaults;
      - the explicit StringId -> field pair map (the I18n::Get switch);
      - the 89 locale tables in kLocaleMappings / UiLocale enum order, bound
        to their C++ table symbol, the ui_locale enum name and the config
        code:
          * ko: the full 450-designator table (designated initializers)
          * en: the 450-element positional aggregate (no designators; its
            LAST initializer is language_search_auto_chip, the P9b-3 U5 pin)
          * the other 87 locales: their 267 designated initializers only
            (every remaining field inherits the LocalizedStrings English
            trailing default).

    String values are decoded from the C++ wide literals (raw UTF-8 source
    characters, \\", \\\\, \\n, \\uXXXX, \\UXXXXXXXX) into Unicode strings and
    stored as plain JSON strings; the generator re-emits them as raw UTF-8
    L"..." literals. Every value is compared as UTF-16 code units.

USAGE
    python tools/bootstrap_i18n_json.py            # write i18n/strings.json (monolithic source only)
    python tools/bootstrap_i18n_json.py --verify   # prove JSON/generated tables match the C++ sources

POST-SWITCHOVER LAYOUT (Wave E3 E-3.3)
    After the C++ switchover the data lives in src/i18n.hpp (StringId/UiLocale
    enums, LocalizedStrings + defaults, extern table declarations, GetStrings
    declaration), src/i18n.cpp (GetStrings dispatch, kLocaleMappings, logic)
    and the generated src/i18n_tables.cpp (89 tables + I18n::Get switch).
    --verify detects the layout automatically. In split mode it rebuilds the
    JSON document from the split sources (hpp struct/defaults + i18n.cpp
    mappings + tables/switch), still requires byte-identical i18n/strings.json,
    a byte-identical fresh generator render of src/i18n_tables.cpp, and
    diff-bytes: 0 on the canonical semantic dump. Plain extraction mode is
    refused in split mode (JSON is the source of truth; regenerate with
    tools/generate_i18n_tables.py).

--verify PROOF (all checks must pass; exit 0 only then)
    1. Fresh extraction from src/i18n.cpp / src/i18n.hpp equals the committed
       i18n/strings.json byte-for-byte.
    2. The fresh generator render (tools/generate_i18n_tables.py) equals the
       committed src/i18n_tables.cpp byte-for-byte.
    3. The regenerated C++ file (parsed with the same independent C++ literal
       and table parser used on the source, not read from Python objects) has
       the same semantics as the current source:
         - 450 fields, declaration order, StringId -> field bijection, 450
           switch pairs (canonicalized in StringId enum order);
         - 301 trailing defaults (struct defaults == JSON == English values);
         - 89 tables bound to the same UiLocale / config code / symbol, same
           mode (designated vs positional), same designated sets;
         - all 24,129 emitted initializers decode to identical UTF-16 code
           units;
         - the full 89 x 450 = 40,050 effective-cell matrix (designated value
           or inherited English trailing default) decodes identically;
         - GetStrings(UiLocale) -> table symbol pairs (89) and the Auto ->
           English fallback agree with the JSON locale binding.
       A canonical semantic dump (fields, defaults, locales, emitted
       initializers, full effective matrix, switch pairs, GetStrings pairs) is
       built for both sides and compared byte-for-byte; `diff-bytes` is the
       UTF-8 byte length of that diff (0 when identical).
    4. Exact formatting fragments are ALSO compared byte-for-byte where they
       can coincide: the 89 `const LocalizedStrings kStringsX = {` declaration
       lines, and every emitted initializer's raw source span against the
       generated initializer text (cells whose source wraps concatenated
       literals across lines or spells non-ASCII as \\u/\\U universal
       character names differ in spelling only and are proven equal by the
       decoded UTF-16 comparison). The I18n::Get switch is compared as parsed
       (StringId, field) token pairs: the historical switch's column
       alignment, comments and case order are not reproduced by the
       generator, so a byte diff of the switch text is not meaningful.

    On success the last lines include:
        tables: 89, fields: 450, switch-cases: 450, diff-bytes: 0
        VERIFY: PASS

    Python 3.8+, standard library only.
"""

from __future__ import annotations

import argparse
import difflib
import hashlib
import importlib.util
import json
import os
import re
import sys

# ---------------------------------------------------------------------------
# Pinned bootstrap expectations (current source layout being extracted)
# ---------------------------------------------------------------------------
GENERATOR_VERSION = "1.0.0"
SCHEMA = "emebalachat-i18n-strings/1"
GENERATOR_NAME = "tools/generate_i18n_tables.py"

DEFAULT_JSON = os.path.join("i18n", "strings.json")
DEFAULT_GENERATOR = os.path.join("tools", "generate_i18n_tables.py")
DEFAULT_TABLES_CPP = os.path.join("src", "i18n_tables.cpp")
I18N_CPP = os.path.join("src", "i18n.cpp")
I18N_HPP = os.path.join("src", "i18n.hpp")
I18N_TABLES_CPP = os.path.join("src", "i18n_tables.cpp")

EXPECTED_TABLE_COUNT = 89
EXPECTED_FIELD_COUNT = 450
EXPECTED_XMACRO_FIELD_COUNT = 149
EXPECTED_TRAILING_FIELD_COUNT = 301
EXPECTED_SWITCH_CASE_COUNT = 450
EXPECTED_STRING_ID_COUNT = 450
EXPECTED_UI_LOCALE_MEMBER_COUNT = 90  # Auto + 89 selectable UI locales
EXPECTED_UI_LOCALE_COUNT = 89
EXPECTED_KOREAN_DESIGNATED = 450
EXPECTED_ENGLISH_POSITIONAL = 450
EXPECTED_OTHER_DESIGNATED = 267
ENGLISH_POSITIONAL_TAIL_FIELD = "language_search_auto_chip"
KOREAN_CODE = "ko"
ENGLISH_CODE = "en"

POLICY = {
    "korean": (
        "full table: all 450 fields are designated initializers in "
        "LocalizedStrings declaration order"
    ),
    "english": (
        "positional aggregate in LocalizedStrings declaration order (no "
        "designators); %s must remain the LAST initializer (P9b-3 U5 tail pin)"
        % ENGLISH_POSITIONAL_TAIL_FIELD
    ),
    "other_locales": (
        "designated initializers for the authored set only, emitted in "
        "LocalizedStrings declaration order; every field not designated "
        "inherits the English trailing default declared on LocalizedStrings"
    ),
}

WIDE_LITERAL_BODY_RE = re.compile(r'L"((?:[^"\\]|\\.)*)"', re.S)
STRUCT_FIELD_RE = re.compile(
    r'const\s+wchar_t\s*\*\s*(\w+)\s*=\s*((?:L"(?:[^"\\]|\\.)*"\s*)+);', re.S
)
TABLE_DECL_RE = re.compile(
    r"^const\s+LocalizedStrings\s+(kStrings\w+)\s*=\s*\{", re.M
)
TABLE_SYMBOL_RE = re.compile(r"^kStrings[A-Za-z0-9]+$")
LOCALE_ROW_RE = re.compile(r'\{\s*UiLocale::(\w+)\s*,\s*"([^"\\]+)"\s*,')
SWITCH_CASE_RE = re.compile(
    r"case\s+StringId::(\w+)\s*:\s*return\s+s\.(\w+)\s*;"
)
GETSTRINGS_CASE_RE = re.compile(
    r"case\s+UiLocale::(\w+)\s*:\s*return\s+(kStrings\w+)\s*;"
)
SIMPLE_ESCAPES = {
    "n": "\n",
    "t": "\t",
    "r": "\r",
    '"': '"',
    "'": "'",
    "\\": "\\",
    "?": "?",
    "a": "\x07",
    "b": "\x08",
    "f": "\x0c",
    "v": "\x0b",
}


class BootstrapError(Exception):
    """A loud fail-closed bootstrap error."""


def fail(message):
    raise BootstrapError(message)


def require(condition, message):
    if not condition:
        fail(message)


# ---------------------------------------------------------------------------
# C++ source scanning
# ---------------------------------------------------------------------------
def blank_comments(src):
    """Replace // and /* */ comments with spaces, keeping literals and offsets."""
    out = []
    i = 0
    n = len(src)
    while i < n:
        ch = src[i]
        if ch == "/" and i + 1 < n and src[i + 1] == "/":
            j = src.find("\n", i)
            if j < 0:
                j = n
            out.append(" " * (j - i))
            i = j
            continue
        if ch == "/" and i + 1 < n and src[i + 1] == "*":
            j = src.find("*/", i + 2)
            if j < 0:
                fail("unterminated block comment in C++ source")
            chunk = src[i:j + 2]
            out.append("".join("\n" if c == "\n" else " " for c in chunk))
            i = j + 2
            continue
        if ch == '"' or ch == "'":
            quote = ch
            j = i + 1
            while j < n:
                if src[j] == "\\":
                    j += 2
                    continue
                if src[j] == quote:
                    break
                j += 1
            if j >= n:
                fail("unterminated literal in C++ source")
            out.append(src[i:j + 1])
            i = j + 1
            continue
        out.append(ch)
        i += 1
    return "".join(out)


def decode_literal_body(body, where):
    out = []
    i = 0
    n = len(body)
    while i < n:
        ch = body[i]
        if ch != "\\":
            out.append(ch)
            i += 1
            continue
        if i + 1 >= n:
            fail("dangling backslash in wide literal (%s)" % where)
        esc = body[i + 1]
        if esc in SIMPLE_ESCAPES:
            out.append(SIMPLE_ESCAPES[esc])
            i += 2
        elif esc in ("u", "U"):
            width = 4 if esc == "u" else 8
            digits = body[i + 2:i + 2 + width]
            if len(digits) != width or not re.fullmatch(r"[0-9A-Fa-f]{%d}" % width, digits):
                fail("malformed \\%s escape in wide literal (%s)" % (esc, where))
            codepoint = int(digits, 16)
            if codepoint > 0x10FFFF or 0xD800 <= codepoint <= 0xDFFF:
                fail("invalid universal character name \\%s%s (%s)" % (esc, digits, where))
            out.append(chr(codepoint))
            i += 2 + width
        else:
            fail("unsupported escape \\%s in wide literal (%s)" % (esc, where))
    return "".join(out)


def decode_wide_literal_run(text, where):
    """Decode one or more adjacent L"..." literals into a Unicode string."""
    bodies = WIDE_LITERAL_BODY_RE.findall(text)
    leftover = WIDE_LITERAL_BODY_RE.sub("", text)
    if not bodies or leftover.strip():
        fail("malformed wide string literal run (%s)" % where)
    return "".join(decode_literal_body(body, where) for body in bodies)


def parse_enum_members(text, enum_name):
    clean = blank_comments(text)
    match = re.search(
        r"enum\s+class\s+%s\s*\{(.*?)\n\};" % re.escape(enum_name), clean, re.S
    )
    if match is None:
        fail("could not find 'enum class %s { ... };' in src/i18n.hpp" % enum_name)
    members = []
    for token in match.group(1).replace("\n", " ").split(","):
        name = token.strip()
        if not name:
            continue
        if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", name):
            fail("unexpected enumerator token %r in enum class %s" % (name, enum_name))
        members.append(name)
    require(bool(members), "enum class %s parsed as empty" % enum_name)
    return members


def skip_ws(text, pos, end):
    while pos < end and text[pos].isspace():
        pos += 1
    return pos


def scan_wide_literal(clean, pos, end, where):
    """Scan one L"..." literal starting at `pos`; return index after closing quote."""
    if not (pos + 1 < end and clean[pos] == "L" and clean[pos + 1] == '"'):
        fail("expected a wide string literal at %r (%s)" % (clean[pos:pos + 24], where))
    q = pos + 2
    while q < end:
        ch = clean[q]
        if ch == "\\":
            q += 2
            continue
        if ch == '"':
            return q + 1
        if ch == "\n":
            fail("unterminated wide string literal (%s)" % where)
        q += 1
    fail("unterminated wide string literal at end of file (%s)" % where)


# ---------------------------------------------------------------------------
# Source model
# ---------------------------------------------------------------------------
class TableEntry:
    __slots__ = ("field", "value", "span_text", "literal_tokens")

    def __init__(self, field, value, span_text, literal_tokens):
        self.field = field
        self.value = value
        self.span_text = span_text
        self.literal_tokens = literal_tokens


class TableDef:
    __slots__ = ("symbol", "mode", "entries", "declaration_line")

    def __init__(self, symbol, mode, entries, declaration_line):
        self.symbol = symbol
        self.mode = mode
        self.entries = entries
        self.declaration_line = declaration_line


class SourceModel:
    def __init__(self):
        self.string_ids = []
        self.ui_locales = []
        self.locale_mappings = []
        self.xmacro_fields = []
        self.trailing_fields = []
        self.fields = []
        self.trailing_defaults = {}
        self.tables = {}
        self.getstrings = []
        self.getstrings_fallback_symbol = None
        self.switch_pairs = []
        self.switch_map = {}
        self.stats = {}


def decode_source(raw, label):
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError as exc:
        fail("%s is not valid UTF-8: %s" % (label, exc))
    return text.replace("\r\n", "\n").replace("\r", "\n")


def parse_struct_fields(clean):
    """Parse EMEBALA_LSTR_FIELDS + struct LocalizedStrings trailing members."""
    head = re.search(
        r"#define\s+EMEBALA_LSTR_FIELDS\(X\)(.*?)struct\s+LocalizedStrings\s*\{",
        clean,
        re.S,
    )
    require(head is not None, "could not find EMEBALA_LSTR_FIELDS / struct LocalizedStrings")
    macro_region = head.group(1)
    xmacro_fields = re.findall(r"X\(\s*(\w+)\s*\)", macro_region)
    junk = re.sub(r"X\(\s*\w+\s*\)", "", macro_region).replace("\\", "")
    require(
        junk.strip() == "",
        "unexpected text in EMEBALA_LSTR_FIELDS macro: %r" % (junk.strip()[:80],),
    )
    require(
        len(xmacro_fields) == EXPECTED_XMACRO_FIELD_COUNT,
        "EMEBALA_LSTR_FIELDS has %d fields, expected %d"
        % (len(xmacro_fields), EXPECTED_XMACRO_FIELD_COUNT),
    )
    require(
        len(set(xmacro_fields)) == len(xmacro_fields),
        "EMEBALA_LSTR_FIELDS contains duplicate names",
    )

    body_match = re.search(r"struct\s+LocalizedStrings\s*\{(.*?)\n\};", clean, re.S)
    require(body_match is not None, "could not find struct LocalizedStrings body")
    body = body_match.group(1)
    marker = "#undef EMEBALA_LSTR_FIELD"
    require(marker in body, "struct LocalizedStrings has no '%s' marker" % marker)
    before_tail, tail = body.split(marker, 1)
    require(
        "EMEBALA_LSTR_FIELDS(EMEBALA_LSTR_FIELD)" in before_tail,
        "struct LocalizedStrings does not expand EMEBALA_LSTR_FIELDS",
    )
    trailing_fields = []
    defaults = {}
    pos = 0
    while True:
        pos = skip_ws(tail, pos, len(tail))
        if pos >= len(tail):
            break
        match = STRUCT_FIELD_RE.match(tail, pos)
        if match is None:
            fail(
                "unexpected text in struct LocalizedStrings trailing members: %r"
                % (tail[pos:pos + 80],)
            )
        name = match.group(1)
        require(name not in defaults, "duplicate trailing struct member %r" % (name,))
        trailing_fields.append(name)
        defaults[name] = decode_wide_literal_run(
            match.group(2), "LocalizedStrings default %s" % name
        )
        pos = match.end()
    require(
        len(trailing_fields) == EXPECTED_TRAILING_FIELD_COUNT,
        "struct LocalizedStrings has %d trailing members, expected %d"
        % (len(trailing_fields), EXPECTED_TRAILING_FIELD_COUNT),
    )
    fields = xmacro_fields + trailing_fields
    require(len(fields) == EXPECTED_FIELD_COUNT,
            "LocalizedStrings has %d fields, expected %d" % (len(fields), EXPECTED_FIELD_COUNT))
    require(len(set(fields)) == len(fields), "LocalizedStrings has duplicate member names")
    return xmacro_fields, trailing_fields, fields, defaults


def parse_tables(clean, raw, label):
    """Parse every `const LocalizedStrings kStringsX = { ... };` table."""
    starts = list(TABLE_DECL_RE.finditer(clean))
    require(
        len(starts) == EXPECTED_TABLE_COUNT,
        "%s: found %d kStrings* tables, expected %d" % (label, len(starts), EXPECTED_TABLE_COUNT),
    )
    tables = {}
    for match in starts:
        symbol = match.group(1)
        require(TABLE_SYMBOL_RE.fullmatch(symbol) is not None,
                "%s: bad table symbol %r" % (label, symbol))
        require(symbol not in tables, "%s: duplicate table %s" % (label, symbol))
        body_end = clean.find("\n};", match.end())
        require(body_end >= 0, "%s: table %s has no closing '};'" % (label, symbol))
        line_start = raw.rfind("\n", 0, match.start()) + 1
        line_end = raw.find("\n", match.end())
        if line_end < 0:
            line_end = len(raw)
        declaration_line = raw[line_start:line_end]
        require(
            declaration_line == "const LocalizedStrings %s = {" % symbol,
            "%s: unexpected table declaration line %r" % (label, declaration_line),
        )
        entries = []
        seen_fields = set()
        pos = match.end()
        while True:
            pos = skip_ws(clean, pos, body_end)
            if pos >= body_end:
                break
            start = pos
            field = None
            if clean[pos] == ".":
                dm = re.match(r"\.(\w+)\s*=\s*", clean[pos:])
                if dm is None:
                    fail("%s: malformed designator in %s at %r"
                         % (label, symbol, clean[pos:pos + 40]))
                field = dm.group(1)
                require(field not in seen_fields,
                        "%s: duplicate designator .%s in %s" % (label, field, symbol))
                seen_fields.add(field)
                pos += dm.end()
            tokens = []
            values = []
            while True:
                pos = skip_ws(clean, pos, body_end)
                token_end = scan_wide_literal(clean, pos, body_end, "%s %s" % (symbol, field))
                raw_token = raw[pos:token_end]
                tokens.append(raw_token)
                values.append(decode_wide_literal_run(raw_token, "%s.%s" % (symbol, field or "?")))
                pos = token_end
                nxt = skip_ws(clean, pos, body_end)
                if nxt + 1 < body_end and clean[nxt] == "L" and clean[nxt + 1] == '"':
                    pos = nxt
                    continue
                pos = nxt
                break
            require(pos < body_end and clean[pos] == ",",
                    "%s: missing ',' after initializer in %s" % (label, symbol))
            pos += 1
            entries.append(TableEntry(field, "".join(values), raw[start:pos], tokens))
        if all(entry.field is not None for entry in entries):
            mode = "designated"
        elif all(entry.field is None for entry in entries):
            mode = "positional"
        else:
            fail("%s: table %s mixes designated and positional initializers" % (label, symbol))
        tables[symbol] = TableDef(symbol, mode, entries, declaration_line)
    return tables


def parse_getstrings(clean):
    marker = "const LocalizedStrings& GetStrings(UiLocale loc) {"
    start = clean.find(marker)
    require(start >= 0, "could not find GetStrings(UiLocale loc) in src/i18n.cpp")
    end = clean.find("\n}\n", start)
    require(end >= 0, "could not find the end of GetStrings(UiLocale loc)")
    body = clean[start:end]
    require(len(re.findall(r"case\s+UiLocale::", body)) == EXPECTED_UI_LOCALE_COUNT + 1,
            "GetStrings has an unexpected number of `case UiLocale::` labels")
    pairs = GETSTRINGS_CASE_RE.findall(body)
    require(len(pairs) == EXPECTED_UI_LOCALE_COUNT,
            "GetStrings parsed %d (UiLocale, table) pairs, expected %d"
            % (len(pairs), EXPECTED_UI_LOCALE_COUNT))
    fallback = re.search(
        r"case\s+UiLocale::Auto\s*:\s*default\s*:\s*return\s+(kStrings\w+)\s*;", body
    )
    require(fallback is not None, "GetStrings has no Auto/default -> kStringsEnglish fallback")
    return pairs, fallback.group(1)


def parse_locale_mappings(clean):
    marker = "const LocaleMapping kLocaleMappings[] = {"
    start = clean.find(marker)
    require(start >= 0, "could not find kLocaleMappings in src/i18n.cpp")
    end = clean.find("\n};", start)
    require(end >= 0, "could not find the end of kLocaleMappings")
    region = clean[start + len(marker):end]
    rows = []
    for line in region.splitlines():
        stripped = line.strip()
        if not stripped.startswith("{"):
            continue
        match = LOCALE_ROW_RE.match(stripped)
        if match is None:
            fail("kLocaleMappings row did not parse: %r" % (stripped[:100],))
        rows.append((match.group(1), match.group(2)))
    require(len(rows) == EXPECTED_UI_LOCALE_COUNT,
            "kLocaleMappings parsed %d rows, expected %d" % (len(rows), EXPECTED_UI_LOCALE_COUNT))
    require(len({code for _, code in rows}) == len(rows),
            "kLocaleMappings contains duplicate config codes")
    return rows


def parse_get_switch(clean, marker, end_marker, label):
    start = clean.find(marker)
    require(start >= 0, "%s: could not find %r" % (label, marker))
    if end_marker is None:
        end = clean.find("\n}\n", start)
    else:
        end = clean.find(end_marker, start)
    require(end >= 0, "%s: could not find the end of the I18n::Get switch" % label)
    body = clean[start:end]
    require(
        len(re.findall(r"case\s+StringId::", body)) == EXPECTED_SWITCH_CASE_COUNT + 1,
        "%s: I18n::Get has an unexpected number of `case StringId::` labels" % label,
    )
    pairs = SWITCH_CASE_RE.findall(body)
    require(
        len(pairs) == EXPECTED_SWITCH_CASE_COUNT,
        "%s: I18n::Get parsed %d (StringId, field) pairs, expected %d"
        % (label, len(pairs), EXPECTED_SWITCH_CASE_COUNT),
    )
    tail = re.search(
        r'case\s+StringId::EnumCount\s*:\s*default\s*:\s*return\s+L""\s*;', body
    )
    require(tail is not None,
            "%s: I18n::Get is missing the EnumCount/default -> L\"\" tail" % label)
    return pairs


def parse_source(repo_root):
    cpp_raw = read_bytes(os.path.join(repo_root, I18N_CPP), I18N_CPP)
    hpp_raw = read_bytes(os.path.join(repo_root, I18N_HPP), I18N_HPP)
    cpp_text = decode_source(cpp_raw, I18N_CPP)
    hpp_text = decode_source(hpp_raw, I18N_HPP)
    clean = blank_comments(cpp_text)
    hpp_clean = blank_comments(hpp_text)

    model = SourceModel()
    model.stats = {
        "cpp_sha256": hashlib.sha256(cpp_raw).hexdigest(),
        "cpp_bytes": len(cpp_raw),
        "hpp_sha256": hashlib.sha256(hpp_raw).hexdigest(),
        "hpp_bytes": len(hpp_raw),
    }

    monolithic = ("struct LocalizedStrings" in clean) or (
        "const LocalizedStrings kStrings" in clean
    )
    if monolithic:
        model.stats["layout"] = "monolithic"
        struct_clean = clean
        tables_clean, tables_text, tables_label = clean, cpp_text, "src/i18n.cpp"
        switch_clean, switch_end, switch_label = (
            clean, "\nI18nStrings I18n::GetThemeStrings", "src/i18n.cpp")
    else:
        model.stats["layout"] = "split"
        require(
            "struct LocalizedStrings" not in clean
            and "std::wstring I18n::Get(StringId id)" not in clean
            and "const LocalizedStrings kStrings" not in clean,
            "src/i18n.cpp still defines the struct/tables/I18n::Get in the split layout",
        )
        require(
            "struct LocalizedStrings" in hpp_clean,
            "src/i18n.hpp does not define struct LocalizedStrings in the split layout",
        )
        require(
            "const LocalizedStrings& GetStrings(UiLocale loc);" in hpp_clean,
            "src/i18n.hpp does not declare GetStrings(UiLocale) in the split layout",
        )
        externs = re.findall(
            r"\bextern\s+const\s+LocalizedStrings\s+(kStrings\w+)\s*;", hpp_clean
        )
        require(
            len(externs) == EXPECTED_TABLE_COUNT and len(set(externs)) == len(externs),
            "src/i18n.hpp must declare %d extern kStrings* tables (found %d)"
            % (EXPECTED_TABLE_COUNT, len(externs)),
        )
        model.stats["extern_tables"] = len(externs)
        tables_raw = read_bytes(os.path.join(repo_root, I18N_TABLES_CPP), I18N_TABLES_CPP)
        tables_text = decode_source(tables_raw, I18N_TABLES_CPP)
        tables_clean = blank_comments(tables_text)
        model.stats["tables_sha256"] = hashlib.sha256(tables_raw).hexdigest()
        model.stats["tables_bytes"] = len(tables_raw)
        struct_clean = hpp_clean
        tables_label = "src/i18n_tables.cpp"
        switch_clean, switch_end, switch_label = (
            tables_clean, None, "src/i18n_tables.cpp")

    string_ids = parse_enum_members(hpp_text, "StringId")
    require(string_ids[-1] == "EnumCount",
            "StringId enum must end with EnumCount, got %s" % string_ids[-1])
    model.string_ids = string_ids[:-1]
    require(len(model.string_ids) == EXPECTED_STRING_ID_COUNT,
            "StringId enum has %d members, expected %d"
            % (len(model.string_ids), EXPECTED_STRING_ID_COUNT))
    require(len(set(model.string_ids)) == len(model.string_ids),
            "StringId enum contains duplicate members")

    ui_members = parse_enum_members(hpp_text, "UiLocale")
    require(ui_members[0] == "Auto", "UiLocale enum must start with Auto")
    require(len(ui_members) == EXPECTED_UI_LOCALE_MEMBER_COUNT,
            "UiLocale enum has %d members, expected %d"
            % (len(ui_members), EXPECTED_UI_LOCALE_MEMBER_COUNT))
    require(len(set(ui_members)) == len(ui_members),
            "UiLocale enum contains duplicate members")
    model.ui_locales = ui_members

    (model.xmacro_fields, model.trailing_fields, model.fields,
     model.trailing_defaults) = parse_struct_fields(struct_clean)
    require(
        model.fields[-1] == ENGLISH_POSITIONAL_TAIL_FIELD,
        "LocalizedStrings must end with %s, got %s"
        % (ENGLISH_POSITIONAL_TAIL_FIELD, model.fields[-1]),
    )

    model.tables = parse_tables(tables_clean, tables_text, tables_label)

    model.getstrings, model.getstrings_fallback_symbol = parse_getstrings(clean)
    require([ui for ui, _ in model.getstrings] == model.ui_locales[1:],
            "GetStrings case order does not match the UiLocale enum order")
    symbols = [symbol for _, symbol in model.getstrings]
    require(len(set(symbols)) == len(symbols), "GetStrings maps two UiLocales to one table")
    require(set(symbols) == set(model.tables),
            "GetStrings table targets and defined tables differ")

    model.locale_mappings = parse_locale_mappings(clean)
    require([ui for ui, _ in model.locale_mappings] == model.ui_locales[1:],
            "kLocaleMappings order does not match the UiLocale enum order")

    model.switch_pairs = parse_get_switch(
        switch_clean,
        "std::wstring I18n::Get(StringId id) {",
        switch_end,
        switch_label,
    )
    switch_ids = [sid for sid, _ in model.switch_pairs]
    switch_fields = [field for _, field in model.switch_pairs]
    require(len(set(switch_ids)) == len(switch_ids),
            "I18n::Get switch has duplicate StringId cases")
    require(set(switch_ids) == set(model.string_ids),
            "I18n::Get switch cases do not cover the StringId enum exactly")
    require(len(set(switch_fields)) == len(switch_fields),
            "I18n::Get switch maps two StringIds to the same field")
    require(set(switch_fields) == set(model.fields),
            "I18n::Get switch fields do not cover LocalizedStrings exactly")
    model.switch_map = dict(model.switch_pairs)
    return model


# ---------------------------------------------------------------------------
# JSON document construction
# ---------------------------------------------------------------------------
def build_json_document(model):
    """Validate the extracted model and build the ordered JSON document."""
    require(len(model.tables) == EXPECTED_TABLE_COUNT,
            "expected %d tables, got %d" % (EXPECTED_TABLE_COUNT, len(model.tables)))
    require(len(model.fields) == EXPECTED_FIELD_COUNT,
            "expected %d fields, got %d" % (EXPECTED_FIELD_COUNT, len(model.fields)))
    require(len(model.string_ids) == EXPECTED_STRING_ID_COUNT,
            "expected %d StringIds, got %d" % (EXPECTED_STRING_ID_COUNT, len(model.string_ids)))
    require(len(model.switch_pairs) == EXPECTED_SWITCH_CASE_COUNT,
            "expected %d switch cases, got %d"
            % (EXPECTED_SWITCH_CASE_COUNT, len(model.switch_pairs)))
    require(model.fields[-1] == ENGLISH_POSITIONAL_TAIL_FIELD,
            "field order tail pin violated")

    field_index = {field: index for index, field in enumerate(model.fields)}
    ui_to_symbol = dict(model.getstrings)
    code_to_ui = dict(model.locale_mappings)
    require(model.getstrings_fallback_symbol == ui_to_symbol["English"],
            "GetStrings Auto fallback %s is not the English table %s"
            % (model.getstrings_fallback_symbol, ui_to_symbol["English"]))

    sid_to_field = {}
    for sid in model.string_ids:
        sid_to_field[sid] = model.switch_map[sid]

    trailing_defaults = {}
    for field in model.fields:
        if field in model.trailing_defaults:
            trailing_defaults[field] = model.trailing_defaults[field]
    require(len(trailing_defaults) == EXPECTED_TRAILING_FIELD_COUNT,
            "expected %d trailing defaults, got %d"
            % (EXPECTED_TRAILING_FIELD_COUNT, len(trailing_defaults)))

    locales = {}
    used_symbols = set()
    for ui_locale, config_code in model.locale_mappings:
        symbol = ui_to_symbol[ui_locale]
        require(symbol not in used_symbols, "table %s bound to two locales" % symbol)
        used_symbols.add(symbol)
        table = model.tables[symbol]
        if config_code == KOREAN_CODE:
            require(table.mode == "designated",
                    "Korean table %s must be fully designated" % symbol)
            require(len(table.entries) == EXPECTED_KOREAN_DESIGNATED,
                    "Korean table %s has %d initializers, expected %d"
                    % (symbol, len(table.entries), EXPECTED_KOREAN_DESIGNATED))
            require([entry.field for entry in table.entries] == model.fields,
                    "Korean table %s is not in LocalizedStrings declaration order" % symbol)
            string_table = {entry.field: entry.value for entry in table.entries}
            locales[config_code] = {
                "ui_locale": ui_locale,
                "symbol": symbol,
                "table": string_table,
            }
        elif config_code == ENGLISH_CODE:
            require(table.mode == "positional",
                    "English table %s must be a positional aggregate" % symbol)
            require(len(table.entries) == EXPECTED_ENGLISH_POSITIONAL,
                    "English table %s has %d initializers, expected %d"
                    % (symbol, len(table.entries), EXPECTED_ENGLISH_POSITIONAL))
            string_table = {
                model.fields[index]: table.entries[index].value
                for index in range(len(model.fields))
            }
            require(
                model.fields[-1] == ENGLISH_POSITIONAL_TAIL_FIELD and
                table.entries[-1].value == string_table[ENGLISH_POSITIONAL_TAIL_FIELD],
                "English positional aggregate must end with %s" % ENGLISH_POSITIONAL_TAIL_FIELD,
            )
            for field in trailing_defaults:
                require(
                    string_table[field] == trailing_defaults[field],
                    "English positional value for %s disagrees with the struct trailing "
                    "default (%r vs %r)" % (field, string_table[field], trailing_defaults[field]),
                )
            locales[config_code] = {
                "ui_locale": ui_locale,
                "symbol": symbol,
                "positional": True,
                "table": string_table,
            }
        else:
            require(table.mode == "designated",
                    "locale %s table %s must be designated" % (config_code, symbol))
            require(len(table.entries) == EXPECTED_OTHER_DESIGNATED,
                    "locale %s table %s has %d initializers, expected %d"
                    % (config_code, symbol, len(table.entries), EXPECTED_OTHER_DESIGNATED))
            indices = []
            string_table = {}
            for entry in table.entries:
                require(entry.field in field_index,
                        "locale %s table %s designates unknown field %r"
                        % (config_code, symbol, entry.field))
                indices.append(field_index[entry.field])
                string_table[entry.field] = entry.value
            require(indices == sorted(indices),
                    "locale %s table %s designators are not in LocalizedStrings order"
                    % (config_code, symbol))
            for field in model.fields:
                if field not in string_table:
                    require(field in trailing_defaults,
                            "locale %s inherits %s but there is no English trailing default"
                            % (config_code, field))
            locales[config_code] = {
                "ui_locale": ui_locale,
                "symbol": symbol,
                "table": string_table,
            }
    require(used_symbols == set(model.tables),
            "not every table symbol is bound to a locale")

    meta = {
        "schema": SCHEMA,
        "generator": GENERATOR_NAME,
        "generator_version": GENERATOR_VERSION,
        "counts": {
            "locales": len(locales),
            "fields": len(model.fields),
            "string_ids": len(model.string_ids),
            "switch_cases": len(model.switch_pairs),
        },
        "policy": dict(POLICY),
        "fields": list(model.fields),
        "trailing_defaults": trailing_defaults,
        "string_id_to_field": sid_to_field,
    }
    return {"meta": meta, "locales": locales}


def serialize_json(document):
    text = json.dumps(document, ensure_ascii=False, indent=2) + "\n"
    require("\r" not in text, "serialized JSON unexpectedly contains CR bytes")
    return text.encode("utf-8")


# ---------------------------------------------------------------------------
# Generated C++ parsing (same independent parser as the source)
# ---------------------------------------------------------------------------
class GeneratedModel:
    def __init__(self):
        self.tables = {}
        self.switch_pairs = []


def parse_generated_tables_cpp(cpp_text):
    clean = blank_comments(cpp_text)
    model = GeneratedModel()
    model.tables = parse_tables(clean, cpp_text, "src/i18n_tables.cpp")
    model.switch_pairs = parse_get_switch(
        clean,
        "std::wstring I18n::Get(StringId id) {",
        None,
        "src/i18n_tables.cpp",
    )
    return model


# ---------------------------------------------------------------------------
# Verification helpers
# ---------------------------------------------------------------------------
def read_bytes(path, label):
    try:
        with open(path, "rb") as handle:
            return handle.read()
    except OSError as exc:
        fail("cannot read %s (%s): %s" % (label, path, exc))


def read_hpp_text(repo_root):
    raw = read_bytes(os.path.join(repo_root, I18N_HPP), I18N_HPP)
    return decode_source(raw, I18N_HPP)


def load_generator(path):
    require(os.path.exists(path), "generator script not found: %s" % path)
    spec = importlib.util.spec_from_file_location("emebala_generate_i18n_tables", path)
    require(spec is not None and spec.loader is not None,
            "cannot create an import spec for %s" % path)
    module = importlib.util.module_from_spec(spec)
    try:
        spec.loader.exec_module(module)
    except Exception as exc:  # pragma: no cover - loud bootstrap failure path
        fail("cannot load generator %s: %s" % (path, exc))
    for attribute in ("parse_json_bytes", "validate_document", "render", "GenerationError"):
        require(hasattr(module, attribute),
                "generator %s does not expose %s" % (path, attribute))
    return module


def hex16(value):
    return "hex:" + value.encode("utf-16-le").hex()


def _diff_bytes(a_bytes, b_bytes, fromfile, tofile):
    a_lines = a_bytes.decode("utf-8", "replace").splitlines()
    b_lines = b_bytes.decode("utf-8", "replace").splitlines()
    chunks = list(difflib.unified_diff(a_lines, b_lines, fromfile=fromfile, tofile=tofile, lineterm=""))
    if not chunks:
        return 0
    return len(("\n".join(chunks) + "\n").encode("utf-8"))


def _first_difference(a_bytes, b_bytes):
    limit = min(len(a_bytes), len(b_bytes))
    for index in range(limit):
        if a_bytes[index] != b_bytes[index]:
            return "byte %d (a=0x%02X b=0x%02X)" % (index, a_bytes[index], b_bytes[index])
    if len(a_bytes) != len(b_bytes):
        return "length a=%d b=%d" % (len(a_bytes), len(b_bytes))
    return "none"


def normalize_table(table, fields, field_index, label):
    """Return (mode, emitted_list[(field, value)], map[field]=value)."""
    if table.mode == "designated":
        indices = []
        emitted = []
        mapping = {}
        for entry in table.entries:
            require(entry.field in field_index,
                    "%s: table %s designates unknown field %r"
                    % (label, table.symbol, entry.field))
            require(entry.field not in mapping,
                    "%s: duplicate designator .%s in %s"
                    % (label, entry.field, table.symbol))
            indices.append(field_index[entry.field])
            emitted.append((entry.field, entry.value))
            mapping[entry.field] = entry.value
        require(indices == sorted(indices),
                "%s: table %s designators are not in canonical field order"
                % (label, table.symbol))
        return "designated", emitted, mapping
    require(len(table.entries) == len(fields),
            "%s: positional table %s has %d initializers, expected %d"
            % (label, table.symbol, len(table.entries), len(fields)))
    emitted = [
        (fields[index], table.entries[index].value) for index in range(len(fields))
    ]
    return "positional", emitted, dict(emitted)


def effective_cells(locale_order, maps, defaults, fields):
    cells = []
    inherited = 0
    for code in locale_order:
        mapping = maps[code]
        for field in fields:
            if field in mapping:
                value = mapping[field]
            else:
                require(field in defaults,
                        "locale %s inherits %s without a trailing default" % (code, field))
                value = defaults[field]
                inherited += 1
            cells.append((code, field, hex16(value)))
    return cells, inherited


def build_source_dump(model, normalized, cells):
    """Canonical semantic dump for the current src/i18n.cpp side."""
    lines = ["schema " + SCHEMA, "semantic-dump v1"]
    field_index = {field: index for index, field in enumerate(model.fields)}
    sid_for_field = {field: sid for sid, field in model.switch_pairs}
    lines.append("fields %d" % len(model.fields))
    for index, field in enumerate(model.fields):
        if field in model.trailing_defaults:
            default = hex16(model.trailing_defaults[field])
        else:
            default = "none"
        lines.append("field %d %s %s default=%s"
                     % (index, field, sid_for_field[field], default))
    lines.append("trailing_defaults %d" % len(model.trailing_defaults))
    for field in model.fields:
        if field in model.trailing_defaults:
            lines.append("trailing_default %s %s"
                         % (field, hex16(model.trailing_defaults[field])))
    lines.append("locales %d" % len(model.locale_mappings))
    for index, (ui_locale, code) in enumerate(model.locale_mappings):
        symbol, mode, emitted = normalized[code]
        lines.append("locale %d %s %s %s %s %d %s"
                     % (index, code, ui_locale, symbol, mode, len(emitted),
                        symbol == model.getstrings_fallback_symbol and code == ENGLISH_CODE))
    for index, (ui_locale, code) in enumerate(model.locale_mappings):
        symbol, mode, emitted = normalized[code]
        for field, value in emitted:
            require(field in field_index, "dump: unknown field %r" % (field,))
            lines.append("emitted %s %s %s" % (code, field, hex16(value)))
    lines.append("cells %d" % len(cells))
    for code, field, value_hex in cells:
        lines.append("cell %s %s %s" % (code, field, value_hex))
    lines.append("switch %d" % len(model.string_ids))
    for sid in model.string_ids:
        lines.append("switch_case %s %s" % (sid, model.switch_map[sid]))
    lines.append("getstrings %d" % len(model.getstrings))
    for ui_locale, symbol in model.getstrings:
        lines.append("getstring %s %s" % (ui_locale, symbol))
    lines.append("getstring_fallback Auto %s" % model.getstrings_fallback_symbol)
    return ("\n".join(lines) + "\n").encode("utf-8")


def build_generated_dump(data, generated, normalized, cells):
    """Canonical semantic dump for the regenerated src/i18n_tables.cpp side."""
    meta = data["meta"]
    fields = meta["fields"]
    mapping = meta["string_id_to_field"]
    trailing_defaults = meta["trailing_defaults"]
    locales = data["locales"]
    field_index = {field: index for index, field in enumerate(fields)}
    sid_for_field = {field: sid for sid, field in mapping.items()}
    enum_ids = list(mapping.keys())
    lines = ["schema " + SCHEMA, "semantic-dump v1"]
    lines.append("fields %d" % len(fields))
    for index, field in enumerate(fields):
        default = hex16(trailing_defaults[field]) if field in trailing_defaults else "none"
        lines.append("field %d %s %s default=%s"
                     % (index, field, sid_for_field[field], default))
    lines.append("trailing_defaults %d" % len(trailing_defaults))
    for field in fields:
        if field in trailing_defaults:
            lines.append("trailing_default %s %s"
                         % (field, hex16(trailing_defaults[field])))
    lines.append("locales %d" % len(locales))
    fallback_symbol = locales[ENGLISH_CODE]["symbol"]
    for index, (code, entry) in enumerate(locales.items()):
        symbol, mode, emitted = normalized[code]
        lines.append("locale %d %s %s %s %s %d %s"
                     % (index, code, entry["ui_locale"], symbol, mode, len(emitted),
                        symbol == fallback_symbol and code == ENGLISH_CODE))
    for index, (code, entry) in enumerate(locales.items()):
        symbol, mode, emitted = normalized[code]
        for field, value in emitted:
            require(field in field_index, "dump: unknown field %r" % (field,))
            lines.append("emitted %s %s %s" % (code, field, hex16(value)))
    lines.append("cells %d" % len(cells))
    for code, field, value_hex in cells:
        lines.append("cell %s %s %s" % (code, field, value_hex))
    lines.append("switch %d" % len(enum_ids))
    switch_map = dict(generated.switch_pairs)
    for sid in enum_ids:
        lines.append("switch_case %s %s" % (sid, switch_map[sid]))
    lines.append("getstrings %d" % len(locales))
    for code, entry in locales.items():
        lines.append("getstring %s %s" % (entry["ui_locale"], entry["symbol"]))
    lines.append("getstring_fallback Auto %s" % fallback_symbol)
    return ("\n".join(lines) + "\n").encode("utf-8")


# ---------------------------------------------------------------------------
# --verify
# ---------------------------------------------------------------------------
def run_verify(repo_root, json_path, tables_path, generator_path):
    print("bootstrap_i18n_json.py --verify (Wave E3 E-3.1)")
    tables_count = EXPECTED_TABLE_COUNT
    fields_count = EXPECTED_FIELD_COUNT
    switch_count = EXPECTED_SWITCH_CASE_COUNT
    try:
        model = parse_source(repo_root)
        expected_doc = build_json_document(model)
        expected_json = serialize_json(expected_doc)
        generator = load_generator(generator_path)
    except BootstrapError as exc:
        print("VERIFY: FAIL")
        print("error: %s" % exc)
        return 1

    report = []
    stats = model.stats
    layout = stats.get("layout", "monolithic")
    if layout == "split":
        report.append(
            "layout: split (src/i18n.hpp struct/enums/externs + src/i18n.cpp GetStrings/"
            "kLocaleMappings + src/i18n_tables.cpp generated tables/switch)"
        )
        report.append(
            "source: src/i18n.cpp sha256 %s (%d bytes), src/i18n.hpp sha256 %s (%d bytes), "
            "src/i18n_tables.cpp sha256 %s (%d bytes), extern tables %d"
            % (stats["cpp_sha256"], stats["cpp_bytes"], stats["hpp_sha256"],
               stats["hpp_bytes"], stats["tables_sha256"], stats["tables_bytes"],
               stats["extern_tables"])
        )
    else:
        report.append("layout: monolithic (src/i18n.cpp)")
        report.append(
            "source: src/i18n.cpp sha256 %s (%d bytes), src/i18n.hpp sha256 %s (%d bytes)"
            % (stats["cpp_sha256"], stats["cpp_bytes"], stats["hpp_sha256"], stats["hpp_bytes"])
        )
    report.append(
        "extraction: tables %d, fields %d (%d X-macro + %d trailing), "
        "trailing defaults %d, string ids %d, switch pairs %d, getstrings %d"
        % (len(model.tables), len(model.fields), len(model.xmacro_fields),
           len(model.trailing_fields), len(model.trailing_defaults),
           len(model.string_ids), len(model.switch_pairs), len(model.getstrings))
    )

    # ---- 1) committed JSON equals the fresh extraction --------------------
    try:
        disk_json = read_bytes(json_path, "i18n/strings.json")
    except BootstrapError as exc:
        print("VERIFY: FAIL")
        print("error: %s" % exc)
        return 1
    if disk_json != expected_json:
        diff_len = _diff_bytes(expected_json, disk_json, "fresh extraction", "i18n/strings.json")
        print("VERIFY: FAIL")
        print("i18n/strings.json differs from the fresh extraction "
              "(diff-bytes: %d, first difference: %s)"
              % (diff_len, _first_difference(expected_json, disk_json)))
        print("tables: %d, fields: %d, switch-cases: %d, diff-bytes: %d"
              % (tables_count, fields_count, switch_count, diff_len))
        return 1
    json_sha = hashlib.sha256(disk_json).hexdigest()
    report.append("i18n/strings.json: sha256 %s (%d bytes) - byte-identical to fresh extraction"
                  % (json_sha, len(disk_json)))

    # ---- 2) generator contract + fresh render == committed C++ ------------
    try:
        hpp_text = read_hpp_text(repo_root)
        data = generator.parse_json_bytes(disk_json, "i18n/strings.json")
        generator.validate_document(data, hpp_text)
        rendered = generator.render(data, json_sha)
        rendered_bytes = rendered.encode("utf-8")
    except Exception as exc:
        print("VERIFY: FAIL")
        print("generator error: %s" % exc)
        return 1
    gen_sha = hashlib.sha256(rendered_bytes).hexdigest()
    try:
        disk_tables = read_bytes(tables_path, "src/i18n_tables.cpp")
    except BootstrapError as exc:
        print("VERIFY: FAIL")
        print("error: %s" % exc)
        return 1
    if disk_tables != rendered_bytes:
        diff_len = _diff_bytes(rendered_bytes, disk_tables, "fresh generator render",
                               "src/i18n_tables.cpp")
        print("VERIFY: FAIL")
        print("src/i18n_tables.cpp differs from the fresh generator render "
              "(diff-bytes: %d, first difference: %s)"
              % (diff_len, _first_difference(rendered_bytes, disk_tables)))
        print("tables: %d, fields: %d, switch-cases: %d, diff-bytes: %d"
              % (tables_count, fields_count, switch_count, diff_len))
        return 1
    report.append("src/i18n_tables.cpp: sha256 %s (%d bytes) - byte-identical to fresh generator render"
                  % (gen_sha, len(rendered_bytes)))

    # ---- 3) parse the regenerated C++ and prove semantic equality ---------
    try:
        generated = parse_generated_tables_cpp(rendered)
        failures = []
        source_codes = [code for _, code in model.locale_mappings]
        ui_for_code = {code: ui for ui, code in model.locale_mappings}
        source_symbol_of = dict(model.getstrings)
        json_codes = list(data["locales"].keys())

        # enum / field / seed mapping
        if data["meta"]["fields"] != model.fields:
            failures.append("field order: meta.fields != LocalizedStrings declaration order")
        if model.string_ids != list(data["meta"]["string_id_to_field"].keys()):
            failures.append("string_id_to_field key order != StringId enum order")
        source_sid_map = {sid: model.switch_map[sid] for sid in model.string_ids}
        if source_sid_map != data["meta"]["string_id_to_field"]:
            failures.append("string_id_to_field mapping != current I18n::Get switch mapping")
        if source_codes != json_codes:
            failures.append("locales order: JSON keys != kLocaleMappings config-code order")
        if [ui for ui, _ in model.locale_mappings] != \
                [data["locales"][code]["ui_locale"] for code in json_codes]:
            failures.append("locales[].ui_locale != kLocaleMappings UiLocale order")
        if [data["locales"][code]["symbol"] for code in json_codes] != \
                [source_symbol_of[ui] for ui, _ in model.locale_mappings]:
            failures.append("locales[].symbol != GetStrings table targets")

        # trailing defaults
        source_defaults = [
            (field, model.trailing_defaults[field])
            for field in model.fields if field in model.trailing_defaults
        ]
        json_defaults = [
            (field, data["meta"]["trailing_defaults"][field])
            for field in data["meta"]["fields"]
            if field in data["meta"]["trailing_defaults"]
        ]
        defaults_compared = len(source_defaults)
        defaults_mismatch = 0
        if source_defaults != json_defaults:
            defaults_mismatch = sum(
                1 for a, b in zip(source_defaults, json_defaults) if a != b
            ) + abs(len(source_defaults) - len(json_defaults))
            failures.append("trailing defaults: struct defaults != meta.trailing_defaults")

        # tables: same symbol set, same order in the generated file, same
        # locale binding, same mode, same designated sets
        generated_symbol_order = list(generated.tables.keys())
        json_symbol_order = [data["locales"][code]["symbol"] for code in json_codes]
        if generated_symbol_order != json_symbol_order:
            failures.append("generated table definition order != locales[] order")
        if set(generated.tables) != set(model.tables):
            failures.append("generated table symbol set != source table symbol set")

        source_norm = {}
        gen_norm = {}
        field_index = {field: index for index, field in enumerate(model.fields)}
        json_field_index = {field: index for index, field in enumerate(data["meta"]["fields"])}
        source_maps = {}
        gen_maps = {}
        emitted_compared = 0
        emitted_mismatch = 0
        form_mismatch = 0
        span_identical = 0
        span_total = 0
        span_multiline = 0
        span_ucn = 0
        span_other = 0
        decl_identical = 0
        tables_compared = 0
        for code in source_codes:
            ui_locale = ui_for_code[code]
            symbol = source_symbol_of[ui_locale]
            source_table = model.tables[symbol]
            generated_table = generated.tables.get(symbol)
            if generated_table is None:
                failures.append("generated file is missing table %s" % symbol)
                continue
            tables_compared += 1
            if source_table.declaration_line == generated_table.declaration_line:
                decl_identical += 1
            else:
                failures.append("table declaration line differs for %s" % symbol)

            src_mode, src_emitted, src_map = normalize_table(
                source_table, model.fields, field_index, "src/i18n.cpp")
            gen_mode, gen_emitted, gen_map = normalize_table(
                generated_table, data["meta"]["fields"], json_field_index,
                "src/i18n_tables.cpp")
            source_norm[code] = (symbol, src_mode, src_emitted)
            gen_norm[code] = (symbol, gen_mode, gen_emitted)
            source_maps[code] = src_map
            gen_maps[code] = gen_map
            expected_mode = "positional" if code == ENGLISH_CODE else "designated"
            if src_mode != expected_mode or gen_mode != expected_mode:
                failures.append("table %s mode mismatch (src=%s gen=%s expected=%s)"
                                % (symbol, src_mode, gen_mode, expected_mode))
            if [field for field, _ in src_emitted] != [field for field, _ in gen_emitted]:
                failures.append("table %s designated/positional field set differs" % symbol)
            if len(src_emitted) != len(gen_emitted):
                failures.append("table %s initializer count differs (%d vs %d)"
                                % (symbol, len(src_emitted), len(gen_emitted)))
            if code == ENGLISH_CODE:
                if not gen_emitted or gen_emitted[-1][0] != ENGLISH_POSITIONAL_TAIL_FIELD:
                    failures.append("English positional aggregate does not end with %s"
                                    % ENGLISH_POSITIONAL_TAIL_FIELD)
                if data["locales"][code].get("positional") is not True:
                    failures.append("locales['en'].positional is not true")
            for index in range(min(len(src_emitted), len(gen_emitted))):
                emitted_compared += 1
                if src_emitted[index] != gen_emitted[index]:
                    emitted_mismatch += 1
                    if emitted_mismatch <= 10:
                        failures.append(
                            "emitted initializer mismatch %s.%s: src=%s gen=%s"
                            % (code, src_emitted[index][0],
                               hex16(src_emitted[index][1]), hex16(gen_emitted[index][1]))
                        )
                # byte-for-byte initializer span comparison where possible
                src_entry = source_table.entries[index]
                gen_entry = generated_table.entries[index]
                span_total += 1
                if src_entry.span_text == gen_entry.span_text:
                    span_identical += 1
                elif "\n" in src_entry.span_text:
                    span_multiline += 1
                elif "\\u" in src_entry.span_text or "\\U" in src_entry.span_text:
                    span_ucn += 1
                else:
                    span_other += 1

        # effective matrix (89 x 450 cells) decoded UTF-16 code units
        source_cells, source_inherited = effective_cells(
            source_codes, source_maps, model.trailing_defaults, model.fields)
        generated_cells, generated_inherited = effective_cells(
            json_codes, gen_maps, data["meta"]["trailing_defaults"], data["meta"]["fields"])
        cells_compared = len(source_cells)
        cells_mismatch = 0
        if len(source_cells) != len(generated_cells):
            cells_mismatch = abs(len(source_cells) - len(generated_cells))
            failures.append("effective cell count differs (%d vs %d)"
                            % (len(source_cells), len(generated_cells)))
        for index in range(min(len(source_cells), len(generated_cells))):
            if source_cells[index] != generated_cells[index]:
                cells_mismatch += 1
                if cells_mismatch <= 10:
                    failures.append(
                        "effective cell mismatch %s.%s: src=%s gen=%s"
                        % (source_cells[index][0], source_cells[index][1],
                           source_cells[index][2], generated_cells[index][2])
                    )
        if source_inherited != generated_inherited:
            failures.append("inherited cell count differs (%d vs %d)"
                            % (source_inherited, generated_inherited))

        # switch: 450 pairs, canonicalized in StringId enum order
        gen_switch_map = {}
        gen_switch_ids = []
        for sid, field in generated.switch_pairs:
            if sid in gen_switch_map:
                failures.append("generated switch has duplicate case %s" % sid)
            gen_switch_map[sid] = field
            gen_switch_ids.append(sid)
        if len(gen_switch_map) != EXPECTED_SWITCH_CASE_COUNT:
            failures.append("generated switch has %d pairs, expected %d"
                            % (len(gen_switch_map), EXPECTED_SWITCH_CASE_COUNT))
        if set(gen_switch_map) != set(model.string_ids):
            failures.append("generated switch cases do not cover the StringId enum exactly")
        if set(gen_switch_map.values()) != set(model.fields):
            failures.append("generated switch fields do not cover LocalizedStrings exactly")
        if len(set(gen_switch_map.values())) != len(gen_switch_map):
            failures.append("generated switch maps two StringIds to one field")
        switch_compared = 0
        switch_mismatch = 0
        for sid in model.string_ids:
            if sid in gen_switch_map:
                switch_compared += 1
                if gen_switch_map[sid] != model.switch_map[sid]:
                    switch_mismatch += 1
                    if switch_mismatch <= 10:
                        failures.append("switch mismatch %s: src=%s gen=%s"
                                        % (sid, model.switch_map[sid], gen_switch_map[sid]))
        if gen_switch_ids != model.string_ids:
            failures.append("generated switch case order is not the StringId enum order")
        source_switch_positions_differ = [
            index for index, (sid, _) in enumerate(model.switch_pairs)
            if sid != model.string_ids[index]
        ]

        # GetStrings pairs
        getstrings_compared = 0
        getstrings_mismatch = 0
        for ui_locale, symbol in model.getstrings:
            match = [
                (code, data["locales"][code])
                for code in json_codes
                if data["locales"][code]["ui_locale"] == ui_locale
            ]
            getstrings_compared += 1
            if len(match) != 1 or match[0][1]["symbol"] != symbol:
                getstrings_mismatch += 1
                failures.append("GetStrings %s -> %s disagrees with JSON locales" % (ui_locale, symbol))
        if model.getstrings_fallback_symbol != data["locales"][ENGLISH_CODE]["symbol"]:
            failures.append("GetStrings Auto fallback %s != locales['en'].symbol %s"
                            % (model.getstrings_fallback_symbol,
                               data["locales"][ENGLISH_CODE]["symbol"]))

        # ---- canonical semantic dump diff ---------------------------------
        source_dump = build_source_dump(model, source_norm, source_cells)
        generated_dump = build_generated_dump(data, generated, gen_norm, generated_cells)
        if source_dump == generated_dump:
            diff_bytes = 0
        else:
            diff_bytes = _diff_bytes(source_dump, generated_dump,
                                     "src/i18n.cpp semantics",
                                     "src/i18n_tables.cpp semantics")
            failures.append("canonical semantic dump differs (diff-bytes: %d)" % diff_bytes)

        report.append(
            "tables-compared: %d (symbol binding, order, mode, designated sets)"
            % tables_compared
        )
        report.append(
            "emitted-initializers-compared: %d (decoded UTF-16 code units; mismatches: %d)"
            % (emitted_compared, emitted_mismatch)
        )
        report.append(
            "inherited-cells-compared: %d (87 locales x 183 fields via English trailing defaults)"
            % source_inherited
        )
        report.append(
            "cells-compared: %d (%d x %d effective matrix, decoded UTF-16 code units; mismatches: %d)"
            % (cells_compared, len(source_codes), len(model.fields), cells_mismatch)
        )
        report.append(
            "trailing-defaults-compared: %d (struct defaults vs JSON vs English positional; mismatches: %d)"
            % (defaults_compared, defaults_mismatch)
        )
        report.append(
            "switch-cases-compared: %d (StringId -> field pairs; mismatches: %d)"
            % (switch_compared, switch_mismatch)
        )
        report.append(
            "getstrings-pairs-compared: %d (UiLocale -> table symbol; mismatches: %d)"
            % (getstrings_compared, getstrings_mismatch)
        )
        report.append(
            "byte-identical-table-declaration-lines: %d / %d"
            % (decl_identical, tables_compared)
        )
        report.append(
            "byte-identical-initializer-spans: %d / %d "
            "(remaining differ only in source formatting: multiline=%d, ucn-escape=%d, other=%d; "
            "decoded UTF-16 equality proven above)"
            % (span_identical, span_total, span_multiline, span_ucn, span_other)
        )
        report.append(
            "switch-note: current I18n::Get textual case order differs from StringId enum order "
            "at %d of %d positions (historical grouping; mapping proven equal as parsed pairs)"
            % (len(source_switch_positions_differ), len(model.switch_pairs))
        )
        report.append(
            "semantic-dump: source %d bytes, generated %d bytes, diff-bytes: %d"
            % (len(source_dump), len(generated_dump), diff_bytes)
        )
    except BootstrapError as exc:
        print("VERIFY: FAIL")
        print("error: %s" % exc)
        return 1
    except Exception as exc:  # fail loudly instead of a traceback
        print("VERIFY: FAIL")
        print("unexpected verification error: %s: %s" % (type(exc).__name__, exc))
        return 1

    for line in report:
        print(line)
    if failures:
        print("VERIFY: FAIL")
        for failure in failures[:40]:
            print("  MISMATCH: %s" % failure)
        if len(failures) > 40:
            print("  ... and %d more" % (len(failures) - 40))
        print("tables: %d, fields: %d, switch-cases: %d, diff-bytes: %d"
              % (tables_count, fields_count, switch_count,
                 diff_bytes if "diff_bytes" in locals() else -1))
        return 1
    print("tables: %d, fields: %d, switch-cases: %d, diff-bytes: %d"
          % (tables_count, fields_count, switch_count, diff_bytes))
    print("VERIFY: PASS")
    return 0


# ---------------------------------------------------------------------------
# Extraction
# ---------------------------------------------------------------------------
def run_extract(repo_root, json_path):
    model = parse_source(repo_root)
    if model.stats.get("layout") != "monolithic":
        fail(
            "bootstrap extraction is the one-time pre-switchover path (monolithic "
            "src/i18n.cpp); the E3 split keeps i18n/strings.json as the source of truth - "
            "regenerate with tools/generate_i18n_tables.py (--check / --self-test)"
        )
    document = build_json_document(model)
    json_bytes = serialize_json(document)
    json_sha = hashlib.sha256(json_bytes).hexdigest()
    parent = os.path.dirname(json_path)
    if parent and not os.path.isdir(parent):
        os.makedirs(parent, exist_ok=True)
    tmp_path = json_path + ".tmp"
    try:
        with open(tmp_path, "wb") as handle:
            handle.write(json_bytes)
        os.replace(tmp_path, json_path)
    except OSError as exc:
        fail("cannot write %s: %s" % (json_path, exc))
    print("wrote %s (%d bytes, sha256 %s)" % (json_path, len(json_bytes), json_sha))
    print("locales: %d, fields: %d (%d X-macro + %d trailing), switch-cases: %d, "
          "trailing-defaults: %d"
          % (len(document["locales"]), len(model.fields), len(model.xmacro_fields),
             len(model.trailing_fields), len(model.switch_pairs),
             len(model.trailing_defaults)))
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Bootstrap i18n/strings.json from src/i18n.cpp (Wave E3 E-3.1)."
    )
    parser.add_argument("--verify", action="store_true",
                        help="prove the committed JSON and generated tables match src/i18n.cpp")
    parser.add_argument("--out", "--json", dest="out", default=DEFAULT_JSON,
                        help="strings JSON path (default: %s)" % DEFAULT_JSON)
    parser.add_argument("--tables-cpp", default=DEFAULT_TABLES_CPP,
                        help="generated tables C++ path (default: %s)" % DEFAULT_TABLES_CPP)
    parser.add_argument("--generator", default=DEFAULT_GENERATOR,
                        help="generator script path (default: %s)" % DEFAULT_GENERATOR)
    parser.add_argument("--repo-root", default=None,
                        help="repository root (default: the parent of tools/)")
    args = parser.parse_args(argv)

    repo_root = args.repo_root
    if repo_root is None:
        repo_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

    def resolve(path):
        return path if os.path.isabs(path) else os.path.join(repo_root, path)

    try:
        if args.verify:
            return run_verify(repo_root, resolve(args.out), resolve(args.tables_cpp),
                              resolve(args.generator))
        return run_extract(repo_root, resolve(args.out))
    except BootstrapError as exc:
        print("bootstrap_i18n_json.py: error: %s" % exc, file=sys.stderr)
        if args.verify:
            print("VERIFY: FAIL")
        return 1


if __name__ == "__main__":
    sys.exit(main())
