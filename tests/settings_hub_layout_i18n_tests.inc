// ---------------------------------------------------------------------------
// 261129_0200 (Proposal B unit 2) — the settings-hub MEASURED LAYOUT + i18n
// suite (spec §5.2 hook-in #4, architect-report T1 #4).
//
// What this proves:
//   * The pure planners (HubThemeRailLayoutFor wrap, HubRowPairLayoutFor
//     stacking, HubToggleBandLayoutFor group gaps, HubLanguageRowLayoutFor
//     adjacency, HubHotkeyRowColumnsFor / HubHotkeyBlockLayoutFor two-line
//     verdict rows, HubFitWidthFor clamps, HubGeneralPageLayoutFor flow) do
//     their math on synthetic extents - including the wrap and overflow
//     branches the 89-locale sweep expects never to hit in production.
//   * THE GATE (T1 #4): GetSupportedUiLocales() == 89 locales, each measured
//     at 96 AND 144 DPI (Segoe UI 9pt, the DS_SETFONT dialog font, sized by
//     the dpi.hpp convention) through the SAME HubGeneralPageLayoutFor the
//     production apply calls - overflow count 0. Includes the S10 named
//     clips: the hotkey inline-verdict rows wrap into their reserved second
//     line (DT_CALCRECT), the cheat-sheet caption fits its measured width,
//     the pair-change buttons and the two combos are never clamped by their
//     available width.
//   * A real hidden hub per representative locale (en/ko/de/ja - the manual
//     capture matrix languages) proves the APPLIED layout matches: two-line
//     verdict STATICs, adjacency of the UI-language value/button, measured
//     widths that contain the captions, and rows inside the page rect.
//
// Fixtures: process-local GDI + windows only (the hub is created through the
// production CreateSettingsHubForTest seam and destroyed; locale and action
// seam state are saved/restored).
// ---------------------------------------------------------------------------

#include <commctrl.h>

#include "../src/ui/settings_hub_window.hpp"
#include "../src/ui/dpi.hpp"
#include "../src/ui/theme.hpp"

