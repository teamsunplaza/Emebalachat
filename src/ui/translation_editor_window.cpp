// V10F L2-B (261122_0002 P2-G, v0.10.10 phased fixes): the translation
// editor window. SECTION A (the pure layout plan) lives header-inline in
// translation_editor_window.hpp so the unit suite drives it headlessly;
// this TU holds the only window-creating code (the modeless dialog, the
// RichEdit50W panes, and the two action buttons), which the suite links but
// never enters.

// 261227 4B: keep Windows min/max macros out of the shared kit templates and
// make its predefined cursor resource use the wide form in this TU.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "translation_editor_window.hpp"

#include "diag_logger.hpp"  // 270102 E4-A: canonical Emebala_common header
#include "../i18n.hpp"
#include "../win32_input.hpp"
#include "dpi.hpp"
#include "anim_scheduler.hpp"          // 261227 4B: demand-driven shimmer and copy pulse
#include "dialog_chrome_kit.hpp"       // 261227 4B: shared secondary-dialog chrome
#include "openai_settings_window.hpp" // TemplateBuilder (REQ-046 P4-3)
#include "theme.hpp"                  // 261128_0001 (remaining-dialog chrome): active theme tokens
#include "window_chrome.hpp"          // 261128_0001: shared fail-soft dark dialog chrome

