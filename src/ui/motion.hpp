#pragma once

// -----------------------------------------------------------------------------
// 261227_0001 T2-1B (design animation audit §3.2): shared motion primitives.
//
// Why header-only: tests/run_tests.cpp links Emebalachat_core and must exercise
// spring/tween math with no D2D, no HWND and no message pump, so every primitive
// here is an inline, allocation-free value type. The scheduler that drives them
// (anim_scheduler.{hpp,cpp}) is a separate unit.
//
// Determinism contract: identical inputs produce identical outputs across runs
// and machines. No rand(), no wall-clock reads inside spring/easing math; the
// only mutable global is the reduced-motion cache below. MotionClock reads QPC
// but clamps its delta, so a stalled pump can never hand the springs a large dt.
//
// Stability contract: Spring1D is a closed-form solution of
//     x'' + 2*zeta*omega*x' + omega^2*x = 0        (omega = sqrt(k), mass = 1)
// so it is exact for ANY step size. Windows coalesces WM_TIMER to ~15.6ms and a
// modal loop can stall a frame far longer; an iterative integrator (explicit
// Euler / Verlet) diverges in exactly those cases, the analytical form cannot.
// dt is additionally clamped for defence against a caller bug, and non-finite
// state snaps to rest instead of propagating NaN into a Direct2D transform.
//
// Consumers MUST honour ReducedMotionEnabled(): with system animations off,
// every spring/tween snaps to its target and the scheduler runs 0 timers.
// -----------------------------------------------------------------------------

#include <atomic>
#include <chrono> // steady_clock fallback when the header is probed off Win32
#include <cmath>

#if defined(_WIN32)
#include <windows.h> // SystemParametersInfoW (SPI_GETCLIENTAREAANIMATION) + QPC
#endif

namespace emebalachat::ui::motion {

// Longest delta any primitive will consume in one step (seconds). Matches the
// MotionClock clamp: a modal pause, a debugger stop or a laptop sleep resumes
// as a 50ms frame, never as a multi-second jump.
inline constexpr float kMaxStepSeconds = 0.05f;

// -----------------------------------------------------------------------------
// Clamps (NaN-safe: every comparison is written so NaN falls into the low arm)
// -----------------------------------------------------------------------------

constexpr float Clamp01(float t) noexcept {
    return !(t > 0.0f) ? 0.0f : (t < 1.0f ? t : 1.0f);
}

constexpr float Clamp(float value, float low, float high) noexcept {
    return !(value > low) ? low : (value < high ? value : high);
}

namespace detail {

constexpr int cache_empty = -1;

constexpr double AbsD(double value) noexcept { return value < 0.0 ? -value : value; }

// -1 = cache empty, 0 = animations allowed, 1 = reduced motion requested.
inline std::atomic<int> g_reduced_motion{cache_empty};

} // namespace detail

// -----------------------------------------------------------------------------
// Reduced-motion gate
// -----------------------------------------------------------------------------

// Reads the OS "show animations in Windows" preference
// (SPI_GETCLIENTAREAANIMATION) once, then serves the cached verdict from a
// relaxed atomic. Fail-soft: if the query fails we keep the Windows default
// (animations on), so a headless or RDP session loses no visual state.
//
// EMEBALA_REDUCED_MOTION=1/0 is a test hook read on the first fill only; it
// exists so run_tests.exe can pin both branches without touching the user's
// system settings.
inline int QueryReducedMotionOs() noexcept {
#if defined(_WIN32)
    wchar_t override_value[8] = {};
    const DWORD override_len = ::GetEnvironmentVariableW(
        L"EMEBALA_REDUCED_MOTION", override_value,
        static_cast<DWORD>(sizeof(override_value) / sizeof(override_value[0])));
    if (override_len == 1) {
        if (override_value[0] == L'1') return 1;
        if (override_value[0] == L'0') return 0;
    }
    BOOL animations = TRUE;
    if (!::SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0)) return 0;
    return animations ? 0 : 1;
#else
    return 0;
#endif
}

inline bool ReducedMotionEnabled() noexcept {
    const int cached = detail::g_reduced_motion.load(std::memory_order_relaxed);
    if (cached != detail::cache_empty) return cached != 0;

    const int value = QueryReducedMotionOs();
    int expected = detail::cache_empty;
    if (detail::g_reduced_motion.compare_exchange_strong(
            expected, value, std::memory_order_relaxed, std::memory_order_relaxed)) {
        return value != 0;
    }
    return expected != 0; // a racing thread filled the cache first
}

