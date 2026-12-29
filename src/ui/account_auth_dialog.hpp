#pragma once

// ---------------------------------------------------------------------------
// account_auth_dialog (261226_0001 Wave 3 Unit F, T3-Auth, blueprint §3.4.6)
//
// The Family ID / Gmail sign-in dialog: TemplateBuilder +
// CreateDialogIndirectParamW + the shared dark chrome + an IsDialogMessageW
// nested pump on the GUI thread. Four modes — Sign In / Create Account /
// Forgot Password / Waiting-for-Google (Cancel) — with ES_PASSWORD + Show
// toggle, a live 0/256 code-point counter, and the 16+ / Terms / Privacy
// checkboxes gating BOTH Email and Google signup (Create mode).
//
// Flag gate: main.cpp checks config.account_auth_enabled BEFORE posting
// kMsgOpenAccountDialog; with the flag OFF this dialog is never constructed
// (zero surface — no network, no loopback listener, no window).
//
// Results arrive via AccountManager -> kMsgAccountStateChanged ->
// NotifyAccountAuthDialogOfStateChange() (posted to the controller window
// and forwarded here). CONSENT_REQUIRED switches to Create mode so the next
// Google click starts a FRESH loopback authorization (the prior code was
// already consumed at Google's /token endpoint).
// ---------------------------------------------------------------------------

#include <windows.h>

#include <cstddef> // std::size_t (the pure password gate)
#include <string>  // std::wstring (the test seams)

namespace emebalachat {

class TemplateBuilder; // openai_settings_window.hpp (the DLGTEMPLATE contract)

// Modal show: runs a nested IsDialogMessageW pump until the dialog closes.
// The CALLER must have checked config.account_auth_enabled (flag OFF never
// reaches this function).
void ShowAccountAuthDialog(HWND parent);

// Forwarded from the controller's kMsgAccountStateChanged handler when the
// live dialog exists; no-op otherwise.
void NotifyAccountAuthDialogOfStateChange();

// Round-2 remediation #3/#4: the password gate as a PURE predicate so the
// emoji / 15-code-point boundary cases are unit-testable without a window.
// create_mode enforces the backend register window (15..256 UTF-8 code
// points AND <= 1024 UTF-8 bytes — validators.ts parsePassword); sign-in
// only needs at least one code point (the server's login rule is non-empty).
// The caller must compute `code_points` on the LIVE buffer BEFORE any
// SecureZeroMemory scrub (scrubbing first NUL-fills astral characters and
// miscounts them — the round-2 regression this pin exists for).
constexpr bool AccountAuthPasswordAccepts(bool create_mode,
                                          std::size_t code_points,
                                          std::size_t utf8_bytes) {
    if (create_mode) {
        return code_points >= 15 && code_points <= 256 && utf8_bytes <= 1024;
    }
    return code_points >= 1;
}

// Template seam for the unit byte-walk (no window is created). 22 items
// after FIX-1 F1 added the 3 supporter-notice card controls (frame, title,
// read-only credential body) on top of the 19-item post-remediation template.
inline constexpr WORD kAuthDialogItemCount = 22;
void BuildAccountAuthTemplate(TemplateBuilder& tb);

// ---- 6-seat remediation #6 headless behavioral seams -----------------------
// Create the dialog HIDDEN (the CreateOpenAiSettingsDialogForTest posture:
// zero screen intrusion), drive it, then DestroyWindow. The state heap block
// is owned by the dialog and freed on WM_DESTROY.
HWND CreateAccountAuthDialogForTest();
void CloseAccountAuthDialogForTest();
// Sets the password EDIT (fires EN_CHANGE -> the live counter) and reads the
// counter STATIC back, so the {n}/256 wiring is pinned behaviorally.
bool SetAccountAuthPasswordForTest(HWND dlg, const wchar_t* text);
std::wstring ReadAccountAuthCounterForTest(HWND dlg);
// FIX-1 F1: read the supporter notice card's title STATIC and read-only
// credential EDIT back (hidden-dialog posture), so the {id}/{pw} runtime
// substitution from account_constants.hpp is pinned behaviorally.
std::wstring ReadAccountAuthSupporterTitleForTest(HWND dlg);
std::wstring ReadAccountAuthSupporterBodyForTest(HWND dlg);

} // namespace emebalachat
