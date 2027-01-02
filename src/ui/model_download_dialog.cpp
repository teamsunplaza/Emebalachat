#include "model_download_dialog.hpp"

#include "../i18n.hpp"
#include "../model_downloader.hpp"
#include "unicode_utils.hpp"  // 270102 E4-A: canonical Emebala_common header
#include "../update_checker.hpp"
#include "dwrite_helpers.hpp" // IsPointInRect not needed; included for house parity
#include "dialog_chrome_kit.hpp" // 261227 4C: shared control chrome and smooth progress
#include "dpi.hpp"               // 261227 4C: multi-monitor origin clamp
#include "openai_settings_window.hpp" // TemplateBuilder (proven DLGTEMPLATE contract)
#include "theme.hpp"                  // 261128_0001 (remaining-dialog chrome): active theme tokens
#include "window_chrome.hpp"          // 261128_0001: shared fail-soft dark dialog chrome

#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <exception> // 270101 W1R-F-18: std::exception in the worker-spawn catch arm
#include <filesystem>
#include <string>
#include <thread>

#include <commctrl.h>

#pragma comment(lib, "comctl32.lib")

namespace emebalachat {

namespace {

constexpr UINT kMdMsgProgress = WM_APP + 0x20; // wParam = percent, lParam = received bytes
constexpr UINT kMdMsgDone = WM_APP + 0x21;     // wParam = FetchOutcome
constexpr UINT kMdMsgPhase = WM_APP + 0x22;    // wParam = StringId (phase label)
// 261227 FR-W4-2 (RW4-1 F-02): the 220 ms check draw-on is delivered by this
// dialog timer's WM_TIMER, the one path a NULL-timer-proc SetTimer produces.
constexpr UINT_PTR kMdCompletionTimer = 0x4D44; // 261227 4C

constexpr WORD IDC_MD_BODY = 1501;
constexpr WORD IDC_MD_PRIVACY = 1502;
constexpr WORD IDC_MD_PROGRESS = 1503;
constexpr WORD IDC_MD_STATUS = 1504;
constexpr WORD IDC_MD_DOWNLOAD = 1505;
constexpr WORD IDC_MD_LATER = 1506;
constexpr WORD IDC_MD_RETRY = 1507;
constexpr WORD IDC_MD_CLOSE = 1508;
constexpr WORD IDC_MD_MODEL = 1509; // 261227 4C: structured-card identity row

// 261227 4C: disjoint card slots. The 7-item template is unchanged; model and
// progress controls are created at runtime after MapDialogRect.
constexpr RECT kMdCardRectDlu = {7, 7, 233, 79};
constexpr RECT kMdModelRectDlu = {13, 9, 227, 16};
constexpr RECT kMdBodyRectDlu = {13, 18, 227, 38};
constexpr RECT kMdProgressRectDlu = {13, 39, 227, 47};
constexpr RECT kMdStatusRectDlu = {13, 49, 227, 59};
constexpr RECT kMdPrivacyRectDlu = {13, 61, 227, 76};

enum class MdPhase {
    Consent,
    Progress,
    // V10F/BUG-10 (Option B): the transfer is unwinding. Every action is
    // disabled and the body reads CancellingProgress until kMdMsgDone lands;
    // only then does the dialog close (the caller's join is a no-op by then).
    Cancelling,
    Result
};

struct MdDialogState {
    std::atomic<bool> cancel{false};
    std::thread worker;
    bool worker_running = false;
    MdPhase phase = MdPhase::Consent;
    modeldownloader::FetchOutcome outcome = modeldownloader::FetchOutcome::Failed;
    bool hash_failed = false; // drives the red inline state
    bool verifying = false; // 261227 4C: indeterminate verify pulse
    bool completing = false; // 261227 4C: emerald check draw-on active
    bool complete = false; // 261227 4C: final check remains visible
    ULONGLONG completion_started = 0; // 261227 4C
    ULONGLONG last_progress_tick = 0; // 261227 4C
    double speed_mb_s = 0.0; // 261227 4C: 1.5 s EMA
    struct Sample {
        ULONGLONG tick = 0;
        std::uint64_t bytes = 0;
    };
    std::deque<Sample> telemetry; // 261227 4C: rolling 1.5 s window
};

// 261227 P1-15: the secondary slot ([Later] during Consent/Result failure)
// doubles as the visible [Cancel] action during Progress. Reusing the existing
// IDC_MD_LATER id keeps the 7-item template and the single MdRequestCancel
// route (Esc / [X] / Later / Cancel all take it) untouched.
void MdApplyLaterLabel(HWND dlg, MdPhase phase) {
    ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_LATER),
                     I18n::Get(phase == MdPhase::Progress ? StringId::UpdateDlCancel
                                                          : StringId::UpdateDlgLater)
                         .c_str());
}

void MdApplyVisibility(HWND dlg, MdPhase phase, bool no_space, bool success) {
    const int SW = SW_SHOW;
    const int HD = SW_HIDE;
    MdApplyLaterLabel(dlg, phase);
    // 261227 4C: body/model are always visible; status appears during transfer
    // and remains as the ready pill after success.
    ::ShowWindow(::GetDlgItem(dlg, IDC_MD_BODY), SW);
    ::ShowWindow(::GetDlgItem(dlg, IDC_MD_MODEL), SW); // 261227 4C
    ::ShowWindow(::GetDlgItem(dlg, IDC_MD_STATUS), phase == MdPhase::Progress || success ? SW : HD);
    ::ShowWindow(::GetDlgItem(dlg, IDC_MD_PRIVACY),
                 phase == MdPhase::Consent && !no_space ? SW : HD);
    // V10F/BUG-10: the cancelling state keeps the bar frozen in place (no
    // further PBM_SETPOS writes) and drops every button, so the dialog has no
    // remaining action while the worker unwinds.
    ::ShowWindow(::GetDlgItem(dlg, IDC_MD_PROGRESS),
                 phase == MdPhase::Progress || phase == MdPhase::Cancelling ? SW : HD);
    ::ShowWindow(::GetDlgItem(dlg, IDC_MD_DOWNLOAD),
                 phase == MdPhase::Consent && !no_space ? SW : HD);
    // 261227 P1-15: Progress keeps the [Cancel] slot visible so a 1.9 GB
    // transfer can be stopped without knowing Esc / [X].
    ::ShowWindow(::GetDlgItem(dlg, IDC_MD_LATER),
                 phase == MdPhase::Consent || phase == MdPhase::Progress ||
                         (phase == MdPhase::Result && !success) ? SW : HD);
    ::ShowWindow(::GetDlgItem(dlg, IDC_MD_RETRY),
                 phase == MdPhase::Result && !success ? SW : HD);
    ::ShowWindow(::GetDlgItem(dlg, IDC_MD_CLOSE),
                 phase == MdPhase::Result && success ? SW : HD);
}

