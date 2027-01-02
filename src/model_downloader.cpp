#include "model_downloader.hpp"

#include "diag_logger.hpp"
#include "engine_host_download_identity.hpp" // M1R2-05: C5/C6 run-scoped temp scheme
#include "model_verify_sample.hpp" // R1-19 content sample (shared with engine_core)
#include "unicode_utils.hpp" // ToUtf16 (string_view -> wstring)
#include "update_checker.hpp"

#include <cstdio>
#include <fstream>
#include <system_error>
#include <thread>
#include <windows.h>

namespace emebalachat {
namespace modeldownloader {

namespace {

// M1R2-05 (261203_0001 fix round 2, qwen security F3): the app id this staging
// writer names itself with. CONTRACT-C13: the SAME canonical id the engine
// hello carries (engine.hpp kChatEngineHostIdentity.client_id), so a cleanup
// pass elsewhere in the family can tell Chat's leaves from a sibling's.
constexpr std::string_view kDownloadAppId = "emebala-chat";

// A pid whose writing process is gone. ERROR_INVALID_PARAMETER is Windows'
// answer for "no such process"; every other failure (access denied on another
// user's pid, for instance) is treated as ALIVE so nothing is ever swept out
// from under a process that might still own the leaf.
bool IsDeadProcess(unsigned long pid) {
    if (pid == 0) return false;
    HANDLE h = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (h != nullptr) {
        ::CloseHandle(h);
        return false;
    }
    return ::GetLastError() == ERROR_INVALID_PARAMETER;
}

// M1R2-05: the sweep that replaces the fixed name's implicit self-cleaning. A
// run-scoped leaf survives a crashed process by design (a fresh run must never
// reuse the dead run's bytes), so the 1.9 GB orphan needs an owner that is
// allowed to remove it. The rule is deliberately narrow, because deleting
// another writer's staging file is exactly the interleaving defect this fix
// closes:
//   * the name must parse through the C6 scheme at all;
//   * its final name must be THIS model's (a sibling artifact is never ours);
//   * its app id must be this app's (another product's leaf is never ours);
//   * the writing pid must be GONE (a live sibling run is never touched);
//   * the leaf must not be a reparse point (nothing is ever unlinked here);
//   * the current run's own leaf is skipped.
// Shape-only diagnostics: counts and Win32 codes, never a path.
std::size_t SweepStaleStagingLeaves(const std::filesystem::path& dir,
                                    std::string_view final_name, unsigned long own_pid,
                                    std::string_view own_run_id) {
    std::error_code ec;
    std::filesystem::directory_iterator it(dir, ec);
    if (ec) return 0;
    std::size_t removed = 0;
    std::size_t skipped = 0;
    for (const auto& entry : it) {
        const std::string name = ToUtf8(entry.path().filename().native());
        std::string parsed_final;
        std::string parsed_app;
        std::string parsed_run;
        unsigned long parsed_pid = 0;
        if (!engine_host_download::ParseRunScopedTempName(name, parsed_final, parsed_app,
                                                         parsed_run, parsed_pid)) {
            continue; // not a scheme leaf (the final model, sidecars, sibling files)
        }
        if (parsed_final != final_name || parsed_app != kDownloadAppId) continue;
        if (parsed_pid == own_pid && parsed_run == own_run_id) continue; // ours, live
        if (!IsDeadProcess(parsed_pid)) {
            ++skipped; // a live run owns it; leave it alone
            continue;
        }
        std::error_code attr_ec;
        const auto status = entry.symlink_status(attr_ec);
        if (attr_ec || std::filesystem::is_symlink(status)) continue;
        // Only a plain file is ever unlinked: a directory that happens to match
        // the scheme shape is not a staging leaf, and remove() on a non-empty
        // one would fail anyway. Belt and braces, one stat call.
        if (!std::filesystem::is_regular_file(status)) continue;
        std::error_code rm_ec;
        if (std::filesystem::remove(entry.path(), rm_ec) && !rm_ec) ++removed;
    }
    if (removed != 0 || skipped != 0) {
        DIAG_F("MODELDL/016: stale staging sweep removed=%zu live_skipped=%zu\n", removed, skipped);
    }
    return removed;
}

} // namespace

engine_host_registry::ModelEntry BuildBundledEntry() {
    engine_host_registry::ModelEntry e;
    e.id = std::string(kBundledRegistryId);
    e.family = "ggml-translate";
    e.files.push_back(std::string(kModelFilename));
    e.capabilities.push_back("translate");
    e.origin = "bundled";
    // 261203_0001: carry the installer's exact C10 identity, reusing the same
    // authoritative byte-size/SHA pins so downloader-seeded stores cannot
    // drift or trigger Registry/101. MT3 phase 2 (U3-downloader): the pins
    // are the canonical MT3 values; prompt/sampling/VRAM/ctx are unchanged.
    e.size_bytes = kModelExpectedBytes;
    e.sha256 = std::string(kModelSha256Pin);
    e.resource.vram_mb = 2400;
    e.resource.ctx = 4096;
    e.resource.max_sessions = 1;
    // REQ-060: the bundled slot is ondemand/evict — the worker is spawned on
    // demand and evicted after the configured idle budget (worker_idle_ms),
    // so a co-resident Listener ASR worker is never pinned out of VRAM.
    e.resource.residency = "ondemand";
    e.resource.eviction = "evict";
    e.resource.priority = 9;
    engine_host_registry::SamplingProfile def;
    def.name = "default";
    def.temperature = 0.0;
    def.top_p = 0.6;
    def.top_k = 20;
    def.rep_pen = 1.0;
    def.prompt_template_ref = "hymt2-official";
    e.profiles.emplace("default", def);
    e.lang_pairs.emplace_back("*");
    return e;
}

// 261203_0001 MT3 phase 2 (U3-downloader): outcome-gated single bundled
// slot. The merge runs ONLY after a completed MT3 download (or the verified
// already-in-store self-heal), i.e. the outcome is known: the slot belongs
// to the canonical MT3 row.
//   * canonical MT3 row already present  -> kept VERBATIM (no-op);
//   * the owned legacy MT2 row           -> replaced, IN PLACE, by the one
//     canonical row — never two active bundled translate rows;
//   * EVERY other row                    -> preserved field-for-field. That
//     includes other products' bundled rows (M1-01: the Listener's ggml-asr
//     entry, any future family's entry) and every origin:"user" row.
//     A user-origin row that RESERVES the canonical id makes the whole merge
//     a no-op refusal (M1-06): appending would create a duplicate id whose
//     first match is the user's file.
//   * the legacy MT2 FILE on disk is never touched here (registry document
//     only), so acceptance keeps the old file resident per the architect
//     pick, and a DECLINED install never reaches this code at all.
bool IsCanonicalBundledEntry(const engine_host_registry::ModelEntry& entry) {
    return entry.origin == "bundled" && entry.id == kBundledRegistryId &&
           entry.files.size() == 1 && entry.files[0] == kModelFilename;
}

bool IsLegacyBundledEntry(const engine_host_registry::ModelEntry& entry) {
    return entry.origin == "bundled" && entry.id == kLegacyBundledRegistryId &&
           entry.files.size() == 1 && entry.files[0] == kLegacyModelFilename;
}

BundledRowRole ClassifyBundledRow(const engine_host_registry::ModelEntry& entry) {
    // M1-01: ownership is keyed on the ID, not on the origin alone. The old
    // origin-only rule adopted every row another product's installer marks
    // "bundled" and then dropped it — the Listener's ggml-asr row vanished on
    // the first Chat model download. The two ids below are the ONLY rows this
    // app has any business rewriting.
    if (entry.id == kBundledRegistryId) {
        return entry.origin == "bundled" ? BundledRowRole::CanonicalOwned
                                         : BundledRowRole::CanonicalReservedByUser;
    }
    if (entry.id == kLegacyBundledRegistryId) {
        return entry.origin == "bundled" ? BundledRowRole::LegacyOwned
                                         : BundledRowRole::LegacyReservedByUser;
    }
    return BundledRowRole::Foreign;
}

bool HasBundledIdConflict(const engine_host_registry::Registry& reg) {
    for (const auto& m : reg.models) {
        if (ClassifyBundledRow(m) == BundledRowRole::CanonicalReservedByUser) {
            return true;
        }
    }
    return false;
}

BundledMergeResult MergeBundledEntry(engine_host_registry::Registry& reg) {
    BundledMergeResult out;

    // M1-06: a non-owned row holding the canonical id is a conflict, not an
    // invitation to append. Preserve the document exactly as it is and let the
    // caller report a no-success outcome — the migration must never claim an
    // activation that did not happen.
    if (HasBundledIdConflict(reg)) {
        out.conflict = true;
        out.preserved = reg.models.size();
        DIAG_F("MODELDL/010: registry carries a non-bundled row reserving the bundled id "
               "(rows=%zu); merge refused, document left untouched\n",
               reg.models.size());
        return out;
    }

    // Pass 1: prefer the EXACT canonical row wherever it sits. Keeping it in
    // its own position (rather than the position of a legacy row) means the
    // merge never rewrites a canonical row's fields, so any value this builder
    // does not own survives the merge untouched.
    std::size_t keep_at = reg.models.size(); // none
    for (std::size_t i = 0; i < reg.models.size(); ++i) {
        if (IsCanonicalBundledEntry(reg.models[i])) {
            keep_at = i;
            break;
        }
    }

    // Pass 2: with no exact canonical row, the FIRST owned row (an owned
    // legacy row, or a canonical-id row in a non-canonical shape) is the slot
    // being migrated, and the canonical row takes its position so the document
    // keeps the row order every other reader already saw.
    std::size_t migrate_at = reg.models.size();
    if (keep_at == reg.models.size()) {
        for (std::size_t i = 0; i < reg.models.size(); ++i) {
            const BundledRowRole role = ClassifyBundledRow(reg.models[i]);
            if (role == BundledRowRole::LegacyOwned || role == BundledRowRole::CanonicalOwned) {
                migrate_at = i;
                break;
            }
        }
    }

    std::vector<engine_host_registry::ModelEntry> kept;
    kept.reserve(reg.models.size() + 1);
    bool emitted = false;
    for (std::size_t i = 0; i < reg.models.size(); ++i) {
        auto& m = reg.models[i];
        const BundledRowRole role = ClassifyBundledRow(m);
        const bool owned = role == BundledRowRole::CanonicalOwned ||
                           role == BundledRowRole::LegacyOwned;
        if (owned) {
            if (i == keep_at) {
                kept.push_back(std::move(m)); // exact canonical row, kept verbatim
                out.canonical_kept_verbatim = true;
                emitted = true;
            } else if (i == migrate_at) {
                kept.push_back(BuildBundledEntry()); // slot migrated IN PLACE
                if (role == BundledRowRole::LegacyOwned) {
                    out.legacy_migrated = true;
                } else {
                    // Owned id but a non-canonical shape (stale file list, a
                    // poisoned file name): heal it rather than preserve a row
                    // that would shadow the bundle under the bundled identity.
                    out.canonical_healed = true;
                }
                emitted = true;
            }
            // Duplicate owned rows collapse into the single owned slot.
            continue;
        }
        // M1-01 + M1-06: another product's bundled row, a user model, or a
        // user row reserving the legacy id. Untouched.
        kept.push_back(std::move(m));
        ++out.preserved;
    }
    if (!emitted) {
        kept.push_back(BuildBundledEntry());
        out.canonical_appended = true;
    }
    reg.models = std::move(kept);
    return out;
}

// ---- 261203_0001 MT3 phase 2 (U3-downloader): the bundled license. ----
// The EXACT upstream Tencent Hy-MT3 Apache-2.0 license text, embedded so the
// app download path ships it beside the model with no installer/asset
// packaging dependency (the installer's own copy of the same text is the
// installer unit's handoff). The bytes below are the verified upstream copy
// (LF line endings, trailing newline); tests pin its SHA-256
// (974b6242...b874cc) and byte-compare it against the reference file.
std::string_view BundledLicenseText() {
    return R"LICEM(Tencent is pleased to support the community by making Tencent Hy-MT3 available.

Copyright (C) 2026 Tencent. All rights reserved.

Tencent Hy-MT3 is licensed under Apache-2.0. Tencent Hy-MT3 does not impose any additional restrictions beyond those specified in the license.

For the avoidance of doubt, Tencent Hy-MT3 refers solely to the code, parameters and weights made publicly available by Tencent in accordance with Apache-2.0.

Terms of the Apache-2.0 License:
--------------------------------------------------------------------
Apache License
Version 2.0, January 2004
http://www.apache.org/licenses/

TERMS AND CONDITIONS FOR USE, REPRODUCTION, AND DISTRIBUTION

1. Definitions.

"License" shall mean the terms and conditions for use, reproduction, and distribution as defined by Sections 1 through 9 of this document.

"Licensor" shall mean the copyright owner or entity authorized by the copyright owner that is granting the License.

"Legal Entity" shall mean the union of the acting entity and all other entities that control, are controlled by, or are under common control with that entity. For the purposes of this definition, "control" means (i) the power, direct or indirect, to cause the direction or management of such entity, whether by contract or otherwise, or (ii) ownership of fifty percent (50%) or more of the outstanding shares, or (iii) beneficial ownership of such entity.

"You" (or "Your") shall mean an individual or Legal Entity exercising permissions granted by this License.

"Source" form shall mean the preferred form for making modifications, including but not limited to software source code, documentation source, and configuration files.

"Object" form shall mean any form resulting from mechanical transformation or translation of a Source form, including but not limited to compiled object code, generated documentation, and conversions to other media types.

"Work" shall mean the work of authorship, whether in Source or Object form, made available under the License, as indicated by a copyright notice that is included in or attached to the work (an example is provided in the Appendix below).

"Derivative Works" shall mean any work, whether in Source or Object form, that is based on (or derived from) the Work and for which the editorial revisions, annotations, elaborations, or other modifications represent, as a whole, an original work of authorship. For the purposes of this License, Derivative Works shall not include works that remain separable from, or merely link (or bind by name) to the interfaces of, the Work and Derivative Works thereof.

"Contribution" shall mean any work of authorship, including the original version of the Work and any modifications or additions to that Work or Derivative Works thereof, that is intentionally submitted to Licensor for inclusion in the Work by the copyright owner or by an individual or Legal Entity authorized to submit on behalf of the copyright owner. For the purposes of this definition, "submitted" means any form of electronic, verbal, or written communication sent to the Licensor or its representatives, including but not limited to communication on electronic mailing lists, source code control systems, and issue tracking systems that are managed by, or on behalf of, the Licensor for the purpose of discussing and improving the Work, but excluding communication that is conspicuously marked or otherwise designated in writing by the copyright owner as "Not a Contribution."

"Contributor" shall mean Licensor and any individual or Legal Entity on behalf of whom a Contribution has been received by Licensor and subsequently incorporated within the Work.

2. Grant of Copyright License. Subject to the terms and conditions of this License, each Contributor hereby grants to You a perpetual, worldwide, non-exclusive, no-charge, royalty-free, irrevocable copyright license to reproduce, prepare Derivative Works of, publicly display, publicly perform, sublicense, and distribute the Work and such Derivative Works in Source or Object form.

3. Grant of Patent License. Subject to the terms and conditions of this License, each Contributor hereby grants to You a perpetual, worldwide, non-exclusive, no-charge, royalty-free, irrevocable (except as stated in this section) patent license to make, have made, use, offer to sell, sell, import, and otherwise transfer the Work, where such license applies only to those patent claims licensable by such Contributor that are necessarily infringed by their Contribution(s) alone or by combination of their Contribution(s) with the Work to which such Contribution(s) was submitted. If You institute patent litigation against any entity (including a cross-claim or counterclaim in a lawsuit) alleging that the Work or a Contribution incorporated within the Work constitutes direct or contributory patent infringement, then any patent licenses granted to You under this License for that Work shall terminate as of the date such litigation is filed.

4. Redistribution. You may reproduce and distribute copies of the Work or Derivative Works thereof in any medium, with or without modifications, and in Source or Object form, provided that You meet the following conditions:

You must give any other recipients of the Work or Derivative Works a copy of this License; and
You must cause any modified files to carry prominent notices stating that You changed the files; and
You must retain, in the Source form of any Derivative Works that You distribute, all copyright, patent, trademark, and attribution notices from the Source form of the Work, excluding those notices that do not pertain to any part of the Derivative Works; and
If the Work includes a "NOTICE" text file as part of its distribution, then any Derivative Works that You distribute must include a readable copy of the attribution notices contained within such NOTICE file, excluding those notices that do not pertain to any part of the Derivative Works, in at least one of the following places: within a NOTICE text file distributed as part of the Derivative Works; within the Source form or documentation, if provided along with the Derivative Works; or, within a display generated by the Derivative Works, if and wherever such third-party notices normally appear. The contents of the NOTICE file are for informational purposes only and do not modify the License. You may add Your own attribution notices within Derivative Works that You distribute, alongside or as an addendum to the NOTICE text from the Work, provided that such additional attribution notices cannot be construed as modifying the License.
You may add Your own copyright statement to Your modifications and may provide additional or different license terms and conditions for use, reproduction, or distribution of Your modifications, or for any such Derivative Works as a whole, provided Your use, reproduction, and distribution of the Work otherwise complies with the conditions stated in this License.

5. Submission of Contributions. Unless You explicitly state otherwise, any Contribution intentionally submitted for inclusion in the Work by You to the Licensor shall be under the terms and conditions of this License, without any additional terms or conditions. Notwithstanding the above, nothing herein shall supersede or modify the terms of any separate license agreement you may have executed with Licensor regarding such Contributions.

6. Trademarks. This License does not grant permission to use the trade names, trademarks, service marks, or product names of the Licensor, except as required for reasonable and customary use in describing the origin of the Work and reproducing the content of the NOTICE file.

7. Disclaimer of Warranty. Unless required by applicable law or agreed to in writing, Licensor provides the Work (and each Contributor provides its Contributions) on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied, including, without limitation, any warranties or conditions of TITLE, NON-INFRINGEMENT, MERCHANTABILITY, or FITNESS FOR A PARTICULAR PURPOSE. You are solely responsible for determining the appropriateness of using or redistributing the Work and assume any risks associated with Your exercise of permissions under this License.

8. Limitation of Liability. In no event and under no legal theory, whether in tort (including negligence), contract, or otherwise, unless required by applicable law (such as deliberate and grossly negligent acts) or agreed to in writing, shall any Contributor be liable to You for damages, including any direct, indirect, special, incidental, or consequential damages of any character arising as a result of this License or out of the use or inability to use the Work (including but not limited to damages for loss of goodwill, work stoppage, computer failure or malfunction, or any and all other commercial damages or losses), even if such Contributor has been advised of the possibility of such damages.

9. Accepting Warranty or Additional Liability. While redistributing the Work or Derivative Works thereof, You may choose to offer, and charge a fee for, acceptance of support, warranty, indemnity, or other liability obligations and/or rights consistent with this License. However, in accepting such obligations, You may act only on Your own behalf and on Your sole responsibility, not on behalf of any other Contributor, and only if You agree to indemnify, defend, and hold each Contributor harmless for any liability incurred by, or claims asserted against, such Contributor by reason of your accepting any such warranty or additional liability.

END OF TERMS AND CONDITIONS
)LICEM";
}

bool InstallBundledModelLicense(const std::filesystem::path& model_path) {
    const std::filesystem::path license =
        model_path.parent_path() / ToUtf16(kBundledLicenseFilename);
    std::ofstream out(license, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    const std::string_view text = BundledLicenseText();
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return static_cast<bool>(out);
}

// ---- 261128_0001 R1-09 (sampling-ui-ux v0.10.11, fix-list round 1): the
// user-GGUF BALANCED PROFILE seed. ----
//
// The tier-1 activation (engine_host_registry.hpp ResolveProfileSampling)
// reads the SELECTED user-origin model's profiles{} block; an entry with no
// profile falls through to the client-policy stamp. New app-registered user
// models therefore start on the policy default, which this session's tuning
// judged too greedy for arbitrary third-party chat models. The BALANCED seed
// gives a fresh user entry a predictable starting point: temperature 0.3,
// top_p 0.85, top_k 40, rep_pen 1.05 (every value inside
// IsUsableProfileSampling's range, so tier 1 engages immediately).
//
// PRESERVATION contract: EnsureBalancedDefaultProfile ONLY inserts when the
// entry carries NO profile at all — an existing "default" (or any other key)
// is left byte-identical, and every profile's raw_json passthrough (unknown
// fields) is untouched because the writer re-serializes what the parser kept.
//
// Registration-authority wiring (261128_0001 fix-r1-remaining): the three
// origin:"user" registration units — src/main.cpp RegisterUserGgufModel
// (file-picker path) and src/ui/gguf_model_manager_window.cpp (its orphan-file
// and post-download add paths) — all construct their entries through
// BuildUserGgufModelEntry now (declared in model_downloader.hpp), so every
// app-added user GGUF carries the balanced seed. The declarations live in the
// hpp because production TUs outside this file are consumers.
void EnsureBalancedDefaultProfile(engine_host_registry::ModelEntry& entry) {
    if (!entry.profiles.empty()) return; // existing profiles win — never reseed
    engine_host_registry::SamplingProfile balanced;
    balanced.name = "default";
    balanced.temperature = 0.3;
    balanced.top_p = 0.85;
    balanced.top_k = 40;
    balanced.rep_pen = 1.05;
    entry.profiles.emplace("default", std::move(balanced));
}

engine_host_registry::ModelEntry BuildUserGgufModelEntry(const std::string& model_id,
                                                         const std::string& dest_bare) {
    engine_host_registry::ModelEntry e;
    e.id = model_id;
    e.family = "ggml-translate";
    e.files = { dest_bare };
    e.origin = "user";
    EnsureBalancedDefaultProfile(e); // R1-09 balanced seed on new entries
    return e;
}

bool WriteSha256OkMarker(const std::filesystem::path& model_path) {
    // PRECONDITION (261203_0001 bugfix round 1, M1-05): the caller has already
    // verified that `model_path` holds the pinned bytes. This function only
    // records the stamp + content sample; it cannot tell whether the bytes are
    // the publisher's, and a marker written over unverified bytes is what made
    // the engine's fail-closed hash gate trust corrupted files.
    std::error_code ec;
    const auto mtime = std::filesystem::last_write_time(model_path, ec);
    if (ec) return false;
    const auto size = std::filesystem::file_size(model_path, ec);
    if (ec) return false;
    // R1-19 (U-H4b): 4 lines, same scheme as engine_core's WriteVerifyMarker -
    // hex, raw file_clock epoch ticks, size, then the content sample (SHA-256
    // over the three fixed 1 MiB windows). Writing only the legacy 3 lines made
    // every completed download a guaranteed cache MISS on the first engine
    // load, i.e. one full ~1.9 GB re-hash (~2 s) for no reason. The stamp is
    // captured BEFORE the sample, exactly like VerifyModelSha256's pre-hash
    // stat: a concurrent writer bumps mtime afterwards and the next check is a
    // miss instead of pairing fresh metadata with older bytes.
    std::string sample_hex;
    if (!modelverify::ComputeSampleSha256(model_path, static_cast<std::uint64_t>(size),
                                          sample_hex)) {
        // Nothing content-bound to write. Leave the marker unwritten (the
        // engine re-hashes once and writes the 4-line form itself) rather than
        // emit a 3-line marker that is guaranteed to miss.
        return false;
    }
    const std::filesystem::path marker =
        model_path.parent_path() / (model_path.filename().native() + L".sha256ok");
    std::ofstream out(marker, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    // 261203_0001 MT3 phase 2: the pin is the canonical MT3 publisher hash,
    // which is exactly what the engine's fixed known-model table (row 0)
    // requires on marker line 1 for the canonical filename.
    out << kModelSha256Pin << '\n'
        << static_cast<long long>(mtime.time_since_epoch().count()) << '\n'
        << static_cast<unsigned long long>(size) << '\n'
        << sample_hex << '\n';
    return static_cast<bool>(out);
}

ExistingModelVerdict VerifyExistingModelFile(const std::filesystem::path& model_path,
                                             std::string_view expected_sha256,
                                             std::uint64_t expected_size) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(model_path, ec) || ec) {
        return ExistingModelVerdict::Absent;
    }
    // Size first: it is free and a truncated/garbage file almost always fails
    // here, so the common corrupt case never pays for the full hash.
    const auto size = std::filesystem::file_size(model_path, ec);
    if (ec || size != expected_size) return ExistingModelVerdict::Mismatch;
    // Then the real bytes. NOT the `.sha256ok` marker: the marker is a cache
    // of an earlier verification, and the M1-05 defect was precisely a marker
    // stamped over bytes nobody had verified, so it cannot be evidence here.
    std::string hex;
    if (!ComputeFileSha256Hex(model_path.wstring(), hex)) {
        return ExistingModelVerdict::Mismatch; // unreadable = fail closed
    }
    return hex == expected_sha256 ? ExistingModelVerdict::Verified
                                  : ExistingModelVerdict::Mismatch;
}

BundledArtifacts InstallBundledArtifacts(const std::filesystem::path& model_path) {
    BundledArtifacts out;
    // M1-13: both sidecars belong to a VERIFIED canonical model, however the
    // bytes arrived. Marker and license are independent: each failure is
    // reported on its own and neither changes the verification verdict.
    out.marker_written = WriteSha256OkMarker(model_path);
    if (!out.marker_written) {
        DIAG_F("MODELDL/005: .sha256ok marker write failed (non-fatal; engine_core re-hashes once)\n");
    }
    out.license_written = InstallBundledModelLicense(model_path);
    if (!out.license_written) {
        DIAG_F("MODELDL/008: bundled license write failed (non-fatal; model already verified, "
               "license sidecar absent)\n");
    }
    return out;
}

std::uint64_t FreeBytesOnVolume(const std::filesystem::path& dir) {
    std::wstring root;
    if (dir.has_root_path()) {
        root = dir.root_path().wstring();
    } else {
        root = std::filesystem::current_path().root_path().wstring();
    }
    ULARGE_INTEGER free_bytes = {};
    if (::GetDiskFreeSpaceExW(root.empty() ? nullptr : root.c_str(), &free_bytes, nullptr, nullptr) == 0) {
        return 0;
    }
    return static_cast<std::uint64_t>(free_bytes.QuadPart);
}

bool ModelFilePresent() {
    const auto dir = engine_host_registry::DefaultModelsDir();
    if (dir.empty()) return false;
    std::error_code ec;
    return std::filesystem::is_regular_file(dir / ToUtf16(kModelFilename), ec) && !ec;
}

// V10F (BUG-10 transport half): the one abort slot a running transfer publishes
// into. Function-local static = initialized once, thread-safe, and shared by
// every caller in this TU; only ONE transfer runs at a time (the dialog joins
// its worker before starting another), so a single slot is exact.
updatelogic::DownloadAbortSlot& ActiveModelDownloadSlot() {
    static updatelogic::DownloadAbortSlot slot;
    return slot;
}

bool AbortActiveModelDownload() {
    return ActiveModelDownloadSlot().AbortCurrent();
}

// R1-12 (code review mimoflash F-03, docs mining N2 cluster): the registry
// WRITE DECISION, kept pure so the truth table is pinned headlessly.
// LoadDefaultRegistry collapses every non-Ok status to an EMPTY registry
// (engine_host_registry.hpp "Parse result: status != Ok => registry is left
// EMPTY"), so merging + writing on a damaged/unreadable/locked document would
// replace it with a bundled-only one: every origin:"user" entry disappears
// (the .gguf files survive on disk, the entries do not, and the bound
// user_model_id goes stale). This mirrors RegisterUserGgufModel's
// never-overwrite rule (main.cpp "a damaged/schema-rejected document is a
// LOUD failure and is NEVER overwritten"):
//   Ok       clean document          -> merge + rewrite (adds/keeps the slot)
//   Missing  no file on this machine -> the bundled doc IS the first document
//   ReadError / SchemaVersion / NotJson / Malformed (damaged or locked)
//            -> refuse: the file stays byte-identical, the caller reports the
//               existing FetchOutcome::RegistryFailed path (no new message id)
bool ShouldPersistRegistryMerge(engine_host_registry::LoadStatus status) {
    switch (status) {
        case engine_host_registry::LoadStatus::Ok:
        case engine_host_registry::LoadStatus::Missing:
            return true;
        case engine_host_registry::LoadStatus::ReadError:
        case engine_host_registry::LoadStatus::SchemaVersion:
        case engine_host_registry::LoadStatus::NotJson:
        case engine_host_registry::LoadStatus::Malformed:
            return false;
    }
    return false; // unknown future status: fail closed, never overwrite
}

FetchOutcome FetchAndInstallModel(
    const std::function<void(std::uint64_t received, std::uint64_t total)>& on_progress,
    const std::atomic<bool>& cancel,
    const std::function<void(FetchPhase)>& on_phase) {
    const auto phase = [&](FetchPhase p) { if (on_phase) on_phase(p); };

    // R1-24 (docs mining N4): a cancel that is already requested must not
    // start a transfer at all. The dialog closes AND joins this worker on
    // every cancel path, so every early return here shortens that join.
    if (cancel.load(std::memory_order_relaxed)) return FetchOutcome::Cancelled;

    const auto dir = engine_host_registry::DefaultModelsDir();
    if (dir.empty()) {
        DIAG_F("MODELDL/001: no models dir (LOCALAPPDATA absent)\n");
        return FetchOutcome::Failed;
    }
    std::error_code ec;
    std::filesystem::create_directories(dir, ec); // fresh-machine store may not exist yet

    const std::filesystem::path final_path = dir / ToUtf16(kModelFilename);

    // ---- 261203_0001 bugfix round 1 (M1-05 / M1-06): the decisions that must
    // precede ANY work --------------------------------------------------------
    // Both are read from one snapshot of the document: (a) can the bundled
    // entry be persisted at all (the R1-12 rule, unchanged), and (b) does a
    // non-owned row already reserve the canonical bundled id (M1-06)? Checking
    // them here keeps a refused merge from ever spending a ~1.9 GB transfer,
    // and applies the same refusal to the already-in-store self-heal.
    const auto preflight = engine_host_registry::LoadDefaultRegistry();
    if (!ShouldPersistRegistryMerge(preflight.status)) {
        DIAG_F("MODELDL/006: registry.json load status=%d; refusing a fetch whose "
               "bundled entry could not be persisted\n",
               static_cast<int>(preflight.status));
        return FetchOutcome::RegistryFailed;
    }
    if (HasBundledIdConflict(preflight.registry)) {
        // M1-06: a non-owned row claims the canonical id. Appending the pinned
        // row would produce a duplicate id whose first match (FindModel) is
        // the user's file, so the app would report the bundled MT3 identity
        // for bytes the user supplied. Refuse, change nothing, claim nothing.
        DIAG_F("MODELDL/012: a non-bundled registry row reserves the bundled id (rows=%zu); "
               "no migration, no registry write\n",
               preflight.registry.models.size());
        return FetchOutcome::BundledIdConflict;
    }

    bool verified_in_place = false; // canonical file present AND hash-verified
    if (std::filesystem::is_regular_file(final_path, ec) && !ec) {
        // 261203_0001 MT3 phase 2 (U3-downloader): the canonical MT3 file is
        // already in the store, so no transfer is needed — the registry merge
        // below still runs so a store holding the file but missing the bundled
        // row converges without a re-download.
        //
        // M1-05 (bugfix round 1): existence is NOT proof of valid bytes. The
        // pre-fix path continued on `is_regular_file` alone and could then
        // register and stamp whatever bytes happened to carry the name, which
        // both fakes a successful install and defeats every later in-app
        // repair (the transfer was never reached again). The existing bytes
        // are therefore verified against the pin/SIZE BEFORE anything is
        // registered or stamped. The check is a full SHA-256 of the file
        // (~2 s on 1.9 GB) rather than the `.sha256ok` marker cache: a marker
        // is precisely what a half-written retry or a tamperer can leave
        // behind, so the self-heal decision must not be derivable from it.
        phase(FetchPhase::Verifying);
        const ExistingModelVerdict verdict =
            VerifyExistingModelFile(final_path, kModelSha256Pin, kModelExpectedBytes);
        if (verdict != ExistingModelVerdict::Verified) {
            // Fail closed, but keep the bytes: they are the user's file and
            // are never deleted on suspicion. Falling through to the transfer
            // branch is what makes the RETRY real: the verified download
            // atomically replaces the suspect file, so [Retry] on the dialog's
            // red state has a path that can actually succeed.
            //
            // The adjacent `.sha256ok` marker is NOT trusted and is removed:
            // the pre-fix build stamped publisher-hash markers over unverified
            // bytes (the M1-05 forgery loop), so a marker sitting next to
            // failing bytes is a cache artifact of exactly that defect. Deleting
            // it costs one engine-side re-hash and restores the fail-closed
            // hash gate for the file that is still on disk if the re-download
            // below does not complete.
            std::error_code marker_ec;
            const std::filesystem::path stale_marker =
                final_path.parent_path() /
                (final_path.filename().native() + L".sha256ok");
            const bool marker_removed =
                std::filesystem::remove(stale_marker, marker_ec) && !marker_ec;
            DIAG_F("MODELDL/011: existing canonical file failed verification "
                   "(verdict_id=%d); no registry write, no marker, "
                   "stale_marker_removed=%d, re-downloading\n",
                   static_cast<int>(verdict), marker_removed ? 1 : 0);
        } else {
            verified_in_place = true;
        }
    }

    if (!verified_in_place) {
        // Disk pre-flight (mirror installer MIN_DISK_SPACE_MB + move margin).
        if (FreeBytesOnVolume(dir) < kModelExpectedBytes + kDiskReserveBytes) {
            DIAG_F("MODELDL/002: disk pre-flight failed (< %llu free)\n",
                   static_cast<unsigned long long>(kModelExpectedBytes + kDiskReserveBytes));
            return FetchOutcome::NoDiskSpace;
        }

        // M1R2-05 (261203_0001 fix round 2, qwen security F3): the staging leaf
        // is RUN-SCOPED, per CONTRACT-C5/C6 (engine_host_download_identity.hpp,
        // the surface the engine's own repair client implements). The pre-fix
        // fixed sibling `<model>.emebala-download` was the exact defect class
        // that header names: two concurrent downloaders (Chat + a family
        // sibling, or Chat's retry vs. the installer) interleaved into one
        // inode, and the fixed name made the write target predictable.
        //
        // `<final>.<app-id>.<16-hex run-id>.<pid>.part` is unique to this call,
        // so no other run can ever stage into it. The build is fail-closed: an
        // empty result means the name could not parse back and the store must
        // not be touched at all.
        const std::string run_id = engine_host_download::GenerateRunId();
        const unsigned long own_pid = static_cast<unsigned long>(::GetCurrentProcessId());
        const std::string part_name = engine_host_download::BuildPartTempName(
            std::string(kModelFilename), kDownloadAppId, run_id, own_pid);
        if (part_name.empty()) {
            DIAG_F("MODELDL/015: staging leaf name not buildable (fail-closed, no write)\n");
            return FetchOutcome::Failed;
        }
        // The sweep runs BEFORE this run creates its leaf, so it can only ever
        // see leaves an earlier (dead) run left behind. A live sibling's leaf
        // stays, and this run's own name did not exist yet.
        SweepStaleStagingLeaves(dir, kModelFilename, own_pid, run_id);

        const std::filesystem::path temp_path = dir / ToUtf16(part_name);
        // Sibling temp + RAII partial cleanup; the atomic move is a same-volume
        // rename, so the verified bytes never leave the volume. The guard is
        // ARMED only when the exclusive create succeeded (the M1-09 sentinel
        // rule the registry writer follows): a failed CREATE_NEW means the name
        // held something this run did not create, and that object is not ours
        // to delete.
        struct TempGuard {
            const std::filesystem::path* p = nullptr;
            bool armed = false;
            ~TempGuard() {
                if (armed && p && !p->empty()) {
                    ::DeleteFileW(p->c_str()); // partial never survives a non-Ok exit
                }
            }
        } guard{&temp_path};

        updatelogic::DownloadOptions opts;
        opts.absolute_cap = updatelogic::kModelMaxDownloadBytes;
        opts.host_allowed = [](std::string_view host) { return IsAllowedModelHost(host); };
        // M1R2-05: reserve the leaf instead of truncating whatever sits there —
        // CREATE_NEW refuses a plant/stale artifact and the handle opens the
        // leaf itself (FILE_FLAG_OPEN_REPARSE_POINT + attribute check inside
        // DownloadUpdate), so no write can travel through a planted link.
        opts.create_mode = updatelogic::DownloadCreateMode::ExclusiveCreate;
        if (on_phase) {
            opts.phase_cb = [&phase](updatelogic::DownloadPhase) { phase(FetchPhase::Verifying); };
        }
        // V10F (BUG-10 transport half, 261122_0002 P2-A): publish the live handles
        // so the cancel path can close the socket before it joins this worker
        // (AbortActiveModelDownload).
        opts.abort = &ActiveModelDownloadSlot();
        // V10F (BUG-10 transport half): the cancel -> close BRIDGE. The dialog owns
        // `cancel` and the join, and (per its own comment) must not have to know
        // about HINTERNET handles, so the pairing lives here: the moment the cancel
        // flag is set, this watcher calls AbortCurrent() on the published slot and
        // returns. The worker's blocked WinHttpQueryDataAvailable /
        // WinHttpReadData then fails immediately instead of waiting out the 30 s
        // receive timeout, which is what makes the dialog's join() (GUI thread)
        // return promptly. The 20 ms poll is invisible against a 1.9 GB transfer
        // and bounds the watcher's own teardown to one interval. The RAII join is
        // declared AFTER every other local so it runs FIRST on every exit path: the
        // thread can never outlive the slot or the caller's cancel flag.
        std::atomic<bool> watch_done{false};
        updatelogic::DownloadAbortSlot& abort_slot = ActiveModelDownloadSlot();
        std::thread cancel_watcher([&cancel, &watch_done, &abort_slot]() {
            constexpr unsigned long kPollMs = 20;
            while (!watch_done.load(std::memory_order_relaxed)) {
                if (cancel.load(std::memory_order_relaxed)) {
                    // 270101 W1R-F10: AbortCurrent() latches the abort even when
                    // nothing is published (between 302 redirect hops), so the
                    // next Publish() is refused and the hop fails closed as
                    // Cancelled instead of running un-abortable for the 30 s
                    // receive timeout.
                    abort_slot.AbortCurrent();
                    return;
                }
                ::Sleep(kPollMs);
            }
        });
        struct CancelWatcherJoin {
            std::thread& thread;
            std::atomic<bool>& done;
            ~CancelWatcherJoin() {
                done.store(true, std::memory_order_relaxed);
                if (thread.joinable()) thread.join();
            }
        } cancel_watcher_join{cancel_watcher, watch_done};
        // R1-24 (N4), the cancel bound as it stands AFTER this fix: DownloadUpdate
        // polls `cancel` before every 256 KiB read, so a cancel while bytes are
        // flowing returns within one chunk, and the watcher above closes the
        // published handle, so the STALLED-socket case that used to sit on the
        // receive timeout returns in milliseconds. The 30 s receive timeout
        // remains as the outer bound for a stall nobody cancelled. Nothing in
        // THIS file blocks waiting for that timeout.
        const UpdateDownloadStatus st = DownloadUpdate(
            kModelDownloadUrl, temp_path.wstring(), kModelExpectedBytes,
            std::string(kModelSha256Pin), on_progress, cancel, opts);
        switch (st) {
            case UpdateDownloadStatus::Ok: break; // hash-verified against the pin inside
            case UpdateDownloadStatus::HashMismatch: return FetchOutcome::HashMismatch;
            case UpdateDownloadStatus::Cancelled: return FetchOutcome::Cancelled;
            default: return FetchOutcome::Failed;
        }

        // Deliberately NO cancel check between here and the registry write. A
        // cancel that lands during the final hash still leaves fully verified
        // bytes; returning Cancelled would make TempGuard delete ~1.9 GB of good
        // download, and finishing the install is also what keeps the store from
        // ending up placed-but-unregistered (the N2 class the R1-12 gate is about).
        phase(FetchPhase::Placing);
        // M1R2-05: the leaf is provably THIS run's (exclusive create + a
        // verified payload came back through it), so the cleanup guard is armed
        // only now. Before this point every failure arm is DownloadUpdate's own
        // OutFile guard, which only ever removes the object it created.
        guard.armed = true;
        // Atomic place in the shared store (rename; REPLACE_EXISTING for a
        // same-name leftover). MoveFileExW preserves mtime+size, keeping the
        // marker stamp consistent with the moved file.
        // 270101 W1R-F09: bounded sharing/lock retry (the config.cpp atomic
        // save idiom). The leaf has just been closed after a full SHA-256
        // read, which is exactly when Windows Defender / AV on-close scanning
        // or OneDrive sync briefly holds it; a single bare MoveFileExW turned
        // that transient ERROR_SHARING_VIOLATION into MoveFailed and TempGuard
        // then deleted the verified 1.9 GB payload. Only transient sharing/
        // lock/access errors retry (6 attempts, 150 ms * attempt); anything
        // else fails immediately and TempGuard cleans up as before.
        bool move_ok = false;
        DWORD move_err = 0;
        for (int move_attempt = 0; move_attempt < 6; ++move_attempt) {
            if (::MoveFileExW(temp_path.c_str(), final_path.c_str(),
                              MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE) {
                move_ok = true;
                break;
            }
            move_err = ::GetLastError();
            if (move_err != ERROR_SHARING_VIOLATION && move_err != ERROR_LOCK_VIOLATION &&
                move_err != ERROR_ACCESS_DENIED) {
                break; // non-transient: no point retrying
            }
            if (move_attempt + 1 < 6) {
                ::Sleep(static_cast<DWORD>(150 * (move_attempt + 1))); // 150..750 ms
            }
        }
        if (!move_ok) {
            DIAG_F("MODELDL/003: atomic move failed (GLE %lu)\n", move_err);
            return FetchOutcome::MoveFailed;
        }
        guard.armed = false; // the temp IS the final file now
    } // end of the transfer branch (placed_here)

    // Bundled registry entry — 261203_0001 M1-09 A-3: ONE gated transaction
    // (fresh read -> merge -> write inside UpdateRegistryTransaction's
    // cross-process gate; replaces the former ungated LoadDefaultRegistry +
    // WriteRegistryAtomically pair).
    //
    // R1-12: the load STATUS is part of the write decision (see
    // ShouldPersistRegistryMerge). A non-Ok load collapses to an EMPTY
    // registry, so merging + writing here without the status check would
    // replace a damaged/locked registry.json (and every origin:"user" entry in
    // it) with a bundled-only document. On refusal the file is left
    // byte-identical and the pre-existing RegistryFailed path reports the
    // failure (dialog body ModelDlFailed, Retry/Later; no new localized
    // string).
    //
    // M1-09 A-3 scope: the pre-flight probe above stays UNGATED (decision-only;
    // the gate must not be held across a ~1.9 GB transfer, and the downloader
    // takes it only after the transfer branch completes). Everything the final
    // persistence needs runs inside the callback on the FRESH in-gate document,
    // so the M1-06 conflict re-check sees whatever landed while the transfer
    // ran. Nothing inside the gate performs UI, network or pipe work (the
    // engine_host_registry transaction contract); the M1-13 license/marker
    // install stays AFTER the gate, exactly as before.
    bool registry_refused = false; // R1-12: damaged/locked document, never overwritten
    bool conflict_seen = false;    // M1-06: a non-owned row reserves the canonical id
    BundledMergeResult merged;     // M1-01/06 merge evidence for MODELDL/014
    const engine_host_registry::WriteOutcome write_out =
        engine_host_registry::UpdateRegistryTransaction(
            dir, [&](engine_host_registry::Registry& reg,
                     engine_host_registry::LoadStatus status) -> engine_host_registry::MergeVerdict {
                if (!ShouldPersistRegistryMerge(status)) {
                    registry_refused = true;
                    DIAG_F("MODELDL/007: registry.json load status=%d (damaged/locked); NOT overwriting it "
                           "(model placed, bundled entry not persisted)\n",
                           static_cast<int>(status));
                    return engine_host_registry::MergeVerdict::Abort;
                }
                if (status == engine_host_registry::LoadStatus::Missing) {
                    // Adjacent defect fixed with the R1-12 gate: a
                    // default-constructed Registry carries schema_version 0,
                    // and SerializeRegistry writes that value verbatim. On a
                    // fresh machine (Missing) the merge would then have
                    // produced a document the parser REJECTS
                    // (schema_version != 1), i.e. the download itself
                    // manufactured the damaged state this gate refuses.
                    // RegisterUserGgufModel already sets the version on its
                    // Missing branch; mirror it here. (The transaction also
                    // supplies the schema-1 base on Missing; this assignment
                    // keeps the downloader's own contract explicit and is
                    // idempotent.)
                    reg.schema_version = engine_host_registry::kRegistrySchemaVersion;
                }
                // M1-06: the pre-flight already refused a conflict on the
                // pre-transfer snapshot, but another writer may have
                // registered a colliding row while the download ran, so the
                // merge is asked again on the fresh document. A conflict here
                // leaves the file byte-identical and reports a no-success
                // outcome: the canonical row is NOT appended and activation is
                // not claimed.
                merged = MergeBundledEntry(reg);
                if (merged.conflict) {
                    conflict_seen = true;
                    DIAG_F("MODELDL/013: bundled-id conflict appeared during the transfer; registry.json "
                           "left byte-identical (model bytes placed, no bundled row claimed)\n");
                    return engine_host_registry::MergeVerdict::Abort;
                }
                return engine_host_registry::MergeVerdict::Write;
            });
    // Outcome mapping keeps every pre-M1-09 name. Abort is a no-op Ok from the
    // transaction, so the callback's own verdicts decide first; a gate that
    // could not be acquired inside the 3 s budget (or a serialization refusal)
    // arrives as a non-Ok outcome and fails closed on the existing
    // RegistryFailed path with the bytes untouched.
    if (registry_refused) {
        return FetchOutcome::RegistryFailed;
    }
    if (conflict_seen) {
        return FetchOutcome::BundledIdConflict;
    }
    if (write_out != engine_host_registry::WriteOutcome::Ok) {
        DIAG_F("MODELDL/004: registry write failed; model placed but entry not persisted\n");
        return FetchOutcome::RegistryFailed;
    }
    DIAG_F("MODELDL/014: bundled slot merge done (kept_verbatim=%d migrated=%d healed=%d "
           "appended=%d preserved_rows=%zu)\n",
           merged.canonical_kept_verbatim ? 1 : 0, merged.legacy_migrated ? 1 : 0,
           merged.canonical_healed ? 1 : 0, merged.canonical_appended ? 1 : 0,
           merged.preserved);

    // ---- 261203_0001 bugfix round 1 (M1-13): license + marker for EVERY
    // verified canonical file, not only the ones this call downloaded ---------
    // Both used to run only for models this call had downloaded, so a store
    // healed in place (a manually copied valid file, or the M1-05 repair
    // re-download that landed earlier) converged the registry but never got the
    // Apache-2.0 sidecar the license requires. By this point the bytes are
    // verified in BOTH branches (the transfer branch verified against the pin inside
    // DownloadUpdate; the in-place branch verified above), so the artifacts are
    // installed unconditionally. A write failure stays observable in the log
    // and never fabricates a verification result.
    InstallBundledArtifacts(final_path);
    return FetchOutcome::Ok;
}

} // namespace modeldownloader
} // namespace emebalachat
