// 261227 4-kitfix: kit cursor fixed (MAKEINTRESOURCEW) — the per-TU UNICODE
// opt-in that unit 4F added here is removed; the project builds non-UNICODE
// with explicit-W APIs, so TU-local UNICODE would be an inconsistent contract.
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "gguf_model_manager_window.hpp"

#include "diag_logger.hpp"  // 270102 E4-A: canonical Emebala_common header // REQ-047 D3 §C.4-style control/IO verification logging
#include "engine_host_json_util.hpp" // REQ-050: IsBareFilename (HF filename gate) — 261111_0001 U7: engine repo header (bare form; resolves via the engine libs' PUBLIC include dirs)
#include "../gguf_validator.hpp" // 261111_0001 U6: registration-time GGUF header gate (R1 P1-4)
#include "../i18n.hpp"
#include "../model_downloader.hpp" // 261128_0001 R1-09: BuildUserGgufModelEntry (balanced profile seed)
#include "unicode_utils.hpp"  // 270102 E4-A: canonical Emebala_common header
#include "theme.hpp"         // 261128_0001 (core-dialog chrome): active theme tokens
#include "dialog_chrome_kit.hpp" // 261227 4F: shared secondary-dialog chrome
#include "dpi.hpp"           // 261227 4F: DPI relayout and work-area clamping
#include "window_chrome.hpp" // 261128_0001: shared fail-soft dark dialog chrome

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cwchar>   // REQ-060: std::swprintf (duplicate-warning human size)
#include <filesystem>
#include <fstream>
#include <limits>   // 261227 4F: Content-Length overflow gate
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <commctrl.h>
#include <shellapi.h> // REQ-060: SHFileOperationW (Recycle-Bin-only duplicate cleanup)
#include <winhttp.h>

#pragma comment(lib, "winhttp.lib")  // REQ-050: HF download (the bootstrap/google_translate discipline)
#pragma comment(lib, "comctl32.lib") // REQ-050: progress bar (msctls_progress32)

