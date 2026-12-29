// 261116_0003 P5 (language-menu redesign, plan §3 D3 + §4 "Search" + §5 P5):
// the Win32 half of the shared language search picker. SECTION A (the pure
// logic) is header-inline in language_search_palette.hpp; this TU owns the ONLY
// window-creating code in the module.
//
// Mechanism (plan D3): WS_POPUP + cue-banner EDIT + LISTBOX. The controls stay
// native for IME, UIA, scrolling and keyboard behavior; the 261227 4P subclass
// painters supply the Spotlight card, search pill and rich result rows.
// Both existing language pickers are TrackPopupMenuEx HMENUs (tooltip.cpp,
// tray.cpp), and a Win32 popup menu cannot host an edit control, so one shared
// small window is the only mechanism that serves the tray and the tooltip.
//
// The modal loop is deliberately hand-rolled rather than DialogBoxIndirectParamW:
// the picker needs ↑↓ to move the LISTBOX selection while the EDIT keeps the
// caret (a real dialog would need a subclass to intercept them), and Tab has to
// mean "flip role", never "move focus". Pre-translating those four keys in the
// loop keeps both controls stock. Everything else (typing, IME composition,
// Backspace, Home/End, mouse) is the EDIT's and the LISTBOX's own behaviour.
//
// Headless discipline (AGENTS.md §10): nothing here runs unless a user opens the
// picker — no static initializer, no timer, no window at module load. The unit
// suite includes only SECTION A.

#include "ui/language_search_palette.hpp"

#include <atomic>
#include <array> // 261227 4P
#include <memory>
#include <string>
#include <utility>

#include "anim_scheduler.hpp" // 261227 4P
#include "bidi_utils.hpp"
#include "dialog_chrome_kit.hpp"
#include "diag_logger.hpp"
#include "dpi.hpp"
#include "icons.hpp" // 261227 4P
#include "i18n.hpp"
#include "motion.hpp" // 261227 4P
#include "theme.hpp"         // 261128_0001 (core-dialog chrome): active theme tokens
#include "unicode_utils.hpp"
#include "window_chrome.hpp" // 261128_0001: shared fail-soft dark dialog chrome

// REQ-050 (cue banners): EM_SETCUEBANNER (0x1501, ECM_FIRST + 1) ships in the
// Windows SDK, but the OpenAI settings dialog already guards the #define the
// same way — kept for SDK-version independence (and so the grep for the cue
// idiom finds both call sites).
#ifndef EM_SETCUEBANNER
#define EM_SETCUEBANNER 0x1501
#endif

namespace emebalachat {

namespace {

// ---- REQ-047 D3 deferred open: the value-only latch ------------------------
// 261116_0003 P6c (PR6-32): the latch is PER-SURFACE — one fixed slot per
// PickerSurface value — so no surface can starve another. Root basis: with the
// old module-global single slot, the FIRST "검색…" click of a process latched
// permanently (nothing consumed it until P6c), and even with a consumer a
// tray click followed by a tooltip click LOST the tooltip's request (its post
// coalesced against the tray's pending slot). Each slot keeps the original
// single-instance discipline: a second post on the SAME surface while one is
// pending still coalesces (first one wins, designer §4.2 "reopening
// replaces").
// GUI-THREAD-ONLY state, the same reasoning as main.cpp's
// s_openai_dialog_pending (design §C.2 안 C-1 권장 저장소 (a)): the producers
// are the tray/tooltip dispatch and the consumers are the controller/tooltip
// WndProcs, all pumping on the ONE GUI thread, so a plain bool + value slot
// per surface is race-free without a mutex.
// The slot index IS the enum value, bounds-checked at both entry points
// (PickerSlotFor): an out-of-range surface can neither alias a real slot nor
// leak a request into one. The array is value-only (PickerInit holds std::string
// members, so slots reset to PickerInit{} release any held bytes; nothing
// pointer-shaped ever lives here).
// 261119_0001 U3 (UI-language-89 phase 2): FOUR surfaces now — the UI-language
// mode's PickerSurface::TrayUiLanguage takes slot 3. The slot index IS the enum
// value, so the new enum value needs the new slot; PickerSlotFor's bounds check
// (idx >= kPickerSlotCount) is unchanged and still closes the array.
constexpr std::size_t kPickerSlotCount = 4; // PickerSurface: TrayTyping / TrayTooltip / TooltipPill / TrayUiLanguage
bool s_open_pending[kPickerSlotCount] = {};
language_palette::PickerInit s_pending_init[kPickerSlotCount];

// 261116_0003 P6c fix round (PR6-42): the single-instance guard for the modal
// picker, hoisted from a function-local static inside ShowLanguageSearchPalette
// to module scope so LanguagePickerShowing() can expose it. Same
// GUI-THREAD-ONLY discipline as the latch arrays above for the WRITE side
// (the modal loop, both deferred-open arms).
// V10F FUP-02: the flag is now std::atomic<bool> — main.cpp's ESC and
// dismissal callbacks on the keyboard/mouse HOOK threads read it while the
// picker is modal (acquire/release; the state is a lone bool, no payload
// travels with the ordering). One picker process-wide is the design (the tray
// and the tooltip share the module).
std::atomic<bool> s_palette_open{false};

// 261209_0001 U2 (owned picker keyboard authority): the picker SESSION
// generation. +1 at ShowLanguageSearchPalette entry (right after the
// s_palette_open release store) and +1 in the OpenGuard destructor (right
// after the flag is cleared), so a full open/close pair advances it by 2 even
// when zero keystrokes happened inside the picker. The keyboard hook reads it
// on each keydown (acquire) and retires its stale translation context when it
// moves. GUI thread is still the only WRITER (the same discipline as
// s_palette_open's write side); readers may be any thread.
std::atomic<uint64_t> s_palette_generation{0};

// Defensive surface->slot mapping. The enum is closed (four values, zero
// holes) and every producer passes a literal, so the false branch is
// unreachable in practice; it exists so a corrupted/unknown tag can never
// index past the array (CWE-129-style guard on a by-value enum crossing a
// module boundary).
bool PickerSlotFor(language_palette::PickerSurface surface, std::size_t* slot) {
    const auto idx = static_cast<unsigned int>(surface);
    if (idx >= kPickerSlotCount) {
        return false;
    }
    *slot = static_cast<std::size_t>(idx);
    return true;
}

// ---- window class --------------------------------------------------------
// V10F FUP-02: the class string itself lives in SECTION A of the header (one
// shared definition, consumed by the pure IsLanguagePaletteWindowClass
// predicate); this alias keeps the three Win32 use sites below unchanged.
constexpr const wchar_t* kPaletteClassName =
    language_palette::kLanguagePaletteWindowClass;

// WM_COMMAND / child control ids (module-local: the picker owns its own window,
// so it must not collide with the tray's 2001..2600+ menu band or the settings
// dialogs' IDC_* ranges).
enum : int {
    kIdCue = 4001,     // the cue-banner EDIT
    kIdList = 4002,    // the LISTBOX
    kIdNoMatch = 4003, // the "no matching language" STATIC (shown only when empty)
    kIdHeader = 4004,  // the role header STATIC ("출발 언어 (입력 언어)")
    kIdChip = 4005,    // 261116_0003 P7: the engine chip + count STATIC
    kIdHeaderHit = 4006, // 261227 4P: accessible Source/Target flip target
    kIdClear = 4007,     // 261227 4P: accessible clear-query target
};

// DIP layout (designer report §3: 372 DIP wide, 34 px result rows, 38 px
// search field, the same scale tooltip.cpp already uses).
constexpr int kWidthDips = 372;
constexpr int kPadDips = 10;
constexpr int kHeaderDips = 16;
// 261116_0003 P7: the engine chip + count line sits UNDER the role label in
// the same header band. It gets its own 16 DIP row instead of sharing the role
// line: the localized engine names run long (Finnish "Sisäänrakennettu
// paikallinen moottori" is 37 chars, and MenuSourceLang/MenuTargetLang already
// carry a parenthetical), and 352 DIP of inner width holds one long line, not
// two. A clipped chip would defeat the line's purpose (naming the list's
// engine), so the band grows by one row and every height consumer below adds
// kHeaderChipDips alongside kHeaderDips.
constexpr int kHeaderChipDips = 16;
constexpr int kHeaderGapDips = 4;
constexpr int kCueDips = 38;
constexpr int kGapDips = 8;
constexpr int kRowDips = 36;     // 261227 4P: Spotlight row height (see RowHeightPx)
constexpr int kRowsVisible = 9;  // ~9.5 rows before the list scrolls
constexpr int kSearchEditDips = 20; // 261227 4P: vertically centered native EDIT
constexpr int kHeaderPillDips = 28; // 261227 4P: clickable role/keycap pill
constexpr UINT_PTR kPaletteListSubclass = 0x4D01; // 261227 4P
constexpr UINT_PTR kPaletteButtonSubclass = 0x4D02; // 261227 4P
constexpr UINT_PTR kPaletteEditSubclass = 0x4D03; // 261227 4P

// ---- 261128_0001 (core-dialog chrome): shared fail-soft dark dialog chrome
// (window_chrome.hpp). The picker is a WS_POPUP of standard controls, so the
// whole dark surface is (a) DarkMode_Explorer over the root + every child and
// (b) the shared DarkDialogBrushes CTLCOLOR set — zero owner draw, the EDIT
// and LISTBOX stay native (v6 IME/UIA preserved). ThemeTokens carry 0xRRGGBB;
// GDI wants 0xBBGGRR.
COLORREF PaletteGdiColor(UINT32 rgb) {
    return static_cast<COLORREF>(((rgb & 0xFF0000) >> 16) |
                                 (rgb & 0x00FF00) |
                                 ((rgb & 0x0000FF) << 16));
}

// Function-static holder (the hub's HubDarkBrushes precedent): one picker is
// open at a time (s_palette_open), GUI thread only. WM_DESTROY resets it.
ui::chrome::DarkDialogBrushes& PaletteDarkBrushes() {
    static ui::chrome::DarkDialogBrushes brushes;
    return brushes;
}

// The picker's dark chrome in one place. Called once after CreateChildren (the
// DarkMode_Explorer walk must see the EDIT/LISTBOX/STATIC children — the
// settings hub's CreateTabStrip precedent). Colors ride the ACTIVE theme, and
// the popup is created fresh per open, so a theme change lands on the next
// open (the pre-chrome refresh behavior, unchanged).
void ApplyPaletteChrome(HWND hwnd) {
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    if (ui::chrome::ShouldUseSystemHighContrastColors()) { // 261227 4P
        ui::chrome::ApplyDarkCaption(hwnd, false);
        ui::chrome::ResetWin11WindowChromeColors(hwnd);
        ui::chrome::RevertDarkExplorerThemeTree(hwnd);
        return;
    }
    PaletteDarkBrushes().SetColors(PaletteGdiColor(t.surface_card),
                                   PaletteGdiColor(t.surface_elevated),
                                   PaletteGdiColor(t.text_primary),
                                   PaletteGdiColor(t.text_secondary));
    ui::chrome::ApplyDialogDarkChrome(hwnd, PaletteGdiColor(t.surface_canvas),
                                      PaletteGdiColor(t.border_outer));
    ui::chrome::ApplyDarkExplorerThemeTree(hwnd);
}

// One open popup's whole state. Heap-allocated per invocation, published
// through GWLP_USERDATA (the about_window/tooltip idiom) and deleted by the
// entry point after the modal loop returns — so a posted message that outlives
// the window can never reach a dangling pointer via the WndProc.
struct PaletteWindow {
    explicit PaletteWindow(const language_palette::PickerInit& init) : state(init) {}

    ~PaletteWindow() {
        if (font) {
            ::DeleteObject(font);
        }
        if (font_bold && font_bold != font) { // 261227 4P
            ::DeleteObject(font_bold);
        }
    }

