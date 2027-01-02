// 261116_0003 P9b-3 U4b (language-menu redesign, plan §5 P9): the user-language
// MANAGER dialog. See user_language_manager_dialog.hpp for the contract; this
// TU holds the pure folds (SECTION A, headless-tested) and the only
// window-creating code (SECTION B, linked but never entered by the suite).

#include "user_language_manager_dialog.hpp"

#include "diag_logger.hpp"  // 270102 E4-A: canonical Emebala_common header
#include "unicode_utils.hpp"  // 270102 E4-A: canonical Emebala_common header
#include "settings_hub_window.hpp"   // V10F UX-4: PlanUserLanguageRemoval (shared guard)
#include "user_language_dialog.hpp"  // V10F UX-4: the [추가…] entry point main.cpp uses
#include "theme.hpp"                 // 261128_0001 (remaining-dialog chrome): active theme tokens
#include "dialog_chrome_kit.hpp"     // 261227 4E: shared secondary-dialog chrome
#include "window_chrome.hpp"         // 261128_0001: shared fail-soft dark dialog chrome

#include <string>
#include <utility>
#include <vector>

namespace emebalachat {
namespace user_language_manager_dialog {

// ---- SECTION A: the pure folds -------------------------------------------

UserLanguageManagerRow FoldUserLanguageManagerRow(const UserLanguage& entry,
                                                  LanguageEngine engine,
                                                  std::string_view model,
                                                  bool in_flight,
                                                  bool writes_allowed) {
    UserLanguageManagerRow row;
    // The STORED name is the only identifier a row surfaces: it is the locked
    // verbs' key, the menu dispatch payload, and a string the storage path has
    // already sanitized (PR9-03 strip set + byte cap at write time). The native
    // spelling never reaches the list.
    row.stored_name = UserLanguageStoredName(entry);
    row.label = ToUtf16(row.stored_name);
    row.engine_judges = UserLanguageProbeEngineJudgedByEvidence(engine);
    row.in_flight = in_flight && row.engine_judges;

    const UserLanguageProbe* probe = nullptr;
    if (row.engine_judges) {
        // Same key construction the runner writes with (U3 StartProbe): the
        // engine id from UserLanguageEngineId + the caller's model half. A
        // different model here reads a DIFFERENT slot on purpose (D6 caches per
        // engine + model).
        probe = FindUserLanguageProbe(entry, UserLanguageEngineId(engine), model);
        row.override_active =
            probe != nullptr &&
            (probe->override_status == UserLanguageProbeStatus::Supported ||
             probe->override_status == UserLanguageProbeStatus::Unsupported);
    }

    // The badge cell. D6's five display states, all pinned:
    //   in flight        -> 확인 중 (runtime-only; never read from the slot)
    //   Supported        -> ✓ 지원
    //   Unsupported      -> ✗ 미지원 의심
    //   UserOverridden   -> ✓/✗ by the override direction + 직접 설정함
    //   Unknown / no probe engine -> nothing (nothing has been judged yet)
    if (row.engine_judges) {
        if (row.in_flight) {
            row.badge_shown = true;
            row.badge_id = StringId::UserLangProbeChecking;
            row.badge_text = I18n::Get(row.badge_id);
        } else if (probe != nullptr) {
            switch (DisplayUserLanguageProbeStatus(*probe)) {
            case UserLanguageProbeStatus::Supported:
                row.badge_shown = true;
                row.badge_id = StringId::UserLangProbeSupported;
                row.badge_text =
                    std::wstring(kBadgeSupportedPrefix) + I18n::Get(row.badge_id);
                break;
            case UserLanguageProbeStatus::Unsupported:
                row.badge_shown = true;
                row.badge_id = StringId::UserLangProbeUnsupported;
                row.badge_text =
                    std::wstring(kBadgeUnsupportedPrefix) + I18n::Get(row.badge_id);
                break;
            case UserLanguageProbeStatus::Checking:
                // A persisted slot can still READ Checking (only the load path
                // maps it to Unknown, config.cpp ParseProbeStatusToken); render
                // it exactly like the runtime state rather than inventing a
                // sixth look.
                row.badge_shown = true;
                row.badge_id = StringId::UserLangProbeChecking;
                row.badge_text = I18n::Get(row.badge_id);
                break;
            case UserLanguageProbeStatus::UserOverridden: {
                // DisplayUserLanguageProbeStatus returns UserOverridden only
                // when override_status is a real answer (config.cpp:2539-2548),
                // so the direction is always one of the two override buttons.
                const bool supported =
                    probe->override_status == UserLanguageProbeStatus::Supported;
                row.override_active = true;
                row.badge_shown = true;
                row.badge_id = supported ? StringId::UserLangProbeSupported
                                         : StringId::UserLangProbeUnsupported;
                row.badge_text = std::wstring(supported ? kBadgeSupportedPrefix
                                                       : kBadgeUnsupportedPrefix) +
                                 I18n::Get(row.badge_id) + kBadgeMarkerSeparator +
                                 I18n::Get(StringId::UserLangOverrideActive);
                break;
            }
            case UserLanguageProbeStatus::Unknown:
            default:
                // Never probed: no badge (the only state with no copy).
                break;
            }
        }
    }

    // The evidence line, VERBATIM: the P9a evidence grammar
    // ("nonempty=1 differs=1 script=1 expected=latin detected=latin") is cached
    // per (engine, model) and compared across runs, so this dialog wraps it in
    // the localized label and never re-words or truncates it.
    if (probe != nullptr && !probe->evidence.empty()) {
        row.evidence = ToUtf16(probe->evidence);
        row.evidence_line = I18n::Get(StringId::UserLangProbeEvidenceLabel) +
                            kEvidenceSeparator + row.evidence;
    }

    row.list_text = row.badge_text.empty()
                        ? row.label
                        : row.label + kListBadgeSeparator + row.badge_text;

    // Per-action gates. `writes_allowed` is the PR9-12 carrier gate: while a
    // newer-schema block is preserved every verb refuses, so the dialog must not
    // offer an edit that would be discarded on save (U2's read-only opening).
    // Retest is a write path too (it records through the locked verb), so it
    // carries the same gate.
    row.retest_enabled = row.engine_judges && writes_allowed && !row.in_flight;
    row.override_supported_enabled = row.engine_judges && writes_allowed;
    row.override_unsupported_enabled = row.override_supported_enabled;
    row.clear_override_enabled =
        row.engine_judges && writes_allowed && row.override_active;
    return row;
}

std::vector<UserLanguageManagerRow> FoldUserLanguageManagerRows(
    const std::vector<UserLanguage>& entries,
    LanguageEngine engine,
    std::string_view model,
    const UserLanguageProbeService* service,
    bool writes_allowed) {
    std::vector<UserLanguageManagerRow> rows;
    rows.reserve(entries.size());
    const std::string engine_id = UserLanguageEngineId(engine);
    for (const UserLanguage& entry : entries) {
        // IsInFlight is the runtime half of the fold (Checking is never read
        // from the persisted slot). A null service is the headless shape: every
        // row is simply not in flight.
        std::string stored_name = UserLanguageStoredName(entry);
        const bool in_flight =
            service != nullptr && service->IsInFlight(stored_name, engine_id, model);
        rows.push_back(
            FoldUserLanguageManagerRow(entry, engine, model, in_flight, writes_allowed));
    }
    return rows;
}

std::string ResolveUserLanguageManagerModel(LanguageEngine engine,
                                            const AppConfig& config,
                                            std::wstring_view model) {
    std::string resolved = ToUtf8(model);
    if (!resolved.empty()) {
        return resolved;
    }
    // The runner builds its key from the config (UserLanguageProbeModelFor), so
    // a caller that passed an empty model half would otherwise address a
    // different slot than the one the verdict lands in - every badge would read
    // "not checked". Deriving it here keeps the bare call correct.
    return UserLanguageProbeModelFor(engine, config);
}

UserLanguageManagerActionResult FoldUserLanguageManagerVerbResult(
    UserLanguageWriteResult result) {
    UserLanguageManagerActionResult action;
    if (result == UserLanguageWriteResult::Applied) {
        // The ONLY changing path: the locked verb stored the entry's override /
        // cleared it under mutex_, so the caller has something to persist.
        action.changed = true;
        return action;
    }
    // RefusedForwardCompatCarrier / RejectedNotFound / RejectedMissingProbeKey /
    // RejectedInvalidStatus / RejectedCapacity / ... : the config is untouched,
    // so the dialog stays open and reports no change (never a success it did
    // not get - U2's FoldUserLanguageAddResult discipline).
    action.refused = true;
    return action;
}

UserLanguageManagerActionResult FoldUserLanguageManagerRetest(bool launched) {
    UserLanguageManagerActionResult action;
    // A launched retest changes nothing NOW: U3 records the verdict later, on
    // the GUI thread, and its recorded callback persists. Treating the launch as
    // kChanged would make the caller write a file for a verdict it does not have
    // yet.
    action.refused = !launched;
    return action;
}

UserLanguageManagerOutcome FoldUserLanguageManagerOutcome(bool any_applied) {
    return any_applied ? UserLanguageManagerOutcome::kChanged
                       : UserLanguageManagerOutcome::kClosed;
}

// ---- SECTION B: the window ----------------------------------------------

namespace {

// V10F UX-4 (261122_0002 P3-C3): the CRUD pair. The template stays BYTE-
// IDENTICAL (the p9b3 suite walks it row by row), so both buttons are created
// at runtime in WM_INITDIALOG and placed through MapDialogRect (the gguf
// manager's duplicate-warning / progress-bar precedent). The ids sit past the
// header's control run (4700-4707) and the WM_TIMER id (4710), so no control
// and no timer can ever alias.
enum : WORD {
    kIdAdd = 4711,    // "추가" copy (UserLangAdd) -> U2's dialog (261227 P2-10)
    kIdDelete = 4712, // "삭제…" copy (GgufManagerDelete) -> RemoveUserLanguage
    kIdNotice = 4713, // 261227 4E: inline validation / transient status toast
};
inline constexpr UINT_PTR kStatusTimerId = 4714; // 261227 4E: toast lifetime only
// 261227 4E: the frozen template remains 300 DLU; runtime layout adds one row.
inline constexpr short kRuntimeDialogHeightDlu = 338;
// DLU rects for the runtime row, left of the template's [닫기] button.
inline constexpr RECT kAddButtonRectDlu{8, 278, 98, 292};
inline constexpr RECT kDeleteButtonRectDlu{104, 278, 194, 292};

struct ManagerDialogState {
    AppConfig* config = nullptr;
    LanguageEngine engine = LanguageEngine::Auto;
    std::string engine_id; // UserLanguageEngineId(engine); "" = no probe row (D7)
    std::string model;     // the UTF-8 model half of the probe-cache key
    UserLanguageProbeService* service = nullptr;
    std::vector<UserLanguageManagerRow> rows;
    std::string selected_name; // survives a refresh (rows are rebuilt)
    bool any_applied = false;  // any locked verb APPLIED (-> kChanged)
    bool writes_allowed = true;
    UINT_PTR timer = 0;
    // 261227 4E: persistent explanation and transient success/refusal toast.
    std::wstring notice_text;
    ui::dialogchrome::StatusPillKind notice_kind =
        ui::dialogchrome::StatusPillKind::Neutral;
    std::wstring toast_text;
    ui::dialogchrome::StatusPillKind toast_kind =
        ui::dialogchrome::StatusPillKind::Neutral;
    ULONGLONG toast_deadline = 0;
    UINT_PTR toast_timer = 0;
    int hover_index = -1;
    bool painters_installed = false;
    // 261227 FR-W4-3: the shell font is the scale source for MapDialogRect.
    HFONT original_font = nullptr;
    HFONT dialog_font = nullptr;
    UINT creation_dpi = 96;
    UINT dpi = 96;
};

void SetCtrlText(HWND dlg, int id, std::wstring_view text) {
    if (HWND c = ::GetDlgItem(dlg, id)) {
        const std::wstring value(text);
        ::SetWindowTextW(c, value.c_str());
    }
}

void SetCtrlEnabled(HWND dlg, int id, bool enabled) {
    if (HWND c = ::GetDlgItem(dlg, id)) {
        ::EnableWindow(c, enabled ? TRUE : FALSE);
    }
}

BOOL CALLBACK UlmApplyFontProc(HWND child, LPARAM font) {
    ::SendMessageW(child, WM_SETFONT, font, TRUE);
    return TRUE;
}

// 261227 FR-W4-3: recreate the shell font from its borrowed creation metrics,
// then broadcast that face before any MapDialogRect call.
void UlmRefreshDialogFont(HWND dlg, ManagerDialogState* st, UINT dpi) {
    if (st == nullptr || dpi < 96) return;
    if (st->original_font == nullptr) {
        st->original_font = reinterpret_cast<HFONT>(
            ::SendMessageW(dlg, WM_GETFONT, 0, 0));
        st->creation_dpi = dpi;
    }
    if (st->dialog_font != nullptr && st->dpi == dpi) return;
    LOGFONTW lf{};
    if (st->original_font == nullptr ||
        ::GetObjectW(st->original_font, sizeof(lf), &lf) == 0) return;
    lf.lfHeight = ::MulDiv(lf.lfHeight, static_cast<int>(dpi),
                           static_cast<int>(st->creation_dpi));
    HFONT scaled = ::CreateFontIndirectW(&lf);
    if (scaled == nullptr) return;
    HFONT previous = st->dialog_font;
    st->dialog_font = scaled;
    st->dpi = dpi;
    ::SendMessageW(dlg, WM_SETFONT, reinterpret_cast<WPARAM>(scaled), TRUE);
    ::EnumChildWindows(dlg, UlmApplyFontProc, reinterpret_cast<LPARAM>(scaled));
    ::SetWindowPos(dlg, nullptr, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                       SWP_FRAMECHANGED);
    if (previous != nullptr) ::DeleteObject(previous);
}

// 261227 4E: manager-specific copy stays local to the assigned surface. Korean
// is authored; other locales use the English fallback until an i18n slot lands.
// 261227 5E (RW4-2 i18n): no new StringIds here (unit 5B owns the tail append,
// and the p9b3 U4b (e) whitelist pins the exact id set in this module), so the
// manager toasts keep this local copy; the override toast below reuses the
// landed UserLangOverrideActive id, the 89-locale UserLangAddTitle heading the
// empty state, and the landed close/delete/add ids already wired here.
std::wstring ManagerCopy(const wchar_t* ko, const wchar_t* en) {
    return I18n::GetCurrentLocale() == UiLocale::Korean ? ko : en;
}

ui::dialogchrome::StatusPillKind PillKindForRow(
    const UserLanguageManagerRow& row) {
    if (!row.badge_shown) return ui::dialogchrome::StatusPillKind::Neutral;
    if (row.in_flight) return ui::dialogchrome::StatusPillKind::Warning;
    if (row.override_active) return ui::dialogchrome::StatusPillKind::Neutral;
    return row.badge_id == StringId::UserLangProbeSupported
               ? ui::dialogchrome::StatusPillKind::Ready
               : ui::dialogchrome::StatusPillKind::Danger;
}

// 261227 4E: native STATIC remains accessible; only its pixels are themed.
constexpr UINT_PTR kSubclassStatusPill = 0x4E01;
LRESULT CALLBACK StatusPillPainterProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                        UINT_PTR sub, DWORD_PTR ref) {
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, StatusPillPainterProc, sub);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg != WM_PAINT && msg != WM_ERASEBKGND && msg != WM_PRINTCLIENT) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    ui::dialogchrome::DialogChromeState& state = ui::dialogchrome::EnsureState(hwnd);
    if (!state.resources.Acquire(state.tokens, state.dpi)) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    HDC dc = nullptr;
    PAINTSTRUCT ps{};
    if (msg == WM_PAINT) dc = ::BeginPaint(hwnd, &ps);
    else if (msg == WM_PRINTCLIENT) dc = reinterpret_cast<HDC>(wp);
    else dc = reinterpret_cast<HDC>(wp);
    if (dc == nullptr) return ::DefSubclassProc(hwnd, msg, wp, lp);
    if (HBRUSH brush = state.resources.Brush(state.plate_rgb)) {
        ::FillRect(dc, &rc, brush);
    }
    wchar_t text[512] = {};
    ::GetWindowTextW(hwnd, text, 511);
    RECT pill = rc;
    ::InflateRect(&pill, -1, -1);
    ui::dialogchrome::DrawStatusPill(
        dc, pill, static_cast<ui::dialogchrome::StatusPillKind>(ref), text,
        state.tokens, state.dpi);
    if (msg == WM_PAINT) ::EndPaint(hwnd, &ps);
    return msg == WM_ERASEBKGND ? 1 : 0;
}