#include <richedit.h> // 261227 P0-08: CHARFORMAT2W + EM_* pane theming

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace emebalachat {
namespace translation_editor_window {

namespace {

// Control ids (unique per dialog; the manager dialog occupies the 47xx band,
// so this window takes 48xx).
enum : WORD {
    kIdSourcePane = 4800,
    kIdTargetPane,
    kIdBackPane,
    kIdRetranslate,
    kIdApply,
    kIdHistoryPrevious,
    kIdHistoryNext,
    kIdCopy,
};

// Initial template size in DLU; WM_INITDIALOG resizes the window to the exact
// DIP plan immediately, so these only matter for the first paint frame.
inline constexpr short kTemplateWidthDlu = 400;
inline constexpr short kTemplateHeightDlu = 340;

// Custom message: an async on_done delivered the retranslated forward text;
// the payload waits in EditorState::pending_target (never posted as a
// pointer, so a window destroyed before the message drains cannot leak).
inline constexpr UINT kMsgResultReady = WM_APP + 0x120;

struct EditorState {
    translation_history::Entry entry;
    RetranslateFn retranslate;
    HWND hwnd = nullptr;
    HWND source_pane = nullptr;
    HWND target_pane = nullptr;
    HWND back_pane = nullptr;
    HWND history_previous = nullptr;
    HWND history_next = nullptr;
    HWND copy_button = nullptr;
    DWORD gui_thread_id = 0;
    HMODULE richedit_lib = nullptr; // msftedit.dll, process-lifetime on purpose
    bool richedit_ok = false;
    HFONT ui_font = nullptr; // 261227 P0-08: owned DPI-scaled Segoe UI (freed on teardown)
    UINT dpi = ui::kDpiBase; // 261227 P0-08: live window DPI (WM_DPICHANGED)
    std::mutex result_m;
    std::optional<std::wstring> pending_target;
    // 261227 P1-16: monotonic retranslate generations, guarded by result_m.
    // retranslate_gen advances on every OnRetranslate and every Open refresh;
    // pending_gen stamps the accepted result. A callback only lands while its
    // captured generation still equals retranslate_gen, so a late async result
    // from an older entry/request can never overwrite a newer one.
    uint64_t retranslate_gen = 0;
    uint64_t pending_gen = 0;
    // V10F-R2 (fix-list round 2, F-25): the apply single-flight flag. Set on
    // entry to OnApplyToOriginalWindow, cleared on every exit (the
    // ApplySingleFlight guard below); a re-request while the flag is held
    // early-returns. GUI thread only (the apply handler and its bounded pump
    // both run on it), held as an atomic to document the contract.
    std::atomic<bool> apply_in_progress{false};
    // 261227 4B: detached snapshot of the existing ten-entry history ring.
    std::vector<translation_history::Entry> history_entries;
    std::size_t history_index = 0;
    std::wstring status_text;
    ui::dialogchrome::StatusPillKind status_kind = ui::dialogchrome::StatusPillKind::Neutral;
    bool retranslating = false;
    bool copy_pulsing = false;
    ULONGLONG retranslate_started = 0;
    ULONGLONG copy_started = 0;
    int shimmer_animation = ui::AnimationScheduler::kInvalidId;
    int copy_animation = ui::AnimationScheduler::kInvalidId;
    ui::AnimationScheduler animations;
    // 261227 FR-W4-2 (RW4-1 F-03): the card fill/border, the shimmer bands and
    // the copy halo paint through these bounded caches, so a warm repaint
    // creates no GDI objects. Dropped with the window and on every re-style
    // (a theme or High Contrast flip changes the cached colours).
    ui::dialogchrome::ChromeBrushCache paint_brushes;
    ui::dialogchrome::ChromePenCache paint_pens;
};

EditorState& State() {
    static EditorState s;
    return s;
}

// ---- 261128_0001 (remaining-dialog chrome): shared fail-soft dark dialog
// chrome. 261227 4B layers the Wave-4 kit over the same window state so the
// editor keeps its established RichEdit/DPI behavior and gains shared control
// painters. ThemeTokens carry 0xRRGGBB; GDI wants 0xBBGGRR.
COLORREF EditorGdiColor(UINT32 rgb) {
    return static_cast<COLORREF>(((rgb & 0xFF0000) >> 16) |
                                 (rgb & 0x00FF00) |
                                 ((rgb & 0x0000FF) << 16));
}

ui::chrome::DarkDialogBrushes& EditorDarkBrushes() {
    static ui::chrome::DarkDialogBrushes brushes;
    return brushes;
}

void StopEditorAnimations(EditorState& st);
void SubclassEditorControls(EditorState& st);
void EditorRelayoutProc(HWND dlg, int cx, int cy, UINT dpi);

// Applied at the END of WM_INITDIALOG, after all runtime children exist.
void ApplyEditorChrome(HWND dlg) {
    // 261227 4B: High Contrast is the first branch. The kit painters also
    // delegate every message to DefSubclassProc while HC is active.
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        ui::chrome::ApplyDarkCaption(dlg, false);
        ui::chrome::ResetWin11WindowChromeColors(dlg);
        ui::chrome::RevertDarkExplorerThemeTree(dlg);
        ui::dialogchrome::SetDialogRelayoutHook(dlg, nullptr);
        StopEditorAnimations(State());
        for (HWND ctl : {State().history_previous, State().history_next,
                         State().copy_button,
                         dlg != nullptr ? ::GetDlgItem(dlg, kIdRetranslate) : nullptr,
                         dlg != nullptr ? ::GetDlgItem(dlg, kIdApply) : nullptr,
                         dlg != nullptr ? ::GetDlgItem(dlg, IDCANCEL) : nullptr}) {
            ui::dialogchrome::RemovePainter(ctl);
        }
        return;
    }
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    EditorDarkBrushes().SetColors(EditorGdiColor(t.surface_card),
                                  EditorGdiColor(t.surface_elevated),
                                  EditorGdiColor(t.text_primary),
                                  EditorGdiColor(t.text_secondary));
    ui::chrome::ApplyDialogDarkChrome(dlg, EditorGdiColor(t.surface_canvas),
                                      EditorGdiColor(t.border_outer));
    ui::chrome::ApplyDarkExplorerThemeTree(dlg);
    ui::dialogchrome::ApplyDialogChrome(dlg, t, t.chrome.dwm_corner_preference);
    ui::dialogchrome::SetDialogRelayoutHook(dlg, EditorRelayoutProc);
    SubclassEditorControls(State());
}

std::wstring GetPaneText(HWND pane) {
    if (pane == nullptr || !::IsWindow(pane)) return std::wstring();
    const int len = ::GetWindowTextLengthW(pane);
    std::wstring text(static_cast<size_t>(len) + 1, L'\0');
    const int copied = ::GetWindowTextW(pane, text.data(), len + 1);
    text.resize(copied > 0 ? static_cast<size_t>(copied) : 0);
    return text;
}

void SetPaneText(HWND pane, const std::wstring& text) {
    if (pane != nullptr && ::IsWindow(pane)) {
        ::SetWindowTextW(pane, text.c_str());
    }
}

void FillPanes(EditorState& st) {
    SetPaneText(st.source_pane, st.entry.original);
    SetPaneText(st.target_pane, st.entry.forward);
    SetPaneText(st.back_pane, st.entry.back);
}

// 261228 FINAL-P0-02: client rectangles arrive in physical pixels; planners use DIP.
int ClientPixelsToDips(int px, UINT dpi) {
    const UINT safe_dpi = dpi >= ui::kDpiBase ? dpi : ui::kDpiBase;
    return ::MulDiv(px, static_cast<int>(ui::kDpiBase), static_cast<int>(safe_dpi));
}

RECT ScalePlanRect(const RECT& dip, UINT dpi) {
    RECT px;
    px.left = ui::ScaleDipsToPixels(dip.left, dpi);
    px.top = ui::ScaleDipsToPixels(dip.top, dpi);
    px.right = ui::ScaleDipsToPixels(dip.right, dpi);
    px.bottom = ui::ScaleDipsToPixels(dip.bottom, dpi);
    return px;
}

HWND CreatePane(HWND dlg, HINSTANCE inst, const wchar_t* class_name, const RECT& px,
                WORD id, bool read_only) {
    DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_WANTRETURN |
                  WS_VSCROLL | ES_AUTOVSCROLL;
    if (read_only) style |= ES_READONLY;
    return ::CreateWindowExW(WS_EX_CLIENTEDGE, class_name, nullptr, style, px.left, px.top,
                             px.right - px.left, px.bottom - px.top, dlg,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
}

HWND CreateButton(HWND dlg, HINSTANCE inst, const RECT& px, WORD id,
                  const std::wstring& label, bool default_action = false) {
    const DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP |
                        (default_action ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON);
    return ::CreateWindowExW(0, L"BUTTON", label.c_str(),
                             style,
                             px.left, px.top, px.right - px.left, px.bottom - px.top, dlg,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
}

// 261227 P0-08: the owned UI font — DPI-scaled Segoe UI 9.5pt (the audit
// spec's pane size) replacing the stock system GUI font handle (8pt MS Shell
// Dlg at the system DPI) that GetStockObject used to return. Returns nullptr
// only when GDI fails.
HFONT CreateEditorFont(UINT dpi) {
    LOGFONTW lf = {};
    lf.lfHeight = -::MulDiv(19, static_cast<int>(dpi), 144); // 9.5pt = 9.5 * dpi / 72
    lf.lfWeight = FW_NORMAL;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    ::lstrcpynW(lf.lfFaceName, L"Segoe UI", LF_FACESIZE);
    return ::CreateFontIndirectW(&lf);
}

// 261227 4B: create the fresh font BEFORE the old one is deleted, then
// rebind every control (three panes + six buttons) to it.
void ApplyEditorFont(EditorState& st) {
    const HFONT fresh = CreateEditorFont(st.dpi);
    if (fresh == nullptr) {
        return;
    }
    const HFONT previous = st.ui_font;
    st.ui_font = fresh;
    HWND controls[9] = {
        st.source_pane,
        st.target_pane,
        st.back_pane,
        st.history_previous,
        st.history_next,
        st.copy_button,
        st.hwnd != nullptr ? ::GetDlgItem(st.hwnd, kIdRetranslate) : nullptr,
        st.hwnd != nullptr ? ::GetDlgItem(st.hwnd, kIdApply) : nullptr,
        st.hwnd != nullptr ? ::GetDlgItem(st.hwnd, IDCANCEL) : nullptr,
    };
    for (HWND ctl : controls) {
        if (ctl != nullptr && ::IsWindow(ctl)) {
            ::SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(st.ui_font), TRUE);
        }
    }
    if (previous != nullptr) {
        ::DeleteObject(previous);
    }
}

// 261227 4B: one place owns the shared kit's control roles. HC never reaches
// this function; every installed painter delegates to the native class in HC.
void SubclassEditorControls(EditorState& st) {
    namespace dc = ui::dialogchrome;
    dc::SubclassPushButton(st.history_previous, dc::PushKind::Normal);
    dc::SubclassPushButton(st.history_next, dc::PushKind::Normal);
    dc::SubclassPushButton(st.copy_button, dc::PushKind::Normal);
    if (st.hwnd != nullptr) {
        dc::SubclassPushButton(::GetDlgItem(st.hwnd, kIdRetranslate),
                               dc::PushKind::Normal);
        dc::SubclassPushButton(::GetDlgItem(st.hwnd, kIdApply),
                               dc::PushKind::Primary);
        dc::SubclassPushButton(::GetDlgItem(st.hwnd, IDCANCEL),
                               dc::PushKind::Normal);
    }
    dc::SubclassEditFrame(st.source_pane);
    dc::SubclassEditFrame(st.target_pane);
    dc::SubclassEditFrame(st.back_pane);
}

std::wstring EditorCopyLabel() {
    return I18n::Get(StringId::TooltipButtonCopy);
}

void StopEditorAnimations(EditorState& st) {
    if (st.shimmer_animation != ui::AnimationScheduler::kInvalidId) {
        st.animations.Unregister(st.shimmer_animation);
        st.shimmer_animation = ui::AnimationScheduler::kInvalidId;
    }
    if (st.copy_animation != ui::AnimationScheduler::kInvalidId) {
        st.animations.Unregister(st.copy_animation);
        st.copy_animation = ui::AnimationScheduler::kInvalidId;
    }
    st.retranslating = false;
    st.copy_pulsing = false;
    if (st.copy_button != nullptr && ::IsWindow(st.copy_button)) {
        ::SetWindowTextW(st.copy_button, EditorCopyLabel().c_str());
    }
}

void StartShimmer(EditorState& st) {
    if (st.shimmer_animation != ui::AnimationScheduler::kInvalidId) return;
    st.retranslating = true;
    st.retranslate_started = ::GetTickCount64();
    // 261227 5E (RW4-1 F-10): Reduced Motion keeps the busy bar static and
    // never arms the shimmer timer (the paint below draws a centered band).
    if (ui::motion::ReducedMotionEnabled()) {
        if (st.hwnd != nullptr && ::IsWindow(st.hwnd)) {
            ::InvalidateRect(st.hwnd, nullptr, FALSE);
        }
        return;
    }
    st.animations.Attach(st.hwnd);
    st.shimmer_animation = st.animations.Register([](float) {
        EditorState& s = State();
        if (s.hwnd == nullptr || !::IsWindow(s.hwnd) || !s.retranslating) return;
        // 261227 5E (RW4-1 F-10): a Reduced Motion flip mid-flight retires the
        // moving band; the static centered bar stays until the result lands.
        if (ui::motion::ReducedMotionEnabled()) {
            if (s.shimmer_animation != ui::AnimationScheduler::kInvalidId) {
                s.animations.Unregister(s.shimmer_animation);
                s.shimmer_animation = ui::AnimationScheduler::kInvalidId;
            }
            ::InvalidateRect(s.hwnd, nullptr, FALSE);
            return;
        }
        RECT rc{};
        ::GetClientRect(s.hwnd, &rc);
        const auto plan = PlanEditorCards(ClientPixelsToDips(rc.right, s.dpi),
                                          ClientPixelsToDips(rc.bottom, s.dpi));
        const RECT band_dip{plan.target_card.left, plan.target_card.top,
                            plan.target_card.right, plan.target_card.top + 4};
        const RECT band = ScalePlanRect(band_dip, s.dpi);
        ::RedrawWindow(s.hwnd, &band, nullptr, RDW_INVALIDATE);
    });
}

void StopShimmer(EditorState& st) {
    st.retranslating = false;
    if (st.shimmer_animation != ui::AnimationScheduler::kInvalidId) {
        st.animations.Unregister(st.shimmer_animation);
        st.shimmer_animation = ui::AnimationScheduler::kInvalidId;
    }
    if (st.hwnd != nullptr && ::IsWindow(st.hwnd)) {
        ::InvalidateRect(st.hwnd, nullptr, FALSE);
    }
}

void StartCopyPulse(EditorState& st) {
    // 261227 4B: reduced motion keeps the textual success toast and skips the
    // timed checkmark, so no one-shot restoration timer is needed.
    if (ui::motion::ReducedMotionEnabled()) return;
    if (st.copy_button != nullptr && ::IsWindow(st.copy_button)) {
        ::SetWindowTextW(st.copy_button, L"\u2713");
    }
    if (st.copy_animation != ui::AnimationScheduler::kInvalidId) {
        st.animations.Unregister(st.copy_animation);
    }
    st.copy_pulsing = true;
    st.copy_started = ::GetTickCount64();
    st.animations.Attach(st.hwnd);
    st.copy_animation = st.animations.Register([](float) {
        EditorState& s = State();
        if (s.hwnd == nullptr || !::IsWindow(s.hwnd) || !s.copy_pulsing) return;
        if (ui::motion::ReducedMotionEnabled()) {
            s.copy_pulsing = false;
            if (s.copy_animation != ui::AnimationScheduler::kInvalidId) {
                s.animations.Unregister(s.copy_animation);
                s.copy_animation = ui::AnimationScheduler::kInvalidId;
            }
            if (s.copy_button != nullptr && ::IsWindow(s.copy_button)) {
                ::SetWindowTextW(s.copy_button, EditorCopyLabel().c_str());
            }
            ::InvalidateRect(s.hwnd, nullptr, FALSE);
            return;
        }
        const ULONGLONG elapsed = ::GetTickCount64() - s.copy_started;
        if (elapsed >= 1200) {
            s.copy_pulsing = false;
            if (s.copy_animation != ui::AnimationScheduler::kInvalidId) {
                s.animations.Unregister(s.copy_animation);
                s.copy_animation = ui::AnimationScheduler::kInvalidId;
            }
            if (s.copy_button != nullptr && ::IsWindow(s.copy_button)) {
                ::SetWindowTextW(s.copy_button, EditorCopyLabel().c_str());
            }
            ::InvalidateRect(s.hwnd, nullptr, FALSE);
            return;
        }
        RECT rc{};
        ::GetClientRect(s.hwnd, &rc);
        const auto plan = PlanEditorCards(ClientPixelsToDips(rc.right, s.dpi),
                                          ClientPixelsToDips(rc.bottom, s.dpi));
        const RECT halo_dip{plan.copy_button.left - 8, plan.copy_button.top - 8,
                            plan.copy_button.right + 8, plan.copy_button.bottom + 8};
        const RECT halo = ScalePlanRect(halo_dip, s.dpi);
        ::RedrawWindow(s.hwnd, &halo, nullptr, RDW_INVALIDATE);
    });
}

void ShowStatus(EditorState& st, std::wstring text,
                ui::dialogchrome::StatusPillKind kind) {
    st.status_text = std::move(text);
    st.status_kind = kind;
    if (st.hwnd != nullptr && ::IsWindow(st.hwnd)) {
        ::InvalidateRect(st.hwnd, nullptr, FALSE);
    }
}

void UpdateHistoryControls(EditorState& st) {
    const bool live = st.hwnd != nullptr && ::IsWindow(st.hwnd);
    if (live && st.history_previous != nullptr) {
        ::EnableWindow(st.history_previous, st.history_index > 0);
    }
    if (live && st.history_next != nullptr) {
        ::EnableWindow(st.history_next,
                       st.history_index + 1 < st.history_entries.size());
    }
    if (live) ::InvalidateRect(st.hwnd, nullptr, FALSE);
}

void ClampEditorOrigin(HWND dlg) {
    RECT rc{};
    if (dlg == nullptr || !::GetWindowRect(dlg, &rc)) return;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    const HMONITOR monitor = ::MonitorFromWindow(dlg, MONITOR_DEFAULTTONEAREST);
    if (monitor == nullptr || !::GetMonitorInfoW(monitor, &mi)) return;
    const POINT p = ui::dialogchrome::ClampOriginToWorkArea(
        rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, 0, mi.rcWork);
    if (p.x != rc.left || p.y != rc.top) {
        ::SetWindowPos(dlg, nullptr, p.x, p.y, 0, 0,
                       SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
    }
}

// 261227 FR-W4-2 (RW4-1 F-03): both rounded primitives take the state's cached
// brush/pen sets instead of creating a GDI object per card per paint. A cache
// miss falls back to the stock NULL objects, so a refused allocation still
// paints the geometry.
void FillRoundRect(HDC dc, EditorState& st, const RECT& rc, int radius,
                   COLORREF fill, COLORREF border) {
    HBRUSH brush = st.paint_brushes.Get(fill);
    HPEN pen = st.paint_pens.Get(border, 1);
    HGDIOBJ old_brush = ::SelectObject(dc, brush != nullptr ? brush : GetStockObject(NULL_BRUSH));
    HGDIOBJ old_pen = ::SelectObject(dc, pen != nullptr ? pen : GetStockObject(NULL_PEN));
    ::RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, radius * 2, radius * 2);
    ::SelectObject(dc, old_pen);
    ::SelectObject(dc, old_brush);
}

void FrameRoundRect(HDC dc, EditorState& st, const RECT& rc, int radius,
                    COLORREF color, int width) {
    HPEN pen = st.paint_pens.Get(color, width);
    if (pen == nullptr) return;
    HGDIOBJ old_pen = ::SelectObject(dc, pen);
    HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(NULL_BRUSH));
    ::RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, radius * 2, radius * 2);
    ::SelectObject(dc, old_brush);
    ::SelectObject(dc, old_pen);
}

// 261227 FR-W4-2 (RW4-1 F-03): the caches key on the colour that reached GDI,
// so every path that can change the colour set (theme / system-colour /
// High Contrast re-style, window teardown) drops them and the next paint
// rebuilds lazily.
void ResetEditorPaintCaches(EditorState& st) {
    st.paint_brushes.Reset();
    st.paint_pens.Reset();
}

void DrawEditorLabel(HDC dc, HWND dlg, const std::wstring& text, const RECT& rc,
                     COLORREF ink) {
    HFONT font = reinterpret_cast<HFONT>(::SendMessageW(dlg, WM_GETFONT, 0, 0));
    HGDIOBJ old_font = font != nullptr ? ::SelectObject(dc, font) : nullptr;
    const int old_mode = ::SetBkMode(dc, TRANSPARENT);
    const COLORREF old_ink = ::SetTextColor(dc, ink);
    RECT box = rc;
    ::DrawTextW(dc, text.c_str(), -1, &box,
                DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX);
    ::SetTextColor(dc, old_ink);
    ::SetBkMode(dc, old_mode);
    if (old_font != nullptr) ::SelectObject(dc, old_font);
}

void PaintEditorSurface(HWND dlg, EditorState& st) {
    PAINTSTRUCT ps{};
    HDC dc = ::BeginPaint(dlg, &ps);
    if (dc == nullptr) return;
    RECT client{};
    ::GetClientRect(dlg, &client);
    const auto plan = PlanEditorCards(ClientPixelsToDips(client.right, st.dpi),
                                      ClientPixelsToDips(client.bottom, st.dpi));
    const RECT source_card = ScalePlanRect(plan.source_card, st.dpi);
    const RECT target_card = ScalePlanRect(plan.target_card, st.dpi);
    const RECT back_card = ScalePlanRect(plan.back_card, st.dpi);
    const RECT direction_pill = ScalePlanRect(plan.direction_pill, st.dpi);
    const RECT history_counter = ScalePlanRect(plan.history_counter, st.dpi);
    const RECT copy_button = ScalePlanRect(plan.copy_button, st.dpi);
    const RECT status_bar = ScalePlanRect(plan.status_bar, st.dpi);
    const bool hc = ui::chrome::ShouldUseSystemHighContrastColors();
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    const int radius = hc ? 0 : ui::ScaleDipsToPixels(
        static_cast<int>(t.chrome.hub_card_radius + 0.5f), st.dpi);
    const COLORREF card = hc ? ::GetSysColor(COLOR_BTNFACE) : ui::GdiOf(t.surface_card);
    const COLORREF border = hc ? ::GetSysColor(COLOR_BTNTEXT)
                               : ui::GdiOf(ui::BlendOver(t.border_subtle,
                                       t.border_subtle_alpha, t.surface_canvas));
    for (const RECT& rc : {source_card, target_card, back_card}) {
        FillRoundRect(dc, st, rc, radius, card, border);
    }

    const std::wstring direction = st.entry.src_code + L" \u2192 " + st.entry.tgt_code;
    ui::dialogchrome::DrawStatusPill(dc, direction_pill,
        ui::dialogchrome::StatusPillKind::Ready, direction.c_str(), t, st.dpi);
    const std::wstring counter = std::to_wstring(st.history_index + 1) + L"/" +
                                 std::to_wstring(st.history_entries.size());
    RECT counter_rc = history_counter;
    ::InflateRect(&counter_rc, -4, 0);
    DrawEditorLabel(dc, dlg, counter, counter_rc,
        hc ? ::GetSysColor(COLOR_BTNTEXT) : ui::GdiOf(t.text_secondary));

    const int pad = ui::ScaleDipsToPixels(kEditorCardInsetDip, st.dpi);
    RECT source_label{source_card.left + pad, source_card.top,
                      copy_button.left, source_card.top +
                          ui::ScaleDipsToPixels(kEditorCardHeaderDip, st.dpi)};
    RECT target_label{target_card.left + pad, target_card.top,
                      copy_button.left - pad, target_card.top +
                          ui::ScaleDipsToPixels(kEditorCardHeaderDip, st.dpi)};
    RECT back_label{back_card.left + pad, back_card.top,
                    back_card.right - pad, back_card.top +
                        ui::ScaleDipsToPixels(kEditorCardHeaderDip, st.dpi)};
    const COLORREF label_ink = hc ? ::GetSysColor(COLOR_BTNTEXT)
                                  : ui::GdiOf(t.text_secondary);
    DrawEditorLabel(dc, dlg, I18n::Get(StringId::BackTransSectionOriginal), source_label, label_ink);
    DrawEditorLabel(dc, dlg, I18n::Get(StringId::DragActionTranslate), target_label, label_ink);
    DrawEditorLabel(dc, dlg, I18n::Get(StringId::BackTransSectionBack), back_label, label_ink);

    if (!hc && st.retranslating) {
        // 261227 FR-W4-2 (RW4-1 F-03): quantize the shimmer ink into a fixed
        // level set served by the state's brush cache, so a 15 ms tick allocates
        // nothing (the pre-fix loop created and deleted one solid brush per
        // 4-px sliver, ~180 pairs per repaint).
        constexpr int kShimmerLevels = 8;
        const int bar_h = ui::ScaleDipsToPixels(3, st.dpi);
        const int width = target_card.right - target_card.left;
        // 261227 5E (RW4-1 F-10): Reduced Motion draws the same band frozen at
        // the card center; the phase never reads the wall clock there.
        const double head = ui::motion::ReducedMotionEnabled()
            ? static_cast<double>(width) * 0.5
            : std::fmod(static_cast<double>(::GetTickCount64() - st.retranslate_started) / 1400.0,
                        1.0) * (width + 160.0) - 80.0;
        HBRUSH levels[kShimmerLevels] = {};
        for (int level = 0; level < kShimmerLevels; ++level) {
            levels[level] = st.paint_brushes.Get(ui::GdiOf(ui::BlendOver(
                t.accent_primary, static_cast<float>(level) / kShimmerLevels * 0.9f,
                t.surface_card)));
        }
        for (int x = 0; x < width; x += 4) {
            const double alpha = (std::max)(0.0, 1.0 - std::abs(x - head) / 80.0) * 0.9;
            if (alpha <= 0.0) continue;
            const int level = (std::min)(kShimmerLevels - 1,
                static_cast<int>(alpha / 0.9 * kShimmerLevels));
            if (levels[level] == nullptr) continue;
            RECT sliver{target_card.left + x, target_card.top,
                        target_card.left + (std::min)(x + 4, width),
                        target_card.top + bar_h};
            ::FillRect(dc, &sliver, levels[level]);
        }
    }

    if (!hc && st.copy_pulsing) {
        // 261227 FR-W4-2 (RW4-1 F-03): the halo ink is quantized too, so the
        // whole 1.2 s pulse is served by a handful of cached pens.
        constexpr int kPulseLevels = 8;
        const float progress = static_cast<float>(::GetTickCount64() - st.copy_started) / 1200.0f;
        const float alpha = std::sin(std::min(progress, 1.0f) * 3.14159265f);
        const int level = (std::min)(kPulseLevels - 1,
                                     static_cast<int>(alpha * kPulseLevels));
        const int grow = ui::ScaleDipsToPixels(2 + static_cast<int>(4 * progress), st.dpi);
        RECT halo = copy_button;
        ::InflateRect(&halo, grow, grow);
        const COLORREF ink = ui::GdiOf(ui::BlendOver(
            t.state_ready, static_cast<float>(level) / kPulseLevels, t.surface_card));
        FrameRoundRect(dc, st, halo, radius, ink, ui::ScaleDipsToPixels(2, st.dpi));
    }

    const std::wstring status = st.status_text.empty()
        ? I18n::Get(StringId::BadgeActive) : st.status_text;
    ui::dialogchrome::DrawStatusPill(dc, status_bar, st.status_kind,
                                     status.c_str(), t, st.dpi);
    ::EndPaint(dlg, &ps);
}

// 261227 P0-08: RichEdit50W ignores WM_CTLCOLOREDIT and the DarkMode_Explorer
// paper, so the pre-fix panes painted #FFFFFF on the dark surface. Paint the
// pane paper + ink from the active theme explicitly: editable source/target
// get surface_elevated, the read-only back-translation pane gets surface_card,
// and every pane carries text_primary in 9.5pt Segoe UI.
// High Contrast first-branch delegation (§1.2): the user's palette owns the
// panes. 261227 FR-4 F-02: the branch also HANDS THE PANES BACK — a live HC
// toggle must undo the paper/ink an earlier themed apply baked into RichEdit
// STATE (EM_SETBKGNDCOLOR / EM_SETCHARFORMAT), or the stale dark bake would
// survive under the user's palette. EM_SETBKGNDCOLOR wParam=TRUE (system
// color) and CFE_AUTOCOLOR return both to the system; at init under HC
// nothing is baked and both are the control defaults already.
void ApplyPaneTheme(EditorState& st) {
    if (!st.richedit_ok) {
        return; // plain EDIT fallback: WM_CTLCOLOREDIT + WM_SETFONT own it
    }
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        for (HWND pane : {st.source_pane, st.target_pane, st.back_pane}) {
            if (pane == nullptr || !::IsWindow(pane)) {
                continue;
            }
            ::SendMessageW(pane, EM_SETBKGNDCOLOR, TRUE, 0);
            CHARFORMAT2W cf = {};
            cf.cbSize = sizeof(CHARFORMAT2W);
            cf.dwMask = CFM_COLOR;
            cf.dwEffects = CFE_AUTOCOLOR;
            ::SendMessageW(pane, EM_SETCHARFORMAT, SCF_ALL | SCF_DEFAULT,
                           reinterpret_cast<LPARAM>(&cf));
            ::SendMessageW(pane, EM_SETCHARFORMAT, SCF_DEFAULT,
                           reinterpret_cast<LPARAM>(&cf));
        }
        return;
    }
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    for (HWND pane : {st.source_pane, st.target_pane, st.back_pane}) {
        if (pane == nullptr || !::IsWindow(pane)) {
            continue;
        }
        const bool read_only = pane == st.back_pane;
        const COLORREF bg = EditorGdiColor(read_only ? t.surface_card : t.surface_elevated);
        ::SendMessageW(pane, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(bg));
        CHARFORMAT2W cf = {};
        cf.cbSize = sizeof(CHARFORMAT2W);
        cf.dwMask = CFM_FACE | CFM_SIZE | CFM_COLOR | CFM_CHARSET | CFM_BOLD | CFM_ITALIC;
        cf.dwEffects = 0;
        cf.yHeight = 190; // 9.5pt in twips
        cf.crTextColor = EditorGdiColor(t.text_primary);
        cf.bCharSet = DEFAULT_CHARSET;
        ::lstrcpynW(cf.szFaceName, L"Segoe UI", LF_FACESIZE);
        // 261227 P0-08: SCF_ALL | SCF_DEFAULT (SCF_DEFAULT is 0x0000 in
        // richedit.h, so the mask is SCF_ALL) formats the existing text; the
        // explicit SCF_DEFAULT pass seeds the default character format that
        // newly typed or later refilled text inherits.
        ::SendMessageW(pane, EM_SETCHARFORMAT, SCF_ALL | SCF_DEFAULT,
                       reinterpret_cast<LPARAM>(&cf));
        ::SendMessageW(pane, EM_SETCHARFORMAT, SCF_DEFAULT, reinterpret_cast<LPARAM>(&cf));
    }
}