    HWND hwnd = nullptr;
    HWND header = nullptr;
    HWND chip = nullptr;
    HWND cue = nullptr;
    HWND list = nullptr;
    HWND no_match = nullptr;
    HWND header_hit = nullptr; // 261227 4P
    HWND clear = nullptr;      // 261227 4P
    HFONT font = nullptr;
    HFONT font_bold = nullptr; // 261227 4P
    UINT dpi = ui::kDpiBase;
    language_palette::PickerState state;
    bool done = false;              // the modal loop's exit flag
    bool deactivate_dismiss = false; // armed once the popup has been ACTIVE
    ui::AnimationScheduler animation; // 261227 4P
    ui::motion::Tween entrance;       // 261227 4P: 120 ms fade + 6 DIP glide
    ui::motion::Tween highlight;      // 261227 4P: 85 ms selection glide
    int motion_id = ui::AnimationScheduler::kInvalidId;
    bool entrance_active = false;
    bool highlight_ready = false;
    float highlight_shown_y = 0.0f; // 261228 P2-8: list-content y (sel * row_h)
    POINT entrance_origin = {};
    // The committed row (empty while nothing was committed).
    std::string committed_code;
    std::string committed_name_en;
    bool committed = false;
};

PaletteWindow* FromWindow(HWND hwnd) {
    return reinterpret_cast<PaletteWindow*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
}

// 261227 P0-07: the shell UI font (Segoe UI 9pt on Win10/11), scaled ONCE to
// the monitor's DPI.
//
// Pre-fix defect (quadratic DPI^2 scaling): SystemParametersInfoW
// (SPI_GETNONCLIENTMETRICS) returns lfMessageFont.lfHeight ALREADY scaled to
// the primary monitor's DPI (-18 @150%, -24 @200%), and the old code passed
// that value through ui::ScaleDipsToPixels(..., dpi) a second time (-27
// @150%, -48 @200% = 4x oversized at 200%).
//
// Fix: resolve user32!SystemParametersInfoForDpi (Win10 1607+) at runtime and
// ask for the metrics AT THIS DPI, then use lfMessageFont.lfHeight directly.
// Fail-soft ladder when the export is absent or the call fails:
//   1. SystemParametersInfoW + linear rescale MulDiv(lfHeight, dpi, sys_dpi)
//      from the system DPI (the pre-fix source of the metric);
//   2. fixed 9pt Segoe UI at the target DPI, -MulDiv(9, dpi, 72).
// Returns nullptr only when CreateFontIndirectW itself fails; the caller then
// keeps its CURRENT font.
HFONT CreatePaletteFont(UINT dpi) {
    typedef BOOL(WINAPI* SystemParametersInfoForDpiFn)(UINT, UINT, PVOID, UINT, UINT);
    static const SystemParametersInfoForDpiFn spi_for_dpi = []() -> SystemParametersInfoForDpiFn {
        HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
        if (user32 == nullptr) {
            return nullptr;
        }
        return reinterpret_cast<SystemParametersInfoForDpiFn>(
            ::GetProcAddress(user32, "SystemParametersInfoForDpi"));
    }();

    NONCLIENTMETRICSW ncm = {};
    ncm.cbSize = sizeof(ncm);
    bool have_metrics = false;
    if (spi_for_dpi != nullptr &&
        spi_for_dpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, dpi) != FALSE) {
        // 261227 P0-07: metrics are already scaled for `dpi` — no second pass.
        have_metrics = true;
    } else if (::SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0) != FALSE) {
        // 261227 P0-07: legacy metric is scaled to the system DPI; rescale it
        // linearly ONCE to the target monitor DPI (never DPI^2).
        UINT sys_dpi = ui::kDpiBase;
        if (HDC screen = ::GetDC(nullptr)) {
            const int logpx = ::GetDeviceCaps(screen, LOGPIXELSY);
            ::ReleaseDC(nullptr, screen);
            if (logpx >= static_cast<int>(ui::kDpiBase)) {
                sys_dpi = static_cast<UINT>(logpx);
            }
        }
        ncm.lfMessageFont.lfHeight = ::MulDiv(
            ncm.lfMessageFont.lfHeight, static_cast<int>(dpi),
            static_cast<int>(sys_dpi));
        have_metrics = true;
    }

    LOGFONTW lf = {};
    if (have_metrics) {
        lf = ncm.lfMessageFont;
    } else {
        // 261227 P0-07: deterministic last-resort 9pt Segoe UI at `dpi`.
        lf.lfHeight = -::MulDiv(9, static_cast<int>(dpi), 72);
        lf.lfWeight = FW_NORMAL;
        lf.lfCharSet = DEFAULT_CHARSET;
        ::lstrcpynW(lf.lfFaceName, L"Segoe UI", LF_FACESIZE);
    }
    lf.lfQuality = CLEARTYPE_QUALITY;
    return ::CreateFontIndirectW(&lf);
}

// 261209_0001 U4: registry rows keep their flat-menu shape; synthetic user
// rows print native + English names without a fabricated code prefix.
std::wstring RowText(const language_palette::PickerState& state,
                     const LanguageInfo& language,
                     bool ui_mode) {
    if (ui_mode && language.code == "AUTO") {
        return I18n::Get(StringId::MenuUiLanguageAuto);
    }
    if (state.IsUserRow(&language)) {
        return state.RowLabel(language);
    }
    return ToUtf16(language.code) + L" - " + I18n::GetLanguageDisplayName(language.code);
}

// 261116_0003 P7: the engine name for the header chip. REUSES the four
// engine-name StringIds the tray's engine submenu already shows (no new
// engine-name strings): a user who picked the engine in the menu reads the same
// words in the picker's header. The four CONCRETE engines keep that mapping.
// AUTO is the P9b-3 U5 exception (CEO decision 1.b, decisions.md:540): mapping
// Auto to the LOCAL name rendered "내장 로컬 엔진 · N개 언어", a half-truth that
// hid AUTO's cloud leg, so Auto now carries its own label
// (StringId::LanguageSearchAutoChip) and no count (see UpdateHeader).
//
// The descriptive parenthetical is dropped at this call site the same way the
// tray's own szTip budget drops it (TrayEngineLabel): the full stems are 40+
// chars ("Google 번역 (무료 / 무설치 / 실시간)"), which cannot fit a 352-DIP
// chip row, and the parenthetical is a menu-row selling point rather than news
// once the engine is already chosen.
std::wstring EngineChipName(LanguageEngine engine) {
    // 261116_0003 P7 fix PR7-12: no default arm on purpose. The id initializer
    // below is the actual corrupted-value guard (an unmatched enum value keeps
    // the Local name); compile-time flagging of a future enumerator is
    // toolchain-dependent (MSVC /W4 does not enable the C4061/C4062
    // switch-coverage warnings).
    StringId id = StringId::MenuEngineLocal;
    switch (engine) {
        case LanguageEngine::Google:
            id = StringId::MenuEngineGoogle;
            break;
        case LanguageEngine::OpenAi:
            id = StringId::MenuEngineOpenAi;
            break;
        case LanguageEngine::UserGguf:
            id = StringId::MenuEngineUserGguf;
            break;
        case LanguageEngine::HyMt2:
            id = StringId::MenuEngineLocal;
            break;
        case LanguageEngine::Auto: // 261116_0003 P9b-3 U5 (CEO decision 1.b)
            id = StringId::LanguageSearchAutoChip;
            break;
    }
    std::wstring name = I18n::Get(id);
    const std::size_t paren = name.find(L" (");
    // 261116_0003 P7 fix PR7-10: npos or a leading " (" keeps the full string
    // as the chip name (no empty chip from a degenerate engine label).
    if (paren != std::wstring::npos && paren > 0) {
        name.resize(paren);
    }
    return name;
}

// 261116_0003 P7: the localized count phrase with its number substituted.
// i18n.cpp has no printf/format layer (and its "{s}" tokens are replaced at
// each call site), so LanguageSearchCount carries the number as "{n}" and the
// swap happens here. A locale that somehow lost the token still shows a count
// (number appended) rather than silently dropping it; the P7 test pins the
// token in all 37 locales, so that branch is a defensive one.
std::wstring CountPhrase(std::size_t count) {
    const std::wstring number = std::to_wstring(count);
    std::wstring phrase = I18n::Get(StringId::LanguageSearchCount);
    const std::wstring token = L"{n}";
    const std::size_t at = phrase.find(token);
    if (at == std::wstring::npos) {
        return phrase + L" " + number;
    }
    phrase.replace(at, token.size(), number);
    return phrase;
}

// 261209_0001 L-04: measure exactly the header's current font and client width.
// A failed DC/font/extent lookup selects the shortest form, never the full one.
int MeasureHeaderTextCx(HWND header, const std::wstring& text) {
    HDC dc = ::GetDC(header);
    if (dc == nullptr) {
        return -1;
    }
    HFONT font = reinterpret_cast<HFONT>(::SendMessageW(header, WM_GETFONT, 0, 0));
    if (font == nullptr) {
        ::ReleaseDC(header, dc);
        return -1;
    }
    HGDIOBJ previous = ::SelectObject(dc, font);
    if (previous == nullptr) {
        ::ReleaseDC(header, dc);
        return -1;
    }
    SIZE extent = {};
    const BOOL measured = text.empty()
                              ? TRUE
                              : ::GetTextExtentPoint32W(
                                    dc, text.c_str(),
                                    static_cast<int>(text.size()), &extent);
    if (previous) {
        ::SelectObject(dc, previous);
    }
    ::ReleaseDC(header, dc);
    return measured ? static_cast<int>(extent.cx) : -1;
}

void MirrorHeaderCaption(PaletteWindow& w) { // 261227 4P
    wchar_t text[512] = {};
    ::GetWindowTextW(w.header, text, 512);
    ::SetWindowTextW(w.header_hit, text);
}

void UpdateHeader(PaletteWindow& w) {
    // 261119_0001 U3 (UI-language mode): the header names the SURFACE ("UI
    // 언어"), not a translation direction, and the engine chip is meaningless
    // here — no translation engine exists in this mode — so the chip is HIDDEN
    // (SW_HIDE) rather than relabeled with a fabricated count. Translation
    // surfaces use the measured role header and engine chip below; this branch
    // returns before either arm runs.
    if (w.state.surface() == language_palette::PickerSurface::TrayUiLanguage) {
        ::SetWindowTextW(w.header, I18n::Get(StringId::MenuUiLanguage).c_str());
        ::ShowWindow(w.chip, SW_HIDE);
        MirrorHeaderCaption(w); // 261227 4P
        return;
    }

    // 261209_0001 L-04/L-06: keep the active role visible by dropping the other
    // role first, then the keyboard hint, only as the measured header requires.
    // The caller omits the surface name. Tab / Shift+Tab stay the L-03 key names.
    const std::wstring source = I18n::Get(StringId::MenuSourceLang);
    const std::wstring target = I18n::Get(StringId::MenuTargetLang);
    const auto compose = [&](language_palette::TranslationHeaderVariant variant) {
        return language_palette::TranslationHeaderText(
            w.state.surface(), w.state.role(), L"", source, target, variant);
    };
    RECT header_rect = {};
    int available_cx = 0;
    if (::GetClientRect(w.header, &header_rect)) {
        available_cx = header_rect.right - header_rect.left;
    }
    const auto header_width = [&](language_palette::TranslationHeaderVariant variant) {
        return MeasureHeaderTextCx(w.header, compose(variant));
    };
    const int full_cx = header_width(language_palette::TranslationHeaderVariant::Full);
    const int active_and_tab_cx =
        header_width(language_palette::TranslationHeaderVariant::ActiveAndTab);
    const language_palette::TranslationHeaderVariant variant =
        language_palette::SelectTranslationHeaderVariant(
            w.state.surface(), available_cx, full_cx, active_and_tab_cx);
    ::SetWindowTextW(w.header, compose(variant).c_str());

    // 261116_0003 P7: the chip names the engine whose VIEW this list is and
    // how many languages that view offers, so the user can never mistake the
    // local shape (39 entries) for the cloud one (89 sources / 88 targets;
    // BO lacks kLangGoogle). The count is the POOL
    // size, never the filtered hit count: typing a query must not make the
    // header claim the engine suddenly offers fewer languages.
    // 261116_0003 P9b-3 U5 (CEO decision 1.b, decisions.md:540): the AUTO
    // view's chip is the dedicated auto label ALONE — the label already says
    // "local for supported languages, cloud for the rest", so counting the
    // local view's size beside it would re-introduce the half-truth. The
    // four concrete engine chips keep the engine name + " · " + count shape.
    const std::wstring chip =
        (w.state.engine() == LanguageEngine::Auto)
            ? EngineChipName(w.state.engine())
            : EngineChipName(w.state.engine()) + L" · " +
                  CountPhrase(w.state.pool().size());
    ::SetWindowTextW(w.chip, chip.c_str());
    MirrorHeaderCaption(w); // 261227 4P
}

int RowHeightPx(PaletteWindow& w); // 261227 4P
void EnsurePaletteMotion(PaletteWindow& w); // 261227 4P