void MdSetBody(HWND dlg, const std::wstring& text) {
    ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_BODY), text.c_str());
}

std::wstring MdReplace(std::wstring text, std::wstring_view token, std::wstring_view value) {
    size_t pos = 0;
    while ((pos = text.find(token, pos)) != std::wstring::npos) {
        text.replace(pos, token.size(), value);
        pos += value.size();
    }
    return text;
}

// 261227 4C: runtime layout uses the same DLU contract as the template, so the
// card stays disjoint and usable after a monitor-DPI change.
void MdPlaceControl(HWND dlg, HWND control, const RECT& dlu) {
    if (control == nullptr) return;
    RECT rc = dlu;
    ::MapDialogRect(dlg, &rc);
    ::SetWindowPos(control, nullptr, rc.left, rc.top, rc.right - rc.left,
                   rc.bottom - rc.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

void MdRelayout(HWND dlg, int /*cx*/, int /*cy*/, UINT /*dpi*/) {
    MdPlaceControl(dlg, ::GetDlgItem(dlg, IDC_MD_MODEL), kMdModelRectDlu);
    MdPlaceControl(dlg, ::GetDlgItem(dlg, IDC_MD_BODY), kMdBodyRectDlu);
    MdPlaceControl(dlg, ::GetDlgItem(dlg, IDC_MD_PROGRESS), kMdProgressRectDlu);
    MdPlaceControl(dlg, ::GetDlgItem(dlg, IDC_MD_STATUS), kMdStatusRectDlu);
    MdPlaceControl(dlg, ::GetDlgItem(dlg, IDC_MD_PRIVACY), kMdPrivacyRectDlu);
    MdPlaceControl(dlg, ::GetDlgItem(dlg, IDC_MD_DOWNLOAD), {178, 83, 233, 97});
    MdPlaceControl(dlg, ::GetDlgItem(dlg, IDC_MD_LATER), {7, 83, 62, 97});
    MdPlaceControl(dlg, ::GetDlgItem(dlg, IDC_MD_RETRY), {178, 83, 233, 97});
    MdPlaceControl(dlg, ::GetDlgItem(dlg, IDC_MD_CLOSE), {178, 83, 233, 97});
}

void MdPaintModelCard(HWND dlg, HDC dc) {
    if (ui::chrome::ShouldUseSystemHighContrastColors()) return;
    ui::dialogchrome::ControlPaintScope scope(dc);
    if (!scope.Begin(dlg)) return;
    ui::dialogchrome::ChromePaint& p = scope.paint;
    const ui::ThemeTokens& t = *p.t;
    RECT card = kMdCardRectDlu;
    ::MapDialogRect(dlg, &card);
    p.FillRectRgb(p.client, t.surface_canvas);
    const int radius = ui::dialogchrome::ScaleDip(
        static_cast<int>(t.chrome.hub_card_radius + 0.5f), p.dpi);
    p.BeginDraw();
    p.FillRound(card, radius, t.surface_card);
    p.StrokeRound(card, radius, t.border_subtle, 1);
    p.EndDraw();
}

LRESULT CALLBACK MdStatusPillProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                  UINT_PTR sub, DWORD_PTR ref) {
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, MdStatusPillProc, sub);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    auto* st = reinterpret_cast<MdDialogState*>(ref);
    if (msg == WM_ERASEBKGND) {
        auto& state = ui::dialogchrome::EnsureState(hwnd);
        if (state.resources.Acquire(state.tokens, state.dpi)) {
            RECT rc{};
            ::GetClientRect(hwnd, &rc);
            if (HBRUSH brush = state.resources.Brush(state.tokens.surface_card)) {
                ::FillRect(reinterpret_cast<HDC>(wp), &rc, brush);
                return 1;
            }
        }
    } else if (msg == WM_PAINT) {
        const LRESULT native = ::DefSubclassProc(hwnd, msg, wp, lp);
        HDC dc = ::GetDC(hwnd);
        if (dc != nullptr) {
            RECT rc{};
            ::GetClientRect(hwnd, &rc);
            wchar_t text[256] = {};
            ::GetWindowTextW(hwnd, text, 255);
            using ui::dialogchrome::StatusPillKind;
            const StatusPillKind kind = st != nullptr && st->verifying
                                            ? StatusPillKind::Warning
                                            : (st != nullptr && st->complete
                                                   ? StatusPillKind::Ready
                                                   : StatusPillKind::Neutral);
            ui::dialogchrome::DrawStatusPill(dc, rc, kind, text,
                                             ui::GetActiveTheme(),
                                             ui::dialogchrome::DpiOfWindow(hwnd));
            ::ReleaseDC(hwnd, dc);
        }
        return native;
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

LRESULT CALLBACK MdProgressOverlayProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                       UINT_PTR sub, DWORD_PTR ref) {
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, MdProgressOverlayProc, sub);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_PAINT) {
        const LRESULT native = ::DefSubclassProc(hwnd, msg, wp, lp);
        auto* st = reinterpret_cast<MdDialogState*>(ref);
        if (st != nullptr && (st->completing || st->complete)) {
            HDC dc = ::GetDC(hwnd);
            if (dc != nullptr) {
                ui::dialogchrome::ControlPaintScope scope(dc);
                if (scope.Begin(hwnd)) {
                    auto& p = scope.paint;
                    ::BitBlt(p.dc, 0, 0, p.Width(), p.Height(), dc, 0, 0, SRCCOPY);
                    float phase = 1.0f;
                    if (st->completing) {
                        const ULONGLONG elapsed = ::GetTickCount64() - st->completion_started;
                        phase = static_cast<float>((std::min)(elapsed, 220ull)) / 220.0f;
                        if (!ui::dialogchrome::ClientAreaAnimationEnabled()) phase = 1.0f;
                    }
                    const float eased = 1.0f - (1.0f - phase) * (1.0f - phase) * (1.0f - phase);
                    const int unit = ui::dialogchrome::ScaleDip(1, p.dpi);
                    const int x = p.Width() - ui::dialogchrome::ScaleDip(27, p.dpi);
                    const int cy = p.Height() / 2;
                    const int mid_x = x + ui::dialogchrome::ScaleDip(4, p.dpi);
                    const int mid_y = cy + ui::dialogchrome::ScaleDip(5, p.dpi);
                    const int end_x = x + ui::dialogchrome::ScaleDip(12, p.dpi);
                    const int end_y = cy - ui::dialogchrome::ScaleDip(4, p.dpi);
                    p.BeginDraw();
                    if (eased <= 0.5f) {
                        const float part = eased * 2.0f;
                        p.Line(x, cy - unit, x + static_cast<int>((mid_x - x) * part),
                               cy - unit + static_cast<int>((mid_y - cy + unit) * part),
                               p.t->state_ready, ui::dialogchrome::ScaleDip(2, p.dpi));
                    } else {
                        p.Line(x, cy - unit, mid_x, mid_y, p.t->state_ready,
                               ui::dialogchrome::ScaleDip(2, p.dpi));
                        const float part = (eased - 0.5f) * 2.0f;
                        p.Line(mid_x, mid_y,
                               mid_x + static_cast<int>((end_x - mid_x) * part),
                               mid_y + static_cast<int>((end_y - mid_y) * part),
                               p.t->state_ready, ui::dialogchrome::ScaleDip(2, p.dpi));
                    }
                    p.EndDraw();
                }
                ::ReleaseDC(hwnd, dc);
            }
        }
        return native;
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

void MdInstallSharedChrome(HWND dlg) {
    if (ui::chrome::ShouldUseSystemHighContrastColors()) return;
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    ui::dialogchrome::ApplyDialogChrome(dlg, t, t.chrome.dwm_corner_preference);
    ui::dialogchrome::SetDialogRelayoutHook(dlg, MdRelayout);
    ui::dialogchrome::SubclassPushButton(::GetDlgItem(dlg, IDC_MD_DOWNLOAD),
                                         ui::dialogchrome::PushKind::Primary);
    ui::dialogchrome::SubclassPushButton(::GetDlgItem(dlg, IDC_MD_RETRY),
                                         ui::dialogchrome::PushKind::Primary);
    ui::dialogchrome::SubclassPushButton(::GetDlgItem(dlg, IDC_MD_CLOSE),
                                         ui::dialogchrome::PushKind::Primary);
    ui::dialogchrome::SubclassPushButton(::GetDlgItem(dlg, IDC_MD_LATER),
                                         ui::dialogchrome::PushKind::Normal);
    ::SetWindowSubclass(::GetDlgItem(dlg, IDC_MD_STATUS), MdStatusPillProc, 0x4D45,
                        static_cast<DWORD_PTR>(
                            ::GetWindowLongPtrW(dlg, GWLP_USERDATA)));
}

std::wstring MdFormatEta(double seconds) {
    if (seconds < 0.0 || !std::isfinite(seconds)) return L"--:--";
    const long long total = static_cast<long long>(seconds + 0.5);
    wchar_t buf[64] = {};
    if (total >= 3600) {
        std::swprintf(buf, 64, L"%02lld:%02lld:%02lld", total / 3600,
                      (total / 60) % 60, total % 60);
    } else {
        std::swprintf(buf, 64, L"%02lld:%02lld", total / 60, total % 60);
    }
    return buf;
}

void MdResetTelemetry(MdDialogState& st) {
    st.telemetry.clear();
    st.speed_mb_s = 0.0;
    st.last_progress_tick = 0;
}

void MdUpdateTelemetry(HWND dlg, MdDialogState& st, int percent,
                       std::uint64_t received) {
    const ULONGLONG now = ::GetTickCount64();
    st.telemetry.push_back({now, received});
    const ULONGLONG cutoff = now > 1500ull ? now - 1500ull : 0ull;
    while (st.telemetry.size() > 1 && st.telemetry.front().tick < cutoff) {
        st.telemetry.pop_front();
    }
    if (st.telemetry.size() >= 2) {
        const auto& first = st.telemetry.front();
        const auto& last = st.telemetry.back();
        const double elapsed = static_cast<double>(last.tick - first.tick) / 1000.0;
        if (elapsed > 0.001 && last.bytes >= first.bytes) {
            const double window_speed =
                (static_cast<double>(last.bytes - first.bytes) / elapsed) / (1024.0 * 1024.0);
            if (st.last_progress_tick == 0) {
                st.speed_mb_s = window_speed;
            } else {
                const double sample_dt =
                    static_cast<double>(now - st.last_progress_tick) / 1000.0;
                const double alpha = 1.0 - std::exp(-(std::max)(0.001, sample_dt) / 1.5);
                st.speed_mb_s += (window_speed - st.speed_mb_s) * alpha;
            }
        } else if (st.last_progress_tick != 0) {
            const double sample_dt =
                static_cast<double>(now - st.last_progress_tick) / 1000.0;
            st.speed_mb_s *= std::exp(-(std::max)(0.001, sample_dt) / 1.5);
        }
    }
    st.last_progress_tick = now;
    const std::wstring meta = updatelogic::FormatProgressMb(
        received, modeldownloader::kModelExpectedBytes);
    const double remaining = static_cast<double>(
        received < modeldownloader::kModelExpectedBytes
            ? modeldownloader::kModelExpectedBytes - received
            : 0);
    const std::wstring eta = st.speed_mb_s > 0.01 ? MdFormatEta(remaining / (st.speed_mb_s * 1048576.0))
                                                 : L"--:--";
    wchar_t buf[192] = {};
    std::swprintf(buf, 192, L"%d%%   %ls   %.1f MB/s   ETA %ls", percent,
                  meta.c_str(), st.speed_mb_s, eta.c_str());
    ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_STATUS), buf);
}

