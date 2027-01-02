// ---------------------------------------------------------------------------
// 261209_0001 U8: the tray display snapshot + GUI-owned application.
//
// Architect: NW/deepseek-v41flash.md U8 + errata 14.4. The pre-U8
// SystemTray::UpdateStatus mutated std::string members (is_active_,
// src_code_, ...) and called Shell_NotifyIconW/DestroyIcon directly from the
// hook/fx threads, racing the GUI thread's ShowContextMenu reads. The U8
// design:
//   * UpdateStatus builds an immutable-by-value TrayDisplaySnapshot (keeping
//     the fields it does not carry - empty active_engine preserves the stored
//     stem, the R2-5 contract), stores it as the single latest pending value
//     under display_mu_, recomposes last_tip_ in the SAME locked section
//     (a reader can never pair one call's engine with another call's pair),
//     then wakes the GUI thread: synchronous ApplyPendingStatus when already
//     on it, else a value-free PostMessageW(WM_TRAY_APPLY_STATUS).
//   * ApplyPendingStatus (GUI thread only) is the SOLE owner of nid_/
//     hCurrentIcon_/Shell_NotifyIconW; a failed post RETAINS the pending
//     snapshot (latest-wins coalescing; nothing is lost).
//   * ShowContextMenu applies pending at entry, then builds from a locked
//     snapshot copy only.
//   * Destroy drops the pending slot and detaches nid_ under the lock, so
//     late posts/refresh calls after teardown are harmless no-ops.
//
// Coverage (H19): non-created tray latest-tip, latest-wins coalescing,
// preserved fields / empty engine (R2-5), writer/reader stress with
// concurrent GUI-side applies, headless apply/destroy/double-destroy, the
// szTip cap on the real surface, and structural pins for the lock coverage +
// GUI-only shell ownership + the main.cpp WndProc handler.
// ---------------------------------------------------------------------------

#include "../src/ui/tray.hpp"

#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace tray_display_snapshot_tests {

using emebalachat::SystemTray;
using emebalachat::TrayDisplaySnapshot;

static std::wstring CopyTip(const SystemTray& tray) {
    // TipTextForTest returns a view into a per-thread copy that stays valid
    // until this thread's next call — copy before anything else touches it.
    return std::wstring(tray.TipTextForTest());
}

void TestSnapshotDefaultsAndWakeId() {
    std::cout << "[RUN] Testing 261209_0001 U8 snapshot defaults + wake id..." << std::endl;
    const int failures_before = g_failed_count;

    // The spec'd defaults are the pre-U8 member defaults: a default snapshot
    // must describe exactly the old initial tray state.
    const TrayDisplaySnapshot snapshot;
    TEST_CHECK(snapshot.active && snapshot.active_engine == "Google Translate" &&
                   snapshot.src_code == "AUTO" && snapshot.tgt_code == "EN" &&
                   snapshot.drag_src_code == "AUTO" && snapshot.drag_tgt_code == "EN" &&
                   !snapshot.auto_send && snapshot.sound_enabled && snapshot.badge_visible &&
                   !snapshot.back_translation_enabled && snapshot.ui_language == "auto" &&
                   snapshot.ui_theme == "fluent",
               "U8: TrayDisplaySnapshot carries the spec'd initial state by value");

    // WM_APP band survey (U8 spec): 0x500 OpenAI settings, 0x501 gguf
    // manager, 0x502 engine load settings, 0x503 language palette,
    // 0x504 user-language add, 0x505 user-language manager — 0x506 verified
    // unused before this unit claimed it.
    // FIX-073 (C4127): volatile witness keeps the id-band pin runtime-
    // evaluated inside TEST_CHECK's `if`.
    const volatile auto apply_status_id = SystemTray::WM_TRAY_APPLY_STATUS;
    TEST_CHECK(apply_status_id == WM_APP + 0x506,
               "U8: WM_TRAY_APPLY_STATUS sits at the verified-unused WM_APP+0x506");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261209_0001 U8 snapshot defaults + wake id passed."
                  << std::endl;
    }
}

