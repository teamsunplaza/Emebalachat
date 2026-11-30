// ---------------------------------------------------------------------------
// 261129_0200 (Proposal B unit 2) — the settings-hub page-host / visibility
// suite (spec §5.2 hook-ins #1-#3, architect-report T1 #1-#3).
//
// What this proves, over a REAL hidden hub (CreateSettingsHubForTest seam,
// HWND_MESSAGE parent, no-op save_config witness; AGENTS.md §10 zero screen
// intrusion):
//   * #1 page-host ownership: the four runtime backdrop hosts (4878..4881)
//     exist, ride a SEPARATE table (kHubPageControlIds stays 70 / the
//     template stays 72 items), and after a real TCN_SELCHANGE walk of all
//     four tabs every DIRECT child's own WS_VISIBLE bit (GWL_STYLE) matches
//     HubChildVisibleOnTab EXACTLY - hosts included (the S1/S2 structural
//     fix: visibility is ShowPage's alone, never a decoration's guess).
//   * #2 ghost pixels: a WM_PRINT DIB capture of the PARENT paint (no
//     children) shows the swatch-chip gutters and the danger-zone band as
//     pure surface_card on the pages that do not own them (S1: tabs 1..3,
//     S2: tabs 0..2), zero #FFFFFF pixels anywhere in those bands (the S2
//     white-line ghost), while the OWNING pages do paint (page 0 chips, page
//     3 danger frame) and the page-3 separator row equals the BlendOver
//     composite (never the raw white alpha token).
//   * #3 initial rows: the four hotkey inline-verdict STATICs open EMPTY and
//     kIdSamplingStatus opens NON-EMPTY (the honest engine-aware row). The
//     empty user_languages hint is unit-4 scope (its StringId lands with the
//     i18n unit) and is deliberately not asserted here.
//   * smoke-fix F1 (blind-qa): a full-dialog WM_PRINT (PRF_CHILDREN) capture
//     differs from the parent paint by ZERO pixels in the hidden
//     kIdTypingPairChange rows above the page-host band (the 125x4
//     #FFFFFF/#E3E3E3/#F0F0F0 native-sliver gate), and by >0 where the
//     visible button sits on its own tab (capture route live).
//
// Plus the pure truth tables (HubPageHostIndex / HubChildVisibleOnTab) and
// the wiring pins (ShowPage full repaint, the draw guards, WM_PRINTCLIENT
// capture parity).
// ---------------------------------------------------------------------------

#include <commctrl.h>

#include "../src/ui/settings_hub_window.hpp"
#include "../src/ui/dpi.hpp"
#include "../src/ui/theme.hpp"