bool MdIsSmoothProgress(HWND progress) {
    wchar_t cls[64] = {};
    ::GetClassNameW(progress, cls, 63);
    return ::lstrcmpiW(cls, ui::dialogchrome::SmoothProgressClassName()) == 0;
}

void MdSetProgressPercent(HWND progress, int percent) {
    if (MdIsSmoothProgress(progress)) {
        ui::dialogchrome::SetSmoothProgressFraction(progress,
                                                    static_cast<float>(percent) / 100.0f);
    } else {
        ::SendMessageW(progress, PBM_SETPOS, percent, 0);
    }
}

void MdResetProgress(HWND progress) {
    ::SendMessageW(progress, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
    if (MdIsSmoothProgress(progress)) {
        ui::dialogchrome::SetSmoothProgressIndeterminate(progress, false);
        ui::dialogchrome::SetSmoothProgressFraction(progress, 0.0f);
    }
}

void MdSetVerifying(HWND dlg, bool verifying) {
    HWND progress = ::GetDlgItem(dlg, IDC_MD_PROGRESS);
    if (MdIsSmoothProgress(progress)) {
        ui::dialogchrome::SetSmoothProgressIndeterminate(progress, verifying);
    } else if (verifying) {
        ::SendMessageW(progress, PBM_SETMARQUEE, TRUE, 50);
    } else {
        ::SendMessageW(progress, PBM_SETMARQUEE, FALSE, 0);
    }
}

// 261203_0001 MT3 phase 5b (U5b-i18n): the legacy-upgrade consent branch's
// state probe and display names. When the shared store still holds the legacy
// Hy-MT2 bundled file and the canonical MT3 file is absent, the EXISTING offer
// dialog asks the replacement question (DoD 2) instead of the "not installed"
// consent. Decline closes without touching either file; a valid MT3 (or a
// true no-model store) keeps the historical wording. The two model stems are
// derived from modeldownloader's pinned filenames, never a second literal.
bool MdLegacyModelFilePresent() {
    const auto dir = engine_host_registry::DefaultModelsDir();
    if (dir.empty()) return false;
    std::error_code ec;
    return std::filesystem::is_regular_file(
               dir / ToUtf16(std::string(modeldownloader::kLegacyModelFilename)), ec) &&
           !ec;
}

std::wstring MdModelStem(std::string_view filename) {
    std::string name(filename);
    constexpr std::string_view kExt = ".gguf";
    if (name.size() > kExt.size() &&
        name.compare(name.size() - kExt.size(), kExt.size(), kExt) == 0) {
        name.resize(name.size() - kExt.size());
    }
    return ToUtf16(name);
}

// ---- 261128_0001 (remaining-dialog chrome): shared fail-soft dark dialog
// chrome (window_chrome.hpp). The download modal owns ONE brush holder
// released on WM_DESTROY. ThemeTokens carry 0xRRGGBB; GDI wants 0xBBGGRR.
COLORREF MdGdiColor(UINT32 rgb) {
    return static_cast<COLORREF>(((rgb & 0xFF0000) >> 16) |
                                 (rgb & 0x00FF00) |
                                 ((rgb & 0x0000FF) << 16));
}

ui::chrome::DarkDialogBrushes& MdDarkBrushes() {
    static ui::chrome::DarkDialogBrushes brushes;
    return brushes;
}

void ApplyMdChrome(HWND dlg) {
    // 261228 P1-12: system High Contrast owns the palette and native painting;
    // skip the dark brush set, DWM caption and explorer tree walk entirely.
    if (ui::chrome::ShouldUseSystemHighContrastColors()) return;
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    MdDarkBrushes().SetColors(MdGdiColor(t.surface_card),
                              MdGdiColor(t.surface_elevated),
                              MdGdiColor(t.text_primary),
                              MdGdiColor(t.text_secondary));
    ui::chrome::ApplyDialogDarkChrome(dlg, MdGdiColor(t.surface_canvas),
                                      MdGdiColor(t.border_outer));
    ui::chrome::ApplyDarkExplorerThemeTree(dlg);
}

// V10F/BUG-10 (Option A+B): the ONE cancel route for Esc (IDCANCEL), the
// title-bar [X] (WM_CLOSE) and [Later]. During the transfer the dialog must
// NOT close here: FetchAndInstallModel's worker can sit inside a WinHTTP read
// for the whole 30 s receive timeout, and OfferModelDownload's join after
// DialogBoxIndirectParamW runs on the GUI thread — closing first would freeze
// the app for that window. Instead the dialog drops every action, closes the
// live socket through the transport seam, and shows CancellingProgress (an
// existing StringId) until kMdMsgDone lands; only then does EndDialog run, at
// which point the worker is provably finished and the exit join is a no-op.
//
// Order is the fix: the cancel flag covers the between-request window
// (DownloadUpdate polls it before every 256 KiB read), and
// AbortActiveModelDownload closes the handle the worker is actually blocked
// on — both BEFORE the kMdMsgDone wait, so the wait is bounded by the worker's
// unwind, not by the receive timeout.
void MdRequestCancel(HWND dlg, MdDialogState* st) {
    if (st && st->phase == MdPhase::Cancelling) {
        return; // already unwinding: swallow repeated Esc / [X] / Later
    }
    // 261227 FR-W4-2 (RW4-1 F-02): no cancel exit may leave the completion
    // draw-on timer armed (it is only set on the success surface).
    ::KillTimer(dlg, kMdCompletionTimer);
    if (!st || st->phase != MdPhase::Progress) {
        // Consent (no worker yet) or Result (the worker already posted done):
        // the historical quiet close cannot block on the join.
        ::EndDialog(dlg, IDCANCEL);
        return;
    }
    st->cancel.store(true, std::memory_order_relaxed);
    modeldownloader::AbortActiveModelDownload(); // V10F: close the stalled socket now
    st->phase = MdPhase::Cancelling;
    st->verifying = false;
    MdSetVerifying(dlg, false);
    ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_STATUS), L"");
    MdSetBody(dlg, I18n::Get(StringId::CancellingProgress));
    MdApplyVisibility(dlg, MdPhase::Cancelling, false, false);
    ::InvalidateRect(dlg, nullptr, TRUE);
}

