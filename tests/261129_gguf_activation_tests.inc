// ---------------------------------------------------------------------------
// 261129_0001 (urgent v0.10.11 same-version replacement): the GGUF user-model
// manager's [모델 설정] activation button.
//
// The REQ-060 fourth action-row button (id 4106) used to be [로드 방식 전환],
// which flipped the registry's eviction policy between the sticky and evict
// legs while reading like a "load this model now" action. The user's model
// switch is the list DOUBLE-CLICK (261111_0001 U6), so the slot now carries a
// button that performs exactly that action. This suite pins the replacement:
//
//   (a) One-body equivalence. The binding lives in the single
//       ActivateSelectedUserModel helper; the LBN_DBLCLK arm and the
//       IDC_MGR_ACTIVATE branch each only DELEGATE to it, and neither carries
//       its own copy of the config statements. This is what makes the two
//       entry points provably identical (selection persistence, engine
//       binding, validation, error behavior) instead of two implementations
//       that could drift.
//   (b) No residency mutation. The manager TU contains no eviction-policy
//       assignment and no GgufManager/020 diag line; the activation path
//       issues no registry write, so it can never bump the dialog's
//       registry_changed verdict either.
//   (c) Selection gate. The activate button rides the same
//       SelectedUserIndex(...) >= 0 enable gate as Rename/Delete, so an empty
//       list or a Ctrl+click deselection greys it out (the existing disabled
//       state, not a dead click).
//   (d) Template + caption. The button keeps id 4106 at rect 144,86,62,13 in
//       the 8-item template and now emits the GgufManagerActivateModel caption
//       — Korean "모델 설정", non-empty in every authored locale, with the
//       retired residency caption absent from every table. The slot keeps its
//       enum ordinal (between GgufPolicyEvict and GgufDuplicateWarning), so no
//       pre-existing StringId shifted.
//   (e) Headless GDI label fit. The repurposed caption rides the old slot's
//       62 DLU width, so it is measured per authored locale under the
//       template's 9 pt Segoe UI (the B-U3 TestOpenAiLabelFits precedent) —
//       no window is created.
//   (f) Persistence behavior. The config half of the activation is exercised
//       for real: SetUserModelId + SetEngineTypeName("user_gguf") land on the
//       snapshot and survive a SaveToFile -> LoadFromFile round trip through a
//       unique temp dir (R1-10: minted per run — never a pre-cleared fixed
//       path — and cleaned up only when this run created it), which is the
//       durability contract the helper relies on
//       (both the app seam and the host read the pin live per request).
//
// Source pins read through ResolveRepoFile with CRLF normalized to LF (the
// p3_c4 / req052 precedent; every needle is ASCII-only). No window is created
// and no modal is shown: the dialog proc itself is pinned structurally, while
// the persistence it drives is pinned behaviorally through the linked
// AppConfig authority.
// ---------------------------------------------------------------------------

#include <fstream>
#include <string>

#include "../src/i18n.hpp"                        // StringId + I18n::Get
#include "../src/ui/gguf_model_manager_window.hpp" // BuildGgufManagerTemplate

namespace urgent_261129_tests {

namespace u29 {

// Resolve + read a production source, normalized to LF (needles are ASCII).
void ReadSrc(const wchar_t* rel, std::string& out) {
    out.clear();
    const std::filesystem::path p = ResolveRepoFile(rel);
    if (p.empty()) return;
    std::ifstream in(p, std::ios::binary);
    if (!in) return;
    std::string raw((std::istreambuf_iterator<char>(in)),
                    std::istreambuf_iterator<char>());
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\r' && i + 1 < raw.size() && raw[i + 1] == '\n') continue;
        out.push_back(raw[i]);
    }
}

size_t Count(const std::string& hay, const std::string& needle) {
    if (needle.empty()) return 0;
    size_t n = 0;
    size_t pos = hay.find(needle);
    while (pos != std::string::npos) {
        ++n;
        pos = hay.find(needle, pos + needle.size());
    }
    return n;
}

// Slice [from_marker, next_marker) — empty when the start is missing.
std::string Slice(const std::string& src, const char* from_marker,
                  const char* to_marker) {
    const size_t a = src.find(from_marker);
    if (a == std::string::npos) return std::string();
    const size_t b = src.find(to_marker, a + 1);
    return src.substr(a, (b == std::string::npos ? src.size() : b) - a);
}

} // namespace u29