// Repopulates the LISTBOX from the state's hit list and mirrors the state's
// selection into it (LB_SETCURSEL — the list owns no selection state of its
// own). The empty-result case swaps the list for the no-match STATIC.
void SyncList(PaletteWindow& w, bool animate_selection = true) { // 261227 4P
    ::SendMessageW(w.list, LB_RESETCONTENT, 0, 0);
    const auto& hits = w.state.hits();
    // 261119_0001 U3: the UI-language mode is the ONE surface whose AUTO pool
    // row renders the selector's own label (see RowText); every other surface
    // keeps the row shape it has always had.
    const bool ui_mode =
        w.state.surface() == language_palette::PickerSurface::TrayUiLanguage;
    for (const LanguageSearchHit& hit : hits) {
        const std::wstring row = RowText(w.state, *hit.language, ui_mode);
        ::SendMessageW(w.list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row.c_str()));
    }
    const int sel = w.state.selection();
    ::SendMessageW(w.list, LB_SETCURSEL, sel < 0 ? static_cast<WPARAM>(-1) : static_cast<WPARAM>(sel), 0);
    if (sel >= 0) {
        // Scroll-follow: only touch the top index when the selection left the
        // visible window (an unconditional LB_SETTOPINDEX would fight the
        // user's own scrolling).
        int top = static_cast<int>(::SendMessageW(w.list, LB_GETTOPINDEX, 0, 0)); // 261227 4P
        if (sel < top) {
            ::SendMessageW(w.list, LB_SETTOPINDEX, static_cast<WPARAM>(sel), 0);
        } else if (sel >= top + kRowsVisible) {
            ::SendMessageW(w.list, LB_SETTOPINDEX, static_cast<WPARAM>(sel - kRowsVisible + 1), 0);
        }
        // 261228 P2-8: the highlight is tracked in list-content coords;
        // PaintPaletteList subtracts the live top index so wheel scroll keeps
        // the bar glued to its row.
        const float target_y = static_cast<float>(sel * RowHeightPx(w));
        if (animate_selection && w.highlight_ready &&
            !ui::chrome::ShouldUseSystemHighContrastColors()) { // 261227 4P
            w.highlight.Start(w.highlight_shown_y, target_y, 0.085f,
                              ui::motion::Easing::kOutCubic);
            EnsurePaletteMotion(w);
        } else {
            w.highlight_shown_y = target_y;
            w.highlight_ready = true;
        }
    } else {
        w.highlight_ready = false;
    }
    const bool was_empty = // 261227 FR-W4-1: the control's own WS_VISIBLE flag
        (::GetWindowLongPtrW(w.no_match, GWL_STYLE) & WS_VISIBLE) != 0;
    ::ShowWindow(w.list, hits.empty() ? SW_HIDE : SW_SHOW);
    ::ShowWindow(w.no_match, hits.empty() ? SW_SHOW : SW_HIDE);
    ::InvalidateRect(w.list, nullptr, FALSE); // 261227 4P
    // 261227 FR-W4-1: the illustrated empty state is painted on the ROOT face
    // (PaintPaletteFace), so the root must repaint when the list swaps between
    // rows and the no-match STATIC. Only the flip invalidates the root; arrow
    // moves stay list-only.
    if (was_empty != hits.empty()) {
        ::InvalidateRect(w.hwnd, nullptr, FALSE);
    }
}

// EN_CHANGE: EDIT (UTF-16) -> UTF-8 -> the pure filter. The query itself is
// NEVER logged (privacy: the picker is the one place a user types freely) —
// 261116_0003 PR5-S1: nothing on this path reaches ANY log (no shape record,
// no length record). 261116_0003 PR5-10: the diag sites ELSEWHERE carry the
// audited shape fields only — result=/reason= enum tokens, surface=/role=,
// engine=, pool size, dpi=, gle=, and the committed row's code length
// (code_len=) — never the query text, its length, any user-language code,
// or any byte the user typed.
void OnQueryChanged(PaletteWindow& w) {
    std::wstring text;
    const int len = ::GetWindowTextLengthW(w.cue);
    if (len > 0) {
        text.resize(static_cast<std::size_t>(len) + 1, L'\0');
        const int copied = ::GetWindowTextW(w.cue, text.data(), static_cast<int>(text.size()));
        text.resize(copied > 0 ? static_cast<std::size_t>(copied) : 0);
    }
    w.state.SetQuery(ToUtf8(text));
    SyncList(w, false); // 261227 4P: query changes snap, arrow moves glide
    ::ShowWindow(w.clear, text.empty() ? SW_HIDE : SW_SHOW); // 261227 4P
    ::InvalidateRect(w.hwnd, nullptr, FALSE); // 261227 4P
}

// 261227 4P: row height in physical px. The LISTBOX reports the height it
// actually derived from the (DPI-scaled) shell font, so the visible-row count
// holds at every DPI instead of assuming the designer's 36 DIP. kRowDips is the
// fallback for a control that reports none (LB_ERR / 0).
int RowHeightPx(PaletteWindow& w) {
    const int measured = static_cast<int>(::SendMessageW(w.list, LB_GETITEMHEIGHT, 0, 0));
    return measured > 0 ? measured : ui::ScaleDipsToPixels(kRowDips, w.dpi);
}

// Whole-window height in physical px for the current DPI/font: the window is
// always exactly the DIP chrome plus kRowsVisible measured rows.
int PaletteHeightPx(PaletteWindow& w) {
    const UINT dpi = w.dpi;
    const int chip_space = // 261227 4P: UI-language mode has no engine row
        w.state.surface() == language_palette::PickerSurface::TrayUiLanguage
            ? 0
            : ui::ScaleDipsToPixels(kHeaderChipDips, dpi);
    return 2 * ui::ScaleDipsToPixels(kPadDips, dpi) +
           ui::ScaleDipsToPixels(kHeaderPillDips, dpi) + // 261227 4P
           chip_space +
           ui::ScaleDipsToPixels(kHeaderGapDips, dpi) +
           ui::ScaleDipsToPixels(kCueDips, dpi) +
           ui::ScaleDipsToPixels(kGapDips, dpi) +
           RowHeightPx(w) * kRowsVisible;
}

void UpdatePaletteRegion(PaletteWindow& w); // 261227 4P

void Layout(PaletteWindow& w) {
    const UINT dpi = w.dpi;
    const int pad = ui::ScaleDipsToPixels(kPadDips, dpi);
    const int inner = ui::ScaleDipsToPixels(kWidthDips, dpi) - 2 * pad;
    const bool ui_mode = // 261227 4P
        w.state.surface() == language_palette::PickerSurface::TrayUiLanguage;
    int y = pad;
    const int header_h = ui::ScaleDipsToPixels(kHeaderPillDips, dpi); // 261227 4P
    const int header_inset = ui::ScaleDipsToPixels(8, dpi);
    const int keycap_reserve = ui_mode ? 0 : ui::ScaleDipsToPixels(52, dpi);
    ::MoveWindow(w.header, pad + header_inset, y,
                 inner - 2 * header_inset - keycap_reserve, header_h, TRUE);
    ::MoveWindow(w.header_hit, pad, y, inner, header_h, TRUE);
    y += header_h;
    // 261116_0003 P7: the engine chip line occupies its own row directly under
    // the role label (see kHeaderChipDips); the gap below it stays the single
    // kHeaderGapDips the search field always had.
    const int chip_h = ui::ScaleDipsToPixels(kHeaderChipDips, dpi);
    ::MoveWindow(w.chip, pad, y, inner, chip_h, TRUE);
    y += ui_mode ? 0 : chip_h; // 261227 4P: remove the UI-language dead gap
    y += ui::ScaleDipsToPixels(kHeaderGapDips, dpi);
    const int cue_h = ui::ScaleDipsToPixels(kCueDips, dpi);
    const int edit_h = ui::ScaleDipsToPixels(kSearchEditDips, dpi); // 261227 4P
    const int icon_space = ui::ScaleDipsToPixels(34, dpi);
    ::MoveWindow(w.cue, pad + icon_space, y + (cue_h - edit_h) / 2,
                 inner - 2 * icon_space, edit_h, TRUE);
    const int clear_size = ui::ScaleDipsToPixels(28, dpi);
    ::MoveWindow(w.clear, pad + inner - icon_space, y + (cue_h - clear_size) / 2,
                 clear_size, clear_size, TRUE);
    y += cue_h + ui::ScaleDipsToPixels(kGapDips, dpi);
    const int list_h = RowHeightPx(w) * kRowsVisible;
    ::MoveWindow(w.list, pad, y, inner, list_h, TRUE);
    ::MoveWindow(w.no_match, pad, y + list_h / 2, inner, list_h - list_h / 2, TRUE);
    UpdatePaletteRegion(w); // 261227 4P
}

// 261116_0003 PR5-04(b)+PR5-S3: the new font is created BEFORE the old one is
// deleted, and the children are rebound to the NEW font BEFORE the old handle
// is deleted. Deleting first left the window fontless when the create then
// failed (the DPI-change path would silently drop to the system default), and
// a delete-before-rebind window keeps drawing through a stale HFONT between
// the two steps (the latent GDI use-after-free shape).
void ApplyFont(PaletteWindow& w) {
    const HFONT fresh = CreatePaletteFont(w.dpi);
    if (fresh == nullptr) {
        return; // keep the current font (the system default on first apply)
    }
    HFONT fresh_bold = nullptr; // 261227 4P
    LOGFONTW bold = {};
    if (::GetObjectW(fresh, sizeof(bold), &bold) != 0) {
        bold.lfWeight = FW_SEMIBOLD;
        fresh_bold = ::CreateFontIndirectW(&bold);
    }
    const HFONT previous = w.font;
    const HFONT previous_bold = w.font_bold; // 261227 4P
    w.font = fresh;
    w.font_bold = fresh_bold != nullptr ? fresh_bold : fresh; // 261227 4P
    for (HWND child : {w.header, w.chip, w.cue, w.list, w.no_match,
                       w.header_hit, w.clear}) { // 261227 4P
        ::SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(w.font), TRUE);
    }
    ::SendMessageW(w.list, LB_SETITEMHEIGHT, 0,
                   ui::ScaleDipsToPixels(kRowDips, w.dpi)); // 261227 4P
    if (previous) {
        ::DeleteObject(previous);
    }
    if (previous_bold && previous_bold != previous && previous_bold != w.font &&
        previous_bold != w.font_bold) {
        ::DeleteObject(previous_bold);
    }
}

// 261227 4P: Spotlight rendering. The native LISTBOX keeps selection,
// type-ahead, scrolling and UIA; this subclass owns only its client pixels.
RECT PaletteChildRect(HWND root, HWND child) {
    RECT rect = {};
    if (child == nullptr || ::GetWindowRect(child, &rect) == FALSE) return rect;
    POINT left_top{rect.left, rect.top};
    POINT right_bottom{rect.right, rect.bottom};
    ::ScreenToClient(root, &left_top);
    ::ScreenToClient(root, &right_bottom);
    return RECT{left_top.x, left_top.y, right_bottom.x, right_bottom.y};
}

void UpdatePaletteRegion(PaletteWindow& w) {
    if (w.hwnd == nullptr) return;
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        ::SetWindowRgn(w.hwnd, nullptr, TRUE);
        return;
    }
    RECT rc = {};
    ::GetClientRect(w.hwnd, &rc);
    const int radius = ui::ScaleDipsToPixels(12, w.dpi);
    HRGN region = ::CreateRoundRectRgn(0, 0, rc.right + 1, rc.bottom + 1,
                                      radius * 2, radius * 2);
    if (region != nullptr) ::SetWindowRgn(w.hwnd, region, TRUE);
}

bool BeginPaletteBuffer(HWND hwnd, ui::dialogchrome::ChromePaint& paint) {
    ui::dialogchrome::DialogChromeState& state = ui::dialogchrome::EnsureState(hwnd);
    if (!state.resources.Acquire(state.tokens, state.dpi)) return false;
    RECT rc = {};
    if (::GetClientRect(hwnd, &rc) == FALSE) return false;
    paint.hwnd = hwnd;
    paint.res = &state.resources;
    paint.state = &state;
    paint.t = &state.tokens;
    paint.dpi = state.dpi;
    paint.client = rc;
    paint.dc = state.resources.BeginBuffer(paint.Width(), paint.Height());
    if (paint.dc == nullptr) return false;
    paint.rt = state.resources.BindTarget(paint.dc, rc);
    return true;
}

ID2D1PathGeometry* PaletteIconGeometry(ui::icons::IconKind kind) {
    static std::array<ID2D1PathGeometry*,
                      static_cast<std::size_t>(ui::icons::IconKind::Count)> geometry = {};
    const int index = static_cast<int>(kind);
    if (index < 0 || index >= static_cast<int>(geometry.size())) return nullptr;
    if (geometry[static_cast<std::size_t>(index)] == nullptr) {
        ui::icons::BakeIcon(ui::dialogchrome::EnsureFactory(), kind,
                        &geometry[static_cast<std::size_t>(index)]);
    }
    return geometry[static_cast<std::size_t>(index)];
}