void SetStatusPillKind(HWND dlg, int id,
                       ui::dialogchrome::StatusPillKind kind) {
    if (HWND c = ::GetDlgItem(dlg, id)) {
        ::SetWindowSubclass(c, StatusPillPainterProc, kSubclassStatusPill,
                            static_cast<DWORD_PTR>(kind));
        ::InvalidateRect(c, nullptr, TRUE);
    }
}

std::wstring ManagerExplanation(const ManagerDialogState* st) {
    if (!st->writes_allowed) {
        return ManagerCopy(
            L"새 버전의 언어 설정이 저장되어 있어 변경할 수 없습니다.",
            L"This config contains newer language settings. Changes are unavailable.");
    }
    if (st->rows.size() >= static_cast<std::size_t>(kMaxUserLanguages)) {
        return ManagerCopy(
            L"언어 등록 한도에 도달했습니다. 언어를 삭제한 뒤 추가하세요.",
            L"Language limit reached. Remove a language before adding another.");
    }
    if (!st->rows.empty() && !st->rows.front().engine_judges) {
        return ManagerCopy(
            L"이 엔진은 언어 지원 여부를 자동으로 검사하지 않습니다.",
            L"This engine does not test language support automatically.");
    }
    return {};
}

void RefreshInlineStatus(HWND dlg, ManagerDialogState* st) {
    const bool toast_active = !st->toast_text.empty() &&
                              ::GetTickCount64() < st->toast_deadline;
    const std::wstring& text = toast_active ? st->toast_text : st->notice_text;
    const ui::dialogchrome::StatusPillKind kind =
        toast_active ? st->toast_kind : st->notice_kind;
    SetCtrlText(dlg, kIdNotice, text);
    if (HWND notice = ::GetDlgItem(dlg, kIdNotice)) {
        ::ShowWindow(notice, text.empty() ? SW_HIDE : SW_SHOW);
    }
    if (st->painters_installed) SetStatusPillKind(dlg, kIdNotice, kind);
}

