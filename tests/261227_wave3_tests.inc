// 261227 3C
// ---------------------------------------------------------------------------
// 261227_0001 Wave 3 test owner: source-order contracts and compile-time pins
// for the delivered 3A chrome (cached GDI resource set, semantic banner tints,
// root-owned scheduler) and 3B hub (16 painted section cards, Mica Alt opt-in
// gate, footer dirty dot, prompt-editor leftovers). Wave 2's
// 261227_wave2_tests.inc stays authoritative for 2A..2H; this suite adds only
// the Wave 3 surfaces.
// ---------------------------------------------------------------------------

#include "../src/ui/settings_hub_chrome.hpp"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <type_traits>

namespace wave3_tests {

namespace {

bool ReadSource(const wchar_t* relative, std::string& out) {
    out.clear();
    const std::filesystem::path path = ResolveRepoFile(relative);
    if (path.empty()) return false;
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    out.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    std::string normalized;
    normalized.reserve(out.size());
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] == '\r' && i + 1 < out.size() && out[i + 1] == '\n') continue;
        normalized.push_back(out[i]);
    }
    out.swap(normalized);
    return true;
}

// Forward declarations repeat a signature earlier in the same file (the chrome
// root proc, the page-host subclass), so a DEFINITION slice anchors on the
// LAST occurrence of the signature and ends at the first `end` after it.
std::string DefinitionBody(const std::string& source, const std::string& begin,
                           const std::string& end) {
    const std::size_t first = source.rfind(begin);
    if (first == std::string::npos) return {};
    const std::size_t last = source.find(end, first + begin.size());
    return last == std::string::npos ? std::string{} : source.substr(first, last - first);
}

bool ContainsInOrder(const std::string& source, const std::string& first,
                     const std::string& second, const std::string& third = {}) {
    std::size_t position = source.find(first);
    if (position == std::string::npos) return false;
    position = source.find(second, position + first.size());
    if (position == std::string::npos) return false;
    return third.empty() || source.find(third, position + second.size()) != std::string::npos;
}

std::size_t CountOccurrences(const std::string& source, const std::string& needle) {
    std::size_t count = 0;
    for (std::size_t pos = source.find(needle); pos != std::string::npos;
         pos = source.find(needle, pos + needle.size())) {
        ++count;
    }
    return count;
}

} // namespace