void DrawPaletteIcon(ui::dialogchrome::ChromePaint& paint, const RECT& rect,
                     ui::icons::IconKind kind, UINT32 rgb) {
    if (paint.rt != nullptr) {
        ID2D1PathGeometry* geometry = PaletteIconGeometry(kind);
        ID2D1SolidColorBrush* brush = paint.res->MutableBrush(paint.rt, rgb);
        ID2D1StrokeStyle* style = ui::icons::RoundStrokeStyle(ui::dialogchrome::EnsureFactory());
        if (geometry != nullptr && brush != nullptr && style != nullptr) {
            const D2D1_RECT_F bounds = D2D1::RectF(
                static_cast<float>(rect.left), static_cast<float>(rect.top),
                static_cast<float>(rect.right), static_cast<float>(rect.bottom));
            paint.rt->SetTransform(ui::icons::GridMatrix(bounds));
            paint.rt->DrawGeometry(geometry, brush, ui::icons::kStrokeDip, style);
            paint.rt->SetTransform(D2D1::Matrix3x2F::Identity());
            return;
        }
    }
    if (paint.dc == nullptr) return;
    const int cx = (rect.left + rect.right) / 2;
    const int cy = (rect.top + rect.bottom) / 2;
    const int radius = (rect.right - rect.left) / 4;
    if (kind == ui::icons::IconKind::Search) {
        HGDIOBJ old_pen = ::SelectObject(paint.dc, paint.res->Pen(rgb, 1));
        HGDIOBJ old_brush = ::SelectObject(paint.dc, ::GetStockObject(NULL_BRUSH));
        ::Ellipse(paint.dc, cx - radius, cy - radius, cx + radius, cy + radius);
        ::MoveToEx(paint.dc, cx + radius, cy + radius, nullptr);
        ::LineTo(paint.dc, rect.right - 1, rect.bottom - 1);
        ::SelectObject(paint.dc, old_brush);
        ::SelectObject(paint.dc, old_pen);
    } else {
        paint.Line(rect.left + 4, rect.top + 4, rect.right - 4, rect.bottom - 4, rgb, 1);
        paint.Line(rect.right - 4, rect.top + 4, rect.left + 4, rect.bottom - 4, rgb, 1);
    }
}

void PaletteText(HDC dc, HFONT font, const std::wstring& text, const RECT& rect,
                 COLORREF ink, UINT flags, bool rtl) {
    if (dc == nullptr || text.empty()) return;
    HGDIOBJ old_font = font != nullptr ? ::SelectObject(dc, font) : nullptr;
    const COLORREF old_ink = ::SetTextColor(dc, ink);
    const int old_mode = ::SetBkMode(dc, TRANSPARENT);
    RECT box = rect;
    ::DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &box,
                flags | (rtl ? DT_RTLREADING : 0u));
    ::SetBkMode(dc, old_mode);
    ::SetTextColor(dc, old_ink);
    if (old_font != nullptr) ::SelectObject(dc, old_font);
}

std::size_t PaletteDirectMatch(std::wstring_view text, std::wstring_view query) {
    if (query.empty() || query.size() > text.size()) return std::wstring::npos;
    const auto fold = [](wchar_t ch) {
        return ch >= L'A' && ch <= L'Z'
                   ? static_cast<wchar_t>(ch - L'A' + L'a')
                   : ch;
    };
    for (std::size_t i = 0; i + query.size() <= text.size(); ++i) {
        std::size_t j = 0;
        while (j < query.size() && fold(text[i + j]) == fold(query[j])) ++j;
        if (j == query.size()) return i;
    }
    return std::wstring::npos;
}

void PaletteHighlightText(PaletteWindow& w, HDC dc, const std::wstring& text,
                          const std::wstring& query, const RECT& rect,
                          UINT32 ink, bool rtl) {
    const std::size_t match = PaletteDirectMatch(text, query);
    const COLORREF color = ui::GdiOf(ink);
    const UINT flags = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX |
                       (rtl ? DT_RIGHT : DT_LEFT);
    if (match == std::wstring::npos) {
        PaletteText(dc, w.font, text, rect, color, flags | DT_END_ELLIPSIS, rtl);
        return;
    }
    int cursor = rect.left;
    const auto segment = [&](std::size_t begin, std::size_t count, HFONT font,
                             UINT32 segment_ink, bool ellipsis) {
        if (count == 0 || cursor >= rect.right) return;
        const std::wstring part = text.substr(begin, count);
        RECT measured = {};
        HGDIOBJ old_font = ::SelectObject(dc, font);
        ::DrawTextW(dc, part.c_str(), static_cast<int>(part.size()), &measured,
                    DT_CALCRECT | DT_NOPREFIX);
        if (old_font != nullptr) ::SelectObject(dc, old_font);
        RECT box{cursor, rect.top, rect.right, rect.bottom};
        PaletteText(dc, font, part, box, ui::GdiOf(segment_ink),
                    flags | (ellipsis ? DT_END_ELLIPSIS : 0u), rtl);
        cursor += measured.right;
    };
    segment(0, match, w.font, ink, false);
    segment(match, query.size(), w.font_bold, ui::GetActiveTheme().accent_primary, false);
    segment(match + query.size(), text.size() - match - query.size(), w.font, ink, true);
}

int PalettePillWidth(PaletteWindow& w, HDC dc, const std::wstring& text) {
    int width = ui::ScaleDipsToPixels(12, w.dpi);
    if (dc != nullptr && !text.empty()) {
        RECT measured = {};
        ::DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &measured,
                    DT_CALCRECT | DT_NOPREFIX);
        width += measured.right;
    }
    return width;
}

// 261227 FR-W4-1: the pills anchor to the ROW (`row_y` is the row's top in
// list-client pixels, `row_height` the measured row height), not to the list's
// vertical center — every visible row drew its pills at the list midpoint.
int PaletteDrawPills(PaletteWindow& w, ui::dialogchrome::ChromePaint& paint,
                     const LanguageInfo& language, int row_y, int row_height) {
    const ui::ThemeTokens& t = *paint.t;
    struct Pill {
        std::wstring text;
        ui::dialogchrome::StatusPillKind kind;
    };
    std::vector<Pill> pills;
    if (!language.code.empty()) {
        pills.push_back({ToUtf16(language.code), ui::dialogchrome::StatusPillKind::Neutral});
    }
    if (language.engine_mask != 0) {
        pills.push_back({L"\u2713", ui::dialogchrome::StatusPillKind::Ready});
    }
    if (IsRtlLanguageCode(language.code)) {
        pills.push_back({L"RTL", ui::dialogchrome::StatusPillKind::Warning});
    }
    if (w.state.IsUserRow(&language)) {
        pills.push_back({I18n::Get(StringId::SettingsPresetCustom),
                         ui::dialogchrome::StatusPillKind::Neutral});
    }
    HGDIOBJ old_font = ::SelectObject(paint.dc, w.font);
    int right = paint.client.right - ui::ScaleDipsToPixels(8, paint.dpi);
    const int height = ui::ScaleDipsToPixels(16, paint.dpi);
    const int gap = ui::ScaleDipsToPixels(4, paint.dpi);
    for (const Pill& pill : pills) {
        const int width = PalettePillWidth(w, paint.dc, pill.text);
        const RECT rc{right - width, row_y + (row_height - height) / 2,
                      right, row_y + (row_height + height) / 2};
        ui::dialogchrome::DrawStatusPill(paint.dc, rc, pill.kind, pill.text.c_str(), t,
                                     paint.dpi);
        right -= width + gap;
    }
    if (old_font != nullptr) ::SelectObject(paint.dc, old_font);
    return right;
}

void PaintPaletteList(PaletteWindow& w, HDC out) {
    ui::dialogchrome::ChromePaint paint;
    if (!BeginPaletteBuffer(w.list, paint)) return;
    const ui::ThemeTokens& t = *paint.t;
    paint.FillRectRgb(paint.client, t.surface_card);
    const int row_height = RowHeightPx(w);
    const int count = static_cast<int>(::SendMessageW(w.list, LB_GETCOUNT, 0, 0));
    const int top = static_cast<int>(::SendMessageW(w.list, LB_GETTOPINDEX, 0, 0));
    const int selected = w.state.selection();
    // 261228 P2-8: highlight_shown_y lives in list-content coords; convert to
    // the window coords this paint uses with the live top index.
    const float highlight_y =
        w.highlight_shown_y - static_cast<float>(top * row_height);
    paint.BeginDraw();
    if (selected >= 0 && selected < count && highlight_y >= 0.0f &&
        highlight_y + row_height > 0.0f && highlight_y < paint.Height()) {
        const int y = static_cast<int>(highlight_y);
        const int inset = ui::ScaleDipsToPixels(2, paint.dpi);
        const RECT row{inset, y + inset, paint.Width() - inset, y + row_height - inset};
        paint.FillRound(row, ui::ScaleDipsToPixels(6, paint.dpi), t.accent_subtle);
        const RECT accent{row.left, row.top + ui::ScaleDipsToPixels(5, paint.dpi),
                          row.left + ui::ScaleDipsToPixels(3, paint.dpi),
                          row.bottom - ui::ScaleDipsToPixels(5, paint.dpi)};
        paint.FillRound(accent, ui::ScaleDipsToPixels(2, paint.dpi), t.accent_primary);
    }
    paint.EndDraw();

    const auto& hits = w.state.hits();
    const bool ui_mode =
        w.state.surface() == language_palette::PickerSurface::TrayUiLanguage;
    const std::wstring query = ToUtf16(w.state.query());
    const int first = (std::max)(0, top);
    const int last = (std::min)(count, top + (paint.Height() + row_height - 1) / row_height + 1);
    for (int index = first; index < last; ++index) {
        if (index < 0 || static_cast<std::size_t>(index) >= hits.size()) continue;
        const LanguageSearchHit& hit = hits[static_cast<std::size_t>(index)];
        if (hit.language == nullptr) continue;
        const int y = (index - top) * row_height;
        const bool is_selected = index == selected;
        const std::wstring label = RowText(w.state, *hit.language, ui_mode);
        const int pills_left = PaletteDrawPills(w, paint, *hit.language, y, row_height); // 261227 FR-W4-1
        const int left = paint.client.left + ui::ScaleDipsToPixels(12, paint.dpi);
        const int right = (std::max)(left + ui::ScaleDipsToPixels(32, paint.dpi),
                                    pills_left - ui::ScaleDipsToPixels(8, paint.dpi));
        const bool rtl = IsRtlLanguageCode(hit.language->code);
        std::wstring alias;
        if (hit.alias != nullptr && !query.empty()) alias = ToUtf16(hit.alias);
        const bool alias_in_label =
            !alias.empty() && (label.find(alias) != std::wstring::npos ||
                               PaletteDirectMatch(label, alias) != std::wstring::npos);
        const bool secondary = !alias.empty() && !alias_in_label &&
                               PaletteDirectMatch(label, query) == std::wstring::npos;
        const int half = row_height / 2;
        const RECT primary{left, y + (secondary ? 0 : ui::ScaleDipsToPixels(2, paint.dpi)),
                           right, y + (secondary ? half : row_height)};
        PaletteHighlightText(w, paint.dc, label, query, primary,
                             is_selected ? t.text_primary : t.text_secondary, rtl);
        if (secondary) {
            const std::wstring alias_query =
                PaletteDirectMatch(alias, query) != std::wstring::npos ? query : L"";
            PaletteHighlightText(w, paint.dc, alias, alias_query,
                                 RECT{left, y + half, right, y + row_height},
                                 t.accent_primary, rtl);
        }
        if (index > 0) {
            paint.Line(left, y, paint.client.right - ui::ScaleDipsToPixels(8, paint.dpi),
                       y, ui::BlendOver(t.border_subtle, t.border_subtle_alpha,
                                        t.surface_card), 1);
        }
    }
    paint.res->EndBuffer(out, paint.Width(), paint.Height());
}

LRESULT CALLBACK PaletteListProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                  UINT_PTR sub, DWORD_PTR ref) {
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, PaletteListProc, sub);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    PaletteWindow* w = reinterpret_cast<PaletteWindow*>(ref);
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            ::DefSubclassProc(hwnd, msg, wp, lp);
            if (w != nullptr) {
                HDC dc = ::GetDC(hwnd);
                if (dc != nullptr) {
                    PaintPaletteList(*w, dc);
                    ::ReleaseDC(hwnd, dc);
                }
            }
            return 0;
        case WM_PRINTCLIENT:
            ::DefSubclassProc(hwnd, msg, wp, lp);
            if (w != nullptr) PaintPaletteList(*w, reinterpret_cast<HDC>(wp));
            return 0;
        default:
            break;
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