// 261227 FR-4 F-02: the editor's live re-style (WM_THEMECHANGED,
// WM_SYSCOLORCHANGE and an SPI_SETHIGHCONTRAST WM_SETTINGCHANGE). The pane
// paper/ink are RichEdit control STATE and the chrome is DWM/uxtheme window
// state, so the WM_INITDIALOG bake goes stale when the active theme or the
// system palette changes while the modeless editor is open. Mirrors the hub's
// RestyleHub + g_restyling_hub (settings_hub_window.cpp:1678-1690,
// 3811-3852): SetWindowTheme inside ApplyDarkExplorerThemeTree delivers
// WM_THEMECHANGED back SYNCHRONOUSLY, so an unguarded re-style would re-enter
// from its own call and recurse until the stack overflows. The nested
// notification carries no new information (the outer call is already applying
// the newest state), so it is dropped. RAII so an early return can never
// strand the flag set.
bool g_restyling_editor = false;

struct EditorRestyleGuard {
    bool& flag;
    bool previous;
    explicit EditorRestyleGuard(bool& f) : flag(f), previous(f) { flag = true; }
    ~EditorRestyleGuard() { flag = previous; }
    EditorRestyleGuard(const EditorRestyleGuard&) = delete;
    EditorRestyleGuard& operator=(const EditorRestyleGuard&) = delete;
};