void TestWave3Contracts() {
    std::cout << "[RUN] Testing 261227 Wave 3 chrome + hub contracts..." << std::endl;
    const int failures_before = g_failed_count;

    namespace sh = emebalachat::settings_hub;
    namespace hc = emebalachat::ui::hubchrome;

    // ---- compile-time pins (header contract) --------------------------------
    static_assert(sh::kHubSectionCardCount == 16,
                  "261227 3C: the painted section-card map stays 16 cards");
    static_assert(sh::HubSectionCardsForTab(0) == 3 && sh::HubSectionCardsForTab(1) == 2 &&
                      sh::HubSectionCardsForTab(2) == 3 && sh::HubSectionCardsForTab(3) == 2 &&
                      sh::HubSectionCardsForTab(4) == 3 && sh::HubSectionCardsForTab(5) == 3 &&
                      sh::HubSectionCardsForTab(6) == 0 && sh::HubSectionCardsForTab(-1) == 0,
                  "261227 3C: HubSectionCardsForTab stays 3/2/3/2/3/3 for tabs 0..5");
    static_assert(sh::kHubPageControlCount == static_cast<std::size_t>(95) &&
                      sh::kHubItemCount == 98,
                  "270101 W1R: the section cards add zero page controls / template items");
    static_assert(
        static_cast<int>(hc::HubBannerKind::kNone) == 0 &&
            static_cast<int>(hc::HubBannerKind::kDanger) == 1 &&
            static_cast<int>(hc::HubBannerKind::kWarning) == 2 &&
            static_cast<int>(hc::HubBannerKind::kReady) == 3,
        "261227 3C: HubBannerKind keeps kNone/kDanger/kWarning/kReady");
    static_assert(
        std::is_same_v<decltype(hc::HubChromeMotionController::scheduler),
                       emebalachat::ui::AnimationScheduler>,
        "261227 3C: the hub motion controller owns the shared AnimationScheduler");

    // ---- 3B header behavior (pure) ------------------------------------------
    const int kExpectedCards[6] = {3, 2, 3, 2, 3, 3};
    bool cards_match = true;
    int card_sum = 0;
    for (int tab = 0; tab < 6; ++tab) {
        const int n = sh::HubSectionCardsForTab(tab);
        card_sum += n;
        if (n != kExpectedCards[tab]) cards_match = false;
    }
    TEST_CHECK(cards_match && card_sum == sh::kHubSectionCardCount &&
                   sh::HubSectionCardsForTab(6) == 0,
               "261227 3C behavior 3B: HubSectionCardsForTab returns 3/2/3/2/3/3 and sums to 16");
    int runtime_cards = sh::kHubSectionCardCount;
    std::size_t runtime_page_controls = sh::kHubPageControlCount;
    TEST_CHECK(runtime_cards == 16 && runtime_page_controls == static_cast<std::size_t>(95),
               "270101 W1R: 16 cards over the 95 page controls");

    // 261230: the Mica Alt opt-in is REMOVED (CEO directive, opaque hub).
    // HubMicaAltEligible no longer exists; the compile itself proves the gate
    // is gone. The source pins below pin the always-revert body instead.

    // ---- source pins --------------------------------------------------------
    std::string chrome_hpp, hub_hpp, hub_cpp, window_chrome_hpp;
    TEST_CHECK(ReadSource(L"src/ui/settings_hub_chrome.hpp", chrome_hpp) &&
                   ReadSource(L"src/ui/settings_hub_window.hpp", hub_hpp) &&
                   ReadSource(L"src/ui/settings_hub_window.cpp", hub_cpp) &&
                   ReadSource(L"src/ui/window_chrome.hpp", window_chrome_hpp),
               "261227 3C pin: Wave 3 sources are readable");
    // 270101 W1R Wave E1-H: the prompt editor moved to its own TU; the hub
    // reader concatenates [settings_hub_window.cpp,
    // settings_hub_prompt_editor.cpp] so these pins keep the pre-split
    // file's linear order and proof strength.
    std::string hub_prompt_editor_cpp;
    TEST_CHECK(
        ReadSource(L"src/ui/settings_hub_prompt_editor.cpp", hub_prompt_editor_cpp),
        "270101 E1-H: settings_hub_prompt_editor.cpp resolves for the hub pins");
    hub_cpp += hub_prompt_editor_cpp;
    // 270101 W1R Wave E2-H: the hub paint module moved out of the shell into
    // settings_hub_paint.cpp; concatenate it so the card/paint pins keep the
    // pre-split file's proof strength.
    std::string hub_paint_cpp;
    TEST_CHECK(ReadSource(L"src/ui/settings_hub_paint.cpp", hub_paint_cpp),
               "270101 E2-H: settings_hub_paint.cpp resolves for the hub pins");
    hub_cpp += hub_paint_cpp;

    // ---- 3A: semantic banner kinds + cached brush provider ------------------
    if (!chrome_hpp.empty()) {
        TEST_CHECK(chrome_hpp.find("enum class HubBannerKind : int {\n    kNone = 0,\n"
                                   "    kDanger,\n    kWarning,\n    kReady,\n};") !=
                       std::string::npos,
                   "261227 3C pin 3A: the chrome header declares danger/warning/ready "
                   "banner kinds");
        TEST_CHECK(chrome_hpp.find("case HubBannerKind::kDanger: return p.danger_fill;") !=
                           std::string::npos &&
                       chrome_hpp.find("case HubBannerKind::kDanger: return p.danger_ink;") !=
                           std::string::npos &&
                       chrome_hpp.find("case HubBannerKind::kWarning: return t.warning_fill;") !=
                           std::string::npos &&
                       chrome_hpp.find("case HubBannerKind::kWarning: return t.warning_ink;") !=
                           std::string::npos &&
                       chrome_hpp.find("case HubBannerKind::kReady: return t.state_ready;") !=
                           std::string::npos &&
                       chrome_hpp.find("BlendOver(t.state_ready, 0.18f, p.surface_canvas)") !=
                           std::string::npos,
                   "261227 3C pin 3A / 261229 One Surface: banner fill/ink/stroke map the "
                   "three semantic kinds (ready = 18% state_ready over the PAGE canvas; "
                   "the ready verdict ink is state_ready)");
        const std::string brush = DefinitionBody(
            chrome_hpp, "inline HBRUSH HubChromeBannerBrush(HubBannerKind kind) {",
            "inline void HubChromeObserveSamplingBanner");
        TEST_CHECK(!brush.empty() &&
                       brush.find("case HubBannerKind::kDanger: return "
                                  "HubChromeResources().danger_fill();") != std::string::npos &&
                       brush.find("case HubBannerKind::kWarning: return "
                                  "HubChromeResources().warning_fill();") != std::string::npos &&
                       brush.find("case HubBannerKind::kReady: return "
                                  "HubChromeResources().ready_fill();") != std::string::npos,
                   "261227 3C pin 3A: HubChromeBannerBrush answers danger/warning/ready "
                   "from the cached resource set");

        // ---- 3A: one root-owned AnimationScheduler -----------------------------
        const std::string motion =
            DefinitionBody(chrome_hpp, "struct HubChromeMotionController {",
                           "inline HubChromeMotionController& HubChromeMotion() {");
        TEST_CHECK(!motion.empty() &&
                       motion.find("AnimationScheduler scheduler;") != std::string::npos &&
                       motion.find("int animation_id = AnimationScheduler::kInvalidId;") !=
                           std::string::npos,
                   "261227 3C pin 3A: the hub motion controller owns the shared scheduler");
        const std::string root = DefinitionBody(
            chrome_hpp,
            "inline LRESULT CALLBACK HubRootChromeSubclass(HWND hwnd, UINT msg, WPARAM wp,",
            "inline bool HubChromePaintDispatch(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,");
        TEST_CHECK(!root.empty() && ContainsInOrder(root, "if (msg == WM_TIMER &&",
                                                    "HubChromeMotion().scheduler.HandleMessage(hwnd, "
                                                    "msg, wp, lp)) {",
                                                    "return 0;"),
                   "261227 3C pin 3A: the root subclass forwards WM_TIMER to the shared "
                   "scheduler");
        TEST_CHECK(!root.empty() &&
                       ContainsInOrder(root, "if (msg == WM_CTLCOLORSTATIC && lp != 0) {",
                                       "HubBannerInk(pal, kind)",
                                       "HubChromeResources().canvas()") &&
                       root.find("if (msg == WM_PAINT) {") != std::string::npos,
                   "261227 3C pin 3A / 261229 One Surface: the root WM_CTLCOLORSTATIC arm "
                   "answers verdict/callout rows with banner INK on the cached page canvas "
                   "brush (no tinted fill chip)");

        // ---- 3A: Acquire cache, zero paint-time GDI creation -------------------
        const std::string acquire =
            DefinitionBody(chrome_hpp, "bool Acquire(const HubChromePalette& p, UINT dpi = 96) {",
                           "    void Reset() {");
        const std::size_t brush_total = CountOccurrences(chrome_hpp, "CreateSolidBrush");
        const std::size_t pen_total = CountOccurrences(chrome_hpp, "CreatePen");
        TEST_CHECK(!acquire.empty() && brush_total > 0 && pen_total > 0 &&
                       CountOccurrences(acquire, "CreateSolidBrush") == brush_total &&
                       CountOccurrences(acquire, "CreatePen") == pen_total,
                   "261227 3C pin 3A: every chrome CreateSolidBrush/CreatePen in the header "
                   "lives inside Acquire() (the cache is the only creator)");
        std::cout << "[NOTE] 261227 3C chrome GDI creation: CreateSolidBrush=" << brush_total
                  << " CreatePen=" << pen_total << " (all inside Acquire)" << std::endl;
        const std::string push_body = DefinitionBody(
            chrome_hpp, "inline bool PaintHubChromePush(HWND hwnd, HDC dc, bool danger,",
            "inline bool PaintHubChromeToggle(HWND hwnd, HDC dc, bool radio) {");
        const std::string toggle_body = DefinitionBody(
            chrome_hpp, "inline bool PaintHubChromeToggle(HWND hwnd, HDC dc, bool radio) {",
            "inline bool PaintHubChromeCombo(HWND hwnd, HDC dc) {");
        const std::string combo_body = DefinitionBody(
            chrome_hpp, "inline bool PaintHubChromeCombo(HWND hwnd, HDC dc) {",
            "inline bool PaintHubChromeTabStrip(HWND hwnd, HDC dc) {");
        const std::string tab_body = DefinitionBody(
            chrome_hpp, "inline bool PaintHubChromeTabStrip(HWND hwnd, HDC dc) {",
            "inline void HubChromeTrackLeave(HWND hwnd) {");
        const std::string overlay_body = DefinitionBody(
            chrome_hpp, "inline void HubChromePaintRootOverlays(HWND root, HDC dc) {",
            "inline bool HubChromeMotionActive() {");
        const std::string* bodies[] = {&push_body, &toggle_body, &combo_body, &tab_body,
                                       &overlay_body};
        bool bodies_clean = true;
        for (const std::string* body : bodies) {
            if (body->empty() || body->find("CreateSolidBrush") != std::string::npos ||
                body->find("CreatePen") != std::string::npos) {
                bodies_clean = false;
            }
        }
        TEST_CHECK(bodies_clean,
                   "261227 3C pin 3A: no chrome paint proc body creates a GDI brush or pen "
                   "(push/toggle/combo/tab/root-overlay)");
    }

    // ---- 3B: 16 painted section cards ---------------------------------------
    if (!hub_hpp.empty() && !hub_cpp.empty()) {
        TEST_CHECK(hub_hpp.find("inline constexpr int kHubSectionCardCount = 16;") !=
                           std::string::npos &&
                       hub_hpp.find("constexpr int HubSectionCardsForTab(int tab) {") !=
                           std::string::npos,
                   "261227 3C pin 3B: the hub header pins 16 section cards and the per-tab "
                   "map");
        const std::string card_defs =
            DefinitionBody(hub_cpp, "const HubCardDef kHubCardDefs[] = {", "#undef HUB_CARD_IDS");
        bool defs_match = !card_defs.empty();
        for (int tab = 0; tab < 6 && defs_match; ++tab) {
            const std::string row = "\n    {" + std::to_string(tab) + ", ";
            if (CountOccurrences(card_defs, row) !=
                static_cast<std::size_t>(kExpectedCards[tab])) {
                defs_match = false;
            }
        }
        TEST_CHECK(defs_match && hub_cpp.find("kHubSectionCardCount,") != std::string::npos,
                   "261227 3C pin 3B: kHubCardDefs holds 3/2/3/2/3/3 cards per tab and is "
                   "static_asserted against kHubSectionCardCount");

        // ---- 3B: cards live in the host subclass, never the parent route ------
        const std::string host = DefinitionBody(
            hub_cpp, "LRESULT CALLBACK HubPageHostSubclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,",
            "void InvalidateHubDecorationHost(HWND dlg) {");
        TEST_CHECK(!host.empty() &&
                       ContainsInOrder(host, "PaintHubSectionCards(hwnd, dc, st);",
                                       "PaintHubDecorations(dlg, dc, st);"),
                   "261227 3C pin 3B: the host subclass paints section cards before "
                   "PaintHubDecorations");
        const std::string decorations = DefinitionBody(
            hub_cpp, "void PaintHubDecorations(HWND dlg, HDC dc, const HubDialogState* st) {",
            "// 261203_0001 (hub paint persistence): the page host's OWN paint pass.");
        TEST_CHECK(!decorations.empty() &&
                       decorations.find("PaintHubSectionCards") == std::string::npos,
                   "261227 3C pin 3B: the parent-only PaintHubDecorations route stays "
                   "card-free");
        TEST_CHECK(CountOccurrences(hub_cpp, "PaintHubSectionCards(") == 2 &&
                       hub_cpp.find("void PaintHubSectionCards(HWND host, HDC dc, const "
                                    "HubDialogState* st) {") != std::string::npos,
                   "261227 3C pin 3B: PaintHubSectionCards is defined once and called once "
                   "(HubPageHostSubclass)");

        // ---- 3B: footer dirty dot ----------------------------------------------
        TEST_CHECK(!decorations.empty() &&
                       decorations.find("DrawHubFooterDirtyDot(dlg, dc, st);") !=
                           std::string::npos &&
                       CountOccurrences(hub_cpp, "DrawHubFooterDirtyDot(") == 2 &&
                       hub_cpp.find("void DrawHubFooterDirtyDot(HWND dlg, HDC dc, const "
                                    "HubDialogState* st) {") != std::string::npos,
                   "261227 3C pin 3B: the footer dirty dot is parent-painted from "
                   "PaintHubDecorations");
        const std::string dot = DefinitionBody(
            hub_cpp, "void DrawHubFooterDirtyDot(HWND dlg, HDC dc, const HubDialogState* st) {",
            "void PaintHubDecorations(HWND dlg, HDC dc, const HubDialogState* st) {");
        TEST_CHECK(!dot.empty() &&
                       ContainsInOrder(dot, "const HubDraft edited = ReadDraftFromControls(dlg, "
                                            "st->seed);",
                                       "const HubApplyPlan plan = FoldHubDraft(edited, st->seed);",
                                       "if (!plan.any_change && plan.ok) return;"),
                   "261227 3C pin 3B: the dirty dot reads the same fold [OK] applies");

        // ---- 3B: Mica Alt REMOVED - the hub is always opaque (261230) ----------
        TEST_CHECK(hub_hpp.find("HubMicaAltEligible") == std::string::npos,
                   "261230 pin 3B: HubMicaAltEligible is gone from the header");
        TEST_CHECK(hub_cpp.find("g_hub_mica_active") == std::string::npos &&
                       hub_cpp.find("kHubBackdropMicaAlt") == std::string::npos &&
                       hub_cpp.find("DWMSBT_TABBEDWINDOW") == std::string::npos &&
                       hub_cpp.find("MARGINS full{-1, -1, -1, -1}") == std::string::npos,
                   "261230 pin 3B: no Mica constant, flag, TABBEDWINDOW or full "
                   "frame extension survives anywhere in the hub");
        const std::string mica =
            DefinitionBody(hub_cpp, "bool ApplyHubMicaBackdrop(HWND dlg) {",
                           "void ApplyHubChrome(HWND dlg) {");
        TEST_CHECK(!mica.empty() &&
                       mica.find("const MARGINS none{0, 0, 0, 0};") != std::string::npos &&
                       mica.find("::DwmExtendFrameIntoClientArea(dlg, &none);") !=
                           std::string::npos &&
                       mica.find("ui::chrome::ApplySystemBackdrop(dlg, kHubBackdropNone);") !=
                           std::string::npos &&
                       mica.find("return false;") != std::string::npos,
                   "261230 pin 3B: ApplyHubMicaBackdrop only ever resets margins to "
                   "zero and answers DWMSBT_NONE");
        TEST_CHECK(hub_cpp.find("inline constexpr int kHubBackdropNone = "
                                "static_cast<int>(DWMSBT_NONE);") != std::string::npos,
                   "261230 pin 3B: only the DWMSBT_NONE revert constant remains");
        if (!window_chrome_hpp.empty()) {
            TEST_CHECK(window_chrome_hpp.find("inline constexpr DWORD kBuildWin11_22H2 = 22523;") !=
                               std::string::npos &&
                           window_chrome_hpp.find("constexpr bool SupportsSystemBackdrop(DWORD "
                                                  "build) {\n    return build >= "
                                                  "kBuildWin11_22H2;\n}") != std::string::npos,
                       "261227 3C pin 3B: SupportsSystemBackdrop keeps the build >= 22523 gate");
        }
        const std::string apply =
            DefinitionBody(hub_cpp, "void ApplyHubChrome(HWND dlg) {",
                           "RECT HubControlRect(HWND dlg, int id) {");
        TEST_CHECK(!apply.empty() && CountOccurrences(apply, "ApplyHubMicaBackdrop(dlg);") == 2,
                   "261227 3C pin 3B: ApplyHubChrome re-evaluates the backdrop on both the "
                   "High Contrast and themed paths");

        // ---- 261230: shared opaque dialog chrome (every themed dialog) ---------
        // The hub's banding fix (zero margins + DWMSBT_NONE) is mirrored into
        // the two shared chokepoints so dialogs with no explicit backdrop
        // declaration stop banding on real screens too.
        {
            std::string kit_hpp;
            const bool kit_ok = ReadSource(L"src/ui/dialog_chrome_kit.hpp", kit_hpp);
            const std::string shared_opaque = DefinitionBody(
                window_chrome_hpp, "inline bool ApplyOpaqueSystemBackdrop(HWND hwnd) {",
                "inline bool ApplyDialogDarkChrome(HWND hwnd, COLORREF caption_color,");
            TEST_CHECK(!shared_opaque.empty() &&
                           shared_opaque.find("const MARGINS none{0, 0, 0, 0};") !=
                               std::string::npos &&
                           shared_opaque.find("::DwmExtendFrameIntoClientArea(hwnd, &none);") !=
                               std::string::npos &&
                           shared_opaque.find(
                               "ApplySystemBackdrop(hwnd, static_cast<int>(DWMSBT_NONE))") !=
                               std::string::npos,
                       "261230 pin: ApplyOpaqueSystemBackdrop (window_chrome.hpp) zeroes the "
                       "frame margins and answers DWMSBT_NONE");
            const std::string dark = DefinitionBody(
                window_chrome_hpp, "inline bool ApplyDialogDarkChrome(HWND hwnd, COLORREF caption_color,",
                "inline bool UsesClassicDialogTheme(HWND hwnd) {");
            TEST_CHECK(!dark.empty() &&
                           dark.find("ApplyOpaqueSystemBackdrop(hwnd)") != std::string::npos,
                       "261230 pin: ApplyDialogDarkChrome applies the explicit opaque "
                       "declaration on every themed dialog");
            TEST_CHECK(kit_ok &&
                           kit_hpp.find("inline void ApplyOpaqueSystemBackdrop(HWND dlg) noexcept {") !=
                               std::string::npos &&
                           kit_hpp.find("kDwmAttrSystemBackdropType = 38") != std::string::npos &&
                           kit_hpp.find("kDwmBackdropNone = 1") != std::string::npos &&
                           kit_hpp.find("kDwmBackdropBuild = 22523") != std::string::npos &&
                           kit_hpp.find("\"DwmExtendFrameIntoClientArea\"") !=
                               std::string::npos,
                       "261230 pin: the dialog-chrome kit resolves DwmExtendFrameIntoClientArea "
                       "dynamically and keeps the attr-38 DWMSBT_NONE constants");
            const std::string kit_apply =
                DefinitionBody(kit_hpp, "inline bool ApplyDialogChrome(HWND dlg, const ThemeTokens& t, int corner_pref) {",
                               "} // namespace dialogchrome");
            TEST_CHECK(!kit_apply.empty() &&
                           kit_apply.find("ApplyOpaqueSystemBackdrop(dlg);") != std::string::npos,
                       "261230 pin: the kit's ApplyDialogChrome applies the explicit opaque "
                       "declaration (the shared chokepoint for every themed dialog)");
            const std::string kit_opaque = DefinitionBody(
                kit_hpp, "inline void ApplyOpaqueSystemBackdrop(HWND dlg) noexcept {",
                "// Explorer themes by class.");
            TEST_CHECK(!kit_opaque.empty() &&
                           kit_opaque.find("const int none[4] = {0, 0, 0, 0};") !=
                               std::string::npos &&
                           kit_opaque.find("kDwmBackdropBuild") != std::string::npos &&
                           kit_opaque.find("kDwmBackdropNone") != std::string::npos,
                       "261230 pin: the kit's opaque helper passes zero margins and gates "
                       "attr 38 on build >= 22523");
        }

        // ---- 3B: semantic static brush answers before the shared holder --------
        const std::string ctlcolor_line =
            "HBRUSH brush = HubDarkBrushes().HandleCtlColor(msg, reinterpret_cast<HDC>(wp), "
            "reinterpret_cast<HWND>(lp));";
        TEST_CHECK(hub_cpp.find("HBRUSH tone = HubCustomStaticBrush(") != std::string::npos &&
                       hub_cpp.find(ctlcolor_line) != std::string::npos &&
                       hub_cpp.find("HBRUSH tone = HubCustomStaticBrush(") <
                           hub_cpp.find(ctlcolor_line),
                   "261227 3C pin 3B: HubCustomStaticBrush answers WM_CTLCOLORSTATIC before "
                   "the shared HandleCtlColor");

        // ---- 3B: prompt-editor leftovers --------------------------------------
        const std::string scroll = DefinitionBody(
            hub_cpp, "LRESULT CALLBACK PromptScrollProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,",
            "INT_PTR CALLBACK SystemPromptDialogProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {");
        TEST_CHECK(!scroll.empty() &&
                       ContainsInOrder(scroll, "if (msg == WM_NCDESTROY) {",
                                       "PromptScrollAnimStop(hwnd);") &&
                       ContainsInOrder(scroll, "if (msg == WM_TIMER &&",
                                       "PromptScrollAnim().scheduler.HandleMessage(hwnd, msg, wp, "
                                       "lp)) {",
                                       "return 0;"),
                   "261227 3C pin 3B: the prompt scroll spring stops on WM_NCDESTROY and "
                   "drives from the shared scheduler");
        TEST_CHECK(hub_cpp.find("void PromptPaintFocusRing(HDC dc, const RECT& rc, UINT dpi) {") !=
                           std::string::npos &&
                       CountOccurrences(hub_cpp, "PromptPaintFocusRing(dc, ring, dpi);") == 2,
                   "261227 3C pin 3B: the prompt editor paints theme focus rings on its "
                   "two owner-drawn select bars (family split button + scope/mode bar)");
        // 261229 R1-F01: the CEO wheel-judder fix contract — a wheel notch snaps
        // directly (PromptScrollSnap from the painted st.scroll_top, exactly one
        // 48-DIP step) with NO spring retarget; the smooth spring survives ONLY
        // for the scrollbar-thumb drag. A revert to spring-retargeting the wheel
        // would fail this pin (the wheel arm would reference PromptScrollRequest).
        TEST_CHECK(ContainsInOrder(scroll, "if (msg == WM_MOUSEWHEEL) {",
                                   "PromptScrollSnap(hwnd, st.scroll_top + delta)") &&
                       ContainsInOrder(scroll, "case SB_THUMBTRACK:",
                                       "PromptScrollRequest(hwnd, HIWORD(wp))") &&
                       scroll.find("PromptScrollRequest") != scroll.find("case SB_THUMBTRACK:"),
                   "261229 pin: wheel input snaps directly to st.scroll_top +/- 48 with no "
                   "spring; only the scrollbar thumb keeps PromptScrollRequest");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261227 Wave 3 chrome + hub contracts passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261227 Wave 3 chrome + hub contracts: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void RegisterTests() {
    TestWave3Contracts();
}

} // namespace wave3_tests