void PaintPaletteOverlayButton(PaletteWindow& w, HWND hwnd, HDC out) { // 261227 4P
    ui::dialogchrome::ChromePaint paint;
    if (!BeginPaletteBuffer(hwnd, paint)) return;
    const ui::ThemeTokens& t = *paint.t;
    const bool header = ::GetDlgCtrlID(hwnd) == kIdHeaderHit;
    paint.FillRectRgb(paint.client, header ? t.surface_card : t.surface_elevated);
    paint.BeginDraw();
    if (header) {
        paint.FillRound(paint.client, ui::ScaleDipsToPixels(14, paint.dpi),
                        t.surface_elevated);
        if (w.state.surface() != language_palette::PickerSurface::TrayUiLanguage) {
            const int key_w = ui::ScaleDipsToPixels(40, paint.dpi);
            const int key_h = ui::ScaleDipsToPixels(20, paint.dpi);
            const RECT key{paint.Width() - key_w - ui::ScaleDipsToPixels(8, paint.dpi),
                           (paint.Height() - key_h) / 2,
                           paint.Width() - ui::ScaleDipsToPixels(8, paint.dpi),
                           (paint.Height() + key_h) / 2};
            paint.FillRound(key, ui::ScaleDipsToPixels(5, paint.dpi), t.surface_pressed);
            paint.StrokeRound(key, ui::ScaleDipsToPixels(5, paint.dpi),
                              ui::BlendOver(t.border_subtle, t.border_subtle_alpha,
                                            t.surface_pressed), 1);
        }
    } else {
        const int size = ui::ScaleDipsToPixels(14, paint.dpi);
        const RECT cross{(paint.Width() - size) / 2, (paint.Height() - size) / 2,
                         (paint.Width() + size) / 2, (paint.Height() + size) / 2};
        DrawPaletteIcon(paint, cross, ui::icons::IconKind::ClearX, t.text_secondary);
        if (::GetFocus() == hwnd) { // 261227 FR-W5: keyboard focus ring
            paint.StrokeRound(paint.client, ui::ScaleDipsToPixels(6, paint.dpi),
                              t.focus_ring, ui::dialogchrome::ScaleDip(1, paint.dpi));
        }
    }
    paint.EndDraw();
    if (header) {
        wchar_t text[512] = {};
        ::GetWindowTextW(hwnd, text, 512);
        const bool ui_mode =
            w.state.surface() == language_palette::PickerSurface::TrayUiLanguage;
        const int right_reserve = ui_mode ? 8 : 52;
        const RECT label{ui::ScaleDipsToPixels(8, paint.dpi), 0,
                         paint.Width() - ui::ScaleDipsToPixels(right_reserve, paint.dpi),
                         paint.Height()};
        PaletteText(paint.dc, w.font, text, label, ui::GdiOf(t.text_primary),
                    DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX, false);
        if (!ui_mode) {
            const int key_w = ui::ScaleDipsToPixels(40, paint.dpi);
            const int key_h = ui::ScaleDipsToPixels(20, paint.dpi);
            const RECT key{paint.Width() - key_w - ui::ScaleDipsToPixels(8, paint.dpi),
                           (paint.Height() - key_h) / 2,
                           paint.Width() - ui::ScaleDipsToPixels(8, paint.dpi),
                           (paint.Height() + key_h) / 2};
            PaletteText(paint.dc, w.font, L"Tab", key, ui::GdiOf(t.text_secondary),
                        DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX, false);
        }
    }
    paint.res->EndBuffer(out, paint.Width(), paint.Height());
}

LRESULT CALLBACK PaletteOverlayButtonProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                           UINT_PTR sub, DWORD_PTR ref) {
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, PaletteOverlayButtonProc, sub);
        ui::dialogchrome::RemovePainter(hwnd);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    PaletteWindow* w = reinterpret_cast<PaletteWindow*>(ref);
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            HDC dc = ::BeginPaint(hwnd, &ps);
            if (w != nullptr) PaintPaletteOverlayButton(*w, hwnd, dc);
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_PRINTCLIENT:
            if (w != nullptr) PaintPaletteOverlayButton(*w, hwnd, reinterpret_cast<HDC>(wp));
            return 0;
        case WM_SETCURSOR:
            ::SetCursor(::LoadCursorW(nullptr, MAKEINTRESOURCEW(32649)));
            return TRUE;
        case WM_SETFOCUS: // 261227 FR-W5: repaint the Clear focus ring
        case WM_KILLFOCUS:
            ::InvalidateRect(hwnd, nullptr, FALSE);
            break;
        default:
            break;
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

LRESULT CALLBACK PaletteBorderlessEditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                            UINT_PTR sub, DWORD_PTR) {
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, PaletteBorderlessEditProc, sub);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    switch (msg) {
        case WM_ERASEBKGND: {
            ui::dialogchrome::DialogChromeState& state = ui::dialogchrome::EnsureState(hwnd);
            if (state.resources.Acquire(state.tokens, state.dpi)) {
                RECT rc = {};
                ::GetClientRect(hwnd, &rc);
                if (HBRUSH brush = state.resources.Brush(state.tokens.surface_elevated)) {
                    ::FillRect(reinterpret_cast<HDC>(wp), &rc, brush);
                    return 1;
                }
            }
            break;
        }
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            if (HWND root = ui::dialogchrome::RootOf(hwnd)) {
                ::InvalidateRect(root, nullptr, FALSE);
            }
            break;
        default:
            break;
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

void PaintPaletteFace(PaletteWindow& w, HDC out) {
    ui::dialogchrome::ChromePaint paint;
    if (!BeginPaletteBuffer(w.hwnd, paint)) return;
    const ui::ThemeTokens& t = *paint.t;
    paint.FillRectRgb(paint.client, t.surface_card);
    const RECT header = PaletteChildRect(w.hwnd, w.header_hit);
    const RECT clear = PaletteChildRect(w.hwnd, w.clear);
    RECT search = PaletteChildRect(w.hwnd, w.cue);
    const int search_pad = ui::ScaleDipsToPixels(9, paint.dpi);
    search.left = ui::ScaleDipsToPixels(kPadDips, paint.dpi);
    search.right = paint.client.right - search.left;
    search.top -= search_pad;
    search.bottom = search.top + ui::ScaleDipsToPixels(kCueDips, paint.dpi);
    paint.BeginDraw();
    paint.FillRound(header, ui::ScaleDipsToPixels(14, paint.dpi), t.surface_elevated);
    paint.FillRound(search, ui::ScaleDipsToPixels(19, paint.dpi), t.surface_elevated);
    const UINT32 border = ui::BlendOver(t.border_strong, 0.55f, t.surface_card);
    paint.StrokeRound(search, ui::ScaleDipsToPixels(19, paint.dpi), border, 1);
    if (::GetFocus() == w.cue) {
        paint.StrokeRound(search, ui::ScaleDipsToPixels(19, paint.dpi), t.focus_ring,
                          ui::dialogchrome::ScaleDip(1, paint.dpi));
    }
    const int icon_size = ui::ScaleDipsToPixels(16, paint.dpi);
    const RECT magnifier{search.left + ui::ScaleDipsToPixels(10, paint.dpi),
                         (search.top + search.bottom - icon_size) / 2,
                         search.left + ui::ScaleDipsToPixels(10, paint.dpi) + icon_size,
                         (search.top + search.bottom + icon_size) / 2};
    DrawPaletteIcon(paint, magnifier, ui::icons::IconKind::Search, t.text_secondary);
    if (::IsWindowVisible(w.clear)) {
        const int clear_icon = ui::ScaleDipsToPixels(14, paint.dpi);
        const RECT cross{(clear.left + clear.right - clear_icon) / 2,
                         (clear.top + clear.bottom - clear_icon) / 2,
                         (clear.left + clear.right + clear_icon) / 2,
                         (clear.top + clear.bottom + clear_icon) / 2};
        DrawPaletteIcon(paint, cross, ui::icons::IconKind::ClearX, t.text_secondary);
    }
    if (!w.state.HasHits() && ::IsWindowVisible(w.no_match)) {
        const RECT empty = PaletteChildRect(w.hwnd, w.no_match);
        const int radius = ui::ScaleDipsToPixels(26, paint.dpi);
        const int cx = (empty.left + empty.right) / 2;
        const int cy = empty.top - radius - ui::ScaleDipsToPixels(8, paint.dpi);
        paint.FillEllipse(RECT{cx - radius, cy - radius, cx + radius, cy + radius},
                          t.accent_subtle);
        const int glyph = ui::ScaleDipsToPixels(30, paint.dpi);
        DrawPaletteIcon(paint, RECT{cx - glyph / 2, cy - glyph / 2,
                                    cx + glyph / 2, cy + glyph / 2},
                        ui::icons::IconKind::Search, t.text_secondary);
        paint.FillEllipse(RECT{cx + radius - 4, cy - radius - 5,
                               cx + radius + 5, cy - radius + 4}, t.accent_primary);
        paint.FillEllipse(RECT{cx - radius - 6, cy + radius - 8,
                               cx - radius + 2, cy + radius}, t.state_busy);
    }
    paint.StrokeRound(paint.client, ui::ScaleDipsToPixels(12, paint.dpi), border, 1);
    paint.EndDraw();
    if (w.state.surface() != language_palette::PickerSurface::TrayUiLanguage) {
        const int key_w = ui::ScaleDipsToPixels(40, paint.dpi);
        const int key_h = ui::ScaleDipsToPixels(20, paint.dpi);
        const RECT key{header.right - key_w - ui::ScaleDipsToPixels(8, paint.dpi),
                       (header.top + header.bottom - key_h) / 2,
                       header.right - ui::ScaleDipsToPixels(8, paint.dpi),
                       (header.top + header.bottom + key_h) / 2};
        paint.BeginDraw();
        paint.FillRound(key, ui::ScaleDipsToPixels(5, paint.dpi), t.surface_pressed);
        paint.StrokeRound(key, ui::ScaleDipsToPixels(5, paint.dpi),
                          ui::BlendOver(t.border_subtle, t.border_subtle_alpha,
                                        t.surface_pressed), 1);
        paint.EndDraw();
        PaletteText(paint.dc, w.font, L"Tab", key, ui::GdiOf(t.text_secondary),
                    DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX, false);
    }
    paint.res->EndBuffer(out, paint.Width(), paint.Height());
}

void PaletteRelayoutHook(HWND hwnd, int, int, UINT dpi) {
    PaletteWindow* w = FromWindow(hwnd);
    if (w == nullptr) return;
    w->dpi = dpi;
    ApplyFont(*w);
    Layout(*w);
    UpdateHeader(*w);
    SyncList(*w, false);
}

void ApplySpotlightChrome(PaletteWindow& w) {
    if (ui::chrome::ShouldUseSystemHighContrastColors()) return;
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    ui::dialogchrome::ApplyDialogChrome(w.hwnd, t, t.chrome.dwm_corner_preference);
    ui::dialogchrome::SetDialogRelayoutHook(w.hwnd, PaletteRelayoutHook);
    ui::dialogchrome::SubclassPushButton(w.header_hit, ui::dialogchrome::PushKind::Normal);
    ui::dialogchrome::SubclassPushButton(w.clear, ui::dialogchrome::PushKind::Normal);
    ::SetWindowSubclass(w.header_hit, PaletteOverlayButtonProc, kPaletteButtonSubclass,
                        reinterpret_cast<DWORD_PTR>(&w));
    ::SetWindowSubclass(w.clear, PaletteOverlayButtonProc, kPaletteButtonSubclass,
                        reinterpret_cast<DWORD_PTR>(&w));
    ui::dialogchrome::SubclassEditFrame(w.cue);
    ui::dialogchrome::RemovePainter(w.cue); // retain the kit margins, use the Pill's frame
    ::SetWindowSubclass(w.cue, PaletteBorderlessEditProc, kPaletteEditSubclass, 0);
    ::SetWindowSubclass(w.list, PaletteListProc, kPaletteListSubclass,
                        reinterpret_cast<DWORD_PTR>(&w));
}

void UpdatePaletteMotion(PaletteWindow& w, float dt) {
    bool moving = false;
    if (w.entrance_active) {
        const float value = w.entrance.Update(dt);
        const int glide = ui::ScaleDipsToPixels(
            static_cast<int>((1.0f - value) * 6.0f + 0.5f), w.dpi);
        ::SetLayeredWindowAttributes(w.hwnd, 0, static_cast<BYTE>(value * 255.0f),
                                     LWA_ALPHA);
        ::SetWindowPos(w.hwnd, nullptr, w.entrance_origin.x,
                       w.entrance_origin.y + glide, 0, 0,
                       SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        if (w.entrance.Settled()) {
            w.entrance_active = false;
            ::SetLayeredWindowAttributes(w.hwnd, 0, 255, LWA_ALPHA);
            ::SetWindowPos(w.hwnd, nullptr, w.entrance_origin.x, w.entrance_origin.y,
                           0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        } else {
            moving = true;
        }
    }
    if (!w.highlight.Settled()) {
        w.highlight_shown_y = w.highlight.Update(dt);
        ::InvalidateRect(w.list, nullptr, FALSE);
        moving = true;
    }
    if (moving) ::InvalidateRect(w.hwnd, nullptr, FALSE);
    if (!moving && w.motion_id != ui::AnimationScheduler::kInvalidId) {
        w.animation.Unregister(w.motion_id);
        w.motion_id = ui::AnimationScheduler::kInvalidId;
    }
}

void EnsurePaletteMotion(PaletteWindow& w) {
    if (w.motion_id != ui::AnimationScheduler::kInvalidId || w.hwnd == nullptr) return;
    w.animation.Attach(w.hwnd);
    w.motion_id = w.animation.Register([&w](float dt) { UpdatePaletteMotion(w, dt); });
}

void BeginPaletteEntrance(PaletteWindow& w, const POINT& origin, const RECT& work) {
    w.entrance_origin = origin;
    if (ui::chrome::ShouldUseSystemHighContrastColors() ||
        ui::motion::ReducedMotionEnabled()) {
        ::SetLayeredWindowAttributes(w.hwnd, 0, 255, LWA_ALPHA);
        return;
    }
    w.entrance.Start(0.0f, 1.0f, 0.120f, ui::motion::Easing::kOutQuart);
    w.entrance_active = true;
    const POINT start = ui::ClampWindowOrigin(
        origin.x, origin.y + ui::ScaleDipsToPixels(6, w.dpi),
        ui::ScaleDipsToPixels(kWidthDips, w.dpi), PaletteHeightPx(w),
        ui::ScaleDipsToPixels(kPadDips, w.dpi), work);
    ::SetLayeredWindowAttributes(w.hwnd, 0, 0, LWA_ALPHA);
    ::SetWindowPos(w.hwnd, nullptr, start.x, start.y, 0, 0,
                   SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    EnsurePaletteMotion(w);
}

bool CreateChildren(PaletteWindow& w) {
    const HINSTANCE instance = ::GetModuleHandleW(nullptr);
    const int pad = ui::ScaleDipsToPixels(kPadDips, w.dpi);
    const int inner = ui::ScaleDipsToPixels(kWidthDips, w.dpi) - 2 * pad;

    w.header = ::CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT,
                                 pad, pad, inner, 1, w.hwnd,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdHeader)),
                                 instance, nullptr);
    // 261116_0003 P7: the engine chip + count line. Same standard SS_LEFT
    // STATIC as the role label (the OS draws it and the shell font applies
    // through ApplyFont); its text is set by UpdateHeader, never a literal
    // here. One line, clipped at the inner width by the control itself, so it
    // can never reach past the 372-DIP popup edge.
    w.chip = ::CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT,
                               pad, pad, inner, 1, w.hwnd,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdChip)),
                               instance, nullptr);
    w.cue = ::CreateWindowExW(0, L"EDIT", L"", // 261227 4P
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_LEFT,
                              pad, pad, inner, 1, w.hwnd,
                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdCue)),
                              instance, nullptr);
    w.list = ::CreateWindowExW(0, L"LISTBOX", L"", // 261227 4P
                               WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP |
                                   LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                               pad, pad, inner, 1, w.hwnd,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdList)),
                               instance, nullptr);
    if (w.header == nullptr || w.chip == nullptr || w.cue == nullptr || w.list == nullptr) {
        return false;
    }

    // The no-match STATIC is created AFTER the list so it sits above it in the
    // child z-order; the two share a rect and SyncList shows exactly one.
    w.no_match = ::CreateWindowExW(0, L"STATIC", I18n::Get(StringId::LanguageSearchNoMatch).c_str(),
                                   WS_CHILD | SS_CENTER | SS_CENTERIMAGE,
                                   pad, pad, inner, 1, w.hwnd,
                                   reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdNoMatch)),
                                   instance, nullptr);
    if (w.no_match == nullptr) {
        return false;
    }

    w.header_hit = ::CreateWindowExW(0, L"BUTTON", L"",
                                     WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                     pad, pad, inner, 1, w.hwnd,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdHeaderHit)),
                                     instance, nullptr);
    // 261227 FR-W5 (5C P2-4): the Clear button is a real tab stop with a
    // localized accessible caption. The themed overlay painter draws the
    // ClearX glyph and never paints the caption; UIA and the High Contrast
    // native button read it.
    const std::wstring clear_name = I18n::Get(StringId::SystemPromptPresetClearBtn);
    w.clear = ::CreateWindowExW(0, L"BUTTON", clear_name.c_str(),
                                WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
                                pad, pad, 1, 1, w.hwnd,
                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdClear)),
                                instance, nullptr);
    if (w.header_hit == nullptr || w.clear == nullptr) return false;
    ::ShowWindow(w.header, SW_HIDE); // 261227 4P: the accessible button owns the pill

    // 261116_0003 PR5-04(e): cap the query text at 256 chars — a mega-paste
    // would otherwise churn the live filter (and the whole list rebuild) on
    // every EN_CHANGE of an edit that never needs to hold a language name
    // anywhere near that long.
    ::SendMessageW(w.cue, EM_SETLIMITTEXT, 256, 0);
    // Cue banner (REQ-050's EM_SETCUEBANNER idiom — the gray placeholder the
    // OpenAI settings edits already use). MSVC's SDK header defines it; the
    // local #define keeps the file independent of the SDK version.
    ::SendMessageW(w.cue, EM_SETCUEBANNER, TRUE,
                   reinterpret_cast<LPARAM>(I18n::Get(StringId::LanguageSearchCue).c_str()));
    return true;
}

