// ---------------------------------------------------------------------------
// 261128_0001 (v0.10.11) — the REMAINING-DIALOG CHROME unit's suite.
//
// The settings-tray unit (tests/261128_settings_tray_chrome_tests.inc) wired
// the hub + tray; the core-dialog unit (tests/261128_core_dialog_chrome_
// tests.inc) wired the palette + OpenAI settings + GGUF manager. THIS unit
// finishes every remaining native dialog — the engine-host settings modal
// (src/ui/engine_host_settings_window.cpp), the add-user-language modal
// (src/ui/user_language_dialog.cpp), the user-language manager modal
// (src/ui/user_language_manager_dialog.cpp), the model-download modal
// (src/ui/model_download_dialog.cpp) and the modeless translation editor
// (src/ui/translation_editor_window.cpp) — and proves, mechanically:
//
//   A. Per-dialog chrome pins — each file includes window_chrome.hpp; paints
//      from the ACTIVE theme tokens through ApplyDialogDarkChrome +
//      ApplyDarkExplorerThemeTree; routes all five WM_CTLCOLOR* messages
//      through its own DarkDialogBrushes::HandleCtlColor holder (the holder
//      itself lives in a file-scope function-static, one per proc); and
//      releases that holder on WM_DESTROY. Zero OWNERDRAW anywhere (native
//      controls keep v6 UIE/IME). Every proc owns its OWN holder: the
//      manager nests the add dialog as a modal child (separate TU, separate
//      holder), and each holder's Reset must never touch another surface's
//      brushes.
//
//   B. Ordering pins — chrome runs AFTER the runtime controls exist (the
//      manager's CRUD row, the editor's three RichEdit50W panes + buttons),
//      so the DarkMode_Explorer tree walk covers them.
//
//   C. Security/state-machine pins — the model-download dialog's pinned
//      hash-mismatch notice (theme danger_ink on IDC_MD_BODY under
//      hash_failed, 261227 P1-15 replacing the legacy #B91C1C) and its
//      COLOR_BTNFACE fail-soft fallback survive; the V10F/BUG-10 cancel
//      state machine, the runtime msctls_progress32 (261227 P0-06), the
//      Progress [Cancel] slot, the engine-host warmup mapping, the
//      add-dialog derivation, the manager's probe poll and the editor's
//      paste single-flight/HWND-recycling guards are untouched.
//
//   D. Live behavior — an UNSET DarkDialogBrushes holder reflects nullptr
//      from HandleCtlColor on every message, so a proc whose chrome never
//      ran keeps the exact historical default rendering. No window is
//      created.
//
// Fixtures: repository files only (A/B/C); process-local GDI brushes (D).
// ---------------------------------------------------------------------------

