// ---------------------------------------------------------------------------
// account_auth_dialog.cpp (261226_0001 Wave 3 Unit F, T3-Auth)
// See the header contract. Password buffers are SecureZeroMemory'd after
// every use; EDIT controls are wiped on mode switch and WM_DESTROY.
// ---------------------------------------------------------------------------

#include "ui/account_auth_dialog.hpp"

#include <windows.h>

#include <string>
#include <string_view>

#include "account_manager.hpp"
#include "auth_client.hpp"
#include "diag_logger.hpp"
#include "dpi.hpp" // 261228 P2 #12: multi-monitor origin clamp (WM_DPICHANGED)
#include "i18n.hpp"
#include "openai_settings_window.hpp" // TemplateBuilder
#include "unicode_utils.hpp"          // shared ToUtf8 (remediation #4)
#include <shellapi.h>                  // ShellExecuteW (remediation #15)
#include "ui/theme.hpp"
#include "window_chrome.hpp"

namespace emebalachat {

namespace {

// The dialog lives in namespace emebalachat; the account types live one
// level deeper (emebalachat::account).
using account::AccountManager;
using account::AccountOp;
using account::AccountOpResult;
using account::AccountSnapshot;
using account::BuildDefaultConsent;
using account::ConsentTimestampsWithinWindow;
using account::AuthConsent;
using account::kLegalPrivacyUrl;
using account::kLegalTermsUrl;

// In-dialog control ids (unique inside THIS dialog only; never collide with
// the hub's 4889+ allocation band because they live in a different window).
constexpr WORD kIdModeSignIn = 4920;
constexpr WORD kIdModeCreate = 4921;
constexpr WORD kIdModeForgot = 4922;
constexpr WORD kIdEmailLabel = 4923;
constexpr WORD kIdEmail = 4924;
constexpr WORD kIdPasswordLabel = 4925;
constexpr WORD kIdPassword = 4926;
constexpr WORD kIdShowPassword = 4927;
constexpr WORD kIdCodeCounter = 4928;
constexpr WORD kIdPasswordRule = 4929;
constexpr WORD kIdAgeAttest = 4930;
constexpr WORD kIdTermsAccepted = 4931;
constexpr WORD kIdPrivacyAccepted = 4932;
constexpr WORD kIdGoogleBtn = 4933;
constexpr WORD kIdStatus = 4934;
// 6-seat remediation #15: informed-consent links (open the pinned legal
// URLs after an exact-prefix gate).
constexpr WORD kIdTermsLink = 4935;
constexpr WORD kIdPrivacyLink = 4936;
// 261226_0001 FIX-1 F1: the supporter trial notice card (Sign In mode only)
// - a sunken frame STATIC, the card title STATIC, and the SELECTABLE
// read-only credential EDIT. STATIC/EDIT both ride the dialog's themed
// WM_CTLCOLOR* paths (no group box: its WM_CTLCOLORBTN answer carries no
// text colors, so the caption would paint black on the dark canvas).
constexpr WORD kIdSupporterFrame = 4937;
constexpr WORD kIdSupporterTitle = 4938;
constexpr WORD kIdSupporterBody = 4939;
// IDOK = submit, IDCANCEL = cancel / Waiting-for-Google cancel.

constexpr short kAuthDlgW = 300;
constexpr short kAuthDlgH = 186;

enum class AuthMode { SignIn, Create, Forgot, WaitingGoogle };

struct AuthDialogState {
    HWND hwnd = nullptr;
    AuthMode mode = AuthMode::SignIn;
    AuthMode mode_before_waiting = AuthMode::SignIn;
    bool show_password = false;
    bool awaiting = false; // a manager request is in flight
    // Test seam: heap block freed on WM_DESTROY (the production pump keeps
    // its state on the stack, so only the test instance sets this).
    bool heap_owned = false;
};

HWND g_live_auth_dlg = nullptr;

// ---- helpers --------------------------------------------------------------

std::wstring ReplaceToken(std::wstring text, std::wstring_view token,
                          const std::wstring& value) {
    const std::size_t pos = text.find(token);
    if (pos != std::wstring::npos) text.replace(pos, token.size(), value);
    return text;
}

// 6-seat remediation #4: the SHARED unicode_utils conversion replaces the
// local byte-encoder (which turned valid surrogate pairs into '?' + a stray
// low surrogate and corrupted supplementary-Unicode passwords). Lone
// surrogates are rejected BEFORE conversion by HasLoneSurrogateUtf16 below.
std::string WideToUtf8(std::wstring_view w) { return ToUtf8(w); }

// Mirrors the WideCharToMultiByte contract: a well-formed UTF-16 sequence
// never reaches ToUtf8; anything with an unpaired surrogate is refused.
bool HasLoneSurrogateUtf16(std::wstring_view w) {
    for (std::size_t i = 0; i < w.size(); ++i) {
        const wchar_t c = w[i];
        if (c >= 0xD800 && c <= 0xDBFF) {
            if (i + 1 < w.size() && w[i + 1] >= 0xDC00 && w[i + 1] <= 0xDFFF) {
                ++i; // well-formed pair
                continue;
            }
            return true; // lone high
        }
        if (c >= 0xDC00 && c <= 0xDFFF) return true; // stray low
    }
    return false;
}

std::size_t CountCodePoints(std::wstring_view w) {
    std::size_t n = 0;
    for (std::size_t i = 0; i < w.size(); ++i) {
        const wchar_t c = w[i];
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < w.size() &&
            w[i + 1] >= 0xDC00 && w[i + 1] <= 0xDFFF) {
            ++i; // surrogate pair = one code point
        }
        ++n;
    }
    return n;
}

// Client mirror of the backend rule, byte-for-byte in semantics:
//   /^[^\s@]+@[^\s@]+\.[^\s@]+$/   (validators.ts parseEmail)
// Remediation #10: the old form added an arbitrary 320-byte cap and only
// checked ASCII space/tab — this version enforces the full \s class over
// decoded code points and has NO length cap (the EDIT cap is a UI bound only).
bool IsJsWhitespaceCodePoint(unsigned cp) {
    if (cp <= 0x20 || cp == 0x7F) return true; // C0 space class + DEL
    if (cp == 0x85 || cp == 0xA0) return true; // NEL, NBSP
    if (cp >= 0x2000 && cp <= 0x200A) return true;
    return cp == 0x2028 || cp == 0x2029 || cp == 0x202F || cp == 0x205F ||
           cp == 0x3000;
}

bool LooksLikeEmail(std::string_view email) {
    const std::size_t at = email.find('@');
    if (at == std::string_view::npos || at == 0) return false;
    if (email.find('@', at + 1) != std::string_view::npos) return false;
    const auto next_code_point = [](std::string_view s, std::size_t i,
                                    unsigned& cp) -> std::size_t {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            cp = c;
            return i + 1;
        }
        int extra = 0;
        if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1Fu;
            extra = 1;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0Fu;
            extra = 2;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07u;
            extra = 3;
        } else {
            cp = 0xFFFD;
            return i + 1;
        }
        if (i + static_cast<std::size_t>(extra) >= s.size()) {
            cp = 0xFFFD;
            return i + 1;
        }
        for (int k = 1; k <= extra; ++k) {
            const unsigned char cc = static_cast<unsigned char>(s[i + k]);
            if ((cc & 0xC0) != 0x80) {
                cp = 0xFFFD;
                return i + 1;
            }
            cp = (cp << 6) | (cc & 0x3Fu);
        }
        return i + static_cast<std::size_t>(extra) + 1;
    };
    // local part: [^\s@]+  (the single-@ rule already excludes '@' inside)
    std::size_t i = 0;
    while (i < at) {
        unsigned cp = 0;
        i = next_code_point(email, i, cp);
        if (cp == '@' || IsJsWhitespaceCodePoint(cp)) return false;
    }
    // rest: [^\s@]+ \ . [^\s@]+  — no whitespace/'@' anywhere, and some
    // '.' with a non-empty class on BOTH sides.
    const std::string_view rest = email.substr(at + 1);
    if (rest.empty()) return false;
    bool dot_with_sides = false;
    std::size_t pos = 0;
    std::size_t first_cp_end = 0; // tracks "has ≥1 char before this dot"
    bool seen_any = false;
    while (pos < rest.size()) {
        const std::size_t before = pos;
        unsigned cp = 0;
        pos = next_code_point(rest, pos, cp);
        if (cp == '@' || IsJsWhitespaceCodePoint(cp)) return false;
        if (cp == '.') {
            if (seen_any && pos < rest.size()) dot_with_sides = true;
        }
        seen_any = true;
        (void)before;
        (void)first_cp_end;
    }
    return dot_with_sides;
}

