// 261227 2T
// ---------------------------------------------------------------------------
// 261227_0001 Wave 2 test owner: source-order contracts and light behavior for
// the delivered 2A..2H animation surfaces. The existing p3_c2 badge zone pins
// stay authoritative for 205/206 and legacy click behavior; this suite adds
// only the missing 207 feedback channel and scheduler connection.
// ---------------------------------------------------------------------------

#include "../src/ui/badge.hpp"
#include "../src/sound_synth.hpp"
#include "../src/ui/tutorial_window.hpp"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace wave2_tests {

namespace {

bool ReadSource(const wchar_t* relative, std::string& out) {
    out.clear();
    const std::filesystem::path path = ResolveRepoFile(relative);
    if (path.empty()) return false;
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    out.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    std::string normalized;
    normalized.reserve(out.size());
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] == '\r' && i + 1 < out.size() && out[i + 1] == '\n') continue;
        normalized.push_back(out[i]);
    }
    out.swap(normalized);
    return true;
}

std::string BodyBetween(const std::string& source, const std::string& begin,
                        const std::string& end) {
    const std::size_t first = source.find(begin);
    if (first == std::string::npos) return {};
    const std::size_t last = source.find(end, first + begin.size());
    return last == std::string::npos ? std::string{} : source.substr(first, last - first);
}

bool ContainsInOrder(const std::string& source, const std::string& first,
                     const std::string& second, const std::string& third = {}) {
    std::size_t position = source.find(first);
    if (position == std::string::npos) return false;
    position = source.find(second, position + first.size());
    if (position == std::string::npos) return false;
    return third.empty() || source.find(third, position + second.size()) != std::string::npos;
}

