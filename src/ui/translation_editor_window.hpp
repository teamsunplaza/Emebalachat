#pragma once

// V10F L2-B (261122_0002 P2-G, v0.10.10 phased fixes): the TRANSLATION
// EDITOR window. A single-instance MODELESS Win32 dialog the tooltip's
// [edit/retranslate] affordance (P2-C) opens for one history entry
// (src/translation_history.hpp): three panes (editable source, editable
// target, read-only back-translation), [EditRetranslate] re-runs the engine
// on the edited source, [ApplyToOriginalWindow] pastes the edited target
// back into the window the translation came from. 261227 4B adds the shared
// chrome kit, resizable cards, history stepping, copy feedback and a toast.
//
// Contract notes:
//   * Open() runs on the GUI thread (the tooltip callback thread). The
//     retranslate engine call and the async on_done delivery marshal their
//     result back through a posted message, so any worker thread may invoke
//     on_done.
//   * Single instance: calling Open() again while the window is alive
//     refreshes the panes with the new entry instead of opening a second
//     window.
//   * Panes use RichEdit50W (msftedit.dll loaded with
//     LoadLibraryExW(..., LOAD_LIBRARY_SEARCH_SYSTEM32) — 261227 P2-01); when
//     the library is missing every pane falls back to a multiline EDIT.
//   * on_done delivers the re-translated FORWARD text only (the RetranslateFn
//     signature carries one string); it fills the target pane. The
//     back-translation pane is cleared when a retranslate starts because its
//     previous content no longer describes the edited source; a caller that
//     wants a fresh back-translation re-opens the entry after pushing it to
//     the history ring again.

#include <functional>
#include <string>

#include <windows.h>

#include "../translation_history.hpp"

