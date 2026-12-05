#!/usr/bin/env python3
"""261203_0001 MT3 installer state-matrix gate (M1-04 / M1-06 / M1-08 / M1-11).

Static verifier for the MT3 consent/migration state machine in
installer/setup.iss. The Pascal runtime is the physical-install domain, so
this gate re-derives the state matrix from the script source on every run,
the same idiom as check_uninstall_contract.py. Covers the verified
code-reviewer findings (docs/261203_0001_session_bugfix-v01012/
code-reviewer-mt3-verify.md):

  CHECK 1  M1-04 rerun repair: the migration latch has TWO legs - this run's
           completed download/verify/place (ModelUpgradeMigrated) OR the
           verified store truth (CanonicalModelStoreVerified: the canonical
           MT3 bytes publisher-hash verified in the store, whoever placed
           them). A rerun whose previous run's registry write failed must
           converge the legacy bundled row to canonical MT3. The decline
           path is excluded by the (not ModelUpgradeKeptLegacy()) guard, so
           a kept upgrade can never migrate.
  CHECK 2  M1-08 decline valid/invalid: the upgrade predicate probes ONLY
           the original-user store (ModelUpgradeOriginalUserStoreDir - no
           ResolveCommonStoreDir, no elevated/admin-profile fallback) and
           hash-verifies the legacy Hy-MT2 file against LEGACY_MODEL_SHA256
           (publisher pin). An unresolvable/refused chain reads UNKNOWN
           (ModelUpgradeProbeUnknown) and CreateConfigFile DEFERS the
           engine_type decision instead of demoting to google.
  CHECK 3  M1-06 user-id collision: a user-origin row carrying the canonical
           id is preserved verbatim (never overridden), the canonical item
           is NOT appended on top of it (never two rows with the same id),
           and a second row carrying an owned bundled id is DROPPED by the
           merge (first occurrence wins, matching the engine-side
           first-match resolution). The installer claims no canonical
           activation from a user-origin row.
  CHECK 4  M1-11 repair/URL consent: /MT3REPLACE=1 stays the only silent
           replace opt-in, the silent default stays KEEP, the keep gate runs
           before any transfer, the migration latch sits after the atomic
           place step, and the installer never writes a repair URL (or any
           unknown key) into config.json - the generated Lines[] are exactly
           the known nine keys.
  CHECK 5  Never two bundled translate rows: the legacy row migrates IN
           PLACE (never alongside), duplicate owned ids are dropped, kept
           runs never append/seed an MT3 slot, and the fresh-create path is
           gated the same way.
  CHECK 6  External stdcall marshalling: no external declaration uses Int64
           parameters or returns. Inno Pascal Script mis-marshals Int64
           (parameter access violation, return garbage); file HANDLE slots
           use Integer and keep the -1 INVALID_HANDLE_VALUE sentinel.

Exit code 0 = PASS, non-zero = violation (usable as a pre-build gate).

Usage:
  python tools/check_installer_mt3_state.py
"""
from __future__ import annotations

import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
ISS = ROOT / "installer" / "setup.iss"

failures: list[str] = []


def check(cond: bool, label: str) -> None:
    print(f"  [{'ok' if cond else 'VIOLATION'}] {label}")
    if not cond:
        failures.append(label)


def slice_between(src: str, start: str, end: str) -> str:
    """Extract the function/procedure body between two marker lines."""
    a = src.find(start)
    b = src.find(end, a + len(start)) if a != -1 else -1
    if a == -1 or b == -1:
        return ""
    return src[a:b]


def scan_external_declarations(src: str) -> list[str]:
    uncommented = re.sub(r"(?is)//[^\n]*|\(\*.*?\*\)|\{[^\n]*\}", "", src)
    external_re = re.compile(r"\bexternal\s+'[^']+';", re.I)
    routine_re = re.compile(r"^\s*(?:function|procedure)\s+\w+", re.I | re.M)
    routines = list(routine_re.finditer(uncommented))
    declarations = []
    for external in external_re.finditer(uncommented):
        prior = [r for r in routines if r.start() < external.start()]
        if not prior:
            raise ValueError(f"external without routine at offset {external.start()}")
        declarations.append(uncommented[prior[-1].start():external.end()])
    return declarations