INT_PTR CALLBACK ModelDownloadProc(HWND dlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<MdDialogState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    switch (msg) {
        case WM_INITDIALOG: {
            st = reinterpret_cast<MdDialogState*>(lParam);
            ::SetWindowLongPtrW(dlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            // 261227 4C: create the shared smooth control first, retaining the
            // native progress class as a fail-soft fallback. IDC_MD_PROGRESS is
            // applied to either control so every sender keeps one target.
            static bool s_md_comctl_initialized = false;
            if (!s_md_comctl_initialized) {
                INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_PROGRESS_CLASS};
                ::InitCommonControlsEx(&icc);
                s_md_comctl_initialized = true;
            }
            RECT progress_rc = kMdProgressRectDlu;
            ::MapDialogRect(dlg, &progress_rc);
            HWND progress = ui::dialogchrome::SmoothProgressControl(
                dlg, progress_rc, ui::GetActiveTheme());
            if (progress != nullptr) {
                ::SetWindowLongPtrW(progress, GWLP_ID, IDC_MD_PROGRESS);
            } else {
                progress = ::CreateWindowExW(
                    0, PROGRESS_CLASSW, nullptr,
                    WS_CHILD | WS_VISIBLE | PBS_SMOOTH | PBS_MARQUEE,
                    progress_rc.left, progress_rc.top,
                    progress_rc.right - progress_rc.left,
                    progress_rc.bottom - progress_rc.top, dlg,
                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MD_PROGRESS)),
                    ::GetModuleHandleW(nullptr), nullptr);
            }
            if (progress != nullptr) {
                ::SetWindowSubclass(progress, MdProgressOverlayProc, 0x4D46,
                                    reinterpret_cast<DWORD_PTR>(st));
                if (HFONT font = reinterpret_cast<HFONT>(
                        ::SendMessageW(dlg, WM_GETFONT, 0, 0))) {
                    ::SendMessageW(progress, WM_SETFONT,
                                   reinterpret_cast<WPARAM>(font), TRUE);
                }
            }
            RECT model_rc = kMdModelRectDlu;
            ::MapDialogRect(dlg, &model_rc);
            HWND model = ::CreateWindowExW(
                0, L"Static", L"", WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                model_rc.left, model_rc.top, model_rc.right - model_rc.left,
                model_rc.bottom - model_rc.top, dlg,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MD_MODEL)),
                ::GetModuleHandleW(nullptr), nullptr);
            if (model != nullptr) {
                if (HFONT font = reinterpret_cast<HFONT>(
                        ::SendMessageW(dlg, WM_GETFONT, 0, 0))) {
                    ::SendMessageW(model, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
                }
            }
            const std::wstring size_text =
                updatelogic::FormatSizeMb(modeldownloader::kModelExpectedBytes);
            ::SetWindowTextW(model, (MdModelStem(modeldownloader::kModelFilename) +
                                     L"  ·  " + size_text).c_str());
            // 261203_0001 MT3 phase 5b (U5b-i18n): legacy MT2 present and
            // canonical MT3 absent -> the replacement consent (old/new stems,
            // ~1.91 GB / {s} network download, Apache-2.0 note). Every other
            // state (no model at all, valid MT3 already in the store) keeps
            // the historical "not installed" wording verbatim - DoD 2. Decline
            // ([Later]/Esc/[X]) closes here and never touches either file.
            const bool upgrade_offer =
                MdLegacyModelFilePresent() && !modeldownloader::ModelFilePresent();
            if (upgrade_offer) {
                std::wstring body = I18n::Get(StringId::ModelDlUpgradeBody);
                body = MdReplace(body, L"{o}",
                                 MdModelStem(modeldownloader::kLegacyModelFilename));
                body = MdReplace(body, L"{n}",
                                 MdModelStem(modeldownloader::kModelFilename));
                body = MdReplace(body, L"{s}", size_text);
                MdSetBody(dlg, body);
                ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_PRIVACY),
                                 I18n::Get(StringId::ModelDlUpgradeNote).c_str());
            } else {
                MdSetBody(dlg, MdReplace(I18n::Get(StringId::ModelDlConsentBody),
                                         L"{s}", size_text));
                ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_PRIVACY),
                                 I18n::Get(StringId::ModelDlPrivacy).c_str());
            }
            ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_DOWNLOAD),
                             I18n::Get(StringId::ModelDlDownload).c_str());
            // IDC_MD_LATER's label is phase-dependent and set by
            // MdApplyVisibility (261227 P1-15: [Later] / [Cancel]).
            ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_RETRY),
                             I18n::Get(StringId::UpdateErrRetry).c_str());
            ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_CLOSE),
                             I18n::Get(StringId::GgufManagerClose).c_str());
            ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_STATUS), L"");
            // Disk pre-flight at open: no space -> the consent shows the
            // disk line with only [Later].
            const auto dir = engine_host_registry::DefaultModelsDir();
            bool no_space = false;
            if (!dir.empty()) {
                no_space = modeldownloader::FreeBytesOnVolume(dir) <
                           modeldownloader::kModelExpectedBytes + modeldownloader::kDiskReserveBytes;
            }
            if (no_space) {
                MdSetBody(dlg, MdReplace(I18n::Get(StringId::ModelDlDiskSpace),
                                         L"{s}",
                                         updatelogic::FormatSizeMb(
                                             modeldownloader::kModelExpectedBytes +
                                             modeldownloader::kDiskReserveBytes)));
            }
            MdApplyVisibility(dlg, MdPhase::Consent, no_space, false);
            ::SetFocus(::GetDlgItem(dlg, no_space ? IDC_MD_LATER : IDC_MD_DOWNLOAD));
            // 261227 4C: legacy brush setup remains the fail-soft base; the
            // shared kit then owns button/control painting, DWM corners and DPI.
            ApplyMdChrome(dlg);
            MdInstallSharedChrome(dlg);
            return FALSE;
        }

        case kMdMsgProgress: {
            // V10F/BUG-10: while the transfer unwinds the bar stays frozen at
            // its last position; the in-flight chunk is discarded anyway.
            if (st && st->phase == MdPhase::Cancelling) return TRUE;
            const int percent = static_cast<int>(wParam);
            const std::uint64_t received = static_cast<std::uint64_t>(lParam);
            MdSetProgressPercent(::GetDlgItem(dlg, IDC_MD_PROGRESS), percent);
            MdUpdateTelemetry(dlg, *st, percent, received);
            return TRUE;
        }

        case kMdMsgPhase: {
            // V10F/BUG-10: a phase label (Verifying/Placing) must not paint
            // over the CancellingProgress body while the dialog unwinds. The
            // fetch still finishes the install by design; only the label is
            // held back.
            if (st && st->phase == MdPhase::Cancelling) return TRUE;
            // Hash/move phase label (percent frozen at 100 during the hash).
            const StringId phase_id = static_cast<StringId>(wParam);
            st->verifying = phase_id == StringId::ModelDlVerifying;
            MdSetVerifying(dlg, st->verifying);
            MdSetBody(dlg, I18n::Get(phase_id).c_str());
            ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_STATUS),
                             I18n::Get(phase_id).c_str());
            ::InvalidateRect(::GetDlgItem(dlg, IDC_MD_STATUS), nullptr, TRUE);
            return TRUE;
        }

        case kMdMsgDone: {
            st->outcome = static_cast<modeldownloader::FetchOutcome>(wParam);
            // V10F/BUG-10: the cancel path already told the user it is
            // unwinding; the worker is finished now (this post IS its last
            // act), so the caller's join cannot block. Quiet close, exactly
            // like [Later].
            if (st->phase == MdPhase::Cancelling) {
                ::EndDialog(dlg, IDCANCEL);
                return TRUE;
            }
            const bool success = st->outcome == modeldownloader::FetchOutcome::Ok;
            st->hash_failed = st->outcome == modeldownloader::FetchOutcome::HashMismatch;
            st->phase = MdPhase::Result;
            if (success) {
                st->verifying = false;
                MdSetVerifying(dlg, false);
                st->completing = true;
                st->completion_started = ::GetTickCount64();
                ::SetTimer(dlg, kMdCompletionTimer, 16, nullptr);
                MdSetBody(dlg, I18n::Get(StringId::ModelDlDone));
                ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_STATUS),
                                 (L"100%   " + updatelogic::FormatProgressMb(
                                      modeldownloader::kModelExpectedBytes,
                                      modeldownloader::kModelExpectedBytes)).c_str());
            } else if (st->hash_failed) {
                MdSetBody(dlg, I18n::Get(StringId::UpdateErrHash)); // the only red state
                ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_STATUS), L"");
            } else if (st->outcome == modeldownloader::FetchOutcome::NoDiskSpace) {
                MdSetBody(dlg, MdReplace(I18n::Get(StringId::ModelDlDiskSpace), L"{s}",
                                         updatelogic::FormatSizeMb(
                                             modeldownloader::kModelExpectedBytes +
                                             modeldownloader::kDiskReserveBytes)));
            } else if (st->outcome == modeldownloader::FetchOutcome::Cancelled) {
                ::EndDialog(dlg, IDCANCEL); // Later-equivalent: quiet close
                return TRUE;
            } else {
                MdSetBody(dlg, I18n::Get(StringId::ModelDlFailed));
                ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_STATUS), L"");
            }
            MdApplyVisibility(dlg, MdPhase::Result, false, success);
            if (success) {
                ::ShowWindow(::GetDlgItem(dlg, IDC_MD_PROGRESS), SW_SHOW);
                ::InvalidateRect(::GetDlgItem(dlg, IDC_MD_PROGRESS), nullptr, TRUE);
            }
            ::InvalidateRect(dlg, nullptr, TRUE);
            return TRUE;
        }

        case WM_TIMER: {
            // 261227 FR-W4-2 (RW4-1 F-02): a NULL-timer-proc SetTimer delivers
            // WM_TIMER with wParam = the id, so this is the ONE delivery path
            // for the emerald draw-on (the pre-fix WM_APP id was never posted
            // and the check froze at phase 0 while the timer ran to WM_DESTROY).
            if (wParam != kMdCompletionTimer) return FALSE;
            if (st == nullptr || !st->completing) {
                ::KillTimer(dlg, kMdCompletionTimer);
                return TRUE;
            }
            const ULONGLONG elapsed = ::GetTickCount64() - st->completion_started;
            if (elapsed >= 220ull || !ui::dialogchrome::ClientAreaAnimationEnabled()) {
                st->completing = false;
                st->complete = true;
                ::KillTimer(dlg, kMdCompletionTimer);
                // The status pill reads `complete` at paint time, so the Ready
                // kind lands with the settled check, not on an incidental repaint.
                ::InvalidateRect(::GetDlgItem(dlg, IDC_MD_STATUS), nullptr, FALSE);
            }
            ::InvalidateRect(::GetDlgItem(dlg, IDC_MD_PROGRESS), nullptr, FALSE);
            return TRUE;
        }

        case WM_COMMAND: {
            const WORD id = LOWORD(wParam);
            // V10F/BUG-10: Esc arrives as WM_COMMAND(IDCANCEL) — the pre-fix
            // proc fell through to `return FALSE;` so Esc did nothing at all.
            // Esc now takes the same route as [Later] and the title-bar [X].
            if (id == IDCANCEL) {
                MdRequestCancel(dlg, st);
                return TRUE;
            }
            if (id == IDC_MD_LATER) {
                MdRequestCancel(dlg, st);
                return TRUE;
            }
            if (id == IDC_MD_CLOSE) {
                ::EndDialog(dlg, IDOK);
                return TRUE;
            }
            if (id == IDC_MD_RETRY) {
                // Re-run the flow: back to progress with the same worker shape.
                ::PostMessageW(dlg, WM_COMMAND,
                               MAKEWPARAM(IDC_MD_DOWNLOAD, BN_CLICKED), 0);
                return TRUE;
            }
            if (id == IDC_MD_DOWNLOAD) {
                if (st->phase == MdPhase::Cancelling) {
                    return TRUE; // no restart while the old worker unwinds
                }
                // 261227 P1-15: refuse re-entry while a transfer is live. The
                // [Download] button is hidden in Progress, but a queued or
                // synthetic BN_CLICKED must never reach the join below:
                // worker.join() on a running transfer blocks the GUI thread for
                // the entire fetch. Only Consent (first start) and Result
                // (Retry re-posts this same command) may spawn a worker.
                if (st->phase == MdPhase::Progress) {
                    return TRUE;
                }
                // D-01/N1 (delta re-review): the prior fetch has already
                // exited (its kMdMsgDone posted — that is what put us in the
                // Result phase), so its thread object is joinable. Assigning
                // a new std::thread over it would call std::terminate. Join
                // BEFORE re-create — the one owner discipline for this
                // dialog (spawn here, join here on Retry and in
                // OfferModelDownload on every exit path; never detach).
                if (st->worker.joinable()) {
                    st->worker.join();
                }
                st->phase = MdPhase::Progress;
                st->hash_failed = false;
                st->verifying = false;
                st->completing = false;
                st->complete = false;
                ::KillTimer(dlg, kMdCompletionTimer);
                MdResetTelemetry(*st);
                MdResetProgress(::GetDlgItem(dlg, IDC_MD_PROGRESS));
                MdSetBody(dlg, I18n::Get(StringId::UpdateDlProgress));
                MdApplyVisibility(dlg, MdPhase::Progress, false, false);
                ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_STATUS),
                                 (L"0%   " + updatelogic::FormatProgressMb(
                                      0, modeldownloader::kModelExpectedBytes) +
                                  L"   -- MB/s   ETA --:--").c_str());
                st->cancel.store(false);
                HWND dlg_copy = dlg;
                try {
                    st->worker = std::thread([st, dlg_copy]() {
                        // 270101 W1R-F04: coalesce progress wake-ups to at most one
                        // post per kProgressPostMinIntervalMs. The fetch callback
                        // fires once per chunk; an unthrottled post flood fills the
                        // GUI thread's posted-message queue and can drop the
                        // terminal kMdMsgDone post (ERROR_NOT_ENOUGH_QUOTA).
                        ULONGLONG last_progress_post_tick = 0;
                        bool have_progress_post = false;
                        bool saw_progress = false;
                        int last_percent = 0;
                        std::uint64_t last_received = 0;
                        const modeldownloader::FetchOutcome out =
                            modeldownloader::FetchAndInstallModel(
                                [dlg_copy, &last_progress_post_tick, &have_progress_post,
                                 &saw_progress, &last_percent, &last_received](
                                    std::uint64_t received, std::uint64_t total) {
                                    const int percent = total > 0
                                        ? static_cast<int>(received * 100 / total)
                                        : 0;
                                    saw_progress = true;
                                    last_percent = percent;
                                    last_received = received;
                                    const ULONGLONG now = ::GetTickCount64();
                                    if (have_progress_post &&
                                        now - last_progress_post_tick <
                                            update_detail::kProgressPostMinIntervalMs) {
                                        return;
                                    }
                                    have_progress_post = true;
                                    last_progress_post_tick = now;
                                    ::PostMessageW(dlg_copy, kMdMsgProgress, percent,
                                                   static_cast<LPARAM>(received));
                                },
                                st->cancel,
                                [dlg_copy](modeldownloader::FetchPhase phase) {
                                    const StringId id =
                                        phase == modeldownloader::FetchPhase::Verifying
                                            ? StringId::ModelDlVerifying
                                            : StringId::ModelDlPlacing;
                                    ::PostMessageW(dlg_copy, kMdMsgPhase,
                                                   static_cast<WPARAM>(id), 0);
                                });
                        // 270101 W1R-F04: force one final progress update so the
                        // bar shows the terminal position before the done wake-up.
                        // The done post is the worker's LAST act and is retried on
                        // a saturated queue instead of being silently dropped.
                        if (saw_progress) {
                            ::PostMessageW(dlg_copy, kMdMsgProgress, last_percent,
                                           static_cast<LPARAM>(last_received));
                        }
                        update_detail::PostTerminalMessageWithRetry(
                            dlg_copy, kMdMsgDone, static_cast<WPARAM>(out), 0);
                    });
                } catch (const std::exception& e) {
                    // 270101 W1R-F-18: fail soft - the worker thread was never
                    // created; the exception must never cross the DialogProc
                    // boundary. Land in the Result phase with the existing
                    // failure body (Retry / Later), the same surface a
                    // mid-download failure shows; no worker is joinable.
                    DIAG_F("UI/MdDownload/001: worker thread spawn failed (%s); showing the failed result\n",
                           e.what());
                    st->worker_running = false;
                    st->outcome = modeldownloader::FetchOutcome::Failed;
                    st->hash_failed = false;
                    st->verifying = false;
                    st->completing = false;
                    st->complete = false;
                    ::KillTimer(dlg, kMdCompletionTimer);
                    st->phase = MdPhase::Result;
                    MdSetBody(dlg, I18n::Get(StringId::ModelDlFailed));
                    ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_STATUS), L"");
                    MdApplyVisibility(dlg, MdPhase::Result, false, false);
                    ::InvalidateRect(dlg, nullptr, TRUE);
                    return TRUE;
                }
                st->worker_running = true;
                return TRUE;
            }
            return FALSE;
        }

        case WM_PAINT: {
            if (ui::chrome::ShouldUseSystemHighContrastColors()) return FALSE;
            PAINTSTRUCT ps{};
            HDC dc = ::BeginPaint(dlg, &ps);
            MdPaintModelCard(dlg, dc);
            ::EndPaint(dlg, &ps);
            return TRUE;
        }

        case WM_DPICHANGED: {
            if (!ui::chrome::ShouldUseSystemHighContrastColors()) {
                RECT client{};
                ::GetClientRect(dlg, &client);
                ui::dialogchrome::RunRelayoutHook(
                    dlg, client.right - client.left, client.bottom - client.top,
                    HIWORD(wParam));
            }
            RECT frame{};
            ::GetWindowRect(dlg, &frame);
            MONITORINFO monitor{};
            monitor.cbSize = sizeof(monitor);
            if (::GetMonitorInfoW(::MonitorFromWindow(dlg, MONITOR_DEFAULTTONEAREST),
                                  &monitor) != FALSE) {
                const POINT origin = ui::ClampWindowOrigin(
                    frame.left, frame.top, frame.right - frame.left,
                    frame.bottom - frame.top, 8, monitor.rcWork);
                ::SetWindowPos(dlg, nullptr, origin.x, origin.y, 0, 0,
                               SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
            }
            return TRUE;
        }

        case WM_CTLCOLORDLG:
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            // 261228 P1-12: High Contrast keeps the system control colors.
            if (ui::chrome::ShouldUseSystemHighContrastColors()) return FALSE;
            // 261128_0001 (remaining-dialog chrome): the shared dark brush set
            // (surface_card face, surface_elevated fields, theme text colors)
            // layered on DarkMode_Explorer — zero owner draw, the controls
            // stay native (v6 IME/UIA preserved).
            const HDC hdc = reinterpret_cast<HDC>(wParam);
            HBRUSH brush = MdDarkBrushes().HandleCtlColor(msg, hdc, reinterpret_cast<HWND>(lParam));
            if (msg == WM_CTLCOLORSTATIC) {
                // The ONLY red state survives (V10F hash-mismatch inline
                // notice): the body static keeps the theme's danger ink text
                // over the dark face; every other static takes the theme's
                // secondary text the HandleCtlColor call just set.
                // 261227 P1-15: the legacy hardcoded #B91C1C measured
                // 1.7-2.38:1 on surface_card (WCAG AA fail); danger_ink is the
                // theme's AA danger-text ink on every surface.
                const HWND ctl = reinterpret_cast<HWND>(lParam);
                if (ctl == ::GetDlgItem(dlg, IDC_MD_BODY) && st && st->hash_failed) {
                    ::SetTextColor(hdc, MdGdiColor(ui::GetActiveTheme().danger_ink));
                    ::SetBkMode(hdc, TRANSPARENT);
                }
            }
            // Fail-soft: when the holder has no brush yet (or the OS gate
            // refused the whole chrome), keep the historical
            // COLOR_BTNFACE default so the dialog renders exactly as before.
            return reinterpret_cast<INT_PTR>(
                brush != nullptr ? brush : ::GetSysColorBrush(COLOR_BTNFACE));
        }

        case WM_SETTINGCHANGE:
            // 261228 P1-12: a live High Contrast toggle (SPI_SETHIGHCONTRAST)
            // re-applies the dialog chrome; every other system-parameter
            // broadcast leaves the init-time decisions valid.
            if (wParam == SPI_SETHIGHCONTRAST) {
                if (ui::chrome::ShouldUseSystemHighContrastColors()) {
                    // HC owns the palette and native painting: undo the dark
                    // window state applied at init (caption attr, Win11 caption/
                    // border colors, explorer tree) and drop the brush set.
                    ui::chrome::ApplyDarkCaption(dlg, false);
                    ui::chrome::ResetWin11WindowChromeColors(dlg);
                    ui::chrome::RevertDarkExplorerThemeTree(dlg);
                    MdDarkBrushes().Reset();
                } else {
                    ApplyMdChrome(dlg);
                    const auto kit = ui::dialogchrome::StateMap().find(dlg);
                    if (kit == ui::dialogchrome::StateMap().end() ||
                        !kit->second.installed) {
                        // HC at open skipped the shared kit; install it now.
                        MdInstallSharedChrome(dlg);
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

        case WM_DESTROY:
            // 261227 4C: completion never outlives the modal.
            ::KillTimer(dlg, kMdCompletionTimer);
            // 261128_0001 (remaining-dialog chrome): release the dark brush
            // set with the window. Runs on every DialogBox exit arm
            // (Consent / Result / the V10F/BUG-10 kMdMsgDone close), before
            // the caller's worker join, and touches no worker state.
            MdDarkBrushes().Reset();
            return FALSE;

        case WM_CLOSE: {
            // V10F/BUG-10: [X] is the same cancel route — deferred until the
            // worker posts kMdMsgDone, so the GUI thread never joins a live
            // transfer (up to the 30 s receive timeout).
            MdRequestCancel(dlg, st);
            return TRUE;
        }
    }
    return FALSE;
}

} // namespace