void StopStatusToast(HWND dlg, ManagerDialogState* st);

void ShowStatusToast(HWND dlg, ManagerDialogState* st, std::wstring text,
                     ui::dialogchrome::StatusPillKind kind) {
    if (text.empty()) {
        StopStatusToast(dlg, st);
        return;
    }
    st->toast_text = std::move(text);
    st->toast_kind = kind;
    st->toast_deadline = ::GetTickCount64() + 2600;
    if (st->toast_timer == 0) {
        st->toast_timer = ::SetTimer(dlg, kStatusTimerId, 120, nullptr);
    }
    RefreshInlineStatus(dlg, st);
}

void StopStatusToast(HWND dlg, ManagerDialogState* st) {
    if (st->toast_timer != 0) {
        ::KillTimer(dlg, st->toast_timer);
        st->toast_timer = 0;
    }
    st->toast_text.clear();
    st->toast_deadline = 0;
    if (::IsWindow(dlg)) RefreshInlineStatus(dlg, st);
}

void UpdateManagerNotice(HWND dlg, ManagerDialogState* st) {
    st->notice_text = ManagerExplanation(st);
    if (!st->writes_allowed) {
        st->notice_kind = ui::dialogchrome::StatusPillKind::Warning;
    } else if (st->rows.size() >=
               static_cast<std::size_t>(kMaxUserLanguages)) {
        st->notice_kind = ui::dialogchrome::StatusPillKind::Warning;
    } else if (!st->rows.empty() && !st->rows.front().engine_judges) {
        st->notice_kind = ui::dialogchrome::StatusPillKind::Neutral;
    } else {
        st->notice_kind = ui::dialogchrome::StatusPillKind::Neutral;
    }
    RefreshInlineStatus(dlg, st);
}