void RestyleEditor(HWND dlg, EditorState& st) {
    if (g_restyling_editor) {
        return; // a WM_THEMECHANGED raised by our own re-style; outer owns it
    }
    const EditorRestyleGuard guard(g_restyling_editor);
    // The owned font is DPI-sized: only a real DPI move owes a rebuild (a
    // colour broadcast never changes the DPI).
    const UINT live_dpi = ui::WindowDpi(dlg);
    if (live_dpi != st.dpi) {
        st.dpi = live_dpi;
        ApplyEditorFont(st);
    }
    // Under HC both helpers take their system-palette branch (pane hand-back /
    // dark-chrome revert); otherwise they re-bake the active theme tokens.
    ApplyPaneTheme(st);
    ApplyEditorChrome(dlg);
    // 261227 FR-W4-2 (RW4-1 F-03): a flipped palette must not be repainted
    // through the previous theme's cached objects.
    ResetEditorPaintCaches(st);
    ::RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

// 261227 P0-08: AdjustWindowRectExForDpi (Win10 1607+) resolved at runtime —
// the SDK header hides the declaration behind WINVER >= 0x0605, and this
// build does not define WINVER. Fail-soft: an absent export or a rejected
// rect falls back to AdjustWindowRectEx (system DPI, the pre-fix frame math).
void AdjustWindowRectExDpi(RECT* rc, DWORD style, BOOL menu, DWORD exstyle, UINT dpi) {
    typedef BOOL(WINAPI* AdjustWindowRectExForDpiFn)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static const AdjustWindowRectExForDpiFn fn = []() -> AdjustWindowRectExForDpiFn {
        HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
        if (user32 == nullptr) {
            return nullptr;
        }
        return reinterpret_cast<AdjustWindowRectExForDpiFn>(
            ::GetProcAddress(user32, "AdjustWindowRectExForDpi"));
    }();
    if (rc != nullptr && fn != nullptr && fn(rc, style, menu, exstyle, dpi) != FALSE) {
        return;
    }
    if (rc != nullptr) {
        ::AdjustWindowRectEx(rc, style, menu, exstyle);
    }
}

// 261227 P0-08 + 261227 4B: every child rect comes from the same DIP card
// planner at the live client size, so resizing and DPI changes share one path.
void MoveEditorControls(EditorState& st, int client_w, int client_h, UINT dpi) {
    const int client_w_dip = ClientPixelsToDips(client_w, dpi);
    const int client_h_dip = ClientPixelsToDips(client_h, dpi);
    const EditorCardLayoutPlan plan = PlanEditorCards(client_w_dip, client_h_dip);
    struct Placement {
        HWND ctl;
        RECT dip;
    };
    const Placement placements[9] = {
        {st.source_pane, plan.source_pane},
        {st.target_pane, plan.target_pane},
        {st.back_pane, plan.back_pane},
        {st.history_previous, plan.history_previous},
        {st.history_next, plan.history_next},
        {st.copy_button, plan.copy_button},
        {st.hwnd != nullptr ? ::GetDlgItem(st.hwnd, kIdRetranslate) : nullptr,
         plan.retranslate_button},
        {st.hwnd != nullptr ? ::GetDlgItem(st.hwnd, kIdApply) : nullptr,
         plan.apply_button},
        {st.hwnd != nullptr ? ::GetDlgItem(st.hwnd, IDCANCEL) : nullptr,
         plan.close_button},
    };
    for (const Placement& p : placements) {
        if (p.ctl == nullptr || !::IsWindow(p.ctl)) {
            continue;
        }
        const RECT px = ScalePlanRect(p.dip, dpi);
        ::MoveWindow(p.ctl, px.left, px.top, px.right - px.left, px.bottom - px.top, TRUE);
    }
    UpdateHistoryControls(st);
}

void EditorRelayoutProc(HWND dlg, int cx, int cy, UINT dpi) {
    EditorState& st = State();
    if (dlg == nullptr || st.hwnd != dlg) return;
    st.dpi = dpi;
    ApplyEditorFont(st);
    ApplyPaneTheme(st);
    MoveEditorControls(st, cx, cy, dpi);
    ClampEditorOrigin(dlg);
}

void LoadHistoryEntry(EditorState& st, std::size_t index) {
    if (index >= st.history_entries.size()) return;
    {
        std::lock_guard<std::mutex> lk(st.result_m);
        ++st.retranslate_gen;
        st.pending_target.reset();
        st.pending_gen = 0;
    }
    StopShimmer(st);
    st.history_index = index;
    st.entry = st.history_entries[index];
    FillPanes(st);
    ApplyPaneTheme(st);
    UpdateHistoryControls(st);
    // 261227 5E (RW4-1 F-13): closest landed id; 5B owns a dedicated toast id.
    ShowStatus(st, I18n::Get(StringId::BadgeActive),
               ui::dialogchrome::StatusPillKind::Neutral);
}

void StepHistory(EditorState& st, int delta) {
    if (st.history_entries.empty()) return;
    const long long next = static_cast<long long>(st.history_index) + delta;
    if (next < 0 || next >= static_cast<long long>(st.history_entries.size())) return;
    LoadHistoryEntry(st, static_cast<std::size_t>(next));
}

void CopyTranslation(EditorState& st) {
    const std::wstring text = GetPaneText(st.target_pane);
    if (text.empty()) {
        ShowStatus(st, I18n::Get(StringId::TooltipNoSelection),
                   ui::dialogchrome::StatusPillKind::Warning);
        return;
    }
    if (SetClipboardTextAsUserCopy(text)) {
        StartCopyPulse(st);
        ShowStatus(st, I18n::Get(StringId::TooltipCopied),
                   ui::dialogchrome::StatusPillKind::Ready);
    } else {
        ShowStatus(st, I18n::Get(StringId::TooltipCopyFailed),
                   ui::dialogchrome::StatusPillKind::Danger);
    }
}

void CopyFallbackAndStatus(EditorState& st, const std::wstring& text) {
    if (!text.empty() && SetClipboardTextAsUserCopy(text)) {
        StartCopyPulse(st);
        ShowStatus(st, I18n::Get(StringId::TooltipCopied),
                   ui::dialogchrome::StatusPillKind::Warning);
    } else {
        ShowStatus(st, I18n::Get(StringId::TooltipCopyFailed),
                   ui::dialogchrome::StatusPillKind::Danger);
    }
}

// [EditRetranslate]: read the edited source, clear the now-stale
// back-translation pane, and hand the retranslation to the caller's fn. The
// fn may deliver on_done from a worker thread; the delivery marshals through
// kMsgResultReady and fills the target pane on the GUI thread.
void OnRetranslate(EditorState& st) {
    const std::wstring source = GetPaneText(st.source_pane);
    ::SetWindowTextW(st.back_pane, L""); // stale: it describes the pre-edit source
    if (!st.retranslate) {
        ShowStatus(st, I18n::Get(StringId::TooltipTranslateFailed),
                   ui::dialogchrome::StatusPillKind::Warning);
        return;
    }
    StartShimmer(st);
    ShowStatus(st, I18n::Get(StringId::BadgeTranslating),
               ui::dialogchrome::StatusPillKind::Warning);
    // 261227 P1-16: monotonic request generation. Every retranslate and every
    // Open refresh advances the counter; a callback only lands while its
    // captured generation is still current, and a new request discards any
    // undelivered pending result from the previous one.
    uint64_t gen = 0;
    {
        std::lock_guard<std::mutex> lk(st.result_m);
        gen = ++st.retranslate_gen;
        st.pending_target.reset();
        st.pending_gen = 0;
    }
    HWND self = st.hwnd;
    std::function<void(const std::wstring&)> on_done =
        [self, gen](const std::wstring& result) {
            EditorState& s = State();
            {
                std::lock_guard<std::mutex> lk(s.result_m);
                if (gen != s.retranslate_gen) {
                    return; // 261227 P1-16: stale callback from an older request/entry
                }
                s.pending_target = result;
                s.pending_gen = gen;
            }
            if (self != nullptr && ::IsWindow(self)) {
                ::PostMessageW(self, kMsgResultReady, 0, 0);
            }
        };
    st.retranslate(source, st.entry.tgt_code, std::move(on_done));
}

// V10F-R2 (fix-list round 2, F-25): the apply single-flight guard. Acquiring
// the flag (in OnApplyToOriginalWindow) grays [ApplyToOriginalWindow] and
// [EditRetranslate] for the whole handler and re-enables them on EVERY exit
// arm, so a double-clicked Apply can never run a second PasteAndRestore and
// the bounded activation pump can never re-enter this dialog through its own
// command messages while the wait is in flight.
struct ApplySingleFlight {
    EditorState& st;
    ~ApplySingleFlight() {
        st.apply_in_progress.store(false, std::memory_order_release);
        if (st.hwnd != nullptr && ::IsWindow(st.hwnd)) {
            ::EnableWindow(::GetDlgItem(st.hwnd, kIdApply), TRUE);
            ::EnableWindow(::GetDlgItem(st.hwnd, kIdRetranslate), TRUE);
        }
    }
};

// [ApplyToOriginalWindow]: paste the edited target text into the window the
// translation originally came from. The paste uses the win32_input
// PasteAndRestore primitive EXACTLY (clipboard backup -> SetClipboardText +
// Ctrl+V -> restore), after activating the original window and proving the
// activation landed — PasteAndRestore's own H1 foreground guard stays the
// fail-closed backstop (any focus drift aborts with no clipboard write).
void OnApplyToOriginalWindow(EditorState& st) {
    // V10F-R2 (F-25): single-flight. The pre-fix handler had no reentrancy
    // guard and its activation pump dispatches queued messages, so a
    // double-clicked [Apply] queued a second BN_CLICKED that the pump
    // dispatched reentrantly — two PasteAndRestore calls, the translated text
    // pasted twice into the target.
    if (st.apply_in_progress.exchange(true, std::memory_order_acquire)) {
        DIAG_F("UI/TranslationEditor/008: apply re-requested while one is in "
               "flight; ignored (single-flight)\n");
        return;
    }
    ApplySingleFlight single_flight{st};
    if (st.hwnd != nullptr && ::IsWindow(st.hwnd)) {
        ::EnableWindow(::GetDlgItem(st.hwnd, kIdApply), FALSE);
        ::EnableWindow(::GetDlgItem(st.hwnd, kIdRetranslate), FALSE);
    }

    const std::wstring text = GetPaneText(st.target_pane);
    if (text.empty()) {
        ShowStatus(st, I18n::Get(StringId::TooltipNoSelection),
                   ui::dialogchrome::StatusPillKind::Warning);
        return;
    }
    HWND target = st.entry.target_hwnd;
    if (target == nullptr || !::IsWindow(target)) {
        DIAG_F("UI/TranslationEditor/003: apply requested with no live target hwnd\n");
        CopyFallbackAndStatus(st, text);
        return;
    }
    // V10F-R1 F-09 + V10F-R2 (fix-list round 2, F-27): HWND recycling guard.
    // The handle was captured at Push time; the OS recycles HWND values, so a
    // live-looking handle may now name a DIFFERENT process's window. The PID
    // recorded at Push time must still own the handle, otherwise the paste
    // would inject into a stranger's window. F-27 hardens the F-09 gate twice:
    //   * REFUSE when the recorded PID is 0 for a non-null target_hwnd — the
    //     ring records the owner centrally at Push for every entry this build
    //     writes (it is in-memory only), so 0 means the handle was already
    //     dead/recycled at capture time; the F-09 skip-on-0 left exactly those
    //     recycled handles guarded by the liveness probe alone;
    //   * RE-VERIFY the owner after the activation wait, immediately before
    //     the injection — the bounded pump below runs this thread's queue for
    //     up to 300 ms, and the target can close or be recycled inside that
    //     window.
    if (st.entry.target_pid == 0) {
        DIAG_F("UI/TranslationEditor/010: target pid unrecordable (dead/recycled "
               "hwnd at capture); paste aborted\n");
        CopyFallbackAndStatus(st, text);
        return;
    }
    {
        DWORD live_pid = 0;
        ::GetWindowThreadProcessId(target, &live_pid);
        if (live_pid != st.entry.target_pid) {
            DIAG_F("UI/TranslationEditor/007: target hwnd recycled (pid %lu != %lu); paste aborted\n",
                   static_cast<unsigned long>(live_pid),
                   static_cast<unsigned long>(st.entry.target_pid));
            CopyFallbackAndStatus(st, text);
            return;
        }
    }
    ::SetForegroundWindow(target); // async: the bounded wait below absorbs it
    // V10F-R1 F-09: bounded message-peek wait (<= 300 ms total) instead of the
    // old 30-iteration 10 ms Sleep busy-wait. The wait runs ON THE GUI THREAD, so it must
    // PUMP: a sleeping GUI thread cannot dispatch the very activation/FOCUS
    // messages that make the target foreground, and cannot service a
    // kMsgResultReady retranslate delivery that races this loop. PeekMessageW
    // with PM_REMOVE keeps both flowing; the deadline bounds the total stay.
    // V10F-R2 (fix-list round 2): F-24 re-posts an observed WM_QUIT exactly
    // once and ABORTS instead of `continue`-ing on it (the re-posted quit was
    // re-peeked forever, so one WM_QUIT spun this drain at 100% with the
    // deadline unreachable), and F-25 stops the pump from re-entering THIS
    // dialog mid-wait (the editor-owned-message filter below).
    bool foreground_ok = false;
    bool quit_seen = false;
    const ULONGLONG wait_deadline = ::GetTickCount64() + 300;
    for (;;) {
        MSG msg{};
        while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.hwnd == nullptr && msg.message == WM_QUIT) {
                // V10F-R2 (F-24): re-post ONCE (the app's quit must survive)
                // and break out of the pump — the handler returns without
                // pasting and the re-posted quit reaches the main loop.
                ::PostQuitMessage(static_cast<int>(msg.wParam));
                quit_seen = true;
                break;
            }
            // V10F-R2 (F-25): the wait must not re-enter THIS dialog. Skip —
            // and re-queue behind the wait — every message addressed to the
            // editor or one of its children, EXCEPT kMsgResultReady (the async
            // retranslate delivery the pump contract above exists to
            // service). Thread messages (WM_QUIT) and the target window's
            // activation/FOCUS messages still flow normally.
            if (msg.hwnd != nullptr &&
                (msg.hwnd == st.hwnd || ::IsChild(st.hwnd, msg.hwnd)) &&
                msg.message != kMsgResultReady) {
                ::PostMessageW(msg.hwnd, msg.message, msg.wParam, msg.lParam);
                break; // one re-queue per outer tick; the deadline bounds the stay
            }
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
        if (quit_seen) break;
        if (IsSameWindowForInjection(target, ::GetForegroundWindow())) {
            foreground_ok = true;
            break;
        }
        if (::GetTickCount64() >= wait_deadline) break;
        // V10F-R1 F-09 integrator note: the SDK 10.0.26100 header spells the
        // flag MWMO_INPUTAVAILABLE (0x0004; MWMO_INPUTSOK is documentation-only
        // and is not declared by the current winuser.h).
        // V10F-R2 (F-25): a re-queued editor message makes this return
        // immediately instead of waiting the 20 ms; the inner drain re-queues
        // at most one editor message per outer tick, so the stay stays
        // bounded by the same deadline (with no editor traffic the wait is
        // unchanged).
        ::MsgWaitForMultipleObjectsEx(0, nullptr, 20, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    }
    if (quit_seen) {
        DIAG_F("UI/TranslationEditor/009: WM_QUIT observed during the activation "
               "wait; apply aborted (quit re-posted for the main loop)\n");
        ShowStatus(st, I18n::Get(StringId::TooltipTranslationCancelled),
                   ui::dialogchrome::StatusPillKind::Warning);
        return;
    }
    if (!foreground_ok) {
        DIAG_F("UI/TranslationEditor/004: target never took foreground; paste aborted\n");
        CopyFallbackAndStatus(st, text);
        return;
    }
    // V10F-R2 (F-27): the owner is re-verified IMMEDIATELY before the
    // injection — the activation wait above ran the GUI thread's queue for up
    // to 300 ms, and the target may have closed or been recycled inside that
    // window.
    {
        DWORD live_pid = 0;
        ::GetWindowThreadProcessId(target, &live_pid);
        if (live_pid != st.entry.target_pid) {
            DIAG_F("UI/TranslationEditor/011: target hwnd recycled during the "
                   "activation wait; paste aborted\n");
            CopyFallbackAndStatus(st, text);
            return;
        }
    }
    ClipboardBackup backup{};
    const bool backed_up = BackupClipboard(backup);
    bool restored = false;
    // V10F-R1 F-09: scope-exit restorer fallback. PasteAndRestore's contract
    // (win32_input.hpp F7) leaves `restored` false when its own restore did not
    // confirm; the guard below then puts the user's ORIGINAL clipboard content
    // back on ANY exit arm (unconfirmed restore, H1 abort, exception), so the
    // backup collected here can never be silently discarded. Disarmed exactly
    // like the worker's RestorerGuard: only a CONFIRMED restore turns it off.
    struct RestorerFallback {
        const ClipboardBackup& backup;
        bool backed_up;
        const bool* confirmed;
        ~RestorerFallback() {
            if (ClipboardRestoreArmable(backed_up, backup) &&
                !(confirmed != nullptr && *confirmed)) {
                RestoreClipboard(backup);
            }
        }
    } restorer_fallback{backup, backed_up, &restored};
    const bool pasted = PasteAndRestore(text, backup, target, &restored);
    // Shape-only: result flags + length, never the content.
    DIAG_F("UI/TranslationEditor/005: apply pasted=%d backup=%d restored=%d len=%zu\n",
           pasted ? 1 : 0, backed_up ? 1 : 0, restored ? 1 : 0, text.size());
    if (pasted) {
        ShowStatus(st, I18n::Get(StringId::ApplyToOriginalWindow),
                   ui::dialogchrome::StatusPillKind::Ready);
    } else {
        ShowStatus(st, I18n::Get(StringId::TooltipTranslateFailed),
                   ui::dialogchrome::StatusPillKind::Danger);
    }
}

INT_PTR CALLBACK EditorDialogProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    EditorState* st = reinterpret_cast<EditorState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    if (st != nullptr && st->animations.HandleMessage(dlg, msg, wp, lp)) {
        return TRUE;
    }
    if (msg == kMsgResultReady) {
        if (st != nullptr) {
            std::optional<std::wstring> result;
            {
                std::lock_guard<std::mutex> lk(st->result_m);
                // 261227 P1-16: deliver ONLY the current generation's result.
                // A result stamped with an older generation (or already
                // discarded by a newer Open/retranslate) is dropped.
                if (st->pending_gen == st->retranslate_gen &&
                    st->pending_target.has_value()) {
                    result.swap(st->pending_target);
                } else {
                    st->pending_target.reset();
                }
                st->pending_gen = 0;
            }
            if (result.has_value()) {
                SetPaneText(st->target_pane, *result);
                // 261227 P0-08: WM_SETTEXT may reset the control's character
                // format; re-assert the theme paper/ink on the fresh text.
                ApplyPaneTheme(*st);
                // 261227 4B: the current generation completed, so its shimmer
                // and inline busy toast end together.
                StopShimmer(*st);
                ShowStatus(*st, I18n::Get(StringId::GgufManagerDone),
                           ui::dialogchrome::StatusPillKind::Ready);
            }
        }
        return TRUE;
    }

    switch (msg) {
    case WM_INITDIALOG: {
        st = reinterpret_cast<EditorState*>(lp);
        ::SetWindowLongPtrW(dlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        st->hwnd = dlg; // assigned here: this proc runs inside CreateDialogIndirectParamW
        st->gui_thread_id = ::GetCurrentThreadId();

        // RichEdit50W needs msftedit.dll; fall back to a multiline EDIT when
        // the library is missing. The library stays loaded for the process
        // lifetime (system DLL; a FreeLibrary could strand the class atom of
        // a live pane).
        // 261227 P2-01 (CWE-427): system32-only search — a bare LoadLibraryW
        // would resolve a planted msftedit.dll from the app/CWD PATH entries.
        st->richedit_lib = ::LoadLibraryExW(L"msftedit.dll", nullptr,
                                            LOAD_LIBRARY_SEARCH_SYSTEM32);
        st->richedit_ok = st->richedit_lib != nullptr;
        const wchar_t* pane_class = st->richedit_ok ? L"RichEdit50W" : L"EDIT";
        if (!st->richedit_ok) {
            DIAG_F("UI/TranslationEditor/002: msftedit.dll unavailable; EDIT fallback\n");
        }

        const HINSTANCE inst = ::GetModuleHandleW(nullptr);
        const UINT dpi = ui::WindowDpi(dlg);
        st->dpi = dpi; // 261227 P0-08: remembered for WM_DPICHANGED font rebuild
        // 261227 4B: keep the native frame while allowing user resize/maximize.
        const LONG_PTR style_raw = ::GetWindowLongPtrW(dlg, GWL_STYLE);
        ::SetWindowLongPtrW(dlg, GWL_STYLE,
                            style_raw | WS_THICKFRAME | WS_MAXIMIZEBOX);
        const EditorCardLayoutPlan plan = PlanEditorCards(
            kEditorInitialClientWidthDip, kEditorInitialClientHeightDip);

        // Size the window so the CLIENT matches the initial DIP plan exactly,
        // then center and clamp it on its monitor's work area.
        RECT client_px = ScalePlanRect(
            RECT{0, 0, kEditorInitialClientWidthDip, kEditorInitialClientHeightDip}, dpi);
        RECT window_rc = client_px;
        const DWORD style = static_cast<DWORD>(::GetWindowLongPtrW(dlg, GWL_STYLE));
        const DWORD exstyle = static_cast<DWORD>(::GetWindowLongPtrW(dlg, GWL_EXSTYLE));
        // 261227 P0-08: DPI-aware frame math (AdjustWindowRectExForDpi,
        // runtime-resolved with an AdjustWindowRectEx fallback).
        AdjustWindowRectExDpi(&window_rc, style, FALSE, exstyle, dpi);
        const int win_w = window_rc.right - window_rc.left;
        const int win_h = window_rc.bottom - window_rc.top;
        int win_x = 0, win_y = 0;
        HMONITOR mon = ::MonitorFromWindow(dlg, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi = {};
        mi.cbSize = sizeof(mi);
        if (::GetMonitorInfoW(mon, &mi)) {
            win_x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - win_w) / 2;
            win_y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - win_h) / 2;
        }
        // 261227 FR-W4-2 (RW4-1 F-04): the WS_THICKFRAME | WS_MAXIMIZEBOX bits
        // were just written, so the cached non-client metrics must be
        // recomputed (SetWindowLong's documented SWP_FRAMECHANGED contract)
        // before the frame is first shown; the AdjustWindowRectExDpi math above
        // already assumed the resizable frame.
        ::SetWindowPos(dlg, nullptr, win_x, win_y, win_w, win_h,
                       SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        ClampEditorOrigin(dlg);

        st->source_pane = CreatePane(dlg, inst, pane_class, ScalePlanRect(plan.source_pane, dpi),
                                     kIdSourcePane, /*read_only=*/false);
        st->target_pane = CreatePane(dlg, inst, pane_class, ScalePlanRect(plan.target_pane, dpi),
                                     kIdTargetPane, /*read_only=*/false);
        st->back_pane = CreatePane(dlg, inst, pane_class, ScalePlanRect(plan.back_pane, dpi),
                                   kIdBackPane, /*read_only=*/true);

        const std::wstring retranslate_label = I18n::Get(StringId::EditRetranslate);
        const std::wstring apply_label = I18n::Get(StringId::ApplyToOriginalWindow);
        const std::wstring close_label = I18n::Get(StringId::GgufManagerClose);
        st->history_previous = CreateButton(dlg, inst, ScalePlanRect(plan.history_previous, dpi),
                                            kIdHistoryPrevious, L"\u25C0");
        st->history_next = CreateButton(dlg, inst, ScalePlanRect(plan.history_next, dpi),
                                        kIdHistoryNext, L"\u25B6");
        st->copy_button = CreateButton(dlg, inst, ScalePlanRect(plan.copy_button, dpi),
                                       kIdCopy, EditorCopyLabel());
        CreateButton(dlg, inst, ScalePlanRect(plan.retranslate_button, dpi),
                     kIdRetranslate, retranslate_label);
        CreateButton(dlg, inst, ScalePlanRect(plan.apply_button, dpi),
                     kIdApply, apply_label, /*default_action=*/true);
        CreateButton(dlg, inst, ScalePlanRect(plan.close_button, dpi),
                     IDCANCEL, close_label);
        // 261227 P0-08 + 261227 4B: the owned DPI-scaled Segoe UI replaces the
        // stock GUI font for all nine controls. Manual children don't inherit
        // the dialog font, so the rebind is explicit.
        ApplyEditorFont(*st);
        if (st->source_pane == nullptr || st->target_pane == nullptr ||
            st->back_pane == nullptr) {
            DIAG_F("UI/TranslationEditor/006: a text pane failed to create\n");
        }

        FillPanes(*st);
        // 261227 P0-08: RichEdit50W ignores WM_CTLCOLOREDIT/DarkMode_Explorer,
        // so the panes' paper + ink are sent explicitly after the text lands
        // (dark theme only; high contrast delegates to the system palette).
        ApplyPaneTheme(*st);
        // 261128_0001 (remaining-dialog chrome): applied LAST in
        // WM_INITDIALOG so the three runtime panes and the three buttons
        // join the DarkMode_Explorer tree walk.
        ApplyEditorChrome(dlg);
        // 261227 4B: the scheduler owns the only editor animation timer.
        st->animations.Attach(dlg);
        UpdateHistoryControls(*st);
        return TRUE; // default focus is fine
    }
    case WM_SIZE:
        if (st != nullptr && wp != SIZE_MINIMIZED) {
            RECT rc{};
            ::GetClientRect(dlg, &rc);
            MoveEditorControls(*st, rc.right, rc.bottom, st->dpi);
        }
        return TRUE;
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        if (mmi != nullptr) {
            RECT rc{0, 0,
                ui::ScaleDipsToPixels(620, st != nullptr ? st->dpi : ui::kDpiBase),
                ui::ScaleDipsToPixels(540, st != nullptr ? st->dpi : ui::kDpiBase)};
            const DWORD style = static_cast<DWORD>(::GetWindowLongPtrW(dlg, GWL_STYLE));
            const DWORD exstyle = static_cast<DWORD>(::GetWindowLongPtrW(dlg, GWL_EXSTYLE));
            AdjustWindowRectExDpi(&rc, style, FALSE, exstyle,
                                  st != nullptr ? st->dpi : ui::kDpiBase);
            mmi->ptMinTrackSize.x = rc.right - rc.left;
            mmi->ptMinTrackSize.y = rc.bottom - rc.top;
        }
        return TRUE;
    }
    case WM_DPICHANGED: {
        // 261227 4B: the kit invokes EditorRelayoutProc for themed windows.
        // Repeat the font/pane update here and own the HC branch, where the
        // kit intentionally delegates without running its relayout hook.
        if (st != nullptr) {
            st->dpi = HIWORD(wp);
            if (ui::chrome::ShouldUseSystemHighContrastColors()) {
                const RECT* suggested = reinterpret_cast<const RECT*>(lp);
                if (suggested != nullptr) {
                    ::SetWindowPos(dlg, nullptr, suggested->left, suggested->top,
                                   suggested->right - suggested->left,
                                   suggested->bottom - suggested->top,
                                   SWP_NOZORDER | SWP_NOACTIVATE);
                }
            }
            ApplyEditorFont(*st);
            ApplyPaneTheme(*st);
            RECT rc{};
            ::GetClientRect(dlg, &rc);
            MoveEditorControls(*st, rc.right, rc.bottom, st->dpi);
            ClampEditorOrigin(dlg);
        }
        return TRUE;
    }
    case WM_PAINT:
        if (st != nullptr) PaintEditorSurface(dlg, *st);
        return TRUE;
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
        // 261227 FR-4 F-02: a theme switch or system-colour change invalidates
        // every colour decision the WM_INITDIALOG pass made (the pane paper/ink
        // are RichEdit control state, the chrome is DWM/uxtheme state). Both
        // messages carry no useful parameter, so both take the same guarded
        // re-style (the hub precedent, settings_hub_window.cpp:3811-3839).
        if (st != nullptr) {
            RestyleEditor(dlg, *st);
        }
        return TRUE;
    case WM_SETTINGCHANGE:
        // 261227 4B: motion preference changes invalidate the shared gate.
        if (wp == SPI_SETCLIENTAREAANIMATION) {
            ui::motion::InvalidateReducedMotionCache();
        }
        // 261227 FR-4 F-02: WM_SETTINGCHANGE broadcasts for EVERY system
        // parameter (metrics, timers, environment); only the High Contrast
        // toggle invalidates the pane/chrome colours (the hub's
        // SPI_SETHIGHCONTRAST filter, settings_hub_window.cpp:3840-3852).
        if (wp != SPI_SETHIGHCONTRAST) {
            return TRUE; // swallowed: not ours, no re-style owed
        }
        if (st != nullptr) {
            RestyleEditor(dlg, *st);
        }
        return TRUE;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        // 261227 P0-08: High Contrast first-branch delegation (§1.2) — under
        // a system HC theme default processing answers with the user's palette.
        if (ui::chrome::ShouldUseSystemHighContrastColors()) {
            return FALSE;
        }
        // 261128_0001 (remaining-dialog chrome): the shared dark brush set
        // (surface_card face, surface_elevated fields, theme text colors)
        // layered on DarkMode_Explorer. The RichEdit50W panes get their paper
        // + ink from ApplyPaneTheme (EM_SETBKGNDCOLOR/EM_SETCHARFORMAT, 261227
        // P0-08); the face between them comes from WM_CTLCOLORDLG. Still zero
        // owner draw: the panes keep their native editing/IME behavior.
        HBRUSH brush = EditorDarkBrushes().HandleCtlColor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        if (brush == nullptr) {
            return FALSE;
        }
        return reinterpret_cast<INT_PTR>(brush);
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case kIdRetranslate:
            if (st != nullptr) OnRetranslate(*st);
            return TRUE;
        case kIdApply:
            if (st != nullptr) OnApplyToOriginalWindow(*st);
            return TRUE;
        case kIdHistoryPrevious:
            if (st != nullptr) StepHistory(*st, -1);
            return TRUE;
        case kIdHistoryNext:
            if (st != nullptr) StepHistory(*st, 1);
            return TRUE;
        case kIdCopy:
            if (st != nullptr) CopyTranslation(*st);
            return TRUE;
        case IDCANCEL:
            ::DestroyWindow(dlg);
            return TRUE;
        default:
            return FALSE;
        }
    case WM_CLOSE:
        ::DestroyWindow(dlg);
        return TRUE;
    case WM_DESTROY:
        // 261128_0001 (remaining-dialog chrome): release the dark brush set
        // with the window. Runs before the state pointers are cleared below,
        // touches no pane/worker state, and never deletes a brush a
        // CTLCOLOR reflection could still reference (WM_DESTROY arrives only
        // after the last paint).
        EditorDarkBrushes().Reset();
        if (st != nullptr) {
            // 261227 4B: retire animation callbacks and invalidate late results.
            StopEditorAnimations(*st);
            st->animations.Detach();
            {
                std::lock_guard<std::mutex> lk(st->result_m);
                ++st->retranslate_gen;
                st->pending_target.reset();
                st->pending_gen = 0;
            }
            // 261227 P0-08: release the owned DPI-scaled font with the window.
            if (st->ui_font != nullptr) {
                ::DeleteObject(st->ui_font);
                st->ui_font = nullptr;
            }
            // 261227 FR-W4-2 (RW4-1 F-03): the cached paint objects die with
            // the window (no paint can follow WM_DESTROY).
            ResetEditorPaintCaches(*st);
            st->hwnd = nullptr;
            st->source_pane = nullptr;
            st->target_pane = nullptr;
            st->back_pane = nullptr;
            st->history_previous = nullptr;
            st->history_next = nullptr;
            st->copy_button = nullptr;
        }
        return TRUE;
    }
    return FALSE;
}

} // namespace

