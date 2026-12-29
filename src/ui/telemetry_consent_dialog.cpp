// ---------------------------------------------------------------------------
// telemetry_consent_dialog.cpp (261226_0001 Wave 4a Unit G, T4a telemetry)
// See the header contract. Dark chrome via window_chrome.hpp (same recipe as
// account_auth_dialog.cpp); no modal MessageBox, no network, no config I/O.
// ---------------------------------------------------------------------------

#include "ui/telemetry_consent_dialog.hpp"

#include <windows.h>
#include <shellapi.h>

#include <cstring>
#include <string>
#include <utility>

#include "diag_logger.hpp"
#include "dpi.hpp" // 261228 P2 #12: multi-monitor origin clamp (WM_DPICHANGED)
#include "i18n.hpp"
#include "openai_settings_window.hpp" // TemplateBuilder
#include "telemetry_payload.hpp"      // kTelemetrySourceUrl / kTelemetryPrivacyPolicyUrl
#include "ui/theme.hpp"
#include "unicode_utils.hpp"
#include "window_chrome.hpp"

namespace emebalachat {

namespace {

constexpr short kConsentDlgW = 380;
constexpr short kConsentDlgH = 220;
// DLU shift applied when the inline JSON preview expands the dialog.
constexpr int kConsentPreviewGrowDlu = 60;
constexpr int kConsentLegalShownYDlu = 196;
constexpr int kConsentFineShownYDlu = 222;
constexpr int kConsentButtonsShownYDlu = 252;

struct ConsentDialogState {
    std::function<std::string()> payload_preview;
    bool json_shown = false;
    bool heap_owned = false;
};

struct PreviewDialogState {
    std::string json;
    bool heap_owned = false;
};

HWND g_live_consent_dlg = nullptr;
HWND g_live_preview_dlg = nullptr;

COLORREF TelGdiColor(UINT32 rgb) {
    return static_cast<COLORREF>(((rgb & 0xFF0000) >> 16) | (rgb & 0x00FF00) |
                                 ((rgb & 0x0000FF) << 16));
}

ui::chrome::DarkDialogBrushes& TelDarkBrushes() {
    static ui::chrome::DarkDialogBrushes brushes;
    return brushes;
}

void ApplyTelChrome(HWND dlg) {
    // 261228 P2 #12: system High Contrast owns the palette and native painting.
    // Undo any dark window state an earlier non-HC pass applied (live toggle)
    // and skip the dark brush set, DWM caption and explorer tree walk entirely.
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        ui::chrome::ApplyDarkCaption(dlg, false);
        ui::chrome::ResetWin11WindowChromeColors(dlg);
        ui::chrome::RevertDarkExplorerThemeTree(dlg);
        TelDarkBrushes().Reset();
        return;
    }
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    TelDarkBrushes().SetColors(TelGdiColor(t.surface_card),
                               TelGdiColor(t.surface_elevated),
                               TelGdiColor(t.text_primary),
                               TelGdiColor(t.text_secondary));
    ui::chrome::ApplyDialogDarkChrome(dlg, TelGdiColor(t.surface_canvas),
                                      TelGdiColor(t.border_outer));
    ui::chrome::ApplyDarkExplorerThemeTree(dlg);
}

void SetCtrlText(HWND dlg, int id, const wchar_t* text) {
    if (HWND c = ::GetDlgItem(dlg, id)) {
        ::SetWindowTextW(c, text);
    }
}

void OpenFixedUrl(HWND owner, const char* url) {
    // Exact-match gate (remediation LOW): ONLY the two compile-time constants
    // may ever reach ShellExecuteW; a prefix check is not enough.
    const bool allowed =
        std::strcmp(url, telemetry::kTelemetrySourceUrl) == 0 ||
        std::strcmp(url, telemetry::kTelemetryPrivacyPolicyUrl) == 0;
    if (!allowed) return;
    std::wstring wide;
    for (const char* p = url; *p != '\0'; ++p) {
        wide += static_cast<wchar_t>(static_cast<unsigned char>(*p));
    }
    ::ShellExecuteW(owner, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// Moves one child control to a new dialog-unit Y (keeping its X and size).
void MoveChildToDluY(HWND dlg, int id, int new_y_dlu) {
    HWND c = ::GetDlgItem(dlg, id);
    if (c == nullptr) return;
    RECT wr{};
    if (!::GetWindowRect(c, &wr)) return;
    POINT pt{wr.left, wr.top};
    ::MapWindowPoints(nullptr, dlg, &pt, 1);
    RECT dr{0, new_y_dlu, 0, 0};
    ::MapDialogRect(dlg, &dr);
    ::SetWindowPos(c, nullptr, pt.x, dr.top, 0, 0,
                   SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void PopulateInlinePreview(HWND dlg, ConsentDialogState* st) {
    if (st == nullptr) return;
    const std::string json =
        st->payload_preview ? st->payload_preview() : std::string();
    const std::wstring wjson = ToUtf16(json);
    if (HWND edit = ::GetDlgItem(dlg, kIdTelemetryConsentJson)) {
        ::SetWindowTextW(edit, wjson.c_str());
        ::ShowWindow(edit, SW_SHOW);
    }
    if (!st->json_shown) {
        MoveChildToDluY(dlg, kIdTelemetryConsentLegal, kConsentLegalShownYDlu);
        MoveChildToDluY(dlg, kIdTelemetryConsentFinePrint, kConsentFineShownYDlu);
        MoveChildToDluY(dlg, IDCANCEL, kConsentButtonsShownYDlu);
        MoveChildToDluY(dlg, IDOK, kConsentButtonsShownYDlu);
        RECT grow{0, 0, 0, kConsentPreviewGrowDlu};
        ::MapDialogRect(dlg, &grow);
        RECT wr{};
        if (::GetWindowRect(dlg, &wr)) {
            ::SetWindowPos(dlg, nullptr, 0, 0, wr.right - wr.left,
                           (wr.bottom - wr.top) + (grow.bottom - grow.top),
                           SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        st->json_shown = true;
    }
}

INT_PTR CALLBACK TelemetryConsentDialogProc(HWND dlg, UINT msg, WPARAM wp,
                                            LPARAM lp) {
    auto* st = reinterpret_cast<ConsentDialogState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    switch (msg) {
        case WM_INITDIALOG: {
            st = reinterpret_cast<ConsentDialogState*>(lp);
            ::SetWindowLongPtrW(dlg, GWLP_USERDATA,
                                reinterpret_cast<LONG_PTR>(st));
            g_live_consent_dlg = dlg;
            ApplyTelChrome(dlg);
            ::SetWindowTextW(dlg, I18n::Get(StringId::TelemetryConsentTitle).c_str());
            SetCtrlText(dlg, kIdTelemetryConsentBody,
                        I18n::Get(StringId::TelemetryConsentBody).c_str());
            SetCtrlText(dlg, kIdTelemetryConsentPreview,
                        I18n::Get(StringId::TelemetryConsentPreviewLink).c_str());
            SetCtrlText(dlg, kIdTelemetryConsentSource,
                        I18n::Get(StringId::TelemetryConsentSourceLink).c_str());
            SetCtrlText(dlg, kIdTelemetryConsentPrivacy,
                        I18n::Get(StringId::TelemetryConsentPrivacyLink).c_str());
            SetCtrlText(dlg, kIdTelemetryConsentLegal,
                        I18n::Get(StringId::TelemetryConsentLegal).c_str());
            SetCtrlText(dlg, kIdTelemetryConsentFinePrint,
                        I18n::Get(StringId::TelemetryConsentFinePrint).c_str());
            SetCtrlText(dlg, IDCANCEL,
                        I18n::Get(StringId::TelemetryConsentDecline).c_str());
            SetCtrlText(dlg, IDOK,
                        I18n::Get(StringId::TelemetryConsentAccept).c_str());
            // DEFAULT FOCUS = Don't Share (Model C locked decision).
            if (HWND decline = ::GetDlgItem(dlg, IDCANCEL)) {
                ::SetFocus(decline);
            }
            return TRUE;
        }
        case WM_COMMAND: {
            const int id = LOWORD(wp);
            const int code = HIWORD(wp);
            if (code == BN_CLICKED) {
                if (id == IDOK) {
                    ::EndDialog(dlg, IDOK);
                    return TRUE;
                }
                if (id == IDCANCEL) {
                    ::EndDialog(dlg, IDCANCEL);
                    return TRUE;
                }
                if (id == kIdTelemetryConsentPreview) {
                    PopulateInlinePreview(dlg, st);
                    return TRUE;
                }
                if (id == kIdTelemetryConsentSource) {
                    OpenFixedUrl(dlg, telemetry::kTelemetrySourceUrl);
                    return TRUE;
                }
                if (id == kIdTelemetryConsentPrivacy) {
                    OpenFixedUrl(dlg, telemetry::kTelemetryPrivacyPolicyUrl);
                    return TRUE;
                }
            }
            return FALSE;
        }
        case WM_CLOSE:
            // X button = dismissal = Declined (never asks again).
            ::EndDialog(dlg, IDCANCEL);
            return TRUE;
        case WM_DESTROY:
            if (g_live_consent_dlg == dlg) g_live_consent_dlg = nullptr;
            // 261228 P2 #12: release the shared dark brush set with the window.
            TelDarkBrushes().Reset();
            if (st != nullptr && st->heap_owned) {
                delete st;
                ::SetWindowLongPtrW(dlg, GWLP_USERDATA, 0);
            }
            return TRUE;
        case WM_DPICHANGED: {
            // 261228 P2 #12: the sibling dialogs' monitor clamp. This dialog
            // installs no shared chrome kit or relayout hook, so the clamp is
            // the DPI response and FALSE keeps the dialog manager's default.
            RECT frame{};
            ::GetWindowRect(dlg, &frame);
            MONITORINFO monitor{};
            monitor.cbSize = sizeof(monitor);
            if (::GetMonitorInfoW(::MonitorFromWindow(dlg, MONITOR_DEFAULTTONEAREST),
                                  &monitor) != FALSE) {
                const POINT origin = ui::ClampWindowOrigin(
                    frame.left, frame.top, frame.right - frame.left,
                    frame.bottom - frame.top, 8, monitor.rcWork);
                if (origin.x != frame.left || origin.y != frame.top) {
                    ::SetWindowPos(dlg, nullptr, origin.x, origin.y, 0, 0,
                                   SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
                }
            }
            return FALSE;
        }
        case WM_CTLCOLORDLG:
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            // 261228 P2 #12: High Contrast keeps the system control colors.
            if (ui::chrome::ShouldUseSystemHighContrastColors()) return FALSE;
            HBRUSH brush = TelDarkBrushes().HandleCtlColor(
                msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
            if (brush == nullptr) return FALSE;
            return reinterpret_cast<INT_PTR>(brush);
        }
        case WM_SETTINGCHANGE:
            // 261228 P2 #12: a live High Contrast toggle (SPI_SETHIGHCONTRAST)
            // re-applies the dialog chrome — the HC branch above reverts the
            // dark window state and drops the brush set; every other system-
            // parameter broadcast leaves the init-time decisions valid.
            if (wp == SPI_SETHIGHCONTRAST) {
                ApplyTelChrome(dlg);
                ::RedrawWindow(dlg, nullptr, nullptr,
                               RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
            }
            return FALSE;
        default:
            break;
    }
    return FALSE;
}

INT_PTR CALLBACK TelemetryPreviewDialogProc(HWND dlg, UINT msg, WPARAM wp,
                                            LPARAM lp) {
    auto* st = reinterpret_cast<PreviewDialogState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    switch (msg) {
        case WM_INITDIALOG: {
            st = reinterpret_cast<PreviewDialogState*>(lp);
            ::SetWindowLongPtrW(dlg, GWLP_USERDATA,
                                reinterpret_cast<LONG_PTR>(st));
            g_live_preview_dlg = dlg;
            ApplyTelChrome(dlg);
            if (st != nullptr) {
                const std::wstring wjson = ToUtf16(st->json);
                if (HWND edit = ::GetDlgItem(dlg, kIdTelemetryPreviewJson)) {
                    ::SetWindowTextW(edit, wjson.c_str());
                }
            }
            SetCtrlText(dlg, kIdTelemetryPreviewClose,
                        I18n::Get(StringId::SystemPromptCloseBtn).c_str());
            if (HWND close = ::GetDlgItem(dlg, kIdTelemetryPreviewClose)) {
                ::SetFocus(close);
            }
            return TRUE;
        }
        case WM_COMMAND: {
            const int id = LOWORD(wp);
            if (HIWORD(wp) == BN_CLICKED &&
                (id == kIdTelemetryPreviewClose || id == IDOK || id == IDCANCEL)) {
                ::EndDialog(dlg, IDOK);
                return TRUE;
            }
            return FALSE;
        }
        case WM_CLOSE:
            ::EndDialog(dlg, IDOK);
            return TRUE;
        case WM_DESTROY:
            if (g_live_preview_dlg == dlg) g_live_preview_dlg = nullptr;
            // 261228 P2 #12: release the shared dark brush set with the window.
            TelDarkBrushes().Reset();
            if (st != nullptr && st->heap_owned) {
                delete st;
                ::SetWindowLongPtrW(dlg, GWLP_USERDATA, 0);
            }
            return TRUE;
        case WM_DPICHANGED: {
            // 261228 P2 #12: the sibling dialogs' monitor clamp. This dialog
            // installs no shared chrome kit or relayout hook, so the clamp is
            // the DPI response and FALSE keeps the dialog manager's default.
            RECT frame{};
            ::GetWindowRect(dlg, &frame);
            MONITORINFO monitor{};
            monitor.cbSize = sizeof(monitor);
            if (::GetMonitorInfoW(::MonitorFromWindow(dlg, MONITOR_DEFAULTTONEAREST),
                                  &monitor) != FALSE) {
                const POINT origin = ui::ClampWindowOrigin(
                    frame.left, frame.top, frame.right - frame.left,
                    frame.bottom - frame.top, 8, monitor.rcWork);
                if (origin.x != frame.left || origin.y != frame.top) {
                    ::SetWindowPos(dlg, nullptr, origin.x, origin.y, 0, 0,
                                   SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
                }
            }
            return FALSE;
        }
        case WM_CTLCOLORDLG:
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            // 261228 P2 #12: High Contrast keeps the system control colors.
            if (ui::chrome::ShouldUseSystemHighContrastColors()) return FALSE;
            HBRUSH brush = TelDarkBrushes().HandleCtlColor(
                msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
            if (brush == nullptr) return FALSE;
            return reinterpret_cast<INT_PTR>(brush);
        }
        case WM_SETTINGCHANGE:
            // 261228 P2 #12: a live High Contrast toggle (SPI_SETHIGHCONTRAST)
            // re-applies the dialog chrome — the HC branch above reverts the
            // dark window state and drops the brush set; every other system-
            // parameter broadcast leaves the init-time decisions valid.
            if (wp == SPI_SETHIGHCONTRAST) {
                ApplyTelChrome(dlg);
                ::RedrawWindow(dlg, nullptr, nullptr,
                               RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
            }
            return FALSE;
        default:
            break;
    }
    return FALSE;
}

} // namespace

// ---- templates -------------------------------------------------------------

void BuildTelemetryConsentTemplate(TemplateBuilder& tb) {
    const DWORD EDIT_MULTI = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL |
                             ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL;
    const DWORD EDIT_JSON = WS_CHILD | WS_BORDER | WS_VSCROLL | ES_MULTILINE |
                            ES_READONLY | ES_AUTOVSCROLL; // hidden until Preview
    const DWORD LBL = WS_CHILD | WS_VISIBLE | SS_LEFT;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON;
    const DWORD BTN_DEFAULT =
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON;
    const WORD STATIC_CLS = 0x0082;
    const WORD BTN_CLS = 0x0080;
    const WORD EDIT_CLS = 0x0081;

    // 1. Body copy (read-only multiline edit so every locale scrolls).
    tb.AddItem(EDIT_MULTI, 8, 8, 364, 112, kIdTelemetryConsentBody, EDIT_CLS, L"");
    // 2-4. Link row: preview / source / privacy.
    tb.AddItem(BTN, 8, 126, 156, 14, kIdTelemetryConsentPreview, BTN_CLS, L"");
    tb.AddItem(BTN, 170, 126, 112, 14, kIdTelemetryConsentSource, BTN_CLS, L"");
    tb.AddItem(BTN, 288, 126, 84, 14, kIdTelemetryConsentPrivacy, BTN_CLS, L"");
    // 5. Inline JSON preview (hidden until the preview link is clicked).
    tb.AddItem(EDIT_JSON, 8, 144, 364, 52, kIdTelemetryConsentJson, EDIT_CLS, L"");
    // 6-7. Legal disclosure + fine print (moved down when the preview shows).
    tb.AddItem(LBL, 8, 144, 364, 24, kIdTelemetryConsentLegal, STATIC_CLS, L"");
    tb.AddItem(LBL, 8, 170, 364, 12, kIdTelemetryConsentFinePrint, STATIC_CLS, L"");
    // 8-9. Equal-weight buttons: LEFT = Don't Share (DEFAULT FOCUS),
    // RIGHT = Share Anonymous Stats. IDCANCEL/IDOK so Esc/X = Declined.
    tb.AddItem(BTN_DEFAULT, 100, 196, 128, 16, IDCANCEL, BTN_CLS, L"");
    tb.AddItem(BTN, 236, 196, 128, 16, IDOK, BTN_CLS, L"");
}

void BuildTelemetryPreviewTemplate(TemplateBuilder& tb) {
    const DWORD EDIT_JSON = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL |
                            ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL;
    const DWORD BTN_DEFAULT = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON;
    tb.AddItem(EDIT_JSON, 8, 8, 364, 210, kIdTelemetryPreviewJson, 0x0081, L"");
    tb.AddItem(BTN_DEFAULT, 308, 226, 64, 14, kIdTelemetryPreviewClose, 0x0080, L"");
}

// ---- modal entries ---------------------------------------------------------

TelemetryConsentChoice ShowTelemetryConsentDialog(
    HWND parent, std::function<std::string()> payload_preview) {
    ConsentDialogState st;
    st.payload_preview = std::move(payload_preview);
    TemplateBuilder tb;
    tb.Begin(I18n::Get(StringId::TelemetryConsentTitle), kConsentDlgW,
             kConsentDlgH, kTelemetryConsentItemCount);
    BuildTelemetryConsentTemplate(tb);
    const INT_PTR result = ::DialogBoxIndirectParamW(
        ::GetModuleHandleW(nullptr), tb.Get(), parent, TelemetryConsentDialogProc,
        reinterpret_cast<LPARAM>(&st));
    if (result < 0) {
        DIAG_F("UI/TelemetryConsent/001: DialogBoxIndirectParamW failed (gle=%lu)\n",
               ::GetLastError());
        return TelemetryConsentChoice::Declined;
    }
    const bool granted = (result == IDOK);
    DIAG_F("UI/TelemetryConsent/002: choice=%s\n", granted ? "granted" : "declined");
    return granted ? TelemetryConsentChoice::Granted
                   : TelemetryConsentChoice::Declined;
}

void ShowTelemetryPreviewDialog(HWND parent, const std::string& json) {
    PreviewDialogState st;
    st.json = json;
    TemplateBuilder tb;
    tb.Begin(I18n::Get(StringId::TelemetryPreviewTitle), 380, 248,
             kTelemetryPreviewItemCount);
    BuildTelemetryPreviewTemplate(tb);
    const INT_PTR result = ::DialogBoxIndirectParamW(
        ::GetModuleHandleW(nullptr), tb.Get(), parent, TelemetryPreviewDialogProc,
        reinterpret_cast<LPARAM>(&st));
    if (result < 0) {
        DIAG_F("UI/TelemetryConsent/003: preview DialogBoxIndirectParamW failed "
               "(gle=%lu)\n",
               ::GetLastError());
    }
}

// ---- headless test seams ---------------------------------------------------

HWND CreateTelemetryConsentDialogForTest(
    std::function<std::string()> payload_preview) {
    CloseTelemetryConsentDialogForTest();
    auto* st = new ConsentDialogState{};
    st->payload_preview = std::move(payload_preview);
    st->heap_owned = true;
    TemplateBuilder tb;
    tb.Begin(I18n::Get(StringId::TelemetryConsentTitle), kConsentDlgW,
             kConsentDlgH, kTelemetryConsentItemCount);
    BuildTelemetryConsentTemplate(tb);
    HWND dlg = ::CreateDialogIndirectParamW(
        ::GetModuleHandleW(nullptr), tb.Get(), /*parent=*/nullptr,
        TelemetryConsentDialogProc, reinterpret_cast<LPARAM>(st));
    if (dlg == nullptr) {
        delete st;
        return nullptr;
    }
    ::ShowWindow(dlg, SW_HIDE); // zero screen intrusion (test posture)
    return dlg;
}

void CloseTelemetryConsentDialogForTest() {
    if (g_live_consent_dlg != nullptr && ::IsWindow(g_live_consent_dlg)) {
        ::DestroyWindow(g_live_consent_dlg);
    }
    g_live_consent_dlg = nullptr;
}

bool ClickTelemetryConsentPreviewForTest(HWND dlg) {
    if (dlg == nullptr || !::IsWindow(dlg)) return false;
    HWND button = ::GetDlgItem(dlg, kIdTelemetryConsentPreview);
    if (button == nullptr) return false;
    ::SendMessageW(dlg, WM_COMMAND,
                   MAKEWPARAM(kIdTelemetryConsentPreview, BN_CLICKED),
                   reinterpret_cast<LPARAM>(button));
    return true;
}

std::wstring ReadTelemetryConsentJsonForTest(HWND dlg) {
    if (dlg == nullptr || !::IsWindow(dlg)) return std::wstring{};
    HWND edit = ::GetDlgItem(dlg, kIdTelemetryConsentJson);
    if (edit == nullptr) return std::wstring{};
    const int len = ::GetWindowTextLengthW(edit);
    if (len <= 0) return std::wstring{};
    std::wstring text(static_cast<std::size_t>(len) + 1, L'\0');
    const int got = ::GetWindowTextW(edit, text.data(), static_cast<int>(text.size()));
    if (got <= 0) return std::wstring{};
    text.resize(static_cast<std::size_t>(got));
    return text;
}

HWND CreateTelemetryPreviewDialogForTest(const std::string& json) {
    CloseTelemetryPreviewDialogForTest();
    auto* st = new PreviewDialogState{};
    st->json = json;
    st->heap_owned = true;
    TemplateBuilder tb;
    tb.Begin(I18n::Get(StringId::TelemetryPreviewTitle), 380, 248,
             kTelemetryPreviewItemCount);
    BuildTelemetryPreviewTemplate(tb);
    HWND dlg = ::CreateDialogIndirectParamW(
        ::GetModuleHandleW(nullptr), tb.Get(), /*parent=*/nullptr,
        TelemetryPreviewDialogProc, reinterpret_cast<LPARAM>(st));
    if (dlg == nullptr) {
        delete st;
        return nullptr;
    }
    ::ShowWindow(dlg, SW_HIDE);
    return dlg;
}

void CloseTelemetryPreviewDialogForTest() {
    if (g_live_preview_dlg != nullptr && ::IsWindow(g_live_preview_dlg)) {
        ::DestroyWindow(g_live_preview_dlg);
    }
    g_live_preview_dlg = nullptr;
}

} // namespace emebalachat