std::string WithoutLineComments(const std::string& source) {
    std::string out;
    out.reserve(source.size());
    bool comment = false;
    for (std::size_t i = 0; i < source.size(); ++i) {
        const char c = source[i];
        if (c == '\n') {
            comment = false;
            out.push_back(c);
        } else if (comment) {
            continue;
        } else if (c == '/' && i + 1 < source.size() && source[i + 1] == '/') {
            comment = true;
            ++i;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

} // namespace

void TestWave2Contracts() {
    std::cout << "[RUN] Testing 261227 Wave 2 animation contracts..." << std::endl;
    const int failures_before = g_failed_count;

    static_assert(emebalachat::FloatingBadge::WM_BADGE_FEEDBACK == WM_USER + 207,
                  "261227 2T: badge feedback keeps WM_USER+207");
    static_assert(static_cast<int>(emebalachat::BadgeFeedback::Success) == 0 &&
                  static_cast<int>(emebalachat::BadgeFeedback::Error) == 1 &&
                  static_cast<int>(emebalachat::BadgeFeedback::Bypass) == 2,
                  "261227 2T: badge feedback payload values stay stable");

    std::string badge_hpp, badge_cpp, tooltip_hpp, tooltip_cpp;
    std::string drag_hpp, drag_cpp, about_hpp, about_cpp;
    std::string popover_hpp, popover_cpp, tutorial_cpp, tray_hpp, tray_cpp, sound_hpp, sound_cpp;
    TEST_CHECK(ReadSource(L"src/ui/badge.hpp", badge_hpp) &&
               ReadSource(L"src/ui/badge.cpp", badge_cpp),
               "261227 2T pin 2A: badge sources are readable");
    TEST_CHECK(ReadSource(L"src/ui/tooltip.hpp", tooltip_hpp) &&
               ReadSource(L"src/ui/tooltip.cpp", tooltip_cpp),
               "261227 2T pin 2B: tooltip sources are readable");
    TEST_CHECK(ReadSource(L"src/ui/drag_icon.hpp", drag_hpp) &&
               ReadSource(L"src/ui/drag_icon.cpp", drag_cpp),
               "261227 2T pin 2C: drag-icon sources are readable");
    TEST_CHECK(ReadSource(L"src/ui/about_window.hpp", about_hpp) &&
               ReadSource(L"src/ui/about_window.cpp", about_cpp),
               "261227 2T pin 2D: about sources are readable");
    TEST_CHECK(ReadSource(L"src/ui/explain_popover_window.hpp", popover_hpp) &&
               ReadSource(L"src/ui/explain_popover_window.cpp", popover_cpp),
               "261227 2T pin 2E: popover sources are readable");
    TEST_CHECK(ReadSource(L"src/ui/tutorial_window.cpp", tutorial_cpp),
               "261227 2T pin 2F: tutorial source is readable");
    TEST_CHECK(ReadSource(L"src/ui/tray.hpp", tray_hpp) &&
               ReadSource(L"src/ui/tray.cpp", tray_cpp),
               "261227 2T pin 2G: tray sources are readable");
    TEST_CHECK(ReadSource(L"src/sound_synth.hpp", sound_hpp) &&
               ReadSource(L"src/sound.cpp", sound_cpp),
               "261227 2T pin 2H: sound sources are readable");

    // ---- 2A: additive feedback channel, no collision with legacy ids -------
    if (!badge_hpp.empty() && !badge_cpp.empty()) {
        TEST_CHECK(badge_hpp.find("WM_BADGE_SET_TAG      = WM_USER + 205;") != std::string::npos &&
                   badge_hpp.find("WM_BADGE_SET_AUTOSEND = WM_USER + 206;") != std::string::npos &&
                   badge_hpp.find("WM_BADGE_FEEDBACK = WM_USER + 207;") != std::string::npos,
                   "261227 2T pin 2A: badge message ids remain 205, 206, additive 207");
        TEST_CHECK(ContainsInOrder(badge_hpp, "enum class BadgeFeedback : int {",
                                   "Success = 0,", "Error = 1,") &&
                   badge_hpp.find("Bypass = 2") != std::string::npos,
                   "261227 2T pin 2A: feedback payload declares Success/Error/Bypass in order");
        TEST_CHECK(badge_hpp.find("ui::AnimationScheduler anim_scheduler_;") != std::string::npos &&
                   badge_cpp.find("anim_scheduler_.Register(") != std::string::npos,
                   "261227 2T pin 2A: badge beats register with the shared scheduler");
        const std::string arm = BodyBetween(badge_cpp, "case WM_BADGE_FEEDBACK: {",
                                            "// 261121_0002 (T4 badge progress)");
        TEST_CHECK(!arm.empty() &&
                   ContainsInOrder(arm, "wParam <= static_cast<WPARAM>(BadgeFeedback::Bypass)",
                                   "self->StartFeedback(static_cast<BadgeFeedback>(wParam));"),
                   "261227 2T pin 2A: WM_BADGE_FEEDBACK validates then starts the GUI beat");
    }

    // ---- 2B: compositor presentation and visibility-before-fade ordering ----
    if (!tooltip_hpp.empty() && !tooltip_cpp.empty()) {
        TEST_CHECK(tooltip_cpp.find("renderer_.PresentAt(hwnd_,") != std::string::npos,
                   "261227 2T pin 2B: tooltip presents animation frames through PresentAt");
        TEST_CHECK(tooltip_hpp.find("void SnapScrollToTargets();") != std::string::npos &&
                   tooltip_cpp.find("void TooltipWindow::SnapScrollToTargets() {") !=
                       std::string::npos,
                   "261227 2T pin 2B: wheel targets have a declared and defined snap path");
        const std::string dismiss = BodyBetween(tooltip_cpp, "void TooltipWindow::Dismiss() {",
                                                "void TooltipWindow::DismissExplicit() {");
        TEST_CHECK(!dismiss.empty() &&
                   ContainsInOrder(dismiss, "card_visibility_.TryBeginDismiss(dismiss_generation)",
                                   "::PostMessageW(hwnd_, kDismissMessage"),
                   "261227 2T pin 2B: off-thread dismiss clears visibility before posting GUI work");
        const std::string teardown = BodyBetween(tooltip_cpp, "void TooltipWindow::TeardownCard() {",
                                                 "// V10F FUP-02: the picker-session");
        TEST_CHECK(!teardown.empty() &&
                   ContainsInOrder(teardown, "card_visibility_.MarkHidden();",
                                   "if (!BeginDismissFade())"),
                   "261227 2T pin 2B: GUI teardown marks hidden before beginning the fade");
        TEST_CHECK(tooltip_cpp.find("if (!BeginDismissFade()) {\n        ::ShowWindow(hwnd_, SW_HIDE);") !=
                       std::string::npos,
                   "261227 2T pin 2B: a non-animated dismiss still hides immediately");
    }

    // ---- 2C: one hover tracking arm and one scheduler owner ----------------
    if (!drag_hpp.empty() && !drag_cpp.empty()) {
        const std::string move = BodyBetween(drag_cpp, "case WM_MOUSEMOVE: {",
                                             "case WM_MOUSELEAVE: {");
        TEST_CHECK(!move.empty() &&
                   ContainsInOrder(move, "if (!pThis->tracking_mouse_) {",
                                   "pThis->tracking_mouse_ = ::TrackMouseEvent(&tme) != FALSE;"),
                   "261227 2T pin 2C: drag hover tracks the mouse only on entry");
        TEST_CHECK(drag_cpp.find("case WM_MOUSELEAVE: {\n            pThis->tracking_mouse_ = false;") !=
                       std::string::npos,
                   "261227 2T pin 2C: mouse leave releases the hover-tracking gate");
        TEST_CHECK(drag_hpp.find("ui::AnimationScheduler animation_scheduler_;") != std::string::npos &&
                   drag_cpp.find("animation_scheduler_.Register(") != std::string::npos,
                   "261227 2T pin 2C: drag motion uses the shared scheduler");
    }

    // ---- 2D: focus order and focus-ring rect coverage -----------------------
    if (!about_hpp.empty() && !about_cpp.empty()) {
        const std::string order = BodyBetween(about_cpp, "int AboutWindow::BuildChromeFocusOrder(",
                                              "void AboutWindow::ActivateChromeFocus() {");
        TEST_CHECK(!order.empty() &&
                   ContainsInOrder(order, "order[count++] = kFocusSupport;",
                                   "order[count++] = kFocusAccount;",
                                   "order[count++] = kFocusTutorial;"),
                   "261227 2T pin 2D: focus starts heart, account, tutorial");
        TEST_CHECK(!order.empty() &&
                   ContainsInOrder(order, "order[count++] = kFocusLink0 + i;",
                                   "order[count++] = kFocusUpdateCheck;",
                                   "order[count++] = kFocusClose;"),
                   "261227 2T pin 2D: idle focus visits links, update, close in source order");
        TEST_CHECK(order.find("kFocusDlCancel") != std::string::npos &&
                   order.find("kFocusRetry") != std::string::npos &&
                   order.find("kFocusReadyLater") != std::string::npos &&
                   order.find("kFocusReadyInstall") != std::string::npos,
                   "261227 2T pin 2D: update-state buttons stay in the focus order");
        const std::string ring = BodyBetween(about_cpp,
            "// 261227 2D: every live chrome stop paints the same theme focus ring.",
            "    // (4+5) Consent dialog (spec §8):");
        TEST_CHECK(!ring.empty() &&
                   ring.find("case kFocusSupport: target = support_rect_;") != std::string::npos &&
                   ring.find("case kFocusAccount: target = account_rect_;") != std::string::npos &&
                   ring.find("case kFocusTutorial: target = tutorial_rect_;") != std::string::npos &&
                   ring.find("case kFocusLink0: target = link_rects_[0];") != std::string::npos &&
                   ring.find("case kFocusLink0 + 1: target = link_rects_[1];") != std::string::npos &&
                   ring.find("case kFocusLink2: target = link_rects_[2];") != std::string::npos &&
                   ring.find("case kFocusUpdateCheck: target = update_check_rect_;") !=
                       std::string::npos &&
                   ring.find("case kFocusClose: target = close_btn_rect_;") != std::string::npos,
                   "261227 2T pin 2D: every idle focus stop paints its matching rect");
        TEST_CHECK(!ring.empty() &&
                   ring.find("case kFocusDlCancel: target = dl_cancel_rect_;") != std::string::npos &&
                   ring.find("case kFocusRetry: target = retry_rect_;") != std::string::npos &&
                   ring.find("case kFocusReadyLater: target = ready_later_rect_;") !=
                       std::string::npos &&
                   ring.find("case kFocusReadyInstall: target = ready_install_rect_;") !=
                       std::string::npos,
                   "261227 2T pin 2D: every update-state button paints its matching rect");
    }

    // ---- 2E: live pad seam, opaque target, locale/DPI relayout -------------
    if (!popover_hpp.empty() && !popover_cpp.empty()) {
        TEST_CHECK(popover_hpp.find("float ShadowPadDipForTest() const { return shadow_pad_dip_; }") !=
                       std::string::npos,
                   "261227 2T pin 2E: popover exposes the effective shadow pad");
        const std::string target = BodyBetween(popover_cpp,
            "bool ExplainPopoverWindow::EnsureRenderTarget() {",
            "bool ExplainPopoverWindow::EnsureTextFormats() {");
        TEST_CHECK(!target.empty() &&
                   ContainsInOrder(target, "D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,",
                                   "D2D1_ALPHA_MODE_IGNORE",
                                   "CreateDCRenderTarget(&props, &dc_target_)"),
                   "261227 2T pin 2E: the DC render target is created with ALPHA_MODE_IGNORE");
        TEST_CHECK(popover_hpp.find("void RelayoutForLocaleAndDpi();") != std::string::npos &&
                   popover_cpp.find("void ExplainPopoverWindow::RelayoutForLocaleAndDpi() {") !=
                       std::string::npos,
                   "261227 2T pin 2E: locale/DPI changes share the declared relayout path");
    }

    // ---- 2F: static-hold pacing helpers and scheduler ownership ------------
    TEST_CHECK(!emebalachat::tutorial::IsStaticHold(33000.0) &&
               emebalachat::tutorial::IsStaticHold(34000.0) &&
               !emebalachat::tutorial::IsStaticHold(35620.0),
               "261227 2T behavior 2F: only the open static-hold span reports constant frames");
    TEST_CHECK(emebalachat::tutorial::NextMotionWakeMs(34000.0) == 35620.0 &&
               emebalachat::tutorial::NextMotionWakeMs(6600.0) == 13600.0 &&
               emebalachat::tutorial::NextMotionWakeMs(35999.0) == 36000.0,
               "261227 2T behavior 2F: motion wakes at the hold end, next scene, and loop end");
    if (!tutorial_cpp.empty()) {
        const std::string code = WithoutLineComments(tutorial_cpp);
        TEST_CHECK(code.find("kTutorialTimerId") == std::string::npos &&
                   code.find("kTutorialAnimIntervalMs") == std::string::npos,
                   "261227 2T pin 2F: the old repeating tutorial timer is absent from code");
        TEST_CHECK(tutorial_cpp.find("ui::AnimationScheduler scheduler_;") != std::string::npos &&
                   tutorial_cpp.find("scheduler_.Register([this](float dt)") != std::string::npos,
                   "261227 2T pin 2F: tutorial animation registers with the shared scheduler");
        TEST_CHECK(ContainsInOrder(tutorial_cpp, "::SetTimer(hwnd, kTutorialSceneTimerId,",
                                   "if (wParam == kTutorialSceneTimerId) {",
                                   "::KillTimer(hwnd, kTutorialSceneTimerId); // one-shot"),
                   "261227 2T pin 2F: the remaining scene timer is explicitly one-shot");
        const std::string show = BodyBetween(tutorial_cpp, "void TutorialWindow::Show() {",
                                             "void TutorialWindow::Close() {");
        TEST_CHECK(!show.empty() &&
                   ContainsInOrder(show, "impl_->RenderAt(impl_->animations_enabled ?",
                                   "::SetWindowPos(impl_->hwnd, HWND_TOPMOST", "SWP_SHOWWINDOW"),
                   "261227 2T pin 2F: the first frame renders before the window is shown");
    }

    // ---- 2G: DPI-sized tray icons and invalidatable cache ------------------
    if (!tray_hpp.empty() && !tray_cpp.empty()) {
        TEST_CHECK(tray_cpp.find("GetProcAddress(user32, \"GetSystemMetricsForDpi\")") !=
                       std::string::npos &&
                   tray_cpp.find("metrics_for_dpi(SM_CXSMICON, dpi)") != std::string::npos &&
                   tray_cpp.find("px = ::GetSystemMetrics(SM_CXSMICON);") != std::string::npos,
                   "261227 2T pin 2G: tray icons use DPI-aware SM_CXSMICON with fallback");
        TEST_CHECK(tray_hpp.find("struct IconCache {") != std::string::npos &&
                   tray_hpp.find("IconCache icon_cache_;") != std::string::npos &&
                   tray_hpp.find("void InvalidateIconCache();") != std::string::npos,
                   "261227 2T pin 2G: tray owns a declared invalidatable icon cache");
        const std::string invalidate = BodyBetween(tray_cpp,
            "void SystemTray::InvalidateIconCache() {",
            "// WM_DPICHANGED consumer");
        TEST_CHECK(!invalidate.empty() &&
                   ContainsInOrder(invalidate, "::DestroyIcon(icon_cache_.active_icon);",
                                   "::DestroyIcon(icon_cache_.paused_icon);",
                                   "icon_cache_ = IconCache{};"),
                   "261227 2T pin 2G: invalidation releases both owned icons and all cache keys");
    }

    // ---- 2H: valid resident WAV images and chime-before-Beep fallback ------
    static_assert(emebalachat::sound_synth::detail::kBankBytes == 30608,
                  "261227 2T: synthesized WAV bank remains 30,608 bytes");
    using emebalachat::sound_synth::SoundKind;
    const SoundKind kinds[] = {SoundKind::Enable, SoundKind::Disable,
                               SoundKind::CycleLang, SoundKind::ToggleAutoSend};
    for (SoundKind kind : kinds) {
        const auto* data = static_cast<const unsigned char*>(emebalachat::sound_synth::Data(kind));
        const std::size_t size = emebalachat::sound_synth::Size(kind);
        TEST_CHECK(emebalachat::sound_synth::Valid(kind) && data && size > 44 &&
                       std::memcmp(data, "RIFF", 4) == 0 &&
                       std::memcmp(data + 8, "WAVE", 4) == 0,
                   "261227 2T behavior 2H: every chime exposes a valid RIFF/WAVE image");
    }
    TEST_CHECK(!emebalachat::sound_synth::Valid(static_cast<SoundKind>(99)) &&
               emebalachat::sound_synth::Data(static_cast<SoundKind>(99)) == nullptr &&
               emebalachat::sound_synth::Size(static_cast<SoundKind>(99)) == 0,
               "261227 2T behavior 2H: invalid chime kinds fail closed");
    if (!sound_hpp.empty()) {
        TEST_CHECK(sound_hpp.find("inline const void* Data(SoundKind kind) noexcept") !=
                       std::string::npos &&
                   sound_hpp.find("inline std::size_t Size(SoundKind kind) noexcept") !=
                       std::string::npos &&
                   sound_hpp.find("inline bool Valid(SoundKind kind) noexcept") !=
                       std::string::npos &&
                   sound_hpp.find("static_assert(kBankBytes == 30608,") != std::string::npos,
                   "261227 2T pin 2H: synth bank declares Data/Size/Valid and its byte-size static_assert");
    }
    if (!sound_cpp.empty()) {
        TEST_CHECK(sound_cpp.find("bool PlaySynthChime(sound_synth::SoundKind kind) {") !=
                       std::string::npos &&
                   sound_cpp.find("SND_MEMORY | SND_SYNC | SND_NODEFAULT") != std::string::npos,
                   "261227 2T pin 2H: synthesized playback uses the resident WAV buffer");
        const std::string worker = BodyBetween(sound_cpp, "void SoundWorkerLoop() {",
                                               "void EnsureSoundWorker() {");
        TEST_CHECK(!worker.empty() &&
                   ContainsInOrder(worker, "if (!PlaySynthChime(tone.kind)) {",
                                   "::Beep(tone.freq, tone.duration);"),
                   "261227 2T pin 2H: the legacy Beep runs only after chime playback fails");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261227 Wave 2 animation contracts passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261227 Wave 2 animation contracts: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void RegisterTests() {
    TestWave2Contracts();
}

} // namespace wave2_tests