void Open(const translation_history::Entry& entry, RetranslateFn retranslate) {
    EditorState& st = State();
    // 261227 4B: the stepper reads the existing in-memory ring. If the caller
    // supplied an entry that is not in the ring yet, keep it as the newest
    // editor-local snapshot item without writing user content to disk.
    st.history_entries = translation_history::Recent();
    auto same_entry = [&entry](const translation_history::Entry& candidate) {
        return candidate.original == entry.original &&
               candidate.forward == entry.forward &&
               candidate.back == entry.back &&
               candidate.src_code == entry.src_code &&
               candidate.tgt_code == entry.tgt_code &&
               candidate.target_hwnd == entry.target_hwnd &&
               candidate.target_pid == entry.target_pid;
    };
    std::size_t selected = 0;
    for (std::size_t i = 0; i < st.history_entries.size(); ++i) {
        if (same_entry(st.history_entries[i])) {
            selected = i;
            break;
        }
        selected = st.history_entries.size();
    }
    if (selected == st.history_entries.size()) {
        st.history_entries.insert(st.history_entries.begin(), entry);
        if (st.history_entries.size() > translation_history::kMaxHistoryEntries) {
            st.history_entries.pop_back();
        }
        selected = 0;
    }
    st.history_index = selected;
    st.entry = st.history_entries[selected];
    st.retranslate = std::move(retranslate);
    StopEditorAnimations(st);
    {
        std::lock_guard<std::mutex> lk(st.result_m);
        // 261227 P1-16: every Open refresh advances the generation so an
        // in-flight async callback from the PREVIOUS entry (or an earlier
        // retranslate on this entry) can never fill the refreshed panes.
        ++st.retranslate_gen;
        st.pending_target.reset(); // a stale async result must not fill a refreshed window
        st.pending_gen = 0;
    }

    // Single instance: reopening refreshes the panes instead of stacking a
    // second editor over the first.
    if (st.hwnd != nullptr && ::IsWindow(st.hwnd)) {
        FillPanes(st);
        ApplyPaneTheme(st); // 261227 P0-08: re-assert paper/ink on the new text
        UpdateHistoryControls(st);
        ShowStatus(st, I18n::Get(StringId::BadgeActive),
                   ui::dialogchrome::StatusPillKind::Neutral);
        ::ShowWindow(st.hwnd, SW_SHOW);
        ::SetForegroundWindow(st.hwnd);
        return;
    }

    const HINSTANCE inst = ::GetModuleHandleW(nullptr);
    TemplateBuilder tb;
    tb.Begin(I18n::Get(StringId::TranslationEditorTitle), kTemplateWidthDlu,
             kTemplateHeightDlu, /*itemCount=*/0); // panes/buttons are created in WM_INITDIALOG
    HWND dlg = ::CreateDialogIndirectParamW(inst, tb.Get(), /*hWndParent=*/nullptr,
                                            EditorDialogProc,
                                            reinterpret_cast<LPARAM>(&st));
    if (dlg == nullptr) {
        DIAG_F("UI/TranslationEditor/001: CreateDialogIndirectParamW failed (GLE %lu)\n",
               ::GetLastError());
    }
    // st.hwnd is assigned inside EditorDialogProc's WM_INITDIALOG.
}