// Ends the invocation. The window is destroyed here; the entry point's modal
// loop observes `done` on its next iteration and returns.
void ClosePalette(PaletteWindow& w) {
    if (!w.done) {
        w.done = true;
        if (w.hwnd && ::IsWindow(w.hwnd)) {
            ::DestroyWindow(w.hwnd);
        }
    }
}

// Commits `row` (Enter on the selection, or a double-click on a row) and closes.
// An empty result list has nothing to commit: Enter is a documented no-op
// (designer §4.5), so the popup stays open.
void CommitRow(PaletteWindow& w, const LanguageInfo* row) {
    if (row == nullptr) {
        return;
    }
    w.committed = true;
    w.committed_code = row->code;
    w.committed_name_en = std::string(language_palette::PickerState::PayloadOf(row));
    // 261209_0001 S-01: shape-only commit diagnostics — a committed code is a
    // config token (a registered user-language code is user-defined), so the
    // log carries its length, never the text.
    DIAG_LOG("UI", "lang_palette_commit surface=%d role=%d code_len=%zu",
             static_cast<int>(w.state.surface()), static_cast<int>(w.state.role()),
             w.committed_code.size());
    ClosePalette(w);
}

// Pre-translate hook of the modal loop: the four navigation keys never reach
// the EDIT/LISTBOX controls (Tab must flip the ROLE, never move focus; ↑↓ must
// move the LISTBOX selection while the caret stays in the EDIT). Everything
// else falls through to TranslateMessage/DispatchMessage untouched — including
// every WM_SYSKEYDOWN (261116_0003 PR5-02(a): Alt+key and F10 must keep their
// system semantics; swallowing SYSKEYDOWN here made Alt+Tab flip the picker
// role, Alt+Enter commit and Alt+Esc cancel instead of leaving the popup).
bool HandleNavigationKey(PaletteWindow& w, const MSG& msg) {
    // Only the popup's own window tree — the modal loop also pumps messages for
    // the rest of the app (the same scope a modal dialog has), and a key aimed
    // at another window must never be swallowed by the picker.
    if (msg.hwnd != w.hwnd && msg.hwnd != w.cue && msg.hwnd != w.list &&
        msg.hwnd != w.header_hit && msg.hwnd != w.clear) { // 261227 4P
        return false;
    }
    if (msg.message != WM_KEYDOWN) { // PR5-02(a): WM_SYSKEYDOWN is NOT handled
        return false;
    }
    using language_palette::PickerCommand;
    switch (msg.wParam) {
        case VK_UP:
            if (w.state.Apply(PickerCommand::MoveUp).changed) {
                SyncList(w);
            }
            return true;
        case VK_DOWN:
            if (w.state.Apply(PickerCommand::MoveDown).changed) {
                SyncList(w);
            }
            return true;
        case VK_RETURN:
        case VK_SELECT: {
            // 261227 FR-W5 (5C P2-4): Enter on the keyboard-focused Clear
            // button performs its click action (clear the query) instead of
            // committing the highlighted row.
            if (::GetFocus() == w.clear && ::IsWindowVisible(w.clear)) {
                ::SetWindowTextW(w.cue, L"");
                ::SetFocus(w.cue);
                return true;
            }
            // The focused control never sees Enter (no default button exists in
            // a non-dialog window), so there is no beep to suppress. An empty
            // result list commits nothing and leaves the popup open.
            const language_palette::PickerResolution resolution =
                w.state.Apply(PickerCommand::Commit);
            if (resolution.committed) {
                CommitRow(w, resolution.row);
            }
            return true;
        }
        case VK_ESCAPE: {
            w.state.Apply(PickerCommand::Cancel);
            DIAG_LOG("UI", "lang_palette_cancel surface=%d role=%d reason=esc",
                     static_cast<int>(w.state.surface()),
                     static_cast<int>(w.state.role()));
            ClosePalette(w);
            return true;
        }
        case VK_TAB: {
            // 261227 FR-W5 (5C P2-4): the Clear button is in the Tab chain.
            // Shift+Tab from the search EDIT moves focus into a visible Clear
            // button, and Tab/Shift+Tab from Clear returns to the EDIT. Every
            // other focus keeps the existing Tab role-flip shortcut.
            // Shift+Tab lands here too: two roles, so both directions flip.
            // 261119_0001 U3: consume the resolution and repaint only when the
            // flip actually moved something. In the UI-language mode FlipRole
            // is a pure no-op (one role, one pool — see PickerState::FlipRole),
            // and re-seating/repainting there would churn the list for
            // nothing; every translation surface reports changed == true and
            // keeps the exact pre-U3 repaint behavior.
            const HWND focused = ::GetFocus();
            const bool clear_visible = ::IsWindowVisible(w.clear) != FALSE;
            if (clear_visible && focused == w.clear) {
                ::SetFocus(w.cue);
            } else if (clear_visible && focused == w.cue &&
                       (::GetKeyState(VK_SHIFT) & 0x8000) != 0) {
                ::SetFocus(w.clear);
            } else {
                const language_palette::PickerResolution resolution =
                    w.state.Apply(PickerCommand::FlipRole);
                if (resolution.changed) {
                    UpdateHeader(w);
                    SyncList(w);
                }
            }
            return true;
        }
        default:
            return false;
    }
}