// V10F UX-4: one runtime push button in a DLU rect (MapDialogRect first -
// CreateWindowExW takes pixels) that adopts the dialog font.
HWND EnsureRuntimeButton(HWND dlg, WORD id, const RECT& dlu_rect,
                         std::wstring_view caption) {
    if (HWND existing = ::GetDlgItem(dlg, id)) {
        return existing;
    }
    RECT rc = dlu_rect;
    ::MapDialogRect(dlg, &rc);
    HWND button = ::CreateWindowExW(
        0, L"BUTTON", nullptr, WS_CHILD | WS_VISIBLE | WS_TABSTOP, rc.left,
        rc.top, rc.right - rc.left, rc.bottom - rc.top, dlg,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        ::GetModuleHandleW(nullptr), nullptr);
    if (button == nullptr) {
        return nullptr;
    }
    if (HFONT font = reinterpret_cast<HFONT>(
            ::SendMessageW(dlg, WM_GETFONT, 0, 0))) {
        ::SendMessageW(button, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    const std::wstring text(caption);
    ::SetWindowTextW(button, text.c_str());
    return button;
}

// V10F UX-4: the [추가…] / [삭제] pair. The captions are the landed gguf-manager
// add/delete labels (no new StringId): adding reuses U2's dialog, deleting reuses
// AppConfig::RemoveUserLanguage.
// 261227 P2-10: the add caption is the landed P9b-1 UserLangAdd copy ("추가" /
// "Add"). The pre-fix caption was the GGUF manager's file-picker label
// (StringId::GgufManagerAddFile, "파일에서 추가…" / "Add from file…"), which is
// wrong here: this verb opens U2's name-entry dialog, not a file picker. No new
// StringId is invented.
void CreateCrudButtons(HWND dlg) {
    // 261227 4E: the frozen ten-item template stays intact; the inline status
    // surface is created at runtime and included in the DPI relayout.
    RECT notice_rc{8, 180, 412, 204};
    ::MapDialogRect(dlg, &notice_rc);
    HWND notice = ::CreateWindowExW(
        0, L"STATIC", nullptr, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
        notice_rc.left, notice_rc.top, notice_rc.right - notice_rc.left,
        notice_rc.bottom - notice_rc.top, dlg,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdNotice)),
        ::GetModuleHandleW(nullptr), nullptr);
    if (notice != nullptr) {
        if (HFONT font = reinterpret_cast<HFONT>(
                ::SendMessageW(dlg, WM_GETFONT, 0, 0))) {
            ::SendMessageW(notice, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        }
    }
    HWND add = EnsureRuntimeButton(dlg, kIdAdd, kAddButtonRectDlu,
                                   I18n::Get(StringId::UserLangAdd));
    HWND del = EnsureRuntimeButton(dlg, kIdDelete, kDeleteButtonRectDlu,
                                   I18n::Get(StringId::GgufManagerDelete));
    if (add == nullptr || del == nullptr || notice == nullptr) {
        DIAG_F("UI/UserLanguageManager/012: CRUD button creation failed "
               "(add=%p delete=%p notice=%p)\n",
               static_cast<void*>(add), static_cast<void*>(del),
               static_cast<void*>(notice));
    }
}

// 261128_0001 (remaining-dialog chrome): shared fail-soft dark dialog chrome.
// The manager modal owns ONE brush holder released on WM_DESTROY; the add
// dialog it nests (user_language_dialog) has its own holder in its own TU, so a
// nested destroy never resets this set.
// ThemeTokens carry 0xRRGGBB; GDI wants 0xBBGGRR.
COLORREF UlmGdiColor(UINT32 rgb) {
    return static_cast<COLORREF>(((rgb & 0xFF0000) >> 16) |
                                 (rgb & 0x00FF00) |
                                 ((rgb & 0x0000FF) << 16));
}

ui::chrome::DarkDialogBrushes& UlmDarkBrushes() {
    static ui::chrome::DarkDialogBrushes brushes;
    return brushes;
}

// 261227 4E: runtime layout preserves the frozen template bytes while making
// room for a full-width inline status row above the selected verdict.
void MoveDluItem(HWND dlg, WORD id, const RECT& dlu) {
    if (HWND c = ::GetDlgItem(dlg, id)) {
        RECT rc = dlu;
        ::MapDialogRect(dlg, &rc);
        ::SetWindowPos(c, nullptr, rc.left, rc.top, rc.right - rc.left,
                       rc.bottom - rc.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

// 261228 FINAL-P0-04: resolve DPI-aware frame sizing at runtime so older
// Windows 10 builds retain the system-DPI AdjustWindowRectEx fallback.
void AdjustWindowRectExDpi(RECT* rc, DWORD style, BOOL menu, DWORD exstyle,
                           UINT dpi) {
    using AdjustWindowRectExForDpiFn =
        BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static const AdjustWindowRectExForDpiFn fn =
        []() -> AdjustWindowRectExForDpiFn {
        HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
        if (user32 == nullptr) return nullptr;
        return reinterpret_cast<AdjustWindowRectExForDpiFn>(
            ::GetProcAddress(user32, "AdjustWindowRectExForDpi"));
    }();
    if (rc != nullptr && fn != nullptr &&
        fn(rc, style, menu, exstyle, dpi) != FALSE) {
        return;
    }
    if (rc != nullptr) {
        ::AdjustWindowRectEx(rc, style, menu, exstyle);
    }
}

void ResizeManagerDialog(HWND dlg) {
    RECT dialog_rc{0, 0, kDialogWidthDlu, kRuntimeDialogHeightDlu};
    ::MapDialogRect(dlg, &dialog_rc);
    const DWORD style = static_cast<DWORD>(::GetWindowLongPtrW(dlg, GWL_STYLE));
    const DWORD exstyle =
        static_cast<DWORD>(::GetWindowLongPtrW(dlg, GWL_EXSTYLE));
    AdjustWindowRectExDpi(&dialog_rc, style, FALSE, exstyle,
                          ui::dialogchrome::DpiOfWindow(dlg));
    ::SetWindowPos(dlg, nullptr, 0, 0, dialog_rc.right - dialog_rc.left,
                    dialog_rc.bottom - dialog_rc.top,
                    SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void RelayoutManagerDialog(HWND dlg, int cx, int cy, UINT dpi) {
    (void)cx;
    (void)cy;
    auto* st = reinterpret_cast<ManagerDialogState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    UlmRefreshDialogFont(dlg, st, dpi);
    MoveDluItem(dlg, kIdList, {8, 6, 412, 176});
    MoveDluItem(dlg, kIdNotice, {8, 180, 412, 204});
    MoveDluItem(dlg, kIdBadge, {8, 208, 412, 224});
    MoveDluItem(dlg, kIdEvidenceLabel, {8, 228, 72, 240});
    MoveDluItem(dlg, kIdEvidence, {76, 228, 412, 256});
    MoveDluItem(dlg, kIdRetest, {8, 260, 100, 274});
    MoveDluItem(dlg, kIdOverrideSupported, {104, 260, 236, 274});
    MoveDluItem(dlg, kIdOverrideUnsupported, {240, 260, 372, 274});
    MoveDluItem(dlg, kIdOverrideMarker, {8, 280, 240, 292});
    MoveDluItem(dlg, kIdDisclaimer, {8, 298, 412, 308});
    MoveDluItem(dlg, kIdAdd, {8, 316, 98, 330});
    MoveDluItem(dlg, kIdDelete, {104, 316, 194, 330});
    MoveDluItem(dlg, IDCANCEL, {348, 316, 412, 330});
    if (HWND list = ::GetDlgItem(dlg, kIdList)) {
        // 261228 FINAL-P1-13: LB_SETITEMHEIGHT is (index, height) — the
        // height goes in lParam with the index in wParam; the swapped order
        // always failed with LB_ERR and left the rows at the default 16px.
        ::SendMessageW(list, LB_SETITEMHEIGHT, 0,
                       static_cast<LPARAM>(ui::dialogchrome::ScaleDip(
                           kManagerRowHeightDip, dpi)));
        ::InvalidateRect(list, nullptr, TRUE);
    }
}

void UlmRunDpiFallbackRelayout(HWND dlg, UINT dpi) {
    const auto kit = ui::dialogchrome::StateMap().find(dlg);
    if (!ui::chrome::ShouldUseSystemHighContrastColors() &&
        kit != ui::dialogchrome::StateMap().end() && kit->second.installed) {
        return; // the kit already ran the one normal relayout entry
    }
    auto* st = reinterpret_cast<ManagerDialogState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    UlmRefreshDialogFont(dlg, st, dpi);
    ResizeManagerDialog(dlg);
    RECT rc{};
    ::GetClientRect(dlg, &rc);
    if (ui::dialogchrome::RelayoutMap().find(dlg) ==
        ui::dialogchrome::RelayoutMap().end()) {
        RelayoutManagerDialog(dlg, static_cast<int>(rc.right),
                              static_cast<int>(rc.bottom), dpi);
        return;
    }
    ui::dialogchrome::RunRelayoutHook(
        dlg, static_cast<int>(rc.right), static_cast<int>(rc.bottom), dpi);
}

void ClampManagerOrigin(HWND dlg) {
    RECT frame{};
    if (::GetWindowRect(dlg, &frame) == FALSE) return;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    const HMONITOR monitor = ::MonitorFromWindow(dlg, MONITOR_DEFAULTTONEAREST);
    if (monitor == nullptr || ::GetMonitorInfoW(monitor, &mi) == FALSE) return;
    const int margin = ui::dialogchrome::ScaleDip(
        8, ui::dialogchrome::DpiOfWindow(dlg));
    const POINT clamped = ui::dialogchrome::ClampOriginToWorkArea(
        frame.left, frame.top, frame.right - frame.left,
        frame.bottom - frame.top, margin, mi.rcWork);
    if (clamped.x != frame.left || clamped.y != frame.top) {
        ::SetWindowPos(dlg, nullptr, clamped.x, clamped.y, 0, 0,
                       SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
    }
}

int ManagerListIndexAtPoint(HWND list, POINT pt) {
    const int count = static_cast<int>(::SendMessageW(list, LB_GETCOUNT, 0, 0));
    for (int i = 0; i < count; ++i) {
        RECT rc{};
        if (::SendMessageW(list, LB_GETITEMRECT, static_cast<WPARAM>(i),
                           reinterpret_cast<LPARAM>(&rc)) != FALSE &&
            ::PtInRect(&rc, pt)) {
            return i;
        }
    }
    return -1;
}

bool PaintManagerList(HWND list, HDC out) {
    ui::dialogchrome::ControlPaintScope scope(out);
    if (!scope.Begin(list)) return false;
    ui::dialogchrome::ChromePaint& p = scope.paint;
    const ui::ThemeTokens& t = *p.t;
    auto* st = reinterpret_cast<ManagerDialogState*>(
        ::GetWindowLongPtrW(::GetParent(list), GWLP_USERDATA));
    const int count = static_cast<int>(::SendMessageW(list, LB_GETCOUNT, 0, 0));
    const int selected = static_cast<int>(::SendMessageW(list, LB_GETCURSEL, 0, 0));
    const int gap = ui::dialogchrome::ScaleDip(8, p.dpi);
    const int row_height = ui::dialogchrome::ScaleDip(kManagerRowHeightDip, p.dpi);

    struct TextRow {
        RECT row{};
        RECT pill{};
        RECT label{};
        std::wstring pill_text;
        const UserLanguageManagerRow* item = nullptr;
        int index = -1;
        bool selected = false;
        bool rtl = false;
    };
    std::vector<TextRow> text_rows;
    const int top = count > 0 ? static_cast<int>(::SendMessageW(list, LB_GETTOPINDEX, 0, 0)) : 0;
    for (int i = top; i < count; ++i) {
        TextRow rendered;
        if (::SendMessageW(list, LB_GETITEMRECT, static_cast<WPARAM>(i),
                           reinterpret_cast<LPARAM>(&rendered.row)) == FALSE) {
            continue;
        }
        if (rendered.row.bottom <= 0 || rendered.row.top >= p.client.bottom) break;
        const LPARAM data = ::SendMessageW(list, LB_GETITEMDATA,
                                           static_cast<WPARAM>(i), 0);
        if (st == nullptr || data < 0 ||
            static_cast<std::size_t>(data) >= st->rows.size()) {
            continue;
        }
        rendered.item = &st->rows[static_cast<std::size_t>(data)];
        rendered.index = i;
        rendered.selected = i == selected;
        rendered.rtl = ui::dialogchrome::IsRtl(list);
        rendered.pill_text = rendered.item->override_active
                                 ? I18n::Get(StringId::UserLangOverrideActive)
                                 : rendered.item->badge_text;
        rendered.label = rendered.row;
        int pill_width = 0;
        if (rendered.item->badge_shown && p.res->ui_font() != nullptr) {
            HGDIOBJ old_font = ::SelectObject(p.dc, p.res->ui_font());
            SIZE measured{};
            if (::GetTextExtentPoint32W(
                    p.dc, rendered.pill_text.c_str(),
                    static_cast<int>(rendered.pill_text.size()), &measured)) {
                pill_width = measured.cx + ui::dialogchrome::ScaleDip(16, p.dpi);
            }
            if (old_font != nullptr) ::SelectObject(p.dc, old_font);
        }
        const int max_pill = (rendered.row.right - rendered.row.left) / 2;
        if (pill_width > max_pill) pill_width = max_pill;
        if (pill_width > 0) {
            rendered.pill.top = rendered.row.top +
                (row_height - ui::dialogchrome::ScaleDip(22, p.dpi)) / 2;
            rendered.pill.bottom = rendered.pill.top +
                                   ui::dialogchrome::ScaleDip(22, p.dpi);
            if (rendered.rtl) {
                rendered.pill.left = rendered.row.left + gap;
                rendered.pill.right = rendered.pill.left + pill_width;
                rendered.label.left = rendered.pill.right + gap;
            } else {
                rendered.pill.right = rendered.row.right - gap;
                rendered.pill.left = rendered.pill.right - pill_width;
                rendered.label.right = rendered.pill.left - gap;
            }
        } else {
            ::InflateRect(&rendered.label, -gap, 0);
        }
        text_rows.push_back(rendered);
    }

    p.FillRectRgb(p.client, t.surface_card);
    if (count > 0) {
        for (const TextRow& rendered : text_rows) {
            const bool is_hover = st != nullptr && rendered.index == st->hover_index;
            const UINT32 fill = rendered.selected ? t.accent_subtle
                                                  : (is_hover ? t.surface_hover
                                                              : t.surface_card);
            p.FillRectRgb(rendered.row, fill);
        }
    }
    p.BeginDraw();
    if (count <= 0) {
        RECT panel{p.client.left + gap, p.client.top + gap,
                   p.client.right - gap, p.client.bottom - gap};
        p.FillRound(panel, ui::dialogchrome::ScaleDip(8, p.dpi),
                    t.surface_elevated);
        p.StrokeRound(panel, ui::dialogchrome::ScaleDip(8, p.dpi),
                      t.border_subtle, 1);
        const int dot = ui::dialogchrome::ScaleDip(14, p.dpi);
        RECT glyph{(panel.left + panel.right) / 2 - dot,
                   panel.top + ui::dialogchrome::ScaleDip(24, p.dpi),
                   (panel.left + panel.right) / 2 + dot,
                   panel.top + ui::dialogchrome::ScaleDip(24, p.dpi) + dot * 2};
        p.FillEllipse(glyph, t.accent_subtle);
        p.Line((glyph.left + glyph.right) / 2 - dot / 2,
               (glyph.top + glyph.bottom) / 2,
               (glyph.left + glyph.right) / 2 + dot / 2,
               (glyph.top + glyph.bottom) / 2, t.accent_primary,
               ui::dialogchrome::ScaleDip(2, p.dpi));
        p.Line((glyph.left + glyph.right) / 2,
               (glyph.top + glyph.bottom) / 2 - dot / 2,
               (glyph.left + glyph.right) / 2,
               (glyph.top + glyph.bottom) / 2 + dot / 2, t.accent_primary,
               ui::dialogchrome::ScaleDip(2, p.dpi));
    } else {
        for (const TextRow& rendered : text_rows) {
            if (rendered.selected) {
                const int accent_width = ui::dialogchrome::ScaleDip(3, p.dpi);
                RECT accent = rendered.rtl
                                  ? RECT{rendered.row.right - accent_width,
                                         rendered.row.top, rendered.row.right,
                                         rendered.row.bottom}
                                  : RECT{rendered.row.left, rendered.row.top,
                                         rendered.row.left + accent_width,
                                         rendered.row.bottom};
                p.FillRound(accent, 0, t.accent_primary);
            }
        }
    }
    if (::GetFocus() == list && !ui::dialogchrome::FocusVisualHidden(list)) {
        p.StrokeRound(p.client, 0, t.focus_ring,
                      ui::dialogchrome::ScaleDip(1, p.dpi));
    }
    p.EndDraw();
    for (const TextRow& rendered : text_rows) {
        if (rendered.pill.right > rendered.pill.left) {
            ui::dialogchrome::DrawStatusPill(
                p.dc, rendered.pill, PillKindForRow(*rendered.item),
                rendered.pill_text.c_str(), t, p.dpi);
        }
        p.Text(rendered.item->label.c_str(), rendered.label,
               rendered.selected ? t.text_primary : t.text_secondary,
               DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX |
                   (rendered.rtl ? DT_RIGHT | DT_RTLREADING : DT_LEFT));
    }
    if (count <= 0) {
        RECT text{p.client.left + gap * 2, p.client.top + row_height * 2,
                  p.client.right - gap * 2, p.client.bottom - gap};
        p.Text(I18n::Get(StringId::UserLangAddTitle).c_str(), text,
               t.text_primary, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
        RECT body = text;
        body.top += ui::dialogchrome::ScaleDip(24, p.dpi);
        p.Text(ManagerCopy(L"등록된 언어가 없습니다. 추가를 눌러 내 언어를 등록하세요.",
                           L"No languages added yet. Select Add to register a language.")
                   .c_str(),
               body, t.text_secondary,
               DT_WORDBREAK | DT_CENTER | DT_TOP | DT_NOPREFIX);
    }
    return true;
}

constexpr UINT_PTR kSubclassManagerList = 0x4E02;
LRESULT CALLBACK ManagerListPainterProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                        UINT_PTR sub, DWORD_PTR /*ref*/) {
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, ManagerListPainterProc, sub);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    switch (msg) {
    case WM_ERASEBKGND: {
        ui::dialogchrome::DialogChromeState& state =
            ui::dialogchrome::EnsureState(hwnd);
        if (!state.resources.Acquire(state.tokens, state.dpi)) break;
        RECT rc{};
        ::GetClientRect(hwnd, &rc);
        if (HBRUSH brush = state.resources.Brush(state.tokens.surface_card)) {
            ::FillRect(reinterpret_cast<HDC>(wp), &rc, brush);
            return 1;
        }
        break;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = ::BeginPaint(hwnd, &ps);
        const bool painted = PaintManagerList(hwnd, dc);
        ::EndPaint(hwnd, &ps);
        if (painted) return 0;
        break;
    }
    case WM_PRINTCLIENT:
        if (PaintManagerList(hwnd, reinterpret_cast<HDC>(wp))) return 0;
        break;
    case WM_MOUSEMOVE: {
        auto* st = reinterpret_cast<ManagerDialogState*>(
            ::GetWindowLongPtrW(::GetParent(hwnd), GWLP_USERDATA));
        if (st != nullptr) {
            POINT pt{static_cast<int>(static_cast<short>(LOWORD(lp))),
                     static_cast<int>(static_cast<short>(HIWORD(lp)))};
            const int index = ManagerListIndexAtPoint(hwnd, pt);
            if (index != st->hover_index) {
                st->hover_index = index;
                ::InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        ui::dialogchrome::TrackHover(hwnd);
        break;
    }
    case WM_MOUSELEAVE: {
        auto* st = reinterpret_cast<ManagerDialogState*>(
            ::GetWindowLongPtrW(::GetParent(hwnd), GWLP_USERDATA));
        if (st != nullptr && st->hover_index != -1) {
            st->hover_index = -1;
            ::InvalidateRect(hwnd, nullptr, FALSE);
        }
        break;
    }
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_ENABLE:
        ::InvalidateRect(hwnd, nullptr, FALSE);
        break;
    default:
        break;
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

void SyncSelection(HWND dlg, ManagerDialogState* st);

void InstallManagerPainters(HWND dlg, ManagerDialogState* st) {
    if (ui::chrome::ShouldUseSystemHighContrastColors()) return;
    if (HWND list = ::GetDlgItem(dlg, kIdList)) {
        ::SetWindowSubclass(list, ManagerListPainterProc, kSubclassManagerList, 0);
    }
    if (HWND add = ::GetDlgItem(dlg, kIdAdd)) {
        ui::dialogchrome::SubclassPushButton(
            add, ui::dialogchrome::PushKind::Primary);
    }
    if (HWND del = ::GetDlgItem(dlg, kIdDelete)) {
        ui::dialogchrome::SubclassPushButton(
            del, ui::dialogchrome::PushKind::Danger);
    }
    const WORD button_ids[] = {kIdRetest, kIdOverrideSupported,
                               kIdOverrideUnsupported, IDCANCEL};
    for (WORD id : button_ids) {
        if (HWND button = ::GetDlgItem(dlg, id)) {
            ui::dialogchrome::SubclassPushButton(
                button, ui::dialogchrome::PushKind::Normal);
        }
    }
    if (HWND marker = ::GetDlgItem(dlg, kIdOverrideMarker)) {
        ui::dialogchrome::SubclassToggle(
            marker, ui::dialogchrome::ToggleKind::Checkbox);
    }
    st->painters_installed = true;
    RefreshInlineStatus(dlg, st);
    SyncSelection(dlg, st);
}

// Applied at the END of WM_INITDIALOG, after CreateCrudButtons: every runtime
// control exists before the shared kit walks the tree.
void ApplyUlmChrome(HWND dlg) {
    auto* st = reinterpret_cast<ManagerDialogState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    const UINT dpi = ui::dialogchrome::DpiOfWindow(dlg);
    ResizeManagerDialog(dlg);
    RelayoutManagerDialog(dlg, 0, 0, dpi);
    ClampManagerOrigin(dlg);
    if (ui::chrome::ShouldUseSystemHighContrastColors()) return;
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    if (ui::dialogchrome::ApplyDialogChrome(
            dlg, t, t.chrome.dwm_corner_preference)) {
        if (st != nullptr) {
            ui::dialogchrome::SetDialogRelayoutHook(dlg, RelayoutManagerDialog);
            InstallManagerPainters(dlg, st);
        }
        return;
    }
    // 261227 4E: retain the historical fail-soft path when the shared kit cannot
    // allocate its resources; normal startup always takes the kit branch above.
    UlmDarkBrushes().SetColors(UlmGdiColor(t.surface_card),
                               UlmGdiColor(t.surface_elevated),
                               UlmGdiColor(t.text_primary),
                               UlmGdiColor(t.text_secondary));
    ui::chrome::ApplyDialogDarkChrome(dlg, UlmGdiColor(t.surface_canvas),
                                      UlmGdiColor(t.border_outer));
    ui::chrome::ApplyDarkExplorerThemeTree(dlg);
    if (st != nullptr) InstallManagerPainters(dlg, st);
}

// The selected row (index through LB_SETITEMDATA, so a sort/refresh can never
// desynchronise the list from the vector - the gguf manager's SelectedUserIndex
// idiom). nullptr when nothing is selected.
const UserLanguageManagerRow* SelectedRow(HWND dlg, const ManagerDialogState* st) {
    HWND list = ::GetDlgItem(dlg, kIdList);
    if (!list) return nullptr;
    const int sel = static_cast<int>(::SendMessageW(list, LB_GETCURSEL, 0, 0));
    if (sel < 0) return nullptr;
    const LPARAM data =
        ::SendMessageW(list, LB_GETITEMDATA, static_cast<WPARAM>(sel), 0);
    if (data < 0 || static_cast<std::size_t>(data) >= st->rows.size()) {
        return nullptr;
    }
    return &st->rows[static_cast<std::size_t>(data)];
}

// Paints the detail area + the action gates from the current selection. Called
// after every rebuild and on LBN_SELCHANGE, so the buttons are never enabled for
// a row the user is not looking at.
void SyncSelection(HWND dlg, ManagerDialogState* st) {
    const UserLanguageManagerRow* row = SelectedRow(dlg, st);
    SetCtrlText(dlg, kIdBadge, row ? row->badge_text : std::wstring());
    if (HWND badge = ::GetDlgItem(dlg, kIdBadge)) {
        ::ShowWindow(badge, row != nullptr && row->badge_shown ? SW_SHOW : SW_HIDE);
    }
    if (st->painters_installed) {
        SetStatusPillKind(dlg, kIdBadge,
                          row ? PillKindForRow(*row)
                              : ui::dialogchrome::StatusPillKind::Neutral);
    }
    // 261227 P2-10: kIdEvidence sits to the RIGHT of the kIdEvidenceLabel
    // static, which already carries the localized "Evidence" caption, so this
    // cell takes the VERBATIM evidence only. The composed evidence_line (label
    // + ": " + evidence) belongs to single-cell layouts; here it rendered the
    // label twice, "Evidence  Evidence: nonempty=1 ...".
    SetCtrlText(dlg, kIdEvidence, row ? row->evidence : std::wstring());
    SetCtrlText(dlg, kIdEvidenceLabel,
                I18n::Get(StringId::UserLangProbeEvidenceLabel));

    // 다시 시험 needs a runner: the service is the only caller of the engine.
    SetCtrlEnabled(dlg, kIdRetest, row != nullptr && st->service != nullptr &&
                                       row->retest_enabled);
    SetCtrlEnabled(dlg, kIdOverrideSupported,
                   row != nullptr && row->override_supported_enabled);
    SetCtrlEnabled(dlg, kIdOverrideUnsupported,
                   row != nullptr && row->override_unsupported_enabled);
    // The marker checkbox carries the UserLangOverrideActive copy AND the clear
    // affordance: it reads checked exactly while an override is set, and it is
    // clickable only then (unchecking = ClearUserLanguageProbeOverrideFor).
    // CheckDlgButton keeps the visual state mirroring the CONFIG, never the
    // click, so a refused clear springs back instead of lying.
    if (HWND marker = ::GetDlgItem(dlg, kIdOverrideMarker)) {
        ::CheckDlgButton(dlg, kIdOverrideMarker,
                         (row != nullptr && row->override_active) ? BST_CHECKED
                                                                  : BST_UNCHECKED);
        ::EnableWindow(marker, (row != nullptr && row->clear_override_enabled) ? TRUE
                                                                             : FALSE);
    }
    // V10F UX-4: [추가…] follows the same carrier write gate as every verb, and
    // [삭제] additionally needs a resolvable selection (PlanUserLanguageRemoval
    // is the ONE guard, so the button can never delete a row the user is not
    // looking at).
    // 261227 4E: capacity is explained inline and Add cannot open a refused loop.
    SetCtrlEnabled(dlg, kIdAdd, st->writes_allowed &&
                                       st->rows.size() <
                                           static_cast<std::size_t>(kMaxUserLanguages));
    bool delete_enabled = false;
    if (st->config != nullptr) {
        const settings_hub::UserLanguageRemovalPlan removal =
            settings_hub::PlanUserLanguageRemoval(
                st->config->user_languages,
                row ? row->stored_name : std::string(), st->writes_allowed);
        delete_enabled = removal.enabled;
    }
    SetCtrlEnabled(dlg, kIdDelete, delete_enabled);
    st->selected_name = row ? row->stored_name : std::string();
    UpdateManagerNotice(dlg, st);
    if (HWND list = ::GetDlgItem(dlg, kIdList)) {
        ::InvalidateRect(list, nullptr, FALSE);
    }
}

// Rebuilds the list from the LIVE config (GUI-thread read, config.hpp:999-1003),
// then re-selects the previously selected entry by STORED NAME - indices shift
// when an entry is removed elsewhere, names do not.
void RefreshRows(HWND dlg, ManagerDialogState* st) {
    if (st->config == nullptr) return;
    st->writes_allowed = !st->config->HasUserLanguagesForwardCompatCarrier();
    st->rows = FoldUserLanguageManagerRows(st->config->user_languages, st->engine,
                                           st->model, st->service,
                                           st->writes_allowed);

    HWND list = ::GetDlgItem(dlg, kIdList);
    if (!list) return;
    ::SendMessageW(list, LB_RESETCONTENT, 0, 0);
    int reselect = -1;
    for (std::size_t i = 0; i < st->rows.size(); ++i) {
        const std::wstring& text = st->rows[i].list_text;
        const int item = static_cast<int>(
            ::SendMessageW(list, LB_ADDSTRING, 0,
                           reinterpret_cast<LPARAM>(text.c_str())));
        ::SendMessageW(list, LB_SETITEMDATA, static_cast<WPARAM>(item),
                       static_cast<LPARAM>(i));
        if (!st->selected_name.empty() &&
            st->rows[i].stored_name == st->selected_name) {
            reselect = static_cast<int>(i);
        }
    }
    if (reselect < 0 && !st->rows.empty()) {
        reselect = 0; // a refresh never leaves the dialog without a selection
    }
    if (reselect >= 0) {
        // LB_SETCURSEL is silent (no LBN_SELCHANGE), so SyncSelection below is
        // the only thing that repaints the detail area after a rebuild.
        ::SendMessageW(list, LB_SETCURSEL, static_cast<WPARAM>(reselect), 0);
    }
    SyncSelection(dlg, st);
}

void StopInFlightPoll(HWND dlg, ManagerDialogState* st) {
    if (st->timer != 0) {
        ::KillTimer(dlg, st->timer);
        st->timer = 0;
    }
}

// Starts (or keeps) the in-flight poll. See the header's recorded-callback note:
// the runner's callback slot belongs to the caller (persist + its own surfaces),
// so this dialog observes the completion instead of registering there.
void StartInFlightPoll(HWND dlg, ManagerDialogState* st) {
    if (st->service == nullptr || st->timer != 0) return;
    st->timer = ::SetTimer(dlg, kInFlightTimerId, kInFlightPollMs, nullptr);
    if (st->timer == 0) {
        DIAG_F("UI/UserLanguageManager/001: in-flight timer unavailable\n");
    }
}

// One poll tick: drain (idempotent - the controller's posted wake-up may already
// have drained the same outcome) so the verdict + the owner's persist callback
// run, repaint whenever anything drained, and stop polling once nothing this
// dialog shows is in flight (V10F RISK-04).
void PollInFlight(HWND dlg, ManagerDialogState* st) {
    if (st->service == nullptr) {
        StopInFlightPoll(dlg, st);
        return;
    }
    const std::size_t drained = st->service->DrainOutcomes();
    bool any_in_flight = false;
    for (const UserLanguageManagerRow& row : st->rows) {
        if (st->service->IsInFlight(row.stored_name, st->engine_id, st->model)) {
            any_in_flight = true;
            break;
        }
    }
    if (drained > 0) {
        // Shape-only: counts and statuses, never a name or a model string.
        DIAG_F("UI/UserLanguageManager/002: probe completions drained=%zu\n", drained);
    }
    // V10F RISK-04 (261122_0002 P2-G): refresh the moment ANY outcome drained
    // (a finished probe's row must flip to its verdict while the other rows
    // are still checking — the old code left it showing 확인 중 until ALL of
    // them finished), and stop the poll timer as soon as nothing is in flight.
    if (!any_in_flight) {
        StopInFlightPoll(dlg, st);
    }
    if (drained > 0) {
        RefreshRows(dlg, st);
    }
}

// 261227 4E: write refusals stay in the dialog and name the actual gate.
std::wstring ManagerWriteRefusal(UserLanguageWriteResult result) {
    if (result == UserLanguageWriteResult::RejectedCapacity) {
        return ManagerCopy(
            L"언어 등록 한도에 도달했습니다. 언어를 삭제한 뒤 다시 시도하세요.",
            L"Language limit reached. Remove a language and try again.");
    }
    if (result == UserLanguageWriteResult::RefusedForwardCompatCarrier) {
        return ManagerCopy(
            L"새 버전의 언어 설정이 저장되어 있어 변경할 수 없습니다.",
            L"This config contains newer language settings. Changes are unavailable.");
    }
    return ManagerCopy(L"변경을 적용하지 못했습니다.",
                       L"The change could not be applied.");
}

// One override-direction application through U1's LOCKED verb. The row refresh
// repaints from config, and the inline toast reports success or the exact gate.
void ApplyOverrideDirection(HWND dlg, ManagerDialogState* st,
                            std::string stored_name, bool supported) {
    // `stored_name` is passed BY VALUE: RefreshRows below replaces st->rows, so a
    // reference to a row would dangle the moment the verb returned.
    const UserLanguageWriteResult result =
        st->config->RecordUserLanguageProbeOverrideFor(
            stored_name, st->engine_id, st->model,
            supported ? UserLanguageProbeStatus::Supported
                      : UserLanguageProbeStatus::Unsupported,
            UserLanguageProbeTimestampNowUtc());
    const UserLanguageManagerActionResult action =
        FoldUserLanguageManagerVerbResult(result);
    if (action.changed) {
        st->any_applied = true;
        // 261227 5E (RW4-2 i18n): the landed UserLangOverrideActive id
        // ("직접 설정함" / "Set by you") already names this state in 89
        // locales; the toast reuses it instead of a KO/EN-only literal.
        ShowStatusToast(dlg, st, I18n::Get(StringId::UserLangOverrideActive),
                        ui::dialogchrome::StatusPillKind::Ready);
    } else {
        ShowStatusToast(dlg, st, ManagerWriteRefusal(result),
                        result == UserLanguageWriteResult::RejectedCapacity
                            ? ui::dialogchrome::StatusPillKind::Warning
                            : ui::dialogchrome::StatusPillKind::Danger);
    }
    // Shape-only: the write result only (no name, no model).
    DIAG_F("UI/UserLanguageManager/003: override direction=%d write=%u\n",
           supported ? 1 : 0, static_cast<unsigned>(result));
    RefreshRows(dlg, st);
}

INT_PTR CALLBACK UserLanguageManagerDialogProc(HWND dlg, UINT msg, WPARAM wp,
                                               LPARAM lp) {
    auto* st = reinterpret_cast<ManagerDialogState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    switch (msg) {
    case WM_INITDIALOG: {
        st = reinterpret_cast<ManagerDialogState*>(lp);
        ::SetWindowLongPtrW(dlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        // Control-creation verification (the openai/engine-host/U2 dialogs'
        // REQ-047 D3 contract): a control that failed to materialize must be
        // separable from a logic bug in a support log.
        if (!::GetDlgItem(dlg, kIdList)) {
            DIAG_F("UI/UserLanguageManager/004: list missing after dialog init\n");
        }
        if (!::GetDlgItem(dlg, kIdBadge) || !::GetDlgItem(dlg, kIdEvidence)) {
            DIAG_F("UI/UserLanguageManager/005: detail rows missing after dialog init\n");
        }
        // 261227 FR-W4-3: initialize the owned shell font before runtime
        // controls are created and measured through MapDialogRect.
        st->creation_dpi = ui::dialogchrome::DpiOfWindow(dlg);
        st->dpi = st->creation_dpi;
        UlmRefreshDialogFont(dlg, st, st->dpi);
        // V10F UX-4: the runtime CRUD row (the template stays byte-identical).
        CreateCrudButtons(dlg);
        RefreshRows(dlg, st);
        if (!st->writes_allowed) {
            // PR9-12 carrier armed: every verb would refuse, so the actions are
            // already greyed by the fold; this line makes the CAUSE greppable.
            DIAG_F("UI/UserLanguageManager/006: forward-compat carrier armed; "
                   "actions disabled\n");
        }
        if (st->service != nullptr) {
            // A probe may already be running when the dialog opens (a first-use
            // trigger fired just before the tray row was picked); poll it so the
            // row shows 확인 중 and flips when the verdict lands.
            for (const UserLanguageManagerRow& row : st->rows) {
                if (st->service->IsInFlight(row.stored_name, st->engine_id,
                                            st->model)) {
                    StartInFlightPoll(dlg, st);
                    break;
                }
            }
        }
        // 261128_0001 (remaining-dialog chrome): applied LAST in
        // WM_INITDIALOG so every control (template + the runtime CRUD row)
        // joins the DarkMode_Explorer tree walk.
        ApplyUlmChrome(dlg);
        return FALSE; // no control needs the initial focus beyond the default
    }
    case WM_COMMAND: {
        const WORD code = HIWORD(wp); // BN_CLICKED / LBN_SELCHANGE / ...
        switch (LOWORD(wp)) {
        case kIdList:
            if (HIWORD(wp) == LBN_SELCHANGE) {
                SyncSelection(dlg, st);
                return TRUE;
            }
            return FALSE;
        case kIdRetest: {
            const UserLanguageManagerRow* row = SelectedRow(dlg, st);
            if (row == nullptr || st->service == nullptr || !row->retest_enabled) {
                return TRUE;
            }
            // Copy the key BY VALUE: RefreshRows replaces st->rows, which would
            // dangle `row`.
            const std::string stored_name = row->stored_name;
            const bool launched = st->service->RequestRetest(st->engine, stored_name);
            const UserLanguageManagerActionResult action =
                FoldUserLanguageManagerRetest(launched);
            DIAG_F("UI/UserLanguageManager/007: retest launched=%d refused=%d\n",
                   launched ? 1 : 0, action.refused ? 1 : 0);
            if (launched) {
                StartInFlightPoll(dlg, st);
                ShowStatusToast(dlg, st, I18n::Get(StringId::UserLangProbeChecking),
                                ui::dialogchrome::StatusPillKind::Warning);
                RefreshRows(dlg, st); // repaints the row as 확인 중
            } else {
                ShowStatusToast(dlg, st,
                                ManagerCopy(L"지원 검사를 다시 시작하지 못했습니다.",
                                            L"The support check could not be restarted."),
                                ui::dialogchrome::StatusPillKind::Danger);
            }
            return TRUE;
        }
        case kIdOverrideSupported:
        case kIdOverrideUnsupported: {
            const UserLanguageManagerRow* row = SelectedRow(dlg, st);
            if (row == nullptr) return TRUE;
            const bool supported = LOWORD(wp) == kIdOverrideSupported;
            const bool allowed = supported ? row->override_supported_enabled
                                           : row->override_unsupported_enabled;
            if (!allowed) return TRUE;
            ApplyOverrideDirection(dlg, st, row->stored_name, supported);
            return TRUE;
        }
        case kIdOverrideMarker: {
            const UserLanguageManagerRow* row = SelectedRow(dlg, st);
            if (row == nullptr || !row->clear_override_enabled) {
                // Not a clearable state: re-sync the visual state from the config
                // (a BS_AUTOCHECKBOX already toggled itself).
                SyncSelection(dlg, st);
                return TRUE;
            }
            const std::string stored_name = row->stored_name;
            const UserLanguageWriteResult result =
                st->config->ClearUserLanguageProbeOverrideFor(
                    stored_name, st->engine_id, st->model);
            const UserLanguageManagerActionResult action =
                FoldUserLanguageManagerVerbResult(result);
            if (action.changed) {
                st->any_applied = true;
                ShowStatusToast(dlg, st,
                                ManagerCopy(L"직접 설정을 해제했습니다.",
                                            L"Manual setting cleared."),
                                ui::dialogchrome::StatusPillKind::Ready);
            } else {
                ShowStatusToast(dlg, st, ManagerWriteRefusal(result),
                                ui::dialogchrome::StatusPillKind::Danger);
            }
            DIAG_F("UI/UserLanguageManager/008: clear override write=%u\n",
                   static_cast<unsigned>(result));
            RefreshRows(dlg, st);
            return TRUE;
        }
        case kIdAdd: {
            // V10F UX-4: [추가…] runs the SAME entry point the tray row uses
            // (U2's ShowUserLanguageDialogEx), on THIS dialog as the owner. U2
            // writes in memory through the locked mutator and performs no file
            // I/O, so the kChanged outcome is what makes the caller persist.
            if (code != BN_CLICKED || !st->writes_allowed || st->config == nullptr ||
                st->rows.size() >= static_cast<std::size_t>(kMaxUserLanguages)) {
                if (code == BN_CLICKED) {
                    ShowStatusToast(dlg, st, ManagerExplanation(st),
                                    ui::dialogchrome::StatusPillKind::Warning);
                }
                return TRUE;
            }
            const UserLanguageDialogOutcome outcome =
                user_language_dialog::ShowUserLanguageDialogEx(dlg, *st->config);
            DIAG_F("UI/UserLanguageManager/013: add dialog outcome=%d\n",
                   static_cast<int>(outcome));
            if (outcome == UserLanguageDialogOutcome::kAdded) {
                st->any_applied = true; // -> kChanged: the caller persists
                ShowStatusToast(dlg, st,
                                ManagerCopy(L"언어를 추가했습니다.",
                                            L"Language added."),
                                ui::dialogchrome::StatusPillKind::Ready);
                RefreshRows(dlg, st);   // the new row appears immediately
            } else if (!st->writes_allowed ||
                       st->rows.size() >=
                           static_cast<std::size_t>(kMaxUserLanguages)) {
                ShowStatusToast(dlg, st, ManagerExplanation(st),
                                ui::dialogchrome::StatusPillKind::Warning);
            }
            return TRUE;
        }
        case kIdDelete: {
            // V10F UX-4: [삭제] through U1's locked verb. The guard resolves the
            // SELECTED row to its index (the rows and the config vector share one
            // order), refuses while the carrier is armed, and never trusts a stale
            // selection after a refusal.
            if (code != BN_CLICKED || st->config == nullptr) {
                return TRUE;
            }
            const UserLanguageManagerRow* row = SelectedRow(dlg, st);
            if (row == nullptr) {
                SyncSelection(dlg, st);
                return TRUE;
            }
            // Copy the key BY VALUE: RefreshRows replaces st->rows, which would
            // dangle `row`.
            const std::string stored_name = row->stored_name;
            const settings_hub::UserLanguageRemovalPlan plan =
                settings_hub::PlanUserLanguageRemoval(st->config->user_languages,
                                                      stored_name,
                                                      st->writes_allowed);
            if (!plan.enabled) {
                DIAG_F("UI/UserLanguageManager/014: delete refused "
                       "(carrier=%d not_found=%d)\n",
                       plan.carrier_blocks ? 1 : 0, plan.not_found ? 1 : 0);
                SyncSelection(dlg, st);
                return TRUE;
            }
            // 261128_0001 R1-22 N3 (fix-r1-remaining): explicit confirmation
            // before the locked removal verb — the GGUF manager's delete-
            // confirm pattern. The ellipsis-labeled [삭제…] finally delivers
            // its promised follow-up step, so a mis-click can no longer drop
            // the row together with its probe cache (re-adding never restores
            // the verdicts). Title reuses AppName (the reset-defaults confirm
            // precedent). Asked ONLY when the removal would really proceed —
            // a refused plan above never raises a dialog.
            if (::MessageBoxW(dlg,
                              I18n::Get(StringId::UserLangDeleteConfirmBody).c_str(),
                              I18n::Get(StringId::AppName).c_str(),
                              MB_YESNO | MB_ICONWARNING) != IDYES) {
                DIAG_F("UI/UserLanguageManager/016: delete declined by the user\n");
                SyncSelection(dlg, st);
                return TRUE;
            }
            const UserLanguageWriteResult result =
                st->config->RemoveUserLanguage(plan.index);
            const UserLanguageManagerActionResult action =
                FoldUserLanguageManagerVerbResult(result);
            if (action.changed) {
                st->any_applied = true;
                ShowStatusToast(dlg, st,
                                ManagerCopy(L"언어를 삭제했습니다.",
                                            L"Language deleted."),
                                ui::dialogchrome::StatusPillKind::Ready);
            } else {
                ShowStatusToast(dlg, st, ManagerWriteRefusal(result),
                                ui::dialogchrome::StatusPillKind::Danger);
            }
            DIAG_F("UI/UserLanguageManager/015: delete write=%u\n",
                   static_cast<unsigned>(result));
            // The removed name can never be re-selected: fall back to row 0.
            st->selected_name.clear();
            RefreshRows(dlg, st);
            return TRUE;
        }
        case IDCANCEL:
            StopInFlightPoll(dlg, st);
            StopStatusToast(dlg, st); // 261227 4E: no toast timer survives close.
            ::EndDialog(dlg, IDCANCEL);
            return TRUE;
        default:
            return FALSE;
        }
        return FALSE;
    }
    case WM_TIMER:
        if (st != nullptr && wp == kInFlightTimerId) {
            PollInFlight(dlg, st);
            return TRUE;
        }
        if (st != nullptr && wp == kStatusTimerId) {
            if (::GetTickCount64() >= st->toast_deadline) {
                StopStatusToast(dlg, st);
            }
            return TRUE;
        }
        return FALSE;
    case WM_SETTINGCHANGE:
        if (wp == SPI_SETHIGHCONTRAST) {
            if (ui::chrome::ShouldUseSystemHighContrastColors()) {
                ui::dialogchrome::RevertDialogThemes(dlg);
            } else {
                const auto kit = ui::dialogchrome::StateMap().find(dlg);
                if (kit == ui::dialogchrome::StateMap().end() ||
                    !kit->second.installed) {
                    ApplyUlmChrome(dlg);
                } else {
                    ui::dialogchrome::ApplyDialogThemesForCurrentAccessibility(dlg);
                    ui::dialogchrome::ApplyCornerPreference(
                        dlg, kit->second.corner_pref);
                }
            }
            ::RedrawWindow(dlg, nullptr, nullptr,
                           RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
        }
        return FALSE;
    case WM_DPICHANGED: {
        // 261227 FR-W4-3: normal chrome owns the single relayout; the fallback
        // also covers High Contrast, where the kit subclass is bypassed.
        UlmRunDpiFallbackRelayout(dlg, HIWORD(wp));
        ClampManagerOrigin(dlg);
        return FALSE;
    }
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        // 261227 4E: the shared kit owns colors after a successful install.
        if (ui::chrome::ShouldUseSystemHighContrastColors()) return FALSE;
        const auto kit = ui::dialogchrome::StateMap().find(dlg);
        if (kit != ui::dialogchrome::StateMap().end() && kit->second.installed) {
            return FALSE;
        }
        // 261128_0001 (remaining-dialog chrome): historical fail-soft brush set.
        HBRUSH brush =
            UlmDarkBrushes().HandleCtlColor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        if (brush == nullptr) {
            return FALSE;
        }
        return reinterpret_cast<INT_PTR>(brush);
    }
    case WM_DESTROY:
        // 261128_0001 (remaining-dialog chrome): release the dark brush set
        // with the window (independent holder; the timer is already stopped
        // by the IDCANCEL/WM_CLOSE arms above).
        if (st != nullptr) {
            StopInFlightPoll(dlg, st);
            if (st->toast_timer != 0) {
                ::KillTimer(dlg, st->toast_timer);
                st->toast_timer = 0;
            }
            st->toast_text.clear();
            st->toast_deadline = 0;
            ui::dialogchrome::SetDialogRelayoutHook(dlg, nullptr);
            if (st->original_font != nullptr) {
                ::SendMessageW(dlg, WM_SETFONT,
                               reinterpret_cast<WPARAM>(st->original_font), FALSE);
            }
            ::EnumChildWindows(dlg, UlmApplyFontProc,
                               reinterpret_cast<LPARAM>(st->original_font));
            if (st->dialog_font != nullptr) ::DeleteObject(st->dialog_font);
            st->dialog_font = nullptr;
        }
        UlmDarkBrushes().Reset();
        return FALSE;
    case WM_CLOSE:
        if (st != nullptr) {
            StopInFlightPoll(dlg, st);
            StopStatusToast(dlg, st);
        }
        ::EndDialog(dlg, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

} // namespace

void BuildUserLanguageManagerTemplate(TemplateBuilder& tb) {
    const DWORD LBL = WS_CHILD | WS_VISIBLE;
    // LBS_NOTIFY is what delivers LBN_SELCHANGE (the only way the detail area
    // learns the selection changed); WS_VSCROLL keeps a 64-entry registry usable.
    const DWORD LIST =
        WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
    const DWORD CHK = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX;
    const WORD STATIC_CLS = 0x0082; // "STATIC"
    const WORD BTN_CLS = 0x0080;    // "BUTTON"
    const WORD LIST_CLS = 0x0083;   // "LISTBOX"

    // The list carries the label + the inline badge; the detail block below it
    // repeats the selected row's full badge and its evidence (the evidence string
    // is ~60 ASCII columns - too wide to sit inside a row next to the label).
    tb.AddItem(LIST, 8, 6, 404, 170, kIdList, LIST_CLS, L"");
    tb.AddItem(LBL, 8, 180, 404, 10, kIdBadge, STATIC_CLS, L"");
    tb.AddItem(LBL, 8, 194, 64, 9, kIdEvidenceLabel, STATIC_CLS,
               I18n::Get(StringId::UserLangProbeEvidenceLabel));
    // Two text lines tall so the evidence wraps instead of clipping.
    tb.AddItem(LBL, 76, 194, 336, 22, kIdEvidence, STATIC_CLS, L"");
    tb.AddItem(BTN, 8, 222, 92, 14, kIdRetest, BTN_CLS,
               I18n::Get(StringId::UserLangProbeRetest));
    tb.AddItem(BTN, 104, 222, 132, 14, kIdOverrideSupported, BTN_CLS,
               I18n::Get(StringId::UserLangOverrideSupported));
    tb.AddItem(BTN, 240, 222, 132, 14, kIdOverrideUnsupported, BTN_CLS,
               I18n::Get(StringId::UserLangOverrideUnsupported));
    // The marker doubles as the clear affordance (the header note): its caption
    // is the landed UserLangOverrideActive copy, so no new StringId is invented
    // for "clear override" (P9b-1 did not land one - reported as a copy gap).
    tb.AddItem(CHK, 8, 242, 232, 12, kIdOverrideMarker, BTN_CLS,
               I18n::Get(StringId::UserLangOverrideActive));
    tb.AddItem(LBL, 8, 260, 404, 10, kIdDisclaimer, STATIC_CLS,
               I18n::Get(StringId::UserLangSupportNotQuality));
    // The dialog's own close label: the landed generic "닫기" / "Close" copy
    // (GgufManagerClose) rather than a new StringId. IDCANCEL is the button id so
    // Esc closes the modal loop exactly like a click.
    tb.AddItem(BTN, 348, 278, 64, 14, IDCANCEL, BTN_CLS,
               I18n::Get(StringId::GgufManagerClose));
}

UserLanguageManagerOutcome ShowUserLanguageManagerDialogEx(
    HWND parent,
    AppConfig& config,
    LanguageEngine engine,
    const std::wstring& model,
    UserLanguageProbeService* probe_service) {
    ManagerDialogState st;
    st.config = &config;
    st.engine = engine;
    st.engine_id = UserLanguageEngineId(engine);
    st.model = ResolveUserLanguageManagerModel(engine, config, model);
    st.service = probe_service;

    const std::wstring title = I18n::Get(StringId::UserLangsGroup);
    TemplateBuilder tb;
    tb.Begin(title, kDialogWidthDlu, kDialogHeightDlu, kDialogItemCount);
    BuildUserLanguageManagerTemplate(tb);

    ::DialogBoxIndirectParamW(::GetModuleHandleW(nullptr), tb.Get(), parent,
                              UserLanguageManagerDialogProc,
                              reinterpret_cast<LPARAM>(&st));
    // The dialog HWND (and its timer) is gone with the modal loop; the outcome
    // reports only what the locked verbs actually applied. The caller persists
    // on kChanged; a retest verdict persists through the runner's own callback,
    // which this dialog never touched.
    return FoldUserLanguageManagerOutcome(st.any_applied);
}

} // namespace user_language_manager_dialog
} // namespace emebalachat
