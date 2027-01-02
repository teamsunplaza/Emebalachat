#include "user_language_dialog.hpp"

#include "diag_logger.hpp"  // 270102 E4-A: canonical Emebala_common header
#include "../i18n.hpp"
#include "unicode_utils.hpp"  // 270102 E4-A: canonical Emebala_common header
#include "dialog_chrome_kit.hpp" // 261227 4D: shared secondary-dialog chrome
#include "dpi.hpp"               // 261227 4D: monitor work-area clamp
#include "theme.hpp"             // 261128_0001: active theme tokens
#include "window_chrome.hpp"     // 261128_0001: legacy brush holder retained for pins

#include <array>
#include <string>
#include <utility>

// 261228 FINAL-P1-15 (cue banners): EM_SETCUEBANNER (0x1501, ECM_FIRST + 1)
// ships in the Vista+ SDK headers; the same defensive define the OpenAI
// settings dialog and the language search palette carry keeps the sends below
// independent of the SDK version.
#ifndef EM_SETCUEBANNER
#define EM_SETCUEBANNER 0x1501
#endif

namespace emebalachat {
namespace user_language_dialog {

// ---- SECTION A: the pure fold -------------------------------------------

std::wstring SubstituteNameTokenOnce(std::wstring_view template_text,
                                     std::wstring_view value) {
    // The repo-wide "{n}" convention, one token, one swap (i18n has no format
    // layer: CountPhrase in language_search_palette.cpp is the same three
    // lines). A SECOND token is deliberately left alone, so "replaced exactly
    // once" is a property of this helper and a locale drift cannot amplify the
    // typed name through the message.
    std::wstring text(template_text);
    const std::wstring token = L"{n}";
    const std::size_t at = text.find(token);
    if (at == std::wstring::npos) {
        return text;
    }
    text.replace(at, token.size(), value);
    return text;
}

UserLanguageCandidate DeriveUserLanguageCandidate(
    std::string_view native_name,
    std::string_view english_name,
    const std::vector<UserLanguage>& existing,
    LocaleLanguageSource locale_source) {
    UserLanguageCandidate candidate;
    // ONE pass through the PUBLIC build choke point. MakeUserLanguage applies
    // the storage cleaning (PR9-03 sanitizer strip + PR10-08 invisible set +
    // ASCII trim + byte cap) to both typed fields, resolves the D5 code
    // (alias matrix -> injected locale names -> ""), back-fills the English
    // name when the code resolved and the user left it empty (PR9-07), and
    // infers the script with its resolved-code fallback. The dialog renders
    // that result and re-implements NONE of it - in particular it never
    // restates the strip set (the sanitizer itself is an anonymous-namespace
    // helper in config.cpp, so the builder is the public way to reach it).
    const UserLanguage built = MakeUserLanguage(native_name, english_name, locale_source);
    candidate.native_name = built.native_name;
    candidate.english_name = built.english_name;
    candidate.code = built.code;
    candidate.script_mask = built.script_mask;
    candidate.script_token = UserLanguageScriptToken(built.script_mask);
    candidate.name_present = !candidate.native_name.empty();
    // The notice explains a TYPED name that resolved to no code; an untouched
    // form must not open with it (thin-air refusal).
    candidate.no_code = candidate.name_present && candidate.code.empty();
    // The same fold the mutator applies inside its lock (PR9-11), on the same
    // cleaned spellings, so the inline message never disagrees with the verb.
    candidate.verdict =
        ValidateUserLanguageName(built.native_name, built.english_name, existing);
    return candidate;
}

UserLanguageCandidate DeriveUserLanguageCandidate(
    std::string_view native_name,
    std::string_view english_name,
    const std::vector<UserLanguage>& existing) {
    return DeriveUserLanguageCandidate(native_name, english_name, existing,
                                       &EnumerateSystemLocaleLanguages);
}

UserLanguageRefusal BuildUserLanguageNameRefusal(UserLanguageNameVerdict verdict,
                                                 std::string_view cleaned_native_name) {
    UserLanguageRefusal refusal;
    if (verdict == UserLanguageNameVerdict::Accepted) {
        return refusal; // nothing to say
    }
    refusal.refuse = true;
    // The landed copy carries the name as "{n}" ("{n}" is already a language
    // name. Enter a different name.). The VALUE is the cleaned form, never the
    // raw typed bytes: a bidi override smuggled into the field must not be able
    // to reorder the line that tells the user it was refused (PR9-03's recorded
    // render-time obligation; the storage strip already removed it, the message
    // renders that same form).
    refusal.message = SubstituteNameTokenOnce(I18n::Get(StringId::UserLangNameReserved),
                                              ToUtf16(cleaned_native_name));
    return refusal;
}

UserLanguageAddDisposition FoldUserLanguageAddResult(UserLanguageWriteResult result) {
    UserLanguageAddDisposition plan;
    switch (result) {
    case UserLanguageWriteResult::Applied:
        // The ONLY closing path: the locked mutator stored the entry, so the
        // dialog may report kAdded.
        plan.outcome = UserLanguageDialogOutcome::kAdded;
        plan.close_dialog = true;
        plan.block = UserLanguageAddBlock::None;
        break;
    case UserLanguageWriteResult::RejectedEmptyName:
        plan.block = UserLanguageAddBlock::EmptyName;
        break;
    case UserLanguageWriteResult::RejectedReservedName:
        plan.block = UserLanguageAddBlock::NameTaken;
        plan.name_verdict = UserLanguageNameVerdict::Reserved;
        break;
    case UserLanguageWriteResult::RejectedDuplicateName:
        plan.block = UserLanguageAddBlock::NameTaken;
        plan.name_verdict = UserLanguageNameVerdict::Duplicate;
        break;
    case UserLanguageWriteResult::RejectedCapacity:
        plan.block = UserLanguageAddBlock::Capacity;
        break;
    case UserLanguageWriteResult::RefusedForwardCompatCarrier:
        plan.block = UserLanguageAddBlock::ForwardCompatStored;
        break;
    default:
        // RejectedNotFound / RejectedMissingProbeKey / RejectedInvalidStatus
        // belong to the probe verbs and can never come back from the add verb;
        // if one ever did, the dialog stays open with no message rather than
        // claiming a success it did not get.
        plan.block = UserLanguageAddBlock::EmptyName;
        break;
    }
    return plan;
}

// ---- SECTION B: the window ----------------------------------------------

namespace {

// The D5 stage-2 data source is a stateless function pointer, so the dialog
// caches the enumeration ONCE per dialog run instead of re-enumerating every
// installed locale on each keystroke (EnumSystemLocalesEx + GetLocaleInfoEx x
// ~90 locales per character would stutter an IME composition). The dialog is
// modal, so there is at most one instance on the GUI thread at a time; the
// closing bounce to the live enumeration (an empty cache) keeps a failed
// enumeration harmless - the ladder then simply has no stage 2.
std::vector<LocaleLanguageName> g_locale_languages;

std::vector<LocaleLanguageName> CachedLocaleLanguages() { return g_locale_languages; }

struct UserLanguageDialogState {
    AppConfig* config = nullptr;
    bool added = false;
    HFONT original_font = nullptr; // 261227 4D: borrowed template font
    HFONT dialog_font = nullptr;   // 261227 4D: DPI-owned font
    UINT creation_dpi = 96;        // 261227 FR-W4-3: stable font scale base
    UINT dpi = 96;                 // 261227 4D: previous layout DPI
};

std::wstring GetCtrlText(HWND dlg, int id) {
    HWND c = ::GetDlgItem(dlg, id);
    if (!c) return {};
    const int len = ::GetWindowTextLengthW(c);
    std::wstring s(static_cast<std::size_t>(len) + 1, L'\0');
    ::GetWindowTextW(c, s.data(), len + 1);
    s.resize(static_cast<std::size_t>(len));
    return s;
}

void SetCtrlText(HWND dlg, int id, std::wstring_view text) {
    if (HWND c = ::GetDlgItem(dlg, id)) {
        const std::wstring value(text);
        ::SetWindowTextW(c, value.c_str());
    }
}

// 261227 4D: P2-10 inline explanations. The shared i18n table has no capacity
// or newer-schema carrier copy yet, so these two states keep a Korean/English
// local fallback until the Wave-5 i18n pass promotes them to StringIds.
std::wstring UldLocalized(const wchar_t* korean, const wchar_t* english) {
    return I18n::GetCurrentLocale() == UiLocale::Korean ? korean : english;
}

std::wstring UldAddBlockMessage(UserLanguageAddBlock block) {
    switch (block) {
    case UserLanguageAddBlock::Capacity:
        return SubstituteNameTokenOnce(
            UldLocalized(L"내 언어는 최대 {n}개까지 저장할 수 있습니다. 사용하지 않는 언어를 관리에서 삭제하세요.",
                         L"You can store up to {n} custom languages. Remove an unused language in Manage my languages."),
            std::to_wstring(kMaxUserLanguages));
    case UserLanguageAddBlock::ForwardCompatStored:
        return UldLocalized(
            L"이 언어 목록은 더 새 버전에서 저장된 형식입니다. 기존 데이터를 보호하기 위해 현재 버전에서는 추가할 수 없습니다.",
            L"This language list was saved by a newer version. Adding is disabled to protect the existing data.");
    case UserLanguageAddBlock::EmptyName:
        return UldLocalized(L"원어 이름을 입력하세요.", L"Enter a native name.");
    default:
        return {};
    }
}

// Recomputes the derived rows from the two EDITs. Runs on every EN_CHANGE, so
// the code/script rows and the inline verdict track the typing live (D5: the
// user never needs to know a code). The typed text is NEVER logged - it is user
// content (language_search_palette.cpp:296-303 precedent) - and every value
// written back is the CLEANED form, so a bidi control typed into the field
// cannot reorder a derived row.
void RefreshDerived(HWND dlg, UserLanguageDialogState* st) {
    const std::string native_utf8 = ToUtf8(GetCtrlText(dlg, kIdNativeEdit));
    const std::string english_utf8 = ToUtf8(GetCtrlText(dlg, kIdEnglishEdit));
    const UserLanguageCandidate candidate =
        DeriveUserLanguageCandidate(native_utf8, english_utf8, st->config->user_languages,
                                    &CachedLocaleLanguages);

    SetCtrlText(dlg, kIdCodeValue, ToUtf16(candidate.code));
    // The script row names the mask the entry would carry; a blank form shows
    // nothing rather than a "not detected" verdict on an empty field.
    if (!candidate.name_present) {
        SetCtrlText(dlg, kIdScriptValue, L"");
    } else if (candidate.script_token.empty()) {
        SetCtrlText(dlg, kIdScriptValue, I18n::Get(StringId::UserLangScriptNone));
    } else {
        SetCtrlText(dlg, kIdScriptValue, ToUtf16(candidate.script_token));
    }

    // 261227 4D: blocked writes explain themselves before the user presses Add.
    UserLanguageAddBlock blocked = UserLanguageAddBlock::None;
    if (st->config->HasUserLanguagesForwardCompatCarrier()) {
        blocked = UserLanguageAddBlock::ForwardCompatStored;
    } else if (st->config->user_languages.size() >= kMaxUserLanguages) {
        blocked = UserLanguageAddBlock::Capacity;
    }

    std::wstring notice;
    if (blocked == UserLanguageAddBlock::None) {
        if (!candidate.name_present) {
            notice = I18n::Get(StringId::SettingsUserLangEmpty);
        } else if (candidate.no_code) {
            notice = I18n::Get(StringId::UserLangNoCodeNotice);
        } else if (st->config->engine_type == "auto") {
            notice = I18n::Get(StringId::LanguageSearchAutoChip);
        } else if (st->config->engine_type == "local") {
            notice = UldLocalized(
                L"내장 로컬 엔진은 사용자 언어를 자동으로 시험하지 않습니다. 번역 결과로 지원 여부를 확인하세요.",
                L"The built-in local engine does not probe custom languages automatically. Check support in the translation result.");
        }
    }
    SetCtrlText(dlg, kIdNoCodeNotice, notice);

    // A keystroke retires the previous write verdict, while a live duplicate or
    // reserved-name verdict appears immediately instead of after a modal loop.
    std::wstring refusal = UldAddBlockMessage(blocked);
    if (blocked == UserLanguageAddBlock::None && candidate.name_present &&
        candidate.verdict != UserLanguageNameVerdict::Accepted) {
        refusal = BuildUserLanguageNameRefusal(candidate.verdict, candidate.native_name).message;
    }
    SetCtrlText(dlg, kIdRefusal, refusal);
    if (HWND add = ::GetDlgItem(dlg, kIdAdd)) {
        ::EnableWindow(add, candidate.name_present && blocked == UserLanguageAddBlock::None
                                ? TRUE
                                : FALSE);
    }
}

// ---- 261227 4D: shared chrome plus dialog-local status and DPI layout -------
COLORREF UldGdiColor(UINT32 rgb) {
    return static_cast<COLORREF>(((rgb & 0xFF0000) >> 16) |
                                 (rgb & 0x00FF00) |
                                 ((rgb & 0x0000FF) << 16));
}

ui::chrome::DarkDialogBrushes& UldDarkBrushes() {
    static ui::chrome::DarkDialogBrushes brushes;
    return brushes;
}

BOOL CALLBACK UldApplyFontProc(HWND child, LPARAM font) {
    ::SendMessageW(child, WM_SETFONT, font, TRUE);
    return TRUE;
}

void UldApplyFont(HWND dlg, HFONT font) {
    if (font != nullptr) ::EnumChildWindows(dlg, UldApplyFontProc,
                                            reinterpret_cast<LPARAM>(font));
}

// 261227 FR-W4-3: MapDialogRect reads the shell font, so replace that font as
// well as the child faces. Always scale from the borrowed creation face.
void UldRefreshDialogFont(HWND dlg, UserLanguageDialogState* st, UINT dpi) {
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
    UldApplyFont(dlg, scaled);
    ::SetWindowPos(dlg, nullptr, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                       SWP_FRAMECHANGED);
    if (previous != nullptr) ::DeleteObject(previous);
}

void UldClampToMonitor(HWND dlg) {
    RECT rc{};
    if (::GetWindowRect(dlg, &rc) == FALSE) return;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    const HMONITOR monitor = ::MonitorFromWindow(dlg, MONITOR_DEFAULTTONEAREST);
    if (monitor == nullptr || ::GetMonitorInfoW(monitor, &mi) == FALSE) return;
    const POINT origin = ui::ClampWindowOrigin(rc.left, rc.top, rc.right - rc.left,
                                               rc.bottom - rc.top, 0, mi.rcWork);
    if (origin.x != rc.left || origin.y != rc.top) {
        ::SetWindowPos(dlg, nullptr, origin.x, origin.y, 0, 0,
                       SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
    }
}

void UldLayoutControls(HWND dlg, UINT dpi) {
    struct Row {
        int id;
        short x;
        short y;
        short cx;
        short cy;
    };
    // 261227 4D: one DLU source of truth for creation and DPI relayout. The
    // footer ends at 252 DLU, matching the full-width fields above it (P3-05).
    static constexpr Row kRows[] = {
        {kIdNativeLabel, 8, 6, 244, 9},    {kIdNativeEdit, 8, 19, 244, 12},
        {kIdEnglishLabel, 8, 35, 244, 9},  {kIdEnglishEdit, 8, 48, 244, 12},
        {kIdCodeLabel, 8, 64, 116, 9},     {kIdCodeValue, 128, 64, 124, 9},
        {kIdScriptLabel, 8, 78, 116, 9},   {kIdScriptValue, 128, 78, 124, 9},
        {kIdNoCodeNotice, 8, 92, 244, 26}, {kIdRefusal, 8, 120, 244, 20},
        {kIdAdd, 108, 146, 64, 14},        {IDCANCEL, 188, 146, 64, 14},
    };
    for (const Row& row : kRows) {
        if (HWND child = ::GetDlgItem(dlg, row.id)) {
            RECT rc{row.x, row.y, row.x + row.cx, row.y + row.cy};
            if (::MapDialogRect(dlg, &rc) != FALSE) {
                ::SetWindowPos(child, nullptr, rc.left, rc.top, rc.right - rc.left,
                               rc.bottom - rc.top, SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
    }
    const int margin = ui::dialogchrome::ScaleDip(6, dpi);
    for (int id : {kIdNativeEdit, kIdEnglishEdit}) {
        if (HWND edit = ::GetDlgItem(dlg, id)) {
            ::SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                           MAKELONG(margin, margin));
        }
    }
}

void UldRelayout(HWND dlg, int cx, int cy, UINT dpi) {
    (void)cx;
    (void)cy;
    auto* st = reinterpret_cast<UserLanguageDialogState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    if (st == nullptr) return;
    UldRefreshDialogFont(dlg, st, dpi);
    UldLayoutControls(dlg, dpi);
    UldClampToMonitor(dlg);
}

void UldPaintStatus(HWND hwnd, HDC dc) {
    if (dc == nullptr) return;
    using namespace ui::dialogchrome;
    DialogChromeState& state = EnsureState(hwnd);
    if (!state.resources.Acquire(state.tokens, state.dpi)) return;
    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    ChromePaint paint;
    paint.hwnd = hwnd;
    paint.dc = dc;
    paint.res = &state.resources;
    paint.state = &state;
    paint.t = &state.tokens;
    paint.dpi = state.dpi;
    paint.client = rc;
    paint.FillRectRgb(rc, state.plate_rgb);

    wchar_t text[2048] = {};
    ::GetWindowTextW(hwnd, text, 2047);
    if (text[0] == L'\0') return;
    const int id = ::GetDlgCtrlID(hwnd);
    if (id == kIdCodeValue || id == kIdScriptValue) {
        const StatusPillKind kind =
            id == kIdCodeValue ? StatusPillKind::Ready : StatusPillKind::Neutral;
        DrawStatusPill(dc, rc, kind, text, state.tokens, state.dpi);
        return;
    }

    const StatusPillKind kind = id == kIdRefusal ? StatusPillKind::Danger
                                                 : StatusPillKind::Warning;
    const StatusPillColors colors = StatusPillPalette(kind, state.tokens);
    const int radius = ScaleDip(DialogControlRadiusDip(state.tokens), state.dpi);
    paint.BeginDraw();
    paint.FillRound(rc, radius, colors.fill);
    paint.StrokeRound(rc, radius, colors.stroke, 1);
    paint.EndDraw();

    HGDIOBJ old_font = ::SelectObject(dc, state.resources.ui_font());
    const COLORREF old_ink = ::SetTextColor(dc, ui::GdiOf(colors.ink));
    const int old_mode = ::SetBkMode(dc, TRANSPARENT);
    const int pad = ScaleDip(8, state.dpi);
    RECT box = rc;
    ::InflateRect(&box, -pad, -ScaleDip(2, state.dpi));
    ::DrawTextW(dc, text, -1, &box,
                DT_WORDBREAK | DT_VCENTER | DT_NOPREFIX |
                    (IsRtl(hwnd) ? DT_RIGHT | DT_RTLREADING : DT_LEFT));
    ::SetBkMode(dc, old_mode);
    ::SetTextColor(dc, old_ink);
    if (old_font != nullptr) ::SelectObject(dc, old_font);
}

LRESULT CALLBACK UldStatusProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                               UINT_PTR sub, DWORD_PTR /*ref*/) {
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, UldStatusProc, sub);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    // 261227 4D: High Contrast always delegates before any custom paint.
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    switch (msg) {
    case WM_ERASEBKGND:
        UldPaintStatus(hwnd, reinterpret_cast<HDC>(wp));
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = ::BeginPaint(hwnd, &ps);
        UldPaintStatus(hwnd, dc);
        ::EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_PRINTCLIENT:
        UldPaintStatus(hwnd, reinterpret_cast<HDC>(wp));
        return 0;
    default:
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
}

void ApplyUldChrome(HWND dlg) {
    if (ui::chrome::ShouldUseSystemHighContrastColors()) return;
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    UldDarkBrushes().SetColors(UldGdiColor(t.surface_canvas),
                               UldGdiColor(t.surface_elevated),
                               UldGdiColor(t.text_primary),
                               UldGdiColor(t.text_secondary));
    ui::chrome::ApplyDialogDarkChrome(dlg, UldGdiColor(t.surface_canvas),
                                      UldGdiColor(t.border_outer));
    ui::chrome::ApplyDarkExplorerThemeTree(dlg);
    if (!ui::dialogchrome::ApplyDialogChrome(dlg, t, t.chrome.dwm_corner_preference)) {
        return;
    }
    ui::dialogchrome::SubclassPushButton(::GetDlgItem(dlg, kIdAdd),
                                         ui::dialogchrome::PushKind::Primary);
    ui::dialogchrome::SubclassPushButton(::GetDlgItem(dlg, IDCANCEL),
                                         ui::dialogchrome::PushKind::Normal);
    ui::dialogchrome::SubclassEditFrame(::GetDlgItem(dlg, kIdNativeEdit));
    ui::dialogchrome::SubclassEditFrame(::GetDlgItem(dlg, kIdEnglishEdit));
    for (int id : {kIdCodeValue, kIdScriptValue, kIdNoCodeNotice, kIdRefusal}) {
        ::SetWindowSubclass(::GetDlgItem(dlg, id), UldStatusProc, 0x4C44, 0);
    }
    ui::dialogchrome::SetDialogRelayoutHook(dlg, UldRelayout);
}

INT_PTR CALLBACK UserLanguageDialogProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<UserLanguageDialogState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    switch (msg) {
    case WM_INITDIALOG: {
        st = reinterpret_cast<UserLanguageDialogState*>(lp);
        ::SetWindowLongPtrW(dlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        // Control-creation verification (the openai/engine-host dialogs' REQ-047
        // D3 contract): the template is proven by the unit byte-walk, but a
        // control that failed to materialize must be separable from a logic
        // bug in a support log.
        if (!::GetDlgItem(dlg, kIdNativeEdit)) {
            DIAG_F("UI/UserLanguageDialog/001: native-name edit missing after dialog init\n");
        }
        if (!::GetDlgItem(dlg, kIdCodeValue) || !::GetDlgItem(dlg, kIdScriptValue)) {
            DIAG_F("UI/UserLanguageDialog/002: derived rows missing after dialog init\n");
        }
        // 261228 FINAL-P1-15: gray placeholder hints on both single-line edits
        // while they are empty (the REQ-050 EM_SETCUEBANNER idiom the OpenAI
        // settings dialog uses). The i18n table has no dedicated cue string for
        // this dialog, so the labels already shown above each field stand in.
        if (HWND native_edit = ::GetDlgItem(dlg, kIdNativeEdit)) {
            ::SendMessageW(native_edit, EM_SETCUEBANNER, TRUE,
                           reinterpret_cast<LPARAM>(
                               I18n::Get(StringId::UserLangNativeNameLabel).c_str()));
        }
        if (HWND english_edit = ::GetDlgItem(dlg, kIdEnglishEdit)) {
            ::SendMessageW(english_edit, EM_SETCUEBANNER, TRUE,
                           reinterpret_cast<LPARAM>(
                               I18n::Get(StringId::UserLangEnglishNameLabel).c_str()));
        }
        g_locale_languages = EnumerateSystemLocaleLanguages();
        // 261227 FR-W4-3: own the shell font from creation so DLU mapping and
        // every native child share the same DPI scale.
        st->creation_dpi = ui::dialogchrome::DpiOfWindow(dlg);
        st->dpi = st->creation_dpi;
        UldRefreshDialogFont(dlg, st, st->dpi);
        RefreshDerived(dlg, st);
        // PR9-12 carrier rule (config.hpp: "a GUI writer consults this to
        // warn/refuse BEFORE offering an edit affordance"): while a
        // newer-schema block is preserved verbatim, any in-memory edit would be
        // DISCARDED on save, so the dialog opens read-only instead of letting
        // the user type a language that would vanish.
        if (st->config->HasUserLanguagesForwardCompatCarrier()) {
            if (HWND add = ::GetDlgItem(dlg, kIdAdd)) {
                ::EnableWindow(add, FALSE);
            }
            if (HWND native_edit = ::GetDlgItem(dlg, kIdNativeEdit)) {
                ::EnableWindow(native_edit, FALSE);
            }
            if (HWND english_edit = ::GetDlgItem(dlg, kIdEnglishEdit)) {
                ::EnableWindow(english_edit, FALSE);
            }
            DIAG_F("UI/UserLanguageDialog/003: forward-compat carrier armed; add disabled\n");
        }
        ::SetFocus(::GetDlgItem(dlg, kIdNativeEdit));
        // 261227 4D: apply the shared kit after all control state is final and
        // before the first paint, then clamp the completed frame to its monitor.
        if (!ui::chrome::ShouldUseSystemHighContrastColors()) {
            ApplyUldChrome(dlg);
            UldClampToMonitor(dlg);
        }
        return FALSE; // focus set explicitly
    }
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        // 261227 4D: High Contrast keeps the system brush and text colors.
        if (ui::chrome::ShouldUseSystemHighContrastColors()) return FALSE;
        // 261128_0001 (remaining-dialog chrome): the shared dark brush set
        // layered on DarkMode_Explorer. The controls stay native.
        HBRUSH brush =
            UldDarkBrushes().HandleCtlColor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        if (brush == nullptr) {
            return FALSE;
        }
        return reinterpret_cast<INT_PTR>(brush);
    }
    case WM_DPICHANGED: {
        // 261227 FR-W4-3: the kit hook is the normal single entry. High
        // Contrast skips that subclass, so run the same font/layout path here.
        const UINT dpi = HIWORD(wp);
        const auto kit = ui::dialogchrome::StateMap().find(dlg);
        if (ui::chrome::ShouldUseSystemHighContrastColors() ||
            kit == ui::dialogchrome::StateMap().end() || !kit->second.installed) {
            if (st != nullptr) {
                RECT rc{};
                ::GetClientRect(dlg, &rc);
                if (ui::dialogchrome::RelayoutMap().find(dlg) ==
                    ui::dialogchrome::RelayoutMap().end()) {
                    UldRelayout(dlg, static_cast<int>(rc.right),
                                static_cast<int>(rc.bottom), dpi);
                } else {
                    ui::dialogchrome::RunRelayoutHook(
                        dlg, static_cast<int>(rc.right), static_cast<int>(rc.bottom), dpi);
                }
            }
        }
        // 261227 FR-W4-3 F3: clamping is required even when chrome is skipped.
        UldClampToMonitor(dlg);
        return FALSE;
    }
    case WM_DESTROY:
        // 261128_0001 (remaining-dialog chrome): release the dark brush set
        // with the window (independent holder: this dialog nests under the
        // manager and its reset must never touch another surface's brushes).
        UldDarkBrushes().Reset();
        // 261227 4D: restore the borrowed face before releasing our owned font.
        if (st != nullptr) {
            if (st->original_font != nullptr) {
                ::SendMessageW(dlg, WM_SETFONT,
                               reinterpret_cast<WPARAM>(st->original_font), FALSE);
            }
            UldApplyFont(dlg, st->original_font);
            if (st->dialog_font != nullptr) ::DeleteObject(st->dialog_font);
            st->dialog_font = nullptr;
            ui::dialogchrome::SetDialogRelayoutHook(dlg, nullptr);
        }
        return FALSE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case kIdNativeEdit:
        case kIdEnglishEdit:
            if (HIWORD(wp) == EN_CHANGE) {
                RefreshDerived(dlg, st);
                return TRUE;
            }
            return FALSE;
        case kIdAdd: {
            const std::string native_utf8 = ToUtf8(GetCtrlText(dlg, kIdNativeEdit));
            const std::string english_utf8 = ToUtf8(GetCtrlText(dlg, kIdEnglishEdit));
            // The entry is built through the public choke point (cleaned,
            // resolved, scripted) and handed to the LOCKED mutator, which
            // re-validates inside the lock: the mutator, not this dialog, is
            // the authority on whether the entry may exist.
            const UserLanguage entry =
                MakeUserLanguage(native_utf8, english_utf8, &CachedLocaleLanguages);
            const UserLanguageWriteResult result = st->config->AddUserLanguage(entry);
            const UserLanguageAddDisposition plan = FoldUserLanguageAddResult(result);
            if (plan.close_dialog) {
                st->added = true;
                ::EndDialog(dlg, IDOK);
                return TRUE;
            }
            switch (plan.block) {
            case UserLanguageAddBlock::NameTaken:
                DIAG_F("UI/UserLanguageDialog/004: add refused (name taken)\n");
                break;
            case UserLanguageAddBlock::Capacity:
                DIAG_F("UI/UserLanguageDialog/005: add refused (capacity)\n");
                break;
            case UserLanguageAddBlock::ForwardCompatStored:
                DIAG_F("UI/UserLanguageDialog/006: add refused (forward-compat block)\n");
                break;
            default:
                break;
            }
            if (plan.block == UserLanguageAddBlock::NameTaken) {
                // The "{n}" value is the CLEANED typed name the derivation
                // already produced (a hand-typed bidi mark cannot reach the
                // message).
                const UserLanguageCandidate candidate = DeriveUserLanguageCandidate(
                    native_utf8, english_utf8, st->config->user_languages,
                    &CachedLocaleLanguages);
                const UserLanguageRefusal refusal = BuildUserLanguageNameRefusal(
                    plan.name_verdict, candidate.native_name);
                SetCtrlText(dlg, kIdRefusal, refusal.message);
                if (HWND native_edit = ::GetDlgItem(dlg, kIdNativeEdit)) {
                    ::SetFocus(native_edit);
                }
            } else if (plan.block != UserLanguageAddBlock::None) {
                // 261227 4D: capacity, forward-compatibility and empty-name
                // refusals stay inline, with no modal error loop.
                SetCtrlText(dlg, kIdRefusal, UldAddBlockMessage(plan.block));
            }
            return TRUE;
        }
        case IDCANCEL:
            ::EndDialog(dlg, IDCANCEL);
            return TRUE;
        default:
            return FALSE;
        }
    }
    return FALSE;
}

} // namespace

void BuildUserLanguageTemplate(TemplateBuilder& tb) {
    const DWORD LBL = WS_CHILD | WS_VISIBLE;
    // ES_AUTOHSCROLL: a single-line EDIT without it refuses input past its
    // visible width (device-confirmed on the HF/OpenAI add dialogs). Language
    // names are routinely longer than 244 DLU.
    const DWORD EDT = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
    const WORD STATIC_CLS = 0x0082; // "STATIC"
    const WORD EDIT_CLS = 0x0081;   // "EDIT"
    const WORD BTN_CLS = 0x0080;    // "BUTTON"

    // Labels sit ABOVE their fields (full-width rows): the English label
    // ("English name (optional)" / "영어 이름 (선택)") is far too wide for the
    // 56-DLU label column the OpenAI form uses. The derived code/script rows
    // share one line with their labels (label 116 DLU + value 124 DLU).
    tb.AddItem(LBL, 8, 6, 244, 9, kIdNativeLabel, STATIC_CLS,
               I18n::Get(StringId::UserLangNativeNameLabel));
    tb.AddItem(EDT, 8, 19, 244, 12, kIdNativeEdit, EDIT_CLS, L"");
    tb.AddItem(LBL, 8, 35, 244, 9, kIdEnglishLabel, STATIC_CLS,
               I18n::Get(StringId::UserLangEnglishNameLabel));
    tb.AddItem(EDT, 8, 48, 244, 12, kIdEnglishEdit, EDIT_CLS, L"");
    tb.AddItem(LBL, 8, 64, 116, 9, kIdCodeLabel, STATIC_CLS,
               I18n::Get(StringId::UserLangCodeLabel));
    // Derived rows start empty: the proc fills them live from the typed name
    // (code via the D5 ladder, script via the inferred mask).
    tb.AddItem(LBL, 128, 64, 124, 9, kIdCodeValue, STATIC_CLS, L"");
    tb.AddItem(LBL, 8, 78, 116, 9, kIdScriptLabel, STATIC_CLS,
               I18n::Get(StringId::UserLangScriptLabel));
    tb.AddItem(LBL, 128, 78, 124, 9, kIdScriptValue, STATIC_CLS, L"");
    // Two text lines tall each so the longer locales wrap instead of clipping
    // (the notice is a full sentence; the refusal carries the typed name).
    tb.AddItem(LBL, 8, 92, 244, 26, kIdNoCodeNotice, STATIC_CLS, L"");
    tb.AddItem(LBL, 8, 120, 244, 20, kIdRefusal, STATIC_CLS, L"");
    // Add is the default button; it starts DISABLED (empty name) and the
    // EN_CHANGE handler enables it. The dialog's own i18n labels (P9b-1 ids,
    // independently localizable per dialog) rather than DialogOk/DialogCancel.
    // 261227 4D: both footer buttons end at the same 252-DLU content edge.
    tb.AddItem(BTN | BS_DEFPUSHBUTTON, 108, 146, 64, 14, kIdAdd, BTN_CLS,
               I18n::Get(StringId::UserLangAdd));
    tb.AddItem(BTN, 188, 146, 64, 14, IDCANCEL, BTN_CLS,
               I18n::Get(StringId::UserLangCancel));
}

UserLanguageDialogOutcome ShowUserLanguageDialogEx(HWND parent, AppConfig& config) {
    UserLanguageDialogState st;
    st.config = &config;
    g_locale_languages.clear();

    const std::wstring title = I18n::Get(StringId::UserLangAddTitle);
    TemplateBuilder tb;
    tb.Begin(title, kDialogWidthDlu, kDialogHeightDlu, kDialogItemCount);
    BuildUserLanguageTemplate(tb);

    const INT_PTR rc = ::DialogBoxIndirectParamW(
        ::GetModuleHandleW(nullptr), tb.Get(), parent, UserLanguageDialogProc,
        reinterpret_cast<LPARAM>(&st));
    g_locale_languages.clear(); // no cached locale table survives the dialog

    // kAdded ONLY on IDOK, and `added` is only ever set on the Applied path of
    // the locked mutator - a refused add keeps the dialog open, so this pair
    // cannot report a success that did not happen.
    return (st.added && rc == IDOK) ? UserLanguageDialogOutcome::kAdded
                                    : UserLanguageDialogOutcome::kCancelled;
}

} // namespace user_language_dialog
} // namespace emebalachat