// Call from WM_SETTINGCHANGE when wParam == SPI_SETCLIENTAREAANIMATION so the
// next ReducedMotionEnabled() re-reads the OS preference.
inline void InvalidateReducedMotionCache() noexcept {
    detail::g_reduced_motion.store(detail::cache_empty, std::memory_order_relaxed);
}

// -----------------------------------------------------------------------------
// Clock
// -----------------------------------------------------------------------------

// Monotonic seconds from QueryPerformanceCounter. Off Win32 it degrades to
// steady_clock so the header still compiles in a probe TU. timeBeginPeriod is
// deliberately never called: the scheduler coalesces on the WM_TIMER default
// resolution, which keeps laptop power draw low.
inline double MotionNowSeconds() noexcept {
#if defined(_WIN32)
    static const double inv_frequency = [] {
        LARGE_INTEGER frequency{};
        if (!::QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0) return 0.0;
        return 1.0 / static_cast<double>(frequency.QuadPart);
    }();
    if (!(inv_frequency > 0.0)) return 0.0;
    LARGE_INTEGER counter{};
    if (!::QueryPerformanceCounter(&counter)) return 0.0;
    return static_cast<double>(counter.QuadPart) * inv_frequency;
#else
    const auto ticks = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration<double>(ticks).count();
#endif
}

class MotionClock {
public:
    MotionClock() noexcept : last_(MotionNowSeconds()) {}

    // Seconds since the previous call, clamped to [0, kMaxStepSeconds]. The
    // first call after construction is a near-zero frame by design.
    float DeltaSeconds() noexcept {
        const double now = MotionNowSeconds();
        double delta = now - last_;
        last_ = now;
        if (!(delta > 0.0)) return 0.0f; // also swallows NaN and clock rollback
        if (delta > static_cast<double>(kMaxStepSeconds)) delta = static_cast<double>(kMaxStepSeconds);
        return static_cast<float>(delta);
    }

    // Drop the accumulated interval (call after a modal loop returns) without
    // emitting it as one large frame.
    void Resync() noexcept { last_ = MotionNowSeconds(); }

    double Now() const noexcept { return last_; }

private:
    double last_;
};

// -----------------------------------------------------------------------------
// Easing curves (pure; input clamped, so out-of-range and NaN are absorbed)
// -----------------------------------------------------------------------------

enum class Easing : unsigned char {
    kLinear = 0,
    kOutQuart,   // Fluent decelerate: entrances, reveals
    kOutCubic,   // shorter hover/alpha fades
    kInCubic,    // exits (accelerating away)
    kInOutCubic, // symmetric dim/wake
    kOutBack,    // tactile micro-pop (overshoots then lands on exactly 1)
};

constexpr float EaseOutQuart(float t) noexcept {
    const float u = 1.0f - Clamp01(t);
    const float u2 = u * u;
    return 1.0f - u2 * u2;
}

constexpr float EaseOutCubic(float t) noexcept {
    const float u = 1.0f - Clamp01(t);
    return 1.0f - u * u * u;
}

constexpr float EaseInCubic(float t) noexcept {
    const float u = Clamp01(t);
    return u * u * u;
}

constexpr float EaseInOutCubic(float t) noexcept {
    const float u = Clamp01(t);
    if (u < 0.5f) return 4.0f * u * u * u;
    const float w = 2.0f - 2.0f * u; // 1 at t=0.5, 0 at t=1
    return 1.0f - (w * w * w) * 0.5f;
}

constexpr float EaseOutBack(float t, float s = 1.25f) noexcept {
    const float u = Clamp01(t) - 1.0f; // -1 .. 0
    const float c = s + 1.0f;
    return 1.0f + c * u * u * u + s * u * u; // exactly 1.0 at t == 1
}

constexpr float Ease(Easing easing, float t) noexcept {
    switch (easing) {
    case Easing::kLinear: return Clamp01(t);
    case Easing::kOutQuart: return EaseOutQuart(t);
    case Easing::kOutCubic: return EaseOutCubic(t);
    case Easing::kInCubic: return EaseInCubic(t);
    case Easing::kInOutCubic: return EaseInOutCubic(t);
    case Easing::kOutBack: return EaseOutBack(t);
    }
    return Clamp01(t);
}