namespace {

// One WM_PRINT capture of the dialog, copied out of the DIB for pixel
// queries. Pass PRF_CLIENT | PRF_ERASEBKGND for the PARENT paint only (NO
// PRF_CHILDREN - a hidden page control would WM_PRINT itself into the DC and
// pollute the ghost-region samples); add PRF_CHILDREN for the full-dialog
// capture the smoke-fix F1 gate compares against the parent paint.
struct HubVisDib {
    bool ok = false;
    int w = 0;
    int h = 0;
    std::vector<DWORD> px;
};

HubVisDib HubVisCaptureDialog(HWND dlg, DWORD print_flags) {
    HubVisDib out;
    RECT rc{};
    ::GetClientRect(dlg, &rc);
    out.w = rc.right;
    out.h = rc.bottom;
    if (out.w <= 2 || out.h <= 2) return out;
    HDC screen = ::GetDC(nullptr);
    HDC mem = ::CreateCompatibleDC(screen);
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = out.w;
    bmi.bmiHeader.biHeight = -out.h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP dib =
        ::CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (dib == nullptr || bits == nullptr) {
        if (dib != nullptr) ::DeleteObject(dib);
        ::DeleteDC(mem);
        ::ReleaseDC(nullptr, screen);
        return out;
    }
    HGDIOBJ old = ::SelectObject(mem, dib);
    std::memset(bits, 0x7E, static_cast<size_t>(out.w) * out.h * 4);
    ::SendMessageW(dlg, WM_PRINT, reinterpret_cast<WPARAM>(mem), print_flags);
    const DWORD* px = static_cast<const DWORD*>(bits);
    out.px.assign(px, px + static_cast<size_t>(out.w) * out.h);
    ::SelectObject(mem, old);
    ::DeleteObject(dib);
    ::DeleteDC(mem);
    ::ReleaseDC(nullptr, screen);
    out.ok = true;
    return out;
}

// Pixels of `dib` inside `r` that are NOT `color` (clipped to the surface).
int HubVisCountNotColor(const HubVisDib& dib, const RECT& r, DWORD color) {
    int bad = 0;
    for (int y = r.top; y < r.bottom; ++y) {
        if (y < 0 || y >= dib.h) continue;
        for (int x = r.left; x < r.right; ++x) {
            if (x < 0 || x >= dib.w) continue;
            const DWORD c = dib.px[static_cast<size_t>(y) * dib.w + x] &
                            0x00FFFFFF;
            if (c != (color & 0x00FFFFFF)) ++bad;
        }
    }
    return bad;
}

// Pure-white (#FFFFFF) pixels inside `r` - the S2 ghost-line signature.
int HubVisCountWhite(const HubVisDib& dib, const RECT& r) {
    int white = 0;
    for (int y = r.top; y < r.bottom; ++y) {
        if (y < 0 || y >= dib.h) continue;
        for (int x = r.left; x < r.right; ++x) {
            if (x < 0 || x >= dib.w) continue;
            if ((dib.px[static_cast<size_t>(y) * dib.w + x] & 0x00FFFFFF) ==
                0x00FFFFFF) {
                ++white;
            }
        }
    }
    return white;
}

// Pixels inside `r` where two same-size captures differ (RGB compare) - the
// smoke-fix F1 gate's "what did the children add?" probe. Returns -1 when the
// captures are not comparable.
int HubVisCountDiff(const HubVisDib& a, const HubVisDib& b, const RECT& r) {
    if (!a.ok || !b.ok || a.w != b.w || a.h != b.h) return -1;
    int diff = 0;
    for (int y = r.top; y < r.bottom; ++y) {
        if (y < 0 || y >= a.h) continue;
        for (int x = r.left; x < r.right; ++x) {
            if (x < 0 || x >= a.w) continue;
            const size_t i = static_cast<size_t>(y) * a.w + x;
            if ((a.px[i] & 0x00FFFFFF) != (b.px[i] & 0x00FFFFFF)) ++diff;
        }
    }
    return diff;
}

// The classic unthemed control-face signature a raw class proc paints under
// WM_PRINT (blind-qa F1 measured exactly #FFFFFF + #E3E3E3/#F0F0F0 in the
// sliver) - zero of these may appear where a hidden control sits.
int HubVisCountNativeFace(const HubVisDib& dib, const RECT& r) {
    static const DWORD kNative[3] = {0x00FFFFFF, 0x00E3E3E3, 0x00F0F0F0};
    int hits = 0;
    for (int y = r.top; y < r.bottom; ++y) {
        if (y < 0 || y >= dib.h) continue;
        for (int x = r.left; x < r.right; ++x) {
            if (x < 0 || x >= dib.w) continue;
            const DWORD c =
                dib.px[static_cast<size_t>(y) * dib.w + x] & 0x00FFFFFF;
            for (DWORD native : kNative) {
                if (c == native) {
                    ++hits;
                    break;
                }
            }
        }
    }
    return hits;
}

// The chip gutter rect the parent paint draws beside one theme radio.
// 261129_0200 fix-r2 (review R2-4): re-aimed at the PRODUCTION formula. The
// old copy still described the round-1 geometry (chip 16x10 DLU at
// radio.right + 4) and only stayed green because the chip had moved INSIDE the
// radio, where the bounding UnionRect happened to still cover it. The chip now
// comes from HubThemeRailChipRect over the APPLIED radio rect - the same pure
// function the painter's bound and the layout gate read - so this suite can
// never certify a formula the painter no longer uses.
RECT HubVisChipRect(HWND dlg, const RECT& radio_rc) {
    RECT chip_dlu{0, 0, 16, 10};
    ::MapDialogRect(dlg, &chip_dlu);
    const int chip_w = chip_dlu.right - chip_dlu.left;
    const int chip_h = chip_dlu.bottom - chip_dlu.top;
    const int gap = emebalachat::ui::ScaleDipsToPixels(4, emebalachat::ui::WindowDpi(dlg));
    const emebalachat::settings_hub::HubRect radio{
        radio_rc.left, radio_rc.top, radio_rc.right - radio_rc.left,
        radio_rc.bottom - radio_rc.top};
    const emebalachat::settings_hub::HubRect chip =
        emebalachat::settings_hub::HubThemeRailChipRect(radio, chip_w, chip_h,
                                                       gap);
    RECT out{chip.x, chip.y, chip.x + chip.w, chip.y + chip.h};
    return out;
}

RECT HubVisControlRect(HWND dlg, int id) {
    RECT rc{};
    if (HWND c = ::GetDlgItem(dlg, id)) {
        ::GetWindowRect(c, &rc);
        ::MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&rc), 2);
    }
    return rc;
}

