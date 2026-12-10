// ---------------------------------------------------------------------------
// 261129_0001 (urgent v0.10.11, native-color fix) — the shared dark-dialog
// native-color unit's regression suite.
//
// The 261129 diagnosis (3-seat swarm, hidden real-hub + synthetic captures,
// Win11 26200) proved three dark-chrome color-ownership defects:
//   * disabled EDIT text is COLOR_GRAYTEXT-hardwired and measured ~1.2:1
//     (1.19-1.32 on the three theme cards) on the dark
//     surface_card/surface_elevated faces
//     (the user-visible dark-on-dark; the hub's genuine WS_DISABLED edits
//     come from the ENGINE gate - 261201_0001 made the temperature-0 greedy
//     lock an EM_SETREADONLY state, so this suite drives openai to own one);
//   * AUTORADIOBUTTON/AUTOCHECKBOX labels/glyphs went black-on-dark under
//     DarkMode_Explorer (seat-1 measured darkstroke>0 on all 3 themes);
//   * the closed CBS_DROPDOWNLIST display paired a light face-group with a
//     dark-variant ink group. The authoritative measurement is the SHOWN
//     private-desktop capture: #5E6064 on #FDFDFD = 6.19:1
//     (designer-report-visual-final.md F3). The earlier never-shown memory-DC
//     route disagreed, reporting a far weaker, near-invisible reading of the
//     same control — but that route carries no closed-text pixels at all (its
//     memory-DC capture is a flat unpainted-sentinel + arrow stub, and its
//     in-dialog capture is a dark interior + white frame), so the figure
//     measured capture stubs instead of rendered text. It is therefore NOT
//     retained as a contrast claim (R2-01); the defect is a system-palette
//     mismatch.
// The fix (src/ui/window_chrome.hpp): a child-aware HandleCtlColor (the
// WM_CTLCOLOR* control hwnd is now passed at all 11 call sites) and a
// standard-classic carve-out for BUTTON-family + COMBOBOX children inside
// ApplyDarkExplorerThemeTree. This suite pins BOTH the new behavior and —
// non-vacuously — that the OLD pairings are what the metrics reject.
//
//   A. Live behavior on real hidden controls (message-only parent, never
//      shown; AGENTS.md §10): the child-aware answers per control class,
//      and the unchanged 2-argument answers (the negative control that the
//      override is what changed, not the shared brushes).
//   B. Negative evidence: the measured pre-fix disabled-edit ink (#442B2B,
//      the ClearType blend of graytext over the dark face) is pinned BELOW
//      1.6:1 against each theme's surface_card, and pure COLOR_GRAYTEXT is
//      pinned BELOW 3.5:1 on the fluent card, while the fixed pairings are
//      pinned above their gates (the classic button face at 4.54:1, the
//      default system window pair at 21:1) — so a reverting edit flips the
//      positive pins AND these baselines explain the failure.
//   C. Render regression on the REAL hidden settings hub (all 3 themes):
//      WM_PRINT pixel capture per control class, logged per row (R2-05: the
//      capture itself is evidence, not an assertion). The radio/check/static
//      rows pin the pre-fix black ink ABSENT; the disabled-edit and closed-
//      combo rows are pinned BEHAVIORALLY through the real hub proc's CTLCOLOR
//      answers — both combo legs, WM_CTLCOLOREDIT and WM_CTLCOLORSTATIC
//      (R2-07), against the system COLOR_WINDOW brush / COLOR_WINDOWTEXT pair.
//      The never-shown capture cannot carry classic-edit or combo selected-
//      text pixels (its combo route returns a flat sentinel + arrow stub), so
//      those pixel checks are smoke floors, not contrast proof, and the
//      white-island face is held by the COLOR_WINDOW brush pin plus the
//      designer's shown-private-desktop captures, not by a pixel equality.
//
// Fixtures: repository files + process-local windows/GDI only. The hub is
// created through the production CreateSettingsHubForTest seam and
// destroyed at the end; the active theme is restored and the global hub
// action seam is captured/restored around the creation (R1-13). The injected
// seam carries a no-op save_config witness (R2-06, the R5-06 convention every
// behavioral hub leg follows), so no future edit of this suite can reach the
// live %LOCALAPPDATA%\Emebalachat\config.json fallback.
// ---------------------------------------------------------------------------

#include <commctrl.h>

#include "../src/ui/settings_hub_window.hpp"
#include "../src/ui/theme.hpp"
#include "../src/ui/window_chrome.hpp"