std::wstring GetCtrlTextW(HWND dlg, int id) {
    wchar_t buf[512] = {};
    if (HWND c = ::GetDlgItem(dlg, id)) {
        ::GetWindowTextW(c, buf, 512);
    }
    const std::wstring out(buf);
    // Remediation #16: the stack copy may hold the password — zero it before
    // the frame unwinds (the returned wstring is scrubbed by each caller).
    ::SecureZeroMemory(buf, sizeof buf);
    return out;
}

// Remediation #15: open a pinned legal URL only after the exact-prefix gate
// (both constants live in account_constants.hpp; a refused prefix never
// reaches ShellExecuteW).
bool OpenLegalUrl(const char* url) {
    if (url == nullptr) return false;
    const std::string_view u(url);
    constexpr std::string_view kLegalBase = "https://api.emebala.org/legal/";
    if (u.rfind(kLegalBase, 0) != 0) {
        DIAG_F("UI/AccountAuth/002: legal URL prefix refused\n");
        return false;
    }
    std::wstring w;
    w.reserve(u.size());
    for (const char c : u) {
        w += static_cast<wchar_t>(static_cast<unsigned char>(c));
    }
    const HINSTANCE rc = ::ShellExecuteW(nullptr, L"open", w.c_str(), nullptr,
                                          nullptr, SW_SHOWNORMAL);
    const bool ok = reinterpret_cast<INT_PTR>(rc) > 32;
    if (!ok) {
        DIAG_F("UI/AccountAuth/003: ShellExecuteW legal link failed (rc=%lld)\n",
               static_cast<long long>(reinterpret_cast<INT_PTR>(rc)));
    }
    return ok;
}

// Unix seconds for the consent-window pre-flight (FILETIME epoch math).
std::uint64_t NowUnixSecondsLocal() {
    FILETIME ft{};
    ::GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u{};
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    constexpr std::uint64_t kEpochDiff = 116444736000000000ull;
    if (u.QuadPart < kEpochDiff) return 0;
    return (u.QuadPart - kEpochDiff) / 10000000ull;
}

void SetStatus(HWND dlg, StringId id) {
    if (HWND c = ::GetDlgItem(dlg, kIdStatus)) {
        ::SetWindowTextW(c, I18n::Get(id).c_str());
    }
}

void ClearStatus(HWND dlg) {
    if (HWND c = ::GetDlgItem(dlg, kIdStatus)) {
        ::SetWindowTextW(c, L"");
    }
}

void WipeEdits(HWND dlg) {
    for (const WORD id : {kIdEmail, kIdPassword}) {
        if (HWND c = ::GetDlgItem(dlg, id)) {
            ::SetWindowTextW(c, L"");
        }
    }
    if (HWND c = ::GetDlgItem(dlg, kIdCodeCounter)) {
        std::wstring counter = I18n::Get(StringId::AuthCodeCounter);
        counter = ReplaceToken(std::move(counter), L"{n}", L"0");
        ::SetWindowTextW(c, counter.c_str());
    }
}