LRESULT CALLBACK PaletteWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    PaletteWindow* w = FromWindow(hwnd);
    if (w == nullptr) {
        // WM_NCCREATE / WM_CREATE before GWLP_USERDATA is published (and any
        // message to a half-created window).
        if (msg == WM_NCCREATE) {
            const CREATESTRUCTW* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                                reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    if (w->animation.HandleMessage(hwnd, msg, wParam, lParam)) { // 261227 4P
        return 0;
    }

    switch (msg) {
        case WM_COMMAND: {
            const int id = LOWORD(wParam);
            const int code = HIWORD(wParam);
            if (id == kIdCue && code == EN_CHANGE) {
                OnQueryChanged(*w);
                return 0;
            }
            if (id == kIdList && code == LBN_SETFOCUS) {
                // 261116_0003 PR5-06: the LBN_SELCHANGE arm below fires on
                // selection CHANGE only — clicking the ALREADY-selected row or
                // the list's blank area still gives the LISTBOX focus with no
                // notification, and the next keystroke is eaten by listbox
                // type-ahead instead of reaching the cue EDIT. Refocus on the
                // list's focus GAIN (the listbox carries LBS_NOTIFY, so the
                // notification IS delivered), covering every path that hands
                // the list focus; handing the focus straight back sends the
                // list LBN_KILLFOCUS, so no notification loop is possible.
                ::SetFocus(w->cue);
                return 0;
            }
            if (id == kIdList && code == LBN_SELCHANGE) {
                // Mouse/keyboard click inside the list: adopt it as the state's
                // selection so a following ↑↓ continues from the clicked row.
                w->state.SelectRow(
                    static_cast<int>(::SendMessageW(w->list, LB_GETCURSEL, 0, 0)));
                if (w->state.selection() >= 0 &&
                    !ui::chrome::ShouldUseSystemHighContrastColors()) { // 261227 4P
                    const float target_y = static_cast<float>(
                        w->state.selection() * RowHeightPx(*w));
                    if (w->highlight_ready) {
                        w->highlight.Start(w->highlight_shown_y, target_y, 0.085f,
                                           ui::motion::Easing::kOutCubic);
                        EnsurePaletteMotion(*w);
                    } else {
                        w->highlight_shown_y = target_y;
                        w->highlight_ready = true;
                    }
                    ::InvalidateRect(w->list, nullptr, FALSE);
                }
                // 261116_0003 PR5-02(b): the click handed focus to the LISTBOX;
                // give it straight back to the cue EDIT, or the next keystrokes
                // hit listbox type-ahead and the live filter stops.
                ::SetFocus(w->cue);
                return 0;
            }
            if (id == kIdList && code == LBN_DBLCLK) {
                // Double-click commits the row it landed on (designer §4.5).
                const int index = static_cast<int>(::SendMessageW(w->list, LB_GETCURSEL, 0, 0));
                const language_palette::PickerResolution resolution =
                    w->state.Apply(language_palette::PickerCommand::ActivateRow, index);
                if (resolution.committed) {
                    CommitRow(*w, resolution.row);
                }
                return 0;
            }
            if (id == kIdHeaderHit && code == BN_CLICKED) { // 261227 4P
                const language_palette::PickerResolution resolution =
                    w->state.Apply(language_palette::PickerCommand::FlipRole);
                if (resolution.changed) {
                    UpdateHeader(*w);
                    SyncList(*w);
                }
                ::SetFocus(w->cue);
                return 0;
            }
            if (id == kIdClear && code == BN_CLICKED) { // 261227 4P
                ::SetWindowTextW(w->cue, L"");
                ::SetFocus(w->cue);
                return 0;
            }
            return 0;
        }

        case WM_ACTIVATE: {
            // Click-outside dismissal. Armed only AFTER the popup has been
            // active once, so the WA_INACTIVE some shells deliver around
            // ShowWindow/SetForegroundWindow cannot close the popup on open.
            // The close is POSTED rather than performed inline: destroying a
            // window from inside its own WM_ACTIVATE handler re-enters the
            // activation machinery.
            if (LOWORD(wParam) == WA_INACTIVE) {
                if (w->deactivate_dismiss) {
                    DIAG_LOG("UI", "lang_palette_cancel surface=%d role=%d reason=deactivate",
                             static_cast<int>(w->state.surface()),
                             static_cast<int>(w->state.role()));
                    ::PostMessageW(hwnd, WM_CLOSE, 0, 0);
                }
            } else {
                w->deactivate_dismiss = true;
            }
            return 0;
        }

        case WM_DPICHANGED: {
            // 261227 4P: the chrome kit invokes PaletteRelayoutHook after its
            // suggested-rect move; size to the measured rows and clamp again.
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            w->dpi = ui::WindowDpi(hwnd);
            if (ui::chrome::ShouldUseSystemHighContrastColors()) { // 261227 4P
                PaletteRelayoutHook(hwnd, 0, 0, w->dpi);
            }
            w->entrance_active = false;
            if (w->motion_id != ui::AnimationScheduler::kInvalidId) {
                w->animation.Unregister(w->motion_id);
                w->motion_id = ui::AnimationScheduler::kInvalidId;
            }
            const int width = ui::ScaleDipsToPixels(kWidthDips, w->dpi);
            const int height = PaletteHeightPx(*w);
            int x = 0; // 261227 4P
            int y = 0; // 261227 4P
            if (suggested != nullptr) {
                x = suggested->left; // 261227 4P
                y = suggested->top; // 261227 4P
            } else {
                RECT frame = {}; // 261227 4P
                ::GetWindowRect(hwnd, &frame);
                x = frame.left;
                y = frame.top;
            }
            ::SetWindowPos(hwnd, nullptr, x, y, width, height, // 261227 4P
                           SWP_NOZORDER | SWP_NOACTIVATE);
            MONITORINFO info = {};
            info.cbSize = sizeof(info);
            const HMONITOR monitor = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
            if (monitor != nullptr && ::GetMonitorInfoW(monitor, &info) != FALSE) {
                const POINT clamped = ui::ClampWindowOrigin(
                    x, y, width, height, ui::ScaleDipsToPixels(kPadDips, w->dpi),
                    info.rcWork);
                if (clamped.x != x || clamped.y != y) {
                    ::SetWindowPos(hwnd, nullptr, clamped.x, clamped.y, 0, 0,
                                   SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                }
                w->entrance_origin = clamped;
            }
            ::SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
            UpdatePaletteRegion(*w);
            return 0;
        }

        case WM_SETTINGCHANGE: // 261227 4P
            ui::motion::InvalidateReducedMotionCache();
            if (ui::chrome::ShouldUseSystemHighContrastColors()) {
                ui::chrome::ApplyDarkCaption(hwnd, false);
                ui::chrome::ResetWin11WindowChromeColors(hwnd);
                ui::chrome::RevertDarkExplorerThemeTree(hwnd);
                UpdatePaletteRegion(*w);
                ::SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
                ::RedrawWindow(hwnd, nullptr, nullptr,
                               RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
            }
            if (ui::motion::ReducedMotionEnabled()) {
                w->entrance_active = false;
                w->highlight.Start(w->highlight_shown_y, w->highlight_shown_y, 0.0f);
                SyncList(*w, false);
                ::SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
                ::InvalidateRect(hwnd, nullptr, TRUE);
            }
            break;

        case WM_CLOSE:
            ClosePalette(*w);
            return 0;

        case WM_PAINT: // 261227 4P
            if (!ui::chrome::ShouldUseSystemHighContrastColors()) {
                PAINTSTRUCT ps = {};
                HDC dc = ::BeginPaint(hwnd, &ps);
                PaintPaletteFace(*w, dc);
                ::EndPaint(hwnd, &ps);
                return 0;
            }
            break;

        case WM_ERASEBKGND: {
            if (ui::chrome::ShouldUseSystemHighContrastColors()) { // 261227 4P
                RECT rc = {};
                ::GetClientRect(hwnd, &rc);
                ::FillRect(reinterpret_cast<HDC>(wParam), &rc,
                           ::GetSysColorBrush(COLOR_BTNFACE));
                return 1;
            }
            // 261128_0001 (core-dialog chrome): a WS_POPUP is not a dialog
            // box, so no WM_CTLCOLORDLG ever paints its face — the gaps the
            // children do not cover (padding, the header/cue/list gaps) are
            // erased here with the same dialog brush the CTLCOLOR arms
            // reflect. Pure background fill; the controls stay native.
            const ui::chrome::DarkDialogBrushes& brushes = PaletteDarkBrushes();
            if (brushes.dlg == nullptr) {
                break; // pre-SetColors fallback: the light class brush
            }
            RECT rc = {};
            ::GetClientRect(hwnd, &rc);
            ::FillRect(reinterpret_cast<HDC>(wParam), &rc, brushes.dlg);
            return 1;
        }

        case WM_CTLCOLORDLG:
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            if (ui::chrome::ShouldUseSystemHighContrastColors()) { // 261227 4P
                break;
            }
            if (msg == WM_CTLCOLORSTATIC &&
                reinterpret_cast<HWND>(lParam) == w->header &&
                !ui::chrome::ShouldUseSystemHighContrastColors()) { // 261227 4P
                ui::dialogchrome::DialogChromeState& state = ui::dialogchrome::EnsureState(hwnd);
                if (state.resources.Acquire(state.tokens, state.dpi)) {
                    HDC dc = reinterpret_cast<HDC>(wParam);
                    ::SetTextColor(dc, ui::GdiOf(state.tokens.text_primary));
                    ::SetBkColor(dc, ui::GdiOf(state.tokens.surface_elevated));
                    if (HBRUSH brush = state.resources.Brush(state.tokens.surface_elevated)) {
                        return reinterpret_cast<LRESULT>(brush);
                    }
                }
            }
            // 261128_0001: the shared dark brush set (surface_card face,
            // surface_elevated fields, theme text colors) layered on
            // DarkMode_Explorer — zero owner draw, the controls stay native.
            HBRUSH brush = PaletteDarkBrushes().HandleCtlColor(msg, reinterpret_cast<HDC>(wParam), reinterpret_cast<HWND>(lParam));
            if (brush == nullptr) {
                break; // unhandled: DefWindowProc default processing
            }
            return reinterpret_cast<LRESULT>(brush);
        }

        case WM_DESTROY:
            // 261128_0001: release the dark brush set with the window (a
            // brush must never outlive the window that reflected it).
            PaletteDarkBrushes().Reset();
            w->animation.Detach(); // 261227 4P
            ui::dialogchrome::SetDialogRelayoutHook(hwnd, nullptr);
            ui::dialogchrome::RemovePainter(w->header_hit);
            ui::dialogchrome::RemovePainter(w->clear);
            ui::dialogchrome::RemovePainter(w->cue);
            w->done = true;
            return 0;

        case WM_NCDESTROY: // 261227 4P
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            break;

        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

namespace language_palette {

std::wstring PickerState::RowLabel(const LanguageInfo& row) const {
    if (const UserLanguage* user = UserForRow(&row)) {
        std::wstring label = ToUtf16(user->native_name);
        if (!user->english_name.empty() && user->english_name != user->native_name) {
            label += L" (";
            label += ToUtf16(user->english_name);
            label += L")";
        }
        return label;
    }
    return ToUtf16(row.code) + L" - " + I18n::GetLanguageDisplayName(row.code);
}

} // namespace language_palette

bool PostDeferredLanguagePaletteOpen(HWND controller,
                                     const language_palette::PickerInit& init) {
    if (controller == nullptr) {
        DIAG_LOG("UI", "lang_palette_deferred_post result=no_controller");
        return false;
    }
    std::size_t slot = 0;
    if (!PickerSlotFor(init.surface, &slot)) {
        DIAG_LOG("UI", "lang_palette_deferred_post result=bad_surface surface=%d",
                 static_cast<int>(init.surface));
        return false;
    }
    if (s_open_pending[slot]) {
        // Single instance PER SURFACE: the already-latched request on THIS
        // surface wins (designer §4.2); another surface's slot is untouched.
        DIAG_LOG("UI", "lang_palette_deferred_post result=coalesced surface=%d",
                 static_cast<int>(init.surface));
        return false;
    }
    s_pending_init[slot] = init;
    s_open_pending[slot] = true;
    if (::PostMessageW(controller, kMsgOpenLanguagePalette, 0, 0) == FALSE) {
        // Nothing consumed the latch (the post is the only wake-up), so rolling
        // THIS SLOT back is safe here — unlike the language-sync queue, where a
        // second producer could already be racing a successful wake-up. Only
        // this surface's slot is cleared; a pending request on another surface
        // survives a failed post here (PR6-32).
        s_open_pending[slot] = false;
        s_pending_init[slot] = language_palette::PickerInit{};
        DIAG_LOG("UI", "lang_palette_deferred_post result=post_failed gle=%lu surface=%d",
                 ::GetLastError(), static_cast<int>(init.surface));
        return false;
    }
    return true;
}

std::optional<language_palette::PickerInit> TakeDeferredLanguagePaletteOpen(
    language_palette::PickerSurface surface) {
    std::size_t slot = 0;
    if (!PickerSlotFor(surface, &slot)) {
        DIAG_LOG("UI", "lang_palette_take result=bad_surface surface=%d",
                 static_cast<int>(surface));
        return std::nullopt;
    }
    if (!s_open_pending[slot]) {
        return std::nullopt;
    }
    s_open_pending[slot] = false;
    language_palette::PickerInit init = std::move(s_pending_init[slot]);
    s_pending_init[slot] = language_palette::PickerInit{};
    return init;
}

bool LanguagePickerShowing() {
    // V10F FUP-02: acquire load — readers on the hook threads (main.cpp's ESC /
    // dismissal exemptions) must see the flag set by the GUI thread's release
    // store before ShowLanguageSearchPalette entered its modal loop.
    return s_palette_open.load(std::memory_order_acquire);
}

uint64_t LanguagePickerSessionGeneration() noexcept {
    // 261209_0001 U2: acquire load, matching the release bumps below.
    return s_palette_generation.load(std::memory_order_acquire);
}

void NoteLanguagePickerSessionOpened() noexcept {
    // 261209_0001 U2: release bump, +1 per open commit.
    s_palette_generation.fetch_add(1, std::memory_order_release);
}

void NoteLanguagePickerSessionClosed() noexcept {
    // 261209_0001 U2: release bump, +1 per close (every exit path).
    s_palette_generation.fetch_add(1, std::memory_order_release);
}

bool LanguagePickerOwnsForegroundWindow() {
    // 261209_0001 U2 (hook-thread contract, architect U2) + S-02 (fix3):
    // read-only property lookups on the foreground window — GetForegroundWindow
    // / GetAncestor (GA_ROOT) / GetClassNameW / GetWindowThreadProcessId /
    // GetCurrentProcessId. No SendMessage, no GUI callback, no HWND-list walk,
    // no lock, no content, no waits — and no per-keystroke diagnostic (S-02
    // removed the unthrottled probe line; the once-per-session reset evidence
    // stays in the hook's picker_session_reset log). Failure to identify the
    // window is FALSE = ordinary translation path (documented fail-open; see
    // the header).
    HWND target = ::GetForegroundWindow();
    if (target != nullptr) {
        const HWND root = ::GetAncestor(target, GA_ROOT);
        if (root != nullptr) {
            target = root;
        }
    }
    wchar_t class_name[128] = {};
    int class_len = 0;
    DWORD window_pid = 0;
    if (target != nullptr) {
        class_len = ::GetClassNameW(target, class_name, 128);
        // 0 = lookup failure, >=128 = would-be truncation (defensive; the
        // buffer is 128 wide so GetClassNameW reports at most 127) — both are
        // "cannot identify" and fall through to the normal path.
        if (class_len > 0 && class_len < 128) {
            ::GetWindowThreadProcessId(target, &window_pid);
        } else {
            class_len = 0;
        }
    }
    bool owned = false;
    if (class_len > 0 && window_pid != 0) {
        owned = language_palette::IsLanguagePickerForegroundClass(
            std::wstring_view(class_name, static_cast<std::size_t>(class_len)),
            window_pid, ::GetCurrentProcessId());
    }
    return owned;
}

LanguagePickerResult ShowLanguageSearchPalette(HWND owner,
                                               const language_palette::PickerInit& init,
                                               const POINT* anchor) {
    LanguagePickerResult result;
    result.surface = init.surface;
    result.role = init.role;

    // Single instance: a picker already open swallows a second open (the
    // deferred latch normally prevents this; a direct call can still race a
    // modal loop pumped from the same thread). The flag is module-scope since
    // the PR6-42 fix round (LanguagePickerShowing reads it); V10F FUP-02 made
    // it atomic so the hook-thread readers join the acquire/release pairing.
    if (s_palette_open.load(std::memory_order_acquire)) {
        DIAG_LOG("UI", "lang_palette_open result=already_open");
        return result;
    }
    // V10F FUP-02: release store — publishes "the modal loop is running" to
    // the hook-thread readers before any picker state exists.
    s_palette_open.store(true, std::memory_order_release);
    // 261209_0001 U2: bump the session generation right after the open commit
    // so the next keydown anywhere (the picker's own first key, or the next
    // editor key after a mouse-only open/close) sees the transition and
    // retires the stale translation context. +1 here, +1 on close.
    NoteLanguagePickerSessionOpened();
    struct OpenGuard {
        std::atomic<bool>* flag;
        ~OpenGuard() {
            flag->store(false, std::memory_order_release);
            // 261209_0001 U2: the close half of the pair. Runs on EVERY exit
            // path (Esc, commit, click-outside deactivate, create failure,
            // modal-loop exception) so "mouse-only close" still retires the
            // hook's K/IME/anchor/double-Ctrl-C context on the next keydown.
            NoteLanguagePickerSessionClosed();
        }
    } open_guard{&s_palette_open};

    POINT pt = {};
    if (anchor != nullptr) {
        pt = *anchor;
    } else {
        ::GetCursorPos(&pt);
    }

    auto window = std::make_unique<PaletteWindow>(init);
    PaletteWindow& w = *window;
    w.dpi = ui::MonitorDpiAtPoint(pt);
    const ui::ThemeTokens& initial_theme = ui::GetActiveTheme(); // 261227 4P
    PaletteDarkBrushes().SetColors(PaletteGdiColor(initial_theme.surface_card),
                                   PaletteGdiColor(initial_theme.surface_elevated),
                                   PaletteGdiColor(initial_theme.text_primary),
                                   PaletteGdiColor(initial_theme.text_secondary));

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = PaletteWndProc;
    wc.hInstance = ::GetModuleHandleW(nullptr);
    wc.hCursor = ::LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    // 261227 4P: a null class brush prevents the light popup flash; the first
    // themed paint supplies the card and its blended 1px border.
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kPaletteClassName;
    // 261116_0003 PR5-04(c): the return IS checked. ERROR_CLASS_ALREADY_EXISTS
    // is tolerated — idempotent re-registration is the design, the class lives
    // for the process once the first popup registered it. Any other failure
    // must not reach CreateWindowExW with an unregistered class.
    if (::RegisterClassExW(&wc) == 0) {
        const DWORD register_error = ::GetLastError();
        if (register_error != ERROR_CLASS_ALREADY_EXISTS) {
            DIAG_LOG("UI", "lang_palette_open result=register_failed gle=%lu",
                     register_error);
            return result;
        }
        // 261116_0003 PR5-S2: the class name is taken — proceed ONLY when the
        // pre-existing class IS this module's. A foreign WndProc registered
        // under our name would route the popup's messages elsewhere; verify
        // and bail (still uncommitted) on mismatch or query failure.
        WNDCLASSEXW existing = {};
        existing.cbSize = sizeof(existing);
        // 261116_0003 PR5-09: the two failure modes log SEPARATELY because only
        // one of them owns a live GetLastError(). The query-failure branch does
        // (the call just failed); the WndProc-mismatch branch does NOT — its
        // GetClassInfoExW SUCCEEDED, so the gle there is stale (the earlier
        // ERROR_CLASS_ALREADY_EXISTS, 1410) and printing it read as "benign
        // re-registration" to triage. Both still log and bail BEFORE
        // CreateWindowExW: the fail-closed behavior is unchanged.
        if (::GetClassInfoExW(wc.hInstance, kPaletteClassName, &existing) == 0) {
            DIAG_LOG("UI", "lang_palette_open result=class_name_query_failed gle=%lu",
                     ::GetLastError());
            return result;
        }
        if (existing.lpfnWndProc != PaletteWndProc) {
            DIAG_LOG("UI", "lang_palette_open result=class_name_conflict reason=wndproc_mismatch");
            return result;
        }
    }

    const int width = ui::ScaleDipsToPixels(kWidthDips, w.dpi);
    // Created at the DIP-derived height, then resized to the MEASURED height
    // (kRowsVisible rows of the scaled shell font) before it is shown — the
    // measurement needs the controls, the controls need the window.
    const int initial_height = ui::ScaleDipsToPixels(kRowDips, w.dpi) * kRowsVisible +
                                  2 * ui::ScaleDipsToPixels(kPadDips, w.dpi) +
                                  ui::ScaleDipsToPixels(kHeaderPillDips, w.dpi) + // 261227 4P
                                  ui::ScaleDipsToPixels(kHeaderChipDips, w.dpi) +
                                  ui::ScaleDipsToPixels(kHeaderGapDips, w.dpi) +
                                  ui::ScaleDipsToPixels(kCueDips, w.dpi) +
                                  ui::ScaleDipsToPixels(kGapDips, w.dpi);

    // The window text is never drawn (a WS_POPUP has no caption); it exists for
    // accessibility tooling, so it carries the localized app name rather than a
    // hardcoded literal.
    w.hwnd = ::CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kPaletteClassName, // 261227 4P
        I18n::Get(StringId::AppName).c_str(), WS_POPUP | WS_CLIPCHILDREN, pt.x, pt.y, width,
        initial_height, owner, nullptr, ::GetModuleHandleW(nullptr), &w);
    if (w.hwnd == nullptr) {
        DIAG_LOG("UI", "lang_palette_open result=create_failed gle=%lu", ::GetLastError());
        return result;
    }
    ::SetLayeredWindowAttributes( // 261227 4P
        w.hwnd, 0,
        ui::chrome::ShouldUseSystemHighContrastColors() ||
                ui::motion::ReducedMotionEnabled()
            ? 255
            : 0,
        LWA_ALPHA);

    // 261116_0003 PR5-04(f): every exit path from here must destroy the HWND
    // before the PaletteWindow struct dies. The struct is heap-held by a
    // unique_ptr and published through GWLP_USERDATA, so an exception escaping
    // the setup or the modal loop (a std::bad_alloc from any handler would do)
    // would otherwise free a live window's state. The catch destroys the
    // window first, logs, and rethrows; the IsWindow/DestroyWindow after the
    // loop stays the normal path.
    try {
        if (!CreateChildren(w)) {
            DIAG_LOG("UI", "lang_palette_open result=children_failed gle=%lu", ::GetLastError());
            ::DestroyWindow(w.hwnd);
            return result;
        }
        // 261128_0001 (core-dialog chrome): AFTER CreateChildren — the
        // DarkMode_Explorer tree walk must see the EDIT/LISTBOX/STATIC
        // children (the settings hub's CreateTabStrip precedent).
        ApplyPaletteChrome(w.hwnd);
        ApplySpotlightChrome(w); // 261227 4P
        ApplyFont(w);
        Layout(w);
        UpdateHeader(w);
        SyncList(w);
        const int height = PaletteHeightPx(w);

        // Clamp into the work area of the monitor the anchor is on, so the popup
        // never opens under the taskbar or off-screen (the dpi.hpp contract).
        RECT work = {0, 0, 0, 0};
        if (HMONITOR monitor = ::MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST)) {
            MONITORINFO info = {};
            info.cbSize = sizeof(info);
            if (::GetMonitorInfoW(monitor, &info)) {
                work = info.rcWork;
            }
        }
        const POINT origin = ui::ClampWindowOrigin(
            pt.x, pt.y, width, height, ui::ScaleDipsToPixels(kPadDips, w.dpi), work);
        ::SetWindowPos(w.hwnd, HWND_TOPMOST, origin.x, origin.y, width, height,
                       SWP_SHOWWINDOW);
        BeginPaletteEntrance(w, origin, work); // 261227 4P
        ::SetForegroundWindow(w.hwnd);
        ::SetFocus(w.cue);

        DIAG_LOG("UI", "lang_palette_open surface=%d role=%d engine=%d pool=%zu users=%zu dpi=%u",
                 static_cast<int>(init.surface), static_cast<int>(init.role),
                 static_cast<int>(init.engine), w.state.pool().size(),
                 init.user_languages.size(), w.dpi);

        // ---- the modal loop ---------------------------------------------------
        // Pumps this thread's messages (the same scope DialogBoxIndirectParamW
        // gives the settings dialogs), exits when the picker closes itself. A
        // WM_QUIT is re-posted so the outer application loop still terminates.
        while (!w.done) {
            MSG msg = {};
            const BOOL got = ::GetMessageW(&msg, nullptr, 0, 0);
            if (got == 0) {
                ::PostQuitMessage(static_cast<int>(msg.wParam));
                break;
            }
            if (got == -1) {
                break;
            }
            if (HandleNavigationKey(w, msg)) {
                continue;
            }
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }

        if (::IsWindow(w.hwnd)) {
            ::DestroyWindow(w.hwnd);
        }
    } catch (...) {
        // PR5-04(f): unwind path — the window dies before the struct can.
        if (::IsWindow(w.hwnd)) {
            ::DestroyWindow(w.hwnd);
        }
        DIAG_LOG("UI", "lang_palette_open result=modal_loop_exception");
        throw;
    }
    if (w.committed) {
        result.committed = true;
        // The role/surface AT COMMIT TIME, not the request's: if the user
        // pressed Tab before committing, the pick belongs to the FLIPPED role
        // (dispatching the request's role would fire the wrong callback).
        result.surface = w.state.surface();
        result.role = w.state.role();
        result.code = w.committed_code;
        result.name_en = w.committed_name_en;
    }
    return result;
}

} // namespace emebalachat