// The TCN_SELCHANGE production path (TCM_SETCURSEL is silent; the notify is
// what drives ShowPage) - the 261129 ncf precedent.
void HubVisSelectTab(HWND dlg, int page) {
    HWND tab = ::GetDlgItem(dlg, emebalachat::settings_hub::kIdTab);
    if (tab == nullptr) return;
    ::SendMessageW(tab, TCM_SETCURSEL, static_cast<WPARAM>(page), 0);
    NMHDR nm = {};
    nm.hwndFrom = tab;
    nm.idFrom = emebalachat::settings_hub::kIdTab;
    nm.code = TCN_SELCHANGE;
    ::SendMessageW(dlg, WM_NOTIFY, 0, reinterpret_cast<LPARAM>(&nm));
}

} // namespace

void TestSettingsHubVisibility() {
    std::cout << "[RUN] Testing 261129_0200 hub page hosts + visibility + "
                 "ghost pixels (T1 #1-#3)..." << std::endl;
    const int failures_before = g_failed_count;

    namespace sh = emebalachat::settings_hub;
    namespace ui = emebalachat::ui;
    using emebalachat::StringId;

    // ---- 0. The pure page-host truth tables ------------------------------
    TEST_CHECK(sh::kHubPageHostCount == 4 &&
                   sh::kIdPageHostGeneral == 4878 &&
                   sh::kIdPageHostEngines == 4879 &&
                   sh::kIdPageHostLanguages == 4880 &&
                   sh::kIdPageHostAdvanced == 4881,
               "261129 u2: the four runtime page hosts own 4878..4881");
    TEST_CHECK(sh::HubPageHostIndex(sh::kIdPageHostGeneral) == 0 &&
                   sh::HubPageHostIndex(sh::kIdPageHostEngines) == 1 &&
                   sh::HubPageHostIndex(sh::kIdPageHostLanguages) == 2 &&
                   sh::HubPageHostIndex(sh::kIdPageHostAdvanced) == 3 &&
                   sh::HubPageHostIndex(sh::kIdAutoSend) == -1 &&
                   sh::HubPageHostIndex(sh::kIdTab) == -1,
               "261129 u2: HubPageHostIndex maps hosts to pages, others -1");
    {
        // The hosts are NOT page controls (the 70 pin) and are chrome to the
        // page-switch mapping (-1), yet HubChildVisibleOnTab owns them.
        bool in_table = false;
        for (std::size_t i = 0; i < sh::kHubPageControlCount; ++i) {
            if (sh::kHubPageControlIds[i] == sh::kIdPageHostGeneral ||
                sh::kHubPageControlIds[i] == sh::kIdPageHostEngines ||
                sh::kHubPageControlIds[i] == sh::kIdPageHostLanguages ||
                sh::kHubPageControlIds[i] == sh::kIdPageHostAdvanced) {
                in_table = true;
            }
        }
        TEST_CHECK(!in_table && sh::kHubPageControlCount == 70 &&
                       sh::kHubItemCount == 72,
                   "261129 u2: hosts stay out of kHubPageControlIds (70/72 "
                   "pins preserved)");
        TEST_CHECK(sh::HubControlTab(sh::kIdPageHostGeneral) == -1 &&
                       sh::HubControlTab(sh::kIdPageHostAdvanced) == -1,
                   "261129 u2: hosts are chrome to HubControlTab (-1)");
        // HubChildVisibleOnTab truth table.
        bool table_ok = true;
        for (int tab = 0; tab < sh::kHubTabCount; ++tab) {
            if (!sh::HubChildVisibleOnTab(sh::kIdTab, tab) ||
                !sh::HubChildVisibleOnTab(IDOK, tab) ||
                !sh::HubChildVisibleOnTab(IDCANCEL, tab)) {
                table_ok = false;
            }
            for (int p = 0; p < 4; ++p) {
                const bool want = p == tab;
                if (sh::HubChildVisibleOnTab(sh::kHubPageHostIds[p], tab) !=
                    want) {
                    table_ok = false;
                }
            }
            if (sh::HubChildVisibleOnTab(sh::kIdAutoSend, tab) != (tab == 0) ||
                sh::HubChildVisibleOnTab(sh::kIdWarmupLabel, tab) !=
                    (tab == 1) ||
                sh::HubChildVisibleOnTab(sh::kIdUserLangHeader, tab) !=
                    (tab == 2) ||
                sh::HubChildVisibleOnTab(sh::kIdSamplingStatus, tab) !=
                    (tab == 3)) {
                table_ok = false;
            }
        }
        TEST_CHECK(table_ok &&
                       !sh::HubChildVisibleOnTab(sh::kIdAutoSend, 1) &&
                       !sh::HubChildVisibleOnTab(9999, 0),
                   "261129 u2: HubChildVisibleOnTab answers chrome/page/other "
                   "exactly (9999 reads hidden)");
    }

    // ---- wiring pins (window-side; the pure layer cannot see them) --------
    {
        std::string hub_cpp;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\settings_hub_window.cpp", hub_cpp),
                   "261129 u2: settings_hub_window.cpp resolves for the pins");
        if (!hub_cpp.empty()) {
            const std::string show_page =
                RegionBetween(hub_cpp, "void ShowPage(", "\n}\n");
            TEST_CHECK(!show_page.empty() &&
                           show_page.find("::InvalidateRect(dlg, nullptr, "
                                          "TRUE);") != std::string::npos,
                       "261129 u2: ShowPage ends with a full-dialog "
                       "InvalidateRect (S1 acceptance rule)");
            TEST_CHECK(show_page.find("kHubPageHostIds[p]") != std::string::npos,
                       "261129 u2: ShowPage drives the host table");
            TEST_CHECK(hub_cpp.find("bool HubOwnVisible(HWND hwnd)") !=
                           std::string::npos &&
                       hub_cpp.find("if (!HubOwnVisible(::GetDlgItem(dlg, "
                                    "kIdThemeFluent)))") != std::string::npos &&
                       hub_cpp.find("if (!HubOwnVisible(::GetDlgItem(dlg, "
                                    "kIdResetDefaults)))") != std::string::npos,
                       "261129 u2: the S1/S2 draw guards coexist with the "
                       "page dispatch (own-visibility, testable on a hidden "
                       "hub)");
            TEST_CHECK(hub_cpp.find("case WM_PRINTCLIENT:") != std::string::npos &&
                           hub_cpp.find("PaintHubDecorations(dlg, dc, st)") !=
                               std::string::npos,
                       "261129 u2: WM_PRINTCLIENT shares the parent paint "
                       "(capture parity for the ghost gate)");
            TEST_CHECK(hub_cpp.find("ui::BlendOver(") != std::string::npos,
                       "261129 u2: the danger separator composites "
                       "border_subtle through ui::BlendOver (S2)");
        }
    }

    // ---- the real hidden hub ---------------------------------------------
    const emebalachat::HubActions saved_actions = emebalachat::GetHubActions();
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
    seam.set_badge_visible = [](bool) {};
    seam.apply_extra = [](const sh::HubExtraSettings&) {};
    seam.after_apply = [](const sh::HubApplyResult&) {};
    // R2-06 (the R5-06 convention every behavioral hub leg follows): the
    // persist step is a witness that writes NOTHING.
    seam.save_config = [](emebalachat::AppConfig&) { return true; };
    emebalachat::SetHubActions(seam);

    emebalachat::AppConfig cfg;
    emebalachat::HubRuntimeState runtime;
    HWND dlg = emebalachat::CreateSettingsHubForTest(cfg, runtime, HWND_MESSAGE);
    TEST_CHECK(dlg != nullptr && ::IsWindow(dlg),
               "261129 u2: the real hidden hub is created (never shown)");
    if (dlg != nullptr) {
        // ---- #3 initial rows ---------------------------------------------
        const int msg_lengths[4] = {
            ::GetWindowTextLengthW(::GetDlgItem(dlg, sh::kIdHotkeyToggleMsg)),
            ::GetWindowTextLengthW(::GetDlgItem(dlg, sh::kIdHotkeyLangMsg)),
            ::GetWindowTextLengthW(::GetDlgItem(dlg, sh::kIdHotkeyModeMsg)),
            ::GetWindowTextLengthW(::GetDlgItem(dlg, sh::kIdHotkeySelectionMsg))};
        TEST_CHECK(msg_lengths[0] == 0 && msg_lengths[1] == 0 &&
                       msg_lengths[2] == 0 && msg_lengths[3] == 0,
                   "261129 u2 T1 #3: the four inline-verdict rows open EMPTY");
        TEST_CHECK(::GetWindowTextLengthW(::GetDlgItem(dlg,
                                                       sh::kIdSamplingStatus)) > 0,
                   "261129 u2 T1 #3: kIdSamplingStatus opens NON-EMPTY (the "
                   "honest engine-aware row; never hidden)");

        // ---- #1 WS_VISIBLE 100% match, hosts included --------------------
        for (int tab = 0; tab < sh::kHubTabCount; ++tab) {
            HubVisSelectTab(dlg, tab);
            std::vector<HWND> children;
            ::EnumChildWindows(
                dlg,
                [](HWND hwnd, LPARAM lparam) -> BOOL {
                    auto* out = reinterpret_cast<std::vector<HWND>*>(lparam);
                    if (out != nullptr) out->push_back(hwnd);
                    return TRUE;
                },
                reinterpret_cast<LPARAM>(&children));
            int direct = 0;
            int mismatch = 0;
            int unknown = 0;
            std::string first_bad;
            for (HWND child : children) {
                if (::GetParent(child) != dlg) continue; // combo internals etc.
                ++direct;
                const WORD id = static_cast<WORD>(::GetDlgCtrlID(child));
                const bool own =
                    (::GetWindowLongW(child, GWL_STYLE) & WS_VISIBLE) != 0;
                const bool expected = sh::HubChildVisibleOnTab(id, tab);
                if (own != expected) {
                    if (sh::HubControlTab(id) < 0 &&
                        sh::HubPageHostIndex(id) < 0 && id != sh::kIdTab &&
                        id != IDOK && id != IDCANCEL) {
                        ++unknown; // a child no authority knows about
                    } else {
                        ++mismatch;
                    }
                    if (first_bad.empty()) {
                        first_bad = "id=" + std::to_string(id) +
                                    " own=" + (own ? "1" : "0") +
                                    " want=" + (expected ? "1" : "0");
                    }
                }
            }
            if (mismatch != 0 || unknown != 0 || direct != 77) {
                std::cout << "[NOTE] 261129 u2 tab=" << tab
                          << " direct=" << direct << " mismatch=" << mismatch
                          << " unknown=" << unknown
                          << " first=" << first_bad << std::endl;
            }
            TEST_CHECK(direct == 77 && mismatch == 0 && unknown == 0,
                       "261129 u2 T1 #1: every direct child's own WS_VISIBLE "
                       "bit matches HubChildVisibleOnTab on the showing tab "
                       "(hosts included; 77 = 70 page controls + 4 hosts + "
                       "tab + OK + Cancel)");
        }

        // ---- #2 ghost pixels ---------------------------------------------
        // The DIB DWORDs read back in 0x00RRGGBB order (B,G,R,x memory
        // little-endian), i.e. the RAW token format - so the expected colors
        // compare against the tokens themselves, not ui::GdiOf.
        const ui::ThemeTokens& tokens = ui::GetActiveTheme();
        const DWORD card = tokens.surface_card;
        const DWORD sep_expected = ui::BlendOver(
            tokens.border_subtle, tokens.border_subtle_alpha,
            tokens.surface_card);
        static const WORD kRadioIds[3] = {sh::kIdThemeFluent,
                                          sh::kIdThemeEditorial,
                                          sh::kIdThemeMonolith};
        for (int tab = 0; tab < sh::kHubTabCount; ++tab) {
            HubVisSelectTab(dlg, tab);
            const HubVisDib dib = HubVisCaptureDialog(
                dlg, PRF_CLIENT | PRF_ERASEBKGND);
            TEST_CHECK(dib.ok && dib.w > 100 && dib.h > 100,
                       "261129 u2 T1 #2: the parent-paint WM_PRINT capture "
                       "materializes");
            if (!dib.ok) continue;
            {
                int sentinel = 0;
                for (size_t i = 0; i < dib.px.size(); ++i) {
                    if ((dib.px[i] & 0x00FFFFFF) == 0x007E7E7E) ++sentinel;
                }
                std::cout << "[NOTE] 261129 u2 tab=" << tab << " dib=" << dib.w
                          << "x" << dib.h << " corner=#" << std::hex
                          << (dib.px.empty() ? 0 : (dib.px[0] & 0x00FFFFFF))
                          << std::dec << " sentinel=" << sentinel
                          << " card=#" << std::hex << (card & 0x00FFFFFF)
                          << std::dec << std::endl;
            }

            // The swatch-chip gutters (S1): page 0 owns them; tabs 1..3 must
            // be pure surface_card with zero white ghost pixels.
            RECT chips[3] = {};
            RECT chips_union{};
            for (int i = 0; i < 3; ++i) {
                chips[i] = HubVisChipRect(dlg, HubVisControlRect(dlg, kRadioIds[i]));
                if (i == 0) {
                    chips_union = chips[i];
                } else {
                    ::UnionRect(&chips_union, &chips_union, &chips[i]);
                }
            }
            ::InflateRect(&chips_union, 1, 1);
            const int chip_bad =
                HubVisCountNotColor(dib, chips_union, card);
            if (tab == 0) {
                TEST_CHECK(chip_bad > 0,
                           "261129 u2 T1 #2 evidence: page 0 DOES paint the "
                           "swatch chips (the capture route is live)");
            } else {
                TEST_CHECK(chip_bad == 0,
                           "261129 u2 T1 #2 (S1): the swatch-chip gutters are "
                           "pure surface_card on tabs 1..3 (zero ghost)");
                TEST_CHECK(HubVisCountWhite(dib, chips_union) == 0,
                           "261129 u2 T1 #2 (S1): zero #FFFFFF ghost pixels in "
                           "the chip gutters on tabs 1..3");
            }

            // The danger-zone band (S2): page 3 owns it; tabs 0..2 must be
            // pure surface_card; the separator row on page 3 must be the
            // BlendOver composite, never the raw white alpha token.
            RECT dz = HubVisControlRect(dlg, sh::kIdResetDefaults);
            ::InflateRect(&dz, 2, 2);
            RECT band{dz.left - 1, dz.top - 4, dz.right + 1, dz.bottom + 1};
            const int dz_bad = HubVisCountNotColor(dib, band, card);
            RECT sep_row{dz.left, dz.top - 3, dz.right, dz.top - 2};
            if (tab == 3) {
                TEST_CHECK(dz_bad > 0,
                           "261129 u2 T1 #2 evidence: page 3 DOES paint the "
                           "danger frame");
                int sep_hits = 0;
                for (int x = sep_row.left; x < sep_row.right; ++x) {
                    if (x < 0 || x >= dib.w) continue;
                    const DWORD c =
                        dib.px[static_cast<size_t>(sep_row.top) * dib.w + x] &
                        0x00FFFFFF;
                    if (c == (sep_expected & 0x00FFFFFF)) ++sep_hits;
                }
                TEST_CHECK(sep_hits > (sep_row.right - sep_row.left) / 2,
                           "261129 u2 T1 #2 (S2): the separator row is the "
                           "BlendOver composite (the white alpha token is "
                           "gone)");
            } else {
                TEST_CHECK(dz_bad == 0,
                           "261129 u2 T1 #2 (S2): the danger band is pure "
                           "surface_card on tabs 0..2 (zero ghost)");
            }
            TEST_CHECK(HubVisCountWhite(dib, band) == 0,
                       "261129 u2 T1 #2 (S2): zero #FFFFFF pixels in the "
                       "danger band on every tab (the S2 white-line gate)");
        }
        // ---- smoke fix F1: hidden children never paint into a full capture -
        // blind-qa F1: the WM_PRINT PRF_CHILDREN loop used to forward to EVERY
        // child, so hidden controls' raw class procs painted classic unthemed
        // faces into the DC (a 125x4 px #FFFFFF/#E3E3E3/#F0F0F0 sliver above
        // the page-host band, kIdTypingPairChange at y=64 vs the hosts at
        // y=68). Gate: the FULL capture must differ from the PARENT paint by
        // ZERO pixels in the typing-button rows above the host band while the
        // button is hidden, and by >0 when it is visible (route-live proof),
        // plus zero native-face pixels in the strip on every tab.
        {
            const RECT typing_rc =
                HubVisControlRect(dlg, sh::kIdTypingPairChange);
            const RECT host_rc =
                HubVisControlRect(dlg, sh::kIdPageHostLanguages);
            const int strip_bottom = host_rc.top < typing_rc.bottom
                                         ? host_rc.top
                                         : typing_rc.bottom;
            RECT strip{typing_rc.left, typing_rc.top, typing_rc.right,
                       strip_bottom};
            HWND typing = ::GetDlgItem(dlg, sh::kIdTypingPairChange);
            TEST_CHECK(typing != nullptr &&
                           (strip.right - strip.left) > 40 &&
                           (strip.bottom - strip.top) >= 2,
                       "261129 smoke F1: the derived sliver strip is "
                       "non-degenerate (the gate cannot go vacuous)");
            for (int tab = 0; tab < sh::kHubTabCount; ++tab) {
                HubVisSelectTab(dlg, tab);
                const HubVisDib parent = HubVisCaptureDialog(
                    dlg, PRF_CLIENT | PRF_ERASEBKGND);
                const HubVisDib full = HubVisCaptureDialog(
                    dlg, PRF_CLIENT | PRF_ERASEBKGND | PRF_CHILDREN);
                TEST_CHECK(parent.ok && full.ok && parent.w == full.w &&
                               parent.h == full.h,
                           "261129 smoke F1: parent-paint and full captures "
                           "materialize at identical size");
                if (!parent.ok || !full.ok) continue;
                const bool typing_hidden =
                    typing != nullptr &&
                    (::GetWindowLongW(typing, GWL_STYLE) & WS_VISIBLE) == 0;
                const int diff = HubVisCountDiff(parent, full, strip);
                const int native = HubVisCountNativeFace(full, strip);
                std::cout << "[NOTE] 261129 smoke F1 tab=" << tab
                          << " strip=" << strip.left << "," << strip.top << "-"
                          << strip.right << "," << strip.bottom
                          << " hidden=" << (typing_hidden ? 1 : 0)
                          << " diff=" << diff << " native=" << native
                          << std::endl;
                if (typing_hidden) {
                    TEST_CHECK(diff == 0,
                               "261129 smoke F1 (blind-qa): a hidden child "
                               "contributes ZERO pixels to a PRF_CHILDREN "
                               "capture (the 125x4 sliver gate)");
                    TEST_CHECK(native == 0,
                               "261129 smoke F1 (blind-qa): zero "
                               "#FFFFFF/#E3E3E3/#F0F0F0 native-face pixels in "
                               "the sliver strip while the control is hidden");
                } else {
                    TEST_CHECK(diff > 0,
                               "261129 smoke F1 evidence: the visible "
                               "typing-pair button DOES paint into the "
                               "PRF_CHILDREN capture (the capture route is "
                               "live)");
                }
            }
        }
        // ---- debug-fix positive gate: a full capture CARRIES the page ------
        // 261129_0200 debug-fix regression gate (blind-qa blank-page): the
        // WM_PRINT PRF_CHILDREN traversal-order bug made every full-dialog
        // capture show tabs + OK/Cancel over an EMPTY page band (the
        // HWND_BOTTOM opaque host painted last and erased all page controls)
        // while every existing gate passed - none asserted content presence.
        // Positive checks, one per tab: (1) the ACTIVE page host's band
        // carries substantial non-card pixels, (2) a visible page control's
        // own rect carries non-card pixels. A blank-band regression now fails
        // HERE. Thresholds: post-fix tab 0 measures 15,816 band px and
        // thousands in a control rect; the blank capture measured 0 - the
        // 1500/100 floors sit far from both.
        for (int tab = 0; tab < sh::kHubTabCount; ++tab) {
            HubVisSelectTab(dlg, tab);
            const HubVisDib full = HubVisCaptureDialog(
                dlg, PRF_CLIENT | PRF_ERASEBKGND | PRF_CHILDREN);
            TEST_CHECK(full.ok,
                       "261129 capture-content: the full-dialog capture "
                       "materializes on every tab");
            if (!full.ok) continue;
            RECT band{};
            for (std::size_t p = 0; p < sh::kHubPageHostCount; ++p) {
                HWND host = ::GetDlgItem(dlg, sh::kHubPageHostIds[p]);
                if (host != nullptr &&
                    (::GetWindowLongW(host, GWL_STYLE) & WS_VISIBLE) != 0) {
                    band = HubVisControlRect(dlg, sh::kHubPageHostIds[p]);
                    break;
                }
            }
            const int band_not_card = HubVisCountNotColor(full, band, card);
            RECT ctl_rc{};
            for (std::size_t i = 0; i < sh::kHubPageControlCount; ++i) {
                const WORD id = sh::kHubPageControlIds[i];
                HWND ctl = ::GetDlgItem(dlg, id);
                if (ctl == nullptr || sh::HubControlTab(id) != tab) continue;
                if ((::GetWindowLongW(ctl, GWL_STYLE) & WS_VISIBLE) == 0) {
                    continue;
                }
                ctl_rc = HubVisControlRect(dlg, id);
                break;
            }
            const int ctl_not_card = HubVisCountNotColor(full, ctl_rc, card);
            std::cout << "[NOTE] 261129 capture-content tab=" << tab
                      << " band_not_card=" << band_not_card
                      << " ctl_not_card=" << ctl_not_card << std::endl;
            TEST_CHECK(band_not_card > 1500,
                       "261129 capture-content: the full PRF_CHILDREN capture "
                       "carries page-control pixels inside the ACTIVE host "
                       "band (fails on a blank page)");
            TEST_CHECK(ctl_not_card > 100,
                       "261129 capture-content: a visible page control's own "
                       "rect carries pixels in the full capture");
        }
        // Decoration leg (parent route, traversal-order-independent): arming
        // a hotkey capture session draws the accent ring on the parent paint;
        // a parent-only WM_PRINT must carry those ring pixels around the
        // armed EDIT. (In a FULL PRF_CHILDREN capture the opaque host card
        // covers parent-surface decorations in either traversal order - the
        // shipped captures never showed them - so decorations are gated on
        // the parent route that owns them.)
        HubVisSelectTab(dlg, 0);
        if (HWND armed_edit = ::GetDlgItem(dlg, sh::kIdHotkeyToggle)) {
            ::SetFocus(armed_edit);  // arms the session (prompt in field)
            const HubVisDib parent_ring = HubVisCaptureDialog(
                dlg, PRF_CLIENT | PRF_ERASEBKGND);
            RECT ring = HubVisControlRect(dlg, sh::kIdHotkeyToggle);
            ::InflateRect(&ring, 3, 3);
            int ring_hits = 0;
            if (parent_ring.ok) {
                for (int y = ring.top; y < ring.bottom; ++y) {
                    if (y < 0 || y >= parent_ring.h) continue;
                    for (int x = ring.left; x < ring.right; ++x) {
                        if (x < 0 || x >= parent_ring.w) continue;
                        if ((parent_ring.px[static_cast<size_t>(y) *
                                                parent_ring.w +
                                            x] &
                             0x00FFFFFF) ==
                            (tokens.accent_primary & 0x00FFFFFF)) {
                            ++ring_hits;
                        }
                    }
                }
            }
            std::cout << "[NOTE] 261129 capture-content ring_hits=" << ring_hits
                      << std::endl;
            TEST_CHECK(ring_hits > 20,
                       "261129 capture-content: the armed-session accent "
                       "capture ring paints on the parent capture route");
            ::SetFocus(::GetDlgItem(dlg, IDOK));  // EN_KILLFOCUS disarms
        }
        HubVisSelectTab(dlg, 0);
        ::DestroyWindow(dlg);
    }
    emebalachat::SetHubActions(saved_actions);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261129_0200 hub page hosts + visibility passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261129_0200 hub page hosts + visibility: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