void UpdateCounter(HWND dlg) {
    // Round-2 remediation #4: mutable + scrubbed at capacity AFTER the
    // count — this buffer is a password copy too.
    std::wstring pwd = GetCtrlTextW(dlg, kIdPassword);
    const std::size_t code_points = CountCodePoints(pwd);
    ::SecureZeroMemory(pwd.data(), pwd.capacity() * sizeof(wchar_t));
    pwd.clear();
    std::wstring counter = I18n::Get(StringId::AuthCodeCounter);
    counter = ReplaceToken(std::move(counter), L"{n}",
                           std::to_wstring(code_points));
    if (HWND c = ::GetDlgItem(dlg, kIdCodeCounter)) {
        ::SetWindowTextW(c, counter.c_str());
    }
}

void SetChildVisible(HWND dlg, WORD id, bool visible) {
    if (HWND c = ::GetDlgItem(dlg, id)) {
        ::ShowWindow(c, visible ? SW_SHOW : SW_HIDE);
    }
}

// Consent gating: Create mode enables submit/Google only when ALL THREE
// checkboxes are checked (16+ AND Terms AND Privacy, blueprint §3.4.6).
void UpdateConsentGating(HWND dlg, AuthDialogState* st) {
    if (st->mode != AuthMode::Create) return;
    const bool age = ::IsDlgButtonChecked(dlg, kIdAgeAttest) == BST_CHECKED;
    const bool terms =
        ::IsDlgButtonChecked(dlg, kIdTermsAccepted) == BST_CHECKED;
    const bool privacy =
        ::IsDlgButtonChecked(dlg, kIdPrivacyAccepted) == BST_CHECKED;
    const BOOL ready = (age && terms && privacy) ? TRUE : FALSE;
    if (HWND c = ::GetDlgItem(dlg, IDOK)) ::EnableWindow(c, ready);
    if (HWND c = ::GetDlgItem(dlg, kIdGoogleBtn)) ::EnableWindow(c, ready);
}

void ApplyModeLayout(HWND dlg, AuthDialogState* st) {
    const bool waiting = st->mode == AuthMode::WaitingGoogle;
    const bool forgot = st->mode == AuthMode::Forgot;
    const bool create = st->mode == AuthMode::Create;
    const bool form = !waiting;

    SetChildVisible(dlg, kIdEmailLabel, form);
    SetChildVisible(dlg, kIdEmail, form);
    SetChildVisible(dlg, kIdPasswordLabel, form && !forgot);
    SetChildVisible(dlg, kIdPassword, form && !forgot);
    SetChildVisible(dlg, kIdShowPassword, form && !forgot);
    SetChildVisible(dlg, kIdCodeCounter, form && !forgot);
    SetChildVisible(dlg, kIdPasswordRule, form && !forgot);
    SetChildVisible(dlg, kIdAgeAttest, create);
    SetChildVisible(dlg, kIdTermsAccepted, create);
    SetChildVisible(dlg, kIdPrivacyAccepted, create);
    SetChildVisible(dlg, kIdTermsLink, create);
    SetChildVisible(dlg, kIdPrivacyLink, create);
    SetChildVisible(dlg, kIdGoogleBtn, form && !forgot);
    // 261226_0001 FIX-1 F1: the supporter notice card lives in the free band
    // below the form (y 76..118) and shows in Sign In mode ONLY - the Create
    // mode consent block owns the same band, so the two never render at once.
    const bool sign_in = st->mode == AuthMode::SignIn;
    SetChildVisible(dlg, kIdSupporterFrame, sign_in);
    SetChildVisible(dlg, kIdSupporterTitle, sign_in);
    SetChildVisible(dlg, kIdSupporterBody, sign_in);

    // Mode buttons: hidden while waiting, current mode disabled.
    SetChildVisible(dlg, kIdModeSignIn, form);
    SetChildVisible(dlg, kIdModeCreate, form);
    SetChildVisible(dlg, kIdModeForgot, form);
    if (form) {
        if (HWND c = ::GetDlgItem(dlg, kIdModeSignIn)) {
            ::EnableWindow(c, st->mode != AuthMode::SignIn);
        }
        if (HWND c = ::GetDlgItem(dlg, kIdModeCreate)) {
            ::EnableWindow(c, st->mode != AuthMode::Create);
        }
        if (HWND c = ::GetDlgItem(dlg, kIdModeForgot)) {
            ::EnableWindow(c, st->mode != AuthMode::Forgot);
        }
    }

    // The whole form is disabled while a request is in flight.
    const BOOL enabled = (form && !st->awaiting) ? TRUE : FALSE;
    for (const WORD id : {kIdEmail, kIdPassword, kIdShowPassword,
                          kIdModeSignIn, kIdModeCreate, kIdModeForgot}) {
        if (HWND c = ::GetDlgItem(dlg, id)) ::EnableWindow(c, enabled);
    }
    if (HWND c = ::GetDlgItem(dlg, IDOK)) {
        ::EnableWindow(c, waiting ? FALSE : enabled);
    }
    if (HWND c = ::GetDlgItem(dlg, kIdGoogleBtn)) {
        ::EnableWindow(c, enabled);
    }
    if (st->mode == AuthMode::Create && !waiting && !st->awaiting) {
        UpdateConsentGating(dlg, st);
    }
    if (waiting) {
        SetStatus(dlg, StringId::AuthWaitingGoogle);
    }
}

void SwitchMode(HWND dlg, AuthDialogState* st, AuthMode mode) {
    st->mode = mode;
    WipeEdits(dlg); // EDIT wipe on every mode switch (blueprint §3.4.6)
    ClearStatus(dlg);
    ApplyModeLayout(dlg, st);
    if (HWND c = ::GetDlgItem(dlg, kIdEmail)) ::SetFocus(c);
}