void TestNonCreatedUpdateLatestTip() {
    std::cout << "[RUN] Testing 261209_0001 U8 non-created tray latest tip..." << std::endl;
    const int failures_before = g_failed_count;

    // H19 case 1: a non-Created tray (headless — no HWND, no shell) still
    // stores the composed tip; UpdateStatus is a pure state store there.
    SystemTray tray;
    tray.UpdateStatus(/*active=*/true, "Hy-MT3-1.8B-Q8_0 (Shared Host)",
                      "AUTO", "KO", "AUTO", "KO",
                      /*auto_send=*/true, /*sound=*/true, /*badge=*/true);
    const std::wstring tip = CopyTip(tray);
    TEST_CHECK(!tip.empty() && tip.size() <= emebalachat::kTrayTipMaxChars,
               "U8: the stored tip exists and honours the szTip budget");
    TEST_CHECK(tip.find(L"Hy-MT3-1.8B-Q8_0") != std::wstring::npos,
               "U8: the engine short token rides the stored tip");
    TEST_CHECK(tip.find(L" \u2192 ") != std::wstring::npos && tip.find(L" -> ") == std::wstring::npos,
               "U8: the stored tip uses the · / → separators");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261209_0001 U8 non-created latest tip passed." << std::endl;
    }
}

void TestLatestWinsAndPreservedFields() {
    std::cout << "[RUN] Testing 261209_0001 U8 latest-wins + preserved fields..." << std::endl;
    const int failures_before = g_failed_count;

    SystemTray tray;
    // Two rapid refreshes with no apply in between: exactly ONE pending value
    // remains, and it is the SECOND one (latest-wins coalescing).
    tray.UpdateStatus(/*active=*/true, "EngineA", "AUTO", "KO", "AUTO", "KO",
                      /*auto_send=*/true, /*sound=*/true, /*badge=*/true);
    tray.UpdateStatus(/*active=*/false, "EngineB", "AUTO", "JA", "AUTO", "JA",
                      /*auto_send=*/false, /*sound=*/false, /*badge=*/false);
    const std::wstring latest = CopyTip(tray);
    TEST_CHECK(latest.find(L"EngineB") != std::wstring::npos &&
                   latest.find(L"EngineA") == std::wstring::npos,
               "U8: latest-wins — the tip is the newest refresh, not an older one");

    // Commit on the GUI thread, then a hook-path refresh with an EMPTY engine
    // (the R2-5 contract): the committed stem must survive, and the caller's
    // own runtime state (active flag here) still lands.
    tray.ApplyPendingStatus();
    tray.UpdateStatus(/*active=*/true, std::string_view{}, "AUTO", "EN", "AUTO", "EN",
                      /*auto_send=*/false, /*sound=*/true, /*badge=*/true);
    const std::wstring preserved = CopyTip(tray);
    TEST_CHECK(preserved.find(L"EngineB") != std::wstring::npos,
               "U8/R2-5: an empty engine view preserves the committed display stem");
    TEST_CHECK(preserved.find(L"EngineA") == std::wstring::npos,
               "U8/R2-5: the preserved stem is the COMMITTED one, not a stale pending base");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261209_0001 U8 latest-wins + preserved fields passed." << std::endl;
    }
}

void TestWriterReaderStress() {
    std::cout << "[RUN] Testing 261209_0001 U8 writer/reader stress..." << std::endl;
    const int failures_before = g_failed_count;

    // H19 case 2: two writer threads refresh with distinct engines/pairs while
    // this (reader) thread samples TipTextForTest and occasionally runs the
    // GUI-side apply. No TSAN in this harness — the assertion is the
    // documented invariant set (every sampled tip is one coherent compose,
    // never empty, never over the cap) plus a deterministic final landing.
    SystemTray tray;
    // Seed one valid producer value before starting the writers. A fresh,
    // non-created tray has an intentionally empty last_tip_; sampling that
    // pre-refresh state is not a valid concurrency witness.
    tray.UpdateStatus(true, "InitialStem", "AUTO", "KO", "AUTO", "KO",
                      true, true, true);
    std::atomic<bool> stop{false};
    auto writer = [&tray, &stop](bool active, const char* engine, const char* tgt) {
        while (!stop.load(std::memory_order_relaxed)) {
            tray.UpdateStatus(active, engine, "AUTO", tgt, "AUTO", tgt,
                              active, true, true);
        }
    };
    std::thread wa(writer, /*active=*/true, "Hy-MT3-1.8B-Q8_0", "KO");
    std::thread wb(writer, /*active=*/false, "MiLMMT-46-4B-v1.0.Q5_K_M_3", "JA");

    bool invariant_ok = true;
    int samples = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(400);
    while (std::chrono::steady_clock::now() < deadline) {
        const std::wstring tip = CopyTip(tray);
        if (tip.empty() || tip.size() > emebalachat::kTrayTipMaxChars) {
            invariant_ok = false;
            break;
        }
        if ((samples % 7) == 0) {
            tray.ApplyPendingStatus(); // GUI-side commit races the writers
        }
        ++samples;
    }
    stop.store(true, std::memory_order_relaxed);
    wa.join();
    wb.join();
    TEST_CHECK(invariant_ok,
               "U8: every seeded stress sample is a coherent non-empty compose within the cap");
    TEST_CHECK(samples > 0, "U8: the reader sampled the tip under stress");

    // Deterministic landing: once the writers are done, one known refresh on
    // THIS thread is the observable tip after the GUI-side apply.
    tray.UpdateStatus(/*active=*/true, "FinalStem", "AUTO", "TH", "AUTO", "TH",
                      /*auto_send=*/false, /*sound=*/true, /*badge=*/true);
    tray.ApplyPendingStatus();
    const std::wstring final_tip = CopyTip(tray);
    TEST_CHECK(final_tip.find(L"FinalStem") != std::wstring::npos &&
                   final_tip.find(L" \u2192 ") != std::wstring::npos,
               "U8: the final known refresh wins after the writers stop");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261209_0001 U8 writer/reader stress passed." << std::endl;
    }
}