namespace emebalachat {
namespace translation_editor_window {

// The retranslation seam. The wiring unit (P2-E, main.cpp) supplies the
// implementation: it runs the engine on `source` toward `tgt_code` and
// eventually invokes on_done with the translated text (from ANY thread; the
// editor marshals to its GUI thread). May be empty (std::function) — the
// button then simply does nothing.
using RetranslateFn = std::function<void(
    const std::wstring& source, const std::wstring& tgt_code,
    std::function<void(const std::wstring&)> on_done)>;

// Opens (or refreshes) the single editor window for `entry`. `retranslate`
// is stored for the [EditRetranslate] button. GUI thread only.
void Open(const translation_history::Entry& entry, RetranslateFn retranslate);

// V10F-R1 F-09: destroys the editor window if it is live (GUI thread only).
// Registered in main.cpp's shutdown sweep next to about_window.Destroy(): the
// modeless dialog has no parent/owner, so without this sweep entry its hwnd
// could outlive the surfaces a late posted result delivery would touch.
void ShutdownDestroy();

// 261227 P1-16 (consumer contract W0-F1): the modeless-dialog message
// prefilter for the main loop, mirroring TrySettingsHubIsDialogMessage. When
// the editor is live, feeds its dialog keys into the loop: Tab / Shift+Tab
// walk the dialog's WS_TABSTOP ring, Esc cancels the dialog, Enter is
// released to the multiline panes (newline), and everything else goes through
// IsDialogMessageW. Returns true when the message was consumed as a dialog
// message; false when no editor is live or the message is not addressed to
// the editor tree (the caller's native Translate/Dispatch path stays
// untouched). GUI thread only. The export takes const MSG& per the W0-F1
// contract; the internal IsDialogMessageW pass runs on a copy.
bool TryTranslationEditorIsDialogMessage(const MSG& msg);

// ---- pure layout planner (SECTION A, headless-tested) ----------------------
//
// The window is authored in DIP; PlanEditorLayout maps the DIP client size
// to the six control rects. All constants live here so the unit suite can
// pin the geometry without entering the window code. Degenerate (tiny)
// inputs are tolerated: heights/widths may collapse to empty rects but never
// to negative extents, and the pane stack always fills the full client width
// minus the margins.

inline constexpr int kEditorClientWidthDip = 560;
inline constexpr int kEditorClientHeightDip = 440;
inline constexpr int kEditorMarginDip = 10;
inline constexpr int kEditorGapDip = 8;
inline constexpr int kEditorButtonHeightDip = 26;
inline constexpr int kEditorCloseButtonWidthDip = 72;
inline constexpr int kEditorActionButtonWidthDip = 150;

// 261227 4B: the live editor uses the card planner below. The original planner
// stays byte-for-byte compatible with the P2-G geometry contract.
inline constexpr int kEditorInitialClientWidthDip = 720;
inline constexpr int kEditorInitialClientHeightDip = 600;
inline constexpr int kEditorCardMarginDip = 12;
inline constexpr int kEditorCardGapDip = 10;
inline constexpr int kEditorCardHeaderDip = 30;
inline constexpr int kEditorCardInsetDip = 10;
inline constexpr int kEditorHistoryButtonWidthDip = 28;
inline constexpr int kEditorCopyButtonWidthDip = 72;
inline constexpr int kEditorStatusHeightDip = 26;

struct EditorLayoutPlan {
    RECT source_pane;         // editable original text
    RECT target_pane;         // editable translated text
    RECT back_pane;           // read-only back-translation
    RECT retranslate_button;  // [EditRetranslate]
    RECT apply_button;        // [ApplyToOriginalWindow]
    RECT close_button;        // generic close (bottom-right)
};

constexpr int EditorNonNeg(int v) { return v < 0 ? 0 : v; }

constexpr EditorLayoutPlan PlanEditorLayout(int client_w, int client_h) {
    const int m = kEditorMarginDip;
    const int g = kEditorGapDip;
    const int bh = kEditorButtonHeightDip;

    // Button row sits on the bottom margin, right-aligned, close last.
    const int btn_y = client_h - m - bh;
    const int close_l = client_w - m - kEditorCloseButtonWidthDip;
    const int apply_l = close_l - g - kEditorActionButtonWidthDip;
    const int retr_l = apply_l - g - kEditorActionButtonWidthDip;

    // The three panes split whatever is left above the button row; the back
    // pane absorbs the integer-division remainder so the stack reaches the
    // content bottom exactly.
    const int content_bottom = btn_y - g;
    const int pane_h = EditorNonNeg(content_bottom - m - 2 * g) / 3;
    const int src_t = m;
    const int tgt_t = src_t + pane_h + g;
    const int back_t = tgt_t + pane_h + g;

    EditorLayoutPlan p{};
    p.source_pane = RECT{m, src_t, client_w - m, src_t + pane_h};
    p.target_pane = RECT{m, tgt_t, client_w - m, tgt_t + pane_h};
    p.back_pane = RECT{m, back_t, client_w - m, content_bottom};
    p.retranslate_button = RECT{retr_l, btn_y, retr_l + kEditorActionButtonWidthDip, btn_y + bh};
    p.apply_button = RECT{apply_l, btn_y, apply_l + kEditorActionButtonWidthDip, btn_y + bh};
    p.close_button = RECT{close_l, btn_y, close_l + kEditorCloseButtonWidthDip, btn_y + bh};
    return p;
}

// 261227 4B: resizable three-card layout. Header, history, copy and toast
// geometry is planned in DIP alongside the existing action row.
struct EditorCardLayoutPlan {
    RECT direction_pill;
    RECT history_previous;
    RECT history_next;
    RECT history_counter;
    RECT source_card;
    RECT target_card;
    RECT back_card;
    RECT source_pane;
    RECT target_pane;
    RECT back_pane;
    RECT copy_button;
    RECT status_bar;
    RECT retranslate_button;
    RECT apply_button;
    RECT close_button;
};

constexpr int EditorCardHeight(int remaining, int weight, int total_weight) {
    return EditorNonNeg(remaining) * weight / (total_weight > 0 ? total_weight : 1);
}

constexpr EditorCardLayoutPlan PlanEditorCards(int client_w, int client_h) {
    const int m = kEditorCardMarginDip;
    const int g = kEditorCardGapDip;
    const int bh = kEditorButtonHeightDip;
    const int header_h = kEditorCardHeaderDip;
    const int inset = kEditorCardInsetDip;
    const int right = client_w - m;

    EditorCardLayoutPlan p{};
    p.direction_pill = RECT{m, 12, m + 140, 38};
    const int counter_w = 64;
    p.history_next = RECT{right - kEditorHistoryButtonWidthDip, 12,
                          right, 38};
    p.history_counter = RECT{p.history_next.left - counter_w - g, 12,
                             p.history_next.left - g, 38};
    p.history_previous = RECT{p.history_counter.left - kEditorHistoryButtonWidthDip - g,
                              12, p.history_counter.left - g, 38};

    const int btn_y = client_h - m - bh;
    p.close_button = RECT{right - kEditorCloseButtonWidthDip, btn_y, right, btn_y + bh};
    p.apply_button = RECT{p.close_button.left - g - kEditorActionButtonWidthDip,
                          btn_y, p.close_button.left - g, btn_y + bh};
    p.retranslate_button = RECT{p.apply_button.left - g - kEditorActionButtonWidthDip,
                                btn_y, p.apply_button.left - g, btn_y + bh};
    p.status_bar = RECT{m, btn_y - g - kEditorStatusHeightDip,
                        right, btn_y - g};

    const int cards_top = 48;
    const int cards_bottom = p.status_bar.top - g;
    const int available = EditorNonNeg(cards_bottom - cards_top - 2 * g);
    constexpr int kWeights = 28;
    const int source_h = EditorCardHeight(available, 9, kWeights);
    const int target_h = EditorCardHeight(available, 11, kWeights);
    const int back_h = EditorNonNeg(available - source_h - target_h);

    p.source_card = RECT{m, cards_top, right, cards_top + source_h};
    p.target_card = RECT{m, p.source_card.bottom + g, right,
                         p.source_card.bottom + g + target_h};
    p.back_card = RECT{m, p.target_card.bottom + g, right,
                       p.target_card.bottom + g + back_h};
    p.source_pane = RECT{m + inset, p.source_card.top + header_h,
                         right - inset, p.source_card.bottom - inset};
    p.target_pane = RECT{m + inset, p.target_card.top + header_h,
                         right - inset, p.target_card.bottom - inset};
    p.back_pane = RECT{m + inset, p.back_card.top + header_h,
                       right - inset, p.back_card.bottom - inset};
    p.copy_button = RECT{right - inset - kEditorCopyButtonWidthDip,
                         p.target_card.top + 3,
                         right - inset, p.target_card.top + 3 + 24};
    return p;
}

} // namespace translation_editor_window
} // namespace emebalachat
