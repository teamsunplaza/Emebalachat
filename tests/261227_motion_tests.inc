// 261227 1T
// ---------------------------------------------------------------------------
// 261227_0001 Wave 1 test owner (Unit 1T): promoted 1B motion probe +
// 1C animation scheduler auto-kill proves + Wave 1 foundation source pins.
//
//   1. motion primitives (src/ui/motion.hpp, unit 1B): determinism, easing and
//      clamp boundaries, NaN absorption, Lerp/LerpColor, the reduced-motion
//      env hook (EMEBALA_REDUCED_MOTION=1/0, never the machine's SPI value),
//      MotionClock QPC clamp, spring closed-form exactness (critical / under /
//      over), settle times, SnapToTarget, Tween snapping.
//   2. AnimationScheduler (src/ui/anim_scheduler.hpp, unit 1C): one real
//      offscreen HWND per leg (created parked, shown through the
//      ShowOffscreenForTest convention so the hidden-desktop runner never
//      flashes anything), timer kills on the last Unregister, on Detach and on
//      the reduced-motion terminal tick, mutation-safe dispatch and exception
//      containment.
//   3. Source pins (units 1E/1F/1G/1H): PresentAt + UpdateLayeredWindow,
//      ReallocateBuffer unchanged-triple early return (source + real DIB
//      behavioural leg), SnapStrokeHalfDip 1px -> (1,1,2,2,2)px table, the 9
//      ThemeTokens tail tokens after `chrome` with the 41-field frozen prefix
//      in HEAD order (git show HEAD:src/ui/theme.hpp), dialog_chrome_kit.hpp
//      zero OWNERDRAW / zero window_chrome, icons.hpp nine IconKind builders.
//
// Every check count is fixed (no environment-conditional TEST_CHECK), so the
// runner's Total Checks delta is deterministic. Registered from main() right
// before the process-spawning M1-09 suite that stays last.
// ---------------------------------------------------------------------------

#include "../src/ui/motion.hpp"
#include "../src/ui/anim_scheduler.hpp"
#include "../src/ui/theme.hpp"
#include "../src/ui/icons.hpp"
#include "../src/ui/layered_renderer.hpp"

#include <cfloat>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <string>
#include <vector>

namespace motion_scheduler_tests {

namespace motion = ::emebalachat::ui::motion;
using AnimationScheduler = ::emebalachat::ui::AnimationScheduler;

namespace {

// ---------------------------------------------------------------------------
// Small shared helpers
// ---------------------------------------------------------------------------

bool ReadSource(const wchar_t* rel, std::string& out) {
    out.clear();
    const std::filesystem::path path = ResolveRepoFile(rel);
    if (path.empty()) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    std::string normalized;
    normalized.reserve(out.size());
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] == '\r' && i + 1 < out.size() && out[i + 1] == '\n') continue;
        normalized.push_back(out[i]);
    }
    out.swap(normalized);
    return true;
}

// Extracts a function body from its signature needle up to the next closing
// brace at column 0 ("\n}\n" on CRLF-normalized text). Empty when not found.
std::string BodyUntilClosingBrace(const std::string& src, const std::string& start_needle) {
    const std::size_t begin = src.find(start_needle);
    if (begin == std::string::npos) return {};
    const std::size_t end = src.find("\n}\n", begin);
    if (end == std::string::npos) return src.substr(begin);
    return src.substr(begin, end - begin + 2);
}

std::string StripLineComments(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    bool in_comment = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\n') {
            in_comment = false;
            out.push_back(c);
            continue;
        }
        if (in_comment) continue;
        if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') {
            in_comment = true;
            ++i;
            continue;
        }
        out.push_back(c);
    }
    return out;
}

std::string CollapseWhitespace(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    bool pending_space = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        const bool is_space = (c == ' ' || c == '\t' || c == '\r' || c == '\n');
        if (is_space) {
            if (!out.empty()) pending_space = true;
            continue;
        }
        if (pending_space) {
            out.push_back(' ');
            pending_space = false;
        }
        out.push_back(c);
    }
    return out;
}

// Parses the field declarations of `struct_head` ("struct ThemeTokens {") into
// normalized "<type> <name>" strings in declaration order.
std::vector<std::string> ParseStructDeclarations(const std::string& src,
                                                 const std::string& struct_head,
                                                 bool& found) {
    std::vector<std::string> result;
    found = false;
    const std::size_t head = src.find(struct_head);
    if (head == std::string::npos) return result;
    const std::size_t open = src.find('{', head);
    if (open == std::string::npos) return result;
    const std::size_t close = src.find("};", open);
    if (close == std::string::npos) return result;
    found = true;
    const std::string body =
        StripLineComments(src.substr(open + 1, close - open - 1));
    std::size_t start = 0;
    while (start < body.size()) {
        const std::size_t semi = body.find(';', start);
        if (semi == std::string::npos) break;
        const std::string decl = CollapseWhitespace(body.substr(start, semi - start));
        if (!decl.empty()) result.push_back(decl);
        start = semi + 1;
    }
    return result;
}

// The frozen ThemeTokens prefix verbatim from `git show HEAD:src/ui/theme.hpp`
// (41 fields, ending at `ThemeChromeStyle chrome`). Every positional aggregate
// initializer in GetThemeTokens() depends on this order staying fixed.
const char* const kFrozenPrefix[41] = {
    "ThemeId id",
    "const char* key",
    "const wchar_t* display_en",
    "UINT32 surface_canvas",
    "float surface_canvas_alpha",
    "UINT32 surface_elevated",
    "UINT32 surface_card",
    "UINT32 surface_hover",
    "UINT32 surface_pressed",
    "UINT32 border_outer",
    "float border_outer_alpha",
    "UINT32 border_inner",
    "float border_inner_alpha",
    "UINT32 border_subtle",
    "float border_subtle_alpha",
    "UINT32 border_hover",
    "float border_hover_alpha",
    "UINT32 text_primary",
    "UINT32 text_secondary",
    "UINT32 text_muted",
    "UINT32 text_dim",
    "UINT32 accent_primary",
    "UINT32 accent_subtle",
    "UINT32 state_ready",
    "UINT32 state_busy",
    "UINT32 state_off",
    "UINT32 state_danger",
    "UINT32 danger_fill",
    "UINT32 danger_hover",
    "UINT32 danger_stroke",
    "UINT32 danger_ink",
    "float badge_radius",
    "float card_radius",
    "float control_radius",
    "const wchar_t* font_ui",
    "const wchar_t* font_mono",
    "bool use_mono_tags",
    "UINT32 border_strong",
    "UINT32 accent_ink",
    "UINT32 focus_ring",
    "ThemeChromeStyle chrome",
};
constexpr std::size_t kFrozenPrefixCount = sizeof(kFrozenPrefix) / sizeof(kFrozenPrefix[0]);

// 261227_0001 T2-1G: the nine tail tokens appended AFTER `chrome`.
const char* const kTailTokens[9] = {
    "UINT32 state_info",
    "UINT32 state_bypass",
    "UINT32 warning_fill",
    "UINT32 warning_stroke",
    "UINT32 warning_ink",
    "float spacing_xs",
    "float spacing_sm",
    "float spacing_md",
    "float spacing_lg",
};
constexpr std::size_t kTailCount = sizeof(kTailTokens) / sizeof(kTailTokens[0]);

// Saves/restores EMEBALA_REDUCED_MOTION around a test scope and invalidates the
// reduced-motion cache on every mutation so the env hook is what the gate sees.
class ScopedReducedMotionEnv {
public:
    explicit ScopedReducedMotionEnv(const wchar_t* name) : name_(name) {
        const DWORD needed = ::GetEnvironmentVariableW(name_, nullptr, 0);
        if (needed > 0) {
            std::wstring buffer(needed, L'\0');
            const DWORD written = ::GetEnvironmentVariableW(name_, buffer.data(), needed);
            if (written > 0) {
                previous_.assign(buffer.data(), written);
                had_previous_ = true;
            }
        }
        motion::InvalidateReducedMotionCache();
    }

    ~ScopedReducedMotionEnv() {
        ::SetEnvironmentVariableW(name_, had_previous_ ? previous_.c_str() : nullptr);
        motion::InvalidateReducedMotionCache();
    }

    ScopedReducedMotionEnv(const ScopedReducedMotionEnv&) = delete;
    ScopedReducedMotionEnv& operator=(const ScopedReducedMotionEnv&) = delete;

    void Set(const wchar_t* value) {
        ::SetEnvironmentVariableW(name_, value);
        motion::InvalidateReducedMotionCache();
    }

    void SetRaw(const wchar_t* value) { ::SetEnvironmentVariableW(name_, value); }

private:
    const wchar_t* name_;
    std::wstring previous_;
    bool had_previous_ = false;
};

// ---------------------------------------------------------------------------
// Scheduler harness: one real WS_POPUP window per leg, created already parked
// at (-32000,-32000) and shown through ShowOffscreenForTest (the tests/ tree's
// only allowed show path), its WndProc forwarding WM_TIMER to the scheduler.
// ---------------------------------------------------------------------------

struct SchedulerWindowBinding {
    AnimationScheduler* scheduler = nullptr;
};

LRESULT CALLBACK SchedulerTestWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        const CREATESTRUCTW* cs = reinterpret_cast<const CREATESTRUCTW*>(lp);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    SchedulerWindowBinding* binding = reinterpret_cast<SchedulerWindowBinding*>(
        ::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (binding != nullptr && binding->scheduler != nullptr &&
        binding->scheduler->HandleMessage(hwnd, msg, wp, lp)) {
        return 0;
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

class SchedulerTestWindow {
public:
    SchedulerTestWindow() {
        static const wchar_t kClassName[] = L"EmebalaMotionSchedulerTestWindow";
        static bool registered = false;
        if (!registered) {
            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = SchedulerTestWndProc;
            wc.hInstance = ::GetModuleHandleW(nullptr);
            wc.lpszClassName = kClassName;
            registered = ::RegisterClassExW(&wc) != 0;
        }
        if (registered) {
            hwnd_ = ::CreateWindowExW(0, kClassName, L"motion-scheduler-test", WS_POPUP,
                                      -32000, -32000, 32, 32, nullptr, nullptr,
                                      ::GetModuleHandleW(nullptr), &binding_);
        }
        if (hwnd_ != nullptr) ShowOffscreenForTest(hwnd_);
    }

    ~SchedulerTestWindow() {
        binding_.scheduler = nullptr;
        if (hwnd_ != nullptr) ::DestroyWindow(hwnd_);
    }

    SchedulerTestWindow(const SchedulerTestWindow&) = delete;
    SchedulerTestWindow& operator=(const SchedulerTestWindow&) = delete;

    HWND hwnd() const { return hwnd_; }
    bool valid() const { return hwnd_ != nullptr && ::IsWindow(hwnd_) != FALSE; }
    void Bind(AnimationScheduler* scheduler) { binding_.scheduler = scheduler; }
    void Unbind() { binding_.scheduler = nullptr; }

private:
    SchedulerWindowBinding binding_;
    HWND hwnd_ = nullptr;
};

void PumpPendingMessages() {
    MSG msg = {};
    while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }
}

template <typename Predicate>
bool PumpUntilPredicate(Predicate done, DWORD timeout_ms) {
    const ULONGLONG start = ::GetTickCount64();
    for (;;) {
        if (done()) return true;
        PumpPendingMessages();
        if (done()) return true;
        if (::GetTickCount64() - start >= timeout_ms) return false;
        ::Sleep(2);
    }
}

void PumpForMs(DWORD duration_ms) {
    const ULONGLONG start = ::GetTickCount64();
    do {
        PumpPendingMessages();
        ::Sleep(2);
    } while (::GetTickCount64() - start < duration_ms);
}

} // namespace