// -----------------------------------------------------------------------------
// Interpolation
// -----------------------------------------------------------------------------

template <typename T>
constexpr T Lerp(T a, T b, float t) noexcept {
    return static_cast<T>(a + (b - a) * Clamp01(t));
}

// Theme colours without a d2d dependency (the header must stay test-linkable).
struct RgbF {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 0.0f;
};

constexpr bool operator==(RgbF lhs, RgbF rhs) noexcept {
    return lhs.r == rhs.r && lhs.g == rhs.g && lhs.b == rhs.b && lhs.a == rhs.a;
}

constexpr RgbF LerpColor(RgbF from, RgbF to, float t) noexcept {
    const float u = Clamp01(t);
    return RgbF{from.r + (to.r - from.r) * u, from.g + (to.g - from.g) * u,
                from.b + (to.b - from.b) * u, from.a + (to.a - from.a) * u};
}

// -----------------------------------------------------------------------------
// Spring1D
// -----------------------------------------------------------------------------

// Analytical damped harmonic oscillator. Position/velocity are stored in double
// so a long-lived hover spring does not accumulate float drift; callers see
// float DIP values.
//
// Reset(x0, v0)      -> rest target 0 (offset form: width delta, scroll delta)
// ResetTo(x0, v0, t) -> explicit target
// SetTarget(t)       -> target change keeps x and v continuous (no restart)
//
// |zeta - 1| < 1e-3 uses the exact critical formula, so no division by a
// vanishing sqrt(1 - zeta^2) and no visible kink at the critical point.
class Spring1D {
public:
    explicit Spring1D(float stiffness = 320.0f, float damping_ratio = 1.0f) noexcept
        : position_(0.0), velocity_(0.0), target_(0.0) {
        double k = static_cast<double>(stiffness);
        if (!(k > 0.0)) k = kMinStiffness; // also catches NaN
        double zeta = static_cast<double>(damping_ratio);
        if (!(zeta >= 0.0)) zeta = 1.0;
        if (zeta > kMaxDampingRatio) zeta = kMaxDampingRatio;
        omega_ = std::sqrt(k);
        zeta_ = zeta;
        damping_ = zeta_ * omega_; // lambda
    }

    // Rest target 0, given initial state.
    void Reset(float x0, float v0) noexcept { ResetTo(x0, v0, 0.0f); }

    void ResetTo(float x0, float v0, float target) noexcept {
        target_ = Finite(target, 0.0);
        position_ = Finite(x0, 0.0);
        velocity_ = Finite(v0, 0.0);
    }

    // Exact target retarget: position and velocity are untouched, so a hover
    // reversal mid-flight eases instead of jumping.
    void SetTarget(float target) noexcept { target_ = Finite(target, target_); }

    // Jump to the target and zero velocity (direct 1:1 tracking, reduced motion).
    void SnapToTarget() noexcept {
        position_ = target_;
        velocity_ = 0.0;
    }

    float Update(float dt) noexcept {
        double seconds = static_cast<double>(dt);
        if (!(seconds > 0.0)) return Position();
        if (seconds > static_cast<double>(kMaxStepSeconds)) seconds = static_cast<double>(kMaxStepSeconds);

        const double u0 = position_ - target_;
        const double v0 = velocity_;
        if (!(omega_ > 0.0)) return Position();

        double u = u0;
        double v = v0;
        if (detail::AbsD(zeta_ - 1.0) < kCriticalBand) {
            // x = e^-wt * (u0 + (v0 + w*u0) * t)
            const double lambda = omega_;
            const double c = v0 + lambda * u0;
            const double decay = std::exp(-lambda * seconds);
            u = decay * (u0 + c * seconds);
            v = decay * (v0 - lambda * c * seconds);
        } else if (zeta_ < 1.0) {
            // Under-damped: decaying sinusoid, wd = w*sqrt(1 - zeta^2).
            const double wd = omega_ * std::sqrt(1.0 - zeta_ * zeta_);
            const double lambda = damping_;
            const double decay = std::exp(-lambda * seconds);
            const double cs = std::cos(wd * seconds);
            const double sn = std::sin(wd * seconds);
            const double b = (v0 + lambda * u0) / wd;
            u = decay * (u0 * cs + b * sn);
            v = decay * (v0 * cs - ((lambda * v0 + omega_ * omega_ * u0) / wd) * sn);
        } else {
            // Over-damped: e^-lambda*t*cosh/sinh written as exponentials so the
            // intermediate values stay <= 1 (cosh would overflow for large k).
            const double s = omega_ * std::sqrt(zeta_ * zeta_ - 1.0);
            const double a = -damping_ + s;
            const double b = -damping_ - s;
            const double e1 = std::exp(a * seconds);
            const double e2 = std::exp(b * seconds);
            const double cosh_like = 0.5 * (e1 + e2);
            const double sinh_like = 0.5 * (e1 - e2);
            u = cosh_like * u0 + sinh_like * ((v0 + damping_ * u0) / s);
            v = cosh_like * v0 - sinh_like * ((damping_ * v0 + omega_ * omega_ * u0) / s);
        }

        if (!(std::isfinite(u) && std::isfinite(v))) {
            SnapToTarget(); // refuse to hand a NaN transform to Direct2D
            return Position();
        }
        position_ = target_ + u;
        velocity_ = v;
        return Position();
    }

