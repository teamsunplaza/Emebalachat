#!/usr/bin/env python3
"""261231_P2 FIX-077: Listener engine-bundle staging completeness gate.

`installer\\bundled\\engine\\` (git-ignored, release-machine only) carries the
Listener-owned shared engine slot this installer ships for FIRST-INSTALL
coverage only (installer/README.md item 2b): the ggml-asr worker + its
per-family manifest and the three CUDA v13.3 runtime redists Inno stages with
`skipifsourcedoesntexist`. Because the setup script compiles happily with the
folder missing or empty, a release once shipped with an EMPTY staging dir and
nobody noticed. This gate re-derives the expected payload from the filesystem
before every installer build.

  CHECK 1  staging directory exists and is not empty
  CHECK 2  Emebala.Engine.ggml-asr.exe            size > 0
  CHECK 3  worker.ggml-asr.manifest               size > 0
  CHECK 4  cublas64_13.dll / cublasLt64_13.dll / cudart64_13.dll  size > 0
  CHECK 5  optional .staging_hashes.json: every listed file exists, lives
           directly inside the staging dir, and matches its recorded SHA-256

Exit code 0 = PASS, non-zero = FAIL (usable as a pre-build gate).

Staging an explicit hash record (optional but recommended for a release):

  python -c "import hashlib,json,pathlib;d=pathlib.Path('installer/bundled/engine');print(json.dumps({p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in d.iterdir() if p.is_file()},indent=2))" > installer/bundled/engine/.staging_hashes.json

Accepted manifest shapes: a flat {name: sha256} object, the same under a
"files" key, or a list of {"name"/"file"/"path", "sha256"/"hash"} records.
Keys starting with "_" or "$" are comments and ignored.

Usage:
  python tools/check_listener_bundle.py [--self-test]
"""
from __future__ import annotations

import hashlib
import json
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
STAGING = ROOT / "installer" / "bundled" / "engine"
MANIFEST = STAGING / ".staging_hashes.json"

# installer/README.md item 2b: the Listener's asr worker pair + the CUDA v13.3
# runtime redists setup.iss stages into the per-user common engine store.
EXPECTED_FILES = (
    "Emebala.Engine.ggml-asr.exe",
    "worker.ggml-asr.manifest",
    "cublas64_13.dll",
    "cublasLt64_13.dll",
    "cudart64_13.dll",
)

failures: list[str] = []


def check(cond: bool, label: str) -> None:
    print(f"  [{'ok' if cond else 'VIOLATION'}] {label}")
    if not cond:
        failures.append(label)


def normalize_hash(value: object) -> str:
    """Lowercase hex SHA-256 or '' when the value is not a 64-hex digest."""
    if not isinstance(value, str):
        return ""
    text = value.strip().lower()
    if len(text) != 64 or any(c not in "0123456789abcdef" for c in text):
        return ""
    return text


def parse_manifest(doc: object) -> list[tuple[str, str]]:
    """Flattens every accepted manifest shape into [(name, sha256)]."""
    entries: list[tuple[str, str]] = []

    def add(name: object, digest: object) -> None:
        if isinstance(name, str) and name:
            entries.append((name, normalize_hash(digest)))

    if isinstance(doc, dict):
        table = doc.get("files") if isinstance(doc.get("files"), dict) else doc
        if isinstance(table, dict):
            for name, digest in table.items():
                if name.startswith("_") or name.startswith("$"):
                    continue
                add(name, digest)
    elif isinstance(doc, list):
        for row in doc:
            if not isinstance(row, dict):
                continue
            name = row.get("name", row.get("file", row.get("path")))
            digest = row.get("sha256", row.get("hash"))
            add(name, digest)
    return entries


def self_test() -> bool:
    ok = True
    good = "a" * 64

    def expect(cond: bool, label: str) -> None:
        nonlocal ok
        if not cond:
            ok = False
            print(f"staging-manifest self-test: FAIL ({label})")

    expect(normalize_hash(good) == good, "good digest rejected")
    expect(normalize_hash(good.upper()) == good, "uppercase not normalized")
    expect(normalize_hash(good[:63]) == "", "short digest accepted")
    expect(normalize_hash("g" * 64) == "", "non-hex digest accepted")
    expect(normalize_hash(7) == "", "non-string digest accepted")

    flat = parse_manifest({"a.dll": good, "_note": good})
    expect(flat == [("a.dll", good)], "flat object shape")
    nested = parse_manifest({"files": {"a.dll": good}})
    expect(nested == [("a.dll", good)], "nested files shape")
    listed = parse_manifest([{"name": "a.dll", "sha256": good}, {"file": "b.dll", "hash": good}])
    expect(listed == [("a.dll", good), ("b.dll", good)], "list shape")
    expect(parse_manifest("nonsense") == [], "non-container accepted")
    print(f"staging-manifest self-test: {'PASS' if ok else 'FAIL'}")
    return ok


def sha256_of(path: pathlib.Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def main() -> int:
    if "--self-test" in sys.argv[1:]:
        return 0 if self_test() else 1

    print("Listener engine-bundle staging gate (FIX-077)")
    print(f"  staging dir: {STAGING}")

    # CHECK 1: the known incident was a release with this folder empty.
    staging_exists = STAGING.is_dir()
    check(staging_exists, "staging directory exists")
    staged: list[pathlib.Path] = []
    if staging_exists:
        staged = [p for p in STAGING.iterdir() if p.is_file()]
        check(bool(staged), "staging directory is not empty "
                            "(empty staging is the release incident this gate prevents)")
    if not staging_exists:
        for name in EXPECTED_FILES:
            failures.append(f"missing {name} (staging dir absent)")
        for label in failures:
            if label.startswith("missing "):
                print(f"  [VIOLATION] {label}")
        print(f"LISTENER BUNDLE GATE: FAIL ({len(failures)} violation(s))")
        return 1

    # CHECK 2-4: every expected payload file present and non-empty.
    for name in EXPECTED_FILES:
        path = STAGING / name
        present = path.is_file()
        sized = present and path.stat().st_size > 0
        check(present, f"{name} exists")
        check(sized, f"{name} has size > 0")

    # CHECK 5: the optional hash sidecar pins the staged bytes.
    if MANIFEST.is_file():
        try:
            doc = json.loads(MANIFEST.read_text(encoding="utf-8"))
        except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
            check(False, f".staging_hashes.json is readable JSON ({type(exc).__name__})")
        else:
            entries = parse_manifest(doc)
            check(bool(entries), ".staging_hashes.json records at least one hash")
            for name, want in entries:
                if not want:
                    check(False, f"{name}: recorded value is a 64-hex SHA-256")
                    continue
                if pathlib.PurePath(name).name != name:
                    check(False, f"{name}: manifest paths stay inside the staging dir")
                    continue
                path = STAGING / name
                if not path.is_file():
                    check(False, f"{name}: listed file exists")
                    continue
                check(sha256_of(path) == want, f"{name}: SHA-256 matches the recorded hash")
    else:
        print("  [note] no .staging_hashes.json (size checks only); "
              "record hashes before a release for byte-pinned staging")

    print(f"staged bytes: {sum(p.stat().st_size for p in staged):,}")
    if failures:
        print(f"LISTENER BUNDLE GATE: FAIL ({len(failures)} violation(s))")
        return 1
    print("LISTENER BUNDLE GATE: PASS (asr worker pair + CUDA 13.3 runtime staged)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