// ---------------------------------------------------------------------------
// 1B motion probe promotion: clamps, NaN absorption and easing curves
// ---------------------------------------------------------------------------

void TestMotionClampAndEasing() {
    std::cout << "[RUN] Testing motion clamps and easing curves..." << std::endl;
    const int failures_before = g_failed_count;

    const float nan = static_cast<float>(NAN);
    const float inf = std::numeric_limits<float>::infinity();

    // ---- Clamp01: NaN-safe, both comparisons fall into the low arm -------
    TEST_CHECK(motion::Clamp01(-1.0f) == 0.0f, "clamp01: negative clamps to 0");
    TEST_CHECK(motion::Clamp01(0.0f) == 0.0f, "clamp01: 0 stays 0");
    TEST_CHECK(motion::Clamp01(0.5f) == 0.5f, "clamp01: in-range value passes through");
    TEST_CHECK(motion::Clamp01(1.0f) == 1.0f, "clamp01: 1 stays 1");
    TEST_CHECK(motion::Clamp01(2.0f) == 1.0f, "clamp01: above 1 clamps to 1");
    TEST_CHECK(motion::Clamp01(nan) == 0.0f, "clamp01: NaN lands in the low arm (0)");
    TEST_CHECK(motion::Clamp01(inf) == 1.0f, "clamp01: +inf clamps to 1");
    TEST_CHECK(motion::Clamp01(-inf) == 0.0f, "clamp01: -inf clamps to 0");

    // ---- Clamp(value, lo, hi): NaN lands in lo ---------------------------
    TEST_CHECK(motion::Clamp(nan, 3.0f, 7.0f) == 3.0f, "clamp: NaN lands in lo");
    TEST_CHECK(motion::Clamp(-10.0f, 3.0f, 7.0f) == 3.0f, "clamp: below lo clamps to lo");
    TEST_CHECK(motion::Clamp(5.0f, 3.0f, 7.0f) == 5.0f, "clamp: in-range passes through");
    TEST_CHECK(motion::Clamp(10.0f, 3.0f, 7.0f) == 7.0f, "clamp: above hi clamps to hi");
    TEST_CHECK(motion::Clamp(inf, 3.0f, 7.0f) == 7.0f, "clamp: +inf clamps to hi");
    TEST_CHECK(motion::Clamp(-inf, 3.0f, 7.0f) == 3.0f, "clamp: -inf clamps to lo");
    TEST_CHECK(motion::Clamp(3.0f, 3.0f, 7.0f) == 3.0f, "clamp: low boundary inclusive");
    TEST_CHECK(motion::Clamp(7.0f, 3.0f, 7.0f) == 7.0f, "clamp: high boundary inclusive");

    // ---- Every non-overshoot easing stays inside [0,1] over 101 samples --
    const motion::Easing bounded[5] = {
        motion::Easing::kLinear, motion::Easing::kOutQuart, motion::Easing::kOutCubic,
        motion::Easing::kInCubic, motion::Easing::kInOutCubic,
    };
    const char* const bounded_names[5] = {"linear", "outQuart", "outCubic", "inCubic", "inOutCubic"};
    for (int e = 0; e < 5; ++e) {
        bool in_range = true;
        bool monotonic = true;
        float previous = motion::Ease(bounded[e], 0.0f);
        for (int i = 0; i <= 100; ++i) {
            const float t = static_cast<float>(i) / 100.0f;
            const float v = motion::Ease(bounded[e], t);
            TEST_CHECK(v >= 0.0f && v <= 1.0f, "easing: bounded curve stays inside [0,1] over 101 samples");
            if (!(v >= 0.0f && v <= 1.0f)) in_range = false;
            if (v < previous) monotonic = false;
            previous = v;
        }
        TEST_CHECK(in_range, (std::string("easing: ") + bounded_names[e] + " covers [0,1] on every sample").c_str());
        TEST_CHECK(monotonic, (std::string("easing: ") + bounded_names[e] + " is non-decreasing").c_str());
    }

    // ---- EaseOutBack: bounded overshoot, lands exactly on 1.0 at t == 1 --
    {
        bool in_band = true;
        for (int i = 0; i <= 100; ++i) {
            const float t = static_cast<float>(i) / 100.0f;
            const float v = motion::EaseOutBack(t);
            TEST_CHECK(v >= 0.0f && v <= 1.1f, "easing: OutBack stays within [0, 1.1] over 101 samples");
            if (!(v >= 0.0f && v <= 1.1f)) in_band = false;
        }
        TEST_CHECK(in_band, "easing: OutBack bounded overshoot band holds on every sample");
        TEST_CHECK(motion::EaseOutBack(0.0f) == 0.0f, "easing: OutBack starts exactly at 0");
        TEST_CHECK(motion::EaseOutBack(0.6f) > 1.0f, "easing: OutBack overshoots past 1 at t = 0.6");
        TEST_CHECK(motion::EaseOutBack(1.0f) == 1.0f, "easing: OutBack lands exactly on 1.0 at t = 1");
        TEST_CHECK(motion::EaseOutBack(1.0f, 2.5f) == 1.0f, "easing: OutBack lands exactly on 1.0 for a custom overshoot s");
        TEST_CHECK(motion::EaseOutBack(0.6f, 2.5f) > motion::EaseOutBack(0.6f), "easing: larger s overshoots further at t = 0.6");
    }

    // ---- Ease dispatch: endpoints, out-of-range clamp, NaN -> 0 ----------
    const motion::Easing all[6] = {
        motion::Easing::kLinear, motion::Easing::kOutQuart, motion::Easing::kOutCubic,
        motion::Easing::kInCubic, motion::Easing::kInOutCubic, motion::Easing::kOutBack,
    };
    for (int e = 0; e < 6; ++e) {
        TEST_CHECK(motion::Ease(all[e], 0.0f) == 0.0f, "ease: every curve maps t = 0 to 0");
        TEST_CHECK(motion::Ease(all[e], 1.0f) == 1.0f, "ease: every curve maps t = 1 to 1");
    }
    for (int e = 0; e < 6; ++e) {
        TEST_CHECK(motion::Ease(all[e], -3.0f) == motion::Ease(all[e], 0.0f), "ease: negative input clamps to the t = 0 value");
        TEST_CHECK(motion::Ease(all[e], 5.0f) == motion::Ease(all[e], 1.0f), "ease: input above 1 clamps to the t = 1 value");
    }
    for (int e = 0; e < 6; ++e) {
        TEST_CHECK(motion::Ease(all[e], nan) == 0.0f, "ease: NaN input is absorbed to the t = 0 value");
    }
    TEST_CHECK(motion::Ease(static_cast<motion::Easing>(99), 0.3f) == motion::Clamp01(0.3f),
               "ease: an unknown enum value falls back to linear");
    TEST_CHECK(motion::EaseOutQuart(0.5f) == 0.9375f,
               "ease: EaseOutQuart(0.5) is exactly 0.9375");
    TEST_CHECK(motion::EaseOutCubic(0.5f) == 0.875f,
               "ease: EaseOutCubic(0.5) is exactly 0.875");
    TEST_CHECK(motion::EaseInCubic(0.5f) == 0.125f,
               "ease: EaseInCubic(0.5) is exactly 0.125");
    TEST_CHECK(motion::EaseInOutCubic(0.5f) == 0.5f,
               "ease: EaseInOutCubic is symmetric at 0.5");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] motion clamps and easing curves passed." << std::endl;
    } else {
        std::cout << "[FAIL] motion clamps and easing curves: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---------------------------------------------------------------------------
// 1B motion probe promotion: Lerp / LerpColor
// ---------------------------------------------------------------------------

void TestMotionLerpAndColor() {
    std::cout << "[RUN] Testing motion Lerp and LerpColor..." << std::endl;
    const int failures_before = g_failed_count;

    TEST_CHECK(motion::Lerp(0.0f, 10.0f, 0.5f) == 5.0f, "lerp: float midpoint is 5");
    TEST_CHECK(motion::Lerp(0.0f, 10.0f, 0.0f) == 0.0f, "lerp: t = 0 returns a");
    TEST_CHECK(motion::Lerp(0.0f, 10.0f, 1.0f) == 10.0f, "lerp: t = 1 returns b");
    TEST_CHECK(motion::Lerp(0.0f, 10.0f, -1.0f) == 0.0f, "lerp: t < 0 clamps to a");
    TEST_CHECK(motion::Lerp(0.0f, 10.0f, 2.0f) == 10.0f, "lerp: t > 1 clamps to b");
    TEST_CHECK(motion::Lerp(5.0f, 5.0f, 0.5f) == 5.0f, "lerp: equal endpoints stay put");
    TEST_CHECK(motion::Lerp(0.0, 1.0, 0.25f) == 0.25, "lerp: double instantiation works");
    {
        const float neg_zero_case = motion::Lerp(0.0f, -1.0f, 0.0f);
        TEST_CHECK(neg_zero_case == 0.0f && !std::signbit(neg_zero_case),
                   "lerp: Lerp(0, -1, 0) is +0 (no negative zero)");
    }

    // ---- LerpColor: channels + alpha, clamp ends, operator== ------------
    {
        const motion::RgbF black{0.0f, 0.0f, 0.0f, 0.0f};
        const motion::RgbF white{1.0f, 1.0f, 1.0f, 1.0f};
        const motion::RgbF mid = motion::LerpColor(black, white, 0.5f);
        TEST_CHECK(mid == (motion::RgbF{0.5f, 0.5f, 0.5f, 0.5f}), "color: midpoint is exactly 0.5 in every channel");
        TEST_CHECK(std::fabs(mid.a - 0.5f) < 1e-6f, "color: alpha is interpolated too");

        const motion::RgbF from{0.2f, 0.4f, 0.6f, 0.0f};
        const motion::RgbF to{1.0f, 0.8f, 0.2f, 1.0f};
        const motion::RgbF quarter = motion::LerpColor(from, to, 0.25f);
        TEST_CHECK(std::fabs(quarter.r - 0.4f) < 1e-6f, "color: quarter red channel interpolates");
        TEST_CHECK(std::fabs(quarter.g - 0.5f) < 1e-6f, "color: quarter green channel interpolates");
        TEST_CHECK(std::fabs(quarter.b - 0.5f) < 1e-6f, "color: quarter blue channel interpolates");
        TEST_CHECK(std::fabs(quarter.a - 0.25f) < 1e-6f, "color: quarter alpha interpolates");

        const motion::RgbF clamped_lo = motion::LerpColor(from, to, -1.0f);
        TEST_CHECK(std::fabs(clamped_lo.r - from.r) < 1e-6f &&
                       std::fabs(clamped_lo.g - from.g) < 1e-6f &&
                       std::fabs(clamped_lo.b - from.b) < 1e-6f &&
                       std::fabs(clamped_lo.a - from.a) < 1e-6f,
                   "color: t < 0 clamps to from");
        const motion::RgbF clamped_hi = motion::LerpColor(from, to, 2.0f);
        TEST_CHECK(std::fabs(clamped_hi.r - to.r) < 1e-6f &&
                       std::fabs(clamped_hi.g - to.g) < 1e-6f &&
                       std::fabs(clamped_hi.b - to.b) < 1e-6f &&
                       std::fabs(clamped_hi.a - to.a) < 1e-6f,
                   "color: t > 1 clamps to to");
        TEST_CHECK(from == from, "color: operator== is reflexive");
        TEST_CHECK(!(quarter == to), "color: operator== distinguishes alpha");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] motion Lerp and LerpColor passed." << std::endl;
    } else {
        std::cout << "[FAIL] motion Lerp and LerpColor: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---------------------------------------------------------------------------
// 1B motion probe promotion: reduced-motion gate (EMEBALA_REDUCED_MOTION hook)
// ---------------------------------------------------------------------------

void TestMotionReducedMotionGate() {
    std::cout << "[RUN] Testing motion reduced-motion gate (env hook)..." << std::endl;
    const int failures_before = g_failed_count;

    ScopedReducedMotionEnv env(L"EMEBALA_REDUCED_MOTION");

    // ---- override 1 / 0 honored, raw probe reads the env first -----------
    env.Set(L"1");
    TEST_CHECK(motion::QueryReducedMotionOs() == 1, "reduced motion: override 1 is read by the raw OS probe");
    TEST_CHECK(motion::ReducedMotionEnabled(), "reduced motion: override 1 enables the gate");
    env.Set(L"0");
    TEST_CHECK(motion::QueryReducedMotionOs() == 0, "reduced motion: override 0 is read by the raw OS probe");
    TEST_CHECK(!motion::ReducedMotionEnabled(), "reduced motion: override 0 disables the gate");

    // ---- the relaxed-atomic cache holds until Invalidate -----------------
    env.Set(L"1");
    TEST_CHECK(motion::ReducedMotionEnabled(), "reduced motion: cache fills as true under override 1");
    env.SetRaw(L"0");
    TEST_CHECK(motion::QueryReducedMotionOs() == 0, "reduced motion: the raw probe follows the env immediately");
    TEST_CHECK(motion::ReducedMotionEnabled(), "reduced motion: the cached gate keeps the prior verdict until invalidated");
    motion::InvalidateReducedMotionCache();
    TEST_CHECK(!motion::ReducedMotionEnabled(), "reduced motion: cache invalidation re-reads the env (now 0)");
    motion::InvalidateReducedMotionCache();
    TEST_CHECK(!motion::ReducedMotionEnabled(), "reduced motion: invalidating without an env change keeps override 0");

    // ---- override cleared (and malformed) restores the OS value ----------
    env.Set(nullptr);
    TEST_CHECK(motion::ReducedMotionEnabled() == (motion::QueryReducedMotionOs() != 0),
               "reduced motion: override cleared restores the OS preference");
    env.Set(L"2");
    TEST_CHECK(motion::ReducedMotionEnabled() == (motion::QueryReducedMotionOs() != 0),
               "reduced motion: a non-0/1 override falls through to the OS preference");

    // ---- Tween snaps at Start while reduced motion is on -----------------
    env.Set(L"1");
    {
        motion::Tween t;
        t.Start(0.0f, 100.0f, 0.2f);
        TEST_CHECK(t.Settled(), "tween reduced motion: Start settles immediately");
        TEST_CHECK(t.Value() == 100.0f, "tween reduced motion: Start lands on `to`");
        TEST_CHECK(t.Progress() == 1.0f, "tween reduced motion: progress is exactly 1 after Start");
        TEST_CHECK(t.Duration() == 0.2f, "tween reduced motion: the configured duration is still reported");
        TEST_CHECK(t.Update(0.016f) == 100.0f, "tween reduced motion: Update holds the snapped value");
        motion::Tween back;
        back.Start(10.0f, 20.0f, 0.3f, motion::Easing::kOutBack);
        TEST_CHECK(back.Value() == 20.0f && back.Settled(), "tween reduced motion: OutBack snaps to `to` without overshoot");
    }

    // ---- mid-flight flip: gate checked in Update too ---------------------
    env.Set(L"0");
    {
        motion::Tween t;
        t.Start(0.0f, 100.0f, 0.2f, motion::Easing::kLinear);
        t.Update(0.05f);
        TEST_CHECK(!t.Settled(), "tween: animations-on env runs the tween (not settled after 50ms)");
        TEST_CHECK(t.Value() > 0.0f && t.Value() < 100.0f, "tween: animations-on mid-flight value lies between from and to");
        env.Set(L"1");
        t.Update(0.0f);
        TEST_CHECK(t.Settled() && t.Value() == 100.0f, "tween: flipping reduced motion mid-flight snaps and settles on Update");
    }

    // The scope destructor restores the previous env; verify the gate follows.
    env.Set(nullptr);
    TEST_CHECK(motion::ReducedMotionEnabled() == (motion::QueryReducedMotionOs() != 0),
               "reduced motion: OS value still restores after the tween legs");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] motion reduced-motion gate passed." << std::endl;
    } else {
        std::cout << "[FAIL] motion reduced-motion gate: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---------------------------------------------------------------------------
// 1B motion probe promotion: MotionClock QPC clamp + Resync
// ---------------------------------------------------------------------------

void TestMotionClockClamp() {
    std::cout << "[RUN] Testing motion clock QPC clamp..." << std::endl;
    const int failures_before = g_failed_count;

    const double t0 = motion::MotionNowSeconds();
    TEST_CHECK(t0 > 0.0, "clock: MotionNowSeconds reads a positive QPC timebase");
    const double t1 = motion::MotionNowSeconds();
    TEST_CHECK(t1 >= t0, "clock: MotionNowSeconds is monotonic");

    motion::MotionClock clock;
    const float first = clock.DeltaSeconds();
    TEST_CHECK(first >= 0.0f && first <= motion::kMaxStepSeconds,
               "clock: the constructor frame delta sits inside [0, kMaxStepSeconds]");
    TEST_CHECK(clock.Now() > 0.0, "clock: Now() reports the last sampled time");

    int inside = 0;
    for (int i = 0; i < 200; ++i) {
        const float d = clock.DeltaSeconds();
        TEST_CHECK(d >= 0.0f && d <= motion::kMaxStepSeconds,
                   "clock: every consecutive delta is clamped to [0, kMaxStepSeconds]");
        if (d >= 0.0f && d <= motion::kMaxStepSeconds) ++inside;
    }
    TEST_CHECK(inside == 200, "clock: all 200 consecutive deltas were inside the clamp band");

    ::Sleep(120);
    const float stalled = clock.DeltaSeconds();
    TEST_CHECK(stalled == motion::kMaxStepSeconds, "clock: a 120ms stall clamps to exactly kMaxStepSeconds");
    TEST_CHECK(stalled == 0.05f, "clock: kMaxStepSeconds is 0.05 seconds");

    ::Sleep(60);
    clock.Resync();
    const float after_resync = clock.DeltaSeconds();
    TEST_CHECK(after_resync >= 0.0f && after_resync < motion::kMaxStepSeconds,
               "clock: Resync drops the accumulated gap to a near-zero frame");
    TEST_CHECK(clock.Now() > t0, "clock: Now() advances after a resync");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] motion clock QPC clamp passed." << std::endl;
    } else {
        std::cout << "[FAIL] motion clock QPC clamp: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---------------------------------------------------------------------------
// 1B motion probe promotion: Spring1D closed forms, settle times, guards
// ---------------------------------------------------------------------------

void TestMotionSpring() {
    std::cout << "[RUN] Testing motion Spring1D closed form and settle times..." << std::endl;
    const int failures_before = g_failed_count;
    const float nan = static_cast<float>(NAN);

    // ---- default construction + parameter accessors ----------------------
    {
        motion::Spring1D s;
        TEST_CHECK(s.Position() == 0.0f && s.Velocity() == 0.0f && s.Target() == 0.0f,
                   "spring: default spring rests at the origin");
        TEST_CHECK(std::fabs(s.Stiffness() - 320.0f) < 1e-3f, "spring: default stiffness is 320");
        TEST_CHECK(s.DampingRatio() == 1.0f, "spring: default damping ratio is critical (1.0)");
        TEST_CHECK(std::fabs(s.Omega() - std::sqrt(320.0f)) < 1e-4f, "spring: omega is sqrt(k)");
    }

    // ---- Reset / ResetTo / offset form -----------------------------------
    {
        motion::Spring1D s(100.0f, 0.7f);
        s.Reset(10.0f, 2.0f);
        TEST_CHECK(s.Position() == 10.0f && s.Velocity() == 2.0f && s.Target() == 0.0f,
                   "spring: Reset seeds state with rest target 0");
        TEST_CHECK(s.Offset() == 10.0f, "spring: Reset offset equals |x - target|");
        s.ResetTo(5.0f, 1.0f, 20.0f);
        TEST_CHECK(s.Position() == 5.0f && s.Velocity() == 1.0f && s.Target() == 20.0f,
                   "spring: ResetTo seeds state with an explicit target");
        TEST_CHECK(s.Offset() == 15.0f, "spring: ResetTo offset equals |x - target|");
    }

    // ---- step-count independence: 1 x 50ms == 50 x 1ms -------------------
    {
        motion::Spring1D one(380.0f, 0.92f);
        motion::Spring1D fifty(380.0f, 0.92f);
        one.ResetTo(100.0f, 0.0f, 0.0f);
        fifty.ResetTo(100.0f, 0.0f, 0.0f);
        const float a = one.Update(0.05f);
        float b = 0.0f;
        for (int i = 0; i < 50; ++i) b = fifty.Update(0.001f);
        TEST_CHECK(std::fabs(a - b) <= 1e-6f,
                   "spring: one 50ms step equals fifty 1ms steps (step-count independence)");
        TEST_CHECK(std::fabs(one.Velocity() - fifty.Velocity()) <= 1e-3f,
                   "spring: velocity is also step-count independent");
    }

    // ---- critical branch: exact hand-computed closed form ----------------
    {
        motion::Spring1D crit(320.0f, 1.0f);
        crit.ResetTo(10.0f, 0.0f, 0.0f);
        const float p = crit.Update(0.05f);
        const double w = std::sqrt(320.0);
        const double t = 0.05;
        const double expected = 10.0 * std::exp(-w * t) * (1.0 + w * t);
        TEST_CHECK(std::fabs(static_cast<double>(p) - expected) < 1e-5,
                   "spring: critical branch matches the hand-computed closed form");
        const double expected_v = 10.0 * std::exp(-w * t) * (-w * w * t);
        TEST_CHECK(std::fabs(static_cast<double>(crit.Velocity()) - expected_v) < 1e-3,
                   "spring: critical velocity matches the closed-form derivative");

        motion::Spring1D band_hi(320.0f, 1.0005f);
        band_hi.ResetTo(10.0f, 0.0f, 0.0f);
        const float p_hi = band_hi.Update(0.05f);
        TEST_CHECK(p_hi == p, "spring: zeta = 1.0005 uses the exact critical branch");
        motion::Spring1D band_lo(320.0f, 0.9995f);
        band_lo.ResetTo(10.0f, 0.0f, 0.0f);
        const float p_lo = band_lo.Update(0.05f);
        TEST_CHECK(p_lo == p, "spring: zeta = 0.9995 uses the exact critical branch");
    }

    // ---- under-damped branch: decaying-sinusoid closed form --------------
    {
        motion::Spring1D s(100.0f, 0.5f);
        s.ResetTo(10.0f, 0.0f, 0.0f);
        const float p = s.Update(0.05f);
        const double omega = 10.0;
        const double lambda = 5.0;
        const double u0 = 10.0;
        const double v0 = 0.0;
        const double t = 0.05;
        const double wd = omega * std::sqrt(1.0 - 0.25);
        const double decay = std::exp(-lambda * t);
        const double cs = std::cos(wd * t);
        const double sn = std::sin(wd * t);
        const double b = (v0 + lambda * u0) / wd;
        const double expected = decay * (u0 * cs + b * sn);
        const double expected_v =
            decay * (v0 * cs - ((lambda * v0 + omega * omega * u0) / wd) * sn);
        TEST_CHECK(std::fabs(static_cast<double>(p) - expected) < 1e-4,
                   "spring: under-damped branch matches the decaying-sinusoid closed form");
        TEST_CHECK(std::fabs(static_cast<double>(s.Velocity()) - expected_v) < 1e-4,
                   "spring: under-damped velocity matches the closed form");
        for (int i = 0; i < 400; ++i) s.Update(0.05f);
        TEST_CHECK(std::isfinite(s.Position()) && std::isfinite(s.Velocity()) && s.Settled(1e-3f),
                   "spring: under-damped converges to finite rest");
    }

    // ---- over-damped branch: exponential-sum closed form -----------------
    {
        motion::Spring1D s(100.0f, 2.0f);
        s.ResetTo(10.0f, 0.0f, 0.0f);
        const float p = s.Update(0.05f);
        const double omega = 10.0;
        const double lambda = 20.0;
        const double u0 = 10.0;
        const double v0 = 0.0;
        const double t = 0.05;
        const double sv = omega * std::sqrt(4.0 - 1.0);
        const double a = -lambda + sv;
        const double bb = -lambda - sv;
        const double e1 = std::exp(a * t);
        const double e2 = std::exp(bb * t);
        const double cosh_like = 0.5 * (e1 + e2);
        const double sinh_like = 0.5 * (e1 - e2);
        const double expected = cosh_like * u0 + sinh_like * ((v0 + lambda * u0) / sv);
        const double expected_v =
            cosh_like * v0 - sinh_like * ((lambda * v0 + omega * omega * u0) / sv);
        TEST_CHECK(std::fabs(static_cast<double>(p) - expected) < 1e-4,
                   "spring: over-damped branch matches the exponential-sum closed form");
        TEST_CHECK(std::fabs(static_cast<double>(s.Velocity()) - expected_v) < 1e-4,
                   "spring: over-damped velocity matches the closed form");
        for (int i = 0; i < 200; ++i) s.Update(0.05f);
        TEST_CHECK(std::isfinite(s.Position()) && std::isfinite(s.Velocity()) && s.Settled(1e-3f),
                   "spring: over-damped converges to finite rest");
    }

    // ---- degenerate / hostile parameters are finite ----------------------
    {
        motion::Spring1D s(0.0f, 0.5f);
        TEST_CHECK(std::fabs(s.Stiffness() - 1e-6f) <= 1e-9f,
                   "spring: k <= 0 clamps to the 1e-6 finite floor");
        TEST_CHECK(std::fabs(s.Omega() - 0.001f) < 1e-6f,
                   "spring: omega is sqrt of the clamped stiffness (0.001)");
        s.Reset(10.0f, 0.0f);
        for (int i = 0; i < 500; ++i) s.Update(0.05f);
        TEST_CHECK(std::isfinite(s.Position()) && std::isfinite(s.Velocity()),
                   "spring: degenerate k settles to finite values");

        motion::Spring1D nan_k(nan, nan);
        TEST_CHECK(std::fabs(nan_k.Stiffness() - 1e-6f) <= 1e-9f,
                   "spring: NaN stiffness clamps to the finite floor");
        TEST_CHECK(nan_k.DampingRatio() == 1.0f, "spring: NaN damping ratio clamps to 1.0");

        motion::Spring1D neg_z(320.0f, -1.0f);
        TEST_CHECK(neg_z.DampingRatio() == 1.0f, "spring: negative damping ratio clamps to 1.0");
        motion::Spring1D huge_z(320.0f, 100.0f);
        TEST_CHECK(huge_z.DampingRatio() == 64.0f, "spring: damping ratio caps at 64");
    }

    // ---- NaN target / NaN state / NaN and negative dt are rejected -------
    {
        motion::Spring1D s(320.0f, 0.92f);
        s.ResetTo(5.0f, 0.0f, 20.0f);
        s.SetTarget(nan);
        TEST_CHECK(s.Target() == 20.0f, "spring: SetTarget(NaN) keeps the previous target");
        const float p_before = s.Position();
        TEST_CHECK(s.Update(nan) == p_before, "spring: NaN dt is rejected (position unchanged)");
        TEST_CHECK(s.Update(-1.0f) == p_before, "spring: negative dt is rejected (position unchanged)");
        TEST_CHECK(s.Update(0.0f) == p_before, "spring: zero dt is rejected (position unchanged)");

        motion::Spring1D seeded;
        seeded.ResetTo(nan, nan, nan);
        TEST_CHECK(seeded.Position() == 0.0f && seeded.Velocity() == 0.0f && seeded.Target() == 0.0f,
                   "spring: NaN initial state falls back to zero");
        TEST_CHECK(std::isfinite(seeded.Update(0.05f)),
                   "spring: a NaN-seeded spring still produces a finite step");
    }

    // ---- SnapToTarget: direct 1:1 tracking and settled truth -------------
    {
        motion::Spring1D s(380.0f, 0.92f);
        s.ResetTo(100.0f, 30.0f, 40.0f);
        s.SnapToTarget();
        TEST_CHECK(s.Position() == 40.0f, "spring: SnapToTarget jumps to the target");
        TEST_CHECK(s.Velocity() == 0.0f, "spring: SnapToTarget zeroes velocity");
        TEST_CHECK(s.Settled(), "spring: SnapToTarget reports Settled() at the default eps");
        TEST_CHECK(s.Settled(0.0f), "spring: SnapToTarget leaves exactly zero offset and velocity");
        TEST_CHECK(s.Offset() == 0.0f, "spring: Offset() is zero after SnapToTarget");
        TEST_CHECK(s.Update(0.05f) == 40.0f && s.Position() == 40.0f && s.Velocity() == 0.0f,
                   "spring: SnapToTarget tracks the target 1:1 afterwards");
    }

    // ---- SetTarget continuity + Offset() --------------------------------
    {
        motion::Spring1D s(380.0f, 0.92f);
        s.ResetTo(0.0f, 0.0f, 100.0f);
        for (int i = 0; i < 5; ++i) s.Update(0.016f);
        const float p_before = s.Position();
        const float v_before = s.Velocity();
        s.SetTarget(0.0f);
        TEST_CHECK(s.Position() == p_before && s.Velocity() == v_before,
                   "spring: SetTarget keeps position and velocity continuous");
        TEST_CHECK(s.Target() == 0.0f, "spring: SetTarget stores the new target");
        TEST_CHECK(std::fabs(s.Offset() - std::fabs(s.Position() - s.Target())) < 1e-5f,
                   "spring: Offset() equals |position - target|");
    }

    // ---- dt clamp: > 50ms and +inf both clamp to 50ms --------------------
    {
        motion::Spring1D a(320.0f, 0.92f);
        motion::Spring1D b(320.0f, 0.92f);
        motion::Spring1D inf(320.0f, 0.92f);
        a.ResetTo(100.0f, 0.0f, 0.0f);
        b.ResetTo(100.0f, 0.0f, 0.0f);
        inf.ResetTo(100.0f, 0.0f, 0.0f);
        const float pa = a.Update(0.05f);
        const float pb = b.Update(0.2f);
        TEST_CHECK(std::fabs(pa - pb) <= 1e-6f, "spring: dt above kMaxStepSeconds clamps to 50ms");
        const float pi = inf.Update(std::numeric_limits<float>::infinity());
        TEST_CHECK(std::isfinite(pi) && std::fabs(pi - pa) <= 1e-6f,
                   "spring: +inf dt clamps like 50ms and stays finite");
    }

    // ---- settle times (the 1B report's measured tick counts) -------------
    {
        motion::Spring1D s(380.0f, 0.92f);
        s.ResetTo(100.0f, 0.0f, 0.0f);
        for (int i = 0; i < 25; ++i) s.Update(0.0156f);
        TEST_CHECK(!s.Settled(0.5f),
                   "spring: 100 DIP spring is not yet Settled(0.5) at 25 x 15.6ms ticks (390ms)");
        TEST_CHECK(s.Settled(1.0f),
                   "spring: 100 DIP spring already meets Settled(1.0) at 25 ticks");
        s.Update(0.0156f);
        TEST_CHECK(s.Settled(0.5f),
                   "spring: 100 DIP spring meets Settled(0.5) at 26 x 15.6ms ticks (416ms)");

        motion::Spring1D pill(380.0f, 0.92f);
        pill.ResetTo(40.0f, 0.0f, 0.0f);
        for (int i = 0; i < 24; ++i) pill.Update(0.0156f);
        TEST_CHECK(!pill.Settled(0.5f),
                   "spring: 40 DIP pill morph is not yet Settled(0.5) at 24 ticks");
        pill.Update(0.0156f);
        TEST_CHECK(pill.Settled(0.5f),
                   "spring: 40 DIP pill morph meets Settled(0.5) at 25 ticks (400ms)");

        motion::Spring1D loose(380.0f, 0.92f);
        loose.ResetTo(40.0f, 0.0f, 0.0f);
        for (int i = 0; i < 22; ++i) loose.Update(0.0156f);
        TEST_CHECK(!loose.Settled(2.0f),
                   "spring: 40 DIP pill morph with Settled(2.0) is not yet settled at 22 ticks");
        loose.Update(0.0156f);
        TEST_CHECK(loose.Settled(2.0f),
                   "spring: 40 DIP pill morph with Settled(2.0) settles at 23 ticks");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] motion Spring1D closed form and settle times passed." << std::endl;
    } else {
        std::cout << "[FAIL] motion Spring1D closed form and settle times: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---------------------------------------------------------------------------
// 1B motion probe promotion: Tween
// ---------------------------------------------------------------------------

void TestMotionTween() {
    std::cout << "[RUN] Testing motion Tween..." << std::endl;
    const int failures_before = g_failed_count;
    const float nan = static_cast<float>(NAN);

    // The normal-path tween legs must run with the gate pinned OFF through the
    // env hook: a machine with Windows animations disabled (or an inherited
    // EMEBALA_REDUCED_MOTION) would otherwise snap every Start().
    ScopedReducedMotionEnv env(L"EMEBALA_REDUCED_MOTION");
    env.Set(L"0");

    {
        motion::Tween t;
        TEST_CHECK(t.Settled() && t.Value() == 0.0f && t.Progress() == 1.0f && t.Duration() == 0.0f,
                   "tween: default-constructed tween is settled at 0 with duration 0");
    }
    {
        motion::Tween t;
        t.Start(0.0f, 100.0f, 0.2f);
        TEST_CHECK(t.Duration() == 0.2f, "tween: Start records the duration");
        TEST_CHECK(!t.Settled(), "tween: a fresh tween is not settled");
        TEST_CHECK(t.Progress() == 0.0f && t.Value() == 0.0f,
                   "tween: a fresh tween opens at from with progress 0");
        t.Update(0.05f);
        TEST_CHECK(std::fabs(t.Progress() - 0.25f) < 1e-5f,
                   "tween: one 50ms step of a 200ms tween is 25% progress");
        TEST_CHECK(std::fabs(t.Value() - 100.0f * motion::EaseOutQuart(0.25f)) < 1e-3f,
                   "tween: value follows the default OutQuart easing");
        t.Update(0.05f);
        TEST_CHECK(std::fabs(t.Value() - 100.0f * motion::EaseOutQuart(0.5f)) < 1e-3f,
                   "tween: midpoint matches 100 * EaseOutQuart(0.5) = 93.75");
        TEST_CHECK(motion::EaseOutQuart(0.5f) == 0.9375f, "tween: EaseOutQuart(0.5) is exactly 0.9375");
        t.Update(0.05f);
        t.Update(0.05f);
        TEST_CHECK(t.Settled(), "tween: four 50ms steps settle a 200ms tween");
        TEST_CHECK(t.Value() == 100.0f && t.Progress() == 1.0f,
                   "tween: a settled tween equals its `to` value exactly");
    }
    {
        motion::Tween t;
        t.Start(0.0f, 100.0f, 0.2f, motion::Easing::kLinear);
        t.Update(0.05f);
        t.Update(0.05f);
        TEST_CHECK(std::fabs(t.Value() - 50.0f) < 1e-3f, "tween: linear midpoint value is 50");
        TEST_CHECK(std::fabs(t.Progress() - 0.5f) < 1e-5f, "tween: linear midpoint progress is 0.5");
    }
    {
        motion::Tween t;
        t.Start(0.0f, 100.0f, 1.0f, motion::Easing::kLinear);
        t.Update(0.5f);
        TEST_CHECK(std::fabs(t.Progress() - 0.05f) < 1e-5f,
                   "tween: dt above kMaxStepSeconds clamps to 50ms per Update");
        TEST_CHECK(std::fabs(t.Value() - 5.0f) < 1e-3f,
                   "tween: clamped dt yields 5% of the linear value");
    }
    {
        motion::Tween t;
        t.Start(0.0f, 100.0f, 0.2f, motion::Easing::kLinear);
        t.Update(nan);
        TEST_CHECK(t.Progress() == 0.0f && std::isfinite(t.Value()),
                   "tween: NaN dt is ignored and the value stays finite");
        t.Update(-1.0f);
        TEST_CHECK(t.Progress() == 0.0f, "tween: negative dt is ignored");
    }
    {
        motion::Tween t;
        t.Start(5.0f, 9.0f, 0.0f);
        TEST_CHECK(t.Duration() == 0.0f, "tween: zero duration stays zero");
        TEST_CHECK(t.Settled() && t.Value() == 9.0f && t.Progress() == 1.0f,
                   "tween: zero duration snaps to `to`");
        t.Start(5.0f, 9.0f, -2.0f);
        TEST_CHECK(t.Duration() == 0.0f && t.Settled() && t.Value() == 9.0f,
                   "tween: negative duration clamps to zero and snaps");
    }
    {
        motion::Tween t;
        t.Start(0.0f, 100.0f, 0.25f, motion::Easing::kOutBack);
        t.Update(0.05f);
        t.Update(0.05f);
        t.Update(0.05f);
        TEST_CHECK(std::fabs(t.Progress() - 0.6f) < 1e-5f,
                   "tween: three 50ms steps of a 250ms tween is 60% progress");
        TEST_CHECK(t.Value() > 100.0f && !t.Settled(),
                   "tween: OutBack overshoots past `to` at 60% (micro-pop)");
        t.Update(0.05f);
        t.Update(0.05f);
        TEST_CHECK(t.Settled() && t.Value() == 100.0f,
                   "tween: OutBack lands exactly on `to` when settled");
    }
    {
        motion::Tween t;
        t.Start(0.0f, 100.0f, 0.2f, motion::Easing::kLinear);
        t.Update(0.05f);
        t.Start(50.0f, 150.0f, 0.1f, motion::Easing::kLinear);
        TEST_CHECK(t.Progress() == 0.0f && t.Value() == 50.0f && !t.Settled(),
                   "tween: a new Start restarts from the new `from`");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] motion Tween passed." << std::endl;
    } else {
        std::cout << "[FAIL] motion Tween: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---------------------------------------------------------------------------
// 1C AnimationScheduler: register/unregister auto-kill on a real HWND
// ---------------------------------------------------------------------------

void TestAnimationScheduler() {
    std::cout << "[RUN] Testing animation scheduler (real offscreen HWND, auto-kill)..." << std::endl;
    const int failures_before = g_failed_count;
    const UINT_PTR kTimerId = AnimationScheduler::kTimerId;

    // Normal-tick legs pin the reduced-motion gate OFF through the env hook so
    // the verdicts do not depend on the machine's SPI_GETCLIENTAREAANIMATION
    // value; the reduced-motion leg below sets it ON and restores this state.
    ScopedReducedMotionEnv env(L"EMEBALA_REDUCED_MOTION");
    env.Set(L"0");

    // ---- (a) direct timer-arm evidence: Register arms, last Unregister kills
    {
        SchedulerTestWindow win;
        TEST_CHECK(win.valid(), "scheduler: the offscreen test window is created");
        AnimationScheduler sched;
        win.Bind(&sched);
        sched.Attach(win.hwnd());
        TEST_CHECK(::KillTimer(win.hwnd(), kTimerId) == 0,
                   "scheduler: Attach with no registrations arms no timer");
        const int id = sched.Register([](float) {});
        TEST_CHECK(id != AnimationScheduler::kInvalidId, "scheduler: Register returns a valid id");
        TEST_CHECK(::KillTimer(win.hwnd(), kTimerId) != 0,
                   "scheduler: Register arms the single owner timer (KillTimer probe sees it)");
        sched.Unregister(id);
        TEST_CHECK(::KillTimer(win.hwnd(), kTimerId) == 0,
                   "scheduler: the last Unregister kills the owner WM_TIMER");
        sched.Detach();
        win.Unbind();
    }

    // ---- (b) tick loop, auto-kill on last unregister, re-arm on Register --
    {
        SchedulerTestWindow win;
        AnimationScheduler sched;
        win.Bind(&sched);
        sched.Attach(win.hwnd());
        int a = 0;
        int b = 0;
        int bad_dt = 0;
        const int id_a = sched.Register([&](float dt) {
            ++a;
            if (!(dt >= 0.0f && dt <= motion::kMaxStepSeconds)) ++bad_dt;
        });
        const int id_b = sched.Register([&](float dt) {
            ++b;
            if (!(dt >= 0.0f && dt <= motion::kMaxStepSeconds)) ++bad_dt;
        });
        TEST_CHECK(id_a != AnimationScheduler::kInvalidId && id_b != AnimationScheduler::kInvalidId &&
                       id_a != id_b,
                   "scheduler: two registrations get distinct valid ids");
        TEST_CHECK(sched.Register(AnimationScheduler::Callback{}) == AnimationScheduler::kInvalidId,
                   "scheduler: an empty callback is rejected with kInvalidId");

        const bool ticked = PumpUntilPredicate([&] { return a >= 1 && b >= 1; }, 1500);
        TEST_CHECK(ticked, "scheduler: WM_TIMER ticks reach the registered callbacks");
        TEST_CHECK(a == b, "scheduler: each tick dispatches every live registration once");
        TEST_CHECK(bad_dt == 0, "scheduler: normal-tick dt stays inside [0, kMaxStepSeconds]");

        sched.Unregister(id_b);
        const int a_before = a;
        const bool kept_ticking = PumpUntilPredicate([&] { return a > a_before; }, 1500);
        TEST_CHECK(kept_ticking, "scheduler: the timer keeps ticking while one registration remains");
        TEST_CHECK(b == a_before, "scheduler: the unregistered callback stops receiving ticks");

        sched.Unregister(id_a);
        TEST_CHECK(::KillTimer(win.hwnd(), kTimerId) == 0,
                   "scheduler: the last Unregister kills the owner WM_TIMER immediately");
        const int a_frozen = a;
        PumpForMs(100);
        TEST_CHECK(a == a_frozen, "scheduler: no callback fires after the last Unregister");

        int c = 0;
        const int id_c = sched.Register([&](float) { ++c; });
        TEST_CHECK(id_c > id_b, "scheduler: re-Register after auto-kill returns a fresh id");
        const bool rearmed = PumpUntilPredicate([&] { return c >= 1; }, 1500);
        TEST_CHECK(rearmed, "scheduler: re-Register after auto-kill re-arms the timer");
        sched.Unregister(id_c);
        TEST_CHECK(::KillTimer(win.hwnd(), kTimerId) == 0,
                   "scheduler: the last Unregister kills the re-armed timer");
        sched.Detach();
        win.Unbind();
    }

    // ---- (c) Detach kills + clears; same-owner re-Attach preserves ---------
    {
        SchedulerTestWindow win;
        AnimationScheduler sched;
        win.Bind(&sched);
        sched.Attach(win.hwnd());
        const int id = sched.Register([](float) {});
        TEST_CHECK(id != AnimationScheduler::kInvalidId,
                   "scheduler: Register on an attached owner succeeds");
        sched.Attach(win.hwnd());
        TEST_CHECK(::KillTimer(win.hwnd(), kTimerId) != 0,
                   "scheduler: re-Attach to the same owner keeps the timer armed");
        sched.Detach();
        TEST_CHECK(::KillTimer(win.hwnd(), kTimerId) == 0,
                   "scheduler: Detach kills the owner timer");
        sched.Attach(win.hwnd());
        TEST_CHECK(::KillTimer(win.hwnd(), kTimerId) == 0,
                   "scheduler: Detach cleared the registrations (re-Attach arms nothing)");
        sched.Unregister(id);
        sched.Detach();
        win.Unbind();
    }

    // ---- (c2) registration made while detached survives Attach -------------
    // 261227 FR-W1-1: registrations belong to the scheduler, not to its owner.
    {
        AnimationScheduler sched;
        int calls = 0;
        const int id = sched.Register([&](float) { ++calls; });
        TEST_CHECK(id != AnimationScheduler::kInvalidId,
                   "scheduler: Register before Attach is accepted with a valid id");
        SchedulerTestWindow win;
        win.Bind(&sched);
        TEST_CHECK(::KillTimer(win.hwnd(), kTimerId) == 0,
                   "scheduler: a detached scheduler owns no window timer");
        sched.Attach(win.hwnd());
        const bool ticked = PumpUntilPredicate([&] { return calls >= 1; }, 1500);
        TEST_CHECK(ticked,
                   "scheduler: Attach preserves a pre-Attach registration and delivers its callback");
        TEST_CHECK(::KillTimer(win.hwnd(), kTimerId) != 0,
                   "scheduler: the preserved pre-Attach registration keeps the owner timer armed");
        sched.Unregister(id);
        sched.Detach();
        win.Unbind();
    }

    // ---- (d) reduced motion delivers a synchronous terminal tick ----------
    // 261227 FR-W1-1: Register must not arm SetTimer in reduced-motion mode.
    {
        ScopedReducedMotionEnv reduced_env(L"EMEBALA_REDUCED_MOTION");
        reduced_env.Set(L"1");
        TEST_CHECK(motion::ReducedMotionEnabled(),
                   "scheduler reduced motion: the env hook pins the gate on");

        SchedulerTestWindow win;
        AnimationScheduler sched;
        win.Bind(&sched);
        sched.Attach(win.hwnd());
        int count = 0;
        float seen_dt = -1.0f;
        float seen_spring = -1.0f;
        float seen_tween = -1.0f;
        motion::Spring1D spring(380.0f, 0.92f);
        spring.Reset(100.0f, 0.0f);
        motion::Tween tween;
        tween.Start(0.0f, 100.0f, 0.2f);
        const int id = sched.Register([&](float dt) {
            ++count;
            seen_dt = dt;
            if (motion::ReducedMotionEnabled()) spring.SnapToTarget();
            else spring.Update(dt);
            seen_spring = spring.Position();
            seen_tween = tween.Update(dt);
        });
        TEST_CHECK(id != AnimationScheduler::kInvalidId,
                   "scheduler reduced motion: Register succeeds");
        TEST_CHECK(count == 1,
                   "scheduler reduced motion: Register delivers its terminal tick synchronously");
        TEST_CHECK(::KillTimer(win.hwnd(), kTimerId) == 0,
                   "scheduler reduced motion: Register arms zero WM_TIMER in reduced-motion mode");
        TEST_CHECK(std::isfinite(seen_dt) && seen_dt > 0.0f &&
                       seen_dt == AnimationScheduler::kReducedMotionFinalDtSeconds,
                   "scheduler reduced motion: the terminal tick delivers a finite positive dt");
        TEST_CHECK(seen_spring == 0.0f && seen_tween == 100.0f,
                   "scheduler reduced motion: snap consumers reach their exact targets");
        const LRESULT handled =
            ::SendMessageW(win.hwnd(), WM_TIMER, static_cast<WPARAM>(kTimerId), 0);
        TEST_CHECK(handled == 0,
                   "scheduler reduced motion: the owner WndProc consumes the scheduler WM_TIMER");
        TEST_CHECK(count == 1,
                   "scheduler reduced motion: a stale WM_TIMER after the terminal tick dispatches nothing");
        PumpForMs(80);
        TEST_CHECK(count == 1,
                   "scheduler reduced motion: no sustained reduced-motion timer remains");
        const int id2 = sched.Register([&](float) { ++count; });
        TEST_CHECK(id2 != AnimationScheduler::kInvalidId,
                   "scheduler reduced motion: a later Register succeeds");
        TEST_CHECK(count == 2,
                   "scheduler reduced motion: the later Register delivers only its own terminal tick");
        TEST_CHECK(::KillTimer(win.hwnd(), kTimerId) == 0,
                   "scheduler reduced motion: the later Register also arms zero WM_TIMER");
        sched.Unregister(id2);
        sched.Unregister(id);
        TEST_CHECK(::KillTimer(win.hwnd(), kTimerId) == 0,
                   "scheduler reduced motion: unregistering the remaining entries leaves no timer");
        sched.Detach();
        win.Unbind();
    }
    TEST_CHECK(motion::ReducedMotionEnabled() == (motion::QueryReducedMotionOs() != 0),
               "scheduler reduced motion: the env hook is restored after the leg");

    // ---- (e) mutation-safe dispatch + exception containment ---------------
    {
        SchedulerTestWindow win;
        AnimationScheduler sched;
        win.Bind(&sched);
        sched.Attach(win.hwnd());
        int throw_count = 0;
        int self_calls = 0;
        int tail_calls = 0;
        int self_id = 0;
        const int throw_id = sched.Register([&](float) {
            ++throw_count;
            throw 7;
        });
        const int self_registered = sched.Register([&](float) {
            ++self_calls;
            sched.Unregister(self_id);
        });
        self_id = self_registered;
        const int tail_id = sched.Register([&](float) { ++tail_calls; });
        TEST_CHECK(throw_id != AnimationScheduler::kInvalidId &&
                       self_registered != AnimationScheduler::kInvalidId &&
                       tail_id != AnimationScheduler::kInvalidId,
                   "scheduler: mutation-safety fixture registrations succeed");
        ::SendMessageW(win.hwnd(), WM_TIMER, static_cast<WPARAM>(kTimerId), 0);
        TEST_CHECK(throw_count == 1, "scheduler: a throwing callback is invoked once and contained");
        TEST_CHECK(self_calls == 1 && tail_calls == 1,
                   "scheduler: self-unregister during dispatch does not disturb later callbacks");
        TEST_CHECK(::KillTimer(win.hwnd(), kTimerId) != 0,
                   "scheduler: surviving registrations re-arm the timer after dispatch");
        ::SendMessageW(win.hwnd(), WM_TIMER, static_cast<WPARAM>(kTimerId), 0);
        TEST_CHECK(throw_count == 1,
                   "scheduler: the throwing registration was removed after its exception");
        TEST_CHECK(self_calls == 1, "scheduler: the self-unregistered callback does not fire again");
        TEST_CHECK(tail_calls == 2, "scheduler: the remaining callback keeps ticking");
        TEST_CHECK(!sched.HandleMessage(win.hwnd(), WM_PAINT, 0, 0),
                   "scheduler: HandleMessage ignores non-WM_TIMER messages");
        TEST_CHECK(!sched.HandleMessage(win.hwnd(), WM_TIMER, 0x1234, 0),
                   "scheduler: HandleMessage ignores other timer ids");
        TEST_CHECK(!sched.HandleMessage(nullptr, WM_TIMER, static_cast<WPARAM>(kTimerId), 0),
                   "scheduler: HandleMessage ignores other windows");
        sched.Unregister(tail_id);
        TEST_CHECK(::KillTimer(win.hwnd(), kTimerId) == 0,
                   "scheduler: the last Unregister kills the timer after the dispatch leg");
        sched.Detach();
        win.Unbind();
        AnimationScheduler detached;
        TEST_CHECK(!detached.HandleMessage(win.hwnd(), WM_TIMER, static_cast<WPARAM>(kTimerId), 0),
                   "scheduler: a detached scheduler claims no messages");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] animation scheduler passed." << std::endl;
    } else {
        std::cout << "[FAIL] animation scheduler: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---------------------------------------------------------------------------
// Wave 1 foundation source pins: 1E icons, 1F layered renderer, 1G theme,
// 1H dialog chrome kit
// ---------------------------------------------------------------------------

void TestWave1SourcePins() {
    std::cout << "[RUN] Testing 261227 Wave 1 foundation source pins..." << std::endl;
    const int failures_before = g_failed_count;

    // ---- 1F: LayeredD2DRenderer::PresentAt + ReallocateBuffer guards -----
    {
        std::string hpp;
        std::string cpp;
        const bool readable = ReadSource(L"src\\ui\\layered_renderer.hpp", hpp) &&
                              ReadSource(L"src\\ui\\layered_renderer.cpp", cpp);
        TEST_CHECK(readable, "pin 1F: layered_renderer.hpp/.cpp are readable");
        if (readable) {
            TEST_CHECK(hpp.find("bool PresentAt(HWND hwnd, const POINT& pt_dst, UINT width, UINT height,") !=
                           std::string::npos,
                       "pin 1F: the header declares PresentAt(hwnd, pt_dst, width, height, alpha)");
            TEST_CHECK(hpp.find("PresentAt(") != std::string::npos &&
                           hpp.find("BYTE alpha);") != std::string::npos,
                       "pin 1F: PresentAt keeps its BYTE alpha parameter");
            const std::string present_at =
                BodyUntilClosingBrace(cpp, "bool LayeredD2DRenderer::PresentAt(");
            TEST_CHECK(!present_at.empty(), "pin 1F: PresentAt is defined in layered_renderer.cpp");
            TEST_CHECK(present_at.find("UpdateLayeredWindow(") != std::string::npos,
                       "pin 1F: PresentAt commits through UpdateLayeredWindow");
            TEST_CHECK(present_at.find("ULW_ALPHA") != std::string::npos,
                       "pin 1F: PresentAt presents with ULW_ALPHA");
            TEST_CHECK(present_at.find("ptDst = pt_dst;") != std::string::npos,
                       "pin 1F: PresentAt presents at the explicit destination");
            TEST_CHECK(present_at.find("GetWindowRect(") == std::string::npos,
                       "pin 1F: PresentAt never derives the destination from GetWindowRect");
            TEST_CHECK(present_at.find("ReallocateBuffer") == std::string::npos &&
                           present_at.find("BindDC") == std::string::npos &&
                           present_at.find("CreateTarget") == std::string::npos,
                       "pin 1F: PresentAt is compositor-only (no reallocation, no target bind)");
            TEST_CHECK(present_at.find("return ok != FALSE;") != std::string::npos,
                       "pin 1F: PresentAt returns UpdateLayeredWindow's BOOL");
            TEST_CHECK(present_at.find("AC_SRC_OVER") != std::string::npos &&
                           present_at.find("AC_SRC_ALPHA") != std::string::npos,
                       "pin 1F: PresentAt blends AC_SRC_OVER/AC_SRC_ALPHA like Present");

            const std::string realloc_buf =
                BodyUntilClosingBrace(cpp, "void LayeredD2DRenderer::ReallocateBuffer(");
            TEST_CHECK(!realloc_buf.empty(), "pin 1F: ReallocateBuffer is defined in layered_renderer.cpp");
            TEST_CHECK(realloc_buf.find("if (width <= 0 || height <= 0)") != std::string::npos,
                       "pin 1F: ReallocateBuffer rejects non-positive sizes");
            TEST_CHECK(realloc_buf.find("if (bitmap_ && width == buffer_width_ && height == buffer_height_ &&") !=
                               std::string::npos &&
                           realloc_buf.find("dpi == buffer_dpi_)") != std::string::npos,
                       "pin 1F: ReallocateBuffer keeps the unchanged (width,height,dpi) triple guard");
            TEST_CHECK(realloc_buf.find("if (!bind || !target_ || target_bound_)") != std::string::npos &&
                           realloc_buf.find("return; // nothing requested, nothing to bind, or already bound") !=
                               std::string::npos,
                       "pin 1F: the unchanged-triple early return covers !bind / no target / already-bound");
            TEST_CHECK(realloc_buf.find("target_->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));") !=
                               std::string::npos &&
                           realloc_buf.find("BindDC(mem_dc_, &rcSame)") != std::string::npos &&
                           realloc_buf.find("target_bound_ = true;") != std::string::npos,
                       "pin 1F: unchanged triple + fresh target re-binds SetDpi/BindDC without churning the DIB");
        }

        // Behavioural leg against a real DIB (no window, no D2D factory).
        {
            emebalachat::LayeredD2DRenderer renderer;
            TEST_CHECK(!renderer.has_bitmap() && renderer.bits_for_test() == nullptr &&
                           renderer.target() == nullptr,
                       "pin 1F: a fresh renderer owns no buffer or target");
            renderer.ReallocateBuffer(0, 16, 96, false);
            TEST_CHECK(!renderer.has_bitmap(), "pin 1F: ReallocateBuffer(width <= 0) is rejected");
            renderer.ReallocateBuffer(16, -4, 96, false);
            TEST_CHECK(!renderer.has_bitmap(), "pin 1F: ReallocateBuffer(height <= 0) is rejected");
            renderer.ReallocateBuffer(16, 12, 96, false);
            TEST_CHECK(renderer.has_bitmap() && renderer.bits_for_test() != nullptr,
                       "pin 1F: ReallocateBuffer allocates the 32bpp DIB");
            unsigned char* bits = const_cast<unsigned char*>(
                static_cast<const unsigned char*>(renderer.bits_for_test()));
            const void* const live_before = renderer.bits_for_test();
            bits[37] = 0xA5;
            renderer.ReallocateBuffer(16, 12, 96, false);
            TEST_CHECK(renderer.bits_for_test() == live_before,
                       "pin 1F: unchanged (width,height,dpi) triple keeps the live DIB pointer");
            TEST_CHECK(bits[37] == 0xA5,
                       "pin 1F: unchanged triple does not reallocate (sentinel byte survives)");
            renderer.ReallocateBuffer(16, 12, 120, false);
            const unsigned char* fresh =
                static_cast<const unsigned char*>(renderer.bits_for_test());
            TEST_CHECK(renderer.has_bitmap() && fresh != nullptr && fresh[37] == 0,
                       "pin 1F: a DPI change reallocates a fresh zeroed DIB");
            renderer.FreeBuffer();
            TEST_CHECK(!renderer.has_bitmap() && renderer.bits_for_test() == nullptr,
                       "pin 1F: FreeBuffer releases the DIB and clears the bit pointer");
            renderer.FreeBuffer();
            TEST_CHECK(!renderer.has_bitmap(), "pin 1F: FreeBuffer is idempotent");
        }
    }

    // ---- 1G: SnapStrokeHalfDip table + 9 tail tokens + frozen prefix -----
    {
        std::string theme_hpp;
        const bool readable = ReadSource(L"src\\ui\\theme.hpp", theme_hpp);
        TEST_CHECK(readable, "pin 1G: theme.hpp is readable");

        // 1 DIP stroke -> 1 / 1 / 2 / 2 / 2 physical px at 100..200% DPI.
        const UINT dpi_table[5] = {96u, 120u, 144u, 168u, 192u};
        const int px_table[5] = {1, 1, 2, 2, 2};
        for (int i = 0; i < 5; ++i) {
            const float dpi = static_cast<float>(dpi_table[i]);
            const float half = ::ui::SnapStrokeHalfDip(1.0f, dpi);
            const float px = 2.0f * half * (dpi / 96.0f);
            TEST_CHECK(static_cast<int>(std::lround(px)) == px_table[i],
                       "pin 1G: SnapStrokeHalfDip maps a 1 DIP stroke to 1/1/2/2/2 px at 100/125/150/175/200% DPI");
        }
        TEST_CHECK(::ui::SnapStrokeHalfDip(1.0f, 96.0f) == 0.5f,
                   "pin 1G: 1 DIP border at 96 DPI has half-width 0.5 DIP");
        TEST_CHECK(std::fabs(::ui::SnapStrokeHalfDip(1.0f, 120.0f) - 0.4f) < 1e-6f,
                   "pin 1G: 1 DIP border at 120 DPI snaps to 0.4 DIP half-width (1 px)");
        TEST_CHECK(std::fabs(::ui::SnapStrokeHalfDip(1.0f, 144.0f) - (2.0f / 3.0f)) < 1e-6f,
                   "pin 1G: 1 DIP border at 144 DPI snaps to 2/3 DIP half-width (2 px)");
        TEST_CHECK(std::fabs(::ui::SnapStrokeHalfDip(1.0f, 168.0f) - (4.0f / 7.0f)) < 1e-6f,
                   "pin 1G: 1 DIP border at 168 DPI snaps to 4/7 DIP half-width (2 px)");
        TEST_CHECK(::ui::SnapStrokeHalfDip(1.0f, 192.0f) == 0.5f,
                   "pin 1G: 1 DIP border at 192 DPI snaps to 0.5 DIP half-width (2 px)");
        TEST_CHECK(0.5f - ::ui::SnapStrokeHalfDip(1.0f, 96.0f) == 0.0f,
                   "pin 1G: the 96 DPI border_grow is 0 (100% render geometry unchanged)");
        TEST_CHECK(::ui::SnapStrokeHalfDip(2.0f, 96.0f) == 1.0f,
                   "pin 1G: a 2 DIP stroke at 96 DPI has half-width 1.0 DIP");
        TEST_CHECK(std::fabs(2.0f * ::ui::SnapStrokeHalfDip(2.0f, 144.0f) * 1.5f - 3.0f) < 1e-5f,
                   "pin 1G: a 2 DIP stroke at 144 DPI covers 3 whole pixels");
        TEST_CHECK(::ui::SnapStrokeHalfDip(1.0f, 0.0f) == 0.5f &&
                       ::ui::SnapStrokeHalfDip(1.0f, -96.0f) == 0.5f,
                   "pin 1G: non-positive DPI falls back to 96 DPI");
        TEST_CHECK(::ui::SnapStrokeHalfDip(1.0f, static_cast<float>(NAN)) == 0.5f,
                   "pin 1G: NaN DPI falls back to 96 DPI");
        TEST_CHECK(std::isnan(::ui::SnapStrokeHalfDip(static_cast<float>(NAN), 96.0f)),
                   "pin 1G: NaN dip propagates (callers reject it)");

        if (readable) {
            TEST_CHECK(theme_hpp.find("inline float SnapStrokeHalfDip(float dip, float dpi) noexcept") !=
                           std::string::npos,
                       "pin 1G: theme.hpp defines SnapStrokeHalfDip");
            TEST_CHECK(theme_hpp.find("using ::ui::SnapStrokeHalfDip;") != std::string::npos,
                       "pin 1G: SnapStrokeHalfDip is re-exported into emebalachat::ui");
            const std::string card =
                BodyUntilClosingBrace(theme_hpp, "inline void DrawElevatedCard(");
            TEST_CHECK(!card.empty(), "pin 1G: the DrawElevatedCard body resolves");
            TEST_CHECK(card.find("SnapStrokeHalfDip(1.0f * s, dpi)") != std::string::npos,
                       "pin 1G: DrawElevatedCard v2 snaps its outer border by DPI");
            TEST_CHECK(card.find("rt->GetDpi(&dpi_x, &dpi_y)") != std::string::npos,
                       "pin 1G: DrawElevatedCard v2 reads the target DPI before snapping");
            TEST_CHECK(card.find("0.85f, 2.0f, 0.10f") != std::string::npos &&
                           card.find("0.18f, 0.5f, 0.16f") != std::string::npos,
                       "pin 1G: DrawElevatedCard v2 carries the two-layer key/ambient shadow table");
            TEST_CHECK(card.find("0.55f, 0.8f, 0.11f") == std::string::npos,
                       "pin 1G: DrawElevatedCard v2 retired the old 3-layer shadow table");
        }

        bool found = false;
        const std::vector<std::string> decls =
            ParseStructDeclarations(theme_hpp, "struct ThemeTokens {", found);
        TEST_CHECK(found, "pin 1G: struct ThemeTokens resolves in theme.hpp");
        TEST_CHECK(decls.size() >= kFrozenPrefixCount + kTailCount,
                   "pin 1G: ThemeTokens carries the 41 frozen prefix fields + 9 tail fields");
        for (std::size_t i = 0; i < kFrozenPrefixCount; ++i) {
            const bool ok = i < decls.size() && decls[i] == kFrozenPrefix[i];
            const std::string label = "pin 1G: frozen prefix field #" + std::to_string(i) +
                                      " matches HEAD order (" + kFrozenPrefix[i] + ")";
            TEST_CHECK(ok, label.c_str());
        }
        for (std::size_t i = 0; i < kTailCount; ++i) {
            const std::size_t index = kFrozenPrefixCount + i;
            const bool ok = index < decls.size() && decls[index] == kTailTokens[i];
            const std::string label = "pin 1G: tail token #" + std::to_string(i) +
                                      " after chrome is " + kTailTokens[i];
            TEST_CHECK(ok, label.c_str());
        }

        // Runtime: the 9 tail tokens are populated in all three themes.
        for (int ti = 0; ti < 3; ++ti) {
            const ::ui::ThemeTokens& t = ::ui::GetThemeTokens(static_cast<::ui::ThemeId>(ti));
            const std::string name(t.key);
            TEST_CHECK(t.spacing_xs == 4.0f && t.spacing_sm == 8.0f && t.spacing_md == 12.0f &&
                           t.spacing_lg == 16.0f,
                       (name + ": the spacing scale is 4/8/12/16 DIP").c_str());
            TEST_CHECK(t.state_info != 0u && t.state_bypass != 0u && t.warning_fill != 0u &&
                           t.warning_stroke != 0u && t.warning_ink != 0u,
                       (name + ": the five semantic tail tokens are populated").c_str());
            TEST_CHECK(t.state_info != t.state_ready && t.state_info != t.state_busy &&
                           t.state_bypass != t.state_off,
                       (name + ": the new state inks are distinct from the existing state colors").c_str());
        }
    }

    // ---- 1H: dialog_chrome_kit.hpp owns no owner-draw and no window_chrome
    {
        std::string kit;
        const bool readable = ReadSource(L"src\\ui\\dialog_chrome_kit.hpp", kit);
        TEST_CHECK(readable && !kit.empty(), "pin 1H: dialog_chrome_kit.hpp is readable");
        if (readable) {
            TEST_CHECK(kit.find("OWNERDRAW") == std::string::npos,
                       "pin 1H: dialog_chrome_kit.hpp contains zero OWNERDRAW substrings");
            TEST_CHECK(kit.find("window_chrome") == std::string::npos,
                       "pin 1H: dialog_chrome_kit.hpp contains zero window_chrome substrings");
            TEST_CHECK(kit.find("ApplyDialogChrome") != std::string::npos,
                       "pin 1H: the kit exposes ApplyDialogChrome");
            // 261229 (language-picker CALL-0 crash fix): EndDraw's FAILED branch
            // must clear ChromePaint's raw rt copy alongside DropD2DTarget() —
            // a caller that BeginDraw()s again (layered palette faces) would
            // otherwise call BeginDraw on the freed target.
            TEST_CHECK(kit.find("res->DropD2DTarget();") != std::string::npos &&
                           kit.find("mutable ID2D1RenderTarget* rt") != std::string::npos &&
                           kit.find("rt = nullptr;\n        }\n        return hr;") !=
                               std::string::npos,
                       "pin 1H/261229: a failed EndDraw drops the holder target AND "
                       "nulls the paint's raw copy (no use-after-free)");
        }
    }

    // ---- 1E: icons.hpp exposes all nine IconKind builders ----------------
    {
        using ::emebalachat::ui::icons::IconKind;
        static_assert(static_cast<int>(IconKind::Count) == 9,
                      "icons: exactly 9 IconKind values before Count");
        // volatile reads: keeps /W4 C4127 (constant condition) off the
        // TEST_CHECK macro for constants that are compile-time known.
        const volatile int kind_count = ::emebalachat::ui::icons::kIconKindCount;
        TEST_CHECK(kind_count == 9, "pin 1E: kIconKindCount is 9");
        const char* const names[9] = {"Swap", "Explain", "Check", "Copy", "Search",
                                      "ChevronDown", "ClearX", "ArrowRight", "Heart"};
        const IconKind kinds[9] = {IconKind::Swap, IconKind::Explain, IconKind::Check,
                                   IconKind::Copy, IconKind::Search, IconKind::ChevronDown,
                                   IconKind::ClearX, IconKind::ArrowRight, IconKind::Heart};
        for (int i = 0; i < 9; ++i) {
            TEST_CHECK(static_cast<int>(kinds[i]) == i,
                       ("pin 1E: IconKind order keeps " + std::string(names[i]) + " at slot " +
                        std::to_string(i)).c_str());
        }
        std::string icons_hpp;
        const bool readable = ReadSource(L"src\\ui\\icons.hpp", icons_hpp);
        TEST_CHECK(readable && !icons_hpp.empty(), "pin 1E: icons.hpp is readable");
        if (readable) {
            for (int i = 0; i < 9; ++i) {
                const std::string builder =
                    std::string("inline void Add") + names[i] + "(ID2D1GeometrySink* sink) noexcept";
                TEST_CHECK(icons_hpp.find(builder) != std::string::npos,
                           ("pin 1E: icons.hpp defines builder Add" + std::string(names[i])).c_str());
            }
            for (int i = 0; i < 9; ++i) {
                const std::string dispatch = std::string("case IconKind::") + names[i] + ":";
                TEST_CHECK(icons_hpp.find(dispatch) != std::string::npos,
                           ("pin 1E: AddIcon dispatches IconKind::" + std::string(names[i])).c_str());
            }
            int case_count = 0;
            for (std::size_t pos = icons_hpp.find("case IconKind::"); pos != std::string::npos;
                 pos = icons_hpp.find("case IconKind::", pos + 1)) {
                ++case_count;
            }
            TEST_CHECK(case_count == 9, "pin 1E: AddIcon has exactly the nine IconKind dispatch arms");
            TEST_CHECK(icons_hpp.find("HRESULT BakeIcon(") != std::string::npos,
                       "pin 1E: BakeIcon exists");
            TEST_CHECK(icons_hpp.find("D2D1_MATRIX_3X2_F GridMatrix(") != std::string::npos,
                       "pin 1E: GridMatrix exists");
            TEST_CHECK(icons_hpp.find("ID2D1StrokeStyle* RoundStrokeStyle(ID2D1Factory* f) noexcept") !=
                           std::string::npos,
                       "pin 1E: RoundStrokeStyle exists");
        }
        const volatile float grid_dip = ::emebalachat::ui::icons::kGridDip;
        const volatile float stroke_dip = ::emebalachat::ui::icons::kStrokeDip;
        const volatile float grid_dip_large = ::emebalachat::ui::icons::kGridDipLarge;
        TEST_CHECK(grid_dip == 16.0f && stroke_dip == 1.5f && grid_dip_large == 18.0f,
                   "pin 1E: grid and stroke constants are 16 DIP / 1.5 DIP / 18 DIP");
        TEST_CHECK(::emebalachat::ui::icons::RoundStrokeStyle(nullptr) == nullptr,
                   "pin 1E: RoundStrokeStyle(nullptr) fails soft");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Wave 1 foundation source pins passed." << std::endl;
    } else {
        std::cout << "[FAIL] Wave 1 foundation source pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---------------------------------------------------------------------------
// Registration entry (called from main() before the process-spawning M1-09
// suite that stays last). Prints one deterministic summary line.
// ---------------------------------------------------------------------------

void RegisterTests() {
    const int checks_before = g_test_count;
    const int failures_before = g_failed_count;

    TestMotionClampAndEasing();
    TestMotionLerpAndColor();
    TestMotionReducedMotionGate();
    TestMotionClockClamp();
    TestMotionSpring();
    TestMotionTween();
    TestAnimationScheduler();
    TestWave1SourcePins();

    const int checks = g_test_count - checks_before;
    const int failures = g_failed_count - failures_before;
    std::cout << "[note] 261227 1T motion/scheduler/source-pins: " << checks
              << " checks, " << failures << " failures" << std::endl;
    if (failures == 0) {
        std::cout << "[PASS] 261227 1T Wave 1 motion/scheduler/pins suite passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261227 1T Wave 1 motion/scheduler/pins suite: " << failures
                  << " check(s) failed." << std::endl;
    }
}

} // namespace motion_scheduler_tests
