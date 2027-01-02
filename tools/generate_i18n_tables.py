#!/usr/bin/env python3
"""Wave E3 E-3.2 - generate src/i18n_tables.cpp from i18n/strings.json.

WHAT THIS EMITS
    The 89 locale string tables (kStringsKorean ... kStringsKonkaniGoan) and
    the 450-case I18n::Get(StringId) switch, as static data plus the switch
    only. The emitted file is checked in ("GENERATED FILE, DO NOT EDIT BY
    HAND" header, JSON SHA-256 provenance, no timestamp). No Python is needed
    at build or run time.

SOURCE OF TRUTH
    i18n/strings.json (UTF-8, LF only, no duplicate object keys):
      meta.fields             - the 450 LocalizedStrings members in
                                declaration order; the last member is
                                language_search_auto_chip (P9b-3 U5 pin)
      meta.trailing_defaults  - the English trailing defaults declared on the
                                struct (the inherited fallback of every locale
                                that does not designate a field)
      meta.string_id_to_field - explicit StringId -> field pair map, in
                                StringId enum order (the I18n::Get mapping)
      locales[<config_code>]  - ordered in kLocaleMappings / UiLocale enum
                                order (excluding Auto); each entry carries
                                ui_locale, symbol, the authored `table`
                                (field -> string, designated/effective set)
                                and `positional: true` on `en` only (the
                                English positional aggregate whose LAST
                                initializer must be language_search_auto_chip)

DETERMINISM
    Same JSON bytes in, byte-identical `src/i18n_tables.cpp` out. The
    provenance header carries CONSTANTS (generator version, schema, JSON
    SHA-256, measured counts), never `datetime.now()` or host data, so a
    regeneration months later is still byte-identical. Output is LF only.
    `--check` re-renders and diffs against the file on disk (exit 1 on drift)
    - use it as a CI gate after any manual edit.

DRIFT FAILURES (fail loudly, exit 1)
    - JSON schema drift: unknown/missing keys, wrong types, duplicate keys,
      UTF-8 BOM, CR bytes, non-canonical schema/generator/generator_version.
    - Enum drift: src/i18n.hpp StringId enum members (before EnumCount) must
      equal meta.string_id_to_field keys in the same order; UiLocale enum
      members after Auto must equal the locales[].ui_locale sequence.
      When struct LocalizedStrings has moved to src/i18n.hpp (Wave E3 E-3.3
      state) its field order and trailing defaults are verified too.
    - Map drift: StringId -> field must be a bijection onto meta.fields.
    - Count drift: locales 89, fields 450, string_ids 450, switch_cases 450
      (both in meta.counts and against the real enum/list sizes).
    - Table drift: unknown field names, missing Korean full table, missing
      English positional entry, inherited field without a trailing default,
      English positional value disagreeing with the trailing default, bad or
      duplicate table symbols, positional flag on a non-English locale.

WHAT IS NOT GENERATED
    src/i18n.hpp (StringId / UiLocale enums, struct LocalizedStrings with the
    X-macro and both static_asserts, extern table declarations,
    GetStrings(UiLocale)) and src/i18n.cpp (GetStrings dispatch,
    kLocaleMappings and all logic) stay hand-written - regeneration must
    never be able to clobber reviewed logic.

USAGE
    python tools/generate_i18n_tables.py              # render src/i18n_tables.cpp
    python tools/generate_i18n_tables.py --check      # exit 1 if the file on disk is stale
    python tools/generate_i18n_tables.py --self-test  # 27 drift/schema/enum cases (temp copies only)

    Options: --json PATH, --out PATH, --repo-root DIR.
    --self-test writes only under a private temporary directory (a copy of
    src/i18n.hpp plus mutated JSON documents) and never touches repository
    files; every case asserts the generator's exit code and error class, and
    the summary line is `SUMMARY: 27/27 PASS` on success.
    Python 3.8+, standard library only.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile

# ---------------------------------------------------------------------------
# Schema / provenance constants (deliberately NOT "today")
# ---------------------------------------------------------------------------
GENERATOR_VERSION = "1.0.0"
SCHEMA = "emebalachat-i18n-strings/1"
GENERATOR_NAME = "tools/generate_i18n_tables.py"

DEFAULT_JSON = os.path.join("i18n", "strings.json")
DEFAULT_OUT = os.path.join("src", "i18n_tables.cpp")
I18N_HPP = os.path.join("src", "i18n.hpp")

EXPECTED_LOCALES = 89
EXPECTED_FIELDS = 450
EXPECTED_STRING_IDS = 450
EXPECTED_SWITCH_CASES = 450
EXPECTED_UI_LOCALE_MEMBERS = 90  # Auto + the 89 selectable UI locales
ENGLISH_POSITIONAL_TAIL_FIELD = "language_search_auto_chip"
KOREAN_CODE = "ko"
ENGLISH_CODE = "en"

FIELD_NAME_RE = re.compile(r"^[a-z][a-z0-9_]*$")
STRING_ID_RE = re.compile(r"^[A-Z][A-Za-z0-9]*$")
CONFIG_CODE_RE = re.compile(r"^[A-Za-z0-9-]+$")
TABLE_SYMBOL_RE = re.compile(r"^kStrings[A-Za-z0-9]+$")
UI_LOCALE_RE = re.compile(r"^[A-Z][A-Za-z0-9]*$")

WIDE_LITERAL_BODY_RE = re.compile(r'L"((?:[^"\\]|\\.)*)"', re.S)
STRUCT_FIELD_RE = re.compile(
    r'const\s+wchar_t\s*\*\s*(\w+)\s*=\s*((?:L"(?:[^"\\]|\\.)*"\s*)+);', re.S
)

META_KEYS = {
    "schema",
    "generator",
    "generator_version",
    "counts",
    "policy",
    "fields",
    "trailing_defaults",
    "string_id_to_field",
}
COUNT_KEYS = {"locales", "fields", "string_ids", "switch_cases"}
POLICY_KEYS = {"korean", "english", "other_locales"}


class GenerationError(Exception):
    """A loud, fail-closed generation error (bad schema, enum, map or count)."""


def fail(message):
    raise GenerationError(message)


def _require(condition, message):
    if not condition:
        fail(message)


def _is_int(value):
    return isinstance(value, int) and not isinstance(value, bool)


# ---------------------------------------------------------------------------
# Strict JSON loading
# ---------------------------------------------------------------------------
def _no_duplicate_keys(pairs):
    obj = {}
    for key, value in pairs:
        if key in obj:
            fail("duplicate JSON object key %r" % (key,))
        obj[key] = value
    return obj


def parse_json_bytes(raw, label="i18n/strings.json"):
    """Decode strict UTF-8/LF JSON bytes, rejecting BOM, CR and duplicate keys."""
    if raw.startswith(b"\xef\xbb\xbf"):
        fail("%s starts with a UTF-8 BOM; the source of truth must be plain UTF-8" % label)
    if b"\r" in raw:
        fail("%s contains CR bytes; the source of truth must use LF line endings" % label)
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError as exc:
        fail("%s is not valid UTF-8: %s" % (label, exc))
    try:
        return json.loads(text, object_pairs_hook=_no_duplicate_keys)
    except GenerationError:
        raise
    except ValueError as exc:
        fail("%s is not valid JSON: %s" % (label, exc))


# ---------------------------------------------------------------------------
# C++ source scanning (only what the contract checks need)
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


def parse_enum_members(hpp_text, enum_name):
    """Return the enumerator identifiers of `enum class <enum_name>` in order."""
    clean = blank_comments(hpp_text)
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
    if not members:
        fail("enum class %s parsed as empty" % enum_name)
    return members


def decode_wide_literal_run(text, where):
    """Decode one or more adjacent L"..." literals (C++ escapes) into a string."""
    bodies = WIDE_LITERAL_BODY_RE.findall(text)
    leftover = WIDE_LITERAL_BODY_RE.sub("", text)
    if not bodies or leftover.strip():
        fail("malformed wide string literal run (%s)" % where)
    out = []
    simple = {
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
    for body in bodies:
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
            if esc in simple:
                out.append(simple[esc])
                i += 2
            elif esc in ("u", "U"):
                width = 4 if esc == "u" else 8
                digits = body[i + 2:i + 2 + width]
                if len(digits) != width or not re.fullmatch(
                    r"[0-9A-Fa-f]{%d}" % width, digits
                ):
                    fail("malformed \\%s escape in wide literal (%s)" % (esc, where))
                codepoint = int(digits, 16)
                if codepoint > 0x10FFFF or 0xD800 <= codepoint <= 0xDFFF:
                    fail(
                        "invalid universal character name \\%s%s (%s)"
                        % (esc, digits, where)
                    )
                out.append(chr(codepoint))
                i += 2 + width
            else:
                fail("unsupported escape \\%s in wide literal (%s)" % (esc, where))
    return "".join(out)


def parse_struct_layout(hpp_text):
    """Parse a LocalizedStrings definition already moved to src/i18n.hpp.

    Returns (field_order, trailing_defaults). Only used when the Wave E3 E-3.3
    switchover has moved the struct out of src/i18n.cpp into the header.
    """
    clean = blank_comments(hpp_text)
    head = re.search(
        r"#define\s+EMEBALA_LSTR_FIELDS\(X\)(.*?)struct\s+LocalizedStrings\s*\{",
        clean,
        re.S,
    )
    if head is None:
        fail(
            "src/i18n.hpp defines struct LocalizedStrings but the "
            "EMEBALA_LSTR_FIELDS(X) X-macro was not found before it"
        )
    xmacro_fields = re.findall(r"X\(\s*(\w+)\s*\)", head.group(1))
    body_match = re.search(r"struct\s+LocalizedStrings\s*\{(.*?)\n\};", clean, re.S)
    if body_match is None:
        fail("could not find the end of struct LocalizedStrings in src/i18n.hpp")
    body = body_match.group(1)
    marker = "#undef EMEBALA_LSTR_FIELD"
    if marker not in body:
        fail("struct LocalizedStrings in src/i18n.hpp has no '%s' marker" % marker)
    tail = body.split(marker, 1)[1]
    trailing_fields = []
    defaults = {}
    pos = 0
    while True:
        while pos < len(tail) and tail[pos].isspace():
            pos += 1
        if pos >= len(tail):
            break
        match = STRUCT_FIELD_RE.match(tail, pos)
        if match is None:
            fail(
                "unexpected text in struct LocalizedStrings trailing members: %r"
                % (tail[pos:pos + 80],)
            )
        name = match.group(1)
        trailing_fields.append(name)
        defaults[name] = decode_wide_literal_run(
            match.group(2), "LocalizedStrings default %s" % name
        )
        pos = match.end()
    fields = xmacro_fields + trailing_fields
    if len(fields) != len(set(fields)):
        fail("struct LocalizedStrings in src/i18n.hpp declares duplicate members")
    return fields, defaults


# ---------------------------------------------------------------------------
# Schema / enum / map / count validation
# ---------------------------------------------------------------------------
def validate_document(data, hpp_text):
    """Validate the whole JSON contract; raise GenerationError on any drift."""
    _require(isinstance(data, dict), "top-level JSON value must be an object")
    _require(
        set(data.keys()) == {"meta", "locales"},
        "top-level JSON keys must be exactly meta, locales (got %s)"
        % sorted(data.keys()),
    )
    meta = data["meta"]
    _require(isinstance(meta, dict), "meta must be an object")
    _require(
        set(meta.keys()) == META_KEYS,
        "meta keys must be exactly %s (got %s)"
        % (sorted(META_KEYS), sorted(meta.keys())),
    )
    _require(meta["schema"] == SCHEMA, "meta.schema %r != %r" % (meta["schema"], SCHEMA))
    _require(
        meta["generator"] == GENERATOR_NAME,
        "meta.generator %r != %r" % (meta["generator"], GENERATOR_NAME),
    )
    _require(
        meta["generator_version"] == GENERATOR_VERSION,
        "meta.generator_version %r != %r"
        % (meta["generator_version"], GENERATOR_VERSION),
    )

    counts = meta["counts"]
    _require(isinstance(counts, dict), "meta.counts must be an object")
    _require(
        set(counts.keys()) == COUNT_KEYS,
        "meta.counts keys must be exactly %s (got %s)"
        % (sorted(COUNT_KEYS), sorted(counts.keys())),
    )
    expected_counts = {
        "locales": EXPECTED_LOCALES,
        "fields": EXPECTED_FIELDS,
        "string_ids": EXPECTED_STRING_IDS,
        "switch_cases": EXPECTED_SWITCH_CASES,
    }
    for key, expected in expected_counts.items():
        value = counts[key]
        _require(_is_int(value), "meta.counts.%s must be an integer" % key)
        _require(
            value == expected,
            "meta.counts.%s == %d, expected %d" % (key, value, expected),
        )

    policy = meta["policy"]
    _require(isinstance(policy, dict), "meta.policy must be an object")
    _require(
        set(policy.keys()) == POLICY_KEYS,
        "meta.policy keys must be exactly %s (got %s)"
        % (sorted(POLICY_KEYS), sorted(policy.keys())),
    )
    for key in POLICY_KEYS:
        _require(
            isinstance(policy[key], str) and policy[key].strip() != "",
            "meta.policy.%s must be a non-empty string" % key,
        )

    # ---- fields -----------------------------------------------------------
    fields = meta["fields"]
    _require(isinstance(fields, list), "meta.fields must be a list")
    _require(
        all(isinstance(field, str) for field in fields),
        "meta.fields entries must be strings",
    )
    _require(
        len(fields) == EXPECTED_FIELDS,
        "meta.fields has %d entries, expected %d" % (len(fields), EXPECTED_FIELDS),
    )
    _require(len(set(fields)) == len(fields), "meta.fields contains duplicate names")
    for field in fields:
        _require(
            FIELD_NAME_RE.fullmatch(field) is not None,
            "meta.fields entry %r is not a snake_case field name" % (field,),
        )
    _require(
        counts["fields"] == len(fields),
        "meta.counts.fields %d != len(meta.fields) %d" % (counts["fields"], len(fields)),
    )
    _require(
        fields[-1] == ENGLISH_POSITIONAL_TAIL_FIELD,
        "meta.fields must end with %s (the English positional tail pin), got %s"
        % (ENGLISH_POSITIONAL_TAIL_FIELD, fields[-1]),
    )
    field_index = {field: index for index, field in enumerate(fields)}

    # ---- trailing defaults ------------------------------------------------
    trailing_defaults = meta["trailing_defaults"]
    _require(isinstance(trailing_defaults, dict), "meta.trailing_defaults must be an object")
    for field, value in trailing_defaults.items():
        _require(
            isinstance(field, str) and field in field_index,
            "meta.trailing_defaults key %r is not a meta.fields member" % (field,),
        )
        _require(
            isinstance(value, str),
            "meta.trailing_defaults[%r] must be a string" % (field,),
        )

    # ---- StringId -> field map --------------------------------------------
    mapping = meta["string_id_to_field"]
    _require(isinstance(mapping, dict), "meta.string_id_to_field must be an object")
    _require(
        len(mapping) == EXPECTED_STRING_IDS,
        "meta.string_id_to_field has %d entries, expected %d"
        % (len(mapping), EXPECTED_STRING_IDS),
    )
    _require(
        counts["string_ids"] == len(mapping),
        "meta.counts.string_ids %d != len(meta.string_id_to_field) %d"
        % (counts["string_ids"], len(mapping)),
    )
    _require(
        counts["switch_cases"] == len(mapping),
        "meta.counts.switch_cases %d != len(meta.string_id_to_field) %d"
        % (counts["switch_cases"], len(mapping)),
    )
    mapped_fields = []
    for sid, field in mapping.items():
        _require(
            isinstance(sid, str) and STRING_ID_RE.fullmatch(sid) is not None,
            "meta.string_id_to_field key %r is not a StringId identifier" % (sid,),
        )
        _require(
            isinstance(field, str) and field in field_index,
            "meta.string_id_to_field[%r] = %r is not a meta.fields member" % (sid, field),
        )
        mapped_fields.append(field)
    _require(
        len(set(mapped_fields)) == len(mapped_fields),
        "meta.string_id_to_field maps two StringIds to the same field",
    )
    _require(
        set(mapped_fields) == set(fields),
        "meta.string_id_to_field targets do not cover meta.fields exactly",
    )

    # ---- src/i18n.hpp enum contract ---------------------------------------
    string_ids = parse_enum_members(hpp_text, "StringId")
    _require(
        string_ids[-1] == "EnumCount",
        "StringId enum must end with EnumCount, got %s" % string_ids[-1],
    )
    enum_ids = string_ids[:-1]
    _require(
        len(enum_ids) == EXPECTED_STRING_IDS,
        "StringId enum has %d members before EnumCount, expected %d"
        % (len(enum_ids), EXPECTED_STRING_IDS),
    )
    _require(
        len(set(enum_ids)) == len(enum_ids),
        "StringId enum contains duplicate members",
    )
    json_sids = list(mapping.keys())
    _require(
        json_sids == enum_ids,
        "meta.string_id_to_field keys are not the StringId enum order (%s)"
        % _first_list_divergence(json_sids, enum_ids, "json", "i18n.hpp"),
    )

    ui_members = parse_enum_members(hpp_text, "UiLocale")
    _require(
        ui_members[0] == "Auto",
        "UiLocale enum must start with Auto, got %s" % ui_members[0],
    )
    _require(
        len(ui_members) == EXPECTED_UI_LOCALE_MEMBERS,
        "UiLocale enum has %d members, expected %d"
        % (len(ui_members), EXPECTED_UI_LOCALE_MEMBERS),
    )
    _require(
        len(set(ui_members)) == len(ui_members),
        "UiLocale enum contains duplicate members",
    )
    expected_ui_locales = ui_members[1:]

    # ---- locales ----------------------------------------------------------
    locales = data["locales"]
    _require(isinstance(locales, dict), "locales must be an object")
    _require(
        len(locales) == EXPECTED_LOCALES,
        "locales has %d entries, expected %d" % (len(locales), EXPECTED_LOCALES),
    )
    _require(
        counts["locales"] == len(locales),
        "meta.counts.locales %d != len(locales) %d" % (counts["locales"], len(locales)),
    )
    _require(
        len(expected_ui_locales) == EXPECTED_LOCALES,
        "UiLocale enum exposes %d selectable locales, expected %d"
        % (len(expected_ui_locales), EXPECTED_LOCALES),
    )

    seen_symbols = set()
    seen_ui_locales = []
    for index, (code, entry) in enumerate(locales.items()):
        _require(
            isinstance(code, str) and CONFIG_CODE_RE.fullmatch(code) is not None,
            "locales key %r is not a config code" % (code,),
        )
        _require(isinstance(entry, dict), "locales[%r] must be an object" % (code,))
        required_keys = {"ui_locale", "symbol", "table"}
        if code == ENGLISH_CODE:
            required_keys.add("positional")
        _require(
            set(entry.keys()) == required_keys,
            "locales[%r] keys must be exactly %s (got %s)"
            % (code, sorted(required_keys), sorted(entry.keys())),
        )
        ui_locale = entry["ui_locale"]
        _require(
            isinstance(ui_locale, str) and UI_LOCALE_RE.fullmatch(ui_locale) is not None,
            "locales[%r].ui_locale %r is not a UiLocale identifier" % (code, ui_locale),
        )
        symbol = entry["symbol"]
        _require(
            isinstance(symbol, str) and TABLE_SYMBOL_RE.fullmatch(symbol) is not None,
            "locales[%r].symbol %r is not a kStrings* table symbol" % (code, symbol),
        )
        _require(symbol not in seen_symbols, "duplicate table symbol %r" % (symbol,))
        seen_symbols.add(symbol)
        seen_ui_locales.append(ui_locale)
        if index < len(expected_ui_locales):
            _require(
                ui_locale == expected_ui_locales[index],
                "locales[%d] (%r) ui_locale %s != UiLocale enum member %s"
                % (index, code, ui_locale, expected_ui_locales[index]),
            )
        if code == ENGLISH_CODE:
            _require(
                entry["positional"] is True,
                "locales[%r].positional must be the boolean true (English positional aggregate)"
                % ENGLISH_CODE,
            )
        table = entry["table"]
        _require(isinstance(table, dict), "locales[%r].table must be an object" % (code,))
        _require(len(table) > 0, "locales[%r].table is empty" % (code,))
        for field, value in table.items():
            _require(
                isinstance(field, str) and field in field_index,
                "locales[%r].table field %r is not a meta.fields member" % (code, field),
            )
            _require(
                isinstance(value, str),
                "locales[%r].table[%r] must be a string" % (code, field),
            )

    _require(
        seen_ui_locales == expected_ui_locales,
        "locales[].ui_locale order does not match the UiLocale enum order (%s)"
        % _first_list_divergence(seen_ui_locales, expected_ui_locales, "json", "i18n.hpp"),
    )

    _require(
        KOREAN_CODE in locales,
        "locales must contain the Korean full table (%r)" % KOREAN_CODE,
    )
    _require(
        ENGLISH_CODE in locales,
        "locales must contain the English positional table (%r)" % ENGLISH_CODE,
    )
    korean_table = locales[KOREAN_CODE]["table"]
    _require(
        set(korean_table.keys()) == set(fields),
        "locales['ko'].table must designate all %d fields (full table), has %d"
        % (len(fields), len(korean_table)),
    )
    english_table = locales[ENGLISH_CODE]["table"]
    _require(
        set(english_table.keys()) == set(fields),
        "locales['en'].table must carry all %d fields (positional aggregate), has %d"
        % (len(fields), len(english_table)),
    )

    # The 87-locale trailing English inheritance: every inherited field must
    # resolve to a struct trailing default, and the English positional value
    # must agree with that default (the inherited effective value then equals
    # the English string).
    for field, value in trailing_defaults.items():
        _require(
            english_table[field] == value,
            "meta.trailing_defaults[%r] disagrees with locales['en'].table[%r]"
            % (field, field),
        )
    for code, entry in locales.items():
        if code == ENGLISH_CODE:
            continue
        table = entry["table"]
        for field in fields:
            if field not in table and field not in trailing_defaults:
                _require(
                    False,
                    "locales[%r] inherits field %r but meta.trailing_defaults has no "
                    "English default for it" % (code, field),
                )

    # ---- moved struct contract (E-3.3 state, optional today) --------------
    if re.search(r"struct\s+LocalizedStrings\s*\{", blank_comments(hpp_text)):
        hpp_fields, hpp_defaults = parse_struct_layout(hpp_text)
        _require(
            hpp_fields == fields,
            "src/i18n.hpp LocalizedStrings field order disagrees with meta.fields (%s)"
            % _first_list_divergence(hpp_fields, fields, "i18n.hpp", "json"),
        )
        _require(
            hpp_defaults == trailing_defaults,
            "src/i18n.hpp LocalizedStrings trailing defaults disagree with "
            "meta.trailing_defaults",
        )

    return {
        "locales": len(locales),
        "fields": len(fields),
        "switch_cases": len(mapping),
        "trailing_defaults": len(trailing_defaults),
    }


def _first_list_divergence(actual, expected, actual_label, expected_label):
    limit = min(len(actual), len(expected))
    for index in range(limit):
        if actual[index] != expected[index]:
            return "position %d: %s=%s, %s=%s" % (
                index,
                actual_label,
                actual[index],
                expected_label,
                expected[index],
            )
    if len(actual) != len(expected):
        return "length %s=%d vs %s=%d" % (
            actual_label,
            len(actual),
            expected_label,
            len(expected),
        )
    return "no divergence"


# ---------------------------------------------------------------------------
# Emission
# ---------------------------------------------------------------------------
def escape_wide(value, where):
    """Emit one C++ wide literal for `value` (raw UTF-8, MSVC /utf-8)."""
    out = []
    for ch in value:
        codepoint = ord(ch)
        if ch == '"':
            out.append('\\"')
        elif ch == "\\":
            out.append("\\\\")
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\t":
            out.append("\\t")
        elif ch == "\r":
            out.append("\\r")
        elif codepoint < 0x20 or codepoint == 0x7F or 0xD800 <= codepoint <= 0xDFFF:
            fail(
                "refusing to emit control/surrogate character U+%04X at %s"
                % (codepoint, where)
            )
        else:
            out.append(ch)
    return 'L"' + "".join(out) + '"'


def render(data, json_sha256):
    """Render the complete src/i18n_tables.cpp text (LF only) from validated data."""
    meta = data["meta"]
    locales = data["locales"]
    fields = meta["fields"]
    mapping = meta["string_id_to_field"]
    trailing_defaults = meta["trailing_defaults"]

    locale_count = len(locales)
    field_count = len(fields)
    switch_count = len(mapping)
    other_count = locale_count - 2
    korean_count = len(locales[KOREAN_CODE]["table"])
    english_count = len(locales[ENGLISH_CODE]["table"])

    lines = []
    lines.append("// ===========================================================================")
    lines.append("// GENERATED FILE, DO NOT EDIT BY HAND.")
    lines.append("//")
    lines.append("// Generated by:        python tools/generate_i18n_tables.py")
    lines.append("// Source of truth:     i18n/strings.json (UTF-8)")
    lines.append("// Source JSON SHA-256: %s" % json_sha256)
    lines.append("// Generator version:   %s" % GENERATOR_VERSION)
    lines.append("// Schema:              %s" % SCHEMA)
    lines.append("//")
    lines.append("// Provenance")
    lines.append("//   Extracted from ..... src/i18n.cpp + src/i18n.hpp by")
    lines.append("//                        tools/bootstrap_i18n_json.py (Wave E3 E-3.1)")
    lines.append("//   Locales ............ %d (UiLocale enum order / kLocaleMappings order)" % locale_count)
    lines.append("//   Fields ............. %d (LocalizedStrings declaration order)" % field_count)
    lines.append("//   Switch cases ....... %d (one per StringId before EnumCount)" % switch_count)
    lines.append("//   Korean (ko) ........ %d designated initializers (full table)" % korean_count)
    lines.append("//   English (en) ....... %d positional initializers in struct field order;" % english_count)
    lines.append("//                        %s is the LAST initializer" % ENGLISH_POSITIONAL_TAIL_FIELD)
    lines.append("//                        (P9b-3 U5 tail pin)")
    lines.append("//   Other locales ...... %d designated tables; every field not designated" % other_count)
    lines.append("//                        inherits the LocalizedStrings English trailing")
    lines.append("//                        default (%d trailing defaults in meta)" % len(trailing_defaults))
    lines.append("//")
    lines.append("// A double quote is backslash-escaped, a backslash doubles, and a newline")
    lines.append("// is emitted as \\n. Same JSON bytes in, same bytes out: no timestamps, no")
    lines.append("// host-dependent data.")
    lines.append("//")
    lines.append("// Contents")
    lines.append("//   1. The %d locale tables (kStrings*)" % locale_count)
    lines.append("//   2. I18n::Get(StringId) - the %d-case StringId -> field switch" % switch_count)
    lines.append("//")
    lines.append("// Hand-written half (never generated; wired by the Wave E3 E-3.3 switchover):")
    lines.append("//   src/i18n.hpp - StringId / UiLocale enums, struct LocalizedStrings")
    lines.append("//                  (X-macro + trailing English defaults + both static_asserts),")
    lines.append("//                  the extern table declarations and GetStrings(UiLocale)")
    lines.append("//   src/i18n.cpp - GetStrings(UiLocale), kLocaleMappings and the i18n logic")
    lines.append("// ===========================================================================")
    lines.append("")
    lines.append('#include "i18n.hpp"')
    lines.append("")
    lines.append("namespace emebalachat {")
    lines.append("")

    for index, (code, entry) in enumerate(locales.items(), 1):
        symbol = entry["symbol"]
        ui_locale = entry["ui_locale"]
        table = entry["table"]
        if code == ENGLISH_CODE:
            lines.append(
                "// ---- %d/%d %s (%s) %s: %d positional initializers (last = %s) ----"
                % (index, locale_count, code, ui_locale, symbol, len(table), ENGLISH_POSITIONAL_TAIL_FIELD)
            )
            lines.append("const LocalizedStrings %s = {" % symbol)
            for field in fields:
                lines.append("    %s," % escape_wide(table[field], "%s.%s" % (code, field)))
            lines.append("};")
        else:
            designated = [field for field in fields if field in table]
            inherited = field_count - len(designated)
            if inherited == 0:
                lines.append(
                    "// ---- %d/%d %s (%s) %s: %d designated initializers (full table) ----"
                    % (index, locale_count, code, ui_locale, symbol, len(designated))
                )
            else:
                lines.append(
                    "// ---- %d/%d %s (%s) %s: %d designated initializers, %d inherited ----"
                    % (index, locale_count, code, ui_locale, symbol, len(designated), inherited)
                )
            lines.append("const LocalizedStrings %s = {" % symbol)
            for field in designated:
                lines.append(
                    "    .%s = %s,"
                    % (field, escape_wide(table[field], "%s.%s" % (code, field)))
                )
            lines.append("};")
        lines.append("")

    lines.append("// I18n::Get: StringId -> LocalizedStrings member, cases in StringId enum order.")
    lines.append("std::wstring I18n::Get(StringId id) {")
    lines.append("    const auto& s = GetStrings(GetCurrentLocale());")
    lines.append("    switch (id) {")
    for sid, field in mapping.items():
        lines.append("        case StringId::%s: return s.%s;" % (sid, field))
    lines.append("        case StringId::EnumCount:")
    lines.append('        default: return L""; // empty by design - the completeness test skips it')
    lines.append("    }")
    lines.append("    // unreachable")
    lines.append("}")
    lines.append("")
    lines.append("} // namespace emebalachat")
    text = "\n".join(lines) + "\n"
    if "\r" in text:
        fail("rendered output unexpectedly contains CR bytes")
    return text


# ---------------------------------------------------------------------------
# I/O helpers
# ---------------------------------------------------------------------------
def read_bytes(path, label):
    try:
        with open(path, "rb") as handle:
            return handle.read()
    except OSError as exc:
        fail("cannot read %s (%s): %s" % (label, path, exc))


def decode_hpp(raw, label="src/i18n.hpp"):
    """Decode the header for parsing; normalize line endings only (parse-safe)."""
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError as exc:
        fail("%s is not valid UTF-8: %s" % (label, exc))
    return text.replace("\r\n", "\n").replace("\r", "\n")


# ---------------------------------------------------------------------------
# --self-test: the 27 drift/schema/enum cases, reproducible from the CLI
# ---------------------------------------------------------------------------
def _selftest_json_bytes(document):
    return (json.dumps(document, ensure_ascii=False, indent=2) + "\n").encode("utf-8")


def _selftest_hpp_with_struct(repo_root, hpp_text):
    """Return an hpp copy that carries struct LocalizedStrings (split or mono)."""
    if "struct LocalizedStrings {" in blank_comments(hpp_text):
        return hpp_text
    cpp_raw = read_bytes(os.path.join(repo_root, "src", "i18n.cpp"), "src/i18n.cpp")
    cpp_text = decode_hpp(cpp_raw, "src/i18n.cpp")
    start = cpp_text.find("#define EMEBALA_LSTR_FIELDS(X)")
    struct_at = cpp_text.find("struct LocalizedStrings {", start) if start >= 0 else -1
    end_at = cpp_text.find("\n};", struct_at) + 3 if struct_at >= 0 else -1
    if start < 0 or struct_at < 0 or end_at < 3:
        fail("self-test: struct LocalizedStrings not found in src/i18n.hpp or src/i18n.cpp")
    anchor = "enum class UiLocale {"
    if anchor not in hpp_text:
        fail("self-test: UiLocale enum anchor missing from src/i18n.hpp")
    return hpp_text.replace(anchor, cpp_text[start:end_at] + "\n\n" + anchor, 1)


def run_self_test(repo_root):
    """Run the 27 drift cases against temporary copies; never writes the repo."""
    print("generate_i18n_tables.py --self-test")
    try:
        base_raw = read_bytes(os.path.join(repo_root, DEFAULT_JSON), DEFAULT_JSON)
        base_data = parse_json_bytes(base_raw, DEFAULT_JSON)
        hpp_text = decode_hpp(read_bytes(os.path.join(repo_root, I18N_HPP), I18N_HPP),
                              I18N_HPP)
        hpp_with_struct = _selftest_hpp_with_struct(repo_root, hpp_text)
    except GenerationError as exc:
        print("SELF-TEST: FAIL (%s)" % exc)
        return 1

    script = os.path.abspath(__file__)

    def fresh_data():
        return parse_json_bytes(base_raw, DEFAULT_JSON)

    def invoke(hpp, raw_json, extra=()):
        with tempfile.TemporaryDirectory(prefix="e3_gen_selftest_") as tmp:
            os.makedirs(os.path.join(tmp, "src"), exist_ok=True)
            with open(os.path.join(tmp, "src", "i18n.hpp"), "wb") as handle:
                handle.write(hpp.encode("utf-8"))
            json_file = os.path.join(tmp, "case.json")
            with open(json_file, "wb") as handle:
                handle.write(raw_json)
            out_file = os.path.join(tmp, "out.cpp")
            proc = subprocess.run(
                [sys.executable, script, "--repo-root", tmp, "--json", json_file,
                 "--out", out_file] + list(extra),
                capture_output=True, text=True, encoding="utf-8", errors="replace",
            )
            rendered = None
            if os.path.exists(out_file):
                with open(out_file, "rb") as handle:
                    rendered = handle.read()
            return proc, rendered

    results = []

    def check(name, ok, detail=""):
        results.append(ok)
        if ok:
            print("[PASS] %s" % name)
        else:
            print("[FAIL] %s %s" % (name, detail.strip()[:200]))

    def expect_ok(name, hpp, raw_json, extra=()):
        proc, rendered = invoke(hpp, raw_json, extra)
        check(name, proc.returncode == 0 and (extra or (rendered is not None and len(rendered) > 0)),
              "rc=%d %s" % (proc.returncode, (proc.stdout + proc.stderr)))

    def expect_fail(name, hpp, raw_json, substring):
        proc, _ = invoke(hpp, raw_json)
        output = proc.stdout + proc.stderr
        check(name, proc.returncode != 0 and substring in output,
              "rc=%d expected %r in %r" % (proc.returncode, substring, output))

    # 1. valid baseline (struct present in the hpp copy)
    expect_ok("baseline", hpp_with_struct, _selftest_json_bytes(base_data))

    # 2-5. StringId map/enum drift
    d = fresh_data()
    first_sid = next(iter(d["meta"]["string_id_to_field"]))
    del d["meta"]["string_id_to_field"][first_sid]
    expect_fail("missing StringId entry", hpp_with_struct, _selftest_json_bytes(d),
                "meta.string_id_to_field")

    d = fresh_data()
    d["meta"]["string_id_to_field"]["NoSuchStringId"] = d["meta"]["fields"][0]
    expect_fail("extra unknown StringId (451)", hpp_with_struct, _selftest_json_bytes(d),
                "has 451 entries, expected 450")

    d = fresh_data()
    mapping = d["meta"]["string_id_to_field"]
    first = next(iter(mapping))
    mapping["NoSuchStringId"] = mapping.pop(first)
    expect_fail("renamed StringId (450)", hpp_with_struct, _selftest_json_bytes(d),
                "StringId enum order")

    d = fresh_data()
    items = list(d["meta"]["string_id_to_field"].items())
    items[0], items[1] = items[1], items[0]
    d["meta"]["string_id_to_field"] = dict(items)
    expect_fail("StringId order swapped", hpp_with_struct, _selftest_json_bytes(d),
                "StringId enum order")

    # 6-7. hpp enum drift
    h = hpp_with_struct.replace("    EnumCount\n};", "    ExtraDanglingId,\n    EnumCount\n};", 1)
    expect_fail("hpp StringId enum 451", h, _selftest_json_bytes(base_data),
                "StringId enum has 451")

    h = hpp_with_struct.replace("    Korean,\n    English,", "    Korean,\n    EnglishX,", 1)
    expect_fail("hpp UiLocale enum rename", h, _selftest_json_bytes(base_data),
                "UiLocale enum member")

    # 8-12. field/table drift
    d = fresh_data()
    sids = list(d["meta"]["string_id_to_field"].keys())
    d["meta"]["string_id_to_field"][sids[1]] = d["meta"]["string_id_to_field"][sids[0]]
    expect_fail("duplicate field target", hpp_with_struct, _selftest_json_bytes(d),
                "same field")

    d = fresh_data()
    d["locales"]["vi"]["table"]["no_such_field"] = "x"
    expect_fail("unknown locale field", hpp_with_struct, _selftest_json_bytes(d),
                "not a meta.fields member")

    d = fresh_data()
    del d["locales"]["ko"]["table"]["menu_status_active"]
    expect_fail("Korean table incomplete", hpp_with_struct, _selftest_json_bytes(d),
                "full table")

    d = fresh_data()
    del d["locales"]["en"]["table"]["menu_status_active"]
    expect_fail("English table incomplete", hpp_with_struct, _selftest_json_bytes(d),
                "positional aggregate")

    d = fresh_data()
    vi_fields = set(d["locales"]["vi"]["table"])
    inherited = [f for f in d["meta"]["fields"] if f not in vi_fields]
    del d["meta"]["trailing_defaults"][inherited[0]]
    expect_fail("inherited field w/o default", hpp_with_struct, _selftest_json_bytes(d),
                "no English default")

    d = fresh_data()
    d["meta"]["trailing_defaults"]["menu_ui_theme"] = "Mismatch"
    expect_fail("trailing default != English", hpp_with_struct, _selftest_json_bytes(d),
                "disagrees with locales['en']")

    # 14-15. schema / count drift
    d = fresh_data()
    d["meta"]["schema"] = "wrong/2"
    expect_fail("schema drift", hpp_with_struct, _selftest_json_bytes(d), "meta.schema")

    d = fresh_data()
    d["meta"]["counts"]["fields"] = 449
    expect_fail("count drift", hpp_with_struct, _selftest_json_bytes(d), "meta.counts.fields")

    # 16-18. JSON encoding drift
    raw = _selftest_json_bytes(base_data).decode("utf-8").replace(
        '"generator_version": "1.0.0",',
        '"generator_version": "1.0.0",\n    "generator_version": "1.0.0",', 1)
    expect_fail("duplicate JSON key", hpp_with_struct, raw.encode("utf-8"),
                "duplicate JSON object key")

    expect_fail("CRLF JSON", hpp_with_struct,
                _selftest_json_bytes(base_data).replace(b"\n", b"\r\n"), "CR bytes")

    expect_fail("BOM JSON", hpp_with_struct,
                b"\xef\xbb\xbf" + _selftest_json_bytes(base_data), "UTF-8 BOM")

    # 19-23. locale/table/value/version drift
    d = fresh_data()
    d["locales"]["vi"]["positional"] = True
    expect_fail("positional on non-en", hpp_with_struct, _selftest_json_bytes(d),
                "locales['vi'] keys")

    d = fresh_data()
    d["locales"]["vi"]["symbol"] = d["locales"]["ko"]["symbol"]
    expect_fail("duplicate table symbol", hpp_with_struct, _selftest_json_bytes(d),
                "duplicate table symbol")

    d = fresh_data()
    d["locales"]["vi"]["table"]["menu_status_active"] = 123
    expect_fail("non-string table value", hpp_with_struct, _selftest_json_bytes(d),
                "must be a string")

    d = fresh_data()
    d["extra"] = {}
    expect_fail("unknown top-level key", hpp_with_struct, _selftest_json_bytes(d),
                "top-level JSON keys")

    d = fresh_data()
    d["meta"]["generator_version"] = "0.9.0"
    expect_fail("generator version drift", hpp_with_struct, _selftest_json_bytes(d),
                "generator_version")

    # 24-26. struct-in-hpp contract (E-3.3 split state; also active when moved)
    expect_ok("struct in hpp baseline (split layout)", hpp_with_struct,
              _selftest_json_bytes(base_data))

    h = hpp_with_struct.replace(
        '    const wchar_t* menu_ui_theme = L"UI Theme";\n'
        '    const wchar_t* theme_fluent = L"Fluent Craft";',
        '    const wchar_t* theme_fluent = L"Fluent Craft";\n'
        '    const wchar_t* menu_ui_theme = L"UI Theme";', 1)
    expect_fail("hpp struct field-order drift", h, _selftest_json_bytes(base_data),
                "field order disagrees")

    h = hpp_with_struct.replace('const wchar_t* menu_ui_theme = L"UI Theme";',
                                'const wchar_t* menu_ui_theme = L"UI Theme!";', 1)
    expect_fail("hpp struct default drift", h, _selftest_json_bytes(base_data),
                "trailing defaults disagree")

    # 27. --check detects a stale output file
    with tempfile.TemporaryDirectory(prefix="e3_gen_selftest_") as tmp:
        os.makedirs(os.path.join(tmp, "src"), exist_ok=True)
        with open(os.path.join(tmp, "src", "i18n.hpp"), "wb") as handle:
            handle.write(hpp_with_struct.encode("utf-8"))
        json_file = os.path.join(tmp, "case.json")
        with open(json_file, "wb") as handle:
            handle.write(_selftest_json_bytes(base_data))
        out_file = os.path.join(tmp, "out.cpp")
        base_proc = subprocess.run(
            [sys.executable, script, "--repo-root", tmp, "--json", json_file,
             "--out", out_file], capture_output=True, text=True)
        stale_file = os.path.join(tmp, "stale.cpp")
        copied = False
        if base_proc.returncode == 0 and os.path.exists(out_file):
            with open(out_file, "rb") as handle:
                payload = handle.read()
            with open(stale_file, "wb") as handle:
                handle.write(payload + b"\n")
            copied = True
        stale_proc = subprocess.run(
            [sys.executable, script, "--repo-root", tmp, "--json", json_file,
             "--out", stale_file, "--check"], capture_output=True, text=True)
        check("--check stale file",
              copied and stale_proc.returncode == 1 and "STALE" in stale_proc.stdout,
              "rc=%d %s" % (stale_proc.returncode, stale_proc.stdout + stale_proc.stderr))

    passed = sum(1 for result in results if result)
    print("SUMMARY: %d/%d PASS" % (passed, len(results)))
    return 0 if passed == len(results) else 1


# ---------------------------------------------------------------------------
# Entry point
# ---------------------------------------------------------------------------
def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Generate src/i18n_tables.cpp from i18n/strings.json."
    )
    parser.add_argument("--json", default=DEFAULT_JSON,
                        help="source of truth JSON (default: %s)" % DEFAULT_JSON)
    parser.add_argument("--out", default=DEFAULT_OUT,
                        help="output file (default: %s)" % DEFAULT_OUT)
    parser.add_argument("--repo-root", default=None,
                        help="repository root (default: the parent of tools/)")
    parser.add_argument("--check", action="store_true",
                        help="exit 1 if the file on disk differs from the rendered output")
    parser.add_argument("--self-test", action="store_true",
                        help="run the 27 drift/schema/enum cases against temp copies")
    args = parser.parse_args(argv)

    repo_root = args.repo_root
    if repo_root is None:
        repo_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    if args.self_test:
        try:
            return run_self_test(repo_root)
        except GenerationError as exc:
            print("generate_i18n_tables.py: error: %s" % exc, file=sys.stderr)
            return 1
    json_path = args.json if os.path.isabs(args.json) else os.path.join(repo_root, args.json)
    out_path = args.out if os.path.isabs(args.out) else os.path.join(repo_root, args.out)
    hpp_path = os.path.join(repo_root, I18N_HPP)

    try:
        hpp_text = decode_hpp(read_bytes(hpp_path, I18N_HPP))
        json_raw = read_bytes(json_path, args.json)
        json_sha256 = hashlib.sha256(json_raw).hexdigest()
        data = parse_json_bytes(json_raw, args.json)
        summary = validate_document(data, hpp_text)
        rendered = render(data, json_sha256)
        rendered_bytes = rendered.encode("utf-8")

        if args.check:
            try:
                current = read_bytes(out_path, args.out)
            except GenerationError:
                print("%s is missing (regenerate with tools/generate_i18n_tables.py)" % out_path)
                return 1
            if current != rendered_bytes:
                print("%s is STALE (regenerate with tools/generate_i18n_tables.py)" % out_path)
                return 1
            print("%s matches the generator output (sha256 %s, %d bytes)"
                  % (out_path, hashlib.sha256(rendered_bytes).hexdigest(), len(rendered_bytes)))
            return 0

        tmp_path = out_path + ".tmp"
        try:
            with open(tmp_path, "wb") as handle:
                handle.write(rendered_bytes)
            os.replace(tmp_path, out_path)
        except OSError as exc:
            fail("cannot write %s: %s" % (out_path, exc))
        rendered_sha = hashlib.sha256(rendered_bytes).hexdigest()
        print("wrote %s (%d bytes, sha256 %s)" % (out_path, len(rendered_bytes), rendered_sha))
        print("locales: %d, fields: %d, switch-cases: %d, trailing-defaults: %d, json-sha256: %s"
              % (summary["locales"], summary["fields"], summary["switch_cases"],
                 summary["trailing_defaults"], json_sha256))
        return 0
    except GenerationError as exc:
        print("generate_i18n_tables.py: error: %s" % exc, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