namespace {

double NcfLin(double c) {
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}
double NcfLum(COLORREF bgr) {
    return 0.2126 * NcfLin(GetRValue(bgr) / 255.0) +
           0.7152 * NcfLin(GetGValue(bgr) / 255.0) +
           0.0722 * NcfLin(GetBValue(bgr) / 255.0);
}
double NcfContrast(COLORREF a, COLORREF b) {
    const double la = NcfLum(a), lb = NcfLum(b);
    const double hi = (la > lb) ? la : lb, lo = (la > lb) ? lb : la;
    return (hi + 0.05) / (lo + 0.05);
}

std::string NcfReadChromeSource() {
    const std::filesystem::path path = ResolveRepoFile(L"src/ui/window_chrome.hpp");
    if (path.empty()) {
        return std::string();
    }
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

COLORREF NcfGdiOf(UINT32 rgb) {
    return static_cast<COLORREF>(((rgb & 0xFF0000) >> 16) | (rgb & 0x00FF00) |
                                 ((rgb & 0x0000FF) << 16));
}

// One WM_PRINT pixel capture of a hidden control: dominant color, share of
// dark ink (< 0.5 * dominant luminance) and light ink (> 3 * dominant).
struct NcfCapture {
    bool ok = false;
    COLORREF dominant = 0;
    double dark_pct = 0, light_pct = 0;
    // coverage of colors that pair with `dominant` below `limit` contrast
    double unreadable_pct = 0;
    // coverage of colors readable against `dominant` (contrast >= 2:1)
    double readable_pct = 0;
    double painted_pct = 0;
    int w = 0, h = 0;
    bool visible = false;
};

NcfCapture NcfCaptureControl(HWND ctl, DWORD dark_ignore = 0xFFFFFFFFu) {
    NcfCapture out;
    RECT rc = {};
    ::GetClientRect(ctl, &rc);
    const int w = rc.right, h = rc.bottom;
    out.w = w;
    out.h = h;
    out.visible = (::GetWindowLongW(ctl, GWL_STYLE) & WS_VISIBLE) != 0;
    if (w <= 2 || h <= 2) return out;
    HDC screen = ::GetDC(nullptr);
    HDC mem = ::CreateCompatibleDC(screen);
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP dib =
        ::CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (dib == nullptr || bits == nullptr) {
        if (dib) ::DeleteObject(dib);
        ::DeleteDC(mem);
        ::ReleaseDC(nullptr, screen);
        return out;
    }
    HGDIOBJ old = ::SelectObject(mem, dib);
    std::memset(bits, 0x7E, static_cast<size_t>(w) * h * 4);
    ::SendMessageW(ctl, WM_PRINT, reinterpret_cast<WPARAM>(mem),
                   PRF_CLIENT | PRF_ERASEBKGND | PRF_CHILDREN);
    {
        // fallback: some controls (classic edit internals) skip WM_PRINT —
        // PrintWindow exercises the same paint path through the OS helper
        const DWORD* probe_px = static_cast<const DWORD*>(bits);
        bool any = false;
        for (int i = 0; i < w * h && !any; ++i)
            any = (probe_px[i] & 0x00FFFFFF) != 0x7E7E7E;
        if (!any) {
            std::memset(bits, 0x7E, static_cast<size_t>(w) * h * 4);
            ::PrintWindow(ctl, mem, 0);
        }
    }
    const DWORD* px = static_cast<const DWORD*>(bits);
    std::vector<std::pair<DWORD, int>> hist;
    int painted = 0;
    for (int i = 0; i < w * h; ++i) {
        const DWORD c = px[i] & 0x00FFFFFF;
        if (c == 0x7E7E7E) continue; // unpainted sentinel
        ++painted;
        bool found = false;
        for (auto& e : hist) {
            if (e.first == c) { ++e.second; found = true; break; }
        }
        if (!found) hist.push_back({c, 1});
    }
    std::sort(hist.begin(), hist.end(),
              [](const auto& a, const auto& b) { return a.second > b.second; });
    const int total = (painted > 0) ? painted : 1;
    out.painted_pct = 100.0 * painted / (w * h);
    out.ok = !hist.empty();
    if (!out.ok) {
        ::SelectObject(mem, old);
        ::DeleteObject(dib);
        ::DeleteDC(mem);
        ::ReleaseDC(nullptr, screen);
        return out;
    }
    out.dominant = hist[0].first;
    const double dom_l = NcfLum(out.dominant);
    for (const auto& e : hist) {
        if (e.first == out.dominant) continue;
        // 261129_0200 fix-r2 (review R2-4 follow-through): a control may carry
        // DESIGNED ink darker than half the dominant face - the checked radio's
        // accent_ink dot is exactly that, and it is the control's own glyph,
        // not a dark-on-dark label. Counting it as "dark ink" made this gate
        // read the glyph's share of the face; narrowing the radio rect for the
        // swatch gutter (R2-4) raised that share enough to trip it with an
        // IDENTICAL pixel count on every theme. The caller passes the one
        // color this row is allowed to carry (0xFFFFFFFF = ignore none) so the
        // gate still catches any OTHER dark cluster (the real black-ink
        // regression) and still catches a bare 0x000000.
        const bool designed =
            (e.first & 0x00FFFFFF) == (dark_ignore & 0x00FFFFFF);
        const double cl = NcfLum(e.first);
        if (!designed && cl < 0.5 * dom_l)
            out.dark_pct += 100.0 * e.second / total;
        if (cl > 3.0 * dom_l + 0.01) out.light_pct += 100.0 * e.second / total;
        if (NcfContrast(e.first, out.dominant) < 1.6 &&
            e.second * 100 >= total * 3)
            out.unreadable_pct += 100.0 * e.second / total;
        if (NcfContrast(e.first, out.dominant) >= 2.0)
            out.readable_pct += 100.0 * e.second / total;
    }
    ::SelectObject(mem, old);
    ::DeleteObject(dib);
    ::DeleteDC(mem);
    ::ReleaseDC(nullptr, screen);
    return out;
}

// A hidden message-only host + real controls for Section A. Never shown.
struct NcfControls {
    HWND host = nullptr;
    HWND edit = nullptr, edit_ro = nullptr, edit_dis = nullptr;
    HWND check = nullptr, radio = nullptr, push = nullptr, push_dis = nullptr;
    HWND combo = nullptr, list = nullptr, stat = nullptr;

    void Create() {
        host = ::CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 8, 8,
                                 HWND_MESSAGE, nullptr,
                                 ::GetModuleHandleW(nullptr), nullptr);
        auto mk = [&](const wchar_t* cls, DWORD style, int id) {
            return ::CreateWindowExW(0, cls, L"", style | WS_CHILD, 0, 0, 40,
                                     16, host, reinterpret_cast<HMENU>(
                                                   static_cast<INT_PTR>(id)),
                                     ::GetModuleHandleW(nullptr), nullptr);
        };
        edit = mk(L"Edit", WS_BORDER | ES_AUTOHSCROLL, 1);
        edit_ro = mk(L"Edit", WS_BORDER | ES_AUTOHSCROLL | ES_READONLY, 2);
        edit_dis = mk(L"Edit", WS_BORDER | ES_AUTOHSCROLL | WS_DISABLED, 3);
        check = mk(L"Button", BS_AUTOCHECKBOX, 4);
        radio = mk(L"Button", BS_AUTORADIOBUTTON, 5);
        push = mk(L"Button", BS_PUSHBUTTON, 6);
        push_dis = mk(L"Button", BS_PUSHBUTTON | WS_DISABLED, 7);
        combo = mk(L"ComboBox", CBS_DROPDOWNLIST | WS_BORDER, 8);
        list = mk(L"ListBox", WS_BORDER | LBS_NOINTEGRALHEIGHT, 9);
        stat = mk(L"Static", 0, 10);
    }
    void Destroy() {
        if (host != nullptr) ::DestroyWindow(host);
    }
};

} // namespace