    float Position() const noexcept { return static_cast<float>(position_); }
    float Velocity() const noexcept { return static_cast<float>(velocity_); }
    float Target() const noexcept { return static_cast<float>(target_); }
    float Stiffness() const noexcept { return static_cast<float>(omega_ * omega_); }
    float DampingRatio() const noexcept { return static_cast<float>(zeta_); }
    float Omega() const noexcept { return static_cast<float>(omega_); }

    // Both the remaining offset and the velocity are within eps.
    constexpr bool Settled(float eps = 1e-3f) const noexcept {
        return detail::AbsD(position_ - target_) <= static_cast<double>(eps) &&
               detail::AbsD(velocity_) <= static_cast<double>(eps);
    }

    // Current distance from the rest target (|position - target|), for callers
    // that want to auto-kill a timer without inspecting the spring's sign.
    float Offset() const noexcept { return static_cast<float>(detail::AbsD(position_ - target_)); }

private:
    static constexpr double kMinStiffness = 1e-6;
    static constexpr double kMaxDampingRatio = 64.0;
    static constexpr double kCriticalBand = 1e-3;

    static double Finite(double value, double fallback_value) noexcept {
        return std::isfinite(value) ? value : fallback_value;
    }

    double position_;
    double velocity_;
    double target_;
    double omega_ = 1.0;
    double zeta_ = 1.0;
    double damping_ = 1.0;
};

// -----------------------------------------------------------------------------
// Tween
// -----------------------------------------------------------------------------

// Bounded easing tween. Start() while reduced motion is on (or with a
// non-positive duration) lands on `to` immediately and Settled() reports true,
// so the owning timer never arms.
class Tween {
public:
    void Start(float from, float to, float duration_seconds, Easing easing = Easing::kOutQuart) noexcept {
        from_ = from;
        to_ = to;
        easing_ = easing;
        duration_ = (duration_seconds > 0.0f) ? duration_seconds : 0.0f;
        elapsed_ = (duration_ <= 0.0f || ReducedMotionEnabled()) ? duration_ : 0.0f;
    }

    float Update(float dt) noexcept {
        if (ReducedMotionEnabled()) {
            elapsed_ = duration_;
            return Value();
        }
        if (elapsed_ < duration_) {
            double seconds = static_cast<double>(dt);
            if (!(seconds > 0.0)) seconds = 0.0;
            if (seconds > static_cast<double>(kMaxStepSeconds)) seconds = static_cast<double>(kMaxStepSeconds);
            elapsed_ += static_cast<float>(seconds);
            if (elapsed_ > duration_) elapsed_ = duration_;
        }
        return Value();
    }

    // EaseOutBack overshoots past `to` while t < 1 by design (micro-pop).
    float Value() const noexcept {
        if (duration_ <= 0.0f) return to_;
        return from_ + (to_ - from_) * Ease(easing_, elapsed_ / duration_);
    }

    float Progress() const noexcept { return duration_ <= 0.0f ? 1.0f : Clamp01(elapsed_ / duration_); }
    bool Settled() const noexcept { return elapsed_ >= duration_; }
    float Duration() const noexcept { return duration_; }

private:
    float from_ = 0.0f;
    float to_ = 0.0f;
    float duration_ = 0.0f;
    float elapsed_ = 0.0f;
    Easing easing_ = Easing::kOutQuart;
};

} // namespace emebalachat::ui::motion