namespace {

// Uniquely named so this .inc never collides with the settings-tray suite's
// ReadRepoText/RegionBetween or the core-dialog suite's CdcReadText/CdcRegion
// (all .inc files share one TU).
std::string RdcReadText(const wchar_t* rel) {
    const std::filesystem::path path = ResolveRepoFile(rel);
    if (path.empty()) {
        return std::string();
    }
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

// The region between `begin_marker` and end_marker (first occurrence of each
// after the begin), or an empty string when a marker is missing.
std::string RdcRegion(const std::string& text, const char* begin_marker,
                      const char* end_marker) {
    const std::size_t begin = text.find(begin_marker);
    if (begin == std::string::npos) {
        return std::string();
    }
    const std::size_t end =
        text.find(end_marker, begin + std::char_traits<char>::length(begin_marker));
    if (end == std::string::npos) {
        return std::string();
    }
    return text.substr(begin, end - begin);
}

// The five CTLCOLOR reflections every wired dialog proc must route.
bool RdcAllCtlColorMessages(const std::string& region) {
    for (const char* msg : {"WM_CTLCOLORDLG", "WM_CTLCOLORSTATIC",
                            "WM_CTLCOLORBTN", "WM_CTLCOLOREDIT",
                            "WM_CTLCOLORLISTBOX"}) {
        if (region.find(msg) == std::string::npos) {
            return false;
        }
    }
    return true;
}

} // namespace

void TestRemainingDialogChrome() {
    std::cout << "[RUN] Testing 261128_0001 remaining-dialog chrome wiring..."
              << std::endl;
    const int failures_before = g_failed_count;

    namespace chrome = emebalachat::ui::chrome;

    const std::string ehs = RdcReadText(L"src\\ui\\engine_host_settings_window.cpp");
    const std::string uld = RdcReadText(L"src\\ui\\user_language_dialog.cpp");
    const std::string ulm = RdcReadText(L"src\\ui\\user_language_manager_dialog.cpp");
    const std::string md = RdcReadText(L"src\\ui\\model_download_dialog.cpp");
    const std::string ed = RdcReadText(L"src\\ui\\translation_editor_window.cpp");
    TEST_CHECK(!uld.empty(),
               "261128 rdc: user_language_dialog.cpp resolves via "
               "ResolveRepoFile");
    TEST_CHECK(!ulm.empty(),
               "261128 rdc: user_language_manager_dialog.cpp resolves via "
               "ResolveRepoFile");
    TEST_CHECK(!md.empty(),
               "261128 rdc: model_download_dialog.cpp resolves via "
               "ResolveRepoFile");
    TEST_CHECK(!ed.empty(),
               "261128 rdc: translation_editor_window.cpp resolves via "
               "ResolveRepoFile");

    // ---- A1. Engine-host settings: RETIRED (261226_0001 T1-IA) -------------
    // The REQ-060 modal left the build, so its chrome assertions are gone with
    // it. The retirement is pinned instead: the file must not resolve inside
    // src/ any more, so a re-added includer cannot silently rejoin the count
    // pins in the chrome-foundation suite.
    TEST_CHECK(RdcReadText(L"src\\ui\\engine_host_settings_window.cpp").empty(),
               "261128 rdc: the retired engine-host modal no longer exists under "
               "src/ui (261226_0001 T1-IA)");

    // ---- A2. Add-user-language modal (single, nests under the manager) ----

    TEST_CHECK(uld.find("window_chrome.hpp") != std::string::npos,
               "261128 rdc: the add-language dialog includes window_chrome.hpp");
    TEST_CHECK(uld.find("UldGdiColor(") != std::string::npos,
               "261128 rdc: the add-language dialog owns the GDI converter");
    TEST_CHECK(uld.find("static ui::chrome::DarkDialogBrushes brushes") !=
                   std::string::npos,
               "261128 rdc: the add-language brush set lives in a "
               "function-static holder (independent of the manager's)");
    {
        const std::string region =
            RdcRegion(uld, "INT_PTR CALLBACK UserLanguageDialogProc(", "\n}\n");
        TEST_CHECK(!region.empty(),
                   "261128 rdc: UserLanguageDialogProc region located");
        TEST_CHECK(region.find("ApplyUldChrome(dlg);") != std::string::npos,
                   "261128 rdc: the add-language proc applies its own chrome");
        TEST_CHECK(RdcAllCtlColorMessages(region),
                   "261128 rdc: the add-language dialog handles all five "
                   "WM_CTLCOLOR* messages");
        TEST_CHECK(region.find("UldDarkBrushes().HandleCtlColor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp))") !=
                       std::string::npos,
                   "261128 rdc: add-language CTLCOLOR routes through its own "
                   "HandleCtlColor holder");
        TEST_CHECK(region.find("UldDarkBrushes().Reset();") != std::string::npos,
                   "261128 rdc: the add-language brush set is released on "
                   "WM_DESTROY (never the manager's)");
    }

    // ---- A3. User-language manager (nests the add dialog) ------------------

    TEST_CHECK(ulm.find("window_chrome.hpp") != std::string::npos,
               "261128 rdc: the manager dialog includes window_chrome.hpp");
    TEST_CHECK(ulm.find("UlmGdiColor(") != std::string::npos,
               "261128 rdc: the manager dialog owns the GDI converter");
    TEST_CHECK(ulm.find("static ui::chrome::DarkDialogBrushes brushes") !=
                   std::string::npos,
               "261128 rdc: the manager brush set lives in a function-"
               "static holder (independent of the nested add dialog's)");
    {
        const std::string region = RdcRegion(
            ulm, "INT_PTR CALLBACK UserLanguageManagerDialogProc(", "\n}\n");
        TEST_CHECK(!region.empty(),
                   "261128 rdc: UserLanguageManagerDialogProc region located");
        TEST_CHECK(region.find("ApplyUlmChrome(dlg);") != std::string::npos,
                   "261128 rdc: the manager proc applies its own chrome");
        TEST_CHECK(RdcAllCtlColorMessages(region),
                   "261128 rdc: the manager dialog handles all five "
                   "WM_CTLCOLOR* messages");
        TEST_CHECK(region.find("UlmDarkBrushes().HandleCtlColor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp))") !=
                       std::string::npos,
                   "261128 rdc: manager CTLCOLOR routes through its own "
                   "HandleCtlColor holder");
        TEST_CHECK(region.find("UlmDarkBrushes().Reset();") != std::string::npos,
                   "261128 rdc: the manager brush set is released on "
                   "WM_DESTROY (never the nested add dialog's)");
        // Ordering: chrome AFTER the runtime CRUD row exists.
        const std::size_t crud = region.find("CreateCrudButtons(dlg);");
        const std::size_t chrome_at = region.find("ApplyUlmChrome(dlg);");
        TEST_CHECK(crud != std::string::npos && chrome_at != std::string::npos &&
                       chrome_at > crud,
                   "261128 rdc: manager chrome runs AFTER CreateCrudButtons "
                   "(the runtime buttons join the tree walk)");
    }

    // ---- A4. Model-download modal (pinned red slice + fail-soft fallback) ---

    TEST_CHECK(md.find("window_chrome.hpp") != std::string::npos,
               "261128 rdc: the download dialog includes window_chrome.hpp");
    TEST_CHECK(md.find("MdGdiColor(") != std::string::npos,
               "261128 rdc: the download dialog owns the GDI converter");
    TEST_CHECK(md.find("static ui::chrome::DarkDialogBrushes brushes") !=
                   std::string::npos,
               "261128 rdc: the download brush set lives in a function-"
               "static holder");
    {
        const std::string region =
            RdcRegion(md, "INT_PTR CALLBACK ModelDownloadProc(", "\n}\n");
        TEST_CHECK(!region.empty(), "261128 rdc: ModelDownloadProc region located");
        TEST_CHECK(region.find("ApplyMdChrome(dlg);") != std::string::npos,
                   "261128 rdc: the download proc applies its own chrome");
        TEST_CHECK(RdcAllCtlColorMessages(region),
                   "261128 rdc: the download dialog handles all five "
                   "WM_CTLCOLOR* messages");
        TEST_CHECK(region.find("MdDarkBrushes().HandleCtlColor(msg, hdc, reinterpret_cast<HWND>(lParam))") !=
                       std::string::npos,
                   "261128 rdc: download CTLCOLOR routes through its own "
                   "HandleCtlColor holder");
        TEST_CHECK(region.find("MdDarkBrushes().Reset();") != std::string::npos,
                   "261128 rdc: the download brush set is released on "
                   "WM_DESTROY (every exit arm)");
        // The pinned security/state slice survives (261227 P1-15: the legacy
        // #B91C1C literal became the theme's AA danger_ink token).
        TEST_CHECK(region.find("IDC_MD_BODY") != std::string::npos &&
                       region.find("hash_failed") != std::string::npos &&
                       region.find("MdGdiColor(ui::GetActiveTheme().danger_ink)") !=
                           std::string::npos,
                   "261128 rdc: the theme danger_ink hash-mismatch notice slice "
                   "is preserved (261227 P1-15)");
        // Fail-soft: no brush -> the historical COLOR_BTNFACE default.
        TEST_CHECK(region.find("GetSysColorBrush(COLOR_BTNFACE)") != std::string::npos,
                   "261128 rdc: the download dialog keeps the COLOR_BTNFACE "
                   "fallback when the holder has no brush");
    }

    // ---- A5. Translation editor (modeless, runtime RichEdit50W panes) ------

    TEST_CHECK(ed.find("window_chrome.hpp") != std::string::npos,
               "261128 rdc: the editor includes window_chrome.hpp");
    TEST_CHECK(ed.find("EditorGdiColor(") != std::string::npos,
               "261128 rdc: the editor owns the GDI converter");
    TEST_CHECK(ed.find("static ui::chrome::DarkDialogBrushes brushes") !=
                   std::string::npos,
               "261128 rdc: the editor brush set lives in a function-"
               "static holder (single-instance modeless)");
    {
        const std::string region =
            RdcRegion(ed, "INT_PTR CALLBACK EditorDialogProc(", "\n}\n");
        TEST_CHECK(!region.empty(), "261128 rdc: EditorDialogProc region located");
        TEST_CHECK(region.find("ApplyEditorChrome(dlg);") != std::string::npos,
                   "261128 rdc: the editor applies its own chrome");
        TEST_CHECK(RdcAllCtlColorMessages(region),
                   "261128 rdc: the editor handles all five WM_CTLCOLOR* "
                   "messages");
        TEST_CHECK(region.find("EditorDarkBrushes().HandleCtlColor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp))") !=
                       std::string::npos,
                   "261128 rdc: editor CTLCOLOR routes through its own "
                   "HandleCtlColor holder");
        TEST_CHECK(region.find("EditorDarkBrushes().Reset();") != std::string::npos,
                   "261128 rdc: the editor brush set is released on WM_DESTROY");
        // Ordering: chrome AFTER the runtime panes + buttons exist.
        const std::size_t panes = region.find("FillPanes(*st);");
        const std::size_t chrome_at = region.find("ApplyEditorChrome(dlg);");
        TEST_CHECK(panes != std::string::npos && chrome_at != std::string::npos &&
                       chrome_at > panes,
                   "261128 rdc: editor chrome runs AFTER the runtime panes/"
                   "buttons exist (they join the tree walk)");
    }

    // Zero owner draw across the whole unit (native controls keep v6 IME/UIA).
    for (const std::pair<const char* const, const std::string*> file :
         {std::make_pair("engine-host", &ehs), std::make_pair("add-language", &uld),
          std::make_pair("manager", &ulm), std::make_pair("download", &md),
          std::make_pair("editor", &ed)}) {
        TEST_CHECK(file.second->find("OWNERDRAW") == std::string::npos,
                   std::string("261128 rdc: ") + file.first +
                       " has zero owner draw (native controls keep v6 IME/UIA)");
    }

    // ---- C. Unchanged-behavior pins ---------------------------------------

    // 261226_0001 T1-IA: the engine-host modal is retired, so its template and
    // mapping markers are gone with the file. The warmup combo's own mapping is
    // covered by the hub suites.

    // Add-language: the derivation + refusal fold + frozen template.
    for (const char* marker :
         {"DeriveUserLanguageCandidate(", "FoldUserLanguageAddResult(",
          "BuildUserLanguageNameRefusal(", "kIdNativeEdit", "kIdRefusal",
          "HasUserLanguagesForwardCompatCarrier()"}) {
        TEST_CHECK(uld.find(marker) != std::string::npos,
                   std::string("261128 rdc: add-language logic marker "
                               "unchanged: ") + marker);
    }

    // Manager: the probe fold, the in-flight poll, the CRUD pair.
    for (const char* marker :
         {"FoldUserLanguageManagerRows(", "FoldUserLanguageManagerVerbResult(",
          "StartInFlightPoll(", "PollInFlight(", "CreateCrudButtons(",
          "PlanUserLanguageRemoval(", "kIdAdd = 4711", "kIdDelete = 4712"}) {
        TEST_CHECK(ulm.find(marker) != std::string::npos,
                   std::string("261128 rdc: manager logic marker unchanged: ") +
                       marker);
    }

    // Download: the V10F/BUG-10 cancel state machine + the frozen 7-item
    // template (261227 P0-06: IDC_MD_PROGRESS left the template and is
    // created at runtime as a real msctls_progress32).
    for (const char* marker :
         {"MdRequestCancel(", "AbortActiveModelDownload(", "kMdMsgProgress",
          "kMdMsgPhase", "kMdMsgDone", "MdPhase::Cancelling",
          "st->worker.joinable()", "tb.Begin(title, 240, 104, /*itemCount=*/7);"}) {
        TEST_CHECK(md.find(marker) != std::string::npos,
                   std::string("261128 rdc: download state-machine/template "
                               "marker unchanged: ") + marker);
    }

    // 261227 P0-06: the progress bar is a real PROGRESS_CLASSW created at
    // runtime through MapDialogRect (the template only emits predefined class
    // ordinals; 0x0083 was LISTBOX, so PBM_* were silently ignored), created
    // BEFORE ApplyMdChrome styles the tree.
    {
        const std::size_t map_at = md.find("MapDialogRect(dlg, &progress_rc)");
        const std::size_t create_at = md.find("PROGRESS_CLASSW");
        const std::size_t chrome_at = md.find("ApplyMdChrome(dlg);");
        TEST_CHECK(map_at != std::string::npos && create_at != std::string::npos &&
                       chrome_at != std::string::npos && map_at < create_at &&
                       create_at < chrome_at,
                   "261128 rdc: the real progress control is created via "
                   "MapDialogRect + PROGRESS_CLASSW before ApplyMdChrome "
                   "(261227 P0-06)");
        TEST_CHECK(md.find("0x0083 /*msctls_progress32*/") == std::string::npos &&
                       md.find("tb.AddItem(WS_CHILD") == std::string::npos,
                   "261128 rdc: the template no longer emits the LISTBOX "
                   "0x0083 ordinal (or any raw-style item) for the progress "
                   "bar (261227 P0-06)");
        TEST_CHECK(md.find("IDC_MD_PROGRESS") != std::string::npos &&
                       md.find("PBM_SETPOS") != std::string::npos &&
                       md.find("PBM_SETRANGE") != std::string::npos,
                   "261128 rdc: IDC_MD_PROGRESS stays the id for every PBM_* "
                   "sender (261227 P0-06)");
    }

    // 261227 P1-15: Progress exposes a visible [Cancel] action on the shared
    // cancel route, and IDC_MD_DOWNLOAD cannot re-enter worker.join() while a
    // transfer is live.
    TEST_CHECK(md.find("MdApplyLaterLabel(") != std::string::npos &&
                   md.find("StringId::UpdateDlCancel") != std::string::npos &&
                   md.find("phase == MdPhase::Consent || phase == MdPhase::Progress") !=
                       std::string::npos,
               "261128 rdc: Progress keeps the secondary button visible as a "
               "[Cancel] label on the single cancel route (261227 P1-15)");
    {
        const std::size_t download = md.find("if (id == IDC_MD_DOWNLOAD) {");
        const std::size_t progress_guard =
            download == std::string::npos
                ? std::string::npos
                : md.find("if (st->phase == MdPhase::Progress) {", download);
        const std::size_t join =
            download == std::string::npos
                ? std::string::npos
                : md.find("if (st->worker.joinable())", download);
        TEST_CHECK(progress_guard != std::string::npos &&
                       join != std::string::npos && progress_guard < join,
                   "261128 rdc: IDC_MD_DOWNLOAD refuses re-entry during "
                   "Progress before the worker join (261227 P1-15)");
    }

    // Editor: the layout plan, the async delivery seam, the paste guards.
    // 261228 FINAL-P0-02: the layout pipeline is now DIP-first — the client
    // rect is converted via ClientPixelsToDips before PlanEditorCards, and
    // MoveEditorControls applies ScalePlanRect uniformly.
    for (const char* marker :
         {"ClientPixelsToDips(", "PlanEditorCards(", "kMsgResultReady", "PasteAndRestore(",
          "apply_in_progress", "IsSameWindowForInjection(",
          "RestorerFallback", "CreateDialogIndirectParamW"}) {
        TEST_CHECK(ed.find(marker) != std::string::npos,
                   std::string("261128 rdc: editor logic marker unchanged: ") +
                       marker);
    }

    // ---- D. Live behavior: an unset holder is fully fail-soft --------------

    {
        chrome::DarkDialogBrushes unset;
        bool all_null = true;
        for (UINT m : {WM_CTLCOLORDLG, WM_CTLCOLORSTATIC, WM_CTLCOLORBTN,
                       WM_CTLCOLOREDIT, WM_CTLCOLORLISTBOX}) {
            all_null = all_null && unset.HandleCtlColor(m, nullptr) == nullptr;
        }
        TEST_CHECK(all_null,
                   "261128 rdc: an UNSET holder reflects nullptr on every "
                   "WM_CTLCOLOR* (each proc falls back to default rendering)");
        unset.Reset(); // no-op, but the contract allows it on any state
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261128_0001 remaining-dialog chrome tests completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261128_0001 remaining-dialog chrome tests: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