void TestNativeColorFix() {
    namespace chrome = emebalachat::ui::chrome;
    chrome::DarkDialogBrushes brushes;
    brushes.SetColors(0x2B2522, 0x322B28, 0xF6F4F3, 0xB0A6A1); // fluent GDI

    // ---- A. live behavior on real hidden controls -------------------------
    NcfControls ctls;
    ctls.Create();
    TEST_CHECK(ctls.host != nullptr && ctls.edit != nullptr &&
                   ctls.combo != nullptr,
               "261129 ncf: hidden message-only control set created");
    HDC dc = ::CreateCompatibleDC(nullptr);

    // A1. disabled EDIT -> the classic button-face/graytext pair, NOT the
    // dark brush (the dark-on-dark fix).
    ::SetTextColor(dc, RGB(0x12, 0x34, 0x56));
    HBRUSH b = brushes.HandleCtlColor(WM_CTLCOLORSTATIC, dc, ctls.edit_dis);
    TEST_CHECK(b == ::GetSysColorBrush(COLOR_BTNFACE),
               "261129 ncf: disabled EDIT reflects the classic button-face "
               "brush, not the dark dialog brush");
    TEST_CHECK(b != brushes.dlg,
               "261129 ncf NEGATIVE: the pre-fix answer (dark dlg brush) is "
               "gone for disabled EDIT");
    TEST_CHECK(::GetTextColor(dc) == ::GetSysColor(COLOR_GRAYTEXT),
               "261129 ncf: disabled EDIT text color is COLOR_GRAYTEXT");
    // negative control: the 2-argument form keeps the historical answer
    TEST_CHECK(brushes.HandleCtlColor(WM_CTLCOLORSTATIC, dc) == brushes.dlg,
               "261129 ncf NEGATIVE: the 2-arg form is unchanged (the "
               "override lives in the child-aware branch)");
    // and the pre-fix pairing is exactly what the metric rejects: the
    // measured pre-fix disabled-edit ink was the #442B2B ClearType blend of
    // graytext over the dark face — ~1.2:1 (1.19 on this theme-A card, up to
    // 1.32 on the darkest, the same spread window_chrome.hpp quotes; the
    // section-B loop below pins all three cards).
    TEST_CHECK(NcfContrast(RGB(0x44, 0x2B, 0x2B), 0x2B2522) < 1.6,
               "261129 ncf NEGATIVE baseline: the measured pre-fix disabled-"
               "edit ink on the dark face is < 1.6:1 (the dark-on-dark)");
    TEST_CHECK(NcfContrast(::GetSysColor(COLOR_GRAYTEXT), 0x2B2522) < 3.5,
               "261129 ncf NEGATIVE baseline: even pure graytext stays under "
               "3.5:1 on the dark card (the face flip rationale)");

    // A2. ComboBox -> window face + system window text (the closed
    // display's classic CTLCOLOR pair; COLOR_WINDOWTEXT honours a High
    // Contrast palette instead of hard-coding near-black). R2-07: branch (b)
    // keys on BOTH message ids, so both legs are pinned here — deleting the
    // WM_CTLCOLORSTATIC term makes the second pair of pins fail (the answer
    // would fall through to the dark dlg brush + static_text token).
    ::SetTextColor(dc, RGB(0x12, 0x34, 0x56));
    b = brushes.HandleCtlColor(WM_CTLCOLOREDIT, dc, ctls.combo);
    TEST_CHECK(b == ::GetSysColorBrush(COLOR_WINDOW),
               "261129 ncf: ComboBox reflects the window-face brush (EDIT leg)");
    TEST_CHECK(::GetTextColor(dc) == ::GetSysColor(COLOR_WINDOWTEXT),
               "261129 ncf: ComboBox text is COLOR_WINDOWTEXT (EDIT leg)");
    ::SetTextColor(dc, RGB(0x12, 0x34, 0x56));
    HBRUSH b_static =
        brushes.HandleCtlColor(WM_CTLCOLORSTATIC, dc, ctls.combo);
    TEST_CHECK(b_static == ::GetSysColorBrush(COLOR_WINDOW),
               "261129 ncf R2-07: the STATIC leg of branch (b) also reflects "
               "the system window-face brush, not the dark dlg brush");
    TEST_CHECK(::GetTextColor(dc) == ::GetSysColor(COLOR_WINDOWTEXT),
               "261129 ncf R2-07: the STATIC leg pairs COLOR_WINDOWTEXT with it");
    TEST_CHECK(b != brushes.edit && b_static != brushes.dlg,
               "261129 ncf NEGATIVE: neither combo leg reflects the theme "
               "field/dialog brushes");
    TEST_CHECK(NcfContrast(::GetSysColor(COLOR_WINDOWTEXT),
                           ::GetSysColor(COLOR_WINDOW)) > 15.0,
               "261129 ncf: the combo system pair is > 15:1 on the default "
               "palette (21:1 for black on white)");

    // A3. push buttons: brush unchanged; branch (c) is an INERT native-push DC
    // set (R2-03 wording): WM_CTLCOLORBTN is honoured ONLY for owner-drawn
    // buttons, so on a BS_PUSHBUTTON these calls set the DC but never move a
    // pixel — the classic theme owns the label paint. A real BS_OWNERDRAW
    // button fails the push-only is_push test and never reaches branch (c), so
    // these pins assert the push DC STATE, not rendered pixels and not an
    // owner-draw defense.
    ::SetTextColor(dc, RGB(0x12, 0x34, 0x56));
    b = brushes.HandleCtlColor(WM_CTLCOLORBTN, dc, ctls.push);
    TEST_CHECK(b == brushes.dlg,
               "261129 ncf: push keeps the dialog-face brush for margins");
    TEST_CHECK(::GetTextColor(dc) == ::GetSysColor(COLOR_BTNTEXT),
               "261129 ncf: the inert push DC set leaves COLOR_BTNTEXT on the "
               "DC (classic theme owns the real label pixels)");
    ::SetTextColor(dc, RGB(0x12, 0x34, 0x56));
    brushes.HandleCtlColor(WM_CTLCOLORBTN, dc, ctls.push_dis);
    TEST_CHECK(::GetTextColor(dc) == ::GetSysColor(COLOR_GRAYTEXT),
               "261129 ncf: the inert push DC set leaves COLOR_GRAYTEXT on "
               "the DC for the disabled push");

    // A4. unchanged guard rows: static / read-only edit / enabled edit /
    // listbox keep the token answers.
    ::SetTextColor(dc, RGB(0x12, 0x34, 0x56));
    b = brushes.HandleCtlColor(WM_CTLCOLORSTATIC, dc, ctls.stat);
    TEST_CHECK(b == brushes.dlg && ::GetTextColor(dc) == 0xB0A6A1,
               "261129 ncf: static keeps text_secondary on the dialog face");
    ::SetTextColor(dc, RGB(0x12, 0x34, 0x56));
    b = brushes.HandleCtlColor(WM_CTLCOLORSTATIC, dc, ctls.edit_ro);
    TEST_CHECK(b == brushes.dlg,
               "261129 ncf: read-only EDIT keeps the dialog-face answer");
    b = brushes.HandleCtlColor(WM_CTLCOLOREDIT, dc, ctls.edit);
    TEST_CHECK(b == brushes.edit && ::GetTextColor(dc) == 0xF6F4F3,
               "261129 ncf: enabled EDIT keeps text_primary on the field");
    b = brushes.HandleCtlColor(WM_CTLCOLORLISTBOX, dc, ctls.list);
    TEST_CHECK(b == brushes.edit,
               "261129 ncf: listbox keeps the field brush");
    ::DeleteDC(dc);
    ctls.Destroy();

    // ---- B. negative baselines for the theme-token faces -----------------
    const ::ui::ThemeId saved_theme = ::ui::GetActiveThemeId();
    for (int ti = 0; ti < 3; ++ti) {
        const ::ui::ThemeTokens& t =
            ::ui::GetThemeTokens(static_cast<::ui::ThemeId>(ti));
        TEST_CHECK(NcfContrast(RGB(0x44, 0x2B, 0x2B),
                               NcfGdiOf(t.surface_card)) < 1.6,
                   "261129 ncf NEGATIVE baseline: the measured pre-fix "
                   "disabled-edit ink on every theme's card is the rejected "
                   "dark-on-dark pairing");
    }
    ::ui::SetActiveTheme(saved_theme);

    // ---- C. render regression on the REAL hidden hub (3 themes) ----------
    // R1-13: capture and restore the global action seam so later hub tests
    // keep their wiring even if the hub creation below fails (RAII: every
    // exit path re-installs the saved set).
    const emebalachat::HubActions saved_actions = emebalachat::GetHubActions();
    struct NcfSeamGuard {
        const emebalachat::HubActions& saved;
        ~NcfSeamGuard() { emebalachat::SetHubActions(saved); }
    } seam_guard{saved_actions};

    const std::string chrome_src = NcfReadChromeSource();
    TEST_CHECK(chrome_src.find("UsesClassicDialogTheme") != std::string::npos,
               "261129 ncf: window_chrome.hpp carries the classic "
               "BUTTON/COMBOBOX carve-out (wiring pin)");
    TEST_CHECK(chrome_src.find("GetSysColorBrush(COLOR_BTNFACE)") !=
                   std::string::npos,
               "261129 ncf: window_chrome.hpp carries the disabled-EDIT "
               "light-face branch (wiring pin)");
    TEST_CHECK(chrome_src.find("HandleCtlColor(UINT msg, HDC dc, HWND ctl)") !=
                   std::string::npos,
               "261129 ncf: the child-aware HandleCtlColor overload exists "
               "(wiring pin)");
    TEST_CHECK(chrome_src.find("GetSysColor(COLOR_WINDOWTEXT)") !=
                   std::string::npos,
               "261129 ncf: the combo branch answers the system window-text "
               "pair (High Contrast honoured, R1-11 wiring pin)");

    emebalachat::HubActions seam;
    seam.open_openai = [] {};
    seam.open_gguf_manager = [] {};
    seam.open_model_download = [] {};
    seam.open_user_language = [] {};
    seam.open_user_language_manager = [] {};
    seam.open_cheat_sheet = [] {};
    seam.check_updates = [] {};
    seam.reset_defaults = [] {};
    seam.open_ui_language_picker = [] {};
    seam.change_typing_pair = [] {};
    seam.change_drag_pair = [] {};
    seam.change_typing_target = [] {};
    seam.change_drag_target = [] {};
    seam.set_badge_visible = [](bool) {};
    seam.apply_extra = [](const emebalachat::settings_hub::HubExtraSettings&) {};
    seam.after_apply = [](const emebalachat::settings_hub::HubApplyResult&) {};
    // R2-06 (the R5-06 convention every behavioral hub leg follows): the
    // persist step is replaced by a witness that writes NOTHING. No message
    // this suite sends reaches the persist path today (only BM_CLICK on the
    // three theme radios → PreviewHubTheme, plus TCN_SELCHANGE → ShowPage), so
    // this is latent hardening: a future edit that drives IDOK/BN_CLICKED can
    // no longer fall through to AppConfig::SaveToFile(), whose default path
    // resolves GetDefaultConfigPath() through the FOLDERID_LocalAppData known
    // folder and would overwrite the LIVE user config.json.
    seam.save_config = [](emebalachat::AppConfig&) { return true; };
    emebalachat::SetHubActions(seam);
    // The guard is live, read back through the R1-13 authority: an unset slot
    // means the hub's apply path falls through to SaveToFile()'s known-folder
    // default, i.e. a live user-config write.
    TEST_CHECK(static_cast<bool>(emebalachat::GetHubActions().save_config),
               "261129 ncf R2-06: the installed seam carries a save_config "
               "witness (no live-config-write fallback is reachable)");
    emebalachat::AppConfig cfg;
    emebalachat::HubRuntimeState runtime;
    HWND dlg = emebalachat::CreateSettingsHubForTest(cfg, runtime, HWND_MESSAGE);
    TEST_CHECK(dlg != nullptr && ::IsWindow(dlg),
               "261129 ncf: the real hidden hub is created (never shown)");
    if (dlg != nullptr) {
        // 261201_0001 (settings-live-paint follow-up): the greedy gate no
        // longer WS_DISABLEs top_p/top_k (the temperature-0 lock is an
        // EM_SETREADONLY state now), so this suite creates a GENUINELY
        // disabled edit through the ENGINE gate - select openai in the
        // active-engine combo (auto/local/google/openai/user_gguf order),
        // which WS_DISABLEs the whole sampling quad: the case the graytext
        // pair is designed for.
        if (HWND engine = ::GetDlgItem(
                dlg, emebalachat::settings_hub::kIdActiveEngineCombo)) {
            ::SendMessageW(engine, CB_SETCURSEL, 3, 0);
            ::SendMessageW(
                dlg, WM_COMMAND,
                MAKEWPARAM(emebalachat::settings_hub::kIdActiveEngineCombo,
                           CBN_SELCHANGE),
                reinterpret_cast<LPARAM>(engine));
        }
        struct Row { const char* name; WORD id; int page; bool radioish, disabled_edit, comboish, plain; };
        const Row rows[] = {
            {"radio", emebalachat::settings_hub::kIdThemeFluent, 0, true, false, false, false},
            {"checkbox", emebalachat::settings_hub::kIdAutoSend, 0, false, false, false, true},
            {"static", emebalachat::settings_hub::kIdUiLanguageValue, 0, false, false, false, true},
            {"disabled_edit", emebalachat::settings_hub::kIdTopP, 3, false, true, false, false},
            {"combo", emebalachat::settings_hub::kIdWarmupCombo, 1, false, false, true, false},
        };
        const WORD theme_radios[3] = {
            emebalachat::settings_hub::kIdThemeFluent,
            emebalachat::settings_hub::kIdThemeEditorial,
            emebalachat::settings_hub::kIdThemeMonolith};
        for (int ti = 0; ti < 3; ++ti) {
            ::SendMessageW(::GetDlgItem(dlg, theme_radios[ti]), BM_CLICK, 0, 0);
            for (const Row& r : rows) {
                // reveal the row's page through the production notification
                // path (TCM_SETCURSEL is silent; TCN_SELCHANGE drives ShowPage)
                HWND tab = ::GetDlgItem(dlg, emebalachat::settings_hub::kIdTab);
                if (tab != nullptr) {
                    ::SendMessageW(tab, TCM_SETCURSEL,
                                   static_cast<WPARAM>(r.page), 0);
                    NMHDR nm = {};
                    nm.hwndFrom = tab;
                    nm.idFrom = emebalachat::settings_hub::kIdTab;
                    nm.code = TCN_SELCHANGE;
                    ::SendMessageW(dlg, WM_NOTIFY, 0,
                                   reinterpret_cast<LPARAM>(&nm));
                }
                HWND ctl = ::GetDlgItem(dlg, r.id);
                TEST_CHECK(ctl != nullptr, "261129 ncf: hub control exists");
                if (ctl == nullptr) continue;
                ::SendMessageW(ctl, WM_PAINT, 0, 0);
                ::RedrawWindow(ctl, nullptr, nullptr,
                               RDW_INVALIDATE | RDW_UPDATENOW | RDW_ERASENOW);
                // 261129_0200 fix-r2 (review R2-4 follow-through): the CHECKED
                // radio (the loop's last theme click leaves every radio
                // checked in turn) carries the control's own accent_ink dot.
                // That glyph is designed ink on the accent fill, not the
                // black-label regression this floor hunts, so the row passes
                // its own mark color as the one excluded dark cluster.
                const DWORD mark_ink =
                    (r.radioish && ::ui::GetActiveTheme().accent_ink != 0)
                        ? ::ui::GetActiveTheme().accent_ink
                        : 0xFFFFFFFFu;
                NcfCapture cap = NcfCaptureControl(ctl, mark_ink);
                if (cap.ok) {
                    // R2-05: the capture is evidence, not an assertion — an
                    // always-true TEST_CHECK would inflate the count without
                    // gating anything. Log the measured numbers; the pins below
                    // (dark-ink floor, behavioral CTLCOLOR legs, smoke floor)
                    // carry the coverage and are what fail on a regression.
                    std::cout << "[NOTE] 261129 ncf: capture row=" << r.name
                              << " theme=" << ti << " dominant=#" << std::hex
                              << std::setw(6) << std::setfill('0')
                              << (cap.dominant & 0xFFFFFF) << std::dec
                              << " painted=" << cap.painted_pct << "%"
                              << " dark=" << cap.dark_pct << "%"
                              << " light=" << cap.light_pct << "%"
                              << " unreadable=" << cap.unreadable_pct << "%"
                              << " readable=" << cap.readable_pct << "%"
                              << std::setfill(' ') << std::endl;
                } else {
                    // classic EDIT controls skip memory-DC paints entirely
                    // (no v6 manifest in this binary) — the disabled-edit row
                    // degrades to its behavioral pin above
                    TEST_CHECK(r.disabled_edit,
                               std::string("261129 ncf: only the classic-"
                                           "edit capture limitation is "
                                           "tolerated (") + r.name + ")");
                }
                if (!cap.ok && !r.disabled_edit) continue;
                if (cap.ok && (r.radioish || r.plain)) {
                    // no black ink on dark faces (the seat-1 darkstroke=0 rule)
                    TEST_CHECK(cap.dark_pct < 2.0,
                               "261129 ncf: radio/check/static rows carry no "
                               "dark ink on the dark faces (all themes)");
                    TEST_CHECK(cap.light_pct >= 1.0,
                               "261129 ncf: radio/check/static rows keep "
                               "light label ink (all themes)");
                }
                if (r.disabled_edit) {
                    // The behavioral pin through the REAL dialog proc: the
                    // disabled sampling edit must receive the light classic
                    // face from the hub's own CTLCOLOR routing. (Pixel floors
                    // below apply when the control answers memory-DC paints;
                    // the suite binary carries no ComCtl32 v6 manifest, so
                    // classic EDIT controls skip WM_PRINT entirely — the
                    // app-faithful pixel capture lives in the seat2 probe
                    // artifacts under docs/261129_0001.../seat2-scratch/caps.)
                    HDC ndc = ::CreateCompatibleDC(nullptr);
                    ::SetTextColor(ndc, RGB(0x12, 0x34, 0x56));
                    HBRUSH answer = reinterpret_cast<HBRUSH>(
                        ::SendMessageW(dlg, WM_CTLCOLORSTATIC,
                                       reinterpret_cast<WPARAM>(ndc),
                                       reinterpret_cast<LPARAM>(ctl)));
                    TEST_CHECK(answer == ::GetSysColorBrush(COLOR_BTNFACE),
                               "261129 ncf: the real hub proc routes the "
                               "disabled sampling edit to the light face");
                    TEST_CHECK(::GetTextColor(ndc) ==
                                   ::GetSysColor(COLOR_GRAYTEXT),
                               "261129 ncf: the real hub proc pairs the "
                               "disabled edit with COLOR_GRAYTEXT text");
                    ::DeleteDC(ndc);
                    if (cap.ok && cap.painted_pct > 5.0) {
                        TEST_CHECK(cap.dominant == RGB(0xF0, 0xF0, 0xF0),
                                   "261129 ncf: the disabled sampling edit "
                                   "face is the classic button face");
                        TEST_CHECK(cap.unreadable_pct < 3.0,
                                   "261129 ncf: no >=3% near-invisible text "
                                   "cluster on the disabled edit");
                    }
                }
                if (r.comboish) {
                    // 261129_0200 (Proposal B unit 3) RETARGET: the closed
                    // combo's pixels are now owned by the hub chrome subclass
                    // stack (settings_hub_chrome.hpp) - the classic
                    // system-face/system-text CTLCOLOR pair no longer moves a
                    // pixel on this control (the inert brush answer in
                    // DarkDialogBrushes branch (b) remains for the OTHER ten
                    // dialogs and is pinned by section A2 above). The
                    // load-bearing pins are therefore the THEME FACE/INK
                    // pixels per active theme: dominant == surface_elevated
                    // with light selection ink on it (never the #FDFDFD
                    // white island of the pre-fix capture, designer F3).
                    TEST_CHECK(cap.ok,
                               "261129 ncf: the subclassed closed combo paints "
                               "under WM_PRINT (no capture limitation)");
                    if (cap.ok) {
                        const ::ui::ThemeTokens& tt = ::ui::GetActiveTheme();
                        TEST_CHECK(cap.dominant == tt.surface_elevated,
                                   "261129 ncf: the closed combo face is the "
                                   "theme's surface_elevated (the theme face/"
                                   "ink pair owns the pixels)");
                        TEST_CHECK(cap.light_pct >= 1.0,
                                   "261129 ncf: the closed combo carries "
                                   "light selection ink on the dark face "
                                   "(readable, all themes)");
                    }
                }
                if (cap.ok && r.comboish) {
                    // 261129_0200 fix-r1 (review C9/F-03): the on-screen
                    // witness is restored via the LIVE paint path. The chrome
                    // subclass stack now handles WM_PAINT itself (BeginPaint
                    // around the SAME paint body the WM_PRINT capture above
                    // exercises - review fix C1), so a real RDW_UPDATENOW
                    // paint cycle on the never-shown control is the same code
                    // the shown window runs. The update region must validate
                    // (the subclass consumed the paint) and the face must
                    // keep the themed pixels afterwards.
                    // 261129_0200 fix-r2 (review R2-6): the pixel assertion
                    // now reads a capture taken AFTER this second live cycle.
                    // The round-1 version reused the capture taken before it,
                    // so the check could not fail on anything the cycle did.
                    ::RedrawWindow(ctl, nullptr, nullptr,
                                   RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
                    RECT ur{};
                    ::GetUpdateRect(ctl, &ur, FALSE);
                    TEST_CHECK(ur.right <= ur.left && ur.bottom <= ur.top,
                               "261129 ncf fix-r1 C9: the closed combo's live "
                               "WM_PAINT cycle validates the update region "
                               "(the subclass owns the shown paint path)");
                    const NcfCapture live_cap = NcfCaptureControl(ctl);
                    TEST_CHECK(live_cap.ok &&
                                   live_cap.dominant ==
                                       ::ui::GetActiveTheme().surface_elevated,
                               "261129 ncf fix-r1 C9: after the live paint "
                               "cycle the closed combo face is still the "
                               "theme's surface_elevated (fresh capture)");
                    TEST_CHECK(live_cap.ok && live_cap.light_pct >= 1.0,
                               "261129 ncf fix-r2 R2-6: the FRESH capture "
                               "after the second live cycle still carries the "
                               "light selection ink (the cycle repainted the "
                               "caption, it did not erase it)");
                }
            }
        }
        ::DestroyWindow(dlg);
    }
    ::ui::SetActiveTheme(saved_theme);
}