def self_test_external_scan() -> int:
    bad = ("function CloseHandle(hObject: Int64): Boolean;\n"
           "  external 'CloseHandle@kernel32.dll stdcall';\n")
    good = bad.replace("Int64", "Integer")
    decoy = "// function Bad(h: Int64): Int64; external 'decoy';\n"
    if len(scan_external_declarations(bad)) != 1 or not scan_external_declarations(good)[0].endswith("';"):
        print("external scan self-test: FAIL (scanner shape)")
        return 1
    if not re.search(r"(?i)(?<![A-Za-z0-9_])Int64(?![A-Za-z0-9_])",
                     scan_external_declarations(bad)[0]):
        print("external scan self-test: FAIL (bad signature not detected)")
        return 1
    if any("Int64" in d for d in scan_external_declarations(decoy + good)):
        print("external scan self-test: FAIL (comment false positive)")
        return 1
    print("external scan self-test: PASS (bad rejected, good accepted, comment ignored)")
    return 0


def main() -> int:
    src = ISS.read_text(encoding="utf-8-sig")
    print(f"gate: installer MT3 state matrix ({ISS.relative_to(ROOT)})")
    if self_test_external_scan() != 0:
        return 1

    # ---- CHECK 1: M1-04 rerun repair (verified store truth) ----------------
    print("CHECK 1: M1-04 rerun repair converges on verified store truth")
    check("function CanonicalModelStoreVerified(): Boolean;" in src,
          "CanonicalModelStoreVerified exists (the store-truth latch leg)")
    fn = slice_between(src, "function CanonicalModelStoreVerified(): Boolean;",
                       "function ModelUpgradeOfferPending(): Boolean;")
    check("EXPECTED_MODEL_SHA256" in fn and "MODEL_FILENAME" in fn,
          "the store truth hashes the canonical file against the MT3 publisher pin")
    check("ModelUpgradeStoreVerifiedSettled" in fn,
          "the store truth is memoized once per run (the ~2 GB hash is paid at most once)")
    wrf = slice_between(src, "procedure WriteRegistryFile();", "procedure CreateConfigFile();")
    check("(Origin = 'bundled') and ModelUpgradeMigrated" in wrf,
          "leg (a): this run's completed download/verify/place still migrates in place")
    check("(Origin = 'bundled') and (not ModelUpgradeKeptLegacy())" in wrf and
          "CanonicalModelStoreVerified()" in wrf,
          "leg (b): verified MT3 bytes already in the store migrate the legacy row on rerun")
    m = re.search(r"else if \(Origin = 'bundled'\) and \(not ModelUpgradeKeptLegacy\(\)\) and\s*\n\s*CanonicalModelStoreVerified\(\) then", wrf)
    check(m is not None,
          "leg (b) is a single else-if on the kept guard AND the verified store truth")
    check("M1-04" in wrf,
          "the rerun-convergence branch is tagged M1-04")
    check("preserved byte-verbatim (upgrade declined / failed / skipped" in wrf,
          "every non-latch outcome still preserves the legacy row byte-verbatim")

    # ---- CHECK 2: M1-08 decline valid/invalid (original-user verified probe)
    print("CHECK 2: M1-08 decline keys on the original-user verified store only")
    check("function ModelUpgradeOriginalUserStoreDir(): String;" in src,
          "the original-user-only resolver exists")
    resolver = slice_between(src, "function ModelUpgradeOriginalUserStoreDir(): String;",
                             "function VerifyModelFileHash(")
    check("ResolveUserLocalAppData()" in resolver and "SubtreeReparsePoint" in resolver,
          "the resolver borrows the original-user exchange and refuses a reparse chain")
    check("ExpandConstant('{localappdata}')" not in resolver and "ResolveCommonStoreDir" not in resolver,
          "the resolver NEVER falls back to the elevated/admin profile")
    pred = slice_between(src, "function ModelUpgradeOfferPending(): Boolean;",
                         "function ModelUpgradeStoreProbeUnknown(): Boolean;")
    check("ModelUpgradeOriginalUserStoreDir()" in pred,
          "the predicate probes the original-user store dir")
    check("ResolveCommonStoreDir" not in pred,
          "the predicate no longer calls ResolveCommonStoreDir (no wrong-profile probe)")
    check("VerifyModelFileHash(LegacyPath, LEGACY_MODEL_SHA256)" in pred,
          "the legacy leg hash-verifies against the MT2 publisher pin")
    check("ModelUpgradeProbeUnknown := True;" in pred,
          "an unresolvable/refused chain reads UNKNOWN (memoized)")
    check("LEGACY_MODEL_SHA256 = '5c3fe0b1408a5ceb0143184ef247b11b579c525f4b02b060e6c851bb76fef1a4'" in src,
          "the legacy publisher pin constant is the exact MT2 digest")
    cfg = slice_between(src, "procedure CreateConfigFile();", "procedure CurStepChanged(")
    check("if ModelSkipped and (not ModelUpgradeKeptLegacy()) then" in cfg,
          "the kept-upgrade demotion guard is intact")
    check("ModelUpgradeStoreProbeUnknown()" in cfg and "EngineType := 'google';" in cfg,
          "config defers the google demotion when the store probe is UNKNOWN")
    m2 = re.search(r"if ModelUpgradeStoreProbeUnknown\(\) then\s*\n\s*Log\('261203_0001 M1-08: the store probe is UNKNOWN; deferring the engine_type decision \(kept auto, no google demotion\).'\)\s*\n\s*else\s*\n\s*EngineType := 'google';", cfg)
    check(m2 is not None,
          "the UNKNOWN branch keeps 'auto' and only the known branch demotes to google")

    # ---- CHECK 3: M1-06 user-id collision ---------------------------------
    print("CHECK 3: M1-06 user-origin canonical id is preserved, never duplicated")
    check("user registration preserved (bundle slot not overwritten)." in wrf,
          "a user-origin canonical-id row passes through verbatim (never overridden)")
    m3 = re.search(r"// origin:\"user\".*?Log\('M7 A-2: bundled id carried a non-bundled origin; user registration preserved \(bundle slot not overwritten\)\.'\);.*?HaveBundled := True;", wrf, re.S)
    check(m3 is not None,
          "the preserved user row occupies the bundled slot (no canonical append on top)")
    check("the extra owned-slot row is dropped (single bundled translate row, M1-06)." in wrf,
          "a second owned-id row is DROPPED, not copied through (first occurrence wins)")
    m4 = re.search(r"if HaveBundled then\s*\n\s*begin\s*\n(\s*//[^\n]*\n)+\s*Log\('M7 A-2/261203_0001: duplicate bundled id in registry\.json; the extra owned-slot row is dropped \(single bundled translate row, M1-06\)\.'\);\s*\n\s*Continue;\s*\n\s*end;", wrf)
    check(m4 is not None,
          "the duplicate branch drops the row (it no longer copies a second owned row)")
    check("M1-06" in wrf,
          "the collision rule is tagged M1-06")

    # ---- CHECK 4: M1-11 repair URL / consent ------------------------------
    print("CHECK 4: M1-11 no silent replace without the explicit opt-in")
    check("if ExpandConstant('{param:MT3REPLACE|0}') = '1' then" in src,
          "/MT3REPLACE=1 remains the explicit silent replace opt-in")
    check("silent install - the replace page was never shown; default = KEEP" in src,
          "the silent default stays KEEP (documented)")
    check("if ModelUpgradeOfferPending() and (not ModelUpgradeAccepted) then" in src,
          "the keep gate exists (decline -> no transfer at all)")
    keep_gate = src.find("if ModelUpgradeOfferPending() and (not ModelUpgradeAccepted) then")
    dl = slice_between(src, "procedure DownloadModel();", "procedure InstallBundledModelLicense();")
    check(dl.find("if ModelUpgradeOfferPending() and (not ModelUpgradeAccepted) then") != -1 and
          dl.find("if ModelUpgradeOfferPending() and (not ModelUpgradeAccepted) then") <
          dl.find("DownloadPage.Add(MODEL_URL, MODEL_FILENAME, EXPECTED_MODEL_SHA256);"),
          "the keep gate runs BEFORE any download-page transfer")
    check(dl.find("ModelUpgradeMigrated := True;") > dl.find("RenameFile(ModelTmpPath, ModelDestPath)"),
          "the migration latch still sits after the atomic place step")
    check("repair" not in cfg.lower(),
          "config.json carries no repair URL/key (the installer never enables silent repair)")
    m5 = re.search(r"SetArrayLength\(Lines, 9\);", cfg)
    check(m5 is not None,
          "the generated config.json is exactly the known nine keys")
    check("ModelUpgradeStoreProbeUnknown()" in cfg,
          "M1-08 deferral is wired into the same consent gate (no silent cloud demotion)")

    # ---- CHECK 5: never two bundled translate rows ------------------------
    print("CHECK 5: never two bundled translate rows")
    check("Merged[MergedCount] := BundledItem; // legacy slot migrates IN PLACE" in wrf,
          "migration replaces the legacy row IN PLACE (never alongside)")
    check(wrf.count("legacy slot migrates IN PLACE") == 2,
          "both latch legs migrate in place (no second row is added)")
    check("if ModelUpgradeKeptLegacy() then" in wrf and
          "upgrade kept the legacy model; the registry carries no bundled row and none is appended." in wrf,
          "a kept run never ADDS an MT3 slot to a registry that has none")
    check("nothing seeded (no MT3 slot without MT3 bytes)" in wrf,
          "the fresh-create path is gated the same way")
    dup_drop = wrf.find("the extra owned-slot row is dropped")
    merge_write = wrf.rfind("WriteTextFileAtomic(RegistryPath, JsonBuildRegistryDoc(Merged))")
    check(dup_drop != -1 and merge_write != -1 and dup_drop < merge_write,
          "duplicate owned ids are dropped BEFORE the merged document is written")

    # ---- CHECK 6: external stdcall declarations use supported types -------
    print("CHECK 6: external stdcall declarations never marshal Int64")
    ext_decls = scan_external_declarations(src)
    check(bool(ext_decls), "external declarations were discovered (no false empty scan)")
    int64_decls = [d for d in ext_decls
                   if re.search(r"(?i)(?<![A-Za-z0-9_])Int64(?![A-Za-z0-9_])", d)]
    check(not int64_decls,
          f"no external declaration uses Int64 (found {len(int64_decls)}; "
          f"external declarations scanned={len(ext_decls)})")

    def normalized_decl(text: str) -> str:
        return re.sub(r"\s+", "", text).lower()

    normalized_exts = {normalized_decl(d) for d in ext_decls}
    handle_decls = {
        "CreateFileW": "functioncreatefilew(lpfilename:string;dwdesiredaccess:cardinal;"
                       "dwsharemode:cardinal;lpsecurityattributes:integer;"
                       "dwcreationdisposition:cardinal;dwflagsandattributes:cardinal;"
                       "htemplatefile:integer):integer;"
                       "external'createfilew@kernel32.dllstdcall';",
        "CloseHandle": "functionclosehandle(hobject:integer):boolean;"
                       "external'closehandle@kernel32.dllstdcall';",
        "FlushFileBuffers": "functionflushfilebuffers(hfile:integer):boolean;"
                            "external'flushfilebuffers@kernel32.dllstdcall';",
        "GetFileInformationByHandle": "functiongetfileinformationbyhandle(hfile:integer;"
                                      "lpfileinformation:ansistring):boolean;"
                                      "external'getfileinformationbyhandle@kernel32.dllstdcall';",
        "WriteFile": "functionwritefile(hfile:integer;lpbuffer:ansistring;"
                     "nnumberofbytestowrite:cardinal;varlpnumberofbyteswritten:cardinal;"
                     "lpoverlapped:integer):boolean;"
                     "external'writefile@kernel32.dllstdcall';",
    }
    for name, expected in handle_decls.items():
        check(expected in normalized_exts,
              f"{name} keeps Integer HANDLE slots and the original non-handle types")
    check(re.search(r"(?m)^\s*RegistryGateHandle:\s*Integer;", src) is not None,
          "RegistryGateHandle stores the Integer handle")
    check(re.search(r"(?m)^\s*H:\s*Integer;", src) is not None and
          not re.search(r"(?m)^\s*H:\s*Int64;", src),
          "registry gate/write locals store Integer handles")
    check("function RegistryFileHandleReparse(H: Integer): Boolean;" in src,
          "RegistryFileHandleReparse accepts the Integer handle")
    check(src.count("if H <> -1 then") >= 3 and src.count("if H = -1 then") >= 1 and
          "RegistryGateHandle <> -1" in src and "RegistryGateHandle := -1;" in src,
          "the -1 INVALID_HANDLE_VALUE fail-closed sentinel is preserved")
    check("FILE_FLAG_DELETE_ON_CLOSE" in src and
          "FILE_FLAG_OPEN_REPARSE_POINT" in src and
          "dwCreationDisposition" in src and "dwDesiredAccess" in src and
          "dwShareMode" in src and "dwFlagsAndAttributes" in src,
          "the gate open flags and Win32 disposition/access/share arguments are unchanged")
    check("const Progress, ProgressMax: Int64): Boolean;" in src,
          "the non-external download callback keeps its Int64 progress values")

    # ---- mechanical sanity of the script itself ---------------------------
    print("mechanical: BOM / encoding / conflict markers")
    raw = ISS.read_bytes()
    check(raw.startswith(b"\xef\xbb\xbf"), "setup.iss keeps its UTF-8 BOM")
    check(b"\r\n" not in raw, "setup.iss stays LF-only (no CRLF introduced)")
    bad_markers = [ln for ln in raw.split(b"\n")
                   if ln.startswith((b"<<<<<<<", b"=======", b">>>>>>>"))]
    check(not bad_markers, "no conflict markers (line-anchored)")

    print()
    if failures:
        print(f"MT3 STATE GATE: FAIL ({len(failures)} violation(s))")
        return 1
    print("MT3 STATE GATE: PASS (all state-matrix rows wired)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