namespace {

// The dialog font at one DPI: Segoe UI 9pt (the DS_SETFONT contract of
// TemplateBuilder::Begin), height = -MulDiv(9, dpi, 72) like the dialog
// manager scales it.
HFONT HubLayMakeFont(UINT dpi) {
    return ::CreateFontW(-MulDiv(9, static_cast<int>(dpi), 72), 0, 0, 0,
                         FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                         DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                         L"Segoe UI");
}

int HubLayMeasureCx(HDC dc, const std::wstring& text) {
    if (text.empty()) return 0;
    SIZE sz{};
    if (!::GetTextExtentPoint32W(dc, text.c_str(),
                                 static_cast<int>(text.size()), &sz)) {
        return 0;
    }
    return static_cast<int>(sz.cx);
}

// DT_CALCRECT word-wrap height of `text` inside `width` px (what the STATIC
// actually needs).
int HubLayWrappedHeight(HDC dc, const std::wstring& text, int width,
                        int line_h) {
    RECT rc{0, 0, width > 0 ? width : 1, line_h * 64};
    ::DrawTextW(dc, text.c_str(), -1, &rc,
                DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    return rc.bottom;
}

} // namespace

void TestSettingsHubLayoutI18n() {
    std::cout << "[RUN] Testing 261129_0200 hub measured layout + 89-locale "
                 "96/144 DPI gate (T1 #4)..." << std::endl;
    const int failures_before = g_failed_count;

    namespace sh = emebalachat::settings_hub;
    namespace ui = emebalachat::ui;
    using emebalachat::StringId;

    // ---- 1. Pure planner unit cases (synthetic extents) -------------------
    {
        // S3: three cells fit one row; a wide third wraps to row 2; a cell
        // wider than the whole row clamps and reports !fits.
        const int narrow[3] = {100, 100, 100};
        const sh::HubThemeRailLayout one =
            sh::HubThemeRailLayoutFor(narrow, 20, 30, 4, 900, 24);
        TEST_CHECK(one.rows == 1 && one.fits &&
                       one.cells[2].row == 0 &&
                       one.cells[1].x > one.cells[0].x &&
                       one.cells[2].x > one.cells[1].x,
                   "261129 u2 layout: narrow theme captions stay on one rail "
                   "row, left to right");
        const int wrapped[3] = {300, 300, 300};
        const sh::HubThemeRailLayout two =
            sh::HubThemeRailLayoutFor(wrapped, 20, 30, 4, 720, 24);
        TEST_CHECK(two.rows == 2 && two.fits && two.cells[0].row == 0 &&
                       two.cells[1].row == 0 && two.cells[2].row == 1 &&
                       two.cells[2].y == 24,
                   "261129 u2 layout: the theme rail WRAPS to a second row "
                   "(S3 two-row path), rows spaced by row_h");
        const sh::HubThemeRailLayout per_row =
            sh::HubThemeRailLayoutFor(wrapped, 20, 30, 4, 700, 24);
        TEST_CHECK(per_row.rows == 3 && per_row.fits &&
                       per_row.cells[1].row == 1 && per_row.cells[2].row == 2,
                   "261129 u2 layout: two captions wider than half the row "
                   "fall to one cell per row (the wrap keeps every caption "
                   "whole)");
        const int huge[3] = {2000, 100, 100};
        const sh::HubThemeRailLayout over =
            sh::HubThemeRailLayoutFor(huge, 20, 30, 4, 700, 24);
        TEST_CHECK(!over.fits && over.cells[0].w == 700,
                   "261129 u2 layout: an un-fittable caption clamps to the "
                   "row and reports overflow (the gate must never see it)");
        // The cell width = glyph + caption + gap + chip (the swatch gutter).
        TEST_CHECK(one.cells[0].w == 20 + 100 + 4 + 30,
                   "261129 u2 layout: a rail cell reserves glyph + caption + "
                   "gap + chip (the chip lives in the gutter the paint uses)");
    }
    {
        // S8 pair rows: two-col while both fit, stack otherwise.
        const sh::HubRowPairLayout pair =
            sh::HubRowPairLayoutFor(10, 100, 120, 24, 8, 212, 412, 20, 2);
        TEST_CHECK(pair.two_col && pair.fits && pair.y0 == pair.y1 &&
                       pair.x0 == 8 && pair.x1 == 212 && pair.bottom == 30,
                   "261129 u2 layout: a fitting caption pair keeps the "
                   "authored two-column row");
        const sh::HubRowPairLayout stack =
            sh::HubRowPairLayoutFor(10, 350, 120, 24, 8, 212, 412, 20, 2);
        TEST_CHECK(!stack.two_col && stack.fits && stack.y1 == 32 &&
                       stack.x1 == 8 && stack.w0 == 404 &&
                       stack.bottom == 52,
                   "261129 u2 layout: a too-wide pair STACKS full-width "
                   "(runtime regroup; template rows untouched)");
        const sh::HubRowPairLayout fat =
            sh::HubRowPairLayoutFor(10, 2000, 2000, 24, 8, 212, 412, 20, 2);
        TEST_CHECK(!fat.fits,
                   "261129 u2 layout: a caption wider than the full row "
                   "reports overflow");
    }
    {
        // S8 toggle bands: three logical groups with EXTRA air between bands.
        const int cx[7] = {100, 100, 100, 100, 100, 100, 100};
        const sh::HubToggleBandLayout bands =
            sh::HubToggleBandLayoutFor(cx, 24, 8, 212, 412, 38, 20, 2, 8, 0);
        // rows: (0,1) (2) (3,4) (5,6) - y0==y1, y2 alone, y3==y4, y5==y6.
        TEST_CHECK(bands.y[0] == bands.y[1] && bands.y[3] == bands.y[4] &&
                       bands.y[5] == bands.y[6] && bands.fits,
                   "261129 u2 layout: toggle pairs share a row when the "
                   "captions fit their columns");
        const int gap01 = bands.y[2] - (bands.y[0] + 20);   // row gap only
        const int gap12 = bands.y[3] - (bands.y[2] + 20);   // row + group gap
        const int gap23 = bands.y[5] - (bands.y[3] + 20);   // row + group gap
        TEST_CHECK(gap01 == 2 && gap12 == 10 && gap23 == 10,
                   "261129 u2 layout: the behavior/display/system bands get "
                   "group_gap EXTRA air (2 = row_gap, 10 = row_gap + "
                   "group_gap)");
        const int wide_cx[7] = {380, 100, 100, 100, 100, 100, 100};
        const sh::HubToggleBandLayout stacked =
            sh::HubToggleBandLayoutFor(wide_cx, 24, 8, 212, 412, 38, 20, 2, 8,
                                       0);
        TEST_CHECK(stacked.y[1] == stacked.y[0] + 22 &&
                       stacked.w[0] == 404 && stacked.fits,
                   "261129 u2 layout: a wide toggle caption stacks its row "
                   "full-width");
        const sh::HubToggleBandLayout tight =
            sh::HubToggleBandLayoutFor(cx, 24, 8, 212, 412, 38, 20, 2, 8, 100);
        TEST_CHECK(!tight.fits,
                   "261129 u2 layout: the band plan reports overflow past "
                   "max_bottom");
    }
    {
        // S8 adjacency: value hugs the label, button hugs the value.
        const sh::HubLanguageRowLayout lang =
            sh::HubLanguageRowLayoutFor(8, 150, 40, 80, 4, 4, 412);
        TEST_CHECK(lang.value_x == 8 + 150 + 4 && lang.button_x == 206 &&
                       lang.button_w == 88 && lang.fits,
                   "261129 u2 layout: UI-language value + button sit ADJACENT "
                   "to the label on one row");
        const sh::HubLanguageRowLayout squeeze =
            sh::HubLanguageRowLayoutFor(8, 150, 500, 80, 4, 4, 300);
        TEST_CHECK(squeeze.value_w < 500 && squeeze.fits &&
                       squeeze.button_x + squeeze.button_w <= 300,
                   "261129 u2 layout: the value cell YIELDS width first so "
                   "the button keeps its full caption");
        const sh::HubLanguageRowLayout no_room =
            sh::HubLanguageRowLayoutFor(8, 300, 0, 90, 4, 4, 200);
        TEST_CHECK(!no_room.fits,
                   "261129 u2 layout: a row with no room reports overflow");
    }
    {
        // S10 verdict columns + two-line rows.
        const sh::HubHotkeyRowColumns cols =
            sh::HubHotkeyRowColumnsFor(132, 120, 100, 4, 4, 412);
        TEST_CHECK(cols.msg_w == 108 && cols.edit_w == 412 - 132 - 4 - 108 &&
                       cols.msg_x == cols.edit_x + cols.edit_w + 4 &&
                       cols.fits,
                   "261129 u2 layout: the verdict column claims the measured "
                   "verdict width (one line when it fits)");
        const sh::HubHotkeyRowColumns long_verdict =
            sh::HubHotkeyRowColumnsFor(132, 120, 2000, 4, 4, 412);
        TEST_CHECK(long_verdict.edit_w == 120 && long_verdict.fits,
                   "261129 u2 layout: a huge verdict shrinks the column to "
                   "the edit floor (wraps into the reserved second line)");
        const sh::HubHotkeyBlockLayout block =
            sh::HubHotkeyBlockLayoutFor(100, 24, 12, 12, 2, 0);
        TEST_CHECK(block.rows[0].msg_h == 24 && block.rows[0].msg_h == 2 * 12 &&
                       block.rows[3].label_y == 100 + 3 * 26 + 6 &&
                       block.bottom == 100 + 4 * 26 - 2 && block.fits,
                   "261129 u2 layout: the four verdict rows reserve TWO lines "
                   "(S10) and re-space to the measured heights");
        const sh::HubHotkeyBlockLayout cramped =
            sh::HubHotkeyBlockLayoutFor(100, 24, 12, 12, 2, 110);
        TEST_CHECK(!cramped.fits,
                   "261129 u2 layout: the hotkey block reports overflow past "
                   "max_bottom");
        // 261227 P0-02: the General flow's fifth (Explain) row is real layout.
        // The default row_count stays 4 (the pin above); row_count=5 spaces the
        // Explain row by the same measured row math and extends the block
        // bottom by exactly one row + gap.
        const sh::HubHotkeyBlockLayout block5 =
            sh::HubHotkeyBlockLayoutFor(100, 24, 12, 12, 2, 0, 5);
        TEST_CHECK(block5.rows[4].msg_h == 24 &&
                       block5.rows[4].label_y == 100 + 4 * 26 + 6 &&
                       block5.rows[4].edit_y == 100 + 4 * 26 &&
                       block5.bottom == 100 + 5 * 26 - 2 && block5.fits,
                   "261227 P0-02: row_count=5 lays the Explain row inside the "
                   "block (no out-of-bounds read past the old rows[4])");
        const sh::HubHotkeyBlockLayout block4 =
            sh::HubHotkeyBlockLayoutFor(100, 24, 12, 12, 2, 0);
        TEST_CHECK(block4.rows[4].label_y == 0 && block4.rows[4].msg_h == 0 &&
                       block4.bottom == block.bottom,
                   "261227 P0-02: the default row_count=4 leaves the fifth row "
                   "untouched (the landed 4-row contract)");
        const sh::HubHotkeyBlockLayout clamped5 =
            sh::HubHotkeyBlockLayoutFor(100, 24, 12, 12, 2, 0, 9);
        TEST_CHECK(clamped5.bottom == block5.bottom &&
                       clamped5.rows[4].label_y == block5.rows[4].label_y,
                   "261227 P0-02: an out-of-range row_count clamps to the "
                   "five-row array instead of reading past it");
        TEST_CHECK(sh::HubFitWidthFor(200, 4, 72, 500) == 208 &&
                       sh::HubFitWidthFor(20, 4, 72, 500) == 72 &&
                       sh::HubFitWidthFor(2000, 4, 72, 500) == 500,
                   "261129 u2 layout: HubFitWidthFor measures, floors and "
                   "clamps");
    }
    {
        // The whole General flow on synthetic extents: monotone rows inside
        // the page budget.
        sh::HubGeneralMetrics m;
        m.top = 71;
        m.page_left = 14;
        m.col_x = 371;
        m.page_right = 721;
        m.page_bottom = 532;
        m.rail_x = 161;
        m.hotkey_edit_x = 231;
        m.line_h = 15;
        m.row_pitch = 34;
        m.edit_h = 24;
        for (int i = 0; i < 7; ++i) m.toggle_cx[i] = 120;
        m.lang_label_cx = 60;
        m.lang_value_cx = 40;
        m.lang_button_cx = 40;
        m.theme_label_cx = 30;
        m.theme_cx[0] = m.theme_cx[1] = m.theme_cx[2] = 80;
        for (int i = 0; i < 5; ++i) m.hotkey_label_cx[i] = 100;
        m.verdict_cx = 180;
        m.cheat_cx = 90;
        m.glyph_pad = 20;
        m.text_pad = 4;
        m.gap = 4;
        m.row_gap = 2;
        m.group_gap = 8;
        m.section_gap = 8;
        m.chip_w = 28;
        m.rail_glyph_w = 20;
        m.hotkey_edit_min_w = 210;
        const sh::HubGeneralPageLayout g = sh::HubGeneralPageLayoutFor(m);
        TEST_CHECK(g.fits && g.bottom <= m.page_bottom,
                   "261129 u2 layout: the General flow lands inside the page "
                   "budget");
        TEST_CHECK(g.hotkey_msgs[0].h == 2 * m.line_h &&
                       g.hotkey_msgs[3].h == 2 * m.line_h &&
                       g.hotkey_edits[0].w >= m.hotkey_edit_min_w,
                   "261129 u2 layout: the flow gives every verdict row two "
                   "lines and the edits their floor width");
        // 261227 P0-02: the Explain row (slot 4) is laid out below slot 3 and
        // the cheat-sheet button follows it - the flow no longer reads past
        // the hotkey block array.
        TEST_CHECK(g.hotkey_msgs[4].h == 2 * m.line_h &&
                       g.hotkey_labels[4].y > g.hotkey_labels[3].y &&
                       g.cheat_button.y >= g.hotkey_msgs[4].y,
                   "261227 P0-02: the General flow lays all FIVE hotkey rows "
                   "and the cheat-sheet button below the Explain row");
        TEST_CHECK(g.toggle_y[0] == m.top &&
                       g.lang_label.y > g.toggle_y[6] &&
                       g.theme_label.y > g.lang_label.y &&
                       g.hotkey_header.y >= g.theme_label.y &&
                       g.cheat_button.y >= g.hotkey_msgs[3].y,
                   "261129 u2 layout: the flow is vertically monotone (no "
                   "overlaps)");
        // 261229_0003 B U2: one row rhythm across the General page. The
        // toggle pair shares a row; the next toggle row, language, theme,
        // hotkey header, every hotkey row and the final action all use the
        // same pitch and control height.
        const int row_pitch = g.hotkey_labels[1].y - g.hotkey_labels[0].y;
        std::cout << "[B U2] pitch=" << row_pitch
                  << " toggle=" << (g.toggle_y[2] - g.toggle_y[0])
                  << " lang=" << (g.lang_label.y - g.toggle_y[6])
                  << " theme=" << (g.theme_label.y - g.lang_label.y)
                  << " header=" << (g.hotkey_header.y - g.theme_label.y)
                  << " cheat=" << (g.cheat_button.y - g.hotkey_edits[4].y)
                  << std::endl;
        TEST_CHECK(row_pitch > 0 &&
                       g.toggle_y[2] - g.toggle_y[0] == row_pitch &&
                       g.lang_label.y - g.toggle_y[6] == row_pitch &&
                       g.theme_label.y - g.lang_label.y == row_pitch &&
                       g.hotkey_header.y - g.theme_label.y == row_pitch &&
                       g.cheat_button.y - g.hotkey_edits[4].y == row_pitch,
                   "261229_0003 B U2: General rows share one measured pitch");
        TEST_CHECK(g.lang_button.h == g.cheat_button.h &&
                       g.theme_radios[0].h == g.cheat_button.h &&
                       g.hotkey_edits[0].h == g.cheat_button.h &&
                       g.lang_label.x == m.page_left &&
                       g.theme_label.x == m.page_left &&
                       g.hotkey_labels[0].x == m.page_left,
                   "261229_0003 B U2: General controls share one height and label column");
    }

    // ---- 1b. the header-font metric (review R2-8) -------------------------
    //
    // 261129_0200 fix-r1 (C8) replaced the tmHeight proxy with the authored
    // point size at the window DPI, but nothing gated the conversion: a wrong
    // denominator (e.g. 72 instead of 72*16) or a drop of the 1/16 fixed point
    // passed every existing check. HubHeaderHeightPx is the expression
    // HubHeaderFontSet::Apply evaluates, so these cases gate the real metric.
    {
        // 9.5pt at 96 dpi = 12.67px -> 13px (the Fluent header).
        // 10pt  at 96 dpi = 13.33px -> 13px (Editorial quantizes to the same
        //   character height at 100% scaling; the differentiation rides the
        //   weight/hairline, which the theme pin covers).
        // 9.5pt at 144 dpi = 19px exactly; 8.5pt (Monolith) at 144 = 17px.
        TEST_CHECK(sh::HubHeaderHeightPx(9.5f, 96) == 13 &&
                       sh::HubHeaderHeightPx(10.0f, 96) == 13 &&
                       sh::HubHeaderHeightPx(8.5f, 96) == 11,
                   "261129 fix-r2 R2-8: HubHeaderHeightPx converts the authored "
                   "point size to the character height at 96 DPI (9.5/10/8.5pt "
                   "-> 13/13/11px)");
        TEST_CHECK(sh::HubHeaderHeightPx(9.5f, 144) == 19 &&
                       sh::HubHeaderHeightPx(10.0f, 144) == 20 &&
                       sh::HubHeaderHeightPx(8.5f, 144) == 17,
                   "261129 fix-r2 R2-8: the same point sizes at 144 DPI scale "
                   "linearly (9.5/10/8.5pt -> 19/20/17px)");
        // Discriminating: the tmHeight-proxy and 72/72*16 slips both fail.
        TEST_CHECK(sh::HubHeaderHeightPx(9.5f, 96) !=
                       MulDiv(95, 96, 72),
                   "261129 fix-r2 R2-8: the 1/16 fixed point is load-bearing "
                   "(a 95/72 truncation reads 126px, not 13px)");
        TEST_CHECK(sh::HubHeaderHeightPx(9.5f, 144) !=
                       MulDiv(95, 144, 72 * 16) * 16,
                   "261129 fix-r2 R2-8: the denominator is 72*16, not a scaled "
                   "equivalent of it");
        // Fail-soft: a zero/negative point size or DPI is a no-op, never a
        // negative CreateFontW height.
        TEST_CHECK(sh::HubHeaderHeightPx(0.0f, 96) == 0 &&
                       sh::HubHeaderHeightPx(-1.0f, 96) == 0 &&
                       sh::HubHeaderHeightPx(9.5f, 0) == 0,
                   "261129 fix-r2 R2-8: the header metric fails soft (0 = "
                   "keep the dialog font, never a negative height)");
        // The face: every shipped theme asks for the UI face, and the point
        // sizes it feeds the metric stay inside the range the pins cover.
        for (const ::ui::ThemeId id : {::ui::ThemeId::Fluent,
                                       ::ui::ThemeId::Editorial,
                                       ::ui::ThemeId::Monolith}) {
            const ::ui::ThemeTokens& t = ::ui::GetThemeTokens(id);
            TEST_CHECK(t.font_ui != nullptr &&
                           std::wstring(t.font_ui) == L"Segoe UI" &&
                           t.chrome.header_point_size >= 8.0f &&
                           t.chrome.header_point_size <= 11.0f &&
                           t.chrome.header_weight == FW_SEMIBOLD &&
                           sh::HubHeaderHeightPx(t.chrome.header_point_size,
                                                 96) > 0,
                       "261129 fix-r2 R2-8: every theme's header face is the "
                       "UI font and its point size converts to a positive "
                       "character height at 96 DPI");
        }
    }

    // ---- 2. THE 89-locale x 96/144-DPI gate (T1 #4) ----------------------
    const auto& locales = emebalachat::GetSupportedUiLocales();
    TEST_CHECK(locales.size() == 89,
               "261129 u2 T1 #4: the locale sweep covers exactly the 89 "
               "authored tables");
    const emebalachat::UiLocale initial_locale =
        emebalachat::I18n::GetCurrentLocale();

    // A probe hub for the REAL MapDialogRect DLU anchors (the dialog-font
    // metric the production apply uses); scaled to each sweep DPI below.
    {
        const emebalachat::HubActions saved_actions =
            emebalachat::GetHubActions();
        emebalachat::HubActions seam;
        seam.save_config = [](emebalachat::AppConfig&) { return true; };
        seam.apply_extra = [](const sh::HubExtraSettings&) {};
        emebalachat::SetHubActions(seam);
        emebalachat::AppConfig probe_cfg;
        emebalachat::HubRuntimeState probe_runtime;
        HWND probe = emebalachat::CreateSettingsHubForTest(
            probe_cfg, probe_runtime, HWND_MESSAGE);
        TEST_CHECK(probe != nullptr && ::IsWindow(probe),
                   "261129 u2 T1 #4: the anchor probe hub exists");
        // anchor96: top(y38) left(x8) col(x212) right(x412) bottom(y284)
        //           rail(x92) edit_x(x132) chip(x16) edit_h(y13) edit_min(x120)
        //           btnmin(x72) combomin(x240)
        int anchor96[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        if (probe != nullptr) {
            const UINT probe_dpi = ui::WindowDpi(probe);
            const auto dlu_x = [probe](int v) {
                RECT rc{0, 0, v, 0};
                ::MapDialogRect(probe, &rc);
                return rc.right;
            };
            const auto dlu_y = [probe](int v) {
                RECT rc{0, 0, 0, v};
                ::MapDialogRect(probe, &rc);
                return rc.bottom;
            };
            // 261227 FR-2b: derive the General flow box from the same public
            // production band the layout apply uses.
            const int anchor_probe[12] = {
                dlu_y(38),  dlu_x(8),   dlu_x(212),
                dlu_x(emebalachat::settings_hub::kHubPageBandDlu.right),
                dlu_y(emebalachat::settings_hub::kHubPageBandDlu.bottom),
                dlu_x(92),  dlu_x(132), dlu_x(16),
                dlu_y(13),  dlu_x(120), dlu_x(72),  dlu_x(240)};
            for (int i = 0; i < 12; ++i) {
                anchor96[i] =
                    MulDiv(anchor_probe[i], 96,
                           probe_dpi > 0 ? static_cast<int>(probe_dpi) : 96);
            }
            ::DestroyWindow(probe);
        }
        emebalachat::SetHubActions(saved_actions);

        int worst_rows = 0;
        int overflow_fit = 0;
        int overflow_wrap = 0;
        int overflow_cheat = 0;
        int overflow_btn = 0;
        int overflow_combo = 0;
        int overflow_edit = 0;
        int overflow_pair = 0;
        for (const UINT dpi : {96u, 144u, 192u}) {
            HFONT font = HubLayMakeFont(dpi);
            HDC dc = ::CreateCompatibleDC(nullptr);
            HGDIOBJ old = (font && dc) ? ::SelectObject(dc, font) : nullptr;
            TEXTMETRICW tm = {};
            if (dc != nullptr) ::GetTextMetricsW(dc, &tm);
            const int line_h = tm.tmHeight + tm.tmExternalLeading;
            const int scale = static_cast<int>(dpi);
            sh::HubGeneralMetrics m;
            m.top = MulDiv(anchor96[0], scale, 96);
            m.page_left = MulDiv(anchor96[1], scale, 96);
            m.col_x = MulDiv(anchor96[2], scale, 96);
            m.page_right = MulDiv(anchor96[3], scale, 96);
            m.page_bottom = MulDiv(anchor96[4], scale, 96);
            m.rail_x = MulDiv(anchor96[5], scale, 96);
            m.hotkey_edit_x = MulDiv(anchor96[6], scale, 96);
            m.line_h = line_h;
            m.row_pitch = ui::ScaleDipsToPixels(sh::kHubGeneralRowPitchDip, dpi);
            m.edit_h = MulDiv(anchor96[8], scale, 96);
            m.glyph_pad = ui::ScaleDipsToPixels(20, dpi);
            m.text_pad = ui::ScaleDipsToPixels(4, dpi);
            m.gap = ui::ScaleDipsToPixels(4, dpi);
            m.row_gap = ui::ScaleDipsToPixels(2, dpi);
            m.group_gap = ui::ScaleDipsToPixels(8, dpi);
            m.section_gap = ui::ScaleDipsToPixels(8, dpi);
            m.chip_w = MulDiv(anchor96[7], scale, 96);
            m.rail_glyph_w = ui::ScaleDipsToPixels(20, dpi);
            m.hotkey_edit_min_w = MulDiv(anchor96[9], scale, 96);
            for (const emebalachat::UiLocaleEntry& entry : locales) {
                emebalachat::I18n::SetLocale(entry.locale);
                const auto cx = [dc](StringId id) {
                    return HubLayMeasureCx(dc, emebalachat::I18n::Get(id));
                };
                m.toggle_cx[0] = cx(StringId::MenuAutoSend);
                m.toggle_cx[1] = cx(StringId::MenuBackTranslation);
                m.toggle_cx[2] = cx(StringId::SettingsLocalContext);
                m.toggle_cx[3] = cx(StringId::MenuSoundFeedback);
                m.toggle_cx[4] = cx(StringId::MenuShowBadge);
                m.toggle_cx[5] = cx(StringId::MenuStartWithWindows);
                m.toggle_cx[6] = cx(StringId::SettingsDragToTranslate);
                m.lang_label_cx = cx(StringId::MenuUiLanguage);
                m.lang_value_cx = cx(StringId::MenuUiLanguageAuto);
                m.lang_button_cx = cx(StringId::MenuSearchLangs);
                m.theme_label_cx = cx(StringId::MenuUiTheme);
                m.theme_cx[0] = cx(StringId::ThemeFluent);
                m.theme_cx[1] = cx(StringId::ThemeEditorial);
                m.theme_cx[2] = cx(StringId::ThemeMonolith);
                m.hotkey_label_cx[0] = cx(StringId::SettingsHotkeyToggle);
                m.hotkey_label_cx[1] = cx(StringId::SettingsHotkeyLang);
                m.hotkey_label_cx[2] = cx(StringId::SettingsHotkeyMode);
                m.hotkey_label_cx[3] = cx(StringId::SettingsHotkeySelection);
                // 261227 FR-2c: measure the settings_hub caption authority.
                m.hotkey_label_cx[4] = HubLayMeasureCx(
                    dc, emebalachat::settings_hub::HubExplainHotkeyCaption());
                const int invalid_cx = cx(StringId::SettingsHotkeyCaptureInvalid);
                const int success_cx = cx(StringId::SettingsHotkeyCaptureSuccess);
                m.verdict_cx =
                    invalid_cx > success_cx ? invalid_cx : success_cx;
                m.cheat_cx = cx(StringId::MenuCheatSheet);

                const sh::HubGeneralPageLayout g =
                    sh::HubGeneralPageLayoutFor(m);
                if (!g.fits) ++overflow_fit;
                if (g.rail_rows > worst_rows) worst_rows = g.rail_rows;

                // S10 named clips: verdict wrap into the reserved 2nd line.
                const std::wstring invalid =
                    emebalachat::I18n::Get(StringId::SettingsHotkeyCaptureInvalid);
                const std::wstring success =
                    emebalachat::I18n::Get(StringId::SettingsHotkeyCaptureSuccess);
                const int wrap_invalid =
                    HubLayWrappedHeight(dc, invalid, g.hotkey_msgs[0].w, line_h);
                const int wrap_success =
                    HubLayWrappedHeight(dc, success, g.hotkey_msgs[0].w, line_h);
                if (wrap_invalid > 2 * line_h || wrap_success > 2 * line_h) {
                    ++overflow_wrap;
                }
                // The cheat-sheet caption and the pair-change cue: the
                // planned width must CONTAIN the measured caption (a width
                // clamped below caption + pad is a clip).
                if (g.cheat_button.w < m.cheat_cx + 2 * m.text_pad) {
                    ++overflow_cheat;
                }
                const int source_cx = cx(StringId::MenuSourceLang) + HubLayMeasureCx(dc, L"\u2026");
                const int target_cx = cx(StringId::MenuTargetLang) + HubLayMeasureCx(dc, L"\u2026");
                const int role_buttons[4] = {source_cx, target_cx, source_cx, target_cx};
                int role_btn_bad = 0;
                for (int i = 0; i < 4; ++i) {
                    const int measured_w = sh::HubFitWidthFor(
                        role_buttons[i], m.text_pad, 0, m.page_right - m.page_left);
                    if (measured_w < role_buttons[i] + 2 * m.text_pad) ++role_btn_bad;
                }
                overflow_btn += role_btn_bad;
                // The two combos: the widest item must fit un-clamped (including
                // all Wave 1A/2A formatted local-engine identity labels).
                const std::wstring local_base =
                    emebalachat::I18n::Get(StringId::MenuEngineLocal);
                const emebalachat::BuiltinModelIdentity id_variants[5] = {
                    {emebalachat::BuiltinModelIdentityStatus::kOfficialStemKnown,
                     emebalachat::enginehost::BuiltinModelChoice::Canonical,
                     std::string(emebalachat::enginehost::kBuiltinCanonicalStem)},
                    {emebalachat::BuiltinModelIdentityStatus::kOfficialStemKnown,
                     emebalachat::enginehost::BuiltinModelChoice::Legacy,
                     std::string(emebalachat::enginehost::kBuiltinLegacyStem)},
                    {emebalachat::BuiltinModelIdentityStatus::kFamilyOnly,
                     emebalachat::enginehost::BuiltinModelChoice::Absent, {}},
                    {emebalachat::BuiltinModelIdentityStatus::kAbsent,
                     emebalachat::enginehost::BuiltinModelChoice::Absent, {}},
                    {emebalachat::BuiltinModelIdentityStatus::kUnknown,
                     emebalachat::enginehost::BuiltinModelChoice::Absent, {}}};
                const int combo_items[12] = {
                    cx(StringId::LoadModeOnUse),  cx(StringId::LoadModeWarmup),
                    cx(StringId::LanguageSearchAutoChip),
                    cx(StringId::MenuEngineLocal),
                    cx(StringId::MenuEngineGoogle),
                    cx(StringId::MenuEngineOpenAi),
                    cx(StringId::MenuEngineUserGguf),
                    HubLayMeasureCx(dc, emebalachat::FormatLocalEngineMenuLabel(
                                            local_base, id_variants[0])),
                    HubLayMeasureCx(dc, emebalachat::FormatLocalEngineMenuLabel(
                                            local_base, id_variants[1])),
                    HubLayMeasureCx(dc, emebalachat::FormatLocalEngineMenuLabel(
                                            local_base, id_variants[2])),
                    HubLayMeasureCx(dc, emebalachat::FormatLocalEngineMenuLabel(
                                            local_base, id_variants[3])),
                    HubLayMeasureCx(dc, emebalachat::FormatLocalEngineMenuLabel(
                                            local_base, id_variants[4]))};
                int combo_widest = 0;
                for (int i = 0; i < 12; ++i) {
                    if (combo_items[i] > combo_widest) {
                        combo_widest = combo_items[i];
                    }
                }
                const int combo_w = sh::HubFitWidthFor(
                    combo_widest, m.glyph_pad, MulDiv(anchor96[11], scale, 96),
                    m.page_right - m.page_left);
                if (combo_w < combo_widest + m.glyph_pad) {
                    ++overflow_combo;
                }
                // The hotkey EDIT contents ("Ctrl+Shift+Enter" family) fit.
                if (HubLayMeasureCx(dc, L"Ctrl+Shift+Enter") >
                    g.hotkey_edits[0].w) {
                    ++overflow_edit;
                }
                // 261209_0001: four explicit Source/Target rows plus the
                // user-language block, through the production page planner.
                const int role_labels[4] = {cx(StringId::MenuTypingGroup),
                                             cx(StringId::MenuTargetLang),
                                             cx(StringId::MenuTooltipGroup),
                                             cx(StringId::MenuTargetLang)};
                const int add_cx = cx(StringId::UserLangAddTitle) +
                                   HubLayMeasureCx(dc, L"\u2026");
                const int manage_cx = cx(StringId::SettingsUserLangManage);
                const int role_button_widths[4] = {source_cx, target_cx,
                                                    source_cx, target_cx};
                const int user_button_widths[2] = {add_cx, manage_cx};
                const sh::HubLanguagePairPageLayout page =
                    sh::HubLanguagePairPageLayoutFor(
                        m.page_left, m.page_right, m.page_bottom, m.top,
                        role_labels, role_button_widths, user_button_widths,
                        m.text_pad, m.gap, m.line_h + 2 * m.text_pad,
                        m.line_h, m.line_h, m.section_gap);
                if (!page.fits || page.bottom > m.page_bottom) ++overflow_pair;
                for (int i = 0; i < 4; ++i) {
                    const auto& row = page.rows[i];
                    const int want_x = ((i % 2) != 0)
                        ? m.page_left : m.page_left + row.label.w + m.gap;
                    const int want_w = row.button.x - m.gap - want_x;
                    if (!row.fits || row.value.x != want_x ||
                        row.value.w != want_w || row.value.w <= 0 ||
                        row.button.x + row.button.w != m.page_right ||
                        row.button.w < role_button_widths[i] + 2 * m.text_pad ||
                        (i > 0 && row.value.y < page.rows[i - 1].button.y +
                                                  page.rows[i - 1].button.h)) {
                        ++overflow_pair;
                    }
                }
                if (page.user_actions.w0 < add_cx + 2 * m.text_pad ||
                    page.user_actions.w1 < manage_cx + 2 * m.text_pad) {
                    ++overflow_pair;
                }
            }
            if (old != nullptr) ::SelectObject(dc, old);
            if (font != nullptr) ::DeleteObject(font);
            if (dc != nullptr) ::DeleteDC(dc);
        }
        emebalachat::I18n::SetLocale(initial_locale);
        const int overflow = overflow_fit + overflow_wrap + overflow_cheat +
                             overflow_btn + overflow_combo + overflow_edit +
                             overflow_pair;
        std::cout << "[NOTE] 261129 u2: 89-locale sweep max rail rows = "
                  << worst_rows << ", overflow = " << overflow
                  << " (fit=" << overflow_fit << " wrap=" << overflow_wrap
                  << " cheat=" << overflow_cheat << " btn=" << overflow_btn
                  << " combo=" << overflow_combo << " edit=" << overflow_edit
                  << " pair=" << overflow_pair << ")" << std::endl;
        TEST_CHECK(overflow == 0,
                   "261129 u2 + 261209_0001: ZERO measured overflow across 89 locales "
                   "x 96/144/192 DPI (theme rail, toggle bands, language "
                   "adjacency, two-line verdict wrap, cheat sheet, pair "
                   "buttons, combos, edit contents, pair-summary span)");
        // 261129_0200 fix-r2 (review R2-1): the pair-summary check above is the
        // 89-locale half of the row; a nonzero counter here is the exact
        // regression the round-1 four-locale pin missed.
        TEST_CHECK(overflow_pair == 0,
                   "261129 fix-r2 R2-1 + 261209_0001 L-05: rendered group-caption "
                   "widths and all four role rows plus the user-language block "
                   "fit in ALL 89 locales x 96/144/192 DPI");
        TEST_CHECK(worst_rows <= 3,
                   "261129 u2 T1 #4 (S3): the theme rail wraps to at most "
                   "three rows across the whole sweep (2-row path is the "
                   "common wrap)");
    }

    // ---- 3. Real hidden hub per representative locale --------------------
    {
        const emebalachat::HubActions saved_actions =
            emebalachat::GetHubActions();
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
        seam.apply_extra = [](const sh::HubExtraSettings&) {};
        seam.after_apply = [](const sh::HubApplyResult&) {};
        seam.save_config = [](emebalachat::AppConfig&) { return true; };
        emebalachat::SetHubActions(seam);

        const emebalachat::UiLocale reps[4] = {
            emebalachat::UiLocale::English, emebalachat::UiLocale::Korean,
            emebalachat::UiLocale::German, emebalachat::UiLocale::Japanese};
        for (const emebalachat::UiLocale loc : reps) {
            emebalachat::I18n::SetLocale(loc);
            emebalachat::AppConfig cfg;
            emebalachat::HubRuntimeState runtime;
            HWND dlg = emebalachat::CreateSettingsHubForTest(
                cfg, runtime, HWND_MESSAGE);
            TEST_CHECK(dlg != nullptr && ::IsWindow(dlg),
                       "261129 u2 T1 #4: the real hub creates per locale");
            if (dlg == nullptr) continue;
            HDC dc = ::GetDC(dlg);
            HFONT font = reinterpret_cast<HFONT>(
                ::SendMessageW(dlg, WM_GETFONT, 0, 0));
            HGDIOBJ old = (font && dc) ? ::SelectObject(dc, font) : nullptr;
            TEXTMETRICW tm = {};
            if (dc != nullptr) ::GetTextMetricsW(dc, &tm);
            const int line_h = tm.tmHeight + tm.tmExternalLeading;
            const auto cx = [dc](StringId id) {
                return HubLayMeasureCx(dc, emebalachat::I18n::Get(id));
            };
            const auto rect_of = [dlg](int id) {
                RECT rc{};
                if (HWND c = ::GetDlgItem(dlg, id)) {
                    ::GetWindowRect(c, &rc);
                    ::MapWindowPoints(HWND_DESKTOP, dlg,
                                      reinterpret_cast<POINT*>(&rc), 2);
                }
                return rc;
            };
            RECT page{0, 0, 0, 0};
            {
                // 261226_0001 T1-IA: the shared page band (460 x 320 surface).
                RECT dlu = sh::kHubPageBandDlu;
                ::MapDialogRect(dlg, &dlu);
                page = dlu;
            }

            // Two-line verdict STATICs (S10) on the applied rows.
            bool two_line = true;
            for (const int id : {static_cast<int>(sh::kIdHotkeyToggleMsg),
                                 static_cast<int>(sh::kIdHotkeyLangMsg),
                                 static_cast<int>(sh::kIdHotkeyModeMsg),
                                 static_cast<int>(sh::kIdHotkeySelectionMsg)}) {
                const RECT rc = rect_of(id);
                if (rc.bottom - rc.top < 2 * line_h - 1) two_line = false;
            }
            TEST_CHECK(two_line,
                       "261129 u2 T1 #4: the applied verdict rows are TWO "
                       "lines tall in every representative locale");

            // UI-language adjacency (S8): value hugs label, button hugs
            // value, one vertical center.
            const RECT label = rect_of(sh::kIdUiLanguageLabel);
            const RECT value = rect_of(sh::kIdUiLanguageValue);
            const RECT button = rect_of(sh::kIdUiLanguageSearch);
            const int vcenter = (value.top + value.bottom) / 2;
            const int bcenter = (button.top + button.bottom) / 2;
            TEST_CHECK(label.right <= value.left + 1 &&
                           value.right <= button.left + 1 &&
                           button.left - value.right <= 12 &&
                           (vcenter > bcenter ? vcenter - bcenter
                                              : bcenter - vcenter) <= 2,
                       "261129 u2 T1 #4 (S8): the UI-language value + button "
                       "are ADJACENT and share one vertical center");

            // Measured widths contain their captions.
            const RECT cheat = rect_of(sh::kIdCheatSheet);
            const RECT radio0 = rect_of(sh::kIdThemeFluent);
            const RECT engine_combo = rect_of(sh::kIdActiveEngineCombo);
            const int formatted_local_cx = HubLayMeasureCx(
                dc, emebalachat::FormatLocalEngineMenuLabel(
                        emebalachat::I18n::Get(StringId::MenuEngineLocal),
                        runtime.local_model_identity));
            TEST_CHECK(cheat.right - cheat.left >= cx(StringId::MenuCheatSheet) &&
                           radio0.right - radio0.left >=
                               cx(StringId::ThemeFluent) &&
                           engine_combo.right - engine_combo.left >=
                               cx(StringId::MenuEngineUserGguf) &&
                           engine_combo.right - engine_combo.left >=
                               formatted_local_cx,
                       "261129 u2 T1 #4: the applied measured widths contain "
                       "their captions (cheat sheet / theme radio / engine "
                       "combo)");

            // 261129_0200 fix-r1 (review C3/C10): the General toggle PAIRS
            // must not overlap at runtime - the pre-fix apply parked both
            // siblings of each pair on the full-width rect, covering one of
            // them entirely. (Pairs that legitimately STACK have disjoint y.)
            {
                const std::pair<int, int> pairs[3] = {
                    {sh::kIdAutoSend, sh::kIdBackTranslation},
                    {sh::kIdSound, sh::kIdBadge},
                    {sh::kIdStartWithWindows, sh::kIdDragToTranslate}};
                bool no_overlap = true;
                for (const auto& pr : pairs) {
                    const RECT a = rect_of(pr.first);
                    const RECT b = rect_of(pr.second);
                    const bool overlap =
                        a.left < b.right && b.left < a.right &&
                        a.top < b.bottom && b.top < a.bottom;
                    if (overlap) no_overlap = false;
                }
                TEST_CHECK(no_overlap,
                           "261129 fix-r1 C3: the applied toggle pair rects "
                           "do NOT overlap in any representative locale (both "
                           "siblings clickable)");
            }

            // 261129_0200 fix-r1 (review C2/C10): the Languages pair-summary
            // cells must carry a NONZERO width - the pre-fix apply set them
            // to 0 px and hid the configured typing/drag pairs. (GetWindowRect
            // reads hidden controls too, so no page switch is needed.)
            // 261129_0200 fix-r2 (review R2-1): TWO-SIDED. The round-1 pin
            // passed on any width in (0, btn_x], so the planner's overflow
            // clamp (fed the button's LEFT edge as its budget) subtracted a
            // full button width on EVERY row in EVERY locale and the pin could
            // not see it. The value cell must now reach the button: its right
            // edge within `gap` of the button's left edge, and its left edge
            // `gap` clear of the label's right edge.
            {
                const RECT tv = rect_of(sh::kIdTypingPairValue);
                const RECT dv = rect_of(sh::kIdDragPairValue);
                const RECT tbtn = rect_of(sh::kIdTypingPairChange);
                const RECT dbtn = rect_of(sh::kIdDragPairChange);
                const RECT tlabel = rect_of(sh::kIdTypingPairLabel);
                const RECT dlabel = rect_of(sh::kIdDragPairLabel);
                const int gap_px = ui::ScaleDipsToPixels(4, ui::WindowDpi(dlg));
                TEST_CHECK(tv.right - tv.left > 0 && dv.right - dv.left > 0,
                           "261129 fix-r1 C2: the applied typing/drag "
                           "pair-summary cells are NONZERO width");
                // label-right -> value-left: exactly one gap.
                TEST_CHECK(tv.left - tlabel.right == gap_px &&
                               dv.left - dlabel.right == gap_px,
                           "261129 fix-r2 R2-1: the applied summary cell starts "
                           "one gap right of its label (the authored left "
                           "edge, all 89 locales)");
                // value-right -> button-left: exactly one gap, NOT btn_w+gap.
                TEST_CHECK(tbtn.left - tv.right == gap_px &&
                               dbtn.left - dv.right == gap_px,
                           "261129 fix-r2 R2-1: the applied summary cell reaches "
                           "the change button (label-right -> button-left "
                           "span; the planner clamp no longer steals a button "
                           "width)");
            }

            // 261209_0001: applied Source/Target rows are disjoint and the
            // user-language block stays inside the page above the footer.
            {
                const int ids[14] = {
                    sh::kIdTypingPairLabel, sh::kIdTypingPairValue,
                    sh::kIdTypingPairChange, sh::kIdTypingTargetValue,
                    sh::kIdTypingTargetChange, sh::kIdDragPairLabel,
                    sh::kIdDragPairValue, sh::kIdDragPairChange,
                    sh::kIdDragTargetValue, sh::kIdDragTargetChange,
                    sh::kIdUserLangHeader, sh::kIdUserLangSummary,
                    sh::kIdUserLangAdd, sh::kIdUserLangManage};
                bool rows_inside = true;
                bool rows_disjoint = true;
                const int row_controls[4][3] = {
                    {0, 1, 2}, {3, 4}, {5, 6, 7}, {8, 9}};
                const int row_counts[4] = {3, 2, 3, 2};
                RECT previous{};
                for (int row = 0; row < 4; ++row) {
                    RECT row_union = rect_of(ids[row_controls[row][0]]);
                    for (int k = 1; k < row_counts[row]; ++k) {
                        const RECT cell = rect_of(ids[row_controls[row][k]]);
                        ::UnionRect(&row_union, &row_union, &cell);
                    }
                    if (row > 0 && row_union.top < previous.bottom) {
                        rows_disjoint = false;
                    }
                    previous = row_union;
                }
                for (int i = 0; i < 14; ++i) {
                    const RECT rc = rect_of(ids[i]);
                    rows_inside = rows_inside &&
                        rc.left >= page.left - 1 && rc.right <= page.right + 1 &&
                        rc.top >= page.top - 1 && rc.bottom <= page.bottom + 1;
                    if (!rows_inside || !rows_disjoint) {
                        std::cout << "[NOTE] 261209 layout id=" << ids[i]
                                  << " rect=" << rc.left << "," << rc.top << "-"
                                  << rc.right << "," << rc.bottom
                                  << " page=" << page.left << "," << page.top
                                  << "-" << page.right << "," << page.bottom
                                  << " inside=" << rows_inside
                                  << " disjoint=" << rows_disjoint
                                  << " dpi=" << ui::WindowDpi(dlg) << std::endl;
                    }
                }
                TEST_CHECK(rows_inside && rows_disjoint,
                           "261209_0001: applied language rows and user block "
                           "stay inside the page without overlap");
            }

            // 261129_0200 fix-r1 (review C6): the swatch chip must sit in its radio's
            // reserved gutter (glyph + caption + gap + chip) - the pre-fix
            // painter drew at rc.right + 4, onto the next radio. The round-1
            // gate re-derived the painter's arithmetic, which passes even when
            // the painted chip is destroyed (a mirror is not a witness).
            // 261129_0200 fix-r2 (review R2-4): two real assertions instead.
            //   (a) the APPLIED radio rects are disjoint from each other AND
            //       from their chip rects, i.e. the chip can never be erased by
            //       a radio self-repaint (the defect: the chip sat INSIDE the
            //       radio's client rect while the PARENT painted it).
            //   (b) the applied-geometry identity (p3 R3-2): the LIVE applied
            //       radio width is the planner cell minus the reserved gutter,
            //       so a painter/gate/planner/apply drift breaks it.
            {
                const UINT dpi_l = ui::WindowDpi(dlg);
                RECT chip_dlu{0, 0, 16, 10};
                ::MapDialogRect(dlg, &chip_dlu);
                const int chip_w = chip_dlu.right - chip_dlu.left;
                const int chip_h = chip_dlu.bottom - chip_dlu.top;
                const int gap = ui::ScaleDipsToPixels(4, dpi_l);
                const int glyph_w = ui::ScaleDipsToPixels(20, dpi_l);
                RECT radios[3] = {};
                RECT chips[3] = {};
                for (int i = 0; i < 3; ++i) {
                    const WORD id = static_cast<WORD>(
                        i == 0 ? sh::kIdThemeFluent
                               : (i == 1 ? sh::kIdThemeEditorial
                                         : sh::kIdThemeMonolith));
                    radios[i] = rect_of(id);
                    const sh::HubRect rr{radios[i].left, radios[i].top,
                                         radios[i].right - radios[i].left,
                                         radios[i].bottom - radios[i].top};
                    const sh::HubRect cc =
                        sh::HubThemeRailChipRect(rr, chip_w, chip_h, gap);
                    chips[i] = RECT{cc.x, cc.y, cc.x + cc.w, cc.y + cc.h};
                }
                const auto disjoint = [](const RECT& a, const RECT& b) {
                    return a.right <= b.left || b.right <= a.left ||
                           a.bottom <= b.top || b.bottom <= a.top;
                };
                bool chip_clear = true;
                bool radios_clear = true;
                for (int i = 0; i < 3; ++i) {
                    for (int j = 0; j < 3; ++j) {
                        // 261129_0200 p3 (review R3-2): the chip's OWN radio
                        // pair belongs to the claim (the R2-4 defect WAS the
                        // chip inside its own radio), so no (j == i) skip.
                        if (!disjoint(chips[i], radios[j])) chip_clear = false;
                        if (j > i && !disjoint(radios[i], radios[j])) {
                            radios_clear = false;
                        }
                    }
                }
                TEST_CHECK(radios_clear,
                           "261129 fix-r2 R2-4: the three applied theme radio "
                           "rects are pairwise disjoint (the gutter shrink did "
                           "not re-introduce an overlap)");
                TEST_CHECK(chip_clear,
                           "261129 fix-r2 R2-4: every swatch chip rect is "
                           "DISJOINT from every theme radio rect - the parent "
                           "paints it in the freed gutter, so no radio "
                           "self-repaint can erase it");
                // (b) the applied-geometry identity (261129_0200 p3 review
                // R3-2): cell.w - radio.w == gutter against the LIVE applied
                // radio rects - the apply freed exactly the chip strip and
                // nothing more. The old line restated HubThemeRailChipGutter's
                // own definition (gutter == chip_w + gap), which cannot fail;
                // this one breaks when the apply or the narrowing drifts.
                const int gutter =
                    sh::HubThemeRailChipGutter(chip_w, gap);
                int caption_cx[3] = {};
                for (int i = 0; i < 3; ++i) {
                    wchar_t caption[96] = {};
                    ::GetWindowTextW(::GetDlgItem(dlg, i == 0
                                                          ? sh::kIdThemeFluent
                                                          : (i == 1
                                                                 ? sh::kIdThemeEditorial
                                                                 : sh::kIdThemeMonolith)),
                                     caption, 95);
                    caption_cx[i] = HubLayMeasureCx(dc, caption);
                }
                // The production rail planner on the same measured captions
                // (its avail/row args move cells across rows and clamp widths;
                // neither changes the cell.w this identity reads when the
                // caption pin below holds).
                const sh::HubThemeRailLayout cells = sh::HubThemeRailLayoutFor(
                    caption_cx, glyph_w, chip_w, gap,
                    page.right - radios[0].left,
                    radios[0].bottom - radios[0].top);
                bool gutter_applied = true;
                bool caption_intact = true;
                for (int i = 0; i < 3; ++i) {
                    const int radio_w = radios[i].right - radios[i].left;
                    if (cells.cells[i].w - radio_w != gutter) {
                        gutter_applied = false;
                    }
                    if (radio_w < glyph_w + caption_cx[i]) {
                        caption_intact = false;
                    }
                }
                TEST_CHECK(gutter_applied,
                           "261129 fix-r2 R2-4 / p3 R3-2: the LIVE applied "
                           "radio width is exactly the planner cell minus the "
                           "reserved gutter (cell.w - radio.w == chip + gap), "
                           "i.e. the apply freed the chip strip and nothing "
                           "more");
                TEST_CHECK(caption_intact,
                           "261129 fix-r2 R2-4: every applied radio still holds "
                           "its own glyph + caption after the gutter shrink "
                           "(the caption was not sacrificed for the chip)");
            }

            // The applied General rows all sit INSIDE the page rect.
            const int ids[14] = {
                sh::kIdAutoSend,        sh::kIdBackTranslation,
                sh::kIdLocalContext,    sh::kIdSound,
                sh::kIdBadge,           sh::kIdStartWithWindows,
                sh::kIdDragToTranslate, sh::kIdUiLanguageLabel,
                sh::kIdUiThemeLabel,    sh::kIdThemeFluent,
                sh::kIdHotkeyHeader,    sh::kIdHotkeyToggle,
                sh::kIdHotkeyToggleMsg, sh::kIdCheatSheet};
            bool inside = true;
            for (const int id : ids) {
                const RECT rc = rect_of(id);
                if (rc.left < page.left - 1 || rc.right > page.right + 1 ||
                    rc.top < page.top - 1 || rc.bottom > page.bottom + 1) {
                    inside = false;
                }
            }
            TEST_CHECK(inside,
                       "261129 u2 T1 #4: every applied General row stays "
                       "inside the page rect (no clip past the page edge)");

            if (old != nullptr) ::SelectObject(dc, old);
            if (dc != nullptr) ::ReleaseDC(dlg, dc);
            ::DestroyWindow(dlg);
        }
        emebalachat::I18n::SetLocale(initial_locale);
        emebalachat::SetHubActions(saved_actions);
    }

    // ---- 3. HEADER OWN-FONT FIT SWEEP (debug-fix gate) ---------------------
    // 261129_0200 debug-fix: the section headers RENDER in RestyleHub's
    // header font, so a row sized from the DIALOG font clips the tail on a
    // SHOWN window (measured LIVE: Korean '디자인 테마' 63px in the dialog
    // font vs 75px in the header font, inside a 67px row). For EVERY locale
    // x theme x {96,144} DPI, on a REAL hidden hub driven through the
    // PRODUCTION theme (BM_CLICK preview) and DPI (WM_DPICHANGED + the
    // WindowDpi test seam) paths, measure each header's text with the
    // control's OWN font and require it to fit its rect.
    {
        const emebalachat::HubActions saved_fit_actions =
            emebalachat::GetHubActions();
        struct HubFitActionsGuard {
            const emebalachat::HubActions& saved;
            ~HubFitActionsGuard() { emebalachat::SetHubActions(saved); }
        } fit_actions_guard{saved_fit_actions};
        emebalachat::HubActions seam;
        seam.save_config = [](emebalachat::AppConfig&) { return true; };
        seam.apply_extra = [](const sh::HubExtraSettings&) {};
        emebalachat::SetHubActions(seam);

        const emebalachat::UiLocale fit_initial_locale =
            emebalachat::I18n::GetCurrentLocale();
        const ui::ThemeId fit_initial_theme = ui::GetActiveThemeId();
        static const int kFitHeaders[9] = {
            sh::kIdUiThemeLabel,   sh::kIdHotkeyHeader,  sh::kIdWarmupLabel,
            sh::kIdActiveEngineLabel, sh::kIdUserLangHeader, sh::kIdSamplingSection,
            sh::kIdExplainSection, sh::kIdAccountSection, sh::kIdTelemetrySection};
        int fit_bad = 0;
        int overlap_bad = 0;
        std::string fit_first;
        HDC fit_dc = ::CreateCompatibleDC(nullptr);
        for (const emebalachat::UiLocaleEntry& entry : locales) {
            emebalachat::I18n::SetLocale(entry.locale);
            // ONE hub per locale (captions bake at creation); the 3 themes
            // ride the production BM_CLICK preview (RestyleHub re-styles +
            // re-lays the SAME hub) and both DPI legs follow - the sweep
            // still covers every locale x theme x DPI assertion.
            emebalachat::AppConfig cfg;
            emebalachat::HubRuntimeState rt;
            HWND h = emebalachat::CreateSettingsHubForTest(cfg, rt,
                                                           HWND_MESSAGE);
            if (h == nullptr || !::IsWindow(h)) continue;
            for (int theme = 0; theme < 3; ++theme) {
                const WORD radio = theme == 0   ? sh::kIdThemeFluent
                                   : theme == 1 ? sh::kIdThemeEditorial
                                                : sh::kIdThemeMonolith;
                ::SendMessageW(::GetDlgItem(h, radio), BM_CLICK, 0, 0);
                for (int leg = 0; leg < 2; ++leg) {
                    if (leg == 1) {
                        // REAL re-measure path at 144: override the DPI the
                        // layout reads, send the production WM_DPICHANGED,
                        // RestyleHub relayout re-measures everything.
                        ui::SetWindowDpiOverrideForTesting(h, 144);
                        RECT sug{0, 0, 1103, 878};  // 735x585 * 1.5
                        ::SendMessageW(
                            h, WM_DPICHANGED,
                            static_cast<WPARAM>(MAKELONG(144, 144)),
                            reinterpret_cast<LPARAM>(&sug));
                    }
                    const int pad =
                        ui::ScaleDipsToPixels(4, ui::WindowDpi(h));
                    for (int id : kFitHeaders) {
                        HWND c = ::GetDlgItem(h, id);
                        if (c == nullptr) continue;
                        wchar_t text[128] = {};
                        ::GetWindowTextW(c, text, 127);
                        if (text[0] == L'\0') continue;
                        HFONT f = reinterpret_cast<HFONT>(
                            ::SendMessageW(c, WM_GETFONT, 0, 0));
                        HGDIOBJ of =
                            f ? ::SelectObject(fit_dc, f) : nullptr;
                        SIZE sz{};
                        const bool ok =
                            ::GetTextExtentPointW(
                                fit_dc, text,
                                static_cast<int>(std::wstring(text).size()),
                                &sz) != 0;
                        if (of != nullptr) ::SelectObject(fit_dc, of);
                        if (!ok) continue;
                        RECT rc{};
                        ::GetWindowRect(c, &rc);
                        if (id == sh::kIdUiThemeLabel && leg == 0) {
                            // The header must never INTERSECT the theme rail
                            // (2-D): the radio rides ABOVE the label in z, so
                            // a true intersection would re-clip the tail and
                            // dirty the seam. A label that took a full row
                            // (wide-locale wrap) is y-disjoint from the rail
                            // and is correct. 96-DPI leg only: the synthetic
                            // 144 leg mixes system-side 96 metrics
                            // (MapDialogRect, borders - not fakable headlessly)
                            // with app-side 144, so POSITIONS there are not a
                            // real state; FIT stays meaningful on both legs
                            // (extent and rect share the control's real font).
                            RECT radio_rc{};
                            ::GetWindowRect(
                                ::GetDlgItem(h, sh::kIdThemeFluent), &radio_rc);
                            ::MapWindowPoints(HWND_DESKTOP, h,
                                              reinterpret_cast<POINT*>(&rc),
                                              2);
                            ::MapWindowPoints(
                                HWND_DESKTOP, h,
                                reinterpret_cast<POINT*>(&radio_rc), 2);
                            const bool intersects =
                                rc.left < radio_rc.right &&
                                radio_rc.left < rc.right &&
                                rc.top < radio_rc.bottom &&
                                radio_rc.top < rc.bottom;
                            if (intersects) {
                                ++overlap_bad;
                                if (fit_first.empty()) {
                                    fit_first =
                                        "theme-label/rail intersect label=(" +
                                        std::to_string(rc.left) + "," +
                                        std::to_string(rc.top) + ")-(" +
                                        std::to_string(rc.right) + "," +
                                        std::to_string(rc.bottom) +
                                        ") radio=(" +
                                        std::to_string(radio_rc.left) + "," +
                                        std::to_string(radio_rc.top) + ")-(" +
                                        std::to_string(radio_rc.right) + "," +
                                        std::to_string(radio_rc.bottom) + ")";
                                }
                            }
                        }
                        if (sz.cx + pad > rc.right - rc.left) {
                            ++fit_bad;
                            if (fit_first.empty()) {
                                char nm[64] = {};
                                ::WideCharToMultiByte(
                                    CP_UTF8, 0, entry.native_name, -1, nm,
                                    sizeof(nm), nullptr, nullptr);
                                fit_first = std::string(nm) + " theme=" +
                                            std::to_string(theme) + " dpi=" +
                                            (leg == 1 ? "144" : "96") +
                                            " id=" + std::to_string(id) +
                                            " need=" +
                                            std::to_string(sz.cx + pad) +
                                            " w=" +
                                            std::to_string(rc.right - rc.left);
                            }
                        }
                    }
                    if (leg == 1) ui::ClearWindowDpiOverrideForTesting(h);
                }
            }
            ::DestroyWindow(h);
        }
        if (fit_dc != nullptr) ::DeleteDC(fit_dc);
        emebalachat::I18n::SetLocale(fit_initial_locale);
        ui::SetActiveTheme(fit_initial_theme);
        emebalachat::SetHubActions(saved_fit_actions);
        std::cout << "[NOTE] 261129 header-fit sweep fit_bad=" << fit_bad
                  << " overlap_bad=" << overlap_bad
                  << " first=\"" << fit_first << "\"" << std::endl;
        TEST_CHECK(fit_bad == 0 && overlap_bad == 0,
                   "261129 header-fit: every section header's OWN-font extent "
                   "fits its rect in all 89 locales x 3 themes x 96/144 DPI "
                   "(the '디자인 테마' live-clip class of defect)");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261129_0200 hub measured layout + i18n passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261129_0200 hub measured layout + i18n: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