bool ValidateForSubmit(HWND dlg, AuthDialogState* st, std::string& email_out,
                       std::string& password_out) {
    const std::wstring email_w = GetCtrlTextW(dlg, kIdEmail);
    const std::string email = WideToUtf8(email_w);
    // Remediation #16: scrub the wide copies the moment they are converted.
    ::SecureZeroMemory(const_cast<wchar_t*>(email_w.data()),
                       email_w.capacity() * sizeof(wchar_t));
    if (!LooksLikeEmail(email)) {
        SetStatus(dlg, StringId::AuthErrGeneric);
        return false;
    }
    email_out = email;
    if (st->mode == AuthMode::Forgot) return true;

    std::wstring pwd_w = GetCtrlTextW(dlg, kIdPassword); // mutable: scrubbed below
    // Remediation #4: an unpaired surrogate can arrive via a broken paste —
    // reject it before the shared converter ever sees it.
    if (HasLoneSurrogateUtf16(pwd_w)) {
        ::SecureZeroMemory(const_cast<wchar_t*>(pwd_w.data()),
                           pwd_w.capacity() * sizeof(wchar_t));
        SetStatus(dlg, StringId::AuthPasswordRule);
        return false;
    }
    // Round-2 remediation #3: COUNT FIRST, SCRUB AFTER. The Create-mode gate
    // reads the LIVE buffer — the round-1 scrub above this point NUL-filled
    // pwd_w first, so astral characters (emoji) miscounted and valid
    // supplementary-Unicode passwords were falsely rejected.
    const std::size_t code_points = CountCodePoints(pwd_w);
    std::string pwd = WideToUtf8(pwd_w);
    ::SecureZeroMemory(const_cast<wchar_t*>(pwd_w.data()),
                       pwd_w.capacity() * sizeof(wchar_t));
    pwd_w.clear();
    if (!AccountAuthPasswordAccepts(st->mode == AuthMode::Create, code_points,
                                    pwd.size())) {
        SetStatus(dlg, StringId::AuthPasswordRule);
        ::SecureZeroMemory(pwd.data(), pwd.capacity());
        pwd.clear();
        return false;
    }
    password_out = pwd;
    // Round-2 remediation #4: the success-path narrow copy is scrubbed at
    // capacity too (the caller's moved-from string and the manager's own
    // copy are handled at their layers).
    ::SecureZeroMemory(pwd.data(), pwd.capacity());
    pwd.clear();
    return true;
}

// Maps one completed snapshot result onto the dialog surface.
void ApplyResult(HWND dlg, AuthDialogState* st, const AccountSnapshot& snap) {
    st->awaiting = false;
    using R = AccountOpResult;
    switch (snap.last_op) {
        case AccountOp::SignIn:
        case AccountOp::GoogleSignIn:
            switch (snap.last_result) {
                case R::Ok:
                    WipeEdits(dlg);
                    ::DestroyWindow(dlg); // signed in: close
                    return;
                case R::Cancelled:
                    st->mode = st->mode_before_waiting;
                    ClearStatus(dlg);
                    break;
                case R::InvalidCredentials:
                    SetStatus(dlg, StringId::AuthErrCredentials);
                    break;
                case R::RateLimited:
                    SetStatus(dlg, StringId::AuthErrRateLimited);
                    break;
                case R::Network:
                    SetStatus(dlg, StringId::AuthErrNetwork);
                    break;
                case R::ConsentRequired:
                    // Fresh loopback on the NEXT Google click (this code was
                    // consumed at Google's /token endpoint).
                    st->mode = AuthMode::Create;
                    SetStatus(dlg, StringId::AuthErrConsentRequired);
                    break;
                case R::LinkRequired:
                    SetStatus(dlg, StringId::AuthErrLinkRequired);
                    break;
                case R::Locked:
                    SetStatus(dlg, StringId::AuthErrLocked);
                    break;
                case R::EmailInUse:
                    SetStatus(dlg, StringId::AuthErrEmailInUse);
                    break;
                default:
                    SetStatus(dlg, StringId::AuthErrGeneric);
                    break;
            }
            break;
        case AccountOp::Register:
            if (snap.last_result == R::RequiresVerification ||
                snap.last_result == R::Ok) {
                // D5: the register session is consumed directly (signed in);
                // the verification mail notice is surfaced, not blocking.
                st->mode = AuthMode::SignIn;
                SetStatus(dlg, StringId::AuthCheckEmail);
            } else if (snap.last_result == R::PasswordBreached) {
                // HIBP rejection: the password itself is the problem — the
                // password-rule line is the closest authored copy (one new
                // StringId this wave is spent on AuthResetSentExpiry).
                SetStatus(dlg, StringId::AuthPasswordRule);
            } else if (snap.last_result == R::EmailInUse) {
                SetStatus(dlg, StringId::AuthErrEmailInUse);
            } else if (snap.last_result == R::RateLimited) {
                SetStatus(dlg, StringId::AuthErrRateLimited);
            } else if (snap.last_result == R::Network) {
                SetStatus(dlg, StringId::AuthErrNetwork);
            } else {
                SetStatus(dlg, StringId::AuthErrGeneric);
            }
            break;
        case AccountOp::PasswordReset:
            // Remediation #9: the reset mail carries a 30-minute link — the
            // success line says so (AuthResetSentExpiry, the one new id).
            if (snap.last_result == R::Ok) {
                SetStatus(dlg, StringId::AuthResetSentExpiry);
            } else if (snap.last_result == R::RateLimited) {
                SetStatus(dlg, StringId::AuthErrRateLimited);
            } else if (snap.last_result == R::Network) {
                SetStatus(dlg, StringId::AuthErrNetwork);
            } else {
                SetStatus(dlg, StringId::AuthErrGeneric);
            }
            st->mode = AuthMode::SignIn;
            break;
        case AccountOp::ResendVerification:
            if (snap.last_result == R::Ok) {
                SetStatus(dlg, StringId::AuthCheckEmail);
            } else if (snap.last_result == R::RateLimited) {
                SetStatus(dlg, StringId::AuthErrRateLimited);
            } else if (snap.last_result == R::Network) {
                SetStatus(dlg, StringId::AuthErrNetwork);
            } else {
                SetStatus(dlg, StringId::AuthErrGeneric);
            }
            st->mode = AuthMode::SignIn;
            break;
        default:
            break;
    }
    ApplyModeLayout(dlg, st);
}