void ShutdownDestroy() {
    // V10F-R1 F-09: the modeless editor is created WITHOUT a parent/owner, so
    // nothing in the shutdown sweep knew it existed; a late kMsgResultReady
    // post could then land on a destroyed... or worse, a recycled... dialog.
    // Destroying it here (GUI thread, registered in main.cpp's shutdown sweep
    // next to about_window.Destroy()) retires the hwnd before the teardown
    // continues. WM_DESTROY clears the state's hwnd/pane pointers, so a queued
    // result delivery after this point is an IsWindow-guarded no-op.
    EditorState& st = State();
    if (st.hwnd != nullptr && ::IsWindow(st.hwnd)) {
        ::DestroyWindow(st.hwnd);
    }
}

bool TryTranslationEditorIsDialogMessage(const MSG& msg) {
    // 261227 P1-16: the modeless-dialog prefilter, mirroring the settings hub
    // (TrySettingsHubIsDialogMessage): the wWinMain loop consults this BEFORE
    // TranslateMessage/DispatchMessage so Tab/Esc/Enter reach the editor with
    // dialog semantics. Only a live editor claims anything; with no editor the
    // caller's native path is untouched.
    EditorState& st = State();
    if (st.hwnd == nullptr || !::IsWindow(st.hwnd)) {
        return false;
    }
    // Only messages addressed to the editor tree are claimed — the prefilter
    // runs for EVERY loop message, and another window's keys must keep the
    // native path.
    if (msg.hwnd == nullptr ||
        (msg.hwnd != st.hwnd && !::IsChild(st.hwnd, msg.hwnd))) {
        return false;
    }
    if (msg.message == WM_KEYDOWN) {
        const bool ctrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
        const bool alt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
        if (msg.wParam == VK_TAB && !ctrl && !alt) {
            // Tab / Shift+Tab walk the dialog's WS_TABSTOP ring across all nine
            // controls. Walked explicitly instead of relying on the dialog
            // manager: RichEdit50W reports WANT keys for multiline panes, so
            // the pane's own WM_GETDLGCODE answer could swallow Tab. Shift
            // reverses the walk, matching native dialog behavior.
            const bool backwards = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
            HWND focus = ::GetFocus();
            if (focus == nullptr || focus == st.hwnd || !::IsChild(st.hwnd, focus)) {
                focus = nullptr; // GetNextDlgTabItem(NULL) = first tab stop
            }
            HWND next = ::GetNextDlgTabItem(st.hwnd, focus, backwards);
            if (next != nullptr) {
                ::SendMessageW(st.hwnd, WM_NEXTDLGCTL,
                               reinterpret_cast<WPARAM>(next), TRUE);
            }
            return true;
        }
        if (msg.wParam == VK_ESCAPE && !alt && !ctrl) {
            // Esc cancels the modeless dialog through the existing IDCANCEL
            // arm (WM_COMMAND -> DestroyWindow). WM_KEYDOWN only, and never
            // with Alt/Ctrl held (Alt+Esc / Ctrl+Esc keep their system
            // meaning). IME composition delivers VK_PROCESSKEY instead, so
            // IME Esc stays with the IME.
            ::SendMessageW(st.hwnd, WM_COMMAND, IDCANCEL, 0);
            return true;
        }
        if (msg.wParam == VK_RETURN && !ctrl && !alt) {
            const HWND focus = ::GetFocus();
            if (focus != nullptr &&
                (focus == st.source_pane || focus == st.target_pane ||
                 focus == st.back_pane)) {
                // Enter belongs to the panes (multiline + ES_WANTRETURN):
                // release it to the caller's TranslateMessage/DispatchMessage
                // so the pane inserts a newline instead of the dialog manager
                // eating it for a (non-existent) default button.
                return false;
            }
        }
    }
    // Everything else (arrows/Home/End in the panes, Enter/Space on the
    // buttons, and non-keyboard messages such as kMsgResultReady) keeps its
    // native path: IsDialogMessageW claims only what it really translates,
    // and the const export feeds it a copy.
    MSG forward = msg;
    return ::IsDialogMessageW(st.hwnd, &forward) != FALSE;
}

} // namespace translation_editor_window
} // namespace emebalachat