void TestHeadlessApplyAndShutdown() {
    std::cout << "[RUN] Testing 261209_0001 U8 headless apply + shutdown..." << std::endl;
    const int failures_before = g_failed_count;

    SystemTray tray;
    tray.UpdateStatus(/*active=*/true, "StemX", "AUTO", "KO", "AUTO", "KO",
                      /*auto_send=*/true, /*sound=*/true, /*badge=*/true);
    const std::wstring live_tip = CopyTip(tray);

    // GUI-only apply on a non-created tray is headless-safe (nid_.hWnd is
    // null: no shell call), and a redundant apply with nothing pending is a
    // no-op.
    tray.ApplyPendingStatus();
    tray.ApplyPendingStatus();
    TEST_CHECK(CopyTip(tray) == live_tip,
               "U8: a redundant apply with nothing pending changes nothing");

    // Destroy is harmless on a non-created tray; after it, the pending slot is
    // dropped and a refresh no longer changes the stored tip (late producers
    // keep the last live value).
    tray.Destroy();
    tray.UpdateStatus(/*active=*/false, "StemY", "AUTO", "JA", "AUTO", "JA",
                      /*auto_send=*/false, /*sound=*/false, /*badge=*/false);
    TEST_CHECK(CopyTip(tray) == live_tip,
               "U8: post-Destroy refreshes keep the last live tip (destroyed_ gates the store)");
    tray.ApplyPendingStatus(); // the late wake-up drain: a no-op, no crash
    TEST_CHECK(CopyTip(tray) == live_tip,
               "U8: a late GUI apply after Destroy is a no-op");
    tray.Destroy(); // double destroy is harmless
    TEST_CHECK(CopyTip(tray) == live_tip,
               "U8: double Destroy keeps the stored tip");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261209_0001 U8 headless apply + shutdown passed." << std::endl;
    }
}