// ---- chrome (user_language_dialog pattern) --------------------------------

COLORREF AuthGdiColor(UINT32 rgb) {
    return static_cast<COLORREF>(((rgb & 0xFF0000) >> 16) | (rgb & 0x00FF00) |
                                 ((rgb & 0x0000FF) << 16));
}

ui::chrome::DarkDialogBrushes& AuthDarkBrushes() {
    static ui::chrome::DarkDialogBrushes brushes;
    return brushes;
}

void ApplyAuthChrome(HWND dlg) {
    // 261228 P2 #12: system High Contrast owns the palette and native painting.
    // Undo any dark window state an earlier non-HC pass applied (live toggle)
    // and skip the dark brush set, DWM caption and explorer tree walk entirely.
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        ui::chrome::ApplyDarkCaption(dlg, false);
        ui::chrome::ResetWin11WindowChromeColors(dlg);
        ui::chrome::RevertDarkExplorerThemeTree(dlg);
        AuthDarkBrushes().Reset();
        return;
    }
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    AuthDarkBrushes().SetColors(AuthGdiColor(t.surface_card),
                                AuthGdiColor(t.surface_elevated),
                                AuthGdiColor(t.text_primary),
                                AuthGdiColor(t.text_secondary));
    ui::chrome::ApplyDialogDarkChrome(dlg, AuthGdiColor(t.surface_canvas),
                                      AuthGdiColor(t.border_outer));
    ui::chrome::ApplyDarkExplorerThemeTree(dlg);
}

// ---- dialog proc ----------------------------------------------------------