bool OfferModelDownload(HWND owner) {
    MdDialogState st;
    const std::wstring title = I18n::Get(StringId::ModelDlCaption);
    TemplateBuilder tb;
    const DWORD LBL = WS_CHILD | WS_VISIBLE;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
    const WORD STATIC_CLS = 0x0082;
    const WORD BTN_CLS = 0x0080;
    // 261227 4C: 7 template items. The model/progress controls are runtime
    // children; every template and runtime rect is disjoint inside the card or
    // footer: body 18..38, progress 39..47, status 49..59, privacy 61..76.
    tb.Begin(title, 240, 104, /*itemCount=*/7);
    tb.AddItem(LBL, 13, 18, 214, 20, IDC_MD_BODY, STATIC_CLS, L"");
    tb.AddItem(LBL, 13, 61, 214, 15, IDC_MD_PRIVACY, STATIC_CLS, L"");
    tb.AddItem(LBL, 13, 49, 214, 10, IDC_MD_STATUS, STATIC_CLS, L"");
    tb.AddItem(BTN | BS_DEFPUSHBUTTON, 178, 83, 55, 14, IDC_MD_DOWNLOAD, BTN_CLS, L"");
    tb.AddItem(BTN, 7, 83, 55, 14, IDC_MD_LATER, BTN_CLS, L"");
    tb.AddItem(BTN, 178, 83, 55, 14, IDC_MD_RETRY, BTN_CLS, L"");
    tb.AddItem(BTN, 178, 83, 55, 14, IDC_MD_CLOSE, BTN_CLS, L"");
    ::DialogBoxIndirectParamW(::GetModuleHandleW(nullptr), tb.Get(), owner,
                              ModelDownloadProc, reinterpret_cast<LPARAM>(&st));
    if (st.worker_running && st.worker.joinable()) {
        st.worker.join(); // HF house contract: join on EVERY exit path
    }
    // V10F/BUG-10: every DialogBox exit now happens either with no worker
    // (Consent / Result) or after kMdMsgDone (the Cancelling path closes on
    // that post), so the join above never waits on a live transfer — and the
    // socket was already closed in MdRequestCancel via the P2-A transport seam.
    return modeldownloader::ModelFilePresent();
}

} // namespace emebalachat
