// 270101 W1R Wave E1-H (option B): the settings-hub INTERNAL seam.
//
// settings_hub_window.hpp stays the only public contract (main.cpp,
// app_controller.cpp, openai_settings_window.*). This header is included by
// the hub TUs ONLY - settings_hub_window.cpp (the shell: plan, control
// helpers, tab strip, WndProc, apply path, entry points),
// settings_hub_prompt_editor.cpp (the SP-3a editor region moved verbatim out
// of the shell) and settings_hub_paint.cpp (Wave E2-H: chrome install/restyle,
// section cards/painters, measured-layout apply, header fonts and the page
// hosts, also moved verbatim out of the shell). Owner rule: a symbol's
// definition lives in the TU of its last/main user; this header carries
// declarations only, so nothing gets a second definition and no file-local
// helper is left without a caller in its own TU.
#pragma once

#include <string>
#include <string_view>

#include "settings_hub_window.hpp" // HubDialogState's field types + the public ids

namespace emebalachat {

// ---- definitions in settings_hub_prompt_editor.cpp, called by the shell ----

// The live-editor refresh arms (the shell's RefreshLiveSettingsHubModelIdentity
// drives them; they were file-local forward declarations in the shell before
// the split).
void RefreshLivePromptEditorBuiltinIdentity(const BuiltinModelIdentity& id);
void RefreshLivePromptEditorModelDisplays(const HubRuntimeState& runtime);

// The prompt-editor half of ShutdownSettingsHub's app-exit teardown (the
// shell calls it FIRST, exactly where the inlined block used to run).
void ShutdownPromptEditorsForHub();

// ---- definitions in settings_hub_window.cpp, called by the editor TU -------

// 261209_0001 U3/U9: the raw official-stem fallback display behind the
// prompt editor's Local model line.
std::string DeriveBuiltinModelRawDisplay(const BuiltinModelIdentity& id);

namespace ui {
namespace chrome {
// The shared chrome header owns the definition; forward-declared here so the
// paint seam below can name the holder's return type without pulling it in.
struct DarkDialogBrushes;
} // namespace chrome
} // namespace ui

namespace settings_hub {

// The single live dialog's mutable state. Static because a MODELESS dialog
// outlives the OpenSettingsHub stack frame (the translation_editor_window
// State idiom); every field is touched on the GUI thread only.
// 270101 W1R Wave E1-H: moved here from the shell's anonymous namespace so
// the editor TU can read g_live; the definition of g_live stays in the shell.
struct HubDialogState {
    AppConfig* config = nullptr;
    HubActions actions; // deep copy of the injection slot at open time
    SystemPromptEditorActions system_prompt_actions;
    HubRuntimeState runtime;
    HubDraft seed; // what [취소] would leave untouched
    HWND hwnd = nullptr;
    // The last VALID canonical spelling per hotkey slot (HubHotkeySlot order):
    // capture cancel/kill-focus restores it, so the field can never hold
    // something the hook would refuse.
    std::string hotkey_last_valid[5];
    // 261128_0001 (hub-interaction): the ONE live key-capture session. One
    // EDIT owns it at a time (its index, -1 = none): focus arms it, Enter
    // commits through the parser, Esc cancels, kill-focus (Tab/click away)
    // cancels silently. `capture_invalid` drives the danger ring paint.
    HubHotkeyCaptureState capture;
    int capture_slot = -1;
    bool capture_invalid = false;
    // The live theme preview session (the about-window runtime contract):
    // radio clicks preview at runtime ONLY; every discard path restores the
    // seed, [확인] settles it into the locked SetUiTheme verb.
    HubThemePreviewState theme_preview;
};

// Shell-owned state/helpers the editor TU consumes. Definitions stay in
// settings_hub_window.cpp (promoted out of its anonymous namespace for the
// split); the editor reads g_live->hwnd for the live engine-combo token and
// reuses the same control-write idiom as the hub controls.
extern HubDialogState* g_live;

std::wstring PromptReplaceTokenOnce(std::wstring text, std::wstring_view token,
                                    std::wstring_view value);
void PromptSetCtrlText(HWND dlg, int id, std::wstring_view text);
void PromptSetCtrlEnabled(HWND dlg, int id, bool enabled);
void PromptSetEditLocked(HWND dlg, int id, bool locked);

// ---- definitions in settings_hub_paint.cpp, called by the shell ------------

// 261129_0200 (Proposal B unit 2/3/4/5): the runtime page hosts (created right
// after the tab strip), the chrome subclass stack, the one re-style entry
// point and the measured layout engine. 261128_0001: the chrome itself, its
// theme-token -> GDI bridge and the function-static dark brush set the
// CTLCOLOR/PRINT arms share. 261230: ApplyHubMicaBackdrop stays file-local to
// the paint TU (only ApplyHubChrome calls it).
void CreatePageHosts(HWND dlg);
void ApplyHubChrome(HWND dlg);
void RestyleHub(HWND dlg, bool relayout);
void ApplyHubMeasuredLayout(HWND dlg);
int InstallHubChrome(HWND dlg);
int RemoveHubChrome(HWND dlg);
COLORREF HubGdiColor(UINT32 rgb);
ui::chrome::DarkDialogBrushes& HubDarkBrushes();

// 261203_0001 (hub paint persistence): repaint the ACTIVE page host (and its
// decorations) after every path that changes them (ShowPage + the four
// hotkey-capture transitions + the locale refresh).
void InvalidateHubDecorationHost(HWND dlg);

// 261129_0200 (Proposal B unit 2): the parent-painted decoration surface
// shared by WM_PAINT / WM_PRINTCLIENT / WM_PRINT, and the 261227 3B semantic
// STATIC ink answer of WM_CTLCOLORSTATIC.
void PaintHubDecorations(HWND dlg, HDC dc, const HubDialogState* st);
HBRUSH HubCustomStaticBrush(HWND dlg, HWND ctl, HDC dc);

// WM_DESTROY teardown bridges for the two paint-owned GDI holders (the
// holders stay file-local in settings_hub_paint.cpp; the shell keeps the
// verbatim WM_DESTROY ordering: header-font restore -> RemoveHubChrome ->
// hotkey removals -> HubChromeResources().Reset() -> HubDarkBrushes().Reset()
// -> card resources reset).
void ResetHubHeaderFonts(HWND dlg);
void ResetHubCardResources();

// ---- definitions in settings_hub_window.cpp, called by the paint TU -------

// 261231_P2 FIX-060: the ONE decoration RTL mirror authority (the shell
// defines them in settings_hub scope; the paint TU mirrors its anchors).
int HubMirrorXInSpan(int x, int span_left, int span_right);
RECT HubMirrorRectInSpan(const RECT& rc, int span_left, int span_right);
bool HubDecorationsRtl();

// 261129_0200 (Proposal B unit 5): set while RestyleHub is applying a re-style
// (the shell's WM_THEMECHANGED / WM_SETTINGCHANGE arms read it; the
// definition stays in settings_hub_window.cpp).
extern bool g_restyling_hub;

// The shell's hotkey id tables (E2-H: promoted out of the shell's anonymous
// namespace for DrawCaptureAndDangerChrome and ApplyHubMeasuredLayout).
extern const WORD kHotkeyEditIds[5];
extern const WORD kHotkeyMsgIds[5];

// The shell's control-read helpers the paint painters and measured layout
// reuse (definitions stay in settings_hub_window.cpp, promoted out of its
// anonymous namespace in place).
std::string ReadEditUtf8(HWND dlg, int id);
int ReadComboIndex(HWND dlg, int id, int fallback);
int SelectedPreset(HWND dlg);
bool PresetIsNamedReadOnly(int preset);
HubDraft ReadDraftFromControls(HWND dlg, const HubDraft& seed);

} // namespace settings_hub
} // namespace emebalachat