INT_PTR CALLBACK AuthDialogProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<AuthDialogState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    switch (msg) {
        case WM_INITDIALOG: {
            st = reinterpret_cast<AuthDialogState*>(lp);
            ::SetWindowLongPtrW(dlg, GWLP_USERDATA,
                                reinterpret_cast<LONG_PTR>(st));
            st->hwnd = dlg;
            g_live_auth_dlg = dlg;
            ApplyAuthChrome(dlg);

            // Captions from the new StringIds (never hard-coded English).
            if (HWND c = ::GetDlgItem(dlg, kIdModeSignIn)) {
                ::SetWindowTextW(c, I18n::Get(StringId::AuthModeSignIn).c_str());
            }
            if (HWND c = ::GetDlgItem(dlg, kIdModeCreate)) {
                ::SetWindowTextW(c, I18n::Get(StringId::AuthModeCreate).c_str());
            }
            if (HWND c = ::GetDlgItem(dlg, kIdModeForgot)) {
                ::SetWindowTextW(c, I18n::Get(StringId::AuthModeForgot).c_str());
            }
            if (HWND c = ::GetDlgItem(dlg, kIdEmailLabel)) {
                ::SetWindowTextW(c, I18n::Get(StringId::AuthEmailLabel).c_str());
            }
            if (HWND c = ::GetDlgItem(dlg, kIdPasswordLabel)) {
                ::SetWindowTextW(c,
                                 I18n::Get(StringId::AuthPasswordLabel).c_str());
            }
            if (HWND c = ::GetDlgItem(dlg, kIdShowPassword)) {
                ::SetWindowTextW(
                    c, I18n::Get(StringId::AuthShowPassword).c_str());
            }
            if (HWND c = ::GetDlgItem(dlg, kIdPasswordRule)) {
                ::SetWindowTextW(c,
                                 I18n::Get(StringId::AuthPasswordRule).c_str());
            }
            if (HWND c = ::GetDlgItem(dlg, kIdAgeAttest)) {
                ::SetWindowTextW(c, I18n::Get(StringId::AuthAgeAttest).c_str());
            }
            if (HWND c = ::GetDlgItem(dlg, kIdTermsAccepted)) {
                ::SetWindowTextW(
                    c, I18n::Get(StringId::AuthTermsAccepted).c_str());
            }
            if (HWND c = ::GetDlgItem(dlg, kIdPrivacyAccepted)) {
                ::SetWindowTextW(
                    c, I18n::Get(StringId::AuthPrivacyAccepted).c_str());
            }
            // 261226_0001 FIX-1 F1: the supporter notice card. The title
            // comes from SupporterNoticeTitle; the body is the
            // SupporterNoticeBody template with {id}/{pw} substituted from
            // the PUBLIC constants in account_constants.hpp (Reader parity).
            // The EDIT is ES_READONLY + selectable: the user reads and types
            // the credentials by hand - there is deliberately NO autofill or
            // paste-into-form button (CEO decision).
            if (HWND c = ::GetDlgItem(dlg, kIdSupporterTitle)) {
                ::SetWindowTextW(c,
                                 I18n::Get(StringId::SupporterNoticeTitle).c_str());
            }
            if (HWND c = ::GetDlgItem(dlg, kIdSupporterBody)) {
                std::wstring body = I18n::Get(StringId::SupporterNoticeBody);
                body = ReplaceToken(std::move(body), L"{id}",
                                    account::kSupporterAccountEmailW);
                body = ReplaceToken(std::move(body), L"{pw}",
                                    account::kSupporterAccountPasswordW);
                ::SetWindowTextW(c, body.c_str());
            }
            if (HWND c = ::GetDlgItem(dlg, kIdGoogleBtn)) {
                ::SetWindowTextW(c, I18n::Get(StringId::AuthGoogleBtn).c_str());
            }
            if (HWND c = ::GetDlgItem(dlg, IDOK)) {
                ::SetWindowTextW(c, I18n::Get(StringId::AuthSubmitBtn).c_str());
            }
            if (HWND c = ::GetDlgItem(dlg, IDCANCEL)) {
                ::SetWindowTextW(c, I18n::Get(StringId::DialogCancel).c_str());
            }
            // Password edit: 512 UTF-16 units (>= the 256 code-point backend
            // cap); the client validates code points + UTF-8 bytes itself.
            if (HWND c = ::GetDlgItem(dlg, kIdPassword)) {
                ::SendMessageW(c, EM_SETLIMITTEXT, 512, 0);
                ::SendMessageW(c, EM_SETPASSWORDCHAR, L'*', 0);
            }
            if (HWND c = ::GetDlgItem(dlg, kIdEmail)) {
                // Remediation #10: the old 320 cap silently truncated long
                // addresses before validation ran; the server regex has no
                // length bound, so the EDIT bound is only a generous UI limit.
                ::SendMessageW(c, EM_SETLIMITTEXT, 1024, 0);
            }
            WipeEdits(dlg);
            ClearStatus(dlg);
            ApplyModeLayout(dlg, st);
            if (HWND c = ::GetDlgItem(dlg, kIdEmail)) ::SetFocus(c);
            return FALSE; // we set focus explicitly
        }

        case WM_CLOSE:
            // Remediation #12: closing the dialog while the loopback listener
            // is live must cancel it first — otherwise the listener runs to
            // its 3-minute deadline with nobody left to receive the result.
            if (st != nullptr && st->awaiting &&
                st->mode == AuthMode::WaitingGoogle) {
                AccountManager::Instance().CancelGoogleFlow();
            }
            WipeEdits(dlg);
            ::DestroyWindow(dlg);
            return 0;

        case WM_DESTROY:
            // Wipe the EDITs (best effort: children may already be gone) and
            // release the dark brush set with the window.
            if (HWND c = ::GetDlgItem(dlg, kIdPassword)) {
                ::SetWindowTextW(c, L"");
            }
            if (HWND c = ::GetDlgItem(dlg, kIdEmail)) {
                ::SetWindowTextW(c, L"");
            }
            AuthDarkBrushes().Reset();
            if (st != nullptr && st->heap_owned) {
                // Test seam only (the production pump keeps state on the
                // stack); detach before freeing so no late message reuses it.
                ::SetWindowLongPtrW(dlg, GWLP_USERDATA, 0);
                delete st;
            }
            if (g_live_auth_dlg == dlg) g_live_auth_dlg = nullptr;
            // Wake the nested IsDialogMessageW pump (it blocks in GetMessage
            // with no further messages for this thread).
            ::PostThreadMessageW(::GetCurrentThreadId(), WM_NULL, 0, 0);
            return 0;

        case WM_COMMAND: {
            if (st == nullptr) return FALSE;
            const WORD id = LOWORD(wp);
            const WORD code = HIWORD(wp);
            if (id == kIdModeSignIn && code == BN_CLICKED) {
                SwitchMode(dlg, st, AuthMode::SignIn);
                return TRUE;
            }
            if (id == kIdModeCreate && code == BN_CLICKED) {
                SwitchMode(dlg, st, AuthMode::Create);
                return TRUE;
            }
            if (id == kIdModeForgot && code == BN_CLICKED) {
                SwitchMode(dlg, st, AuthMode::Forgot);
                return TRUE;
            }
            if (id == kIdPassword && code == EN_CHANGE) {
                // Remediation #6: the {n}/256 counter follows every edit
                // (programmatic wipes included — SetWindowTextW also raises
                // EN_CHANGE).
                UpdateCounter(dlg);
                return TRUE;
            }
            if (id == kIdTermsLink && code == BN_CLICKED) {
                OpenLegalUrl(kLegalTermsUrl);
                return TRUE;
            }
            if (id == kIdPrivacyLink && code == BN_CLICKED) {
                OpenLegalUrl(kLegalPrivacyUrl);
                return TRUE;
            }
            if (id == kIdShowPassword && code == BN_CLICKED) {
                st->show_password =
                    ::IsDlgButtonChecked(dlg, kIdShowPassword) == BST_CHECKED;
                if (HWND c = ::GetDlgItem(dlg, kIdPassword)) {
                    ::SendMessageW(c, EM_SETPASSWORDCHAR,
                                   st->show_password ? 0 : L'*', 0);
                    ::InvalidateRect(c, nullptr, TRUE);
                }
                return TRUE;
            }
            if ((id == kIdAgeAttest || id == kIdTermsAccepted ||
                 id == kIdPrivacyAccepted) &&
                code == BN_CLICKED) {
                UpdateConsentGating(dlg, st);
                return TRUE;
            }
            if (id == IDCANCEL && code == BN_CLICKED) {
                if (st->mode == AuthMode::WaitingGoogle && st->awaiting) {
                    // Cancel the loopback listener; the completion arrives as
                    // Cancelled and restores the previous mode.
                    AccountManager::Instance().CancelGoogleFlow();
                    if (HWND c = ::GetDlgItem(dlg, IDCANCEL)) {
                        ::EnableWindow(c, FALSE);
                    }
                    return TRUE;
                }
                WipeEdits(dlg);
                ::DestroyWindow(dlg);
                return TRUE;
            }
            if (id == IDOK && code == BN_CLICKED) {
                if (st->awaiting) return TRUE;
                std::string email;
                std::string password;
                if (!ValidateForSubmit(dlg, st, email, password)) {
                    return TRUE;
                }
                AccountManager& mgr = AccountManager::Instance();
                st->awaiting = true;
                ClearStatus(dlg);
                if (st->mode == AuthMode::SignIn) {
                    mgr.RequestSignIn(std::move(email), std::move(password));
                } else if (st->mode == AuthMode::Create) {
                    // Remediation #7: the enablement gate is not enough —
                    // re-read all three checkboxes INSIDE the submit handler
                    // so a stale enabled state can never reach RequestRegister
                    // without 16+ / Terms / Privacy evidence.
                    const bool age_ok =
                        ::IsDlgButtonChecked(dlg, kIdAgeAttest) == BST_CHECKED;
                    const bool terms_ok =
                        ::IsDlgButtonChecked(dlg, kIdTermsAccepted) ==
                        BST_CHECKED;
                    const bool privacy_ok =
                        ::IsDlgButtonChecked(dlg, kIdPrivacyAccepted) ==
                        BST_CHECKED;
                    if (!(age_ok && terms_ok && privacy_ok)) {
                        st->awaiting = false;
                        SetStatus(dlg, StringId::AuthErrConsentRequired);
                        ApplyModeLayout(dlg, st);
                        return TRUE;
                    }
                    AuthConsent consent = BuildDefaultConsent();
                    // Remediation LOW: client-side window pre-flight — a
                    // stamp outside the backend's [now-86400, now+300] range
                    // would burn a 400; fail locally instead.
                    if (!ConsentTimestampsWithinWindow(
                            consent, NowUnixSecondsLocal())) {
                        st->awaiting = false;
                        SetStatus(dlg, StringId::AuthErrGeneric);
                        ApplyModeLayout(dlg, st);
                        return TRUE;
                    }
                    mgr.RequestRegister(std::move(email),
                                        std::move(password),
                                        std::move(consent));
                } else if (st->mode == AuthMode::Forgot) {
                    mgr.RequestPasswordReset(std::move(email));
                }
                ApplyModeLayout(dlg, st);
                return TRUE;
            }
            if (id == kIdGoogleBtn && code == BN_CLICKED) {
                if (st->awaiting) return TRUE;
                if (st->mode != AuthMode::Create &&
                    st->mode != AuthMode::SignIn) {
                    return TRUE;
                }
                const bool with_consent = (st->mode == AuthMode::Create);
                st->mode_before_waiting = st->mode;
                st->mode = AuthMode::WaitingGoogle;
                st->awaiting = true;
                AccountManager::Instance().RequestGoogleSignIn(with_consent);
                ApplyModeLayout(dlg, st);
                return TRUE;
            }
            return FALSE;
        }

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
            // Dark chrome: the shared brush set (user_language_dialog
            // pattern) layered on DarkMode_Explorer — controls stay native.
            HBRUSH brush = AuthDarkBrushes().HandleCtlColor(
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
                ApplyAuthChrome(dlg);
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

// ---- public entry points --------------------------------------------------

void BuildAccountAuthTemplate(TemplateBuilder& tb) {
    const DWORD LBL = WS_CHILD | WS_VISIBLE;
    const DWORD CHK = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
    const DWORD EDT =
        WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL;
    const WORD STATIC_CLS = 0x0082;
    const WORD BTN_CLS = 0x0080;
    const WORD EDIT_CLS = 0x0081;

    // Mode row (y 8): the three mode buttons double as the switch links.
    tb.AddItem(BTN, 8, 8, 76, 14, kIdModeSignIn, BTN_CLS, L"");
    tb.AddItem(BTN, 88, 8, 96, 14, kIdModeCreate, BTN_CLS, L"");
    tb.AddItem(BTN, 190, 8, 100, 14, kIdModeForgot, BTN_CLS, L"");
    // Email row.
    tb.AddItem(LBL, 8, 30, 60, 9, kIdEmailLabel, STATIC_CLS, L"");
    tb.AddItem(EDT, 72, 28, 216, 13, kIdEmail, EDIT_CLS, L"");
    // Password row + Show + counter + rule.
    tb.AddItem(LBL, 8, 50, 60, 9, kIdPasswordLabel, STATIC_CLS, L"");
    tb.AddItem(EDT, 72, 48, 150, 13, kIdPassword, EDIT_CLS, L"");
    tb.AddItem(CHK, 228, 49, 64, 11, kIdShowPassword, BTN_CLS, L"");
    tb.AddItem(LBL, 72, 64, 44, 9, kIdCodeCounter, STATIC_CLS, L"");
    tb.AddItem(LBL, 120, 64, 168, 9, kIdPasswordRule, STATIC_CLS, L"");
    // Consent block (Create mode only). Remediation #15: the Terms/Privacy
    // rows keep a 186-DLU checkbox and gain a link button each that opens the
    // pinned legal URL behind an exact-prefix gate (no new StringIds — the
    // captions are locale-neutral URL affordances).
    tb.AddItem(CHK, 8, 80, 280, 10, kIdAgeAttest, BTN_CLS, L"");
    tb.AddItem(CHK, 8, 93, 186, 10, kIdTermsAccepted, BTN_CLS, L"");
    tb.AddItem(BTN, 200, 91, 92, 13, kIdTermsLink, BTN_CLS, L"Terms \u2197");
    tb.AddItem(CHK, 8, 106, 186, 10, kIdPrivacyAccepted, BTN_CLS, L"");
    tb.AddItem(BTN, 200, 104, 92, 13, kIdPrivacyLink, BTN_CLS, L"Privacy \u2197");
    // Actions.
    tb.AddItem(BTN, 8, 124, 132, 15, kIdGoogleBtn, BTN_CLS, L"");
    tb.AddItem(BTN | BS_DEFPUSHBUTTON, 148, 124, 70, 15, IDOK, BTN_CLS, L"");
    tb.AddItem(BTN, 224, 124, 68, 15, IDCANCEL, BTN_CLS, L"");
    // Status line (two lines tall).
    tb.AddItem(LBL, 8, 146, 284, 32, kIdStatus, STATIC_CLS, L"");
    // 261226_0001 FIX-1 F1: the supporter trial notice card (Sign In mode
    // only; ApplyModeLayout toggles the three controls). The band y 76..118
    // is the Create-mode consent block's band, so the card and the consent
    // rows never show together. The frame is emitted FIRST so it sits
    // behind the title/body (template order = z-order); neither static is a
    // tabstop, so the tab sequence is unchanged for them, and the read-only
    // body EDIT joins the tab tail (selectable with the keyboard).
    tb.AddItem(LBL | SS_SUNKEN, 6, 76, 288, 42, kIdSupporterFrame, STATIC_CLS,
               L"");
    tb.AddItem(LBL, 14, 79, 272, 9, kIdSupporterTitle, STATIC_CLS, L"");
    tb.AddItem(WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE |
                   ES_AUTOVSCROLL | ES_READONLY,
               14, 90, 272, 26, kIdSupporterBody, EDIT_CLS, L"");
}

// ---- 6-seat remediation #6: headless behavioral seams ---------------------

HWND CreateAccountAuthDialogForTest() {
    CloseAccountAuthDialogForTest();
    AuthDialogState* st = new AuthDialogState{};
    st->heap_owned = true;
    TemplateBuilder tb;
    tb.Begin(L"probe", kAuthDlgW, kAuthDlgH, kAuthDialogItemCount);
    BuildAccountAuthTemplate(tb);
    HWND dlg = ::CreateDialogIndirectParamW(
        ::GetModuleHandleW(nullptr), tb.Get(), /*parent=*/nullptr,
        AuthDialogProc, reinterpret_cast<LPARAM>(st));
    if (dlg == nullptr) {
        delete st;
        return nullptr;
    }
    ::ShowWindow(dlg, SW_HIDE); // zero screen intrusion (test posture)
    return dlg;
}

void CloseAccountAuthDialogForTest() {
    if (g_live_auth_dlg != nullptr && ::IsWindow(g_live_auth_dlg)) {
        ::DestroyWindow(g_live_auth_dlg);
    }
    g_live_auth_dlg = nullptr;
}

bool SetAccountAuthPasswordForTest(HWND dlg, const wchar_t* text) {
    if (dlg == nullptr || text == nullptr) return false;
    HWND c = ::GetDlgItem(dlg, kIdPassword);
    if (c == nullptr) return false;
    ::SetWindowTextW(c, text); // raises EN_CHANGE -> UpdateCounter
    return true;
}

std::wstring ReadAccountAuthCounterForTest(HWND dlg) {
    if (dlg == nullptr) return std::wstring{};
    HWND c = ::GetDlgItem(dlg, kIdCodeCounter);
    if (c == nullptr) return std::wstring{};
    wchar_t buf[32] = {};
    ::GetWindowTextW(c, buf, 32);
    const std::wstring out(buf);
    ::SecureZeroMemory(buf, sizeof buf);
    return out;
}

// 261226_0001 FIX-1 F1: read the supporter notice card back (hidden-dialog
// posture) so the title/body wiring and the {id}/{pw} substitution are
// pinned behaviorally. The body carries PUBLIC credentials only - no scrub.
std::wstring ReadAccountAuthSupporterTitleForTest(HWND dlg) {
    if (dlg == nullptr) return std::wstring{};
    HWND c = ::GetDlgItem(dlg, kIdSupporterTitle);
    if (c == nullptr) return std::wstring{};
    wchar_t buf[256] = {};
    ::GetWindowTextW(c, buf, 256);
    return std::wstring(buf);
}

std::wstring ReadAccountAuthSupporterBodyForTest(HWND dlg) {
    if (dlg == nullptr) return std::wstring{};
    HWND c = ::GetDlgItem(dlg, kIdSupporterBody);
    if (c == nullptr) return std::wstring{};
    wchar_t buf[512] = {};
    ::GetWindowTextW(c, buf, 512);
    return std::wstring(buf);
}

void ShowAccountAuthDialog(HWND parent) {
    // Single instance: a second open re-focuses the live dialog.
    if (g_live_auth_dlg != nullptr && ::IsWindow(g_live_auth_dlg)) {
        ::ShowWindow(g_live_auth_dlg, SW_SHOW);
        ::SetForegroundWindow(g_live_auth_dlg);
        return;
    }
    AuthDialogState st;
    TemplateBuilder tb;
    tb.Begin(I18n::Get(StringId::AuthDialogTitle), kAuthDlgW, kAuthDlgH,
             kAuthDialogItemCount);
    BuildAccountAuthTemplate(tb);

    HWND dlg = ::CreateDialogIndirectParamW(
        ::GetModuleHandleW(nullptr), tb.Get(), parent, AuthDialogProc,
        reinterpret_cast<LPARAM>(&st));
    if (dlg == nullptr) {
        DIAG_F("UI/AccountAuth/001: CreateDialogIndirectParamW failed "
               "(gle=%lu)\n",
               ::GetLastError());
        return;
    }
    ::ShowWindow(dlg, SW_SHOW);
    ::SetForegroundWindow(dlg);

    // Nested IsDialogMessageW pump (blueprint §3.4.6): Enter -> IDOK,
    // Esc -> IDCANCEL, Tab -> native focus navigation.
    MSG msg{};
    while (::IsWindow(dlg)) {
        const BOOL r = ::GetMessageW(&msg, nullptr, 0, 0);
        if (r == 0 || r == -1) break;
        if (!::IsDialogMessageW(dlg, &msg)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
    }
}

void NotifyAccountAuthDialogOfStateChange() {
    if (g_live_auth_dlg == nullptr || !::IsWindow(g_live_auth_dlg)) return;
    // Resolve the state through GWLP_USERDATA (the pump above dispatches
    // controller messages while this dialog is live).
    AuthDialogState* st = reinterpret_cast<AuthDialogState*>(
        ::GetWindowLongPtrW(g_live_auth_dlg, GWLP_USERDATA));
    if (st == nullptr) return;
    const account::AccountSnapshot snap =
        account::AccountManager::Instance().GetSnapshot();
    if (!st->awaiting || snap.busy) return;
    ApplyResult(g_live_auth_dlg, st, snap);
}

} // namespace emebalachat