// ---- (a)+(b)+(c): the single-body equivalence + residency-mutation ban -----

void TestActivationSingleBody() {
    std::cout << "[RUN] Testing 261129 gguf-manager activation equivalence..." << std::endl;
    const int failures_before = g_failed_count;

    std::string mgr;
    u29::ReadSrc(L"src\\ui\\gguf_model_manager_window.cpp", mgr);
    if (mgr.empty()) {
        std::cout << "[SKIP] gguf_model_manager_window.cpp not resolvable; "
                     "261129 activation pins skipped." << std::endl;
        return;
    }

    // (a) The helper exists exactly once and owns the whole binding.
    TEST_CHECK(u29::Count(mgr, "void ActivateSelectedUserModel(HWND dlg, ManagerDialogState* st) {") == 1,
               "261129 A: the shared activate helper is declared-and-defined once");
    const std::string body = u29::Slice(
        mgr, "void ActivateSelectedUserModel(HWND dlg, ManagerDialogState* st) {",
        "void SelectManagerRowById(HWND dlg, ManagerDialogState* st, const std::string& id) {");
    TEST_CHECK(!body.empty(), "261129 A: the activate body is locatable");
    TEST_CHECK(u29::Count(body, "st->config->SetUserModelId(id);") == 1 &&
                   u29::Count(body, "st->config->SetEngineTypeName(\"user_gguf\");") == 1 &&
                   u29::Count(body, "st->engine->SetEngineType(EngineType::LocalLlama);") == 1 &&
                   u29::Count(body, "st->engine->SetUserModelDisplayStem(stem);") == 1 &&
                   u29::Count(body, "st->config->SaveToFile();") == 1,
               "261129 A: the binding statement set lives once, inside the helper "
               "(config id + engine token + runtime re-point + display stem + persist)");
    TEST_CHECK(body.find("StringId::GgufManagerActivated") != std::string::npos &&
                   body.find("SelectManagerRowById(dlg, st, id);") != std::string::npos &&
                   body.find("SyncManagerActionButtons(dlg, st);") != std::string::npos,
               "261129 A: the helper keeps the activation notice, the row re-select "
               "and the button re-sync (the U6 double-click contract)");
    TEST_CHECK(body.find("idx < 0") != std::string::npos,
               "261129 A: the helper re-checks the selection (no-selection is inert)");

    // The two entry points are pure delegations — no parallel reimplementation.
    const std::string dblclk =
        u29::Slice(mgr, "if (HIWORD(wp) == LBN_DBLCLK) {", "case IDC_MGR_RENAME: {");
    const std::string btn =
        u29::Slice(mgr, "case IDC_MGR_ACTIVATE: {", "case IDC_MGR_DEDUPE: {");
    TEST_CHECK(u29::Count(mgr, "ActivateSelectedUserModel(dlg, st);") == 2 &&
                   dblclk.find("ActivateSelectedUserModel(dlg, st);") != std::string::npos &&
                   btn.find("ActivateSelectedUserModel(dlg, st);") != std::string::npos,
               "261129 A: double-click and the button are the ONLY two callers, each "
               "delegating to the same body");
    const char* kBindingStatements[] = {
        "SetUserModelId(", "SetEngineTypeName(", "SetEngineType(",
        "SetUserModelDisplayStem(", "SaveToFile()", "WriteRegistryLoud(",
        "registry_changed = true"};
    bool arms_clean = true;
    for (const std::string& arm : {dblclk, btn}) {
        for (const char* stmt : kBindingStatements) {
            if (arm.find(stmt) != std::string::npos) arms_clean = false;
        }
        if (arm.find("ActivateSelectedUserModel(dlg, st);") == std::string::npos) {
            arms_clean = false;
        }
    }
    TEST_CHECK(arms_clean,
               "261129 A: neither entry-point arm carries its own binding, engine or "
               "registry statement (button == double-click by construction)");

    // (b) The residency mutation is gone from the whole TU: the eviction field
    //     is only READ for the row label, never assigned, and the toggle's
    //     diag code is retired.
    TEST_CHECK(mgr.find("resource.eviction = ") == std::string::npos,
               "261129 B: no eviction-policy assignment survives in the manager TU");
    TEST_CHECK(u29::Count(mgr, "m->resource.eviction") == 1,
               "261129 B: the eviction field is read exactly once (the row-label "
               "suffix), so nothing else can mutate it here");
    TEST_CHECK(mgr.find("UI/GgufManager/020") == std::string::npos,
               "261129 B: the retired policy-toggle diag line is absent");
    TEST_CHECK(mgr.find("IDC_MGR_POLICY") == std::string::npos &&
                   mgr.find("GgufManagerTogglePolicy") == std::string::npos,
               "261129 B: the toggle control id and caption id are fully retired from "
               "the manager TU");

    // (c) Selection gate: the activate button rides the same enable predicate
    //     as Rename/Delete (the existing disabled state for no selection).
    const std::string sync = u29::Slice(
        mgr, "void SyncManagerActionButtons(HWND dlg, ManagerDialogState* st) {",
        "// REQ-048 R2-D: registry persistence");
    TEST_CHECK(!sync.empty() &&
                   u29::Count(sync, "::GetDlgItem(dlg, IDC_MGR_ACTIVATE)") == 1 &&
                   sync.find("::EnableWindow(pb, SelectedUserIndex(dlg, st) >= 0 ? TRUE : FALSE);") !=
                       std::string::npos,
               "261129 C: the activate button is enabled only while a user row is "
               "selected (same gate as the rename/delete pair)");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261129 activation equivalence" << std::endl;
    } else {
        std::cout << "[FAIL] 261129 activation equivalence: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// ---- (d): template slot + caption wiring ----------------------------------

void TestActivationCaptionAndTemplate() {
    std::cout << "[RUN] Testing 261129 model-activate caption + template slot..." << std::endl;
    const int failures_before = g_failed_count;

    const UiLocale initial = I18n::GetCurrentLocale();

    // The slot kept its ordinal: the neighbours are unchanged, so no
    // pre-existing StringId shifted (the EnumCount / tail-adjacency pins and
    // every positional aggregate stay aligned). The volatile witnesses keep
    // the comparisons runtime-evaluated (a folded constant trips C4127 — the
    // 261123 i18n-pin precedent).
    volatile int activate_ordinal = static_cast<int>(StringId::GgufManagerActivateModel);
    volatile int evict_ordinal = static_cast<int>(StringId::GgufPolicyEvict);
    volatile int duplicate_ordinal = static_cast<int>(StringId::GgufDuplicateWarning);
    TEST_CHECK(activate_ordinal == evict_ordinal + 1,
               "261129 D: the id holds the old toggle ordinal (directly after "
               "GgufPolicyEvict) - an in-place rename, not an append");
    TEST_CHECK(duplicate_ordinal == activate_ordinal + 1,
               "261129 D: the following id (GgufDuplicateWarning) is unshifted");

    // Korean carries the authored caption; every authored locale resolves the
    // string non-empty (the shared EnumCount completeness loop already fails a
    // table that drops the field, this is the targeted witness).
    I18n::SetLocale(UiLocale::Korean);
    TEST_CHECK(I18n::Get(StringId::GgufManagerActivateModel) == L"모델 설정",
               "261129 D: the Korean action-button caption is '모델 설정'");
    for (const UiLocaleEntry& entry : GetSupportedUiLocales()) {
        I18n::SetLocale(entry.locale);
        TEST_CHECK(!I18n::Get(StringId::GgufManagerActivateModel).empty(),
                   "261129 D: the activate caption resolves non-empty in every "
                   "authored locale");
    }
    I18n::SetLocale(initial); // suite-state hygiene

    // The retired residency caption is gone from every table and from the
    // whole production tree (only historical session docs may still name it).
    std::string i18n;
    u29::ReadSrc(L"src\\i18n.hpp", i18n);
    std::string i18n_tables_src;
    u29::ReadSrc(L"src\\i18n_tables.cpp", i18n_tables_src);
    TEST_CHECK(!i18n.empty() && !i18n_tables_src.empty() &&
                   u29::Count(i18n, "X(gguf_manager_activate_model)") == 1 &&
                   u29::Count(i18n, "gguf_manager_activate_model") == 1 &&
                   u29::Count(i18n_tables_src, "    .gguf_manager_activate_model = ") == 88 &&
                   u29::Count(i18n_tables_src, "gguf_manager_activate_model") == 89 &&
                   i18n.find("gguf_manager_toggle_policy") == std::string::npos &&
                   i18n_tables_src.find("gguf_manager_toggle_policy") == std::string::npos,
               "261129 D: src/i18n.hpp + src/i18n_tables.cpp carry 90 activate-field references "
               "(1 X-macro row in hpp + 88 designated table rows + 1 Get() mapping in the "
               "generated TU; the English aggregate is positional by design) and zero toggle "
               "references");
    std::string i18n_hpp;
    u29::ReadSrc(L"src\\i18n.hpp", i18n_hpp);
    TEST_CHECK(!i18n_hpp.empty() &&
                   u29::Count(i18n_hpp, "GgufManagerActivateModel,") == 1 &&
                   i18n_hpp.find("GgufManagerTogglePolicy") == std::string::npos,
               "261129 D: exactly one StringId slot carries the activate name");

    // Template byte-walk: id 4106 keeps its geometry and now emits the new
    // caption (the req048_r2 (c) precedent, isolated to the one slot).
    {
        using namespace req048_detail;
        const UiLocale tpl_locale = I18n::GetCurrentLocale();
        I18n::SetLocale(UiLocale::Korean);
        TemplateBuilder tb;
        tb.Begin(L"probe", 284, 112, /*itemCount=*/8);
        BuildGgufManagerTemplate(tb);
        const BYTE* base = reinterpret_cast<const BYTE*>(tb.Get());
        TEST_CHECK(base != nullptr, "261129 D: manager template buffer non-null");
        if (base) {
            const WORD cdit = ReadWord(base, 8);
            size_t off = 18;   // header: style(4) exstyle(4) cdit(2) x y cx cy
            off += 2;          // menu
            off += 2;          // windowClass
            off += 2 * (1 + std::wstring(L"probe").size());
            off += 2;          // pointsize
            off += 2 * (1 + std::wstring(L"Segoe UI").size());
            WORD found_id = 0;
            short gx = 0, gy = 0, gcx = 0, gcy = 0;
            std::wstring gtitle;
            bool walk_ok = cdit == 8;
            for (WORD i = 0; i < cdit && walk_ok; ++i) {
                off += (4 - off % 4) % 4;
                const WORD id = ReadWord(base, off + 16);
                size_t toff = off + 22; // fixed part 18 + class array 4
                const std::wstring title = ReadString(base, &toff);
                if (id == 4106) {
                    found_id = id;
                    gx = static_cast<short>(ReadWord(base, off + 8));
                    gy = static_cast<short>(ReadWord(base, off + 10));
                    gcx = static_cast<short>(ReadWord(base, off + 12));
                    gcy = static_cast<short>(ReadWord(base, off + 14));
                    gtitle = title;
                }
                off = toff + 2; // creation-data count WORD
            }
            TEST_CHECK(walk_ok && found_id == 4106,
                       "261129 D: the 8-item template still carries slot id 4106");
            TEST_CHECK(gx == 144 && gy == 86 && gcx == 62 && gcy == 13,
                       "261129 D: slot 4106 keeps the same position and size "
                       "(144,86,62,13 DLU) — a label/handler swap, not a relayout");
            TEST_CHECK(gtitle == I18n::Get(StringId::GgufManagerActivateModel) &&
                           gtitle == L"모델 설정",
                       "261129 D: slot 4106 emits the 모델 설정 caption");
        }
        I18n::SetLocale(tpl_locale); // suite-state hygiene
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261129 activate caption + template slot" << std::endl;
    } else {
        std::cout << "[FAIL] 261129 activate caption + template slot: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// ---- (e): headless GDI label fit for the repurposed slot ------------------
// The button keeps the old slot's 62 DLU width while the caption changed, so
// the new string must be measured, not assumed (the 261122_0001 B-U3
// TestOpenAiLabelFits precedent: a memory DC + the template's own 9 pt
// "Segoe UI", DLU = px*4/tmAveCharWidth, button budget = width - 8 DLU).
// No window is created (AGENTS.md §10 zero-screen-intrusion).
void TestActivationLabelFit() {
    std::cout << "[RUN] Testing 261129 model-activate label fit (89 locales, GDI)..."
              << std::endl;
    const int failures_before = g_failed_count;

    const UiLocale initial = I18n::GetCurrentLocale();

    HDC screen = ::GetDC(nullptr);
    TEST_CHECK(screen != nullptr, "261129 E: a screen DC is available for the font measure");
    if (!screen) return;
    const int px = -::MulDiv(9, ::GetDeviceCaps(screen, LOGPIXELSY), 72);
    HFONT font = ::CreateFontW(px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                               CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    HDC dc = font ? ::CreateCompatibleDC(screen) : nullptr;
    TEST_CHECK(font != nullptr && dc != nullptr,
               "261129 E: the 9pt Segoe UI dialog font + memory DC are created");
    if (!dc || !font) {
        if (dc) ::DeleteDC(dc);
        if (font) ::DeleteObject(font);
        ::ReleaseDC(nullptr, screen);
        I18n::SetLocale(initial);
        return;
    }
    HGDIOBJ old_font = ::SelectObject(dc, font);
    TEXTMETRICW tm{};
    ::GetTextMetricsW(dc, &tm);
    const int base_x = tm.tmAveCharWidth;
    TEST_CHECK(base_x > 0, "261129 E: the dialog font reports a positive average char width");

    // The slot's pinned geometry (the (c) byte-walk above) + the button budget.
    constexpr int kSlotCx = 62;         // DLU, the IDC_MGR_ACTIVATE slot in
                                        // BuildGgufManagerTemplate
    constexpr int kBudget = kSlotCx - 8; // B-U3 button rule
    int widest_dlu = 0;
    std::string widest_locale;
    bool all_fit = true;
    bool any_empty = false;
    for (const UiLocaleEntry& entry : GetSupportedUiLocales()) {
        I18n::SetLocale(entry.locale);
        const std::wstring caption = I18n::Get(StringId::GgufManagerActivateModel);
        if (caption.empty()) {
            any_empty = true;
            continue;
        }
        SIZE sz{};
        int dlu = 1 << 20; // a measure failure must never read as "fits"
        if (::GetTextExtentPoint32W(dc, caption.c_str(),
                                    static_cast<int>(caption.size()), &sz)) {
            dlu = static_cast<int>((sz.cx * 4 + base_x - 1) / base_x);
        }
        if (dlu > widest_dlu) {
            widest_dlu = dlu;
            widest_locale = I18n::LocaleToString(entry.locale);
        }
        if (dlu > kBudget) all_fit = false;
    }
    ::SelectObject(dc, old_font);
    ::DeleteDC(dc);
    ::DeleteObject(font);
    ::ReleaseDC(nullptr, screen);
    I18n::SetLocale(initial); // suite-state hygiene

    TEST_CHECK(!any_empty,
               "261129 E: no authored locale yields an empty activate caption");
    std::cout << "[NOTE] 261129 E: widest activate caption = " << widest_dlu
              << " DLU (" << widest_locale << "), button budget " << kBudget
              << " DLU" << std::endl;
    TEST_CHECK(all_fit,
               "261129 E: every locale's activate caption fits the 62 DLU slot "
               "(button budget 54 DLU; widest was " +
                   std::to_string(widest_dlu) + " DLU)");
    // The slot stays inside the shell and clear of the Close button (x 212).
    // volatile witness: a folded constant comparison trips C4127.
    volatile int slot_right = 144 + kSlotCx;
    TEST_CHECK(slot_right <= 212,
               "261129 E: the slot does not overlap the Close button's x=212");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261129 activate label fit" << std::endl;
    } else {
        std::cout << "[FAIL] 261129 activate label fit: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// ---- (f): the activation's persistence contract, exercised for real -------

void TestActivationPersistenceRoundTrip() {
    std::cout << "[RUN] Testing 261129 activation persistence round trip..." << std::endl;
    const int failures_before = g_failed_count;

    // R1-10 (review round 1): never delete a path this run did not create.
    // Mint a unique name (pid + tick + attempt) and let create_directories
    // FAIL if it somehow already exists (an existing dir makes it return
    // false, not an error) — retry with a fresh name instead of clearing the
    // collision. R2-10 keeps that guarantee while making the cleanup
    // scope-exit safe: `created` is the ownership flag, ONLY true for a
    // directory THIS call made, and the single purge body below runs both from
    // the explicit end-of-suite call and from the RAII guard's destructor, so
    // a throw between minting and the end cannot leave the owned tree behind.
    // R2-09: an unresolvable temp root or an exhausted collision budget is a
    // FAILED check, not an uncounted SKIP (a silent skip would let the suite
    // go green while this contract is never exercised).
    std::error_code ec;
    const std::filesystem::path tmp_root =
        std::filesystem::temp_directory_path(ec);
    TEST_CHECK(!ec,
               "261129 F R2-09: temp_directory_path resolved (the persistence "
               "round trip cannot be silently skipped)");
    std::filesystem::path base;
    bool created = false;
    bool purged = false;
    if (!ec) {
        for (int attempt = 0; attempt < 64 && !created; ++attempt) {
            const std::string unique =
                "emebalachat_261129_activation_" +
                std::to_string(::GetCurrentProcessId()) + "_" +
                std::to_string(::GetTickCount64()) + "_" +
                std::to_string(attempt);
            std::error_code mk;
            base = tmp_root / unique;
            created = std::filesystem::create_directories(base, mk) && !mk;
        }
    }
    // R2-08: the remove_all error code is reported, never discarded. The
    // no-throw overload keeps the destructor safe.
    auto purge_owned_temp = [&]() {
        if (!created || purged) {
            return; // owned-only: nothing this run created, nothing removed
        }
        purged = true;
        std::error_code ce;
        std::filesystem::remove_all(base, ce);
        if (ce) {
            std::cout << "[NOTE] 261129 F: owned temp cleanup FAILED, error "
                      << ce.value() << " (" << ce.message() << ") on "
                      << base.string() << std::endl;
        }
        TEST_CHECK(!ce,
                   "261129 F R2-08: remove_all on the owned temp dir reported "
                   "no error (residue would be visible under %TEMP%)");
    };
    struct OwnedTempGuard {
        decltype(purge_owned_temp)& purge;
        ~OwnedTempGuard() { purge(); }
    } purge_guard{purge_owned_temp};
    TEST_CHECK(created,
               "261129 F R2-09: a unique temp dir was minted for the round trip "
               "(collision budget exhausted = failure, never a cleared "
               "pre-existing path)");
    if (created) {
        const std::filesystem::path cfg_path = base / "config.json";

        // The helper's config half, driven through the linked authority: the
        // model pin + engine token must both reach disk (the app seam and the
        // host read them live, so a switch takes effect on the next
        // translation).
        {
            AppConfig cfg;
            cfg.SetUserModelId("probe-model");
            cfg.SetEngineTypeName("user_gguf");
            TEST_CHECK(cfg.GetSnapshot().user_model_id == "probe-model" &&
                           cfg.GetSnapshot().engine_type == "user_gguf",
                       "261129 F: the locked verbs move both binding fields in memory");
            TEST_CHECK(cfg.SaveToFile(cfg_path),
                       "261129 F: the activation persists through SaveToFile");
            AppConfig reloaded;
            TEST_CHECK(reloaded.LoadFromFile(cfg_path),
                       "261129 F: the saved config reloads");
            TEST_CHECK(reloaded.GetSnapshot().user_model_id == "probe-model" &&
                           reloaded.GetSnapshot().engine_type == "user_gguf",
                       "261129 F: the user_model_id + user_gguf token survive the round "
                       "trip (the durability the manager switch relies on)");
        }
    }

    // R1-10 / R2-10: owned cleanup runs BEFORE the summary so a cleanup error
    // (R2-08) is counted in this suite's own verdict, and the purge is
    // idempotent — the OwnedTempGuard destructor above is the scope-exit
    // backstop for any throw between minting and here. Only the directory THIS
    // run created is ever removed; a collision was retried, never cleared.
    purge_owned_temp();
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261129 activation persistence round trip" << std::endl;
    } else {
        std::cout << "[FAIL] 261129 activation persistence round trip: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

void RegisterTests() {
    TestActivationSingleBody();
    TestActivationCaptionAndTemplate();
    TestActivationLabelFit();
    TestActivationPersistenceRoundTrip();
}

} // namespace urgent_261129_tests