namespace emebalachat {

// 261228 FINAL-P1-14: the OPEN GGUF manager dialog's HWND and its reload
// wake-up id — external linkage ON PURPOSE: main.cpp's
// CompleteUserGgufRegistration (the kMsgGgufCopyDone drain) posts to them.
// The async file-picker registration completes AFTER the manager's
// [파일에서 추가…] callback already returned, so that arm's own reload runs
// before the registry write lands; the completion posts a pure (0,0)
// kMsgGgufManagerReload here and GgufManagerProc reloads the list. The id is
// WM_APP+0x12: 0x10/0x11 are this TU's HF worker messages (posted to the HF
// dialog window, a different HWND), and nothing else posts to the manager
// window. GUI-thread only by contract: GgufManagerProc sets the HWND in
// WM_INITDIALOG and clears it in WM_DESTROY; the poster re-checks IsWindow +
// the owning thread id before posting.
extern HWND g_live_gguf_manager_hwnd = nullptr;
extern const UINT kMsgGgufManagerReload = WM_APP + 0x12;

namespace {

// Control IDs (manager dialog). Own band inside the 2100-range free space;
// these are template-local ids, unrelated to the tray menu ID bands.
enum : WORD {
    IDC_MGR_LIST = 4100,
    IDC_MGR_EMPTY,
    IDC_MGR_RENAME,
    IDC_MGR_DELETE,
    // REQ-050: the top-row add methods.
    IDC_MGR_ADD_FILE,
    IDC_MGR_ADD_HF,
    // REQ-060: a fourth action-row button joined the template (itemCount
    // 7 -> 8). 261129_0001 (urgent v0.10.11 replacement): the slot that
    // [로드 방식 전환] (the residency-policy toggle) occupied is now
    // [모델 설정], which activates the selected model exactly like the list
    // double-click. Same id VALUE (4106), same rect, same enable gate.
    IDC_MGR_ACTIVATE,
    // IDCANCEL doubles as the Close button (Esc == Close, Win32 default).
};

// REQ-060: the duplicate-warning controls are created at RUNTIME (the dialog
// template carries no conditional controls) — ids reserved in the manager
// band, distinct from the template items.
enum : WORD {
    IDC_MGR_DUP_WARN = 4120,
    IDC_MGR_DEDUPE,
    IDC_MGR_STATUS = 4122,
};
constexpr UINT_PTR kGgufStatusTimerId = 4123;

// Control IDs (rename prompt dialog).
enum : WORD {
    IDC_RENAME_PROMPT = 4200,
    IDC_RENAME_EDIT,
};

// Control IDs (REQ-050 Hugging Face add dialog).
enum : WORD {
    IDC_HF_URL_LABEL = 4300,
    IDC_HF_URL_EDIT,
    IDC_HF_STATUS,
    // IDC_HF_PROGRESS is created at runtime (msctls_progress32 has no system
    // ordinal for the TemplateBuilder); the ID labels the HWND's HMENU.
    IDC_HF_PROGRESS = 4303,
};

// REQ-050: value-only worker->dialog messages (SEC-ADJ house contract: no
// heap pointer crosses PostMessageW; the payloads are small integers).
// kHfMsgProgress: wParam = percent (0..100, or (WORD)-1 when the server gave
// no Content-Length -> marquee), LPARAM = bytes received so far.
// kHfMsgDone:     wParam = 0 download complete / 1 failed / 2 cancelled.
constexpr UINT kHfMsgProgress = WM_APP + 0x10;
constexpr UINT kHfMsgDone = WM_APP + 0x11;
constexpr UINT_PTR kHfDoneTimerId = 0x4F04; // 261227 FR-W4-3: show HfDone before close

// REQ-050: 20 GB sanity cap for a user-provided model download (a resolve
// URL that claims more is almost certainly wrong or hostile; the bootstrap
// repair client uses the same bounded-body discipline, sized for manifests).
constexpr unsigned long long kHfMaxDownloadBytes = 20ull * 1024 * 1024 * 1024;

// REQ-051 U-2: registry files[0] -> display stem (the engine name must flip
// to the model stem the moment the manager switches the binding). Same
// case-sensitive ".gguf" rfind-strip policy as main.cpp's GgufFileStem.
std::string ManagerModelStem(const std::string& file) {
    std::string stem = file;
    const auto dot = stem.rfind(".gguf");
    if (dot != std::string::npos && dot + 5 == stem.size()) {
        stem.resize(dot);
    }
    return stem;
}

struct GgufDialogFontState {
    HFONT original_font = nullptr;
    HFONT dialog_font = nullptr;
    UINT creation_dpi = 96;
    UINT dpi = 96;
};

struct ManagerDialogState : GgufDialogFontState {
    AppConfig* config = nullptr;          // REQ-048 R2-D: user_model_id tracking
    TranslationManager* engine = nullptr; // REQ-048 R2-D: delete -> Auto re-point
    // REQ-050: the file-picker registration pipeline (main.cpp callback).
    std::function<void()> add_from_file;
    engine_host_registry::Registry registry;
    std::vector<std::string> user_ids; // ListBox row i -> registry user-model id
    bool registry_changed = false;
    // 261227 P1-17: set once WM_INITDIALOG's ApplyGgufDarkChrome pass has run.
    // While it is false a duplicate-warning pair created inside that pass is
    // themed by the init pass itself; after it turns true, a late-created pair
    // re-applies the chrome in ApplyDuplicateWarning instead of staying on the
    // classic theme for the rest of the dialog's life.
    bool chrome_applied = false;
    // 261227 4F: owned row typography for the 42-DIP two-line list painter.
    HFONT id_font = nullptr;
    HFONT mono_font = nullptr;
    // 261227 FR-W4-3 P2-01: transient routine-success status row.
    std::wstring status_text;
    ULONGLONG status_deadline = 0;
    UINT_PTR status_timer = 0;
};

struct RenameDialogState : GgufDialogFontState {
    std::wstring initial; // pre-fill (current id)
    std::wstring result;  // out: edit content on IDOK
    // 261227 4F: validation stays inside the prompt instead of reopening it.
    const engine_host_registry::Registry* registry = nullptr;
    std::string current_id;
    bool invalid = false;
};

// ---- 261128_0001 (core-dialog chrome): shared fail-soft dark dialog chrome
// (window_chrome.hpp). Three dialogs live in this TU and nest (the manager
// opens the rename prompt and the HF add dialog as modal children), so EACH
// dialog proc owns its own brush holder — a nested dialog's WM_DESTROY resets
// only its own set, never the manager's. ThemeTokens carry 0xRRGGBB; GDI
// wants 0xBBGGRR.
COLORREF GgufGdiColor(UINT32 rgb) {
    return static_cast<COLORREF>(((rgb & 0xFF0000) >> 16) |
                                 (rgb & 0x00FF00) |
                                 ((rgb & 0x0000FF) << 16));
}

// Function-static holders (the hub's HubDarkBrushes precedent): one live
// dialog per proc, GUI thread only.
ui::chrome::DarkDialogBrushes& ManagerDarkBrushes() {
    static ui::chrome::DarkDialogBrushes brushes;
    return brushes;
}

ui::chrome::DarkDialogBrushes& RenameDarkBrushes() {
    static ui::chrome::DarkDialogBrushes brushes;
    return brushes;
}

ui::chrome::DarkDialogBrushes& HfAddDarkBrushes() {
    static ui::chrome::DarkDialogBrushes brushes;
    return brushes;
}

// The legacy dark chrome in one place, applied before the shared kit so every
// template and runtime-created control joins the DarkMode_Explorer tree walk.
// Colors ride the ACTIVE theme; each dialog is modal and created fresh per open.
void ApplyGgufDarkChrome(HWND dlg, ui::chrome::DarkDialogBrushes& brushes) {
    // 261227 4F: system High Contrast owns the palette and native painting.
    if (ui::chrome::ShouldUseSystemHighContrastColors()) return;
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    brushes.SetColors(GgufGdiColor(t.surface_card),
                      GgufGdiColor(t.surface_elevated),
                      GgufGdiColor(t.text_primary),
                      GgufGdiColor(t.text_secondary));
    ui::chrome::ApplyDialogDarkChrome(dlg, GgufGdiColor(t.surface_canvas),
                                      GgufGdiColor(t.border_outer));
    ui::chrome::ApplyDarkExplorerThemeTree(dlg);
}

std::wstring GetCtrlText(HWND dlg, int id) {
    HWND c = ::GetDlgItem(dlg, id);
    if (!c) return {};
    int len = ::GetWindowTextLengthW(c);
    std::wstring s(static_cast<size_t>(len) + 1, L'\0');
    ::GetWindowTextW(c, s.data(), len + 1);
    s.resize(static_cast<size_t>(len));
    return s;
}

// 261227 4F: shared chrome helpers and the manager's native LISTBOX painter.
namespace {

namespace dialogchrome = emebalachat::ui::dialogchrome;

constexpr UINT_PTR kGgufListSubclass = 0x4F01;
constexpr UINT_PTR kGgufEmptySubclass = 0x4F02;
constexpr UINT_PTR kGgufStatusSubclass = 0x4F03;
constexpr int kGgufRowHeightDip = 42;

LRESULT CALLBACK GgufStatusPillProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                    UINT_PTR sub, DWORD_PTR ref);

HFONT GgufCreateFont(UINT dpi, bool mono, bool bold) {
    const int height = -::MulDiv(mono ? 9 : 10, static_cast<int>(dpi), 72);
    return ::CreateFontW(height, 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL,
                         FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                         CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                         mono ? L"Consolas" : L"Segoe UI");
}

BOOL CALLBACK GgufApplyFontProc(HWND child, LPARAM font) {
    ::SendMessageW(child, WM_SETFONT, font, TRUE);
    return TRUE;
}

// 261227 FR-W4-3: MapDialogRect uses the dialog's own WM_GETFONT result. Keep
// that face and every child on the same fresh creation-DPI-based scale.
void GgufRefreshDialogFont(HWND dlg, GgufDialogFontState* st, UINT dpi) {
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
    ::EnumChildWindows(dlg, GgufApplyFontProc, reinterpret_cast<LPARAM>(scaled));
    ::SetWindowPos(dlg, nullptr, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                       SWP_FRAMECHANGED);
    if (previous != nullptr) ::DeleteObject(previous);
}

void GgufRestoreDialogFont(HWND dlg, GgufDialogFontState* st) {
    if (st == nullptr) return;
    if (st->original_font != nullptr) {
        ::SendMessageW(dlg, WM_SETFONT,
                       reinterpret_cast<WPARAM>(st->original_font), FALSE);
    }
    ::EnumChildWindows(dlg, GgufApplyFontProc,
                       reinterpret_cast<LPARAM>(st->original_font));
    if (st->dialog_font != nullptr) ::DeleteObject(st->dialog_font);
    st->dialog_font = nullptr;
}

void GgufRunDpiFallbackRelayout(HWND dlg, dialogchrome::DialogRelayoutFn hook,
                                UINT dpi) {
    const auto kit = dialogchrome::StateMap().find(dlg);
    if (!ui::chrome::ShouldUseSystemHighContrastColors() &&
        kit != dialogchrome::StateMap().end() && kit->second.installed) {
        return; // DialogChromeProc already ran the single normal relayout.
    }
    RECT rc{};
    ::GetClientRect(dlg, &rc);
    if (dialogchrome::RelayoutMap().find(dlg) ==
        dialogchrome::RelayoutMap().end()) {
        if (hook != nullptr) {
            hook(dlg, static_cast<int>(rc.right), static_cast<int>(rc.bottom), dpi);
        }
        return;
    }
    dialogchrome::RunRelayoutHook(dlg, static_cast<int>(rc.right),
                                  static_cast<int>(rc.bottom), dpi);
}

void GgufRefreshManagerFonts(ManagerDialogState* st, UINT dpi) {
    if (st == nullptr || ui::chrome::ShouldUseSystemHighContrastColors()) return;
    if (st->id_font != nullptr) {
        ::DeleteObject(st->id_font);
        st->id_font = nullptr;
    }
    if (st->mono_font != nullptr) {
        ::DeleteObject(st->mono_font);
        st->mono_font = nullptr;
    }
    st->id_font = GgufCreateFont(dpi, false, true);
    st->mono_font = GgufCreateFont(dpi, true, false);
}

void GgufConfigureManagerList(HWND list) {
    if (list == nullptr || ui::chrome::ShouldUseSystemHighContrastColors()) return;
    const UINT dpi = dialogchrome::DpiOfWindow(list);
    ::SendMessageW(list, LB_SETITEMHEIGHT, 0,
                   static_cast<LPARAM>(dialogchrome::ScaleDip(kGgufRowHeightDip, dpi)));
    ::InvalidateRect(list, nullptr, TRUE);
}

void GgufEnsureStatusRow(HWND dlg) {
    if (::GetDlgItem(dlg, IDC_MGR_STATUS) != nullptr) return;
    RECT rc{8, 102, 276, 111};
    ::MapDialogRect(dlg, &rc);
    HWND status = ::CreateWindowExW(
        0, L"STATIC", nullptr, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS |
                                   SS_LEFT | SS_CENTERIMAGE,
        rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, dlg,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MGR_STATUS)),
        ::GetModuleHandleW(nullptr), nullptr);
    if (status == nullptr) {
        DIAG_F("UI/GgufManager/024: status row creation failed\n");
        return;
    }
    if (HFONT font = reinterpret_cast<HFONT>(
            ::SendMessageW(dlg, WM_GETFONT, 0, 0))) {
        ::SendMessageW(status, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
}

void GgufShowStatusToast(HWND dlg, ManagerDialogState* st, std::wstring text) {
    if (st == nullptr || text.empty()) return;
    GgufEnsureStatusRow(dlg);
    st->status_text = std::move(text);
    st->status_deadline = ::GetTickCount64() + 2600;
    if (st->status_timer == 0) {
        st->status_timer = ::SetTimer(dlg, kGgufStatusTimerId, 120, nullptr);
    }
    if (HWND status = ::GetDlgItem(dlg, IDC_MGR_STATUS)) {
        ::SetWindowTextW(status, st->status_text.c_str());
        ::ShowWindow(status, SW_SHOW);
        if (!ui::chrome::ShouldUseSystemHighContrastColors()) {
            ::SetWindowSubclass(status, GgufStatusPillProc, kGgufStatusSubclass,
                                static_cast<DWORD_PTR>(
                                    dialogchrome::StatusPillKind::Ready));
        }
        ::InvalidateRect(status, nullptr, TRUE);
    }
}

void GgufStopStatusToast(HWND dlg, ManagerDialogState* st) {
    if (st == nullptr) return;
    if (st->status_timer != 0) {
        ::KillTimer(dlg, st->status_timer);
        st->status_timer = 0;
    }
    st->status_text.clear();
    st->status_deadline = 0;
    if (HWND status = ::GetDlgItem(dlg, IDC_MGR_STATUS)) {
        ::SetWindowTextW(status, L"");
        ::ShowWindow(status, SW_HIDE);
    }
}

void GgufDrawText(HDC dc, HFONT font, const std::wstring& text, const RECT& box,
                  UINT32 ink, UINT flags, bool rtl) {
    if (dc == nullptr || text.empty()) return;
    HGDIOBJ old_font = font != nullptr ? ::SelectObject(dc, font) : nullptr;
    const int old_mode = ::SetBkMode(dc, TRANSPARENT);
    const COLORREF old_color = ::SetTextColor(dc, ui::GdiOf(ink));
    RECT rc = box;
    ::DrawTextW(dc, text.c_str(), -1, &rc,
                flags | DT_NOPREFIX | (rtl ? DT_RTLREADING : 0u));
    ::SetTextColor(dc, old_color);
    ::SetBkMode(dc, old_mode);
    if (old_font != nullptr) ::SelectObject(dc, old_font);
}

int GgufMeasureText(HDC dc, HFONT font, const std::wstring& text) {
    if (dc == nullptr || text.empty()) return 0;
    HGDIOBJ old_font = font != nullptr ? ::SelectObject(dc, font) : nullptr;
    SIZE size{};
    ::GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
    if (old_font != nullptr) ::SelectObject(dc, old_font);
    return size.cx;
}

const engine_host_registry::ModelEntry* GgufModelForRow(
        HWND list, ManagerDialogState* st, int row) {
    if (list == nullptr || st == nullptr || row < 0) return nullptr;
    const LPARAM data = ::SendMessageW(list, LB_GETITEMDATA,
                                       static_cast<WPARAM>(row), 0);
    if (data < 0 || static_cast<size_t>(data) >= st->user_ids.size()) return nullptr;
    return st->registry.FindModel(st->user_ids[static_cast<size_t>(data)]);
}

bool GgufModelActive(const ManagerDialogState* st, const std::string& id) {
    return st != nullptr && st->config != nullptr &&
           st->config->user_model_id == id &&
           st->config->engine_type == "user_gguf";
}

bool GgufPaintManagerList(HWND list, HDC out) {
    dialogchrome::ControlPaintScope scope(out);
    if (!scope.Begin(list)) return false;
    dialogchrome::ChromePaint& p = scope.paint;
    const ui::ThemeTokens& t = *p.t;
    auto* st = reinterpret_cast<ManagerDialogState*>(
        ::GetWindowLongPtrW(::GetParent(list), GWLP_USERDATA));
    if (st == nullptr) return false;

    const bool rtl = dialogchrome::IsRtl(list);
    const int selected = static_cast<int>(::SendMessageW(list, LB_GETCURSEL, 0, 0));
    const int count = static_cast<int>(::SendMessageW(list, LB_GETCOUNT, 0, 0));
    const int top = static_cast<int>(::SendMessageW(list, LB_GETTOPINDEX, 0, 0));
    const UINT32 selected_fill =
        ui::BlendOver(t.accent_primary, 0.14f, t.surface_card);

    p.FillRectRgb(p.client, t.surface_card);
    for (int row = top; row < count; ++row) {
        RECT rc{};
        if (::SendMessageW(list, LB_GETITEMRECT, static_cast<WPARAM>(row),
                           reinterpret_cast<LPARAM>(&rc)) == FALSE) {
            continue;
        }
        if (rc.bottom <= p.client.top) continue;
        if (rc.top >= p.client.bottom) break;
        if (row == selected) p.FillRectRgb(rc, selected_fill);
    }

    p.BeginDraw();
    for (int row = top; row < count; ++row) {
        RECT rc{};
        if (::SendMessageW(list, LB_GETITEMRECT, static_cast<WPARAM>(row),
                           reinterpret_cast<LPARAM>(&rc)) == FALSE) {
            continue;
        }
        if (rc.bottom <= p.client.top) continue;
        if (rc.top >= p.client.bottom) break;
        if (row > top) {
            p.Line(rc.left + dialogchrome::ScaleDip(8, p.dpi), rc.top,
                   rc.right - dialogchrome::ScaleDip(8, p.dpi), rc.top,
                   ui::BlendOver(t.border_subtle, t.border_subtle_alpha,
                                 t.surface_card), 1);
        }
        if (row == selected && ::GetFocus() == list) {
            p.StrokeRound(rc, dialogchrome::ScaleDip(4, p.dpi),
                          t.focus_ring, dialogchrome::ScaleDip(1, p.dpi));
        }
    }
    p.EndDraw();

    const int inset = dialogchrome::ScaleDip(8, p.dpi);
    const int pill_height = dialogchrome::ScaleDip(16, p.dpi);
    const int pill_gap = dialogchrome::ScaleDip(6, p.dpi);
    const HFONT ui_font = p.res->ui_font();
    for (int row = top; row < count; ++row) {
        RECT rc{};
        if (::SendMessageW(list, LB_GETITEMRECT, static_cast<WPARAM>(row),
                           reinterpret_cast<LPARAM>(&rc)) == FALSE) {
            continue;
        }
        if (rc.bottom <= p.client.top) continue;
        if (rc.top >= p.client.bottom) break;
        const auto* model = GgufModelForRow(list, st, row);
        if (model == nullptr) continue;

        RECT content = rc;
        ::InflateRect(&content, -inset, -dialogchrome::ScaleDip(3, p.dpi));
        RECT top_line{content.left, content.top, content.right,
                      content.top + pill_height};
        RECT bottom_line{content.left, top_line.bottom + dialogchrome::ScaleDip(2, p.dpi),
                         content.right, content.bottom};
        const bool active = GgufModelActive(st, model->id);
        const std::wstring active_text =
            active ? I18n::Get(StringId::GgufManagerActiveSuffix) : std::wstring{};
        const std::wstring residency =
            I18n::Get(ManagerPolicySuffixId(model->resource.eviction));
        const std::wstring filename =
            model->files.empty() ? std::wstring{} : ToUtf16(model->files[0]);

        RECT active_pill{};
        if (active) {
            int width = GgufMeasureText(p.dc, ui_font, active_text) +
                        dialogchrome::ScaleDip(16, p.dpi);
            width = (std::min)(width,
                static_cast<int>(content.right - content.left) * 2 / 3);
            active_pill = top_line;
            if (rtl) {
                // 261228 FINAL-P1-14: anchor the pill to content.left FIRST.
                // The old right-edge anchoring made
                // top_line.left = active_pill.right + pill_gap land past
                // content.right, so the line rect inverted (left > right) and
                // every RTL row drew no text.
                active_pill.right = active_pill.left + width;
                top_line.left = active_pill.right + pill_gap;
            } else {
                active_pill.left = active_pill.right - width;
                top_line.right = active_pill.left - pill_gap;
            }
        }
        RECT residency_pill = bottom_line;
        int residency_width = GgufMeasureText(p.dc, ui_font, residency) +
                              dialogchrome::ScaleDip(16, p.dpi);
        residency_width = (std::min)(residency_width,
            static_cast<int>(content.right - content.left) * 2 / 3);
        if (rtl) {
            // 261228 FINAL-P1-14: same left-edge anchor as the active pill —
            // the residency line must start AFTER the pill, never before it.
            residency_pill.right = residency_pill.left + residency_width;
            bottom_line.left = residency_pill.right + pill_gap;
        } else {
            residency_pill.left = residency_pill.right - residency_width;
            bottom_line.right = residency_pill.left - pill_gap;
        }

        GgufDrawText(p.dc, st->id_font, ToUtf16(model->id), top_line,
                     t.text_primary, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS |
                         (rtl ? DT_RIGHT : DT_LEFT), rtl);
        GgufDrawText(p.dc, st->mono_font, filename, bottom_line,
                     t.text_secondary, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS |
                         (rtl ? DT_RIGHT : DT_LEFT), rtl);
        if (active) {
            dialogchrome::DrawStatusPill(p.dc, active_pill,
                dialogchrome::StatusPillKind::Ready, active_text.c_str(), t, p.dpi);
        }
        dialogchrome::DrawStatusPill(p.dc, residency_pill,
            dialogchrome::StatusPillKind::Neutral, residency.c_str(), t, p.dpi);
    }
    return true;
}

LRESULT CALLBACK GgufListProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                              UINT_PTR sub, DWORD_PTR /*ref*/) {
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, GgufListProc, sub);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    switch (msg) {
    case WM_ERASEBKGND: {
        dialogchrome::DialogChromeState& state = dialogchrome::EnsureState(hwnd);
        if (state.resources.Acquire(state.tokens, state.dpi)) {
            RECT rc{};
            ::GetClientRect(hwnd, &rc);
            if (HBRUSH brush = state.resources.Brush(state.tokens.surface_card)) {
                ::FillRect(reinterpret_cast<HDC>(wp), &rc, brush);
                return 1;
            }
        }
        break;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = ::BeginPaint(hwnd, &ps);
        const bool painted = GgufPaintManagerList(hwnd, dc);
        ::EndPaint(hwnd, &ps);
        return painted ? 0 : ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    case WM_PRINTCLIENT:
        return GgufPaintManagerList(hwnd, reinterpret_cast<HDC>(wp))
                   ? 0 : ::DefSubclassProc(hwnd, msg, wp, lp);
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        ::InvalidateRect(hwnd, nullptr, TRUE);
        break;
    default:
        break;
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

bool GgufPaintEmptyState(HWND hwnd, HDC out) {
    dialogchrome::ControlPaintScope scope(out);
    if (!scope.Begin(hwnd)) return false;
    dialogchrome::ChromePaint& p = scope.paint;
    const ui::ThemeTokens& t = *p.t;
    p.FillRectRgb(p.client, t.surface_card);
    const int inset = dialogchrome::ScaleDip(8, p.dpi);
    RECT card = p.client;
    ::InflateRect(&card, -inset, -inset);
    const int radius = dialogchrome::ScaleDip(
        dialogchrome::DialogControlRadiusDip(t), p.dpi);
    const int diameter = dialogchrome::ScaleDip(36, p.dpi);
    RECT badge{(p.Width() - diameter) / 2,
               card.top + dialogchrome::ScaleDip(8, p.dpi),
               (p.Width() + diameter) / 2,
               card.top + dialogchrome::ScaleDip(8, p.dpi) + diameter};
    p.BeginDraw();
    p.FillRound(card, radius, t.surface_elevated);
    p.StrokeRound(card, radius, t.border_subtle, 1);
    p.FillEllipse(badge, t.accent_subtle);
    p.EndDraw();
    GgufDrawText(p.dc, p.res->ui_font(), L"+", badge, t.accent_primary,
                 DT_SINGLELINE | DT_CENTER | DT_VCENTER, false);
    wchar_t text[512] = {};
    ::GetWindowTextW(hwnd, text, 511);
    RECT label{card.left + dialogchrome::ScaleDip(12, p.dpi),
               badge.bottom + dialogchrome::ScaleDip(8, p.dpi),
               card.right - dialogchrome::ScaleDip(12, p.dpi), card.bottom};
    GgufDrawText(p.dc, p.res->ui_font(), text, label, t.text_secondary,
                 DT_CENTER | DT_VCENTER | DT_WORDBREAK, false);
    return true;
}

LRESULT CALLBACK GgufEmptyStateProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                    UINT_PTR sub, DWORD_PTR /*ref*/) {
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, GgufEmptyStateProc, sub);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    switch (msg) {
    case WM_ERASEBKGND: {
        dialogchrome::DialogChromeState& state = dialogchrome::EnsureState(hwnd);
        if (state.resources.Acquire(state.tokens, state.dpi)) {
            RECT rc{};
            ::GetClientRect(hwnd, &rc);
            if (HBRUSH brush = state.resources.Brush(state.tokens.surface_card)) {
                ::FillRect(reinterpret_cast<HDC>(wp), &rc, brush);
                return 1;
            }
        }
        break;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = ::BeginPaint(hwnd, &ps);
        const bool painted = GgufPaintEmptyState(hwnd, dc);
        ::EndPaint(hwnd, &ps);
        return painted ? 0 : ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    case WM_PRINTCLIENT:
        return GgufPaintEmptyState(hwnd, reinterpret_cast<HDC>(wp))
                   ? 0 : ::DefSubclassProc(hwnd, msg, wp, lp);
    default:
        break;
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

bool GgufPaintStatusPill(HWND hwnd, HDC out,
                         dialogchrome::StatusPillKind requested_kind =
                             dialogchrome::StatusPillKind::Neutral) {
    dialogchrome::ControlPaintScope scope(out);
    if (!scope.Begin(hwnd)) return false;
    dialogchrome::ChromePaint& p = scope.paint;
    const ui::ThemeTokens& t = *p.t;
    p.FillRectRgb(p.client, p.state->plate_rgb);
    wchar_t text[512] = {};
    ::GetWindowTextW(hwnd, text, 511);
    if (text[0] == L'\0') return true;
    dialogchrome::StatusPillKind kind = requested_kind;
    if (kind == dialogchrome::StatusPillKind::Neutral) {
        if (std::wstring(text) == I18n::Get(StringId::HfInvalidUrl) ||
            std::wstring(text) == I18n::Get(StringId::HfFailed)) {
            kind = dialogchrome::StatusPillKind::Danger;
        } else if (std::wstring(text) == I18n::Get(StringId::HfDone)) {
            kind = dialogchrome::StatusPillKind::Ready;
        } else {
            kind = dialogchrome::StatusPillKind::Warning;
        }
    }
    dialogchrome::DrawStatusPill(p.dc, p.client, kind, text, t, p.dpi);
    return true;
}

LRESULT CALLBACK GgufStatusPillProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                    UINT_PTR sub, DWORD_PTR ref) {
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, GgufStatusPillProc, sub);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    switch (msg) {
    case WM_ERASEBKGND: {
        dialogchrome::DialogChromeState& state = dialogchrome::EnsureState(hwnd);
        if (state.resources.Acquire(state.tokens, state.dpi)) {
            RECT rc{};
            ::GetClientRect(hwnd, &rc);
            if (HBRUSH brush = state.resources.Brush(state.plate_rgb)) {
                ::FillRect(reinterpret_cast<HDC>(wp), &rc, brush);
                return 1;
            }
        }
        break;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = ::BeginPaint(hwnd, &ps);
        const bool painted = GgufPaintStatusPill(
            hwnd, dc, static_cast<dialogchrome::StatusPillKind>(ref));
        ::EndPaint(hwnd, &ps);
        return painted ? 0 : ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    case WM_PRINTCLIENT:
        return GgufPaintStatusPill(
                   hwnd, reinterpret_cast<HDC>(wp),
                   static_cast<dialogchrome::StatusPillKind>(ref))
               ? 0 : ::DefSubclassProc(hwnd, msg, wp, lp);
    case WM_SETTEXT:
        ::InvalidateRect(hwnd, nullptr, TRUE);
        break;
    default:
        break;
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

void GgufSubclassButton(HWND dlg, int id, dialogchrome::PushKind kind) {
    if (ui::chrome::ShouldUseSystemHighContrastColors()) return;
    if (HWND button = ::GetDlgItem(dlg, id)) {
        dialogchrome::SubclassPushButton(button, kind);
    }
}

void GgufSubclassEdit(HWND dlg, int id) {
    if (ui::chrome::ShouldUseSystemHighContrastColors()) return;
    if (HWND edit = ::GetDlgItem(dlg, id)) {
        dialogchrome::SubclassEditFrame(edit);
    }
}

void GgufClampDialog(HWND dlg) {
    RECT wr{};
    if (::GetWindowRect(dlg, &wr) == FALSE) return;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    const HMONITOR monitor = ::MonitorFromWindow(dlg, MONITOR_DEFAULTTONEAREST);
    if (monitor == nullptr || ::GetMonitorInfoW(monitor, &mi) == FALSE) return;
    const POINT origin = ui::ClampWindowOrigin(
        wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top,
        dialogchrome::ScaleDip(8, dialogchrome::DpiOfWindow(dlg)), mi.rcWork);
    if (origin.x != wr.left || origin.y != wr.top) {
        ::SetWindowPos(dlg, nullptr, origin.x, origin.y, 0, 0,
                       SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
    }
}

void GgufMoveDluItem(HWND dlg, int id, const RECT& dlu) {
    if (HWND child = ::GetDlgItem(dlg, id)) {
        RECT rc = dlu;
        ::MapDialogRect(dlg, &rc);
        ::SetWindowPos(child, nullptr, rc.left, rc.top, rc.right - rc.left,
                       rc.bottom - rc.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

void GgufRenameRelayout(HWND dlg, int /*cx*/, int /*cy*/, UINT dpi) {
    auto* st = reinterpret_cast<RenameDialogState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    GgufRefreshDialogFont(dlg, st, dpi);
    GgufMoveDluItem(dlg, IDC_RENAME_PROMPT, {8, 5, 212, 14});
    GgufMoveDluItem(dlg, IDC_RENAME_EDIT, {8, 16, 212, 28});
    GgufMoveDluItem(dlg, IDOK, {110, 34, 158, 47});
    GgufMoveDluItem(dlg, IDCANCEL, {164, 34, 212, 47});
    ::RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void GgufHfRelayout(HWND dlg, int /*cx*/, int /*cy*/, UINT dpi) {
    auto* st = reinterpret_cast<GgufDialogFontState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    GgufRefreshDialogFont(dlg, st, dpi);
    GgufMoveDluItem(dlg, IDC_HF_URL_LABEL, {8, 6, 148, 15});
    GgufMoveDluItem(dlg, IDC_HF_URL_EDIT, {8, 17, 254, 29});
    GgufMoveDluItem(dlg, IDC_HF_PROGRESS, kHfProgressRectDlu);
    GgufMoveDluItem(dlg, IDC_HF_STATUS, {8, 52, 254, 61});
    GgufMoveDluItem(dlg, IDOK, {118, 68, 182, 81});
    GgufMoveDluItem(dlg, IDCANCEL, {190, 68, 254, 81});
    ::RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void GgufManagerRelayout(HWND dlg, int /*cx*/, int /*cy*/, UINT dpi) {
    auto* st = reinterpret_cast<ManagerDialogState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    GgufRefreshDialogFont(dlg, st, dpi);
    GgufRefreshManagerFonts(st, dpi);
    GgufConfigureManagerList(::GetDlgItem(dlg, IDC_MGR_LIST));
    GgufMoveDluItem(dlg, IDC_MGR_ADD_FILE, {8, 5, 139, 18});
    GgufMoveDluItem(dlg, IDC_MGR_ADD_HF, {145, 5, 276, 18});
    GgufMoveDluItem(dlg, IDC_MGR_LIST, {8, 22, 276, 80});
    GgufMoveDluItem(dlg, IDC_MGR_EMPTY, {8, 22, 276, 80});
    GgufMoveDluItem(dlg, IDC_MGR_RENAME, {8, 86, 68, 99});
    GgufMoveDluItem(dlg, IDC_MGR_DELETE, {76, 86, 136, 99});
    GgufMoveDluItem(dlg, IDC_MGR_ACTIVATE, {144, 86, 206, 99});
    GgufMoveDluItem(dlg, IDCANCEL, {212, 86, 274, 99});
    GgufMoveDluItem(dlg, IDC_MGR_DUP_WARN, kDupWarningLabelRectDlu);
    GgufMoveDluItem(dlg, IDC_MGR_DEDUPE, kDupWarningButtonRectDlu);
    GgufMoveDluItem(dlg, IDC_MGR_STATUS, {8, 102, 276, 111});
    ::RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

} // namespace

// REQ-048 R2-D: the list shows exactly the origin != "bundled" entries
// (UserModelsOf), so row i of the ListBox maps to user_ids[i]. The empty
// state hides the list, shows the static placeholder, and (through
// SyncManagerActionButtons) greys the two action buttons out.
//
// 260922_0001 A7: forward declaration — the rebuild re-syncs the action
// buttons, while the helper itself reads SelectedUserIndex below.
void SyncManagerActionButtons(HWND dlg, ManagerDialogState* st);

void RebuildManagerList(HWND dlg, ManagerDialogState* st) {
    HWND list = ::GetDlgItem(dlg, IDC_MGR_LIST);
    if (!list) return;
    // 261227 4F: fixed 42-DIP rows back the two-line native-list painter.
    GgufConfigureManagerList(list);
    ::SendMessageW(list, LB_RESETCONTENT, 0, 0);
    st->user_ids.clear();
    const auto users = UserModelsOf(st->registry);
    st->user_ids.reserve(users.size());
    for (const auto* m : users) {
        std::wstring label = ToUtf16(m->id);
        if (!m->files.empty()) {
            label += L" — " + ToUtf16(m->files[0]); // "id — filename"
        }
        // REQ-060: resident-policy suffix — "(상주 유지)" for sticky,
        // "(사용 시 로드)" for everything else (an empty/unknown policy
        // normalizes to the on-use leg, matching the registry parser's evict
        // default).
        label += L" " + I18n::Get(ManagerPolicySuffixId(m->resource.eviction));
        // 261111_0001 U6 (v0.10.7, R1 P1-1): the ACTIVE binding is marked
        // distinctly (same "(...)" suffix grammar as the policy marker).
        // Same predicate as the activate helper (dblclk + [모델 설정]): the
        // binding id matches AND the user_gguf route is live, so a stale id
        // left over under another engine type never wears the marker.
        // Activation never mutates the residency hint it sits next to.
        if (st->config && st->config->user_model_id == m->id &&
            st->config->engine_type == "user_gguf") {
            label += L" " + I18n::Get(StringId::GgufManagerActiveSuffix);
        }
        const int row = static_cast<int>(
            ::SendMessageW(list, LB_ADDSTRING, 0,
                           reinterpret_cast<LPARAM>(label.c_str())));
        st->user_ids.push_back(m->id);
        ::SendMessageW(list, LB_SETITEMDATA, static_cast<WPARAM>(row),
                       static_cast<LPARAM>(st->user_ids.size() - 1));
    }
    const bool empty = st->user_ids.empty();
    ::ShowWindow(list, empty ? SW_HIDE : SW_SHOW);
    if (HWND e = ::GetDlgItem(dlg, IDC_MGR_EMPTY)) {
        ::ShowWindow(e, empty ? SW_SHOW : SW_HIDE);
    }
    if (!empty) {
        // LB_SETCURSEL is silent — it posts no LBN_SELCHANGE — so the sync
        // below is the only thing that re-enables the buttons after a rebuild.
        ::SendMessageW(list, LB_SETCURSEL, 0, 0);
    }
    // 260922_0001 A7: selection is the single source of truth for the action
    // pair (empty list, Ctrl+click deselection, post-rebuild auto-select).
    SyncManagerActionButtons(dlg, st);
}

// Returns the user_ids index of the selected row, or -1.
int SelectedUserIndex(HWND dlg, const ManagerDialogState* st) {
    HWND list = ::GetDlgItem(dlg, IDC_MGR_LIST);
    if (!list) return -1;
    const int sel = static_cast<int>(::SendMessageW(list, LB_GETCURSEL, 0, 0));
    if (sel < 0) return -1;
    const LPARAM data = ::SendMessageW(list, LB_GETITEMDATA, static_cast<WPARAM>(sel), 0);
    if (data < 0 || static_cast<size_t>(data) >= st->user_ids.size()) {
        return -1;
    }
    return static_cast<int>(data);
}

// 260922_0001 A7: the rename/delete pair is enabled only while a user-model
// row is selected, so the IDC_MGR_RENAME / IDC_MGR_DELETE handlers' silent
// `idx < 0` returns become defensive guards instead of dead-click paths.
// Called on every list rebuild and on LBN_SELCHANGE (Ctrl+click deselection
// yields -1 and greys both buttons out). Same "no callback -> disabled"
// precedent as IDC_MGR_ADD_FILE in WM_INITDIALOG.
void SyncManagerActionButtons(HWND dlg, ManagerDialogState* st) {
    const bool enabled = SelectedUserIndex(dlg, st) >= 0;
    if (HWND b = ::GetDlgItem(dlg, IDC_MGR_RENAME)) {
        ::EnableWindow(b, enabled ? TRUE : FALSE);
    }
    if (HWND b = ::GetDlgItem(dlg, IDC_MGR_DELETE)) {
        ::EnableWindow(b, enabled ? TRUE : FALSE);
    }
    // REQ-060 / 261129_0001: the activate button follows the same selection
    // gate — no selection is the clear disabled state. Deliberate distinct
    // source text (own variable/expression): the REQ-053 pin counts the pair's
    // exact EnableWindow call line and that count must stay two, so this
    // button cannot share the pair's line verbatim.
    if (HWND pb = ::GetDlgItem(dlg, IDC_MGR_ACTIVATE)) {
        ::EnableWindow(pb, SelectedUserIndex(dlg, st) >= 0 ? TRUE : FALSE);
    }
}

// REQ-048 R2-D: registry persistence with the RegisterUserGgufModel loud-
// failure discipline — SerializeRegistry's bare-filename refusal and every IO
// error surface a MessageBox + DIAG line and leave disk untouched.
//
// M1-09 A-5 (session 261203_0001): the persistence itself moved to
// engine_host_registry::UpdateRegistryTransaction. Every caller now passes a
// MERGE callback that mutates the FRESH in-gate document (never the dialog's
// in-memory snapshot), so a concurrent registration/edit is seen instead of
// clobbered; the dialog's copy is refreshed from the persisted document only
// after the write lands (state == disk stays the invariant). The pre-existing
// loud-failure surface is preserved byte-identically by the two helpers
// below: the LOCALAPPDATA-missing box (DIAG 002) and the
// SerializeRefused-vs-IoError boxes (DIAG 001/003).
bool ManagerRegistryDirLoud(HWND owner, std::filesystem::path* out_dir) {
    *out_dir = engine_host_registry::DefaultModelsDir();
    if (out_dir->empty()) {
        ::MessageBoxW(owner, I18n::Get(StringId::GgufManagerErrNoLocalappdata).c_str(),
                      I18n::Get(StringId::GgufManagerTitle).c_str(), MB_OK | MB_ICONERROR);
        DIAG_F("UI/GgufManager/002: LOCALAPPDATA missing; registry not written\n");
        return false;
    }
    return true;
}

// The SerializeRefused / IoError branches of the old WriteRegistryLoud,
// unchanged (message strings, titles and DIAG codes 001/003 byte-identical).
// Returns true only when the outcome is Ok — i.e. the document landed
// complete (IoError here also covers a gate that stayed busy past the
// 3,000 ms budget, fail closed with the bytes untouched).
bool ReportRegistryWriteFailure(HWND owner, engine_host_registry::WriteOutcome outcome) {
    const std::wstring title = I18n::Get(StringId::GgufManagerTitle);
    if (outcome == engine_host_registry::WriteOutcome::SerializeRefused) {
        ::MessageBoxW(owner, I18n::Get(StringId::GgufManagerErrSerialize).c_str(),
                      title.c_str(), MB_OK | MB_ICONERROR);
        DIAG_F("UI/GgufManager/001: SerializeRegistry refused (non-bare filename)\n");
        return false;
    }
    if (outcome != engine_host_registry::WriteOutcome::Ok) {
        ::MessageBoxW(owner, I18n::Get(StringId::GgufManagerErrWrite).c_str(),
                      title.c_str(), MB_OK | MB_ICONERROR);
        DIAG_F("UI/GgufManager/003: registry.json atomic write failed (IoError)\n");
        return false;
    }
    return true;
}

// M1-09 A-5: the in-gate reuse/bundled scan shared by both HF add paths. The
// decision comes from the FRESH document the transaction hands the callback
// (never the caller's snapshot), so a registration that landed concurrently
// is a reuse/refusal, never a duplicate append. `filename` is the bare store
// name the URL/download names. Returns the matching entry (bundled or user)
// or nullptr; the caller branches on entry->origin after the gate releases.
const engine_host_registry::ModelEntry* HfScanFreshForFile(
    const engine_host_registry::Registry& fresh, const std::string& filename) {
    for (const auto& m : fresh.models) {
        // V10F (261122_0002 P3-C4, G3-1): the reuse compare folds ASCII case
        // like the cleanup guard (IsRegisteredModelFile) does — the store is
        // a Windows volume, so a registered "Model.gguf" IS the file the
        // URL's "model.gguf" names.
        if (m.files.empty() || !ManagerFileNameMatches(m.files[0], filename)) {
            continue;
        }
        return &m;
    }
    return nullptr;
}

// 261111_0001 U6 (v0.10.7, R1 P1-4): the registration-time GGUF gate. Runs
// the bounded header probe (magic/version/counts + the general.architecture
// metadata key, never the tensor data) over `file`; on a structural failure
// surfaces the localized rejection and returns true, so the caller abandons
// the registration BEFORE any registry write or engine binding. Shape-only
// DIAG (verdict code + arch length, never paths/ids).
bool RejectInvalidGguf(HWND owner, const std::filesystem::path& file) {
    ggufvalidator::GgufHeaderInfo info;
    const auto verdict = ggufvalidator::ValidateGgufFile(file, &info);
    if (verdict == ggufvalidator::GgufValidationResult::Ok) {
        return false;
    }
    ::MessageBoxW(owner, I18n::Get(StringId::GgufInvalidModelBody).c_str(),
                  I18n::Get(StringId::GgufManagerTitle).c_str(),
                  MB_OK | MB_ICONERROR);
    DIAG_F("UI/GgufManager/021: GGUF validation refused registration "
           "(verdict=%d arch_len=%zu)\n",
           static_cast<int>(verdict), info.architecture.size());
    return true;
}

// REQ-050: shared registry loader for the manager dialog — used by
// WM_INITDIALOG AND the post-add reloads ([파일에서 추가…] / [Hugging
// Face에서 추가…] can both append/reuse an entry on disk, so the in-memory
// copy is refreshed from the file before the ListBox is rebuilt). Same
// loader discipline as RegisterUserGgufModel: a damaged/schema-rejected
// registry is a LOUD failure and is NEVER opened for editing. Returns false
// when the dialog must abort (the message was already shown).
bool LoadManagerRegistry(HWND dlg, ManagerDialogState* st) {
    auto res = engine_host_registry::LoadDefaultRegistry();
    if (res.status != engine_host_registry::LoadStatus::Ok &&
        res.status != engine_host_registry::LoadStatus::Missing) {
        ::MessageBoxW(dlg, I18n::Get(StringId::GgufManagerErrRegistryDamaged).c_str(),
                      I18n::Get(StringId::GgufManagerTitle).c_str(),
                      MB_OK | MB_ICONERROR);
        DIAG_F("UI/GgufManager/012: registry load status=%d; manager refused to open\n",
               static_cast<int>(res.status));
        return false;
    }
    if (res.status == engine_host_registry::LoadStatus::Missing) {
        res.registry.schema_version = engine_host_registry::kRegistrySchemaVersion;
    }
    st->registry = std::move(res.registry);
    return true;
}

// ==================== REQ-060: duplicate detection + cleanup ================

// One duplicate-candidate group: every store-dir file whose normalized stem
// AND byte size agree with at least one other file, of which at least one is
// referenced by a registry entry. `registered` counts the members that carry
// a registry entry; the unregistered members are the cleanup targets.
struct DupGroup {
    std::wstring stem;                // normalized stem (warning text)
    unsigned long long size = 0;      // byte size shared by every member
    std::vector<std::wstring> files;  // member file names (store-dir basenames)
    int registered = 0;               // members referenced by a registry entry
};

// REQ-060: ASCII lowercase fold for file-name keys (the store is a Windows
// volume — file-name lookup is case-insensitive; the normalized STEM match
// inherits that, while the byte-size compare stays exact).
std::wstring ManagerLower(std::wstring_view s) {
    std::wstring out(s);
    for (auto& ch : out) {
        if (ch >= L'A' && ch <= L'Z') {
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
        }
    }
    return out;
}

// REQ-060 M-1 fix: the guard delegates to IsRegisteredModelFile — EVERY
// registry entry (the bundled origin included) and every files[] slot, not
// only the user entries' files[0]. `name` is the raw store basename; the
// ASCII case-insensitive fold happens inside the helper. The cleanup path
// consults this immediately before acting, so a registered file can never
// become a deletion target.
bool IsRegisteredFile(const ManagerDialogState* st, const std::wstring& name) {
    return IsRegisteredModelFile(st->registry, name);
}

// REQ-060: scan the model store dir at dialog open. Only REGISTRATION-AFFORDED
// comparisons run: an unregistered file on disk is not reported on its own —
// it enters a group only by matching a registered sibling's normalized stem
// and size (or by forming an all-registered pair). A missing LOCALAPPDATA /
// store dir yields an empty result (the registry loader has already surfaced
// the loud failure in that case). Runs on the GUI thread; it only stats file
// sizes in a small local directory, never reads multi-GB contents.
std::vector<DupGroup> ScanModelDuplicates(const ManagerDialogState* st) {
    std::vector<DupGroup> groups;
    const std::filesystem::path models_dir = engine_host_registry::DefaultModelsDir();
    if (models_dir.empty()) {
        return groups;
    }
    std::error_code ec;
    if (!std::filesystem::is_directory(models_dir, ec) || ec) {
        return groups;
    }

    // Enumerate the store (top level): only .gguf files can be model
    // duplicates — registry.json / worker manifests never enter the compare.
    struct FileInfo {
        std::wstring name;
        std::wstring stem;
        unsigned long long size;
    };
    std::vector<FileInfo> infos;
    for (std::filesystem::directory_iterator it(models_dir, ec), end;
         !ec && it != end; it.increment(ec)) {
        std::error_code type_ec;
        if (!it->is_regular_file(type_ec) || type_ec) {
            continue;
        }
        const std::wstring name = it->path().filename().wstring();
        // ".gguf" tail, case-insensitive (HfDeriveFreshIdentity's policy).
        bool gguf = name.size() > 5;
        for (size_t i = 0; gguf && i < 5; ++i) {
            wchar_t c = name[name.size() - 5 + i];
            if (c >= L'A' && c <= L'Z') {
                c = static_cast<wchar_t>(c - L'A' + L'a');
            }
            gguf = c == L".gguf"[i];
        }
        if (!gguf) {
            continue;
        }
        std::error_code size_ec;
        const unsigned long long sz = it->file_size(size_ec);
        if (size_ec) {
            continue; // a vanished/latched file cannot be compared reliably
        }
        infos.push_back({name, ToUtf16(ManagerDuplicateStem(ToUtf8(name))), sz});
    }

    // Group by (normalized stem, size). The store holds tens of files at
    // most, so the pairwise grouping is trivial. A group needs >= 2 members
    // of which >= 1 registered to be a duplicate.
    for (size_t i = 0; i < infos.size(); ++i) {
        if (infos[i].stem.empty()) {
            continue; // consumed by an earlier group, or an empty stem
        }
        DupGroup g;
        g.stem = infos[i].stem;
        g.size = infos[i].size;
        g.files.push_back(infos[i].name);
        for (size_t j = i + 1; j < infos.size(); ++j) {
            if (infos[j].stem.empty()) {
                continue;
            }
            if (ManagerLower(infos[j].stem) == ManagerLower(g.stem) &&
                infos[j].size == g.size) {
                g.files.push_back(infos[j].name);
                infos[j].stem.clear(); // consumed
            }
        }
        infos[i].stem.clear();
        if (g.files.size() < 2) {
            continue;
        }
        for (const auto& f : g.files) {
            if (IsRegisteredFile(st, f)) {
                ++g.registered;
            }
        }
        if (g.registered >= 1) {
            groups.push_back(std::move(g));
        }
    }
    return groups;
}

// REQ-060: human size for the warning line — "5.7 GB" at and above 1 GiB
// (one decimal, the spec-example shape), whole MiB below.
std::wstring FormatDupSize(unsigned long long bytes) {
    wchar_t buf[32] = {};
    if (bytes >= 1ull * 1024 * 1024 * 1024) {
        std::swprintf(buf, 32, L"%.1f GB",
                      static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    } else {
        std::swprintf(buf, 32, L"%llu MB", bytes / (1024 * 1024));
    }
    return buf;
}

std::wstring ReplaceToken(std::wstring text, const std::wstring& token,
                          const std::wstring& value) {
    size_t pos = 0;
    while ((pos = text.find(token, pos)) != std::wstring::npos) {
        text.replace(pos, token.size(), value);
        pos += value.size();
    }
    return text;
}

// REQ-060: create (once) + show/hide the duplicate-warning pair and swap the
// top row between the add-method buttons (normal state) and the warning pair
// (duplicates present). Called at dialog open, after every cleanup, and (through
// RefreshManagerView) after every list MUTATION that can change the store's
// duplicate set — the add-file/add-HF registration flows and delete. With no
// duplicate group the dialog looks exactly like the REQ-050 shape.
void ApplyDuplicateWarning(HWND dlg, ManagerDialogState* st) {
    const std::vector<DupGroup> groups = ScanModelDuplicates(st);
    int targets = 0;
    for (const auto& g : groups) {
        for (const auto& f : g.files) {
            if (!IsRegisteredFile(st, f)) {
                ++targets; // unregistered members are the only cleanup targets
            }
        }
    }
    const bool active = !groups.empty();
    // Top-row swap: the add methods give way while the warning is up.
    if (HWND b = ::GetDlgItem(dlg, IDC_MGR_ADD_FILE)) {
        ::ShowWindow(b, active ? SW_HIDE : SW_SHOW);
    }
    if (HWND b = ::GetDlgItem(dlg, IDC_MGR_ADD_HF)) {
        ::ShowWindow(b, active ? SW_HIDE : SW_SHOW);
    }
    if (!active) {
        if (HWND w = ::GetDlgItem(dlg, IDC_MGR_DUP_WARN)) {
            ::ShowWindow(w, SW_HIDE);
        }
        if (HWND b = ::GetDlgItem(dlg, IDC_MGR_DEDUPE)) {
            ::ShowWindow(b, SW_HIDE);
        }
        return;
    }
    // Runtime creation — the kHfProgressRectDlu precedent: DLU rects mapped
    // through MapDialogRect (CreateWindowExW takes pixels), system STATIC /
    // BUTTON classes need no comctl registration.
    HINSTANCE inst = ::GetModuleHandleW(nullptr);
    // 261227 P1-17: the dialog font (WM_GETFONT on the shell, the same
    // EnsureRuntimeButton / CreateOpenAiPromptStrip idiom as the sibling
    // dialogs). Template items inherit it from the DLGTEMPLATE; a control
    // created here does NOT, so without the explicit WM_SETFONT the pair
    // rendered in the bitmap SYSTEM_FONT (the "bold 1985" look).
    const HFONT dlg_font = reinterpret_cast<HFONT>(
        ::SendMessageW(dlg, WM_GETFONT, 0, 0));
    bool created = false;
    auto ensure = [&](WORD id, LPCWSTR cls, DWORD style,
                      const RECT& dlu) -> HWND {
        if (HWND existing = ::GetDlgItem(dlg, id)) {
            return existing;
        }
        RECT rc = dlu;
        ::MapDialogRect(dlg, &rc);
        HWND ctl = ::CreateWindowExW(0, cls, nullptr, style, rc.left, rc.top,
                                     rc.right - rc.left, rc.bottom - rc.top, dlg,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                     inst, nullptr);
        if (ctl != nullptr) {
            created = true;
            if (dlg_font != nullptr) {
                ::SendMessageW(ctl, WM_SETFONT,
                               reinterpret_cast<WPARAM>(dlg_font), TRUE);
            }
        }
        return ctl;
    };
    HWND warn = ensure(IDC_MGR_DUP_WARN, L"STATIC",
                       WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE,
                       kDupWarningLabelRectDlu);
    HWND dedupe = ensure(IDC_MGR_DEDUPE, L"BUTTON",
                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                         kDupWarningButtonRectDlu);
    if (warn) {
        std::wstring text;
        for (const auto& g : groups) {
            std::wstring line = I18n::Get(StringId::GgufDuplicateWarning);
            line = ReplaceToken(line, L"{n}", g.stem);
            line = ReplaceToken(line, L"{s}", FormatDupSize(g.size));
            line = ReplaceToken(line, L"{c}", std::to_wstring(g.files.size()));
            if (!text.empty()) {
                text += L"; ";
            }
            text += line;
        }
        ::SetWindowTextW(warn, text.c_str());
        ::ShowWindow(warn, SW_SHOW);
    }
    if (dedupe) {
        ::SetWindowTextW(dedupe, I18n::Get(StringId::GgufManagerDedupe).c_str());
        // All-registered group: there is no unregistered side to clean —
        // the button stays gray until one registration is removed.
        ::EnableWindow(dedupe, targets > 0 ? TRUE : FALSE);
        ::ShowWindow(dedupe, SW_SHOW);
    }
    // 261227 P1-17: post-init dark chrome. ApplyGgufDarkChrome runs once at
    // the END of WM_INITDIALOG, so a pair created AFTER that pass (an
    // add/delete mutation through RefreshManagerView) never joined the
    // DarkMode_Explorer tree walk and stayed on the light classic theme.
    // Re-apply the file's single chrome entry point only then: during
    // WM_INITDIALOG chrome_applied is still false and the init pass that
    // follows already walks the tree, and once the pair exists every later
    // call finds it through GetDlgItem (created stays false), so this runs at
    // most once per dialog open. The theme colors are re-read (an active theme
    // switch between the open and the mutation is picked up), and the whole
    // child tree is repainted because the pair is created WS_VISIBLE (the
    // hub's live theme-refresh pairing, settings_hub_window.cpp:7235-7239).
    // High Contrast is left to the system palette (audit guardrail 1.2), which
    // is exactly what an unthemed control already renders as.
    if (created && st != nullptr && st->chrome_applied &&
        !ui::chrome::ShouldUseSystemHighContrastColors()) {
        ApplyGgufDarkChrome(dlg, ManagerDarkBrushes());
        // 261227 4F: late-created warning controls join the shared chrome too.
        if (warn) {
            ::SetWindowSubclass(warn, GgufStatusPillProc, kGgufStatusSubclass,
                               static_cast<DWORD_PTR>(
                                   dialogchrome::StatusPillKind::Warning));
        }
        GgufSubclassButton(dlg, IDC_MGR_DEDUPE,
                           dialogchrome::PushKind::Danger);
        ::RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
    if (!warn || !dedupe) {
        DIAG_F("UI/GgufManager/017: duplicate-warning control creation failed "
               "(warn=%p dedupe=%p)\n", static_cast<void*>(warn),
               static_cast<void*>(dedupe));
    }
}

// 261129_0001: forward declaration — the activation helper below re-selects
// through the shared helper defined further down (same pattern as the
// SyncManagerActionButtons forward declaration above RebuildManagerList).
void SelectManagerRowById(HWND dlg, ManagerDialogState* st, const std::string& id);

// 261129_0001 (urgent v0.10.11 replacement): the manager's ONE activation
// path, extracted VERBATIM from the 261111_0001 U6 LBN_DBLCLK arm so the new
// [모델 설정] action button and the list double-click cannot drift — the
// button is the same action at the same template slot the residency toggle
// used to occupy (that toggle mutated registry resource.eviction while
// reading like a load action; it is removed, see IDC_MGR_ACTIVATE).
//
// 261111_0001 U6 (v0.10.7, R1 P1-1): LBN_DBLCLK ACTIVATES the selected
// registered model — the missing switch among multiple user models. The
// binding rides the EXISTING config path (user_model_id +
// engine_type="user_gguf" + the runtime re-point); both the app (engine.cpp
// LocalSeamRequestModelId, REQ-060) and the host (host_main.cpp
// ResolveTranslatePin, REQ-055) read the pin LIVE per request, so the switch
// takes effect on the next translation — no restart, NO new IPC. The binding
// body is intentionally the same statement set as the add-pipeline reuse
// paths (HfPreFlight / HfRegisterDownloaded / RegisterUserGgufModel §5) so
// every route switches config identically. An already-active row re-selects
// without re-binding. This path NEVER writes the registry and NEVER touches
// resource.eviction — activation is a config binding, not a residency
// mutation. (Field map for the comments above and below: the per-entry
// residency flag is registry resource.eviction — display-only since
// 261129_0001, with no chat-UI writer left — while the tray's "번역 모델 로드
// 설정…" dialog edits the FAMILY load mode (engine_host.warmup,
// load-when-used vs preload) and never that per-entry flag.)
void ActivateSelectedUserModel(HWND dlg, ManagerDialogState* st) {
    const int idx = SelectedUserIndex(dlg, st);
    if (idx < 0) return;
    const std::string id = st->user_ids[static_cast<size_t>(idx)];
    const bool already_active =
        st->config->user_model_id == id &&
        st->config->engine_type == "user_gguf";
    if (!already_active) {
        std::string stem = id; // registry miss: the raw id never lies
        if (const auto* m = st->registry.FindModel(id)) {
            if (!m->files.empty()) {
                stem = ManagerModelStem(m->files[0]);
            }
        }
        st->config->SetUserModelId(id);
        st->config->SetEngineTypeName("user_gguf");
        st->engine->SetEngineType(EngineType::LocalLlama);
        // REQ-051 U-2: the display stem rides the switch.
        st->engine->SetUserModelDisplayStem(stem);
        st->config->SaveToFile();
        GgufShowStatusToast(dlg, st, I18n::Get(StringId::GgufManagerActivated));
        DIAG_F("UI/GgufManager/022: activated registered model "
               "(id_len=%zu)\n", id.size());
    }
    RebuildManagerList(dlg, st);
    // Re-select the activated row so the next action is obvious
    // (V10F G3-3: the shared re-select helper, same as the rename path).
    SelectManagerRowById(dlg, st, id);
    // LB_SETCURSEL posts no LBN_SELCHANGE, so the explicit sync is the only
    // re-enable here (the REQ-053 four-site pin counts this one).
    SyncManagerActionButtons(dlg, st);
}

// V10F (261122_0002 P3-C4, G1 + G3-3): the two manager-view refresh helpers.
//
// RefreshManagerView is the ONE post-mutation view update: rebuild the ListBox
// from the in-memory registry, then re-run the duplicate scan + top-row warning
// swap. The pre-fix code rebuilt the list after [파일에서 추가…] /
// [Hugging Face에서 추가…] / [삭제] but left the duplicate warning showing the
// state from dialog open, so a newly added duplicate was invisible (and a
// dissolved group's warning stayed up with a dead [중복 정리] button). The
// rename and activate paths (double-click + [모델 설정], 261129_0001)
// deliberately keep the rebuild-only call: they never change the registry's
// FILE set, so paying for the duplicate scan's disk stats there would be
// pure I/O.
//
// SelectManagerRowById re-selects the row whose registry id is `id` after a
// rebuild. LB_SETCURSEL posts no LBN_SELCHANGE, and every caller runs this
// right after RebuildManagerList (which already synced the action pair from its
// row-0 auto-select), so a re-select to another VALID row cannot change the
// buttons' enabled verdict — that is why this helper carries no
// SyncManagerActionButtons call of its own (the activate handler keeps its
// explicit sync; the REQ-053 pin counts exactly four sync call sites).
void SelectManagerRowById(HWND dlg, ManagerDialogState* st, const std::string& id) {
    HWND list = ::GetDlgItem(dlg, IDC_MGR_LIST);
    if (!list) return;
    const int count = static_cast<int>(::SendMessageW(list, LB_GETCOUNT, 0, 0));
    for (int row = 0; row < count; ++row) {
        const LPARAM data =
            ::SendMessageW(list, LB_GETITEMDATA, static_cast<WPARAM>(row), 0);
        if (data >= 0 && static_cast<size_t>(data) < st->user_ids.size() &&
            st->user_ids[static_cast<size_t>(data)] == id) {
            ::SendMessageW(list, LB_SETCURSEL, static_cast<WPARAM>(row), 0);
            break;
        }
    }
}

void RefreshManagerView(HWND dlg, ManagerDialogState* st) {
    RebuildManagerList(dlg, st);
    ApplyDuplicateWarning(dlg, st);
}

// REQ-060: [중복 정리] — move ONLY the unregistered side of each duplicate
// group to the Recycle Bin (SHFileOperationW FO_DELETE with FOF_ALLOWUNDO).
// FOF_ALLOWUNDO is best-effort only: when the Recycle Bin cannot take a
// file (bin disabled or over quota — common for ~1.9 GB GGUF copies) the
// shell falls back to a PERMANENT delete, and FOF_NO_UI (which includes
// FOF_NOCONFIRMATION) would do that with no warning at all. The
// FOF_WANTNUKEWARNING flag below partially overrides FOF_NOCONFIRMATION in
// exactly that case, so a permanent delete happens only after the user
// confirms the shell's warning; a declined warning lands in the
// fAnyOperationsAborted quiet no-op path at the end. The registry snapshot
// is RELOADED from disk at click time (registry.json is a multi-writer
// document, M7 A-2) and every target is then re-checked against that fresh
// snapshot immediately before the operation, so registered files are not in
// the target set by construction.
void RunDuplicateCleanup(HWND dlg, ManagerDialogState* st) {
    const std::wstring title = I18n::Get(StringId::GgufManagerTitle);
    const std::filesystem::path models_dir = engine_host_registry::DefaultModelsDir();
    if (models_dir.empty()) {
        ::MessageBoxW(dlg, I18n::Get(StringId::GgufManagerErrNoLocalappdata).c_str(),
                      title.c_str(), MB_OK | MB_ICONERROR);
        return;
    }
    // REQ-060 L-3 fix (security review round, session 261009_0001): the
    // dialog-lifetime snapshot was taken at WM_INITDIALOG / after the add
    // flows, but a sibling Emebala app or the installer can register the
    // very duplicate copy between the dialog open and this click — the stale
    // snapshot would then recycle a now-registered file and leave its entry
    // dangling (engine answers model_missing). Reload the LIVE registry at
    // click time through the same loud-failure loader as the dialog open; a
    // damaged/schema-rejected document aborts the cleanup (fail-closed) with
    // the loader's error message already shown.
    if (!LoadManagerRegistry(dlg, st)) {
        return;
    }
    const std::vector<DupGroup> groups = ScanModelDuplicates(st);
    std::vector<std::wstring> targets;
    for (const auto& g : groups) {
        for (const auto& f : g.files) {
            if (!IsRegisteredFile(st, f)) {
                targets.push_back(f);
            }
        }
    }
    if (targets.empty()) {
        return; // every copy is registered: nothing the cleanup may touch
    }
    // SHFileOperationW pFrom: a double-NUL-terminated multi-path list.
    std::wstring from;
    for (const auto& f : targets) {
        from += (models_dir / f).wstring();
        from.push_back(L'\0');
    }
    from.push_back(L'\0');
    SHFILEOPSTRUCTW op = {};
    op.hwnd = dlg;
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    // FOF_WANTNUKEWARNING partially cancels FOF_NOCONFIRMATION (which
    // FOF_NO_UI includes) for the Recycle-Bin-full fallback: a permanent
    // delete then requires the user's confirmation, and a decline aborts
    // quietly through fAnyOperationsAborted below.
    op.fFlags = FOF_ALLOWUNDO | FOF_NO_UI | FOF_WANTNUKEWARNING; // Bin; nuke needs a user-confirmed warning
    const int rc = ::SHFileOperationW(&op);
    if (rc == 0 && !op.fAnyOperationsAborted) {
        GgufShowStatusToast(dlg, st, I18n::Get(StringId::GgufManagerDedupeDone));
        DIAG_F("UI/GgufManager/018: duplicate cleanup moved %zu file(s) to the "
               "Recycle Bin\n", targets.size());
    } else if (rc != 0) {
        ::MessageBoxW(dlg, I18n::Get(StringId::GgufManagerDedupeFailed).c_str(),
                      title.c_str(), MB_OK | MB_ICONWARNING);
        DIAG_F("UI/GgufManager/019: duplicate cleanup failed (rc=%d aborted=%d "
               "targets=%zu)\n", rc, op.fAnyOperationsAborted ? 1 : 0,
               targets.size());
    }
    // Aborted by the shell is a quiet no-op (same discipline as a declined
    // confirmation; with FOF_WANTNUKEWARNING this also covers a declined
    // Recycle-Bin-full permanent-delete warning); success and failure both
    // refresh from the live store (list + duplicate warning in one step).
    RefreshManagerView(dlg, st);
}

INT_PTR CALLBACK RenameModelProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_INITDIALOG: {
        auto* st = reinterpret_cast<RenameDialogState*>(lp);
        ::SetWindowLongPtrW(dlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        st->creation_dpi = dialogchrome::DpiOfWindow(dlg);
        st->dpi = st->creation_dpi;
        GgufRefreshDialogFont(dlg, st, st->dpi);
        if (HWND edit = ::GetDlgItem(dlg, IDC_RENAME_EDIT)) {
            ::SetWindowTextW(edit, st->initial.c_str());
            ::SendMessageW(edit, EM_SETSEL, 0, -1); // pre-select: typing replaces
        } else {
            DIAG_F("UI/GgufManager/005: IDC_RENAME_EDIT control missing after dialog init\n");
        }
        // 261128_0001 (core-dialog chrome): applied before the 261227 4F kit
        // so every control is inside the DarkMode_Explorer tree walk.
        ApplyGgufDarkChrome(dlg, RenameDarkBrushes());
        // 261227 4F: shared chrome is installed after all template controls exist.
        if (!ui::chrome::ShouldUseSystemHighContrastColors()) {
            const ui::ThemeTokens& t = ui::GetActiveTheme();
            dialogchrome::ApplyDialogChrome(dlg, t, t.chrome.dwm_corner_preference);
            GgufSubclassButton(dlg, IDOK, dialogchrome::PushKind::Primary);
            GgufSubclassButton(dlg, IDCANCEL, dialogchrome::PushKind::Normal);
            GgufSubclassEdit(dlg, IDC_RENAME_EDIT);
            dialogchrome::SetDialogRelayoutHook(dlg, GgufRenameRelayout);
            GgufClampDialog(dlg);
        }
        return TRUE;
    }
    case WM_DPICHANGED:
        // 261227 FR-W4-3: normal chrome owns one relayout; fallback covers HC.
        GgufRunDpiFallbackRelayout(dlg, GgufRenameRelayout, HIWORD(wp));
        GgufClampDialog(dlg);
        return FALSE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_RENAME_EDIT:
            if (HIWORD(wp) == EN_CHANGE) {
                auto* st = reinterpret_cast<RenameDialogState*>(
                    ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
                if (st != nullptr && st->invalid) {
                    st->invalid = false;
                    if (HWND prompt = ::GetDlgItem(dlg, IDC_RENAME_PROMPT)) {
                        ::SetWindowTextW(prompt,
                            I18n::Get(StringId::GgufManagerRenameBody).c_str());
                        ::InvalidateRect(prompt, nullptr, TRUE);
                    }
                }
                return TRUE;
            }
            break;
        case IDOK: {
            auto* st = reinterpret_cast<RenameDialogState*>(
                ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
            if (st == nullptr) return FALSE;
            st->result = GetCtrlText(dlg, IDC_RENAME_EDIT);
            const std::string new_id = ToUtf8(st->result);
            if (new_id == st->current_id) {
                ::EndDialog(dlg, IDCANCEL);
                return TRUE;
            }
            const GgufModelIdError verr = st->registry != nullptr
                ? ValidateUserModelId(new_id, *st->registry, st->current_id)
                : GgufModelIdError::Empty;
            if (verr != GgufModelIdError::Ok) {
                st->invalid = true;
                if (HWND prompt = ::GetDlgItem(dlg, IDC_RENAME_PROMPT)) {
                    ::SetWindowTextW(prompt,
                        I18n::Get(StringId::GgufManagerRenameInvalid).c_str());
                    ::InvalidateRect(prompt, nullptr, TRUE);
                }
                if (HWND edit = ::GetDlgItem(dlg, IDC_RENAME_EDIT)) {
                    ::SetFocus(edit);
                    ::SendMessageW(edit, EM_SETSEL, 0, -1);
                }
                DIAG_F("UI/GgufManager/006: rename rejected inline (len=%zu err=%d)\n",
                       new_id.size(), static_cast<int>(verr));
                return TRUE;
            }
            ::EndDialog(dlg, IDOK);
            return TRUE;
        }
        case IDCANCEL:
            ::EndDialog(dlg, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        if (ui::chrome::ShouldUseSystemHighContrastColors()) return FALSE;
        HBRUSH brush =
            RenameDarkBrushes().HandleCtlColor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        if (brush == nullptr) {
            return FALSE;
        }
        auto* st = reinterpret_cast<RenameDialogState*>(
            ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
        if (msg == WM_CTLCOLORSTATIC && st != nullptr && st->invalid &&
            reinterpret_cast<HWND>(lp) == ::GetDlgItem(dlg, IDC_RENAME_PROMPT)) {
            ::SetTextColor(reinterpret_cast<HDC>(wp),
                           GgufGdiColor(ui::GetActiveTheme().danger_ink));
        }
        return reinterpret_cast<INT_PTR>(brush);
    }
    case WM_DESTROY:
        RenameDarkBrushes().Reset();
        if (auto* st = reinterpret_cast<RenameDialogState*>(
                ::GetWindowLongPtrW(dlg, GWLP_USERDATA))) {
            dialogchrome::SetDialogRelayoutHook(dlg, nullptr);
            GgufRestoreDialogFont(dlg, st);
        }
        return FALSE;
    }
    return FALSE;
}

// REQ-048 R2-D: rename prompt template — 1 prompt label + 1 edit + OK/Cancel.
// Anonymous namespace (only the manager proc uses it); BuildGgufManagerTemplate
// below stays namespace-scope for the unit-suite byte-walk, mirroring the
// BuildOpenAiTemplate split precedent.
void BuildGgufRenameTemplate(TemplateBuilder& tb) {
    const DWORD LBL = WS_CHILD | WS_VISIBLE;
    const DWORD EDT = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
    const WORD STATIC_CLS = 0x0082;  // "STATIC"
    const WORD EDIT_CLS   = 0x0081;  // "EDIT"
    const WORD BTN_CLS    = 0x0080;  // "BUTTON"

    tb.AddItem(LBL, 8, 5, 204, 9, IDC_RENAME_PROMPT, STATIC_CLS,
               I18n::Get(StringId::GgufManagerRenameBody));
    // 261227 4F: long ids scroll inside the field instead of being clipped.
    tb.AddItem(EDT | ES_AUTOHSCROLL, 8, 16, 204, 12, IDC_RENAME_EDIT, EDIT_CLS, L"");
    // REQ-052: localized captions (the generic DialogOk/DialogCancel pair) —
    // the pre-fix hardcoded English literals stayed English in every
    // non-English UI.
    tb.AddItem(BTN | BS_DEFPUSHBUTTON, 110, 34, 48, 13, IDOK, BTN_CLS,
               I18n::Get(StringId::DialogOk));
    tb.AddItem(BTN, 164, 34, 48, 13, IDCANCEL, BTN_CLS,
               I18n::Get(StringId::DialogCancel));
}

// Opens the rename prompt once. Validation is inline in RenameModelProc, so an
// invalid id never closes and reopens the modal loop. Returns true only after a
// fresh-registry rename transaction has persisted.
bool RunRenameFlow(HWND dlg, ManagerDialogState* st, const std::string& old_id,
                   std::string* applied_new_id) {
    const std::wstring title = I18n::Get(StringId::GgufManagerTitle);
    RenameDialogState rs;
    rs.initial = ToUtf16(old_id);
    rs.registry = &st->registry;
    rs.current_id = old_id;
    const std::wstring dlg_title = I18n::Get(StringId::GgufManagerRenameTitle);
    TemplateBuilder tb;
    tb.Begin(dlg_title, 220, 54, /*itemCount=*/4);
    BuildGgufRenameTemplate(tb);
    const INT_PTR rc = ::DialogBoxIndirectParamW(
        ::GetModuleHandleW(nullptr), tb.Get(), dlg, RenameModelProc,
        reinterpret_cast<LPARAM>(&rs));
    if (rc != IDOK) {
        return false; // Cancel, no-op, or dialog failure: nothing applied
    }
    const std::string new_id = ToUtf8(rs.result);
    if (new_id == old_id) return false;
    const GgufModelIdError verr =
        ValidateUserModelId(new_id, st->registry, old_id);
    if (verr != GgufModelIdError::Ok) {
        DIAG_F("UI/GgufManager/006: rename rejected after inline validation (len=%zu err=%d)\n",
               new_id.size(), static_cast<int>(verr));
        return false;
    }
    // M1-09 A-5: mutate the FRESH in-gate document (never a snapshot
    // copy), so a concurrent edit is seen instead of clobbered. The
    // dialog's in-memory copy is refreshed from the persisted document
    // only after the write lands (state == disk stays the invariant).
    std::filesystem::path models_dir;
    if (!ManagerRegistryDirLoud(dlg, &models_dir)) {
        return false;
    }
    enum class RenameGate { Wrote, IdTaken, EntryMissing, Damaged };
    RenameGate gate = RenameGate::Wrote;
    engine_host_registry::Registry persisted;
    const auto outcome = engine_host_registry::UpdateRegistryTransaction(
        models_dir,
        [&](engine_host_registry::Registry& fresh,
            engine_host_registry::LoadStatus status) {
            using MV = engine_host_registry::MergeVerdict;
            if (status != engine_host_registry::LoadStatus::Ok &&
                status != engine_host_registry::LoadStatus::Missing) {
                gate = RenameGate::Damaged;
                return MV::Abort; // damaged fresh doc: never overwritten
            }
            if (fresh.FindModel(new_id) != nullptr) {
                gate = RenameGate::IdTaken; // taken after the UI-copy check
                return MV::Abort;
            }
            if (!RenameUserModelEntry(fresh, old_id, new_id)) {
                gate = RenameGate::EntryMissing;
                return MV::Abort;
            }
            persisted = fresh;
            return MV::Write;
        });
    if (gate == RenameGate::Damaged) {
        ::MessageBoxW(dlg, I18n::Get(StringId::GgufManagerErrRegistryDamaged).c_str(),
                      title.c_str(), MB_OK | MB_ICONERROR);
        DIAG_F("UI/GgufManager/015: rename refused (damaged registry, disk untouched)\n");
        return false;
    }
    if (gate == RenameGate::IdTaken) {
        ::MessageBoxW(dlg, I18n::Get(StringId::GgufManagerRenameInvalid).c_str(),
                      title.c_str(), MB_OK | MB_ICONWARNING);
        DIAG_F("UI/GgufManager/016: rename rejected (id taken concurrently new=%s len=%zu)\n",
               new_id.c_str(), new_id.size());
        return false;
    }
    if (gate == RenameGate::EntryMissing) {
        DIAG_F("UI/GgufManager/007: rename lost the source entry (id=%s)\n",
               old_id.c_str());
        return false;
    }
    if (!ReportRegistryWriteFailure(dlg, outcome)) {
        return false;
    }
    st->registry = std::move(persisted);
    if (st->config->user_model_id == old_id) {
        st->config->SetUserModelId(new_id);
        st->config->SaveToFile();
    }
    GgufShowStatusToast(dlg, st, I18n::Get(StringId::GgufManagerDone));
    DIAG_F("UI/GgufManager/010: renamed model %s -> %s\n",
           old_id.c_str(), new_id.c_str());
    *applied_new_id = new_id;
    return true;
}

// ==================== REQ-050: Hugging Face add dialog =====================

struct HfAddDialogState : GgufDialogFontState {
    AppConfig* config = nullptr;
    TranslationManager* engine = nullptr;
    // 261227 4F: cancel is a visible phase; the GUI never joins on IDCANCEL.
    enum class Phase { Idle, Downloading, Cancelling };
    Phase phase = Phase::Idle;
    // The download pumps on a worker thread; joined on EVERY dialog exit path
    // before EndDialog, so this state (the caller's stack) can never dangle.
    std::atomic<bool> cancel{false};
    std::thread worker;
    bool worker_running = false;
    bool registered = false; // out: a model was registered (or reused)
    // V10F (261122_0002 P3-C4, G2): the runtime progress bar's mode. The bar is
    // created with PBS_MARQUEE and PBM_SETMARQUEE TRUE (unknown length); the
    // first determinate percent clears the PBS_MARQUEE STYLE once (a plain
    // PBM_SETMARQUEE FALSE leaves the marquee animation in charge, so
    // PBM_SETPOS/PBM_SETRANGE32 had no visible effect and the bar kept sweeping
    // while the status line said "42%"). Tracked per dialog so the style is
    // touched exactly once per transition, never on every progress tick.
    bool marquee_active = false;
    // Written by the worker before its final kHfMsgDone post; read by the GUI
    // thread only after the join (join is the happens-before edge).
    std::wstring worker_url;
    std::filesystem::path worker_tmp;
    std::string worker_filename;
    // REQ-052: the in-flight connect/request handles, published by the worker
    // so the IDCANCEL path can abort a blocked WinHTTP call — closing an
    // HINTERNET from another thread is the documented abort for a pending
    // operation (the pre-fix design joined the worker while it could sit in
    // WinHttpReadData for the whole 60s receive timeout -> GUI freeze). A
    // slot is nulled under the mutex BEFORE its close and whoever clears it
    // owns the single close, so no handle is double-closed and the worker
    // never uses a handle after the cancel path closed it (every post-close
    // API call fails, so the loop breaks out; the cancel poll sits at the
    // loop top).
    std::mutex hf_handles_mutex;
    HINTERNET hf_connect = nullptr;
    HINTERNET hf_request = nullptr;
};

void HfJoinWorker(HfAddDialogState* st) {
    if (st->worker.joinable()) {
        st->worker.join();
    }
    st->worker_running = false;
}

// REQ-052: single-owner close for a handle published in the dialog state.
// The slot is returned to nullptr under the mutex BEFORE the close; when the
// slot no longer holds `h`, the cancel path already closed it and this side
// must not (exactly-once close across the worker's deleters and the GUI
// cancel path). A null st/slot (the session handle is worker-local) means
// this side always closes.
void HfClearSlot(HfAddDialogState* st, HINTERNET HfAddDialogState::*slot,
                 HINTERNET h) {
    if (!h) {
        return;
    }
    bool mine = true;
    if (st != nullptr && slot != nullptr) {
        mine = false;
        {
            std::lock_guard<std::mutex> lk(st->hf_handles_mutex);
            if (st->*slot == h) {
                st->*slot = nullptr;
                mine = true;
            }
        }
    }
    if (mine) {
        ::WinHttpCloseHandle(h);
    }
}

struct HfScopedHandleDeleter {
    HfAddDialogState* st = nullptr;              // REQ-052: published-slot owner
    HINTERNET HfAddDialogState::*slot = nullptr; // (null => worker-local handle)
    void operator()(HINTERNET h) const {
        HfClearSlot(st, slot, h);
    }
};
using HfScopedHInternet = std::unique_ptr<void, HfScopedHandleDeleter>;

// REQ-050: https-only, host-pinned download worker (the
// engine_host_bootstrap_client::HttpsDownloadToFile discipline, extended for
// multi-GB model files: Content-Length progress, a 20 GB sanity cap, cancel
// polling, generous per-call io timeouts). Runs entirely on the worker
// thread; reports through VALUE-ONLY kHfMsgProgress / kHfMsgDone posts (no
// pointer crosses PostMessageW — the SEC-ADJ house contract) and never
// touches GUI objects or config. The temp <target>.download is deleted on
// every failure AND cancel path; the GUI thread moves it to the final name
// after a verified-complete exit.
//
// Redirect handling (V10F-R1 F-15): huggingface.co resolve URLs answer 302 ->
// the HF CDN. The session's redirect policy is pinned to NEVER (fail-closed on
// the SetOption result) and the 3xx hops are followed ONLY by the explicit
// allowlisted loop inside — https scheme gate + HF-CDN host allowlist + hop
// cap + cancel polls between hops (the update_checker SplitHttpsUrl /
// IsAllowedUpdateHost pattern; the WinHTTP default auto-follow can never bypass
// the gate because the policy is pinned).
void HfDownloadWorker(HWND dlg, HfAddDialogState* st) {
    int code = 1; // 0 complete / 1 failed / 2 cancelled by the user
    unsigned long long got = 0;
    unsigned long long advertised = 0;

    std::error_code ec;
    std::filesystem::remove(st->worker_tmp, ec); // clear any stale temp

    { // stream scope: the ofstream must close before the completion post
        std::ofstream out(st->worker_tmp, std::ios::binary | std::ios::trunc);
        bool ok = static_cast<bool>(out);
        if (!ok) {
            DIAG_F("UI/HfAdd/001: temp file open failed (path_len=%zu)\n",
                   st->worker_tmp.wstring().size());
        } else {
            // The normalizer guarantees the canonical pinned prefix, so the
            // remainder is the request path (<repo>/resolve/<rev>/<file>).
            constexpr std::size_t kPrefixLen = 23; // "https://huggingface.co/"
            static_assert(kPrefixLen == std::wstring_view(L"https://huggingface.co/").size());
            const wchar_t* path = st->worker_url.c_str() + kPrefixLen;
            // V10F (261122_0002 P3-C4, G3-4): the request target must be
            // percent-encoded. A show_file_info URL is decoded by
            // NormalizeHfUrl (a space, a UTF-8 filename), so the raw path can
            // carry bytes WinHTTP cannot put on a request line — the request
            // then fails with a server 400 (or, once registered, a 404 probe).
            // Encoding happens HERE only, after the validators ran, so
            // NormalizeHfUrl / IsHfResolveUrl keep the decoded form.
            const std::wstring request_path =
                ToUtf16(HfPercentEncodeRequestPath(ToUtf8(path)));
            HfScopedHInternet session(::WinHttpOpen(
                L"EmebalaChat/1.0 (gguf-model-manager)",
                WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
            if (session) {
                // Multi-GB models need generous per-call budgets (the
                // bootstrap's 15s receive timeout suits small manifests
                // only): resolve/connect 10s, send 30s, receive 60s.
                ::WinHttpSetTimeouts(session.get(), 10000, 10000, 30000, 60000);
                // 270101 W1R-SEC10 (CWE-327 / CWE-400): the uniform WinHTTP
                // hardening the other clients carry — TLS 1.2 | 1.3 floor
                // (ERROR_INVALID_PARAMETER on pre-TLS1.3 builds falls back to
                // TLS 1.2 only; every other failure fails closed) and a 64 KiB
                // response-header cap. Fail-closed like the redirect pin: a
                // refused option kills the session.
                {
                    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
                    protocols |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#else
                    protocols |= 0x00002000u; // TLS 1.3 flag value on older SDK headers
#endif
                    if (!::WinHttpSetOption(session.get(),
                                            WINHTTP_OPTION_SECURE_PROTOCOLS,
                                            &protocols, sizeof(protocols))) {
                        const DWORD tls_err = ::GetLastError();
                        if (tls_err == ERROR_INVALID_PARAMETER) {
                            DWORD tls12_only = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
                            if (!::WinHttpSetOption(session.get(),
                                                    WINHTTP_OPTION_SECURE_PROTOCOLS,
                                                    &tls12_only, sizeof(tls12_only))) {
                                DIAG_F("UI/HfAdd/027: TLS 1.2 floor refused (GLE %lu); failing closed\n",
                                       ::GetLastError());
                                session.reset();
                            }
                        } else {
                            DIAG_F("UI/HfAdd/027: WINHTTP_OPTION_SECURE_PROTOCOLS refused (GLE %lu); failing closed\n",
                                   tls_err);
                            session.reset();
                        }
                    }
                }
                if (session) {
                    DWORD max_header_bytes = 64u * 1024u;
                    if (!::WinHttpSetOption(session.get(),
                                            WINHTTP_OPTION_MAX_RESPONSE_HEADER_SIZE,
                                            &max_header_bytes,
                                            sizeof(max_header_bytes))) {
                        DIAG_F("UI/HfAdd/028: WINHTTP_OPTION_MAX_RESPONSE_HEADER_SIZE refused (GLE %lu); failing closed\n",
                               ::GetLastError());
                        session.reset();
                    }
                }
                // V10F-R1 F-15: pin the redirect policy to NEVER so a 3xx is
                // handled ONLY by the explicit allowlisted follower below —
                // the WinHTTP default (auto-follow up to 5 hops) would bypass
                // the gate entirely. Fail-closed: a SetOption failure kills
                // the session, every downstream handle creation fails, and
                // the download refuses (the update_checker PinRedirectPolicyNever
                // discipline, with the result checked).
                DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
                if (!::WinHttpSetOption(session.get(), WINHTTP_OPTION_REDIRECT_POLICY,
                                        &redirect_policy, sizeof(redirect_policy))) {
                    DIAG_F("UI/HfAdd/022: redirect-policy pin refused (GLE %lu); failing closed\n",
                           ::GetLastError());
                    session.reset();
                }
            }
            // REQ-052: connect/request publish into the dialog state as soon as
            // they exist, so the IDCANCEL path can close them and abort a
            // blocked call (the single-owner HfClearSlot protocol clears the
            // slot before either side closes).
            // REQ-052 integration fix: unique_ptr<void, Deleter> needs the
            // pointer argument (nullptr — the handle arrives via reset());
            // the deleter-only form never compiled (C2664).
            HfScopedHInternet connect(nullptr, HfScopedHandleDeleter{
                st, &HfAddDialogState::hf_connect});
            if (session) {
                connect.reset(::WinHttpConnect(session.get(), L"huggingface.co",
                                               INTERNET_DEFAULT_HTTPS_PORT, 0));
                if (connect) {
                    std::lock_guard<std::mutex> lk(st->hf_handles_mutex);
                    st->hf_connect = connect.get();
                }
            }
            HfScopedHInternet request(nullptr, HfScopedHandleDeleter{
                st, &HfAddDialogState::hf_request});
            if (connect) {
                request.reset(::WinHttpOpenRequest(connect.get(), L"GET",
                                                   request_path.c_str(),
                                                   nullptr, WINHTTP_NO_REFERER,
                                                   WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                   WINHTTP_FLAG_SECURE));
                if (request) {
                    std::lock_guard<std::mutex> lk(st->hf_handles_mutex);
                    st->hf_request = request.get();
                }
            }
            ok = request != nullptr;
            if (ok) {
                ok = ::WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS,
                                          0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) != FALSE;
            }
            if (ok) {
                ok = ::WinHttpReceiveResponse(request.get(), nullptr) != FALSE;
            }
            if (ok) {
                DWORD status = 0;
                DWORD sz = sizeof(status);
                ::WinHttpQueryHeaders(request.get(),
                    WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                    WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
                // V10F-R1 F-15: 301/302/303/307/308 are followed ONLY by the
                // explicit allowlisted hop loop below — the session policy is
                // pinned to NEVER (above), so WinHTTP cannot auto-follow and
                // bypass the gate. Every hop re-targets through
                // SplitHfRedirectLocation + IsAllowedHfDownloadHost (https AND
                // Hugging Face's own CDN only), with the Location path kept
                // VERBATIM — the CDN URL is already wire-encoded and carries
                // the signed query, so it must NOT go through the percent
                // encoder the initial decoded path uses. The cancel poll runs
                // between hops, and the whole follower completes BEFORE the
                // downloaded bytes reach the structural GGUF gate in
                // HfRegisterDownloaded.
                if (status == 301 || status == 302 || status == 303 ||
                    status == 307 || status == 308) {
                    wchar_t location[2048] = {};
                    DWORD loc_sz = sizeof(location);
                    const BOOL have_loc =
                        ::WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_LOCATION,
                                              WINHTTP_HEADER_NAME_BY_INDEX,
                                              location, &loc_sz,
                                              WINHTTP_NO_HEADER_INDEX) != FALSE;
                    // Close this hop's handles (request first: it references
                    // the connect; the slot deleters keep exactly-once close
                    // across the worker and the cancel path).
                    request.reset(nullptr);
                    connect.reset(nullptr);
                    if (!have_loc) {
                        DIAG_F("UI/HfAdd/023: redirect without a Location header; failing closed\n");
                        ok = false;
                    } else {
                        std::string redir_host, redir_path;
                        // Fail-closed: a non-https target, a userinfo/port-
                        // bearing host, or ANY host outside the HF CDN
                        // allowlist kills the download right here.
                        if (!SplitHfRedirectLocation(ToUtf8(location), &redir_host,
                                                     &redir_path) ||
                            !IsAllowedHfDownloadHost(redir_host)) {
                            DIAG_F("UI/HfAdd/024: redirect target refused (host_len=%zu)\n",
                                   redir_host.size());
                            ok = false;
                        } else {
                            std::wstring cur_host = ToUtf16(redir_host);
                            std::wstring cur_path = ToUtf16(redir_path);
                            // The initial request above + at most 5 explicit
                            // follows, the same bound WinHTTP's default policy
                            // used. Each hop publishes its handles into the
                            // REQ-052 slots so the cancel path aborts a blocked
                            // call on EVERY hop.
                            for (int hop = 1; hop < 6 && ok; ++hop) {
                                if (st->cancel.load(std::memory_order_relaxed)) {
                                    code = 2;
                                    ok = false;
                                    break;
                                }
                                request.reset(nullptr);
                                connect.reset(::WinHttpConnect(
                                    session.get(), cur_host.c_str(),
                                    INTERNET_DEFAULT_HTTPS_PORT, 0));
                                if (connect) {
                                    std::lock_guard<std::mutex> lk(st->hf_handles_mutex);
                                    st->hf_connect = connect.get();
                                }
                                if (connect) {
                                    request.reset(::WinHttpOpenRequest(
                                        connect.get(), L"GET", cur_path.c_str(),
                                        nullptr, WINHTTP_NO_REFERER,
                                        WINHTTP_DEFAULT_ACCEPT_TYPES,
                                        WINHTTP_FLAG_SECURE));
                                    if (request) {
                                        std::lock_guard<std::mutex> lk(st->hf_handles_mutex);
                                        st->hf_request = request.get();
                                    }
                                }
                                ok = request != nullptr;
                                if (!ok) break;
                                if (::WinHttpSendRequest(
                                        request.get(), WINHTTP_NO_ADDITIONAL_HEADERS,
                                        0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) == FALSE ||
                                    ::WinHttpReceiveResponse(request.get(), nullptr) ==
                                        FALSE) {
                                    ok = false;
                                    break;
                                }
                                DWORD hop_status = 0;
                                DWORD hop_sz = sizeof(hop_status);
                                ::WinHttpQueryHeaders(
                                    request.get(),
                                    WINHTTP_QUERY_STATUS_CODE |
                                        WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &hop_status, &hop_sz,
                                    WINHTTP_NO_HEADER_INDEX);
                                if (hop_status == 301 || hop_status == 302 ||
                                    hop_status == 303 || hop_status == 307 ||
                                    hop_status == 308) {
                                    wchar_t hop_loc[2048] = {};
                                    DWORD hop_loc_sz = sizeof(hop_loc);
                                    const BOOL hop_have_loc =
                                        ::WinHttpQueryHeaders(
                                            request.get(), WINHTTP_QUERY_LOCATION,
                                            WINHTTP_HEADER_NAME_BY_INDEX, hop_loc,
                                            &hop_loc_sz,
                                            WINHTTP_NO_HEADER_INDEX) != FALSE;
                                    request.reset(nullptr);
                                    connect.reset(nullptr);
                                    std::string next_host, next_path;
                                    if (!hop_have_loc ||
                                        !SplitHfRedirectLocation(
                                            ToUtf8(hop_loc), &next_host, &next_path) ||
                                        !IsAllowedHfDownloadHost(next_host)) {
                                        DIAG_F("UI/HfAdd/025: redirect hop %d refused; failing closed\n",
                                               hop);
                                        ok = false;
                                        break;
                                    }
                                    cur_host = ToUtf16(next_host);
                                    cur_path = ToUtf16(next_path);
                                    continue;
                                }
                                if (hop_status != 200) {
                                    DIAG_F("UI/HfAdd/002: HF download HTTP %lu (path_len=%zu)\n",
                                           hop_status, st->worker_url.size());
                                    ok = false;
                                }
                                break; // 200 (streamed below) or terminal status
                            }
                            if (ok && !request) {
                                // Every hop redirected and the 5-hop cap ran
                                // out with the last hop's handles already
                                // closed: fail closed instead of streaming
                                // from a null request.
                                DIAG_F("UI/HfAdd/026: redirect hop cap exhausted; failing closed\n");
                                ok = false;
                            }
                        }
                    }
                } else if (status != 200) {
                    DIAG_F("UI/HfAdd/002: HF download HTTP %lu (path_len=%zu)\n",
                           status, st->worker_url.size());
                    ok = false;
                }
            }
            if (ok) {
                // Content-Length is optional (chunked/CDN): when unknown the
                // dialog keeps the marquee and shows the byte count instead.
                // REQ-052: query the header as TEXT and parse it to a 64-bit
                // value — WINHTTP_QUERY_FLAG_NUMBER fills a DWORD, so a >4GB
                // model (the 20GB cap allows them) parsed as 0 and broke the
                // progress math. (The status-code query above keeps its
                // FLAG_NUMBER path: an HTTP code always fits a DWORD.)
                wchar_t len_buf[32] = {};
                DWORD len_sz = sizeof(len_buf);
                if (::WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_CONTENT_LENGTH,
                        WINHTTP_HEADER_NAME_BY_INDEX, len_buf, &len_sz,
                        WINHTTP_NO_HEADER_INDEX)) {
                    // Strict decimal parse: a bogus length must not reach the
                    // progress math; unparseable is treated like "unknown"
                    // (marquee), matching the pre-fix FLAG_NUMBER behavior.
                    unsigned long long parsed = 0;
                    bool len_ok = true;
                    for (const wchar_t* p = len_buf; *p != L'\0'; ++p) {
                        if (*p < L'0' || *p > L'9') {
                            len_ok = false;
                            break;
                        }
                        const unsigned long long digit =
                            static_cast<unsigned long long>(*p - L'0');
                        // 261227 4F: reject wraparound before it can make a
                        // hostile length look smaller than the 20 GB cap.
                        if (parsed > (std::numeric_limits<unsigned long long>::max() -
                                      digit) / 10ull) {
                            len_ok = false;
                            break;
                        }
                        parsed = parsed * 10ull + digit;
                    }
                    if (len_ok) {
                        advertised = parsed;
                        if (advertised > kHfMaxDownloadBytes) {
                            DIAG_F("UI/HfAdd/003: advertised length %llu exceeds the %llu-byte cap\n",
                                   advertised, kHfMaxDownloadBytes);
                            ok = false;
                        }
                    } else {
                        DIAG_F("UI/HfAdd/020: unparseable Content-Length ignored (len=%lu)\n",
                               len_sz);
                    }
                }
            }
            if (ok) {
                auto last_report = std::chrono::steady_clock::now() -
                                   std::chrono::milliseconds(400);
                for (;;) {
                    if (st->cancel.load(std::memory_order_relaxed)) {
                        code = 2;
                        break;
                    }
                    DWORD avail = 0;
                    if (!::WinHttpQueryDataAvailable(request.get(), &avail)) {
                        ok = false;
                        break;
                    }
                    if (avail == 0) {
                        break; // end of stream
                    }
                    if (got + static_cast<unsigned long long>(avail) >
                        kHfMaxDownloadBytes) {
                        DIAG_F("UI/HfAdd/004: streamed body exceeded the %llu-byte cap\n",
                               kHfMaxDownloadBytes);
                        ok = false;
                        break;
                    }
                    char buf[64 * 1024];
                    const DWORD want = avail < sizeof(buf)
                        ? avail : static_cast<DWORD>(sizeof(buf));
                    DWORD read = 0;
                    if (!::WinHttpReadData(request.get(), buf, want, &read)) {
                        ok = false;
                        break;
                    }
                    if (read == 0) {
                        break;
                    }
                    out.write(buf, static_cast<std::streamsize>(read));
                    if (!out) {
                        ok = false;
                        break;
                    }
                    got += read;
                    const auto now = std::chrono::steady_clock::now();
                    if (now - last_report >= std::chrono::milliseconds(200)) {
                        last_report = now;
                        const int pct = advertised
                            ? static_cast<int>(got * 100ull / advertised) : -1;
                        ::PostMessageW(dlg, kHfMsgProgress,
                            static_cast<WPARAM>(static_cast<WORD>(pct)),
                            static_cast<LPARAM>(got));
                    }
                }
                if (ok && got == 0) {
                    ok = false; // an empty body is a failure, not a model
                }
            }
        }
        if (ok && code != 2) {
            code = 0; // the full body landed in the temp file
        }
        if (!ok && code != 2) {
            code = 1;
        }
        out.close(); // flush + release the temp before the completion post
    }
    if (code != 0) {
        // Every failure AND cancel path deletes the temp file.
        std::error_code ec2;
        std::filesystem::remove(st->worker_tmp, ec2);
    }
    ::PostMessageW(dlg, kHfMsgDone, static_cast<WPARAM>(code), 0);
}

// REQ-052: the fresh-registration identity shared by the post-download path
// and the orphan-file path (HfPreFlight) — the file-picker pipeline's id
// policy: case-insensitive ".gguf" tail strip for the display stem, then
// user-<stem> with "_2"/"_3"… suffixes on a registry id collision (the
// filename itself is fixed).
struct HfFreshIdentity {
    std::string stem;
    std::string model_id;
};

HfFreshIdentity HfDeriveFreshIdentity(engine_host_registry::Registry& registry,
                                      const std::string& filename) {
    const std::string kGgufExt = ".gguf";
    std::string stem = filename;
    if (stem.size() > kGgufExt.size()) {
        const std::string tail = stem.substr(stem.size() - kGgufExt.size());
        bool gguf_tail = true;
        for (size_t ci = 0; ci < kGgufExt.size(); ++ci) {
            if (std::tolower(static_cast<unsigned char>(tail[ci])) !=
                std::tolower(static_cast<unsigned char>(kGgufExt[ci]))) {
                gguf_tail = false;
                break;
            }
        }
        if (gguf_tail) {
            stem.resize(stem.size() - kGgufExt.size());
        }
    }
    HfFreshIdentity ident;
    ident.stem = std::move(stem);
    ident.model_id = "user-" + ident.stem;
    for (int suffix = 2;
         registry.FindModel(ident.model_id) != nullptr && suffix <= 1000;
         ++suffix) {
        ident.model_id = "user-" + ident.stem + "_" + std::to_string(suffix);
    }
    return ident;
}

// REQ-050: pre-download guards, run on the GUI thread BEFORE the worker
// starts so a multi-GB download is never wasted:
//   * LOCALAPPDATA / models dir (loud, reuses the manager-error strings)
//   * registry freshness (damaged -> loud refusal)
//   * filename already registered -> bundled refusal or user-entry reuse
//     (switch config to the existing entry; the file-picker pipeline's §4
//     semantics, so both add methods behave identically)
//   * REQ-052: filename present on disk but unregistered -> REGISTER the
//     existing complete file (origin "user") instead of dead-ending the
//     re-download with a bare failure status
enum class HfPreFlightResult { Proceed, Handled, Refused };

HfPreFlightResult HfPreFlight(HWND dlg, HfAddDialogState* st,
                              const std::string& filename) {
    const std::wstring title = I18n::Get(StringId::HfAddTitle);
    const std::filesystem::path models_dir = engine_host_registry::DefaultModelsDir();
    if (models_dir.empty()) {
        ::MessageBoxW(dlg, I18n::Get(StringId::GgufManagerErrNoLocalappdata).c_str(),
                      title.c_str(), MB_OK | MB_ICONERROR);
        return HfPreFlightResult::Refused;
    }
    std::error_code ec;
    std::filesystem::create_directories(models_dir, ec);
    if (ec) {
        ::MessageBoxW(dlg, I18n::Get(StringId::GgufManagerErrWrite).c_str(),
                      title.c_str(), MB_OK | MB_ICONERROR);
        DIAG_F("UI/HfAdd/008: models dir create_directories failed (ec=%d)\n",
               ec.value());
        return HfPreFlightResult::Refused;
    }
    // M1-09 A-5: the registry scan runs in a gated transaction on the FRESH
    // document (a registration that landed since the dialog opened is seen,
    // never duplicated). Phase 1 is scan-only; the orphan append is phase 2
    // AFTER the file's GGUF validation — the validation shows a MessageBox,
    // and no UI may run inside the gate.
    enum class PfScan { Proceed, Reuse, BundledRefused, Damaged };
    PfScan scan = PfScan::Proceed;
    int scan_status = 0;
    std::string scan_id, scan_file;
    engine_host_registry::UpdateRegistryTransaction(
        models_dir,
        [&](engine_host_registry::Registry& fresh,
            engine_host_registry::LoadStatus status) {
            scan_status = static_cast<int>(status);
            if (status != engine_host_registry::LoadStatus::Ok &&
                status != engine_host_registry::LoadStatus::Missing) {
                scan = PfScan::Damaged;
                return engine_host_registry::MergeVerdict::Abort;
            }
            if (const auto* m = HfScanFreshForFile(fresh, filename)) {
                scan_id = m->id;
                scan_file = m->files[0];
                scan = (m->origin == "bundled") ? PfScan::BundledRefused
                                                : PfScan::Reuse;
            }
            return engine_host_registry::MergeVerdict::Abort; // scan-only
        });
    if (scan == PfScan::Damaged) {
        ::MessageBoxW(dlg, I18n::Get(StringId::GgufManagerErrRegistryDamaged).c_str(),
                      title.c_str(), MB_OK | MB_ICONERROR);
        DIAG_F("UI/HfAdd/009: registry load status=%d; refusing to download\n",
               scan_status);
        return HfPreFlightResult::Refused;
    }
    if (scan == PfScan::BundledRefused) {
        // REQ-047 D2 guard, HF edition: the URL names the built-in model.
        ::MessageBoxW(dlg, I18n::Get(StringId::UserGgufBundledDuplicateBody).c_str(),
                      title.c_str(), MB_OK | MB_ICONINFORMATION);
        DIAG_F("UI/HfAdd/010: URL filename matches the bundled model; refused (id=%s)\n",
               scan_id.c_str());
        return HfPreFlightResult::Refused;
    }
    if (scan == PfScan::Reuse) {
        // Already registered -> switch the engine binding to the existing
        // entry and report the reuse (no download, no duplicate entry).
        st->config->SetUserModelId(scan_id);
        st->config->SetEngineTypeName("user_gguf");
        st->engine->SetEngineType(EngineType::LocalLlama);
        // REQ-051 U-2: the engine name flips to the reused model's stem.
        st->engine->SetUserModelDisplayStem(ManagerModelStem(scan_file));
        st->config->SaveToFile();
        ::MessageBoxW(dlg, I18n::Get(StringId::UserGgufRegisteredBody).c_str(),
                      title.c_str(), MB_OK | MB_ICONINFORMATION);
        DIAG_F("UI/HfAdd/011: URL model already registered; reusing id=%s\n",
               scan_id.c_str());
        st->registered = true;
        return HfPreFlightResult::Handled;
    }
    // REQ-052: orphan-file collision — a complete file with this name sits in
    // the models dir but is not registered. The pre-fix code refused with a
    // bare HfFailed ("다운로드 실패") even though nothing failed, dead-ending
    // re-downloads of a model the user already has. Register the EXISTING
    // file through the same origin:"user" path a completed download takes
    // (same id policy via HfDeriveFreshIdentity, same loud registry write,
    // same engine switch) and report an honest done status; the download
    // never starts.
    if (!std::filesystem::exists(models_dir / ToUtf16(filename), ec)) {
        return HfPreFlightResult::Proceed;
    }
    // 261111_0001 U6 (v0.10.7, R1 P1-4): the orphan file is registered
    // verbatim — validate its GGUF header BEFORE the registry write so
    // a truncated/corrupt copy is rejected at registration, not at the
    // first translate. UI stays outside the gate (phase 1 released it).
    if (RejectInvalidGguf(dlg, models_dir / ToUtf16(filename))) {
        return HfPreFlightResult::Refused;
    }
    // Phase 2: append the entry in a second gated transaction on the fresh
    // document (the scan is re-run inside — a registration racing between
    // the two phases degrades to the same reuse/refusal surface as phase 1).
    std::string registered_id, registered_stem;
    const auto outcome = engine_host_registry::UpdateRegistryTransaction(
        models_dir,
        [&](engine_host_registry::Registry& fresh,
            engine_host_registry::LoadStatus status) {
            using MV = engine_host_registry::MergeVerdict;
            scan_status = static_cast<int>(status);
            if (status != engine_host_registry::LoadStatus::Ok &&
                status != engine_host_registry::LoadStatus::Missing) {
                scan = PfScan::Damaged;
                return MV::Abort; // damaged fresh doc: never overwritten
            }
            if (const auto* m = HfScanFreshForFile(fresh, filename)) {
                scan_id = m->id;
                scan_file = m->files[0];
                scan = (m->origin == "bundled") ? PfScan::BundledRefused
                                                : PfScan::Reuse;
                return MV::Abort;
            }
            if (status == engine_host_registry::LoadStatus::Missing) {
                fresh.schema_version = engine_host_registry::kRegistrySchemaVersion;
            }
            const HfFreshIdentity ident = HfDeriveFreshIdentity(fresh, filename);
            registered_id = ident.model_id;
            registered_stem = ident.stem;
            // 261128_0001 R1-09 (fix-r1-remaining): shared entry authority —
            // the balanced default profile seed rides every app-added user GGUF.
            fresh.models.push_back(
                emebalachat::modeldownloader::BuildUserGgufModelEntry(ident.model_id,
                                                                     filename));
            return MV::Write;
        });
    if (scan == PfScan::Damaged) {
        ::MessageBoxW(dlg, I18n::Get(StringId::GgufManagerErrRegistryDamaged).c_str(),
                      title.c_str(), MB_OK | MB_ICONERROR);
        DIAG_F("UI/HfAdd/009: registry load status=%d; refusing to register orphan\n",
               scan_status);
        return HfPreFlightResult::Refused;
    }
    if (scan == PfScan::BundledRefused) {
        ::MessageBoxW(dlg, I18n::Get(StringId::UserGgufBundledDuplicateBody).c_str(),
                      title.c_str(), MB_OK | MB_ICONINFORMATION);
        DIAG_F("UI/HfAdd/010: URL filename matches the bundled model; refused (id=%s, raced registration)\n",
               scan_id.c_str());
        return HfPreFlightResult::Refused;
    }
    if (scan == PfScan::Reuse) {
        st->config->SetUserModelId(scan_id);
        st->config->SetEngineTypeName("user_gguf");
        st->engine->SetEngineType(EngineType::LocalLlama);
        st->engine->SetUserModelDisplayStem(ManagerModelStem(scan_file));
        st->config->SaveToFile();
        ::MessageBoxW(dlg, I18n::Get(StringId::UserGgufRegisteredBody).c_str(),
                      title.c_str(), MB_OK | MB_ICONINFORMATION);
        DIAG_F("UI/HfAdd/011: URL model already registered; reusing id=%s (raced registration)\n",
               scan_id.c_str());
        st->registered = true;
        return HfPreFlightResult::Handled;
    }
    if (!ReportRegistryWriteFailure(dlg, outcome)) {
        return HfPreFlightResult::Refused; // the guard already surfaced why
    }
    st->config->SetUserModelId(registered_id);
    st->config->SetEngineTypeName("user_gguf");
    st->engine->SetEngineType(EngineType::LocalLlama);
    // REQ-051 U-2: the engine name flips to the freshly derived stem.
    st->engine->SetUserModelDisplayStem(registered_stem);
    st->config->SaveToFile();
    if (HWND s = ::GetDlgItem(dlg, IDC_HF_STATUS)) {
        ::SetWindowTextW(s, I18n::Get(StringId::HfDone).c_str());
    }
    DIAG_F("UI/HfAdd/021: orphan file registered id=%s file=%s (origin=user)\n",
           registered_id.c_str(), filename.c_str());
    st->registered = true;
    return HfPreFlightResult::Handled;
}

// REQ-050: post-download registration, ALWAYS on the GUI thread (called from
// the kHfMsgDone handler after the worker joined). Re-runs the reuse/bundle
// checks (the download took minutes — the registry may have changed), moves
// the temp to the final bare filename (refusing any collision), appends the
// origin:"user" entry and persists through the M1-09 (A-5) gated transaction,
// then switches
// config.user_model_id + engine_type + the runtime engine exactly like the
// file-picker pipeline (RegisterUserGgufModel §5).
bool HfRegisterDownloaded(HWND dlg, HfAddDialogState* st) {
    const std::wstring title = I18n::Get(StringId::HfAddTitle);
    auto discard_tmp = [&]() {
        std::error_code ec;
        std::filesystem::remove(st->worker_tmp, ec);
    };
    const std::filesystem::path models_dir = engine_host_registry::DefaultModelsDir();
    if (models_dir.empty()) {
        ::MessageBoxW(dlg, I18n::Get(StringId::GgufManagerErrNoLocalappdata).c_str(),
                      title.c_str(), MB_OK | MB_ICONERROR);
        discard_tmp();
        return false;
    }
    const std::filesystem::path final_path = models_dir / ToUtf16(st->worker_filename);
    // 261111_0001 U6 (v0.10.7, R1 P1-4): the completed download is validated
    // BEFORE anything is renamed or registered — a truncated/corrupt
    // download (the HF path has no hash to verify against) is rejected at
    // registration with the localized message, and the temp file is
    // discarded exactly like every other failure path.
    if (RejectInvalidGguf(dlg, st->worker_tmp)) {
        discard_tmp();
        return false;
    }
    // M1-09 A-5: the reuse/bundled scan and the append run in gated
    // transactions on the FRESH document. Phase 1 scans the document as it
    // stands BEFORE the temp->final move (on a reuse/bundled match the temp
    // is discarded exactly like before); phase 2 re-reads fresh AFTER the
    // move and appends, so a registration racing the move is a reuse, never
    // a duplicate.
    enum class RdScan { Proceed, Reuse, BundledRefused, Damaged };
    RdScan scan = RdScan::Proceed;
    int scan_status = 0;
    std::string scan_id, scan_file;
    engine_host_registry::UpdateRegistryTransaction(
        models_dir,
        [&](engine_host_registry::Registry& fresh,
            engine_host_registry::LoadStatus status) {
            scan_status = static_cast<int>(status);
            if (status != engine_host_registry::LoadStatus::Ok &&
                status != engine_host_registry::LoadStatus::Missing) {
                scan = RdScan::Damaged;
                return engine_host_registry::MergeVerdict::Abort;
            }
            if (const auto* m = HfScanFreshForFile(fresh, st->worker_filename)) {
                scan_id = m->id;
                scan_file = m->files[0];
                scan = (m->origin == "bundled") ? RdScan::BundledRefused
                                                : RdScan::Reuse;
            }
            return engine_host_registry::MergeVerdict::Abort; // scan-only
        });
    if (scan == RdScan::Damaged) {
        ::MessageBoxW(dlg, I18n::Get(StringId::GgufManagerErrRegistryDamaged).c_str(),
                      title.c_str(), MB_OK | MB_ICONERROR);
        DIAG_F("UI/HfAdd/013: registry load status=%d after download; registration refused\n",
               scan_status);
        discard_tmp();
        return false;
    }
    if (scan == RdScan::BundledRefused) {
        discard_tmp(); // the bytes are already on disk under this entry
        ::MessageBoxW(dlg, I18n::Get(StringId::UserGgufBundledDuplicateBody).c_str(),
                      title.c_str(), MB_OK | MB_ICONINFORMATION);
        DIAG_F("UI/HfAdd/014: downloaded file matches a bundled entry; refused (id=%s)\n",
               scan_id.c_str());
        return false;
    }
    if (scan == RdScan::Reuse) {
        discard_tmp(); // the bytes are already on disk under this entry
        st->config->SetUserModelId(scan_id);
        st->config->SetEngineTypeName("user_gguf");
        st->engine->SetEngineType(EngineType::LocalLlama);
        // REQ-051 U-2: the engine name flips to the reused model's stem.
        st->engine->SetUserModelDisplayStem(ManagerModelStem(scan_file));
        st->config->SaveToFile();
        ::MessageBoxW(dlg, I18n::Get(StringId::UserGgufRegisteredBody).c_str(),
                      title.c_str(), MB_OK | MB_ICONINFORMATION);
        DIAG_F("UI/HfAdd/015: downloaded model already registered; reusing id=%s\n",
               scan_id.c_str());
        st->registered = true;
        return true;
    }
    std::error_code ec;
    if (std::filesystem::exists(final_path, ec)) {
        discard_tmp();
        if (HWND s = ::GetDlgItem(dlg, IDC_HF_STATUS)) {
            ::SetWindowTextW(s, I18n::Get(StringId::HfFailed).c_str());
        }
        DIAG_F("UI/HfAdd/016: target file appeared during the download; refusing (file=%s)\n",
               st->worker_filename.c_str());
        return false;
    }
    // Move temp -> final. std::filesystem::rename refuses to overwrite an
    // existing destination on Windows, so a mid-download collision can never
    // clobber a file.
    std::error_code ec_move;
    std::filesystem::rename(st->worker_tmp, final_path, ec_move);
    if (ec_move) {
        ::MessageBoxW(dlg, I18n::Get(StringId::HfFailed).c_str(), title.c_str(),
                      MB_OK | MB_ICONWARNING);
        DIAG_F("UI/HfAdd/017: temp->final move failed (ec=%d)\n", ec_move.value());
        discard_tmp();
        return false;
    }
    // Phase 2: fresh registration — the file-picker pipeline's id policy via
    // the shared helper (user-<stem>, "_2"/"_3"… suffixes on id collision),
    // derived against the FRESH post-move document.
    std::string registered_id, registered_stem;
    const auto outcome = engine_host_registry::UpdateRegistryTransaction(
        models_dir,
        [&](engine_host_registry::Registry& fresh,
            engine_host_registry::LoadStatus status) {
            using MV = engine_host_registry::MergeVerdict;
            scan_status = static_cast<int>(status);
            if (status != engine_host_registry::LoadStatus::Ok &&
                status != engine_host_registry::LoadStatus::Missing) {
                scan = RdScan::Damaged;
                return MV::Abort; // damaged fresh doc: never overwritten
            }
            if (const auto* m = HfScanFreshForFile(fresh, st->worker_filename)) {
                // Registered between the scan and the move: the file we just
                // moved IS this entry's file (same bare name), so the reuse
                // switch is exact — no duplicate on disk.
                scan_id = m->id;
                scan_file = m->files[0];
                scan = (m->origin == "bundled") ? RdScan::BundledRefused
                                                : RdScan::Reuse;
                return MV::Abort;
            }
            if (status == engine_host_registry::LoadStatus::Missing) {
                fresh.schema_version = engine_host_registry::kRegistrySchemaVersion;
            }
            const HfFreshIdentity ident =
                HfDeriveFreshIdentity(fresh, st->worker_filename);
            registered_id = ident.model_id;
            registered_stem = ident.stem;
            // 261128_0001 R1-09 (fix-r1-remaining): shared entry authority —
            // the balanced default profile seed rides every app-added user GGUF.
            fresh.models.push_back(
                emebalachat::modeldownloader::BuildUserGgufModelEntry(ident.model_id,
                                                                     st->worker_filename));
            return MV::Write;
        });
    if (scan == RdScan::Damaged) {
        ::MessageBoxW(dlg, I18n::Get(StringId::GgufManagerErrRegistryDamaged).c_str(),
                      title.c_str(), MB_OK | MB_ICONERROR);
        DIAG_F("UI/HfAdd/013: registry load status=%d post-move; file kept on disk, registration refused\n",
               scan_status);
        return false;
    }
    if (scan == RdScan::BundledRefused) {
        ::MessageBoxW(dlg, I18n::Get(StringId::UserGgufBundledDuplicateBody).c_str(),
                      title.c_str(), MB_OK | MB_ICONINFORMATION);
        DIAG_F("UI/HfAdd/014: downloaded file matches a bundled entry; refused (id=%s, raced registration)\n",
               scan_id.c_str());
        return false;
    }
    if (scan == RdScan::Reuse) {
        st->config->SetUserModelId(scan_id);
        st->config->SetEngineTypeName("user_gguf");
        st->engine->SetEngineType(EngineType::LocalLlama);
        st->engine->SetUserModelDisplayStem(ManagerModelStem(scan_file));
        st->config->SaveToFile();
        ::MessageBoxW(dlg, I18n::Get(StringId::UserGgufRegisteredBody).c_str(),
                      title.c_str(), MB_OK | MB_ICONINFORMATION);
        DIAG_F("UI/HfAdd/015: downloaded model already registered; reusing id=%s (raced registration)\n",
               scan_id.c_str());
        st->registered = true;
        return true;
    }
    if (!ReportRegistryWriteFailure(dlg, outcome)) {
        // The file landed but the registry did not; it stays on disk exactly
        // like the file-picker pipeline's copy-then-write-failure case.
        return false;
    }
    st->config->SetUserModelId(registered_id);
    st->config->SetEngineTypeName("user_gguf");
    st->engine->SetEngineType(EngineType::LocalLlama);
    // REQ-051 U-2: the engine name flips to the freshly derived stem.
    st->engine->SetUserModelDisplayStem(registered_stem);
    st->config->SaveToFile();
    DIAG_F("UI/HfAdd/018: registered HF model id=%s file=%s (origin=user)\n",
           registered_id.c_str(), st->worker_filename.c_str());
    // REQ-052: the fresh path must flip `registered` too — ShowHfAddDialog
    // returns it and the caller gates the manager-list reload on it, so a
    // successful fresh add used to leave the list stale (both reuse paths
    // already set it).
    st->registered = true;
    return true;
}

// Re-enable the form after a failed download so the user can fix the URL
// (or cancel); the status line already carries the reason.
void HfResetForRetry(HWND dlg, HfAddDialogState* st) {
    if (HWND e = ::GetDlgItem(dlg, IDC_HF_URL_EDIT)) {
        ::EnableWindow(e, TRUE);
    }
    if (HWND b = ::GetDlgItem(dlg, IDOK)) {
        ::EnableWindow(b, TRUE);
    }
    // 261228 P2-10: reset the progress bar for the retry — a failed
    // determinate run left PBS_MARQUEE cleared with the position stuck at the
    // last percent, so the next attempt began from that stale bar. Re-arm the
    // fresh-dialog marquee state (V10F G2 contract: the next run's first
    // percent tick clears the style exactly once).
    if (HWND prog = ::GetDlgItem(dlg, IDC_HF_PROGRESS)) {
        ::SendMessageW(prog, PBM_SETRANGE32, 0, 100);
        ::SendMessageW(prog, PBM_SETPOS, 0, 0);
        LONG_PTR style = ::GetWindowLongPtrW(prog, GWL_STYLE);
        ::SetWindowLongPtrW(prog, GWL_STYLE,
                            style | static_cast<LONG_PTR>(PBS_MARQUEE));
        st->marquee_active = true;
        ::SendMessageW(prog, PBM_SETMARQUEE, TRUE, 50);
    }
}

INT_PTR CALLBACK HfAddProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<HfAddDialogState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    switch (msg) {
    case WM_INITDIALOG: {
        st = reinterpret_cast<HfAddDialogState*>(lp);
        ::SetWindowLongPtrW(dlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        st->creation_dpi = dialogchrome::DpiOfWindow(dlg);
        st->dpi = st->creation_dpi;
        GgufRefreshDialogFont(dlg, st, st->dpi);
        if (!::GetDlgItem(dlg, IDC_HF_URL_EDIT)) {
            DIAG_F("UI/HfAdd/005: IDC_HF_URL_EDIT control missing after dialog init\n");
        }
        if (!::GetDlgItem(dlg, IDC_HF_STATUS)) {
            DIAG_F("UI/HfAdd/006: IDC_HF_STATUS control missing after dialog init\n");
        }
        // REQ-050 (2-2): the progress bar is created at runtime — the
        // TemplateBuilder only emits system-class ordinals and
        // "msctls_progress32" has none. Its rect is DIALOG UNITS and MUST be
        // mapped through MapDialogRect: CreateWindowExW takes pixels, and the
        // pre-fix raw-DLU numbers landed the bar on top of the URL edit.
        static bool s_comctl_initialized = false;
        if (!s_comctl_initialized) {
            INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_PROGRESS_CLASS };
            ::InitCommonControlsEx(&icc);
            s_comctl_initialized = true;
        }
        RECT prc = kHfProgressRectDlu;
        ::MapDialogRect(dlg, &prc);
        HWND prog = ::CreateWindowExW(
            0, PROGRESS_CLASSW, nullptr,
            WS_CHILD | WS_VISIBLE | PBS_MARQUEE,
            prc.left, prc.top, prc.right - prc.left, prc.bottom - prc.top,
            dlg,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_HF_PROGRESS)),
            ::GetModuleHandleW(nullptr), nullptr);
        if (!prog) {
            DIAG_F("UI/HfAdd/007: progress bar creation failed (GLE %lu)\n",
                   ::GetLastError());
        } else {
            ::SendMessageW(prog, PBM_SETMARQUEE, TRUE, 50);
            // V10F (261122_0002 P3-C4, G2): the bar starts in marquee mode with
            // the PBS_MARQUEE style the CreateWindowExW call above set; the
            // first determinate tick clears that style exactly once.
            st->marquee_active = true;
        }
        // 261128_0001 (core-dialog chrome): applied before the 261227 4F kit,
        // AFTER the runtime msctls_progress32 exists, so it joins the
        // DarkMode_Explorer tree walk.
        ApplyGgufDarkChrome(dlg, HfAddDarkBrushes());
        // 261227 4F: shared chrome, semantic status pill, and DPI relayout.
        if (!ui::chrome::ShouldUseSystemHighContrastColors()) {
            const ui::ThemeTokens& t = ui::GetActiveTheme();
            dialogchrome::ApplyDialogChrome(dlg, t, t.chrome.dwm_corner_preference);
            GgufSubclassButton(dlg, IDOK, dialogchrome::PushKind::Primary);
            GgufSubclassButton(dlg, IDCANCEL, dialogchrome::PushKind::Normal);
            GgufSubclassEdit(dlg, IDC_HF_URL_EDIT);
            if (HWND status = ::GetDlgItem(dlg, IDC_HF_STATUS)) {
                // 261228 P2-10: Neutral, not Warning — this row narrates the
                // download state (idle / downloading% / failed), it is not a
                // warning surface.
                ::SetWindowSubclass(status, GgufStatusPillProc,
                                    kGgufStatusSubclass,
                                    static_cast<DWORD_PTR>(
                                        dialogchrome::StatusPillKind::Neutral));
            }
            dialogchrome::SetDialogRelayoutHook(dlg, GgufHfRelayout);
            GgufClampDialog(dlg);
        }
        return TRUE;
    }
    case WM_DPICHANGED:
        // 261227 FR-W4-3: normal chrome owns one relayout; fallback covers HC.
        GgufRunDpiFallbackRelayout(dlg, GgufHfRelayout, HIWORD(wp));
        GgufClampDialog(dlg);
        return FALSE;
    case WM_TIMER:
        if (wp == kHfDoneTimerId) {
            ::KillTimer(dlg, kHfDoneTimerId);
            ::EndDialog(dlg, IDOK);
            return TRUE;
        }
        return FALSE;
    case kHfMsgProgress: {
        // REQ-052: decode through the helper — the raw WORD->int cast turned
        // the (WORD)-1 marquee sentinel into 65535 ("(65535%)").
        const int percent = HfDecodeProgressPercent(wp);
        const auto bytes = static_cast<unsigned long long>(lp);
        if (HWND prog = ::GetDlgItem(dlg, IDC_HF_PROGRESS)) {
            if (percent < 0) {
                // V10F (261122_0002 P3-C4, G2): a fresh unknown-length run (the
                // first attempt, or a retry after a failed one) re-arms the
                // marquee, restoring the PBS_MARQUEE style if a previous
                // determinate run cleared it.
                if (!st->marquee_active) {
                    LONG_PTR style = ::GetWindowLongPtrW(prog, GWL_STYLE);
                    ::SetWindowLongPtrW(prog, GWL_STYLE,
                                        style | static_cast<LONG_PTR>(PBS_MARQUEE));
                    st->marquee_active = true;
                }
                ::SendMessageW(prog, PBM_SETMARQUEE, TRUE, 50);
            } else {
                // V10F (G2): the FIRST determinate tick clears the PBS_MARQUEE
                // style once. PBM_SETMARQUEE FALSE alone does not hand the bar
                // back to the position/range messages while the style is set,
                // so the pre-fix bar kept sweeping and never showed the percent
                // the status line reported. The style write happens exactly
                // once per transition; every later tick is range+pos only.
                if (st->marquee_active) {
                    LONG_PTR style = ::GetWindowLongPtrW(prog, GWL_STYLE);
                    ::SetWindowLongPtrW(prog, GWL_STYLE,
                                        style & ~static_cast<LONG_PTR>(PBS_MARQUEE));
                    ::SendMessageW(prog, PBM_SETMARQUEE, FALSE, 0);
                    st->marquee_active = false;
                }
                ::SendMessageW(prog, PBM_SETRANGE32, 0, 100);
                ::SendMessageW(prog, PBM_SETPOS, static_cast<WPARAM>(percent), 0);
            }
        }
        std::wstring status = I18n::Get(StringId::HfDownloading);
        if (percent >= 0) {
            status += L" (" + std::to_wstring(percent) + L"%)";
        } else if (bytes > 0) {
            status += L" (" + std::to_wstring(bytes / (1024 * 1024)) + L" MB)";
        }
        if (HWND s = ::GetDlgItem(dlg, IDC_HF_STATUS)) {
            ::SetWindowTextW(s, status.c_str());
        }
        return TRUE;
    }
    case kHfMsgDone: {
        const int code = static_cast<int>(wp);
        HfJoinWorker(st); // join first: the worker posted completion, this is cheap
        if (HWND prog = ::GetDlgItem(dlg, IDC_HF_PROGRESS)) {
            ::SendMessageW(prog, PBM_SETMARQUEE, FALSE, 0);
        }
        // 261227 4F: cancellation closes only after the worker reports done.
        if (st->phase == HfAddDialogState::Phase::Cancelling || code == 2) {
            std::error_code cancel_ec;
            std::filesystem::remove(st->worker_tmp, cancel_ec);
            st->phase = HfAddDialogState::Phase::Idle;
            ::EndDialog(dlg, IDCANCEL);
            return TRUE;
        }
        st->phase = HfAddDialogState::Phase::Idle;
        if (code == 0) {
            // Registration runs HERE, on the GUI thread — never on the
            // worker (it touches config, MessageBox and the registry).
            if (HfRegisterDownloaded(dlg, st)) {
                if (HWND status = ::GetDlgItem(dlg, IDC_HF_STATUS)) {
                    ::SetWindowTextW(status, I18n::Get(StringId::HfDone).c_str());
                    ::InvalidateRect(status, nullptr, TRUE);
                }
                if (HWND download = ::GetDlgItem(dlg, IDOK)) {
                    ::EnableWindow(download, FALSE);
                }
                if (::SetTimer(dlg, kHfDoneTimerId, 900, nullptr) == 0) {
                    ::EndDialog(dlg, IDOK);
                }
            } else {
                HfResetForRetry(dlg, st);
            }
        } else {
            if (HWND s = ::GetDlgItem(dlg, IDC_HF_STATUS)) {
                ::SetWindowTextW(s, I18n::Get(StringId::HfFailed).c_str());
            }
            HfResetForRetry(dlg, st);
        }
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDOK: { // [다운로드] — validate + normalize + guard, then spawn the worker
            if (st->worker_running) {
                return TRUE; // a download is already in flight
            }
            const std::string url = ToUtf8(GetCtrlText(dlg, IDC_HF_URL_EDIT));
            // REQ-050 (2-1): the user pastes one of three HF shapes (resolve /
            // blob / model-page-with-show_file_info); only the canonical
            // resolve form may reach WinHTTP, so the download always uses the
            // NORMALIZED url, never the raw edit text.
            std::string resolve_url;
            std::string filename;
            const bool normalized = NormalizeHfUrl(url, &resolve_url);
            if (!normalized || !HfResolveFilename(resolve_url, &filename)) {
                if (HWND s = ::GetDlgItem(dlg, IDC_HF_STATUS)) {
                    ::SetWindowTextW(s, I18n::Get(StringId::HfInvalidUrl).c_str());
                }
                DIAG_F("UI/HfAdd/019: URL rejected (len=%zu normalized=%d)\n",
                       url.size(), normalized ? 1 : 0);
                return TRUE;
            }
            switch (HfPreFlight(dlg, st, filename)) {
            case HfPreFlightResult::Handled:
                ::EndDialog(dlg, IDOK); // reuse path registered + noticed
                return TRUE;
            case HfPreFlightResult::Refused:
                return TRUE; // the guard already surfaced why
            case HfPreFlightResult::Proceed:
                break;
            }
            st->cancel.store(false);
            st->phase = HfAddDialogState::Phase::Downloading;
            st->worker_url = ToUtf16(resolve_url);
            st->worker_filename = std::move(filename);
            st->worker_tmp = engine_host_registry::DefaultModelsDir() /
                             (ToUtf16(st->worker_filename) + L".download");
            st->worker = std::thread(HfDownloadWorker, dlg, st);
            st->worker_running = true;
            // Freeze the form for the download duration.
            if (HWND e = ::GetDlgItem(dlg, IDC_HF_URL_EDIT)) {
                ::EnableWindow(e, FALSE);
            }
            if (HWND b = ::GetDlgItem(dlg, IDOK)) {
                ::EnableWindow(b, FALSE);
            }
            // Kick the marquee + status immediately.
            ::SendMessageW(dlg, kHfMsgProgress,
                           static_cast<WPARAM>(static_cast<WORD>(-1)), 0);
            return TRUE;
        }
        case IDCANCEL:
            if (st->worker_running) {
                // 261227 4F: enter Cancelling and return to the GUI pump. The
                // kHfMsgDone handler performs the only join, after the worker
                // has observed cancellation and posted completion.
                if (st->phase == HfAddDialogState::Phase::Cancelling) {
                    return TRUE;
                }
                st->phase = HfAddDialogState::Phase::Cancelling;
                st->cancel.store(true);
                HINTERNET abort_request = nullptr;
                HINTERNET abort_connect = nullptr;
                {
                    std::lock_guard<std::mutex> lk(st->hf_handles_mutex);
                    abort_request = st->hf_request;
                    st->hf_request = nullptr;
                    abort_connect = st->hf_connect;
                    st->hf_connect = nullptr;
                }
                if (abort_request) {
                    ::WinHttpCloseHandle(abort_request);
                }
                if (abort_connect) {
                    ::WinHttpCloseHandle(abort_connect);
                }
                if (HWND status = ::GetDlgItem(dlg, IDC_HF_STATUS)) {
                    ::SetWindowTextW(status,
                        I18n::Get(StringId::CancellingProgress).c_str());
                }
                if (HWND cancel = ::GetDlgItem(dlg, IDCANCEL)) {
                    ::EnableWindow(cancel, FALSE);
                }
                return TRUE;
            }
            ::EndDialog(dlg, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        // 261227 4F: High Contrast keeps the system control colors.
        if (ui::chrome::ShouldUseSystemHighContrastColors()) return FALSE;
        HBRUSH brush =
            HfAddDarkBrushes().HandleCtlColor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        if (brush == nullptr) {
            return FALSE;
        }
        return reinterpret_cast<INT_PTR>(brush);
    }
    case WM_DESTROY:
        // 261128_0001 (core-dialog chrome): release the dark brush set with
        // the window (each nested dialog owns its own holder).
        HfAddDarkBrushes().Reset();
        ::KillTimer(dlg, kHfDoneTimerId);
        if (auto* destroyed_st = reinterpret_cast<HfAddDialogState*>(
                ::GetWindowLongPtrW(dlg, GWLP_USERDATA))) {
            dialogchrome::SetDialogRelayoutHook(dlg, nullptr);
            GgufRestoreDialogFont(dlg, destroyed_st);
        }
        return FALSE;
    }
    return FALSE;
}

INT_PTR CALLBACK GgufManagerProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<ManagerDialogState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    switch (msg) {
    case WM_INITDIALOG: {
        st = reinterpret_cast<ManagerDialogState*>(lp);
        ::SetWindowLongPtrW(dlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        // 261228 FINAL-P1-14: publish the live HWND for main.cpp's async
        // registration completion (cleared in WM_DESTROY below).
        g_live_gguf_manager_hwnd = dlg;
        if (!::GetDlgItem(dlg, IDC_MGR_LIST)) {
            DIAG_F("UI/GgufManager/011: IDC_MGR_LIST control missing after dialog init\n");
        }
        if (!::GetDlgItem(dlg, IDC_MGR_ADD_FILE)) {
            DIAG_F("UI/GgufManager/015: IDC_MGR_ADD_FILE control missing after dialog init\n");
        }
        if (!::GetDlgItem(dlg, IDC_MGR_ADD_HF)) {
            DIAG_F("UI/GgufManager/016: IDC_MGR_ADD_HF control missing after dialog init\n");
        }
        // 261227 FR-W4-3: initialize the shell font and lightweight status row
        // before runtime controls are mapped or chrome walks the tree.
        st->creation_dpi = dialogchrome::DpiOfWindow(dlg);
        st->dpi = st->creation_dpi;
        GgufRefreshDialogFont(dlg, st, st->dpi);
        GgufEnsureStatusRow(dlg);
        if (HWND b = ::GetDlgItem(dlg, IDC_MGR_ADD_FILE)) {
            // REQ-050: without the main.cpp pipeline callback the button has
            // nothing to run — disable rather than dead-click.
            ::EnableWindow(b, st->add_from_file ? TRUE : FALSE);
        }
        // REQ-048 R2-D: same loader discipline as RegisterUserGgufModel — a
        // damaged/schema-rejected registry is NEVER opened for editing; the
        // manager aborts loudly instead of offering a destructive no-op.
        if (!LoadManagerRegistry(dlg, st)) {
            ::EndDialog(dlg, IDCANCEL);
            return TRUE;
        }
        RebuildManagerList(dlg, st);
        // 260922_0001 A7: explicit sync even when RebuildManagerList returned
        // early on a missing IDC_MGR_LIST — SelectedUserIndex then reports -1,
        // so the pair stays disabled rather than dead-clickable.
        SyncManagerActionButtons(dlg, st);
        // REQ-060: duplicate scan + top-row warning swap (a no-op leaving the
        // dialog in its REQ-050 shape when the store is clean).
        ApplyDuplicateWarning(dlg, st);
        // 261128_0001 (core-dialog chrome): applied before the 261227 4F kit,
        // AFTER ApplyDuplicateWarning's runtime warning pair exists, so it
        // joins the DarkMode_Explorer tree walk.
        ApplyGgufDarkChrome(dlg, ManagerDarkBrushes());
        // 261227 4F: shared chrome is the final pre-paint pass.
        if (!ui::chrome::ShouldUseSystemHighContrastColors()) {
            const ui::ThemeTokens& t = ui::GetActiveTheme();
            dialogchrome::ApplyDialogChrome(dlg, t, t.chrome.dwm_corner_preference);
            GgufRefreshManagerFonts(st, dialogchrome::DpiOfWindow(dlg));
            GgufConfigureManagerList(::GetDlgItem(dlg, IDC_MGR_LIST));
            if (HWND list = ::GetDlgItem(dlg, IDC_MGR_LIST)) {
                ::SetWindowSubclass(list, GgufListProc, kGgufListSubclass, 0);
            }
            if (HWND empty = ::GetDlgItem(dlg, IDC_MGR_EMPTY)) {
                ::SetWindowSubclass(empty, GgufEmptyStateProc,
                                    kGgufEmptySubclass, 0);
            }
            if (HWND warning = ::GetDlgItem(dlg, IDC_MGR_DUP_WARN)) {
                ::SetWindowSubclass(warning, GgufStatusPillProc,
                                    kGgufStatusSubclass,
                                    static_cast<DWORD_PTR>(
                                        dialogchrome::StatusPillKind::Warning));
            }
            GgufSubclassButton(dlg, IDC_MGR_ADD_FILE,
                               dialogchrome::PushKind::Normal);
            GgufSubclassButton(dlg, IDC_MGR_ADD_HF,
                               dialogchrome::PushKind::Normal);
            GgufSubclassButton(dlg, IDC_MGR_RENAME,
                               dialogchrome::PushKind::Normal);
            GgufSubclassButton(dlg, IDC_MGR_DELETE,
                               dialogchrome::PushKind::Danger);
            GgufSubclassButton(dlg, IDC_MGR_ACTIVATE,
                               dialogchrome::PushKind::Primary);
            GgufSubclassButton(dlg, IDC_MGR_DEDUPE,
                               dialogchrome::PushKind::Danger);
            GgufSubclassButton(dlg, IDCANCEL,
                               dialogchrome::PushKind::Normal);
            dialogchrome::SetDialogRelayoutHook(dlg, GgufManagerRelayout);
            GgufClampDialog(dlg);
        }
        // 261227 P1-17: from here on, a late-created warning pair re-applies
        // the chrome inside ApplyDuplicateWarning (this init pass just ran).
        st->chrome_applied = true;
        return TRUE;
    }
    case WM_DPICHANGED:
        // 261227 FR-W4-3: normal chrome owns one relayout; fallback covers HC.
        GgufRunDpiFallbackRelayout(dlg, GgufManagerRelayout, HIWORD(wp));
        GgufClampDialog(dlg);
        return FALSE;
    case WM_TIMER:
        if (st != nullptr && wp == kGgufStatusTimerId) {
            if (::GetTickCount64() >= st->status_deadline) {
                GgufStopStatusToast(dlg, st);
            }
            return TRUE;
        }
        return FALSE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_MGR_ADD_FILE: {
            // REQ-050: [파일에서 추가…] runs the app's existing file-picker
            // registration pipeline (main.cpp's RegisterUserGgufModel, passed
            // in as this callback). Nested modal loops on the GUI thread are
            // safe; afterwards the on-disk registry may have a new/reused
            // entry, so reload + rebuild (the pipeline shows its own notices
            // and switches config itself when it registers).
            if (!st->add_from_file) return TRUE;
            st->add_from_file();
            st->registry_changed = true;
            if (!LoadManagerRegistry(dlg, st)) {
                ::EndDialog(dlg, IDCANCEL);
                return TRUE;
            }
            // V10F (261122_0002 P3-C4, G1): a newly registered file can BE a
            // duplicate copy, so the mutation refreshes the warning too.
            RefreshManagerView(dlg, st);
            return TRUE;
        }
        case IDC_MGR_ADD_HF: {
            // REQ-050: [Hugging Face에서 추가…] — paste-a-model-URL dialog
            // (resolve / blob / page-with-show_file_info auto-converted; see
            // NormalizeHfUrl); on a registration it returns true and the list
            // is rebuilt.
            if (ShowHfAddDialog(dlg, *st->config, *st->engine)) {
                st->registry_changed = true;
                if (!LoadManagerRegistry(dlg, st)) {
                    ::EndDialog(dlg, IDCANCEL);
                    return TRUE;
                }
                // V10F (G1): same mutation contract as the file-picker arm.
                RefreshManagerView(dlg, st);
            }
            return TRUE;
        }
        case IDC_MGR_LIST:
            // 260922_0001 A7: LBN_SELCHANGE (mouse click, arrow keys,
            // Ctrl+click deselection) drives the action-button set.
            if (HIWORD(wp) == LBN_SELCHANGE) {
                SyncManagerActionButtons(dlg, st);
                if (HWND list = ::GetDlgItem(dlg, IDC_MGR_LIST)) {
                    ::InvalidateRect(list, nullptr, TRUE);
                }
                return TRUE;
            }
            // 261111_0001 U6 (v0.10.7, R1 P1-1): LBN_DBLCLK ACTIVATES the
            // selected registered model. 261129_0001: the body moved into the
            // shared ActivateSelectedUserModel helper verbatim, because the
            // [모델 설정] button must perform EXACTLY this action (same
            // selection persistence, engine binding, validation, error
            // behavior) — one implementation, two entry points, no parallel
            // reimplementation that could drift.
            if (HIWORD(wp) == LBN_DBLCLK) {
                ActivateSelectedUserModel(dlg, st);
                return TRUE;
            }
            return FALSE;
        case IDC_MGR_RENAME: {
            const int idx = SelectedUserIndex(dlg, st);
            // 260922_0001 A7: defensive guard — the button is disabled unless
            // a row is selected, so this path is unreachable by click.
            if (idx < 0) return TRUE;
            const std::string old_id = st->user_ids[static_cast<size_t>(idx)];
            std::string applied_new_id;
            if (RunRenameFlow(dlg, st, old_id, &applied_new_id)) {
                st->registry_changed = true;
                RebuildManagerList(dlg, st);
                // Re-select the renamed row so the next action is obvious.
                if (!applied_new_id.empty()) {
                    SelectManagerRowById(dlg, st, applied_new_id);
                }
            }
            return TRUE;
        }
        case IDC_MGR_DELETE: {
            const int idx = SelectedUserIndex(dlg, st);
            // 260922_0001 A7: defensive guard — the button is disabled unless
            // a row is selected, so this path is unreachable by click.
            if (idx < 0) return TRUE;
            const std::string old_id = st->user_ids[static_cast<size_t>(idx)];
            // REQ-048 R2-D: explicit confirmation. The body states the .gguf
            // FILE STAYS ON DISK — multi-GB files are never auto-deleted.
            const int rc = ::MessageBoxW(
                dlg, I18n::Get(StringId::GgufManagerDeleteConfirmBody).c_str(),
                I18n::Get(StringId::GgufManagerDeleteConfirmTitle).c_str(),
                MB_YESNO | MB_ICONWARNING);
            if (rc != IDYES) {
                return TRUE;
            }
            // M1-09 A-5: remove the entry from the FRESH in-gate document
            // (never the dialog's snapshot), so a concurrent edit is seen
            // instead of clobbered; the in-memory copy is refreshed from the
            // persisted document only after the write lands.
            std::filesystem::path models_dir;
            if (!ManagerRegistryDirLoud(dlg, &models_dir)) {
                return TRUE;
            }
            enum class DelGate { Wrote, EntryMissing, Damaged };
            DelGate gate = DelGate::Wrote;
            engine_host_registry::Registry persisted;
            const auto outcome = engine_host_registry::UpdateRegistryTransaction(
                models_dir,
                [&](engine_host_registry::Registry& fresh,
                    engine_host_registry::LoadStatus status) {
                    using MV = engine_host_registry::MergeVerdict;
                    if (status != engine_host_registry::LoadStatus::Ok &&
                        status != engine_host_registry::LoadStatus::Missing) {
                        gate = DelGate::Damaged;
                        return MV::Abort; // damaged fresh doc: never overwritten
                    }
                    if (!RemoveUserModelEntry(fresh, old_id)) {
                        gate = DelGate::EntryMissing;
                        return MV::Abort;
                    }
                    persisted = fresh;
                    return MV::Write;
                });
            if (gate == DelGate::Damaged) {
                ::MessageBoxW(dlg, I18n::Get(StringId::GgufManagerErrRegistryDamaged).c_str(),
                              I18n::Get(StringId::GgufManagerTitle).c_str(),
                              MB_OK | MB_ICONERROR);
                DIAG_F("UI/GgufManager/017: delete refused (damaged registry, disk untouched id=%s)\n",
                       old_id.c_str());
                return TRUE;
            }
            if (gate == DelGate::EntryMissing) {
                // Concurrent delete: the disk document no longer owns the
                // entry; nothing is persisted (same surface as the up-front
                // refusal below used to have).
                DIAG_F("UI/GgufManager/013: delete refused (missing or bundled id=%s)\n",
                       old_id.c_str());
                return TRUE;
            }
            if (!ReportRegistryWriteFailure(dlg, outcome)) {
                return TRUE;
            }
            st->registry = std::move(persisted);
            // REQ-048 R2-D: when the deleted model was the active binding,
            // reset user_model_id and fall engine_type back to "auto" — with
            // the runtime re-point, mirroring the registration pipeline's
            // config-only-would-stale precedent (RegisterUserGgufModel §5).
            // V10F (261122_0002 P3-C4, G3-2): the reset is gated on the LIVE
            // user_gguf route, exactly like the manager list's active marker
            // (RebuildManagerList: user_model_id == id && engine_type ==
            // "user_gguf"). Without the engine_type half, deleting a stale
            // registration while the user runs google/openai silently flipped
            // the user's chosen engine to "auto" — a registration-management
            // action must never re-route a live translation engine.
            if (st->config->user_model_id == old_id &&
                st->config->engine_type == "user_gguf") {
                st->config->SetUserModelId("");
                st->config->SetEngineTypeName("auto");
                st->engine->SetEngineType(EngineType::Auto);
                // REQ-051 U-2: the user-model route is gone — the display
                // stem must not linger on the Auto (pinned Hy-MT2) leg.
                st->engine->SetUserModelDisplayStem({});
                st->config->SaveToFile();
            }
            st->registry_changed = true;
            // V10F (G1): removing a registration can dissolve a duplicate
            // group (the warning must clear) or change the cleanup target set.
            RefreshManagerView(dlg, st);
            GgufShowStatusToast(dlg, st, I18n::Get(StringId::GgufManagerDone));
            DIAG_F("UI/GgufManager/014: deleted model registration id=%s (file kept on disk)\n",
                   old_id.c_str());
            return TRUE;
        }
        case IDC_MGR_ACTIVATE: {
            // 261129_0001 (urgent v0.10.11 replacement): [모델 설정] activates
            // the selected model through the SAME helper the list double-click
            // runs. The slot previously held the [로드 방식 전환] residency
            // toggle, which flipped the registry's eviction policy between the
            // sticky and evict legs while looking like a model-load action;
            // that mutation is gone from this dialog entirely. Per-entry
            // residency (the registry per-entry eviction flag) is display-only
            // now — the row labels still show it, but no chat UI writes it.
            // The tray's "번역 모델 로드 설정…" dialog is a DIFFERENT knob: it
            // edits the FAMILY load mode (engine_host.warmup, load-when-used
            // vs preload), never this per-entry eviction flag. No registry
            // write of any kind may ever return to this branch — in particular
            // never one that "restores" residency.
            //
            // Defensive guard: the button is grayed unless a user row is
            // selected (SyncManagerActionButtons), so the click path cannot
            // reach an unselected state; the helper re-checks it anyway.
            ActivateSelectedUserModel(dlg, st);
            return TRUE;
        }
        case IDC_MGR_DEDUPE: {
            // REQ-060: [중복 정리] — Recycle-Bin-only move of the unregistered
            // duplicate copies (see RunDuplicateCleanup).
            RunDuplicateCleanup(dlg, st);
            return TRUE;
        }
        case IDCANCEL:
            ::EndDialog(dlg, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    case kMsgGgufManagerReload: {
        // 261228 FINAL-P1-14: an async file-picker registration completed
        // while this dialog was open — the [파일에서 추가…] arm's own reload
        // ran when its callback returned, BEFORE the registry write landed in
        // CompleteUserGgufRegistration (which posts this (0,0) wake-up).
        // Same reload contract as that arm: registry_changed for the
        // caller's tray refresh, loud abort on a damaged registry, rebuild +
        // duplicate warning in one RefreshManagerView step.
        if (st == nullptr) return TRUE;
        st->registry_changed = true;
        if (!LoadManagerRegistry(dlg, st)) {
            ::EndDialog(dlg, IDCANCEL);
            return TRUE;
        }
        RefreshManagerView(dlg, st);
        return TRUE;
    }
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        // 261227 4F: High Contrast keeps the system control colors.
        if (ui::chrome::ShouldUseSystemHighContrastColors()) return FALSE;
        HBRUSH brush =
            ManagerDarkBrushes().HandleCtlColor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        if (brush == nullptr) {
            return FALSE;
        }
        return reinterpret_cast<INT_PTR>(brush);
    }
    case WM_DESTROY:
        // 261228 FINAL-P1-14: unpublish the live HWND first — a late async
        // completion post then fails its IsWindow guard instead of landing on
        // a dialog that is going away.
        if (g_live_gguf_manager_hwnd == dlg) {
            g_live_gguf_manager_hwnd = nullptr;
        }
        // 261128_0001 (core-dialog chrome): release the dark brush set with
        // the window (each nested dialog owns its own holder).
        ManagerDarkBrushes().Reset();
        // 261227 4F: release the list-row typography with the dialog.
        if (st != nullptr) {
            if (st->status_timer != 0) {
                ::KillTimer(dlg, st->status_timer);
                st->status_timer = 0;
            }
            st->status_text.clear();
            st->status_deadline = 0;
            dialogchrome::SetDialogRelayoutHook(dlg, nullptr);
            GgufRestoreDialogFont(dlg, st);
            if (st->id_font != nullptr) {
                ::DeleteObject(st->id_font);
                st->id_font = nullptr;
            }
            if (st->mono_font != nullptr) {
                ::DeleteObject(st->mono_font);
                st->mono_font = nullptr;
            }
        }
        return FALSE;
    }
    return FALSE;
}

} // namespace

// ---- Pure helpers (declared in the header, linked into the unit suite) ----

GgufModelIdError ValidateUserModelId(const std::string& new_id,
                                     const engine_host_registry::Registry& registry,
                                     const std::string& current_id) {
    if (new_id.empty()) {
        return GgufModelIdError::Empty;
    }
    if (new_id.size() > kMaxUserModelIdLen) {
        return GgufModelIdError::TooLong;
    }
    for (const unsigned char c : new_id) {
        // REQ-048 R2-D: no whitespace (incl. space/tab), no control chars, and
        // no path separators / drive colon (a registry id must stay a plain
        // label, never a path fragment). Non-ASCII filename stems stay legal
        // (the registration pipeline can produce them).
        if (c <= 0x20 || c == 0x7F) {
            return GgufModelIdError::BadChars;
        }
        if (c == '/' || c == '\\' || c == ':') {
            return GgufModelIdError::BadChars;
        }
    }
    for (const auto& m : registry.models) {
        if (m.id != current_id && m.id == new_id) {
            return GgufModelIdError::Duplicate;
        }
    }
    return GgufModelIdError::Ok;
}

std::vector<const engine_host_registry::ModelEntry*>
UserModelsOf(const engine_host_registry::Registry& registry) {
    std::vector<const engine_host_registry::ModelEntry*> out;
    for (const auto& m : registry.models) {
        if (m.origin != "bundled") {
            out.push_back(&m);
        }
    }
    return out;
}

bool RenameUserModelEntry(engine_host_registry::Registry& registry,
                          const std::string& old_id, const std::string& new_id) {
    for (auto& m : registry.models) {
        if (m.id != old_id) {
            continue;
        }
        // Bundled entries are unconditionally preserved (double guard: the
        // manager list never shows them either).
        if (m.origin == "bundled") {
            return false;
        }
        if (registry.FindModel(new_id) != nullptr) {
            return false;
        }
        m.id = new_id;
        return true;
    }
    return false;
}

bool RemoveUserModelEntry(engine_host_registry::Registry& registry,
                          const std::string& id) {
    for (auto it = registry.models.begin(); it != registry.models.end(); ++it) {
        if (it->id == id && it->origin != "bundled") {
            registry.models.erase(it);
            return true;
        }
    }
    return false;
}

// REQ-060 (declared in the header): the resident-policy list-label suffix.
StringId ManagerPolicySuffixId(const std::string& eviction) {
    return eviction == "sticky" ? StringId::GgufPolicySticky
                                : StringId::GgufPolicyEvict;
}

// REQ-060 (declared in the header): the duplicate-comparison stem — ".gguf"
// tail (case-insensitive) then a trailing "_<digits>" copy suffix stripped.
std::string ManagerDuplicateStem(const std::string& filename) {
    constexpr std::string_view kExt = ".gguf";
    std::string stem = filename;
    if (stem.size() > kExt.size()) {
        bool tail = true;
        for (size_t i = 0; i < kExt.size(); ++i) {
            if (std::tolower(static_cast<unsigned char>(
                    stem[stem.size() - kExt.size() + i])) !=
                std::tolower(static_cast<unsigned char>(kExt[i]))) {
                tail = false;
                break;
            }
        }
        if (tail) {
            stem.resize(stem.size() - kExt.size());
        }
    }
    // Strip a trailing "_<digits>" copy suffix ("model_2" -> "model"). A bare
    // trailing underscore or a digits-only name is left alone.
    size_t digits = 0;
    while (digits < stem.size() &&
           std::isdigit(static_cast<unsigned char>(stem[stem.size() - 1 - digits]))) {
        ++digits;
    }
    if (digits > 0 && digits < stem.size() &&
        stem[stem.size() - 1 - digits] == '_') {
        stem.resize(stem.size() - 1 - digits);
    }
    return stem;
}

// REQ-060 M-1 fix (declared in the header): the cleanup guard — `file_name`
// is registered when ANY registry entry (the bundled origin included) lists
// it in files[] (files[1+] included, not only files[0]). The compare folds
// ASCII case (ManagerLower) on both sides: the store is a Windows volume, so
// "Hy-MT2-1.8B-Q8_0.gguf" registered and a "hy-mt2-1.8b-q8_0.gguf" store
// entry are the same file. Pure scan, no I/O.
bool IsRegisteredModelFile(const engine_host_registry::Registry& registry,
                           const std::wstring& file_name) {
    const std::wstring needle = ManagerLower(file_name);
    for (const auto& m : registry.models) {
        for (const auto& f : m.files) {
            if (ManagerLower(ToUtf16(f)) == needle) {
                return true;
            }
        }
    }
    return false;
}

// V10F (261122_0002 P3-C4, G3-1), declared in the header: the reuse compare is
// ManagerLower's A-Z-only fold applied to the UTF-8 bytes (the store is a
// Windows volume — file-name lookup is case-insensitive). Non-ASCII bytes are
// compared EXACTLY: unlike a ToUtf16 round trip, no invalid byte sequence can
// collapse into U+FFFD and make two different names look equal.
bool ManagerFileNameMatches(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        unsigned char ca = static_cast<unsigned char>(a[i]);
        unsigned char cb = static_cast<unsigned char>(b[i]);
        if (ca >= 'A' && ca <= 'Z') {
            ca = static_cast<unsigned char>(ca - 'A' + 'a');
        }
        if (cb >= 'A' && cb <= 'Z') {
            cb = static_cast<unsigned char>(cb - 'A' + 'a');
        }
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

// V10F (261122_0002 P3-C4, G3-4), declared in the header: percent-encode the
// bytes a WinHTTP request line cannot carry (space, controls, non-ASCII) while
// leaving an already-encoded %HH triplet alone.
std::string HfPercentEncodeRequestPath(std::string_view path) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    auto is_hex = [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
               (c >= 'A' && c <= 'F');
    };
    std::string out;
    out.reserve(path.size() + 16);
    for (size_t i = 0; i < path.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(path[i]);
        if (c == '%') {
            if (i + 2 < path.size() && is_hex(path[i + 1]) &&
                is_hex(path[i + 2])) {
                out.append(path.substr(i, 3)); // an existing triplet stays as-is
                i += 2;
            } else {
                // A lone '%' (or a truncated/ bogus triplet) encodes to %25 so
                // it can never start a bogus triplet on the request line.
                out.append("%25");
            }
            continue;
        }
        if (c <= 0x20 || c >= 0x7F) {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0x0F]);
            out.push_back(kHex[c & 0x0F]);
            continue;
        }
        out.push_back(static_cast<char>(c));
    }
    return out;
}

// ---- V10F-R1 F-15: the explicit redirect follower (pure, headless-testable)
//
// The download worker pins the session redirect policy to NEVER and re-targets
// 3xx hops ONLY through these two gates — the update_checker SplitHttpsUrl /
// IsAllowedUpdateHost discipline (a redirect Location is attacker-influenceable
// under endpoint compromise, so every hop must stay on Hugging Face's own
// infrastructure).

bool IsAllowedHfDownloadHost(std::string_view host) {
    // The exact origin host plus HF's own CDN suffixes. Every check needs at
    // least one label char before the dot, so the bare suffix domains
    // (".huggingface.co" / ".hf.co" are not registrable anyway) match nothing.
    if (host == "huggingface.co") return true;
    constexpr std::string_view kHfCoSuffix = ".huggingface.co";
    if (host.size() > kHfCoSuffix.size() &&
        host.compare(host.size() - kHfCoSuffix.size(), kHfCoSuffix.size(),
                     kHfCoSuffix) == 0) {
        return true;
    }
    constexpr std::string_view kCoSuffix = ".hf.co";
    return host.size() > kCoSuffix.size() &&
           host.compare(host.size() - kCoSuffix.size(), kCoSuffix.size(),
                        kCoSuffix) == 0;
}

bool SplitHfRedirectLocation(std::string_view url, std::string* out_host,
                             std::string* out_path) {
    if (out_host) out_host->clear();
    if (out_path) out_path->clear();
    constexpr std::string_view kPrefix = "https://";
    if (url.substr(0, kPrefix.size()) != kPrefix) return false;
    const std::string_view rest = url.substr(kPrefix.size());
    const size_t slash = rest.find('/');
    const std::string_view host = rest.substr(0, slash);
    // Fail-closed: an empty host, userinfo or an explicit port is refused
    // (HF serves on the default https port; the follower connects there).
    if (host.empty() || host.find('@') != std::string_view::npos ||
        host.find(':') != std::string_view::npos) {
        return false;
    }
    if (out_host) out_host->assign(host);
    if (out_path) {
        out_path->assign(slash == std::string_view::npos
                             ? "/"
                             : rest.substr(slash));
    }
    return true;
}

// ---- REQ-050: Hugging Face resolve-URL gate (pure, headless-testable) -----

bool IsHfResolveUrl(std::string_view url) {
    // Scheme + host pinned, case-sensitive: a lookalike host or casing can
    // never reach WinHTTP (fail-closed).
    constexpr std::string_view kPrefix = "https://huggingface.co/";
    if (url.rfind(kPrefix, 0) != 0) {
        return false;
    }
    // Query/fragment tricks are rejected outright.
    if (url.find_first_of("?#") != std::string_view::npos) {
        return false;
    }
    const std::string_view rest = url.substr(kPrefix.size());
    const size_t resolve_pos = rest.find("/resolve/");
    if (resolve_pos == std::string_view::npos || resolve_pos == 0) {
        return false; // missing marker, or an empty repo segment
    }
    const std::string_view after =
        rest.substr(resolve_pos + std::string_view("/resolve/").size());
    const size_t slash = after.find('/');
    if (slash == std::string_view::npos || slash == 0) {
        return false; // a file path with a non-empty revision is required
    }
    const std::string_view path = after.substr(slash + 1);
    if (path.empty() || path.back() == '/') {
        return false; // empty file path / empty last segment
    }
    // Every remaining segment must be non-empty and free of dot-segments.
    size_t seg_start = 0;
    for (;;) {
        const size_t seg_end = path.find('/', seg_start);
        const std::string_view seg = path.substr(
            seg_start, seg_end == std::string_view::npos
                           ? std::string_view::npos
                           : seg_end - seg_start);
        if (seg.empty() || seg == "." || seg == "..") {
            return false;
        }
        if (seg_end == std::string_view::npos) {
            break;
        }
        seg_start = seg_end + 1;
    }
    return true;
}

namespace {

// REQ-050 (2-1): strict percent-decoder for the show_file_info query value.
// Only %HH triplets are decoded; every other byte passes through verbatim.
// Returns false on a malformed triplet so a partially decoded value can never
// reach the normalized URL (fail-closed, same house policy as the URL gate).
bool HfPercentDecode(std::string_view in, std::string* out) {
    out->clear();
    out->reserve(in.size());
    auto hexval = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] != '%') {
            out->push_back(in[i]);
            continue;
        }
        if (i + 2 >= in.size()) {
            return false; // truncated triplet
        }
        const int hi = hexval(in[i + 1]);
        const int lo = hexval(in[i + 2]);
        if (hi < 0 || lo < 0) {
            return false; // non-hex digits
        }
        out->push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
    }
    return true;
}

// REQ-050 (2-1): the segment rules shared by the auto-conversion branches.
// Mirrors IsHfResolveUrl's per-segment checks (non-empty, no "." / "..") and
// additionally bans '\' and control chars, which the canonical gate leaves to
// HfResolveFilename — the normalizer must never emit them in the first place.
// Bytes >= 0x80 pass through (percent-encoded UTF-8 filenames stay legal).
bool HfValidRepoRelPath(std::string_view path) {
    if (path.empty() || path.front() == '/' || path.back() == '/') {
        return false;
    }
    size_t seg_start = 0;
    for (;;) {
        const size_t seg_end = path.find('/', seg_start);
        const std::string_view seg = path.substr(
            seg_start, seg_end == std::string_view::npos
                           ? std::string_view::npos
                           : seg_end - seg_start);
        if (seg.empty() || seg == "." || seg == "..") {
            return false;
        }
        for (const unsigned char c : seg) {
            if (c < 0x20 || c == 0x7F || c == '\\') {
                return false;
            }
        }
        if (seg_end == std::string_view::npos) {
            break;
        }
        seg_start = seg_end + 1;
    }
    return true;
}

} // namespace

bool NormalizeHfUrl(std::string_view url, std::string* out_resolve_url) {
    if (out_resolve_url) {
        out_resolve_url->clear();
    }
    if (!out_resolve_url || url.empty()) {
        return false; // null out-parameter is a safe no-op false
    }
    // (1) The canonical resolve URL passes through verbatim — IsHfResolveUrl
    //     stays the single authority on that shape (queries/fragments still
    //     rejected there).
    if (IsHfResolveUrl(url)) {
        *out_resolve_url = std::string(url);
        return true;
    }
    constexpr std::string_view kPrefix = "https://huggingface.co/";
    if (url.rfind(kPrefix, 0) != 0) {
        return false; // pinned host only (also rejects http, lookalikes)
    }
    if (url.find('#') != std::string_view::npos) {
        return false; // fragments are never accepted
    }
    const std::string_view rest = url.substr(kPrefix.size());
    const size_t q_pos = rest.find('?');
    if (q_pos == std::string_view::npos) {
        // (2) Blob link: <repo>/blob/<rev>/<file...> -> <repo>/resolve/<rev>/<file...>
        const std::string_view path = rest;
        const size_t blob_pos = path.find("/blob/");
        if (blob_pos == std::string_view::npos) {
            return false; // page URL without query / /tree/ path / bad resolve
        }
        const std::string_view repo = path.substr(0, blob_pos);
        const std::string_view tail = path.substr(blob_pos + std::string_view("/blob/").size());
        const size_t slash = tail.find('/');
        if (slash == std::string_view::npos || slash == 0) {
            return false; // a revision and a file path are both required
        }
        const std::string_view rev = tail.substr(0, slash);
        const std::string_view file = tail.substr(slash + 1);
        if (!HfValidRepoRelPath(repo) || !HfValidRepoRelPath(rev) ||
            !HfValidRepoRelPath(file)) {
            return false; // empty/dot segments, traversal, '\' or controls
        }
        if (repo.find("/resolve/") != std::string_view::npos ||
            repo.find("/tree/") != std::string_view::npos ||
            repo.find("/blob/") != std::string_view::npos) {
            return false; // reserved markers inside the repo path
        }
        std::string candidate = std::string(kPrefix) + std::string(repo) +
                                "/resolve/" + std::string(rev) + "/" +
                                std::string(file);
        if (!IsHfResolveUrl(candidate)) {
            return false; // belt and braces: canonical re-validation
        }
        *out_resolve_url = std::move(candidate);
        return true;
    }
    // (3) Model page URL: <repo>?show_file_info=<file> (percent-decoded) ->
    //     <repo>/resolve/main/<file>. The file is undeterminable from any
    //     other page shape, so those fail closed here (bare page, /tree/…).
    const std::string_view path = rest.substr(0, q_pos);
    const std::string_view query = rest.substr(q_pos + 1);
    if (!HfValidRepoRelPath(path)) {
        return false;
    }
    if (path.find("/resolve/") != std::string_view::npos ||
        path.find("/blob/") != std::string_view::npos ||
        path.find("/tree/") != std::string_view::npos) {
        return false; // reserved markers inside the repo path
    }
    if (query.empty()) {
        return false;
    }
    // Exactly one show_file_info parameter; ANY other parameter is rejected
    // outright (fail-closed; multiple show_file_info params are ambiguous).
    std::string_view raw_value;
    int seen = 0;
    size_t seg_start = 0;
    for (;;) {
        const size_t seg_end = query.find('&', seg_start);
        const std::string_view pair = query.substr(
            seg_start, seg_end == std::string_view::npos
                           ? std::string_view::npos
                           : seg_end - seg_start);
        constexpr std::string_view kKey = "show_file_info=";
        if (pair.rfind(kKey, 0) != 0) {
            return false; // unknown parameter (incl. a bare key without '=')
        }
        raw_value = pair.substr(kKey.size());
        if (++seen > 1) {
            return false; // multiple show_file_info params
        }
        if (seg_end == std::string_view::npos) {
            break;
        }
        seg_start = seg_end + 1;
    }
    // Raw value hygiene: '+', raw space and control bytes are ambiguous or
    // invalid inside a URL; a real HF page percent-encodes them instead.
    for (const unsigned char c : raw_value) {
        if (c <= 0x20 || c == 0x7F || c == '+') {
            return false;
        }
    }
    std::string file;
    if (!HfPercentDecode(raw_value, &file) || !HfValidRepoRelPath(file)) {
        return false; // malformed triplet or traversal after decoding
    }
    const std::string candidate = std::string(kPrefix) + std::string(path) +
                                  "/resolve/main/" + std::move(file);
    if (!IsHfResolveUrl(candidate)) {
        return false; // belt and braces: canonical re-validation
    }
    *out_resolve_url = candidate;
    return true;
}

// REQ-050: filename length ceiling. NTFS allows 255, but the models dir
// prefix + this name must stay comfortably inside the classic MAX_PATH for
// every consumer (worker, registry writer, installer), so the derived name
// is capped well below the filesystem limit.
inline constexpr std::size_t kHfMaxFilenameLen = 200;

bool HfResolveFilename(std::string_view url, std::string* out_filename) {
    if (out_filename) {
        out_filename->clear();
    }
    if (!out_filename || !IsHfResolveUrl(url)) {
        return false;
    }
    const size_t last_slash = url.find_last_of('/');
    const std::string_view last = url.substr(last_slash + 1);
    if (last.empty() || last == "." || last == ".." ||
        last.size() > kHfMaxFilenameLen) {
        return false;
    }
    // IsBareFilename covers separators / drive colon / control chars; Windows
    // filenames additionally forbid these.
    if (!engine_host_json::IsBareFilename(last)) {
        return false;
    }
    if (last.find_first_of("<>\"|?*") != std::string_view::npos) {
        return false;
    }
    *out_filename = std::string(last);
    return true;
}

// REQ-048 R2-D + REQ-050 + REQ-060: production manager item-set emission,
// split out of ShowGgufModelManagerDialog so the unit suite serializes the
// exact bytes the dialog hands to DialogBoxIndirectParamW (BuildOpenAiTemplate
// precedent). itemCount must match the AddItem calls below. REQ-050 added the
// top-row add-method buttons ([파일에서 추가…] / [Hugging Face에서 추가…]) and
// shifted the list + action row down by 16 DLU; REQ-060 widened the shell
// 242 -> 284 DLU (room for the fourth action button) and added a fourth button
// to the action row. 261129_0001 repurposed that fourth slot (id 4106, rect
// 144,86,62,13) from the [로드 방식 전환] residency toggle to [모델 설정],
// which activates the selected model exactly like the list double-click:
//   add-file + add-HF + list + empty placeholder + Rename + Delete +
//   Activate(261129_0001) + Close(IDCANCEL) = 8.
void BuildGgufManagerTemplate(TemplateBuilder& tb) {
    const DWORD LBX = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP |
                      WS_VSCROLL | LBS_NOTIFY;
    const DWORD LBL = WS_CHILD | WS_VISIBLE;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
    const WORD STATIC_CLS = 0x0082;  // "STATIC"
    const WORD BTN_CLS    = 0x0080;  // "BUTTON"
    const WORD LIST_CLS   = 0x0083;  // "LISTBOX"

    // REQ-050: top row — the two add methods. (REQ-060: while a duplicate
    // warning is active the runtime pair in ApplyDuplicateWarning hides these
    // and shows the warning label + [중복 정리] button in their place.)
    // 261227 P1-17: REQ-060 widened the shell 242 -> 284 DLU for the fourth
    // action button but left this row and the list at the old x=234 edge, so
    // the right 50 DLU of the top row and list rendered as dead grey. Both
    // now stop at 276, the same 8-DLU margin the action row uses.
    tb.AddItem(BTN, 8, 5, 131, 13, IDC_MGR_ADD_FILE, BTN_CLS,
               I18n::Get(StringId::GgufManagerAddFile));
    tb.AddItem(BTN, 145, 5, 131, 13, IDC_MGR_ADD_HF, BTN_CLS,
               I18n::Get(StringId::GgufManagerAddHf));
    // REQ-050: shifted 6 -> 22 DLU (below the add row).
    tb.AddItem(LBX, 8, 22, 268, 58, IDC_MGR_LIST, LIST_CLS, L"");
    tb.AddItem(LBL, 8, 22, 268, 58, IDC_MGR_EMPTY, STATIC_CLS,
               I18n::Get(StringId::GgufManagerEmpty));
    // REQ-060: the action row now carries four buttons (shell widened to
    // 284 DLU): Rename / Delete keep their widths, the activate button owns
    // x=144 (the slot the residency toggle used), and Close slides right to
    // x=212.
    tb.AddItem(BTN, 8, 86, 60, 13, IDC_MGR_RENAME, BTN_CLS,
               I18n::Get(StringId::GgufManagerRename));
    tb.AddItem(BTN, 76, 86, 60, 13, IDC_MGR_DELETE, BTN_CLS,
               I18n::Get(StringId::GgufManagerDelete));
    tb.AddItem(BTN, 144, 86, 62, 13, IDC_MGR_ACTIVATE, BTN_CLS,
               I18n::Get(StringId::GgufManagerActivateModel));
    // Close doubles as IDCANCEL so Esc dismisses the dialog (Win32 default).
    tb.AddItem(BTN, 212, 86, 62, 13, IDCANCEL, BTN_CLS,
               I18n::Get(StringId::GgufManagerClose));
}

bool ShowGgufModelManagerDialog(HWND parent, AppConfig& config,
                                TranslationManager& engine,
                                const std::function<void()>& add_from_file) {
    ManagerDialogState st;
    st.config = &config;
    st.engine = &engine;
    st.add_from_file = add_from_file;

    const std::wstring title = I18n::Get(StringId::GgufManagerTitle);
    TemplateBuilder tb;
    // REQ-060: 284x112 shell, 8 items — the fourth action button joined the
    // 7-item REQ-050 template (widened so the action row carries four
    // buttons without label clipping). 261129_0001: that slot is now the
    // IDC_MGR_ACTIVATE button, still 8 items.
    tb.Begin(title, 284, 112, /*itemCount=*/8);
    BuildGgufManagerTemplate(tb);

    const INT_PTR rc = ::DialogBoxIndirectParamW(
        ::GetModuleHandleW(nullptr), tb.Get(), parent, GgufManagerProc,
        reinterpret_cast<LPARAM>(&st));
    (void)rc; // IDCANCEL vs IDOK carries no extra meaning; registry_changed does
    return st.registry_changed;
}

// REQ-050: the Hugging Face add-dialog item set (split out for the unit
// suite, the BuildGgufManagerTemplate precedent). itemCount must match the
// AddItem calls below: URL label + URL edit + status static + Download(IDOK)
// + Cancel(IDCANCEL) = 5. The progress bar is NOT a template item (see the
// header note); the dialog proc creates msctls_progress32 at runtime.
//
// REQ-050 (user item 2-2): 256x88 -> 262x92. Every control now sits fully
// inside the client rect with >= 6 DLU margins on ALL sides (the old template
// only kept 8 on the right of a 240-wide edit inside 256 — and the runtime
// progress bar, created from raw DLU-as-pixel numbers, landed across the URL
// edit; see kHfProgressRectDlu). y-order: label, edit, progress (runtime,
// y 35..47), status, buttons.
void BuildHfAddTemplate(TemplateBuilder& tb) {
    const DWORD LBL = WS_CHILD | WS_VISIBLE;
    const DWORD EDT = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
    const WORD STATIC_CLS = 0x0082;  // "STATIC"
    const WORD EDIT_CLS   = 0x0081;  // "EDIT"
    const WORD BTN_CLS    = 0x0080;  // "BUTTON"

    tb.AddItem(LBL, 8, 6, 140, 9, IDC_HF_URL_LABEL, STATIC_CLS,
               I18n::Get(StringId::HfUrlLabel));
    // REQ-050 (single-line edit limits): a single-line EDIT without
    // ES_AUTOHSCROLL rejects any input beyond its visible width (device-
    // confirmed: a 110-char model URL was truncated at ~76 chars on paste),
    // so the URL edit must scroll horizontally.
    tb.AddItem(EDT | ES_AUTOHSCROLL, 8, 17, 246, 12, IDC_HF_URL_EDIT, EDIT_CLS, L"");
    tb.AddItem(LBL, 8, 52, 246, 9, IDC_HF_STATUS, STATIC_CLS, L"");
    // [다운로드] doubles as IDOK (Enter in the edit starts the download);
    // the label reuses DialogOk — the action-button half of the OK/Cancel
    // pair — per the REQ-050 string budget (cancel reuses DialogCancel).
    tb.AddItem(BTN | BS_DEFPUSHBUTTON, 118, 68, 64, 13, IDOK, BTN_CLS,
               I18n::Get(StringId::DialogOk));
    tb.AddItem(BTN, 190, 68, 64, 13, IDCANCEL, BTN_CLS,
               I18n::Get(StringId::DialogCancel));
}

bool ShowHfAddDialog(HWND parent, AppConfig& config, TranslationManager& engine) {
    HfAddDialogState st;
    st.config = &config;
    st.engine = &engine;

    const std::wstring title = I18n::Get(StringId::HfAddTitle);
    TemplateBuilder tb;
    tb.Begin(title, 262, 92, /*itemCount=*/5);
    BuildHfAddTemplate(tb);

    const INT_PTR rc = ::DialogBoxIndirectParamW(
        ::GetModuleHandleW(nullptr), tb.Get(), parent, HfAddProc,
        reinterpret_cast<LPARAM>(&st));
    (void)rc; // registered carries the meaning
    // The worker is joined on every exit path (cancel + done handlers)
    // BEFORE EndDialog, so no thread can outlive this stack state.
    // 261228 P2-10: post-modal safety join — if any exit path ever missed the
    // join, `st` (this stack frame) would dangle under a live worker, so join
    // here before returning no matter which path closed the dialog.
    if (st.worker.joinable()) {
        HfJoinWorker(&st);
    }
    return st.registered;
}

} // namespace emebalachat