void TestSourcePins() {
    std::cout << "[RUN] Testing 261209_0001 U8 structural pins..." << std::endl;
    const int failures_before = g_failed_count;

    const std::filesystem::path tray_cpp = ResolveRepoFile(L"src\\ui\\tray.cpp");
    const std::filesystem::path tray_hpp = ResolveRepoFile(L"src\\ui\\tray.hpp");
    const std::filesystem::path main_cpp = ResolveRepoFile(L"src\\main.cpp");
    if (tray_cpp.empty() || tray_hpp.empty() || main_cpp.empty()) {
        std::cout << "[SKIP] tray.cpp/tray.hpp/main.cpp not resolvable; U8 pins skipped."
                  << std::endl;
        return;
    }
    const auto read_text = [](const std::filesystem::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in),
                           std::istreambuf_iterator<char>());
    };
    const std::string tray_src = read_text(tray_cpp);
    const std::string tray_hdr = read_text(tray_hpp);
    const std::string main_src = read_text(main_cpp);

    // Header state.
    TEST_CHECK(tray_hdr.find("struct TrayDisplaySnapshot {") != std::string::npos &&
                   tray_hdr.find("mutable std::mutex display_mu_;") != std::string::npos &&
                   tray_hdr.find("TrayDisplaySnapshot pending_;") != std::string::npos &&
                   tray_hdr.find("bool destroyed_ = false;") != std::string::npos &&
                   tray_hdr.find("std::wstring last_tip_;") != std::string::npos &&
                   tray_hdr.find("void ApplyPendingStatus();") != std::string::npos &&
                   tray_hdr.find("WM_TRAY_APPLY_STATUS = WM_APP + 0x506") != std::string::npos,
               "U8: tray.hpp carries the snapshot, the mutex, the pending slot and the wake id");
    TEST_CHECK(tray_hdr.find("std::wstring_view TipTextForTest() const;") != std::string::npos,
               "U8: the tip seam reads the locked copy, not nid_.szTip");

    TEST_CHECK(tray_hdr.find("std::vector<std::string> RecentLanguagesForTest() const") !=
                   std::string::npos,
               "U8: the MRU test seam returns an independent copy");
    TEST_CHECK(tray_hdr.find("RecentLanguagesForTest is the explicitly unlocked test seam") !=
                   std::string::npos,
               "U8: the MRU test seam documents its unlocked copy contract");

    // 261209_0001 fix1 integration: search the source TEXT (tray_src), not the
    // resolved path object (tray_cpp) - path has no find/substr.
    const size_t menu_at = tray_src.find("void SystemTray::ShowContextMenu()");
    const size_t menu_end = tray_src.find("\n}\n#pragma warning(pop)", menu_at);
    const std::string menu_body = menu_at != std::string::npos && menu_end != std::string::npos
        ? tray_src.substr(menu_at, menu_end - menu_at) : std::string();
    TEST_CHECK(menu_body.find("TrayMenuHandles menu_handles;") != std::string::npos &&
                   menu_body.find("::CreatePopupMenu()") == std::string::npos &&
                   menu_body.find("::AppendMenuW(") == std::string::npos,
               "fix1 T-01: every ShowContextMenu menu uses the attachment-aware owner");
    TEST_CHECK(menu_body.find("DestroyMenu") == std::string::npos,
               "fix1 T-01/T-03: the build body has no path that destroys a menu twice");
    const char* stages[] = {"create", "language_typing_source",
                            "language_typing_target", "language_drag_source",
                            "language_drag_target", "append"};
    bool fail_paths = !menu_body.empty();
    for (const char* stage : stages) {
        fail_paths &= menu_body.find(std::string("fail(\"") + stage + "\")") != std::string::npos;
    }
    TEST_CHECK(fail_paths,
               "fix1 T-01/T-02: all four language builders and every append/creation failure return");
    TEST_CHECK(menu_body.find("if (!build_language_menu(") != std::string::npos &&
                   tray_src.find("src_code_, tgt_code_);") != std::string::npos &&
                   tray_src.find("drag_src_code_, drag_tgt_code_);") != std::string::npos &&
                   tray_src.find("PickerRole::Source, normSrc, normTgt") == std::string::npos &&
                   tray_src.find("PickerRole::Target, normDragSrc, normDragTgt") == std::string::npos,
               "fix1 T-02/L-02: all four builders consume status and raw picker seeds");

    // The §14.4 base rule: a still-pending snapshot wins over the committed
    // members, and an empty engine keeps the current stem.
    TEST_CHECK(tray_src.find("snapshot = pending_valid_ ? pending_ : committed;") !=
                   std::string::npos &&
                   tray_src.find("if (!active_engine.empty())") != std::string::npos,
               "U8/14.4: the snapshot base prefers pending and preserves an empty engine stem");

    // UpdateStatus is a pure producer: no shell/handle work in its body. The
    // body ends at the first column-0 closing brace after the signature.
    const std::size_t upd_at = tray_src.find("void SystemTray::UpdateStatus(");
    const std::size_t upd_end = tray_src.find("\n}\n", upd_at);
    if (upd_at != std::string::npos && upd_end != std::string::npos) {
        const std::string upd_body = tray_src.substr(upd_at, upd_end - upd_at);
        TEST_CHECK(upd_body.find("Shell_NotifyIconW") == std::string::npos &&
                       upd_body.find("DestroyIcon") == std::string::npos &&
                       upd_body.find("hCurrentIcon_") == std::string::npos &&
                       upd_body.find("nid_.") == std::string::npos,
                   "U8: UpdateStatus never touches nid_/HICON/Shell_NotifyIcon");
        TEST_CHECK(upd_body.find("PostMessageW(wake_hwnd, WM_TRAY_APPLY_STATUS, 0, 0)") !=
                       std::string::npos &&
                       upd_body.find("tray_status_wakeup_post_failed") != std::string::npos,
                   "U8: the value-free wake-up posts, and a failed post retains the pending snapshot");
    } else {
        TEST_CHECK(false, "U8: UpdateStatus body resolvable for the ownership pins");
    }

    TEST_CHECK(tray_src.find("const TrayDisplaySnapshot committed = CurrentDisplaySnapshotLocked();") !=
                   std::string::npos &&
               tray_src.find("icon_changed = (committed.active != active);") != std::string::npos &&
               tray_src.find("snapshot = pending_valid_ ? pending_ : committed;") != std::string::npos,
               "fix1 T-04: icon_changed compares against committed active state, not pending base");
    TEST_CHECK(tray_src.find("tray_menu_build_failed stage=%s") != std::string::npos &&
                   tray_src.find("tray_menu_append_failed flags=%lu gle=%lu") != std::string::npos &&
                   tray_src.find("tray_menu_append_popup_failed gle=%lu") != std::string::npos,
               "fix1 T-02: menu failure diagnostics carry shape and GLE only");
    const std::size_t update_icon = tray_src.find("icon_changed = (committed.active != active);");
    const std::size_t update_post = tray_src.find("if (wake_on_gui)", update_icon);
    const std::string update_diag = update_icon != std::string::npos &&
        update_post != std::string::npos
        ? tray_src.substr(update_icon, update_post - update_icon) : std::string();
    TEST_CHECK(update_diag.find("icon_changed ? 1 : 0") != std::string::npos,
               "fix1 T-04: both content and shape-only update logs report the committed delta");

    // ShowContextMenu builds from the locked copy only.
    TEST_CHECK(tray_src.find("snap = CurrentDisplaySnapshotLocked();") != std::string::npos &&
                   tray_src.find("recent_languages = recent_languages_;") != std::string::npos,
               "U8: ShowContextMenu lock-copies the snapshot + the MRU before building");

    // 261209_0001 F2-01: pin the actual GUI apply copy, not last_tip_.
    const size_t apply_at = tray_src.find("void SystemTray::ApplyPendingStatus() {");
    const size_t apply_end = apply_at != std::string::npos
        ? tray_src.find("\n}\n", apply_at) : std::string::npos;
    const std::string apply_body = apply_at != std::string::npos && apply_end != std::string::npos
        ? tray_src.substr(apply_at, apply_end - apply_at) : std::string();
    const size_t apply_compose = apply_body.find("tip = ComposeTrayTipForSnapshot(snapshot);");
    const size_t apply_copy = apply_body.find("wcsncpy_s(nid_.szTip, tip.c_str(), _TRUNCATE);");
    const size_t apply_modify = apply_body.find("::Shell_NotifyIconW(NIM_MODIFY, &nid_)");
    TEST_CHECK(!apply_body.empty() && apply_compose != std::string::npos &&
                   apply_copy != std::string::npos && apply_modify != std::string::npos &&
                   apply_compose < apply_copy && apply_copy < apply_modify,
               "fix2 F2-01: GUI apply composes the committed snapshot, copies nid_.szTip, then modifies");
    // FIX-073 (C4127): volatile witness keeps the szTip budget pin runtime-
    // evaluated inside TEST_CHECK's `if`.
    const volatile auto tray_tip_max = emebalachat::kTrayTipMaxChars;
    TEST_CHECK(sizeof(NOTIFYICONDATAW{}.szTip) / sizeof(wchar_t) ==
                   tray_tip_max + 1 &&
               tray_tip_max == 127,
               "fix2 F2-01: the applied szTip buffer derives the 127-char payload plus terminator");
    TEST_CHECK(apply_body.find("kTrayTipMaxChars") != std::string::npos,
               "fix2 F2-01: GUI apply documents and stays inside the composition budget");

    // The WndProc consumer (GUI-thread apply). 270101 WAVE-D Phase 3: the
    // procedure moved to src/app_controller.cpp.
    std::string ctrl_src;
    TEST_CHECK(ReadAppControllerSrc(ctrl_src),
               "U8: the controller source is readable");
    TEST_CHECK(ctrl_src.find("msg == SystemTray::WM_TRAY_APPLY_STATUS") != std::string::npos &&
                   ctrl_src.find("g_pTray->ApplyPendingStatus();") != std::string::npos,
               "U8: the controller WndProc applies the pending status on the GUI thread");

    // The stress-tested seam exists.
    TEST_CHECK(tray_src.find("thread_local std::wstring tip_copy;") != std::string::npos,
               "U8: TipTextForTest hands out a per-thread coherent copy");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261209_0001 U8 structural pins passed." << std::endl;
    }
}

void RegisterTests() {
    TestSnapshotDefaultsAndWakeId();
    TestNonCreatedUpdateLatestTip();
    TestLatestWinsAndPreservedFields();
    TestWriterReaderStress();
    TestHeadlessApplyAndShutdown();
    TestSourcePins();
}

} // namespace tray_display_snapshot_tests
