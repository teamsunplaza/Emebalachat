#include "model_download_dialog.hpp"

#include "../i18n.hpp"
#include "../model_downloader.hpp"
#include "../unicode_utils.hpp"
#include "../update_checker.hpp"
#include "dwrite_helpers.hpp" // IsPointInRect not needed; included for house parity
#include "openai_settings_window.hpp" // TemplateBuilder (proven DLGTEMPLATE contract)
#include "theme.hpp"                  // 261128_0001 (remaining-dialog chrome): active theme tokens
#include "window_chrome.hpp"          // 261128_0001: shared fail-soft dark dialog chrome

#include <atomic>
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

constexpr WORD IDC_MD_BODY = 1501;
constexpr WORD IDC_MD_PRIVACY = 1502;
constexpr WORD IDC_MD_PROGRESS = 1503;
constexpr WORD IDC_MD_STATUS = 1504;
constexpr WORD IDC_MD_DOWNLOAD = 1505;
constexpr WORD IDC_MD_LATER = 1506;
constexpr WORD IDC_MD_RETRY = 1507;
constexpr WORD IDC_MD_CLOSE = 1508;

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
};

void MdApplyVisibility(HWND dlg, MdPhase phase, bool no_space, bool success) {
    const int SW = SW_SHOW;
    const int HD = SW_HIDE;
    // Body + status are always visible; the rest toggles by phase/state.
    ::ShowWindow(::GetDlgItem(dlg, IDC_MD_BODY), SW);
    ::ShowWindow(::GetDlgItem(dlg, IDC_MD_STATUS), phase == MdPhase::Progress ? SW : HD);
    ::ShowWindow(::GetDlgItem(dlg, IDC_MD_PRIVACY),
                 phase == MdPhase::Consent && !no_space ? SW : HD);
    // V10F/BUG-10: the cancelling state keeps the bar frozen in place (no
    // further PBM_SETPOS writes) and drops every button, so the dialog has no
    // remaining action while the worker unwinds.
    ::ShowWindow(::GetDlgItem(dlg, IDC_MD_PROGRESS),
                 phase == MdPhase::Progress || phase == MdPhase::Cancelling ? SW : HD);
    ::ShowWindow(::GetDlgItem(dlg, IDC_MD_DOWNLOAD),
                 phase == MdPhase::Consent && !no_space ? SW : HD);
    ::ShowWindow(::GetDlgItem(dlg, IDC_MD_LATER),
                 phase == MdPhase::Consent || (phase == MdPhase::Result && !success) ? SW : HD);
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
    if (!st || st->phase != MdPhase::Progress) {
        // Consent (no worker yet) or Result (the worker already posted done):
        // the historical quiet close cannot block on the join.
        ::EndDialog(dlg, IDCANCEL);
        return;
    }
    st->cancel.store(true, std::memory_order_relaxed);
    modeldownloader::AbortActiveModelDownload(); // V10F: close the stalled socket now
    st->phase = MdPhase::Cancelling;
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
            const std::wstring size_text =
                updatelogic::FormatSizeMb(modeldownloader::kModelExpectedBytes);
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
            ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_LATER),
                             I18n::Get(StringId::UpdateDlgLater).c_str());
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
            // 261128_0001 (remaining-dialog chrome): applied LAST in
            // WM_INITDIALOG (after the disk pre-flight re-texted the body)
            // so every control, including the msctls_progress32, joins the
            // DarkMode_Explorer tree walk. The worker thread is spawned
            // later on IDC_MD_DOWNLOAD and posts value-only messages, so the
            // chrome never races the V10F/BUG-10 cancel state machine.
            ApplyMdChrome(dlg);
            return FALSE;
        }

        case kMdMsgProgress: {
            // V10F/BUG-10: while the transfer unwinds the bar stays frozen at
            // its last position; the in-flight chunk is discarded anyway.
            if (st && st->phase == MdPhase::Cancelling) return TRUE;
            const int percent = static_cast<int>(wParam);
            const std::uint64_t received = static_cast<std::uint64_t>(lParam);
            ::SendMessageW(::GetDlgItem(dlg, IDC_MD_PROGRESS), PBM_SETPOS, percent, 0);
            wchar_t buf[96] = {};
            const std::wstring meta = updatelogic::FormatProgressMb(
                received, modeldownloader::kModelExpectedBytes);
            std::swprintf(buf, 96, L"%d%%   %ls", percent, meta.c_str());
            ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_STATUS), buf);
            return TRUE;
        }

        case kMdMsgPhase: {
            // V10F/BUG-10: a phase label (Verifying/Placing) must not paint
            // over the CancellingProgress body while the dialog unwinds. The
            // fetch still finishes the install by design; only the label is
            // held back.
            if (st && st->phase == MdPhase::Cancelling) return TRUE;
            // Hash/move phase label (percent frozen at 100 during the hash).
            ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_BODY),
                             I18n::Get(static_cast<StringId>(wParam)).c_str());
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
                MdSetBody(dlg, I18n::Get(StringId::ModelDlDone));
                ::SetWindowTextW(::GetDlgItem(dlg, IDC_MD_STATUS), L"");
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
            ::InvalidateRect(dlg, nullptr, TRUE);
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
                MdSetBody(dlg, I18n::Get(StringId::UpdateDlProgress));
                MdApplyVisibility(dlg, MdPhase::Progress, false, false);
                ::SendMessageW(::GetDlgItem(dlg, IDC_MD_PROGRESS), PBM_SETRANGE, 0,
                               MAKELPARAM(0, 100));
                st->cancel.store(false);
                HWND dlg_copy = dlg;
                st->worker = std::thread([st, dlg_copy]() {
                    const modeldownloader::FetchOutcome out =
                        modeldownloader::FetchAndInstallModel(
                            [dlg_copy](std::uint64_t received, std::uint64_t total) {
                                const int percent = total > 0
                                    ? static_cast<int>(received * 100 / total)
                                    : 0;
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
                    ::PostMessageW(dlg_copy, kMdMsgDone,
                                   static_cast<WPARAM>(out), 0);
                });
                st->worker_running = true;
                return TRUE;
            }
            return FALSE;
        }

        case WM_CTLCOLORDLG:
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            // 261128_0001 (remaining-dialog chrome): the shared dark brush set
            // (surface_card face, surface_elevated fields, theme text colors)
            // layered on DarkMode_Explorer — zero owner draw, the controls
            // stay native (v6 IME/UIA preserved).
            const HDC hdc = reinterpret_cast<HDC>(wParam);
            HBRUSH brush = MdDarkBrushes().HandleCtlColor(msg, hdc, reinterpret_cast<HWND>(lParam));
            if (msg == WM_CTLCOLORSTATIC) {
                // The ONLY red state survives untouched (V10F hash-mismatch
                // inline notice): the body static keeps its pinned #B91C1C
                // text over the dark face; every other static takes the
                // theme's secondary text the HandleCtlColor call just set.
                const HWND ctl = reinterpret_cast<HWND>(lParam);
                if (ctl == ::GetDlgItem(dlg, IDC_MD_BODY) && st && st->hash_failed) {
                    ::SetTextColor(hdc, RGB(0xB9, 0x1C, 0x1C));
                    ::SetBkMode(hdc, TRANSPARENT);
                }
            }
            // Fail-soft: when the holder has no brush yet (or the OS gate
            // refused the whole chrome), keep the historical
            // COLOR_BTNFACE default so the dialog renders exactly as before.
            return reinterpret_cast<INT_PTR>(
                brush != nullptr ? brush : ::GetSysColorBrush(COLOR_BTNFACE));
        }

        case WM_DESTROY:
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
    tb.Begin(title, 240, 92, /*itemCount=*/8);
    tb.AddItem(LBL, 7, 7, 226, 38, IDC_MD_BODY, STATIC_CLS, L"");
    tb.AddItem(LBL, 7, 48, 226, 16, IDC_MD_PRIVACY, STATIC_CLS, L"");
    tb.AddItem(WS_CHILD | PBS_SMOOTH, 7, 26, 226, 12, IDC_MD_PROGRESS,
               0x0083 /*msctls_progress32*/, L"");
    tb.AddItem(LBL, 7, 42, 226, 12, IDC_MD_STATUS, STATIC_CLS, L"");
    tb.AddItem(BTN | BS_DEFPUSHBUTTON, 178, 68, 55, 14, IDC_MD_DOWNLOAD, BTN_CLS, L"");
    tb.AddItem(BTN, 7, 68, 55, 14, IDC_MD_LATER, BTN_CLS, L"");
    tb.AddItem(BTN, 178, 68, 55, 14, IDC_MD_RETRY, BTN_CLS, L"");
    tb.AddItem(BTN, 178, 68, 55, 14, IDC_MD_CLOSE, BTN_CLS, L"");
    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_PROGRESS_CLASS};
    ::InitCommonControlsEx(&icc);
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
