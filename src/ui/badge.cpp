#include "badge.hpp"
#include "accessibility_bridge.hpp" // 270101 WAVE-B: overlay UIA text element
#include "diag_logger.hpp"
#include "asset_loader.hpp"
#include "../i18n.hpp"
#include "unicode_utils.hpp"  // 270102 E4-A: canonical Emebala_common header
#include "../bidi_utils.hpp"   // 261128_0001: DirectionForLocale gate for label tracking
#include "dpi.hpp"
#include "../translation_progress.hpp"  // 261121_0002 (T4): ShowChunkProgress gate
#include "theme.hpp"
#include "anim_scheduler.hpp"  // 261227 2A: coalesced 15 ms choreography tick
#include "d2d_context.hpp"     // 261227 2A: CardBrushCache (zero-COM-alloc paints)
#include "icons.hpp"           // 261227 2A: icons::AddSwap / AddCheck baked glyphs
#include "typography.hpp"      // 261227 2A: CloneFormatWithLocale + tnum layouts

#include <limits>
#include <cmath>
#include <vector>

#include <dwrite_1.h>  // v0.10.4 design sweep: IDWriteTextLayout1 tracking

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

namespace emebalachat {

namespace {
const wchar_t kWindowClassName[] = L"Emebalachat_FloatingBadgeClass";

// 261121_0002 (T4 badge progress): find/replace-all primitive for the badge
// label tokens, modeled on MdReplace in model_download_dialog.cpp; kept as a
// private badge copy per the unit boundary — model_download_dialog.cpp is not
// touched.
void BadgeReplaceAll(std::wstring& text, std::wstring_view token, const std::wstring& value) {
    std::size_t pos = 0;
    while ((pos = text.find(token, pos)) != std::wstring::npos) {
        text.replace(pos, token.size(), value);
        pos += value.size();
    }
}

// ---- 261227 2A wave-2 choreography constants (audit §3.3-A table A) -------
constexpr float kEntranceSeconds = 0.200f;   // EaseOutQuart alpha/y/scale
constexpr float kExitSeconds = 0.130f;       // EaseInCubic -> SW_HIDE
constexpr float kIdleDimSeconds = 0.420f;    // 217 -> 115 EaseInOutCubic
constexpr float kWakeSeconds = 0.140f;       // cur -> 217 EaseOutCubic
constexpr float kWashInSeconds = 0.110f;     // zone wash in, EaseOutCubic
constexpr float kWashOutSeconds = 0.150f;    // zone wash out, EaseOutCubic
constexpr float kWidthSettleDip = 0.1f;      // width spring settle offset (DIP)
constexpr float kWidthSettleVel = 1.0f;      // width spring settle velocity (DIP/s)
constexpr float kBusyArcSeconds = 1.1f;      // orbital arc loop
constexpr float kBusyHaloSeconds = 1.6f;     // breathing halo loop
constexpr float kBusyShimmerSeconds = 1.8f;  // diagonal shimmer loop
constexpr float kPi = 3.14159265358979323846f;

float FeedbackDurationSeconds(BadgeFeedback feedback) {
    switch (feedback) {
        case BadgeFeedback::Success: return 0.380f;
        case BadgeFeedback::Error:   return 0.320f;
        case BadgeFeedback::Bypass:  return 0.260f;
        default:                     return 0.300f;
    }
}

// 261228 (review-motion.md P2 #4, amended): the zone whose hover wash is
// currently animating. Set when a wash zone is entered, kept through the
// 150 ms out-tween (WM_MOUSELEAVE and zone changes clear/replace
// hovered_zone_ before the fade finishes, which used to pop the wash), and
// cleared when the out-tween settles. GUI-thread only; the badge is one
// process-lifetime instance (main.cpp), so this file-scope snapshot stands
// in for the class member the recipe suggested - badge.hpp is outside this
// unit's write set.
BadgeZone g_active_wash_zone = BadgeZone::None;

} // namespace

// {c}/{t} fill for the localized cloud-tick label (BadgeTranslatingProgress).
// 261122_0001 A4 (F9): exported through badge.hpp so the unit suite pins the
// replacement itself (a {c}/{t} swap used to be uncaught: only the arm
// precedence and the per-locale token presence were pinned). The body below is
// the SAME code the Translating arm calls, so Render() output is unchanged.
std::wstring BadgeFillProgressTokens(std::wstring text, std::size_t index, std::size_t total) {
    BadgeReplaceAll(text, L"{c}", std::to_wstring(index));
    BadgeReplaceAll(text, L"{t}", std::to_wstring(total));
    return text;
}

FloatingBadge::FloatingBadge() = default;

FloatingBadge::~FloatingBadge() {
    Destroy();
}

bool FloatingBadge::Create(HINSTANCE hInstance, std::wstring_view src_code, std::wstring_view tgt_code, int initial_x, int initial_y) {
    hInstance_ = hInstance;
    // REQ-052 P3: capture the single-click delay once at init so the pause
    // toggle always outlives the OS double-click window (GetDoubleClickTime,
    // default 500ms) instead of the old fixed 220ms that raced ahead of a
    // slow double-click.
    single_click_delay_ms_ = ::GetDoubleClickTime();
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        src_code_ = src_code;
        tgt_code_ = tgt_code;
        status_ = EffectiveBadgeStatus(effective_active_, translating_count_);
    }

    // Register window class
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = FloatingBadge::WndProc;
    wc.hInstance = hInstance_;
    wc.hCursor = ::LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = kWindowClassName;
    ::RegisterClassExW(&wc);

    current_width_ = kDefaultWidth;
    int posX = 0;
    int posY = 0;

    // REQ-R15 (audit §5 latent item 3): the badge is sized in DIPs by Render()
    // (DirectWrite metrics are DPI-independent), but the window, the DIB and
    // UpdateLayeredWindow must live in PHYSICAL pixels of the monitor it sits
    // on. The persisted position and the LL-hook coordinates are physical, so
    // all comparisons below convert the DIP extents via the target DPI.
    // 261227 P0-09 (c): (-1, -1) is the config's explicit "unset" sentinel
    // (config.hpp badge_x/badge_y default to -1), not a coordinate range
    // test. The old >= 0 guard ALSO discarded legitimate NEGATIVE coordinates
    // saved on a secondary monitor left of / above the primary display.
    if (!(initial_x == -1 && initial_y == -1)) {
        posX = initial_x;
        posY = initial_y;
        // Multi-monitor aware bounds clamping: find the nearest active monitor
        POINT pt = { posX, posY };
        dpi_ = emebalachat::ui::MonitorDpiAtPoint(pt);
        HMONITOR hMon = ::MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = {};
        mi.cbSize = sizeof(MONITORINFO);
        const int pw = PhysW();
        const int ph = PhysH();
        if (::GetMonitorInfoW(hMon, &mi)) {
            const POINT clamped = emebalachat::ui::ClampWindowOrigin(posX, posY, pw, ph, 0, mi.rcWork);
            posX = clamped.x;
            posY = clamped.y;
        }
    } else {
        RECT workArea = {};
        ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
        dpi_ = emebalachat::ui::MonitorDpiAtPoint(POINT{ workArea.left + 1, workArea.top + 1 });
        // Initial default position: bottom right of primary monitor, above taskbar
        posX = workArea.right - PhysW() - 30;
        posY = workArea.bottom - PhysH() - 30;
    }

    // Create layered, topmost, toolwindow (no taskbar button)
    hwnd_ = ::CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kWindowClassName,
        L"Emebala Chat Badge",
        WS_POPUP,
        posX, posY, PhysW(), PhysH(),
        nullptr, nullptr, hInstance_, this
    );

    if (!hwnd_) {
        return false;
    }

    // 270101 WAVE-B: expose the current language pair and status to UIA.
    ui::a11y::InstallTextElement(hwnd_, [this]() -> std::wstring {
        BadgeStatus status;
        std::wstring src_code;
        std::wstring tgt_code;
        std::size_t progress_index;
        std::size_t progress_total;
        bool cancelling;
        {
            std::lock_guard<std::mutex> lock(data_mutex_);
            status = status_;
            src_code = src_code_;
            tgt_code = tgt_code_;
            progress_index = progress_index_;
            progress_total = progress_total_;
            cancelling = cancelling_;
        }
        std::wstring status_text;
        switch (status) {
            case BadgeStatus::Active:
                status_text = I18n::Get(StringId::BadgeActive);
                break;
            case BadgeStatus::Translating:
                if (cancelling) {
                    status_text = I18n::Get(StringId::BadgeCancelling);
                } else if (progress_index == 0 && emebalachat::ShowChunkProgress(progress_total)) {
                    status_text = I18n::Get(StringId::BadgeTranslatingChunks);
                    BadgeReplaceAll(status_text, L"{n}", std::to_wstring(progress_total));
                } else if (emebalachat::ShowChunkProgress(progress_total)) {
                    status_text = BadgeFillProgressTokens(
                        I18n::Get(StringId::BadgeTranslatingProgress),
                        progress_index, progress_total);
                } else {
                    status_text = I18n::Get(StringId::BadgeTranslating);
                }
                break;
            case BadgeStatus::Disabled:
            default:
                status_text = I18n::Get(StringId::BadgePaused);
                break;
        }
        if (src_code == L"AUTO" || src_code == L"Auto" || src_code == L"Auto Detect") {
            src_code = I18n::Get(StringId::AutoDetect);
        }
        return src_code + L" \u2192 " + tgt_code + L", " + status_text;
    });

    // Initialize Direct2D & DirectWrite (REQ-R15: the DIB + render-target
    // binding happens once, after the target exists, below - ReallocateBuffer
    // both allocates the physical-pixel buffer and binds + DPI-sets the target)
    if (FAILED(::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_factory_))) {
        return false;
    }

    // REF-3.6: target creation + lifetime owned by renderer_; dc_render_target_
    // stays a non-owning alias so the render code below is untouched.
    if (!renderer_.CreateTarget(d2d_factory_, &dc_render_target_)) {
        return false;
    }

    // REQ-R15: render-target DPI maps the DIP-authored layout onto the
    // physical-pixel buffer (crisp text at 125%/150%/200%); ReallocateBuffer
    // above ran before the target existed, so rebind + set DPI now.
    ReallocateBuffer(PhysW(), PhysH());

    if (FAILED(::DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_SHARED,
        __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(&dwrite_factory_)
    ))) {
        return false;
    }

    // Prefer Segoe UI Variable Text (Windows 11 Fluent font), fallback to Segoe UI
    const wchar_t* fontName = L"Segoe UI Variable Text";
    IDWriteFontCollection* sysFonts = nullptr;
    if (SUCCEEDED(dwrite_factory_->GetSystemFontCollection(&sysFonts)) && sysFonts) {
        UINT32 index = 0;
        BOOL exists = FALSE;
        if (FAILED(sysFonts->FindFamilyName(fontName, &index, &exists)) || !exists) {
            fontName = L"Segoe UI";
        }
        sysFonts->Release();
    }

    dwrite_factory_->CreateTextFormat(
        fontName,
        nullptr,
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        12.5f,
        L"",
        &text_format_
    );

    if (text_format_) {
        text_format_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        text_format_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        text_format_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    }

    dwrite_factory_->CreateTextFormat(
        L"Consolas",
        nullptr,
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        12.0f,
        L"",
        &code_format_
    );

    if (code_format_) {
        code_format_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        code_format_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        code_format_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    }

    LoadLogoBitmap();

    // 261227 2A: choreography wiring - locale-cloned DWrite formats, the
    // width spring at rest, and the ONE AnimationScheduler bound to this HWND
    // (it owns no timer until a beat registers, so idle CPU stays 0%).
    SyncFormatLocale();
    width_spring_.ResetTo(static_cast<float>(current_width_), 0.0f,
                          static_cast<float>(current_width_));
    anim_scheduler_.Attach(hwnd_);

    // Initial render and show
    Render();
    ::ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    ResetIdleTimer();

    return true;
}

void FloatingBadge::Destroy() {
    if (hwnd_) {
        ::KillTimer(hwnd_, kTimerIdle);
        ::KillTimer(hwnd_, kTimerSingleClick);
        ::KillTimer(hwnd_, kTimerDisplayChange);
        // 261227 2A: the reduced-motion static tint timer and the scheduler's
        // coalesced tick both die with the window.
        ::KillTimer(hwnd_, kTimerFeedbackStatic);
        anim_scheduler_.Detach();
        anim_cb_id_ = 0;
        ::SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        ::DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }

    if (logo_bitmap_) { logo_bitmap_->Release(); logo_bitmap_ = nullptr; }
    if (text_format_) { text_format_->Release(); text_format_ = nullptr; }
    if (code_format_) { code_format_->Release(); code_format_ = nullptr; }
    // 261227 2A: factory-lifetime overlay geometry + the brush cache's COM
    // resources (geometries are device-independent; they only need the badge's
    // own factory to outlive them, which this teardown guarantees).
    if (busy_arc_geo_) { busy_arc_geo_->Release(); busy_arc_geo_ = nullptr; }
    if (swap_icon_geo_) { swap_icon_geo_->Release(); swap_icon_geo_ = nullptr; }
    if (check_icon_geo_) { check_icon_geo_->Release(); check_icon_geo_ = nullptr; }
    brushes_.ReleaseAll();
    if (dwrite_factory_) { dwrite_factory_->Release(); dwrite_factory_ = nullptr; }
    renderer_.ReleaseTarget(&dc_render_target_);
    if (d2d_factory_) { d2d_factory_->Release(); d2d_factory_ = nullptr; }

    renderer_.FreeBuffer();
}

void FloatingBadge::SetEffectiveActive(bool effective_active) {
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        effective_active_ = effective_active;
        status_ = EffectiveBadgeStatus(effective_active_, translating_count_);
        current_alpha_ = kFullAlpha;
    }
    if (!hwnd_) return;
    DWORD winThreadId = ::GetWindowThreadProcessId(hwnd_, nullptr);
    if (::GetCurrentThreadId() == winThreadId) {
        // 261227 2A: a pause cancels a running feedback beat; a resume that
        // lands back on Translating restarts the overlay clock.
        OnStatusChangedGui();
        ui::a11y::NotifyTextChanged(hwnd_);
        Render();
        ResetIdleTimer();
    } else {
        ::PostMessageW(hwnd_, WM_BADGE_SET_STATUS, 0, 0);
    }
}

FloatingBadge::BadgeTranslatingScope::BadgeTranslatingScope(FloatingBadge& badge)
    : badge_(badge) {
    badge_.BeginTranslating();
}

FloatingBadge::BadgeTranslatingScope::~BadgeTranslatingScope() {
    badge_.EndTranslating();
}

void FloatingBadge::BeginTranslating() {
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        if (translating_count_ < (std::numeric_limits<int>::max)()) {
            ++translating_count_;
        }
        status_ = EffectiveBadgeStatus(effective_active_, translating_count_);
        current_alpha_ = kFullAlpha;
    }
    if (!hwnd_) return;
    DWORD winThreadId = ::GetWindowThreadProcessId(hwnd_, nullptr);
    if (::GetCurrentThreadId() == winThreadId) {
        // 261227 2A: a NEW BeginTranslating cancels any feedback beat still
        // running (audit §3.3-A row 5) and restarts the orbital clock.
        CancelFeedback();
        OnStatusChangedGui();
        ui::a11y::NotifyTextChanged(hwnd_);
        Render();
        ResetIdleTimer();
    } else {
        ::PostMessageW(hwnd_, WM_BADGE_SET_STATUS, 0, 0);
    }
}

void FloatingBadge::EndTranslating() {
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        if (translating_count_ > 0) {
            --translating_count_;
        }
        status_ = EffectiveBadgeStatus(effective_active_, translating_count_);
        current_alpha_ = kFullAlpha;
    }
    if (!hwnd_) return;
    DWORD winThreadId = ::GetWindowThreadProcessId(hwnd_, nullptr);
    if (::GetCurrentThreadId() == winThreadId) {
        OnStatusChangedGui(); // 261227 2A: leaves Translating -> overlay stops
        ui::a11y::NotifyTextChanged(hwnd_);
        Render();
        ResetIdleTimer();
    } else {
        ::PostMessageW(hwnd_, WM_BADGE_SET_STATUS, 0, 0);
    }
}

BadgeStatus FloatingBadge::StatusForTest() const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    return status_;
}

// 261121_0002 (T4 badge progress): worker-thread progress ticks, marshaled
// with the same PostMessage discipline as the effective-state setters above. Both numbers ride
// in one wParam (MAKELONG(index, total)); a (0,0) payload clears the numbers
// so the label falls back to plain "Translating". The 1200-unit chunk cap
// makes 16-bit fields effectively unbounded, but they are clamped anyway so a
// wrapped count can never display as a smaller plausible number.
void FloatingBadge::SetProgress(std::size_t index, std::size_t total) {
    if (!hwnd_) return;
    const auto clamp16 = [](std::size_t v) -> WORD {
        return static_cast<WORD>((std::min)(v, static_cast<std::size_t>(0xFFFF)));
    };
    const WPARAM payload = static_cast<WPARAM>(MAKELONG(clamp16(index), clamp16(total)));
    DWORD winThreadId = ::GetWindowThreadProcessId(hwnd_, nullptr);
    if (::GetCurrentThreadId() == winThreadId) {
        {
            std::lock_guard<std::mutex> lock(data_mutex_);
            progress_index_ = static_cast<std::size_t>(LOWORD(payload));
            progress_total_ = static_cast<std::size_t>(HIWORD(payload));
            status_ = EffectiveBadgeStatus(effective_active_, translating_count_);
        }
        Render();
        ui::a11y::NotifyTextChanged(hwnd_);
        ResetIdleTimer(); // progress must never fade
    } else {
        ::PostMessageW(hwnd_, WM_BADGE_SET_PROGRESS, payload, 0);
    }
}

// 261121_0002 (T4 badge progress): cancel feedback flag ("Cancelling…"),
// marshaled on its own message so it can never corrupt a (index,total)
// payload.
void FloatingBadge::SetCancellingThreadSafe(bool cancelling) {
    if (!hwnd_) return;
    DWORD winThreadId = ::GetWindowThreadProcessId(hwnd_, nullptr);
    if (::GetCurrentThreadId() == winThreadId) {
        {
            std::lock_guard<std::mutex> lock(data_mutex_);
            // 261121_0002 (R3-4): the SAME guard as the posted handler below.
            // This fast path is the GUI click path (RequestCancelTranslation -
            // main.cpp), so its set-true can only be legitimate while the
            // badge sits in the Translating arm; a set-true observed under any
            // other status is a stale straggler (the task ended between
            // IsBusy() and here) and is dropped. The clear always applies, so
            // the flag can never stick.
            if (!cancelling || status_ == BadgeStatus::Translating) {
                cancelling_ = cancelling;
            }
            status_ = EffectiveBadgeStatus(effective_active_, translating_count_);
        }
        Render();
        ui::a11y::NotifyTextChanged(hwnd_);
        ResetIdleTimer(); // the cancelling label must never fade either
    } else {
        ::PostMessageW(hwnd_, WM_BADGE_SET_CANCELLING, cancelling ? 1 : 0, 0);
    }
}

void FloatingBadge::SetLanguages(std::wstring_view src_code, std::wstring_view tgt_code) {
    if (!hwnd_) return;
    // 270101 WAVE-B: language changes stay shape-only; accessible names go to UIA.
    DIAG_LOG("UI", "badge_langs src_len=%zu tgt_len=%zu",
             src_code.size(), tgt_code.size());
    DWORD winThreadId = ::GetWindowThreadProcessId(hwnd_, nullptr);
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        src_code_ = src_code;
        tgt_code_ = tgt_code;
        status_ = EffectiveBadgeStatus(effective_active_, translating_count_);
    }
    if (::GetCurrentThreadId() == winThreadId) {
        Render();
        ui::a11y::NotifyTextChanged(hwnd_);
    } else {
        ::PostMessageW(hwnd_, WM_BADGE_SET_LANGS, 0, 0);
    }
}

void FloatingBadge::SetVisible(bool visible) {
    // 261227 FR-W2-A (RW2-1-02): idempotent visibility. main.cpp's hub Apply
    // re-asserts the persisted choice on EVERY apply (and the tray toggle can
    // re-assert the same value), so replaying the beat here blinked the pill:
    // UpdateAlpha(0) + a fresh 200 ms entrance on an already visible badge,
    // and the full 130 ms exit against an already hidden one. visible_ is the
    // explicit state mirror (written only by this function), so an unchanged
    // request is a no-op across the alpha / entrance / exit paths below.
    if (visible_.load(std::memory_order_relaxed) == visible) return;
    visible_.store(visible, std::memory_order_relaxed);
    if (hwnd_) {
        if (visible) {
            // 261227 2A (audit §3.3-A row 1): present the layer at alpha 0
            // BEFORE the window appears, so the entrance fades in from a blank
            // pill instead of flashing the previously committed frame.
            UpdateAlpha(0);
            ::ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
            // 261029_0001 U-I (R1-21): re-showing is the user's recovery gesture
            // after "the badge disappeared" (tray double-click / tray toggle),
            // and the env-robustness report notes that this gesture used to show
            // the pill wherever it was left. If the topology changed while the
            // badge was hidden - or the OS broadcast never reached this window -
            // pull it back onto a live monitor BEFORE drawing, so the recovery
            // gesture cannot present an off-screen pill. No-op when the current
            // position is already inside a monitor (the common case).
            ReclampToVisibleMonitors();
            BeginEntrance();
            ResetIdleTimer();
        } else {
            // 261227 P1-09: a hidden badge runs no animation timer. The
            // idle-fade countdown is re-armed on the show path above.
            ::KillTimer(hwnd_, kTimerIdle);
            // 261227 2A: exit beat - visible_ is already false (hooks never
            // see a stale visibility); SW_HIDE lands when the 130 ms fade
            // settles (instant under reduced motion, inside BeginExit).
            BeginExit();
        }
    }
}

bool FloatingBadge::IsVisible() const {
    return visible_.load(std::memory_order_relaxed);
}

void FloatingBadge::SetPosition(int x, int y) {
    if (hwnd_) {
        ::SetWindowPos(hwnd_, HWND_TOPMOST, x, y, PhysW(), PhysH(), SWP_NOACTIVATE | SWP_NOSIZE);
    }
}

// 261029_0001 U-I (R1-21, env research F4): undocking a laptop or unplugging
// the display that hosted the badge left this layered window at absolute
// coordinates on a monitor that no longer exists, so the pill vanished until
// the app restarted - Create() and the drag path were the only clamps. This
// re-runs that exact policy against the CURRENT monitor union: pick the nearest
// live monitor from the enumerated work areas, refresh that monitor's DPI
// (physical extents depend on it), then ClampWindowOrigin - one clamp
// implementation shared with Create/drag, no second copy of the edge math.
//
// The persisted badge_x/badge_y are deliberately NOT rewritten: they are the
// user's intent (restored on the next launch, when the display may be back),
// and main.cpp's position callback is the only writer that persists - drag is
// the only gesture the design ever re-persisted.
void FloatingBadge::ReclampToVisibleMonitors() {
    if (!hwnd_) {
        return;
    }
    if (is_dragging_) {
        // The drag path owns the position and re-clamps per WM_MOUSEMOVE
        // against the monitor under the cursor; moving the window underneath
        // the pointer mid-gesture would fight it.
        return;
    }

    size_t primary_index = emebalachat::ui::kNoWorkArea;
    const std::vector<RECT> work_areas = emebalachat::ui::MonitorWorkAreas(&primary_index);
    if (work_areas.empty()) {
        // Headless / RDP console session: no monitor exists to clamp into.
        // Skipping is the documented degradation - inventing an origin would be
        // worse than leaving the window where the OS put it.
        DIAG_F("BADGE/Reclamp/003: no monitor enumerated; display-change re-clamp skipped\n");
        return;
    }

    RECT rc = {};
    if (!::GetWindowRect(hwnd_, &rc)) {
        return;
    }
    const int old_x = rc.left;
    const int old_y = rc.top;

    const size_t index = emebalachat::ui::NearestWorkAreaIndex(
        old_x, old_y, work_areas.data(), work_areas.size(), primary_index);
    if (index == emebalachat::ui::kNoWorkArea) {
        return;
    }
    const RECT& work = work_areas[index];

    // Refresh the DPI BEFORE measuring PhysW/PhysH: an undocked 150% laptop
    // panel and a 100% external monitor give different physical extents, and
    // clamping with the stale scale would leave the pill over the new edge.
    // The 1x1 clamp turns the chosen work rect into a point inside itself, so
    // MonitorDpiAtPoint cannot fall back to a neighbouring display.
    const POINT probe = emebalachat::ui::ClampWindowOrigin(old_x, old_y, 1, 1, 0, work);
    const UINT target_dpi = emebalachat::ui::MonitorDpiAtPoint(probe);

    bool resized = false;
    if (target_dpi != dpi_) {
        dpi_ = target_dpi;
        ReallocateBuffer(PhysW(), PhysH());
        resized = true;
    }

    const POINT clamped = emebalachat::ui::ClampWindowOrigin(
        old_x, old_y, PhysW(), PhysH(), 0, work);

    if (clamped.x == old_x && clamped.y == old_y && !resized) {
        return; // already on a live monitor at the right scale: no jitter
    }

    DIAG_F("BADGE/Reclamp/001: display change; badge %d,%d -> %d,%d (monitor %llu/%llu, dpi %u)\n",
           old_x, old_y, clamped.x, clamped.y,
           static_cast<unsigned long long>(index),
           static_cast<unsigned long long>(work_areas.size()), target_dpi);

    // Size is only re-applied when the DPI change reallocated the DIB at a new
    // physical extent; SWP_NOSIZE otherwise (same contract as the drag path).
    ::SetWindowPos(hwnd_, nullptr, clamped.x, clamped.y, PhysW(), PhysH(),
                   SWP_NOZORDER | SWP_NOACTIVATE | (resized ? 0 : SWP_NOSIZE));
    if (resized) {
        // ReallocateBuffer destroyed the DIB, so its contents must be redrawn;
        // Render() terminates in UpdateAlpha(), i.e. the re-blit happens inside
        // this call (mirrors the WM_DPICHANGED house pattern below).
        Render();
    }
}

// REQ-R15: physical window size helpers. current_width_/kHeight stay DIP;
// 261128_0001: the layered window carries the pill plus the 8 DIP shadow halo
// on every side, so both physical extents add 2*kShadowPadDip to the DIP value.
// R1-04 (261128_0001 fix round 1): the width axis used to add the halo TWICE
// — once in needed_width and once here — so the window came out 16 DIP
// wider than the pill needed and the card sat 8 DIP off-center with an
// 8-vs-24-DIP asymmetric halo. current_width_ now IS the window DIP width
// (pill + 2*kShadowPadDip, reserved once in needed_width), so PhysW only
// scales it; the height axis never double-counted (kHeight is the UNPADDED
// pill height and PhysH adds the halo exactly once) and stays unchanged.
int FloatingBadge::PhysW() const {
    return emebalachat::ui::ScaleDipsToPixels(current_width_, dpi_);
}

int FloatingBadge::PhysH() const {
    return emebalachat::ui::ScaleDipsToPixels(kHeight + 2 * kShadowPadDip, dpi_);
}

void FloatingBadge::RebindRenderTarget() {
    // 261227 2A: bind over the LIVE DIB (max(cur, target) during a pending
    // shrink) so the right-anchored morph card is never clipped; at rest this
    // is PhysW() exactly.
    const int blit_w = (buffer_px_w_ > 0) ? buffer_px_w_ : PhysW();
    renderer_.Rebind(blit_w, PhysH(), dpi_, /*set_dpi=*/false);
}

void FloatingBadge::SetClickCallback(ActionCallback cb) {
    click_callback_ = std::move(cb);
}

void FloatingBadge::SetDoubleClickCallback(ActionCallback cb) {
    double_click_callback_ = std::move(cb);
}

void FloatingBadge::SetRightClickCallback(ActionCallback cb) {
    right_click_callback_ = std::move(cb);
}

void FloatingBadge::SetPositionCallback(PositionCallback cb) {
    position_callback_ = std::move(cb);
}

// ---------------------------------------------------------------------------
// V10F (261122_0002 P3-C2, UX-3 Option A): 3-zone badge interaction.
// ---------------------------------------------------------------------------

void FloatingBadge::SetZoneLanguageClickCallback(ZoneClickCallback cb) {
    zone_click_callback_ = std::move(cb);
}

void FloatingBadge::SetSwapRequestCallback(ActionCallback cb) {
    swap_request_callback_ = std::move(cb);
}

void FloatingBadge::SetTagClickCallback(ActionCallback cb) {
    tag_click_callback_ = std::move(cb);
}

// Right mini-tag content. The value is stored under data_mutex_ BEFORE the
// thread check (the SetLanguages discipline) and the cross-thread branch only
// posts a re-render, so a reordered WM_BADGE_SET_TAG can never roll the chip
// back to an older tag. Truncated to kMaxEngineTagChars so the chip stays a
// tag instead of growing into a second label.
void FloatingBadge::SetEngineTag(const wchar_t* tag) {
    std::wstring value;
    if (tag != nullptr) {
        value.assign(tag);
    }
    if (value.size() > kMaxEngineTagChars) {
        value.resize(kMaxEngineTagChars);
    }
    DIAG_LOG("UI", "badge_engine_tag len=%d", static_cast<int>(value.size()));
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        changed = (engine_tag_ != value);
        engine_tag_ = std::move(value);
        status_ = EffectiveBadgeStatus(effective_active_, translating_count_);
    }
    if (!hwnd_ || !changed) {
        return;
    }
    DWORD winThreadId = ::GetWindowThreadProcessId(hwnd_, nullptr);
    if (::GetCurrentThreadId() == winThreadId) {
        Render();
    } else {
        ::PostMessageW(hwnd_, WM_BADGE_SET_TAG, 0, 0);
    }
}

void FloatingBadge::SetAutoSendIndicator(bool on) {
    DIAG_LOG("UI", "badge_autosend %d", on ? 1 : 0);
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        changed = (auto_send_indicator_ != on);
        auto_send_indicator_ = on;
        status_ = EffectiveBadgeStatus(effective_active_, translating_count_);
    }
    if (!hwnd_ || !changed) {
        return;
    }
    DWORD winThreadId = ::GetWindowThreadProcessId(hwnd_, nullptr);
    if (::GetCurrentThreadId() == winThreadId) {
        Render();
    } else {
        ::PostMessageW(hwnd_, WM_BADGE_SET_AUTOSEND, on ? 1 : 0, 0);
    }
}

BadgeZoneLayout FloatingBadge::GetZoneLayout() const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    return zone_layout_;
}

// Physical-pixel client x -> the DIP zone planner. WndProc uses it for the
// press zone, the hover wash and WM_SETCURSOR; the same function is exposed so
// a caller's zone tooltips cannot drift from the real hit boxes.
// R1-04/R1-05: the last Render() pass's committed geometry snapshot. A badge
// that never rendered reports window_dip_width == 0, so a pin cannot pass
// vacuously on default-constructed zeros.
BadgeGeometry FloatingBadge::GetGeometry() const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    return geometry_;
}

BadgeZone FloatingBadge::HitTestZone(int client_x) const {
    BadgeZoneLayout layout;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        layout = zone_layout_;
    }
    const int x_dip = emebalachat::ui::ScalePixelsToDips(client_x, dpi_);
    return BadgeZoneForPoint(x_dip, current_width_, layout);
}

// Exactly ONE executor per arrow click: the dedicated swap callback wins over
// the generic zone callback, so a main.cpp that wires both cannot swap twice.
void FloatingBadge::DispatchZoneClick(BadgeZone zone) {
    switch (zone) {
        case BadgeZone::Source:
        case BadgeZone::Target:
            if (zone_click_callback_) {
                zone_click_callback_(BadgeZoneLanguageIndex(zone));
            }
            break;
        case BadgeZone::Swap:
            if (swap_request_callback_) {
                swap_request_callback_();
            } else if (zone_click_callback_) {
                zone_click_callback_(BadgeZoneLanguageIndex(BadgeZone::Swap));
            }
            break;
        case BadgeZone::Tag:
            if (tag_click_callback_) {
                tag_click_callback_();
            }
            break;
        case BadgeZone::Medallion:
        case BadgeZone::None:
        default:
            // Legacy whole-pill behaviour: the medallion (and anything the
            // planner could not attribute) is the pause/cancel toggle.
            if (click_callback_) {
                click_callback_();
            }
            break;
    }
}

void FloatingBadge::ResetIdleTimer() {
    if (hwnd_) {
        ::KillTimer(hwnd_, kTimerIdle);
        ::SetTimer(hwnd_, kTimerIdle, kIdleTimeoutMs, nullptr);
    }
}

// REF-3.6: DIB (re)creation + SetDpi/BindDC tail owned by the shared
// renderer (REQ-R15: DPI tracks the monitor on every reallocation - initial
// create and cross-DPI drags both land here).
void FloatingBadge::ReallocateBuffer(int width, int height) {
    renderer_.ReallocateBuffer(width, height, dpi_);
    // 261227 2A: remember the LIVE DIB extent. While a width-morph shrink is
    // pending the buffer is max(cur, target) - UpdateAlpha/Rebind must blit at
    // this size (Present takes the size with no DIB validation), and the
    // shrink itself is the next reallocation to PhysW().
    if (width > 0) {
        buffer_px_w_ = width;
        width_shrink_pending_ = false;
    }
}

void FloatingBadge::LoadLogoBitmap() {
    if (!dc_render_target_) return;
    if (logo_bitmap_) {
        logo_bitmap_->Release();
        logo_bitmap_ = nullptr;
    }

    std::wstring iconPath = FindAppIconPath();
    if (iconPath.empty()) {
        iconPath = FindLogoPath();
    }
    if (!iconPath.empty()) {
        LoadWicBitmap(dc_render_target_, iconPath, &logo_bitmap_);
    }
}

void FloatingBadge::UpdateAlpha(BYTE alpha) {
    current_alpha_ = alpha;
    // REQ-R15: blit at the physical buffer size; renderer_ performs the
    // GetWindowRect-based ptDst + GetDC(nullptr) ULW sequence identical to the
    // previous inline code.
    // 261227 2A: the LIVE DIB extent, not PhysW() - while a shrink morph is
    // pending the buffer is the larger max(cur, target), and a smaller blit
    // size would crop the morphing card (UpdateLayeredWindow resizes the
    // window to the passed size). At rest buffer_px_w_ == PhysW() exactly.
    const int blit_w = (buffer_px_w_ > 0) ? buffer_px_w_ : PhysW();
    renderer_.Present(hwnd_, blit_w, PhysH(), current_alpha_);
}

// 260922_0001 A4: reentry_allowed caps the device-lost recovery re-render at
// one nested pass (top-level true -> recovery pass false). render_mutex_ is a
// recursive mutex so the nested lock on the same GUI thread is safe.
void FloatingBadge::Render(bool reentry_allowed) {
    if (!hwnd_) return;
    std::lock_guard<std::recursive_mutex> render_lock(render_mutex_);

    BadgeStatus status;
    std::wstring src_code;
    std::wstring tgt_code;
    // 261121_0002 (T4 badge progress): progress numbers + cancel flag ride
    // the same data-mutex snapshot as status_/src_code_/tgt_code_.
    std::size_t progress_index;
    std::size_t progress_total;
    bool cancelling;
    // V10F P3-C2: the right mini-tag payload rides the same data snapshot.
    std::wstring engine_tag;
    bool auto_send_indicator;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        status_ = EffectiveBadgeStatus(effective_active_, translating_count_);
        status = status_;
        src_code = src_code_;
        tgt_code = tgt_code_;
        progress_index = progress_index_;
        progress_total = progress_total_;
        cancelling = cancelling_;
        engine_tag = engine_tag_;
        auto_send_indicator = auto_send_indicator_;
    }

    const auto& theme = ui::GetActiveTheme();
    D2D1_COLOR_F statusColor;
    D2D1_COLOR_F statusTextColor;
    std::wstring statusText;
    switch (status) {
        case BadgeStatus::Active:
            statusColor = ui::ColorFromHex(theme.state_ready);
            statusTextColor = ui::ColorFromHex(theme.state_ready);
            statusText = I18n::Get(StringId::BadgeActive);
            break;
        case BadgeStatus::Translating:
            statusColor = ui::ColorFromHex(theme.state_busy);
            statusTextColor = ui::ColorFromHex(theme.state_busy);
            // 261121_0002 (T4 badge progress): precedence — the cancel
            // feedback label wins over everything; then the local plan-known
            // tick (index 0 + total >= 2), then the cloud per-chunk counter
            // ("{c}/{t}") for genuine multi-chunk runs (ShowChunkProgress).
            // index 0 + total >= 2 is the LOCAL engine's plan-known signal:
            // the frozen protocol carries no per-chunk events, so the client
            // predicts the total at the same 1200-unit cap; "0/n" would be
            // wrong, the chunk COUNT is the honest information. Every other
            // case keeps the pre-feature label byte-identical.
            if (cancelling) {
                statusText = I18n::Get(StringId::BadgeCancelling);
            } else if (progress_index == 0 && emebalachat::ShowChunkProgress(progress_total)) {
                statusText = I18n::Get(StringId::BadgeTranslatingChunks);
                BadgeReplaceAll(statusText, L"{n}", std::to_wstring(progress_total));
            } else if (emebalachat::ShowChunkProgress(progress_total)) {
                statusText = BadgeFillProgressTokens(
                    I18n::Get(StringId::BadgeTranslatingProgress),
                    progress_index, progress_total);
            } else {
                statusText = I18n::Get(StringId::BadgeTranslating);
            }
            break;
        case BadgeStatus::Disabled:
        default:
            statusColor = ui::ColorFromHex(theme.state_off);
            statusTextColor = ui::ColorFromHex(theme.text_secondary);
            statusText = I18n::Get(StringId::BadgePaused);
            break;
    }

    std::wstring display_src = (src_code == L"AUTO" || src_code == L"Auto" || src_code == L"Auto Detect")
        ? I18n::Get(StringId::AutoDetect) : src_code;
    std::wstring lang_part = display_src + L" \u2192 " + tgt_code;
    std::wstring div_part = L"  |  ";
    std::wstring status_part = statusText;
    std::wstring display_label = lang_part + div_part + status_part;

    // 261227 2A (audit §4.3 item 2): clone the text formats under the active
    // UI locale (CloneFormatWithLocale) before shaping - locale is
    // creation-only in DWrite, so a locale change swaps the format object.
    SyncFormatLocale();

    // Measure exact text dimensions using DirectWrite TextLayout
    IDWriteTextLayout* textLayout = nullptr;
    DWRITE_TEXT_METRICS metrics = {};
    IDWriteTextFormat* baseFormat = text_format_ ? text_format_ : code_format_;
    if (dwrite_factory_ && baseFormat) {
        dwrite_factory_->CreateTextLayout(
            display_label.c_str(),
            static_cast<UINT32>(display_label.size()),
            baseFormat,
            2000.0f,
            static_cast<float>(kHeight),
            &textLayout
        );
        if (textLayout) {
            // 261128_0001: the v0.10.4 sweep COMMENT claimed +0.3 DIP character
            // tracking but never applied it (dead branch) — the claim is now
            // real: IDWriteTextLayout1 (Win8+) gets 0.3 DIP lead/trail spacing
            // over the whole label; the QI simply fails on anything older and
            // the label renders untracked (safe no-op). Metrics are read AFTER
            // the spacing is applied, so the centering math below and the
            // dynamic pill width stay exact. Skipped for the 4 RTL UI locales
            // (ar/fa/ur/he): extra advance on joining Arabic-script runs can
            // visually split ligatures, and the badge label there carries the
            // localized status text.
            const bool tracking_safe =
                DirectionForLocale(I18n::GetCurrentLocale()) != TextDirection::RTL;
            if (theme.use_mono_tags) {
                textLayout->SetFontFamilyName(
                    theme.font_mono,
                    DWRITE_TEXT_RANGE{0, static_cast<UINT32>(lang_part.size())});







            }
            if (tracking_safe) {
                IDWriteTextLayout1* layout1 = nullptr;
                if (SUCCEEDED(textLayout->QueryInterface(
                        __uuidof(IDWriteTextLayout1),
                        reinterpret_cast<void**>(&layout1))) && layout1) {
                    layout1->SetCharacterSpacing(
                        0.3f, 0.3f, 0.0f,
                        DWRITE_TEXT_RANGE{0, static_cast<UINT32>(display_label.size())});
                    layout1->Release();
                }
            }
            // 261227 2A (audit §4.3 item 2): tabular figures on the LAYOUT so
            // the {c}/{t}/{n} counters hold a stable width while they tick.
            ui::ApplyTabularFigures(textLayout);
            textLayout->GetMetrics(&metrics);
        }
    }

    // Mathematical symmetrical centering calculation:
    // 18x18 mini circular medallion with status glow ring
    float medallionSize = 18.0f;
    float medallionRadius = medallionSize * 0.5f; // 9.0f
    float gap = 8.5f;
    // R2-12b (FIX-B2): the gold seal ring is drawn OUTSIDE medallionSize. The
    // layout used to size the medallion at 18 DIP while the ring's outer edge
    // reached 22.4 DIP (r=13.0 + 0.4 stroke), so it ate 4.4 DIP of the gap
    // before the label (8.5 -> 4.1 DIP) and shifted the group 2.2 DIP left.
    // kRingPad is the ring's reserved half-width: the ring now sits at
    // medallionRadius + 2.5f (= 11.5, outer edge 11.95) inside the 12.0 pad.
    const float kRingPad = 0.0f;
    const float medallionVisualW = medallionSize + kRingPad * 2.0f; // 24.0f
    float textWidth = metrics.widthIncludingTrailingWhitespace;

    // V10F P3-C2 (UX-3 Option A): right mini-tag = engine tag ("G"/"L"/"AI"/
    // "U") plus the optional auto-send marker. Measured at 9.5 DIP in the same
    // Consolas format the code runs already use, so the chip keeps the
    // "instrument tag" look without a second text format. No tag -> zero added
    // width, which keeps every pre-existing pill-width pin (dynamic sizing /
    // drag-pair guard) byte-identical.
    std::wstring tag_text;
    if (!engine_tag.empty()) {
        tag_text = engine_tag;
    }
    if (auto_send_indicator) {
        if (!tag_text.empty()) {
            tag_text += L' ';
        }
        tag_text += L"\u21B5";
    }
    const bool has_tag = !tag_text.empty();
    float tagWidth = 0.0f;
    if (has_tag && dwrite_factory_ && code_format_) {
        IDWriteTextLayout* tagMeasureLayout = nullptr;
        dwrite_factory_->CreateTextLayout(
            tag_text.c_str(),
            static_cast<UINT32>(tag_text.size()),
            code_format_,
            1000.0f,
            static_cast<float>(kHeight),
            &tagMeasureLayout);
        if (tagMeasureLayout) {
            tagMeasureLayout->SetFontSize(
                kTagFontSize, DWRITE_TEXT_RANGE{0, static_cast<UINT32>(tag_text.size())});
            DWRITE_TEXT_METRICS tagMetrics = {};
            if (SUCCEEDED(tagMeasureLayout->GetMetrics(&tagMetrics))) {
                tagWidth = tagMetrics.widthIncludingTrailingWhitespace + kTagPadX * 2.0f;
            }
            tagMeasureLayout->Release();
        }
        if (tagWidth <= 0.0f) {
            // DirectWrite refused the layout: estimate from a rough advance so
            // the chip still lands on the right edge (the label stays exact).
            tagWidth = kTagPadX * 2.0f +
                       static_cast<float>(tag_text.size()) * kTagFallbackAdvance;
        }
        tagWidth = (std::max)(kTagMinWidth, tagWidth);
    }
    const float tagGap = has_tag ? kTagGap : 0.0f;
    float totalContentWidth =
        medallionVisualW + gap + textWidth + (has_tag ? tagGap + tagWidth : 0.0f);
    float sidePadding = 18.0f; // pill curvature breathing room on each side

    // 261128_0001: reserve the 8 DIP shadow halo on both sides so the pill
    // card (inset by kShadowPadDip in the DIB) still fits the content width.
    // R1-04 (fix round 1): this is the ONE place the width-axis halo is
    // added — current_width_ (and therefore GetZoneLayout/HitTestZone) is
    // the full window DIP width; PhysW() scales it without re-padding.
    int needed_width = static_cast<int>(std::ceil(totalContentWidth + (sidePadding * 2.0f))) +
                       2 * kShadowPadDip;
    int dynamic_width = (std::max)(180, needed_width);

    // If width changed or buffer unallocated, reallocate buffer and resize window
    if (dynamic_width != current_width_ || !renderer_.has_bitmap()) {
        // 261227 P0-09 (b): resizing with SWP_NOMOVE kept the LEFT edge fixed,
        // so a pill docked near the right edge of the work area pushed its
        // right half off-screen whenever the label grew (Active -> Translating
        // (2/5)). Anchor the RIGHT edge when the badge sits in the right half
        // of the monitor work area, and always clamp the new extent into it.
        const int old_w_px = PhysW();
        current_width_ = dynamic_width; // layout truth: immediate (p3_c2 live pins)
        // 261227 2A (audit §3.3-A pill-width row): the DIB allocates ONCE at
        // max(cur, target) - an expand resizes immediately (the block below), a
        // shrink defers the single window/DIB shrink to spring settle
        // (FinishWidthShrink), and the drawn card morphs inside the buffer.
        const int target_px = PhysW();
        const bool morph_allowed =
            !ui::motion::ReducedMotionEnabled() && layout_committed_;
        if (target_px > buffer_px_w_ || !renderer_.has_bitmap() || !morph_allowed) {
            // REQ-R15: DIP layout width -> physical buffer & window width.
            ReallocateBuffer(PhysW(), PhysH());
            if (hwnd_) {
                RECT rc = {};
                if (::GetWindowRect(hwnd_, &rc)) {
                    const int new_w = PhysW();
                    const int new_h = PhysH();
                    int nx = rc.left;
                    const POINT center = { rc.left + old_w_px / 2, (rc.top + rc.bottom) / 2 };
                    HMONITOR hMon = ::MonitorFromPoint(center, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi = {};
                    mi.cbSize = sizeof(MONITORINFO);
                    if (::GetMonitorInfoW(hMon, &mi)) {
                        const int work_mid_x =
                            mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left) / 2;
                        if (rc.right > work_mid_x) {
                            nx = rc.right - new_w; // right-edge anchor
                        }
                        const POINT clamped = emebalachat::ui::ClampWindowOrigin(
                            nx, rc.top, new_w, new_h, 0, mi.rcWork);
                        nx = clamped.x;
                        ::SetWindowPos(hwnd_, nullptr, nx, clamped.y, new_w, new_h,
                                       SWP_NOZORDER | SWP_NOACTIVATE);
                    } else {
                        ::SetWindowPos(hwnd_, nullptr, nx, rc.top, new_w, new_h,
                                       SWP_NOZORDER | SWP_NOACTIVATE);
                    }
                }
            }
        } else if (target_px < buffer_px_w_) {
            width_shrink_pending_ = true; // deferred: one resize on settle
        } else {
            width_shrink_pending_ = false; // buffer already at the target
        }
        // Spring1D (k=380, zeta=0.92) retargets the DRAWN card width; the
        // layout/zones above already read the final current_width_.
        if (layout_committed_) {
            width_spring_.SetTarget(static_cast<float>(dynamic_width));
            if (ui::motion::ReducedMotionEnabled()) width_spring_.SnapToTarget();
            width_morphing_ = !ui::motion::ReducedMotionEnabled() &&
                (width_spring_.Offset() > kWidthSettleDip ||
                 std::fabs(width_spring_.Velocity()) > kWidthSettleVel);
            if (width_morphing_) {
                EnsureAnimRunning();
            } else {
                width_spring_.SnapToTarget();
                if (width_shrink_pending_) FinishWidthShrink(); // settle without a tick
            }
        } else {
            // First layout: snap (no morph on Create's initial Render).
            width_spring_.ResetTo(static_cast<float>(dynamic_width), 0.0f,
                                  static_cast<float>(dynamic_width));
            width_morphing_ = false;
        }
        layout_committed_ = true;
    }

    if (!dc_render_target_) {
        if (textLayout) textLayout->Release();
        return;
    }

    // Exact horizontal and vertical dead-center coordinates
    // Mathematical symmetry: Left margin to medallion == Right margin from text end to pill edge
    // R2-12b (FIX-B2): the VISUAL medallion (ring included) is the layout box,
    // so the ring's outer edge and the label's start are what get balanced.
    float startX = (static_cast<float>(current_width_) - totalContentWidth) / 2.0f;
    // 261227 2A (audit §3.3-A pill-width row): the DRAWN card eases toward the
    // layout width through Spring1D while zones/geometry stay pinned to the
    // final width (the p3_c2 live-layout and R1-04 pins read those). At rest
    // draw == buffer == current_width_, so every expression below collapses to
    // the original geometry byte-for-byte.
    const float draw_width = DrawWidthDip();
    const float buffer_dip = static_cast<float>(
        emebalachat::ui::ScalePixelsToDips(buffer_px_w_, dpi_));
    const bool width_morph_paint = draw_width < buffer_dip - 0.01f;
    float card_left_draw;
    float card_right_draw;
    if (width_morph_paint && ShouldRightAnchor()) {
        // Right edge anchored (P0-09): the card hugs the live window's right
        // edge, so the expand and the deferred shrink both stay continuous.
        card_right_draw = buffer_dip - static_cast<float>(kShadowPadDip) - 0.5f;
        card_left_draw =
            buffer_dip + static_cast<float>(kShadowPadDip) + 0.5f - draw_width;
    } else if (width_morph_paint) {
        card_left_draw = static_cast<float>(kShadowPadDip) + 0.5f;
        card_right_draw = draw_width - static_cast<float>(kShadowPadDip) - 0.5f;
    } else {
        card_left_draw = static_cast<float>(kShadowPadDip) + 0.5f;
        card_right_draw = static_cast<float>(current_width_) -
                          static_cast<float>(kShadowPadDip) - 0.5f;
    }
    const float startX_draw = width_morph_paint
        ? ((card_left_draw + card_right_draw) * 0.5f - totalContentWidth * 0.5f)
        : startX;
    float dotCenterX = startX_draw + medallionVisualW * 0.5f;
    float dotCenterY = static_cast<float>(kHeight + 2 * kShadowPadDip) / 2.0f;

    float textX = startX + medallionVisualW + gap;
    const float tagX = textX + textWidth + tagGap;
    // Draw-space twins of the label origins (equal at rest; the morph paint
    // shifts only the drawing, never the zone planner or the snapshot).
    const float textX_draw = startX_draw + medallionVisualW + gap;
    const float tagX_draw = textX_draw + textWidth + tagGap;

    // V10F P3-C2 (UX-3 Option A): derive the three hit zones from the measured
    // label runs. HitTestTextPosition returns the exact DIP offset of the arrow
    // glyph and of the first TGT character inside the SAME layout that is
    // drawn, so the zones follow each locale's real advances (CJK targets, the
    // localized "Auto Detect", the mono face) instead of character counts. A
    // proportional split is the fallback when the hit test fails; the planner
    // only needs the boundaries to be monotonic.
    BadgeZoneLayout zone_layout;
    // 261227 2A: arrow-slot centre (layout offsets, origin-relative) for the
    // baked icons::AddSwap glyph drawn in the label pass below.
    float arrow_center_offset = -1.0f;
    zone_layout.source_begin = static_cast<int>(std::floor(textX));
    {
        float swap_offset = -1.0f;
        float target_offset = -1.0f;
        if (textLayout) {
            const UINT32 swap_pos = static_cast<UINT32>(display_src.size() + 1);
            const UINT32 target_pos = static_cast<UINT32>(display_src.size() + 3);
            DWRITE_HIT_TEST_METRICS htm = {};
            float hit_x = 0.0f;
            float hit_y = 0.0f;
            if (SUCCEEDED(textLayout->HitTestTextPosition(swap_pos, FALSE, &hit_x, &hit_y, &htm))) {
                swap_offset = hit_x;
            }
            if (SUCCEEDED(textLayout->HitTestTextPosition(target_pos, FALSE, &hit_x, &hit_y, &htm))) {
                target_offset = hit_x;
            }
        }
        if (swap_offset < 0.0f || target_offset <= swap_offset) {
            const float label_len =
                static_cast<float>(display_label.empty() ? 1u : display_label.size());
            swap_offset =
                textWidth * (static_cast<float>(display_src.size() + 1) / label_len);
            target_offset =
                textWidth * (static_cast<float>(display_src.size() + 3) / label_len);
        }
        if (swap_offset >= 0.0f && target_offset > swap_offset) {
            arrow_center_offset = (swap_offset + target_offset) * 0.5f;
        }
        zone_layout.swap_begin = static_cast<int>(std::floor(textX + swap_offset));
        zone_layout.target_begin = static_cast<int>(std::floor(textX + target_offset));
        // Keep the planner total under every metric quirk: a boundary can never
        // collapse onto (or invert with) the boundary to its left.
        if (zone_layout.swap_begin <= zone_layout.source_begin) {
            zone_layout.swap_begin = zone_layout.source_begin + 1;
        }
        if (zone_layout.target_begin <= zone_layout.swap_begin) {
            zone_layout.target_begin = zone_layout.swap_begin + 1;
        }
        zone_layout.tag_begin = has_tag ? static_cast<int>(std::floor(tagX)) : -1;
        if (zone_layout.tag_begin >= 0 && zone_layout.tag_begin <= zone_layout.target_begin) {
            zone_layout.tag_begin = zone_layout.target_begin + 1;
        }
    }
    // R1-04 / R1-05 (261128_0001 fix round 1): the vertical anchors are
    // hoisted ABOVE the publish so the snapshot and the draw pass read the
    // very same values. The pill band sits at Y = kShadowPadDip with CENTER
    // paragraph alignment against a kHeight layout band (ink-center =
    // pad + kHeight/2 = pill center); the chip band centers inside the full
    // padded window height.
    const float textY = static_cast<float>(kShadowPadDip);
    const bool chip_shown = has_tag && tagWidth > 0.0f;
    const float tag_top =
        (static_cast<float>(kHeight + 2 * kShadowPadDip) - kTagHeight) * 0.5f;

    BadgeGeometry geometry;
    geometry.pill_left = static_cast<float>(kShadowPadDip) + 0.5f;
    geometry.pill_top = static_cast<float>(kShadowPadDip) + 0.5f;
    geometry.pill_right =
        static_cast<float>(current_width_) - static_cast<float>(kShadowPadDip) - 0.5f;
    geometry.pill_bottom =
        static_cast<float>(kShadowPadDip) + static_cast<float>(kHeight) - 0.5f;
    geometry.tag_left = chip_shown ? tagX : 0.0f;
    geometry.tag_top = chip_shown ? tag_top : 0.0f;
    geometry.tag_right = chip_shown ? tagX + tagWidth : 0.0f;
    geometry.tag_bottom = chip_shown ? tag_top + kTagHeight : 0.0f;
    geometry.label_text_top = textY;
    geometry.tag_text_top = chip_shown ? tag_top : 0.0f;
    geometry.tag_band_height = chip_shown ? kTagHeight : 0.0f;
    geometry.window_dip_width = current_width_;
    geometry.window_dip_height = kHeight + 2 * kShadowPadDip;
    geometry.shadow_pad_dip = kShadowPadDip;
    geometry.has_tag = chip_shown;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        zone_layout_ = zone_layout;
        geometry_ = geometry;
    }

    // REQ-R15 note: everything above is authored in DIPs; the render target
    // DPI converts to physical at rasterization. The DirectWrite layout was
    // measured against the same DIP coordinate space, so centering math is
    // scale-correct on any monitor.

    // ROOT CAUSE FIX:
    // text_format_ has SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER).
    // When textLayout is created with maxHeight = kHeight (38.0f), DirectWrite
    // automatically centers the text line vertically inside [0, kHeight].
    // 261128_0001: the window is now kHeight + 2*kShadowPadDip tall, so the
    // layout band must be OFFSET by the top pad (DrawTextLayout at Y =
    // kShadowPadDip); any offset inside the band would double-center the text.
    // Drawing at exactly Y = kShadowPadDip keeps the 100% dead-center
    // alignment (textY hoisted above with the geometry snapshot).

    RebindRenderTarget();
    // 261227 2A: warm the zero-COM-allocation caches and bake the overlay
    // geometry once (factory lifetime; every getter null-checks per frame).
    brushes_.Attach(dc_render_target_);
    EnsureOverlayGeometries();
    dc_render_target_->BeginDraw();
    dc_render_target_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
    // 261227 2A: entrance/exit frame transform - scale + slide INSIDE the
    // 8 DIP halo (constant DIB size; the +6 DIP slide lands while the alpha
    // is still low, so the shadow never clips).
    const bool frame_xform =
        (frame_scale_ != 1.0f) || (frame_y_dip_ != 0.0f);
    if (frame_xform) {
        const D2D1_POINT_2F pivot = D2D1::Point2F(
            (card_left_draw + card_right_draw) * 0.5f,
            static_cast<float>(kHeight + 2 * kShadowPadDip) * 0.5f);
        dc_render_target_->SetTransform(
            D2D1::Matrix3x2F::Scale(frame_scale_, frame_scale_, pivot) *
            D2D1::Matrix3x2F::Translation(0.0f, frame_y_dip_));
    }

    // 1. Pill background: Emebala navy (brand palette, session 261029_0001) —
    //    a subtle top-to-bottom illumination over the poster navy, matching
    //    the tooltip card / About window family instead of the old generic
    //    obsidian AI-pill gradient.
    // 261128_0001 (designer-report.md §3): the pill card sits kShadowPadDip
    // inside the window on every side; DrawElevatedCard's expanding soft
    // shadow then has a full 8 DIP of transparent DIB to fade into and never
    // clips at the layered-window edge.
    // R1-04 (fix round 1): with the halo added once (in needed_width),
    // current_width_ IS the window DIP width, so the pill card spans
    // [pad, window - pad] and BOTH halo rings measure exactly
    // kShadowPadDip — the vertical band [pad, pad + kHeight] inside the
    // kHeight + 2*pad window, mirrored onto x.
    // 261227 2A: the pill CARD paints at the morph width; the geometry
    // snapshot above keeps the final layout for the R1-04/P3-C2 pins (both
    // rects are identical at rest).
    const D2D1_RECT_F cardRect = D2D1::RectF(
        card_left_draw, geometry.pill_top,
        card_right_draw, geometry.pill_bottom);
    ui::DrawElevatedCard(
        dc_render_target_,
        cardRect,
        theme.badge_radius,
        1.0f,
        theme,
        1.0f,
        static_cast<float>(kShadowPadDip));
    if (is_hovered_) {
        ID2D1SolidColorBrush* hoverBorderBrush = nullptr;
        dc_render_target_->CreateSolidColorBrush(
            ui::ColorFromHex(theme.border_hover, theme.border_hover_alpha),
            &hoverBorderBrush);
        if (hoverBorderBrush) {
            const D2D1_ROUNDED_RECT hoverRr = D2D1::RoundedRect(
                cardRect, theme.badge_radius, theme.badge_radius);
            dc_render_target_->DrawRoundedRectangle(hoverRr, hoverBorderBrush, 1.0f);
            hoverBorderBrush->Release();
        }
    }

    // V10F P3-C2 (UX-3 Option A): the hovered language slice gets a soft
    // surface wash drawn with the same rounded-rect vocabulary as the card (no
    // new assets). It sits UNDER the label text, so the run stays crisp.
    // 261228 (review-motion.md P2 #4, amended): draw while hovered OR while
    // the 150 ms out-tween runs, and read the RETAINED wash zone -
    // WM_MOUSELEAVE / a zone change clears or replaces hovered_zone_ before
    // the fade finishes, which used to pop the wash instantly.
    if (is_hovered_ || wash_running_) {
        // 261227 2A (audit §3.3-A zone-hover row): the wash rides the DRAWN
        // text origin and its alpha is the 110 ms in / 150 ms out tween
        // (0 .. 0.55 surface_hover) instead of snapping to full.
        const float wash_shift = startX_draw - startX;
        const float wash_amount = wash_.Value();
        float wash_left = 0.0f;
        float wash_right = 0.0f;
        switch (g_active_wash_zone) {
            case BadgeZone::Source:
                wash_left = static_cast<float>(zone_layout.source_begin) + wash_shift;
                wash_right = static_cast<float>(zone_layout.swap_begin) + wash_shift;
                break;
            case BadgeZone::Swap:
                wash_left = static_cast<float>(zone_layout.swap_begin) + wash_shift;
                wash_right = static_cast<float>(zone_layout.target_begin) + wash_shift;
                break;
            case BadgeZone::Target:
                wash_left = static_cast<float>(zone_layout.target_begin) + wash_shift;
                wash_right = has_tag ? tagX_draw : (textX_draw + textWidth);
                break;
            default:
                break;
        }
        if (wash_right > wash_left && wash_amount > 0.01f) {
            ID2D1SolidColorBrush* washBrush = nullptr;
            dc_render_target_->CreateSolidColorBrush(
                ui::ColorFromHex(theme.surface_hover, 0.55f * wash_amount),
                &washBrush);
            if (washBrush) {
                const float wash_h = 22.0f;
                const float wash_top =
                (static_cast<float>(kHeight + 2 * kShadowPadDip) - wash_h) * 0.5f;
                const D2D1_ROUNDED_RECT washRr = D2D1::RoundedRect(
                    D2D1::RectF(wash_left, wash_top, wash_right, wash_top + wash_h),
                    4.0f, 4.0f);
                dc_render_target_->FillRoundedRectangle(washRr, washBrush);
                washBrush->Release();
            }
        }
    }
    /*












            ),


        );

    }



        kRadius,
        kRadius
    );

    if (bgGradient) {
        dc_render_target_->FillRoundedRectangle(&fillRect, bgGradient);
        bgGradient->Release();
    } else {
        ID2D1SolidColorBrush* solidBg = nullptr;

        if (solidBg) {
            dc_render_target_->FillRoundedRectangle(&fillRect, solidBg);
            solidBg->Release();
        }
    }

    // 2. Hairline border: 1px lapis + warm-white top rim light (the "seal"
    //    motif shared with the tooltip card and the About window; replaces
    //    the old white→status gradient rim that read as a generic glow pill).
    //    R2-12e (FIX-B2): the hairline was #33507E @0.85, which measures only
    //    1.96:1 against a dark-navy IDE backdrop (#0B1324) and let the pill's
    //    silhouette dissolve. #4A6CA3 (lapis-hi) @0.90 keeps the same brand
    //    hue while the edge stays readable over dark apps.
    ID2D1SolidColorBrush* borderBrush = nullptr;


    D2D1_ROUNDED_RECT strokeRect = D2D1::RoundedRect(
        D2D1::RectF(0.5f, 0.5f, static_cast<float>(current_width_) - 0.5f, static_cast<float>(kHeight) - 0.5f),
        kRadius - 0.5f,
        kRadius - 0.5f
    );

    if (borderBrush) {
        dc_render_target_->DrawRoundedRectangle(&strokeRect, borderBrush, 1.0f);
        borderBrush->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f));
        // R2-12a (FIX-B2): the rim light must stay inside the capsule's flat
        // top tangent segment. At y = 1.5f the border curve sits at
        // x = kRadius - sqrt((kRadius-0.5)^2 - (kRadius-1.5)^2) ~= 13.0 DIP,
        // so the old 0.6 x kRadius start (11.4) poked ~1.6 DIP of white line
        // outside the rounded corners (the "whisker" visible at 144 DPI).

            D2D1::Point2F(kRadius, 1.5f),
            D2D1::Point2F(static_cast<float>(current_width_) - kRadius, 1.5f),
            borderBrush, 1.0f);
        borderBrush->Release();
    }

    */
    // 3. Logo medallion (18x18): status-tinted disc with crisp status ring.
    //    the status disc stays saturated for glanceability, ringed by its own
    //    crisp status ring and a thin antique-gold outer ring echoing the About
    //    window's twin-gold seal.
    //    R2-12b (FIX-B2): the intermediate status-tinted outerRing that used to
    //    sit at r + 2.4f is GONE. With the gold ring near it the two warm rings
    //    read as one fuzzy "onion ring" in the Translating state (amber #F59E0B
    //    @0.38 and gold #D4AF37 were only 0.7 px apart), so the medallion is now
    //    a clean 2-ring signet: saturated status disc ring + gold seal ring.
    D2D1_ELLIPSE medalCircle = D2D1::Ellipse(D2D1::Point2F(dotCenterX, dotCenterY), medallionRadius, medallionRadius);

    // Medallion base (REQ-024: circular background tinted with the status
    // color — Active=emerald, Translating=amber, Disabled=slate — instead of
    // the previous fixed dark fill. statusColor is already computed by the
    // switch above; halo/ring/text/alpha logic untouched, same 0.95f alpha.)
    ID2D1SolidColorBrush* medalBgBrush = nullptr;
    const D2D1_COLOR_F medalFill = (status == BadgeStatus::Disabled)
        ? ui::ColorFromHex(theme.surface_elevated, 0.95f)
        : D2D1::ColorF(statusColor.r, statusColor.g, statusColor.b, 0.95f);
    dc_render_target_->CreateSolidColorBrush(medalFill, &medalBgBrush);
    if (medalBgBrush) {
        dc_render_target_->FillEllipse(&medalCircle, medalBgBrush);
        medalBgBrush->Release();
    }

    // Medallion icon / logo content (centered 13x13 within the 18x18 medallion)
    if (logo_bitmap_) {
        D2D1_RECT_F logoRect = D2D1::RectF(dotCenterX - 6.5f, dotCenterY - 6.5f, dotCenterX + 6.5f, dotCenterY + 6.5f);
        dc_render_target_->DrawBitmap(
            logo_bitmap_,
            logoRect,
            1.0f,
            D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
        );
    } else {
        // Fallback: core status dot if no bitmap is loaded
        ID2D1SolidColorBrush* coreBrush = nullptr;
        dc_render_target_->CreateSolidColorBrush(statusColor, &coreBrush);
        if (coreBrush) {
            D2D1_ELLIPSE core = D2D1::Ellipse(D2D1::Point2F(dotCenterX, dotCenterY), 4.0f, 4.0f);
            dc_render_target_->FillEllipse(&core, coreBrush);
            coreBrush->Release();
        }
    }

    // Status ring stroke around the medallion
    ID2D1SolidColorBrush* statusRingBrush = nullptr;
    const D2D1_COLOR_F medalRing = (status == BadgeStatus::Disabled)
        ? ui::ColorFromHex(theme.border_subtle, theme.border_subtle_alpha)
        : statusColor;
    dc_render_target_->CreateSolidColorBrush(medalRing, &statusRingBrush);
    if (statusRingBrush) {
        dc_render_target_->DrawEllipse(&medalCircle, statusRingBrush, 1.2f);
        statusRingBrush->Release();
    }

    // Gold signet ring — the outermost, thinnest ring (About-window seal cue).
    // R2-12b (FIX-B2): r = medallionRadius + 2.5f with a 0.9 stroke puts the
    // ring's outer edge at 11.95 DIP, exactly inside the kRingPad (12.0) the
    /*
    {


        if (goldRingBrush) {
            D2D1_ELLIPSE goldRing = D2D1::Ellipse(D2D1::Point2F(dotCenterX, dotCenterY),
                                                  medallionRadius + 2.5f, medallionRadius + 2.5f);
            dc_render_target_->DrawEllipse(&goldRing, goldRingBrush, 0.9f);
            goldRingBrush->Release();
        }
    }

    */
    // 4. Label text (multi-tone typography & mathematically centered)
    //    brand sand-white + lapis-gray divider per the 261029_0001 palette)
    ID2D1SolidColorBrush* langBrush = nullptr;
    ID2D1SolidColorBrush* divBrush = nullptr;
    ID2D1SolidColorBrush* statusTextBrush = nullptr;

    dc_render_target_->CreateSolidColorBrush(ui::ColorFromHex(theme.text_primary, 1.0f), &langBrush);
    dc_render_target_->CreateSolidColorBrush(ui::ColorFromHex(theme.text_secondary, 0.65f), &divBrush);
    dc_render_target_->CreateSolidColorBrush(statusTextColor, &statusTextBrush);

    if (textLayout) {
        if (langBrush) {
            DWRITE_TEXT_RANGE langRange = { 0, static_cast<UINT32>(lang_part.length()) };
            textLayout->SetDrawingEffect(langBrush, langRange);
            textLayout->SetFontWeight(DWRITE_FONT_WEIGHT_MEDIUM, langRange);
            // 261227 2A (audit §4.3 item 3): hide the U+2192 run - the baked
            // icons::AddSwap glyph is drawn in its place after the layout, so
            // every metric, zone boundary and hit test stays byte-identical.
            // The layout AddRefs the drawing effect, so the ghost releases here.
            ID2D1SolidColorBrush* arrowGhost = nullptr;
            dc_render_target_->CreateSolidColorBrush(
                D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f), &arrowGhost);
            if (arrowGhost) {
                textLayout->SetDrawingEffect(
                    arrowGhost,
                    DWRITE_TEXT_RANGE{static_cast<UINT32>(display_src.size() + 1), 1});
                arrowGhost->Release();
            }
        }
        if (divBrush) {
            DWRITE_TEXT_RANGE divRange = {
                static_cast<UINT32>(lang_part.length()),
                static_cast<UINT32>(div_part.length())
            };
            textLayout->SetDrawingEffect(divBrush, divRange);
            textLayout->SetFontWeight(DWRITE_FONT_WEIGHT_REGULAR, divRange);
        }
        if (statusTextBrush) {
            DWRITE_TEXT_RANGE statusRange = {
                static_cast<UINT32>(lang_part.length() + div_part.length()),
                static_cast<UINT32>(status_part.length())
            };
            textLayout->SetDrawingEffect(statusTextBrush, statusRange);
            textLayout->SetFontWeight(DWRITE_FONT_WEIGHT_SEMI_BOLD, statusRange);
        }

        dc_render_target_->DrawTextLayout(
            D2D1::Point2F(textX_draw, textY),
            textLayout,
            langBrush ? langBrush : statusTextBrush
        );

        // 261227 2A (audit §4.3 item 3): the swap glyph is the baked
        // icons::AddSwap path (1.5 DIP round caps/joins) centred in the arrow
        // slot, drawn over the now-invisible U+2192 run.
        if (swap_icon_geo_ && arrow_center_offset >= 0.0f && langBrush) {
            const float arrow_cx = textX_draw + arrow_center_offset;
            const float arrow_cy = textY + static_cast<float>(kHeight) * 0.5f;
            const D2D1_RECT_F arrow_box = D2D1::RectF(
                arrow_cx - 6.0f, arrow_cy - 6.0f, arrow_cx + 6.0f, arrow_cy + 6.0f);
            D2D1_MATRIX_3X2_F previous = D2D1::Matrix3x2F::Identity();
            dc_render_target_->GetTransform(&previous);
            dc_render_target_->SetTransform(
                ui::icons::GridMatrix(arrow_box) * previous);
            dc_render_target_->DrawGeometry(
                swap_icon_geo_, langBrush, ui::icons::kStrokeDip,
                ui::icons::RoundStrokeStyle(d2d_factory_));
            dc_render_target_->SetTransform(previous);
        }
    }

    if (langBrush) langBrush->Release();
    if (divBrush) divBrush->Release();
    if (statusTextBrush) statusTextBrush->Release();
    if (textLayout) textLayout->Release();

    // V10F P3-C2 (UX-3 Option A): right mini-tag chip. Same primitives as the
    // pill (rounded rect + 1 DIP stroke) so it reads as part of the badge and
    // not as a second widget; hovering it warms the stroke to the theme hover
    // token, the only affordance such a small target can afford.
    if (chip_shown) {
        // R1-05 (261128_0001 fix round 1): the chip rect and its label come
        // from the SAME snapshot. Pre-fix the label layout was measured
        // against a kHeight band and drawn at Y = 0, so CENTER paragraph
        // alignment ink-centered it at kHeight/2 = 19 DIP - 8 DIP above the
        // chip center at tag_top + kTagHeight/2 = 27. Drawing a chip-height
        // band at the chip origin co-centers text and chip.
        const D2D1_ROUNDED_RECT tagRr = D2D1::RoundedRect(
            D2D1::RectF(tagX_draw, geometry.tag_top,
                        tagX_draw + tagWidth, geometry.tag_bottom),
            kTagRadius, kTagRadius);
        const bool tag_hovered = is_hovered_ && hovered_zone_ == BadgeZone::Tag;
        ID2D1SolidColorBrush* tagFillBrush = nullptr;
        // 261227 2A: the Tag zone is a wash zone too - its fill eases with the
        // same 110/150 ms tween (0.55 .. 0.90 surface_hover).
        dc_render_target_->CreateSolidColorBrush(
            ui::ColorFromHex(theme.surface_hover,
                             tag_hovered ? (0.55f + 0.35f * wash_.Value()) : 0.55f),
            &tagFillBrush);
        if (tagFillBrush) {
            dc_render_target_->FillRoundedRectangle(tagRr, tagFillBrush);
            tagFillBrush->Release();
        }
        ID2D1SolidColorBrush* tagEdgeBrush = nullptr;
        dc_render_target_->CreateSolidColorBrush(
            tag_hovered ? ui::ColorFromHex(theme.border_hover, theme.border_hover_alpha)
                        : ui::ColorFromHex(theme.border_subtle, theme.border_subtle_alpha),
            &tagEdgeBrush);
        if (tagEdgeBrush) {
            dc_render_target_->DrawRoundedRectangle(tagRr, tagEdgeBrush, 1.0f);
            tagEdgeBrush->Release();
        }
        IDWriteTextLayout* tagLayout = nullptr;
        if (dwrite_factory_ && code_format_) {
            dwrite_factory_->CreateTextLayout(
                tag_text.c_str(),
                static_cast<UINT32>(tag_text.size()),
                code_format_,
                tagWidth,
                geometry.tag_band_height, // R1-05: the CHIP band, not kHeight
                &tagLayout);
        }
        ID2D1SolidColorBrush* tagTextBrush = nullptr;
        dc_render_target_->CreateSolidColorBrush(
            ui::ColorFromHex(theme.text_secondary, 1.0f), &tagTextBrush);
        if (tagLayout) {
            tagLayout->SetFontSize(
                kTagFontSize, DWRITE_TEXT_RANGE{0, static_cast<UINT32>(tag_text.size())});
            tagLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            if (tagTextBrush) {
                dc_render_target_->DrawTextLayout(
                    D2D1::Point2F(tagX_draw, geometry.tag_text_top),
                    tagLayout, tagTextBrush);
            }
        }
        if (tagTextBrush) tagTextBrush->Release();
        if (tagLayout) tagLayout->Release();
    }

    // 261227 2A (audit §3.3-A rows 4-5): the Translating overlay runs ONLY
    // while Translating && visible (reduced motion gets the static ring drawn
    // inside DrawBusyOverlay); the feedback paint covers the Success ripple /
    // crossfade and the reduced-motion static tint.
    if (status == BadgeStatus::Translating &&
        visible_.load(std::memory_order_relaxed)) {
        DrawBusyOverlay(theme, dotCenterX, dotCenterY, medallionRadius, cardRect);
    }
    if (feedback_active_) {
        DrawFeedbackOverlay(theme, medalFill, dotCenterX, dotCenterY,
                            medallionRadius, cardRect);
    }

    // R6 Phase 3 (audit item 4, plan §3.1 A3): device-lost recovery. A driver
    // reset fails EndDraw with D2DERR_RECREATE_TARGET; without recreation the
    // badge stays a permanently blank pill.
    // 260922_0001 A4 (fix plan §4.1-A): the previous pass committed the blank
    // DIB via UpdateAlpha immediately after recreation, so the badge showed an
    // empty pill until the next unrelated state change. Now a successful
    // recovery re-renders once (reentry_allowed=false caps the recursion at
    // depth 2) and returns through that pass's own UpdateAlpha commit; a
    // failed recovery (or the already-recovering pass) SKIPS the commit so no
    // stale/blank bitmap ever reaches the layered window.
    // 261227 2A: drop the entrance/exit transform before ending the pass (the
    // DC target keeps its transform across frames).
    if (frame_xform) {
        dc_render_target_->SetTransform(D2D1::Matrix3x2F::Identity());
    }
    const HRESULT hr = dc_render_target_->EndDraw();
    if (IsRecoverableDeviceLost(hr)) {
        if (reentry_allowed && RecreateAfterDeviceLost()) {
            Render(false);
            return;
        }
        return; // commit skipped: nothing valid to blit this pass
    }

    // Commit pixels to layered window
    UpdateAlpha(current_alpha_);
}

// R6 Phase 3 (audit item 4): recreate the single-threaded DC render target
// after a device-lost. ReallocateBuffer re-binds SetDpi + BindDC on the fresh
// target; the logo bitmap was created on the lost device and must be rebuilt.
// 260922_0001 A4: returns true only when the target exists again (create
// succeeded); false on the factory-null / CreateTarget failure paths so the
// caller skips the pixel commit and retries recovery on the next Render.
bool FloatingBadge::RecreateAfterDeviceLost() {
    DIAG_F("BADGE/DeviceLost/001: D2DERR_RECREATE_TARGET; recreating render target\n");
    renderer_.ReleaseTarget(&dc_render_target_);
    // 261227 2A: the brush cache held resources created from the lost target.
    brushes_.ReleaseAll(); // rebuilt lazily by Attach() on the next Render()
    if (!d2d_factory_) {
        return false; // Create() never finished; all render paths null-guard already
    }
    if (!renderer_.CreateTarget(d2d_factory_, &dc_render_target_)) {
        DIAG_F("BADGE/DeviceLost/002: render-target recreation failed; badge stays stale until next Create()\n");
        return false;
    }
    ReallocateBuffer(PhysW(), PhysH());
    LoadLogoBitmap();
    return true;
}

// ---------------------------------------------------------------------------
// 261227 2A wave-2 overlay choreography (design-animation audit §3.3-A).
// GUI-thread-only: every entry point runs on the WndProc/timer thread; the
// cross-thread triggers marshal through WM_BADGE_FEEDBACK (the SetLanguages
// discipline). The ONE AnimationScheduler callback registers on demand and
// unregisters when every channel settles, so the badge owns 0 timers (and 0%
// CPU) outside an active beat; under reduced motion nothing registers at all
// and every Begin* path snaps synchronously instead.
// ---------------------------------------------------------------------------

bool FloatingBadge::OnGuiThread() const {
    if (!hwnd_) return true;
    const DWORD window_thread = ::GetWindowThreadProcessId(hwnd_, nullptr);
    return ::GetCurrentThreadId() == window_thread;
}

void FloatingBadge::EnsureAnimRunning() {
    if (!hwnd_ || anim_cb_id_ != 0) return;
    if (ui::motion::ReducedMotionEnabled()) return; // 0 timers in reduced motion
    anim_cb_id_ = anim_scheduler_.Register([this](float dt) { OnAnimTick(dt); });
}

void FloatingBadge::OnStatusChangedGui() {
    // 261227 2A: cancel a running feedback beat on a NEW BeginTranslating or
    // a pause (audit §3.3-A row 5), and restart the orbital clock on the
    // Translating edge. data_mutex_ is released BEFORE CancelFeedback because
    // CancelFeedback may Render(), which re-enters the same mutex.
    bool cancel = false;
    bool translating_now = false;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        translating_now = (status_ == BadgeStatus::Translating);
        if (translating_now != busy_armed_) {
            if (translating_now) {
                busy_arc_t_ = 0.0f;
                busy_halo_t_ = 0.0f;
                busy_shimmer_t_ = 0.0f;
                cancel = true; // edge into Translating = a new scope began
            }
            busy_armed_ = translating_now;
        }
        if (!effective_active_) cancel = true; // pause
    }
    if (cancel) CancelFeedback();
    // 261228 (FINAL-P1-03): a settled badge on a short pair (pill width
    // pinned at the 180 DIP floor, no width morph) armed NOTHING on the
    // Translating edge, so OnAnimTick never ran and the halo/arc/shimmer
    // rendered frozen at t=0 for the whole scope. Arm the scheduler whenever
    // a visible badge is translating - EnsureAnimRunning is a no-op when
    // already registered and skips reduced motion; the auto-kill keeps the
    // callback alive while want_busy holds.
    if (translating_now && visible_.load(std::memory_order_relaxed)) {
        EnsureAnimRunning();
    }
}

void FloatingBadge::OnAnimTick(float dt) {
    if (!hwnd_) {
        if (anim_cb_id_ != 0) {
            anim_scheduler_.Unregister(anim_cb_id_);
            anim_cb_id_ = 0;
        }
        return;
    }
    const bool reduced = ui::motion::ReducedMotionEnabled();
    const float step = reduced ? ui::AnimationScheduler::kReducedMotionFinalDtSeconds
                               : ((dt > 0.0f) ? dt : 0.0f);
    bool need_render = false;
    bool alpha_only = false;
    bool exit_finished = false;

    // --- entrance / exit (full D2D redraw: the scale lives in the halo) ----
    if (entrance_running_) {
        enter_alpha_.Update(step);
        enter_y_.Update(step);
        enter_scale_.Update(step);
        frame_scale_ = enter_scale_.Value();
        frame_y_dip_ = enter_y_.Value();
        current_alpha_ = static_cast<BYTE>(
            ui::motion::Clamp(enter_alpha_.Value(), 0.0f, 255.0f) + 0.5f);
        need_render = true;
        if (enter_alpha_.Settled() && enter_y_.Settled() && enter_scale_.Settled()) {
            entrance_running_ = false;
            frame_scale_ = 1.0f;
            frame_y_dip_ = 0.0f;
            current_alpha_ = kFullAlpha;
        }
    }
    if (exit_running_) {
        enter_alpha_.Update(step);
        enter_scale_.Update(step);
        frame_scale_ = enter_scale_.Value();
        current_alpha_ = static_cast<BYTE>(
            ui::motion::Clamp(enter_alpha_.Value(), 0.0f, 255.0f) + 0.5f);
        need_render = true;
        if (enter_alpha_.Settled() && enter_scale_.Settled()) {
            exit_running_ = false;
            frame_scale_ = 1.0f;
            frame_y_dip_ = 0.0f;
            exit_finished = true; // SW_HIDE lands AFTER the final frame commits
        }
    }

    // --- idle dim / wake: compositor-only (UpdateAlpha, zero D2D) ---------
    if (idle_running_) {
        current_alpha_ = static_cast<BYTE>(
            ui::motion::Clamp(idle_alpha_.Update(step), 0.0f, 255.0f) + 0.5f);
        alpha_only = true;
        if (idle_alpha_.Settled()) idle_running_ = false;
    }

    // --- zone hover wash (110 ms in / 150 ms out) -------------------------
    if (wash_running_) {
        wash_.Update(step);
        need_render = true;
        if (wash_.Settled()) {
            wash_running_ = false;
            // 261228 (P2 #4 amended): the retained zone is dropped only when
            // the OUT tween lands (value 0); a settled IN wash keeps it for
            // the steady hover rect.
            if (wash_.Value() <= 0.001f) g_active_wash_zone = BadgeZone::None;
        }
    }

    // --- pill width morph (Spring1D k=380, zeta=0.92) ---------------------
    if (width_morphing_) {
        if (reduced) width_spring_.SnapToTarget();
        else width_spring_.Update(step);
        need_render = true;
        if (width_spring_.Offset() <= kWidthSettleDip &&
            std::fabs(width_spring_.Velocity()) <= kWidthSettleVel) {
            width_morphing_ = false;
            width_spring_.SnapToTarget();
            if (width_shrink_pending_) FinishWidthShrink(); // the one shrink
        }
    }

    // --- Translating Active overlay (1100/1600/1800 ms loops) -------------
    bool translating = false;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        translating = (status_ == BadgeStatus::Translating);
    }
    const bool want_busy = translating &&
                           visible_.load(std::memory_order_relaxed) && !reduced;
    if (want_busy) {
        busy_arc_t_ += step;
        busy_halo_t_ += step;
        busy_shimmer_t_ += step;
        need_render = true;
    }

    // --- transient feedback -------------------------------------------------
    const bool feedback_anim = feedback_active_ && !reduced;
    bool error_shake_pending = false;
    float error_shake_t = 0.0f;
    if (reduced && feedback_active_) {
        // The OS flipped to reduced motion mid-beat: hand the static tint over
        // to the one-shot timer (the scheduler will not keep ticking).
        if (feedback_kind_ != BadgeFeedback::Bypass) {
            ::SetTimer(hwnd_, kTimerFeedbackStatic, kFeedbackStaticTintMs, nullptr);
        } else {
            feedback_active_ = false;
        }
        need_render = true;
    } else if (feedback_anim) {
        ::KillTimer(hwnd_, kTimerFeedbackStatic); // the anim beat owns it now
        feedback_t_ += step;
        const float duration = FeedbackDurationSeconds(feedback_kind_);
        const bool done = feedback_t_ >= duration;
        if (feedback_kind_ == BadgeFeedback::Error) {
            error_shake_pending = true;
            error_shake_t = done ? duration : feedback_t_;
            if (done) feedback_active_ = false;
        } else if (feedback_kind_ == BadgeFeedback::Bypass) {
            // 217 -> 150 -> 217 over 260 ms (compositor-only fast path).
            const float p = ui::motion::Clamp01(feedback_t_ / duration);
            const float dip = static_cast<float>(kFullAlpha) -
                (static_cast<float>(kFullAlpha) - 150.0f) * std::sin(kPi * p);
            current_alpha_ = static_cast<BYTE>(dip + 0.5f);
            alpha_only = true;
            if (done) {
                current_alpha_ = kFullAlpha;
                feedback_active_ = false;
            }
        } else {
            need_render = true; // Success ripple + checkmark crossfade
            if (done) feedback_active_ = false; // final frame paints clean
        }
    }

    // --- commit: ONE present per tick --------------------------------------
    if (need_render) {
        Render();
    } else if (alpha_only) {
        UpdateAlpha(current_alpha_);
    }
    // The Error shake must land AFTER the commit (a Render presents at
    // GetWindowRect and would otherwise erase this frame's origin offset).
    if (error_shake_pending) {
        if (feedback_active_) PresentErrorShake(error_shake_t);
        else PresentErrorRest();
    }
    if (exit_finished) FinishExit();

    // --- auto-kill: 0 timers / 0% CPU once every channel has settled -------
    const bool still_active =
        entrance_running_ || exit_running_ || idle_running_ ||
        wash_running_ || width_morphing_ || want_busy || feedback_anim;
    if (!still_active && anim_cb_id_ != 0) {
        anim_scheduler_.Unregister(anim_cb_id_);
        anim_cb_id_ = 0;
    }
}

void FloatingBadge::BeginEntrance() {
    if (!hwnd_) return;
    exit_running_ = false;
    wash_running_ = false;
    wash_.Start(0.0f, 0.0f, 0.0f); // a fresh pill starts with no wash
    if (ui::motion::ReducedMotionEnabled() || !OnGuiThread()) {
        // Instant show (audit §3.3-A row 1 reduced column): no timer, no fade.
        entrance_running_ = false;
        frame_scale_ = 1.0f;
        frame_y_dip_ = 0.0f;
        current_alpha_ = kFullAlpha;
        Render();
        return;
    }
    entrance_running_ = true;
    enter_alpha_.Start(0.0f, static_cast<float>(kFullAlpha), kEntranceSeconds,
                       ui::motion::Easing::kOutQuart);
    enter_y_.Start(6.0f, 0.0f, kEntranceSeconds, ui::motion::Easing::kOutQuart);
    enter_scale_.Start(0.94f, 1.0f, kEntranceSeconds, ui::motion::Easing::kOutQuart);
    current_alpha_ = 0; // SetVisible presented the layer at 0 before ShowWindow
    EnsureAnimRunning();
}

void FloatingBadge::BeginExit() {
    if (!hwnd_) return;
    entrance_running_ = false;
    idle_running_ = false;
    wash_running_ = false;
    wash_.Start(0.0f, 0.0f, 0.0f);
    CancelFeedback();
    if (ui::motion::ReducedMotionEnabled() || !OnGuiThread()) {
        // Instant hide (audit §3.3-A row 1 reduced column).
        exit_running_ = false;
        frame_scale_ = 1.0f;
        frame_y_dip_ = 0.0f;
        current_alpha_ = kFullAlpha;
        ::ShowWindow(hwnd_, SW_HIDE);
        return;
    }
    exit_running_ = true;
    enter_alpha_.Start(static_cast<float>(current_alpha_), 0.0f, kExitSeconds,
                       ui::motion::Easing::kInCubic);
    enter_scale_.Start(1.0f, 0.96f, kExitSeconds, ui::motion::Easing::kInCubic);
    enter_y_.Start(0.0f, 0.0f, kExitSeconds, ui::motion::Easing::kInCubic);
    EnsureAnimRunning();
}

void FloatingBadge::FinishExit() {
    // Called by OnAnimTick AFTER the final (alpha 0) frame committed.
    current_alpha_ = kFullAlpha; // rest level for the next entrance
    if (hwnd_) ::ShowWindow(hwnd_, SW_HIDE);
}

void FloatingBadge::BeginIdleDim() {
    if (!hwnd_ || entrance_running_ || exit_running_) return;
    if (ui::motion::ReducedMotionEnabled()) {
        UpdateAlpha(kIdleAlpha); // instant snap; no timer
        idle_running_ = false;
        return;
    }
    // 420 ms EaseInOutCubic 217 -> 115, presented through UpdateAlpha only
    // (zero D2D redraws - the audit's compositor-only fast path).
    idle_alpha_.Start(static_cast<float>(current_alpha_),
                      static_cast<float>(kIdleAlpha), kIdleDimSeconds,
                      ui::motion::Easing::kInOutCubic);
    idle_running_ = !idle_alpha_.Settled();
    if (idle_running_) EnsureAnimRunning();
}

void FloatingBadge::BeginWake() {
    if (!hwnd_) return;
    if (ui::motion::ReducedMotionEnabled() ||
        (current_alpha_ >= kFullAlpha && idle_alpha_.Settled())) {
        current_alpha_ = kFullAlpha;
        idle_running_ = false;
        return;
    }
    // 140 ms EaseOutCubic cur -> 217, compositor-only like the dim.
    idle_alpha_.Start(static_cast<float>(current_alpha_),
                      static_cast<float>(kFullAlpha), kWakeSeconds,
                      ui::motion::Easing::kOutCubic);
    idle_running_ = !idle_alpha_.Settled();
    if (idle_running_) EnsureAnimRunning();
}

void FloatingBadge::BeginWashForHoveredZone() {
    if (!hwnd_) return;
    const bool entering =
        hovered_zone_ == BadgeZone::Source || hovered_zone_ == BadgeZone::Swap ||
        hovered_zone_ == BadgeZone::Target || hovered_zone_ == BadgeZone::Tag;
    // 261228 (P2 #4 amended): remember WHICH zone is washing, so the 150 ms
    // out-tween still has a rect after hovered_zone_ is cleared (leave) or
    // replaced (zone -> non-wash-zone move).
    if (entering) g_active_wash_zone = hovered_zone_;
    const float from = wash_.Value();
    if (ui::motion::ReducedMotionEnabled()) {
        wash_.Start(from, entering ? 1.0f : 0.0f, 0.0f); // instant wash
        wash_running_ = false;
        return;
    }
    if (entering) {
        if (from >= 0.999f && wash_.Settled()) return; // already full
        wash_.Start(from, 1.0f, kWashInSeconds, ui::motion::Easing::kOutCubic);
    } else {
        if (from <= 0.001f && wash_.Settled()) return;
        wash_.Start(from, 0.0f, kWashOutSeconds, ui::motion::Easing::kOutCubic);
    }
    wash_running_ = !wash_.Settled();
    if (wash_running_) EnsureAnimRunning();
}

void FloatingBadge::ShowFeedbackThreadSafe(BadgeFeedback feedback) {
    if (!hwnd_) return;
    const DWORD winThreadId = ::GetWindowThreadProcessId(hwnd_, nullptr);
    if (::GetCurrentThreadId() == winThreadId) {
        StartFeedback(feedback);
    } else {
        ::PostMessageW(hwnd_, WM_BADGE_FEEDBACK, static_cast<WPARAM>(feedback), 0);
    }
}

void FloatingBadge::StartFeedback(BadgeFeedback feedback) {
    if (!hwnd_) return;
    CancelFeedback(); // a new beat replaces the old one cleanly
    feedback_kind_ = feedback;
    feedback_t_ = 0.0f;
    feedback_active_ = true;
    feedback_origin_valid_ = false;
    if (ui::motion::ReducedMotionEnabled()) {
        // Audit §3.3-A row 5 reduced column: static 300 ms border tint for
        // Success/Error, no-op for Bypass; the animation scheduler stays at
        // 0 timers, so the tint runs on its own one-shot WM_TIMER.
        if (feedback == BadgeFeedback::Bypass) {
            feedback_active_ = false;
            return;
        }
        ::SetTimer(hwnd_, kTimerFeedbackStatic, kFeedbackStaticTintMs, nullptr);
        Render();
        return;
    }
    if (feedback == BadgeFeedback::Error) {
        RECT rc = {};
        if (::GetWindowRect(hwnd_, &rc)) {
            feedback_origin_ = POINT{rc.left, rc.top};
            feedback_origin_valid_ = true;
        }
    }
    EnsureAnimRunning();
}

void FloatingBadge::CancelFeedback() {
    if (!feedback_active_) return;
    // A painted beat (Success ripple, or the reduced-motion tint) needs one
    // redraw to disappear; the compositor-only beats need only their restore.
    const bool needs_repaint =
        feedback_kind_ == BadgeFeedback::Success ||
        ui::motion::ReducedMotionEnabled();
    const bool was_error =
        (feedback_kind_ == BadgeFeedback::Error) && feedback_origin_valid_;
    feedback_active_ = false;
    feedback_t_ = 0.0f;
    if (hwnd_) {
        ::KillTimer(hwnd_, kTimerFeedbackStatic);
        // 261227 FR-W2-A (RW2-1-03): restore BEFORE the origin flag drops -
        // PresentErrorRest is gated on it, so clearing it first left every
        // cancelled shake parked on its last frame's displacement.
        if (was_error) PresentErrorRest();
        feedback_origin_valid_ = false;
        if (needs_repaint) Render();
    } else {
        feedback_origin_valid_ = false;
    }
}

void FloatingBadge::FinishWidthShrink() {
    // The ONE deferred resize: called when the width spring settles (or
    // immediately from the width block when there is nothing to spring).
    width_shrink_pending_ = false;
    if (!hwnd_ || !renderer_.has_bitmap()) return;
    const int target_px = PhysW();
    if (target_px <= 0 || target_px >= buffer_px_w_) return; // nothing to shrink
    const int old_w_px = buffer_px_w_;
    // Same order and same P0-09 right-edge anchor + ClampWindowOrigin policy
    // as the immediate (expand) path, so the settle resize is identical.
    ReallocateBuffer(PhysW(), PhysH());
    RECT rc = {};
    if (::GetWindowRect(hwnd_, &rc)) {
        const int new_w = PhysW();
        const int new_h = PhysH();
        int nx = rc.left;
        const POINT center = {rc.left + old_w_px / 2, (rc.top + rc.bottom) / 2};
        HMONITOR hMon = ::MonitorFromPoint(center, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = {};
        mi.cbSize = sizeof(MONITORINFO);
        if (::GetMonitorInfoW(hMon, &mi)) {
            const int work_mid_x =
                mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left) / 2;
            if (rc.right > work_mid_x) {
                nx = rc.right - new_w; // right-edge anchor (P0-09)
            }
            const POINT clamped = emebalachat::ui::ClampWindowOrigin(
                nx, rc.top, new_w, new_h, 0, mi.rcWork);
            ::SetWindowPos(hwnd_, nullptr, clamped.x, clamped.y, new_w, new_h,
                           SWP_NOZORDER | SWP_NOACTIVATE);
        } else {
            ::SetWindowPos(hwnd_, nullptr, nx, rc.top, new_w, new_h,
                           SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
}

float FloatingBadge::DrawWidthDip() const {
    float width = width_spring_.Position();
    if (!(width > 0.0f)) width = static_cast<float>(current_width_);
    const int buffer_px = (buffer_px_w_ > 0) ? buffer_px_w_ : PhysW();
    const float upper =
        static_cast<float>(emebalachat::ui::ScalePixelsToDips(buffer_px, dpi_));
    const float hi = (upper > 64.0f) ? upper : 64.0f;
    return ui::motion::Clamp(width, 64.0f, hi);
}

bool FloatingBadge::ShouldRightAnchor() const {
    if (!hwnd_) return false;
    RECT rc = {};
    if (!::GetWindowRect(hwnd_, &rc)) return false;
    const POINT center = {rc.left + (rc.right - rc.left) / 2,
                          (rc.top + rc.bottom) / 2};
    HMONITOR hMon = ::MonitorFromPoint(center, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(MONITORINFO);
    if (!::GetMonitorInfoW(hMon, &mi)) return false;
    const int work_mid_x =
        mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left) / 2;
    return rc.right > work_mid_x;
}

void FloatingBadge::SyncFormatLocale() {
    if (!dwrite_factory_) return;
    const UiLocale locale = I18n::GetCurrentLocale();
    const wchar_t* tag = nullptr;
    for (const LocaleMapping& mapping : GetLocaleMappings()) {
        if (mapping.locale == locale && mapping.bcp47_full &&
            mapping.bcp47_full[0]) {
            tag = mapping.bcp47_full;
            break;
        }
    }
    if (tag == nullptr) tag = L"en-US";
    if (format_locale_tag_ == tag) return; // unchanged: never churn the COM object
    bool primary_ok = true;
    if (text_format_) {
        IDWriteTextFormat* swapped = ui::CloneFormatWithLocale(text_format_, tag);
        if (!swapped) {
            swapped = ::emebalachat::CloneFormatWithLocale(
                dwrite_factory_, text_format_, tag);
        }
        if (swapped) {
            text_format_->Release();
            text_format_ = swapped;
        } else {
            primary_ok = false;
        }
    }
    if (code_format_) {
        IDWriteTextFormat* swapped = ui::CloneFormatWithLocale(code_format_, tag);
        if (!swapped) {
            swapped = ::emebalachat::CloneFormatWithLocale(
                dwrite_factory_, code_format_, tag);
        }
        if (swapped) {
            code_format_->Release();
            code_format_ = swapped;
        }
    }
    if (primary_ok) {
        format_locale_tag_ = tag;
        ui::a11y::NotifyTextChanged(hwnd_);
    }
}

void FloatingBadge::EnsureOverlayGeometries() {
    if (!d2d_factory_) return;
    if (!busy_arc_geo_) {
        // 240 deg orbital sweep at r = medallionRadius(9) + 2.2, centred on
        // the origin; the tick only rotates it (zero per-frame allocation).
        const float radius = 9.0f + 2.2f;
        const float to_rad = kPi / 180.0f;
        const D2D1_POINT_2F start = D2D1::Point2F(
            radius * std::cos(-120.0f * to_rad),
            radius * std::sin(-120.0f * to_rad));
        const D2D1_POINT_2F end = D2D1::Point2F(
            radius * std::cos(120.0f * to_rad),
            radius * std::sin(120.0f * to_rad));
        ID2D1PathGeometry* geometry = nullptr;
        if (SUCCEEDED(d2d_factory_->CreatePathGeometry(&geometry)) && geometry) {
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(geometry->Open(&sink)) && sink) {
                sink->BeginFigure(start, D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddArc(D2D1::ArcSegment(
                    end, D2D1::SizeF(radius, radius), 0.0f,
                    D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                const HRESULT hr_close = sink->Close();
                sink->Release();
                if (SUCCEEDED(hr_close)) {
                    busy_arc_geo_ = geometry;
                    geometry = nullptr;
                }
            } else {
                if (sink) sink->Release();
            }
            if (geometry) geometry->Release();
        }
    }
    if (!swap_icon_geo_) {
        ui::icons::BakeIcon(d2d_factory_, ui::icons::IconKind::Swap, &swap_icon_geo_);
    }
    if (!check_icon_geo_) {
        ui::icons::BakeIcon(d2d_factory_, ui::icons::IconKind::Check, &check_icon_geo_);
    }
}

void FloatingBadge::DrawBusyOverlay(const ui::ThemeTokens& theme,
                                    float center_x, float center_y,
                                    float medal_radius,
                                    const D2D1_RECT_F& card) {
    if (!dc_render_target_) return;
    const bool reduced = ui::motion::ReducedMotionEnabled();
    const D2D1_COLOR_F busy_color = ui::ColorFromHex(theme.state_busy);

    // 1) breathing halo: 1600 ms loop, alpha 0.18..0.40 (static 0.29 reduced).
    const float halo_phase = reduced ? 0.0f
        : (busy_halo_t_ / kBusyHaloSeconds) * 2.0f * kPi;
    const float halo_alpha =
        reduced ? 0.29f : (0.29f + 0.11f * std::sin(halo_phase));
    if (ID2D1SolidColorBrush* halo = brushes_.SolidBrush(
            D2D1::ColorF(busy_color.r, busy_color.g, busy_color.b, halo_alpha))) {
        const float halo_r = medal_radius + 4.2f;
        dc_render_target_->DrawEllipse(
            D2D1::Ellipse(D2D1::Point2F(center_x, center_y), halo_r, halo_r),
            halo, 2.0f);
    }

    // 2) orbital arc: 1100 ms loop over the baked 240 deg sweep
    //    (r = medallionRadius + 2.2; pre-baked, zero per-frame allocation).
    if (busy_arc_geo_) {
        const float arc_angle = reduced ? 0.0f
            : 360.0f * (std::fmod(busy_arc_t_, kBusyArcSeconds) / kBusyArcSeconds);
        if (ID2D1SolidColorBrush* arc_brush = brushes_.SolidBrush(busy_color)) {
            D2D1_MATRIX_3X2_F previous = D2D1::Matrix3x2F::Identity();
            dc_render_target_->GetTransform(&previous);
            // 261228 (FINAL-P1-01): row-vector order (A * B applies A first):
            // rotate the origin-centered baked arc, THEN translate it onto the
            // medallion center. Rotation(angle, center) * Translation(c) sent
            // the arc center to (3cx, 3cy) at 180 degrees.
            dc_render_target_->SetTransform(
                D2D1::Matrix3x2F::Rotation(arc_angle) *
                D2D1::Matrix3x2F::Translation(center_x, center_y) * previous);
            dc_render_target_->DrawGeometry(
                busy_arc_geo_, arc_brush, 1.6f,
                ui::icons::RoundStrokeStyle(d2d_factory_));
            dc_render_target_->SetTransform(previous);
        }
    }

    // 3) diagonal clipped shimmer: 1800 ms loop at alpha 0.07 (static busy
    //    ring only under reduced motion, so the shimmer is skipped there).
    if (reduced) return;
    if (ID2D1SolidColorBrush* shimmer = brushes_.SolidBrush(
            D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.07f))) {
        const float progress =
            std::fmod(busy_shimmer_t_, kBusyShimmerSeconds) / kBusyShimmerSeconds;
        const float band_x =
            card.left - 70.0f + (card.right - card.left + 140.0f) * progress;
        const float mid_y = (card.top + card.bottom) * 0.5f;
        dc_render_target_->PushAxisAlignedClip(
            card, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        D2D1_MATRIX_3X2_F previous = D2D1::Matrix3x2F::Identity();
        dc_render_target_->GetTransform(&previous);
        dc_render_target_->SetTransform(
            D2D1::Matrix3x2F::Rotation(-35.0f,
                                        D2D1::Point2F(band_x, mid_y)) * previous);
        dc_render_target_->FillRectangle(
            D2D1::RectF(band_x - 16.0f, card.top - 60.0f,
                        band_x + 16.0f, card.bottom + 60.0f),
            shimmer);
        dc_render_target_->SetTransform(previous);
        dc_render_target_->PopAxisAlignedClip();
    }
}

void FloatingBadge::DrawFeedbackOverlay(const ui::ThemeTokens& theme,
                                        const D2D1_COLOR_F& medal_fill,
                                        float center_x, float center_y,
                                        float medal_radius,
                                        const D2D1_RECT_F& card) {
    if (!dc_render_target_ || !feedback_active_) return;

    if (ui::motion::ReducedMotionEnabled()) {
        // Reduced motion: static 300 ms border tint (Success emerald /
        // Error danger); no ripple, no shake (audit row 5 reduced column).
        const UINT32 tint = (feedback_kind_ == BadgeFeedback::Success)
            ? theme.state_ready : theme.state_danger;
        if (ID2D1SolidColorBrush* tint_brush =
                brushes_.SolidBrush(ui::ColorFromHex(tint, 0.90f))) {
            const D2D1_ROUNDED_RECT rr =
                D2D1::RoundedRect(card, theme.badge_radius, theme.badge_radius);
            dc_render_target_->DrawRoundedRectangle(rr, tint_brush, 1.5f);
        }
        return;
    }
    // Error (shake) and Bypass (alpha dip) are compositor-only beats.
    if (feedback_kind_ != BadgeFeedback::Success) return;

    const float duration = FeedbackDurationSeconds(BadgeFeedback::Success);
    const float progress = ui::motion::Clamp01(feedback_t_ / duration);

    // Emerald ripple: r 9 -> 14.5 DIP, alpha 0.75 -> 0 over 380 ms.
    const float ripple_r = 9.0f + 5.5f * progress;
    const float ripple_alpha = 0.75f * (1.0f - progress);
    if (ripple_alpha > 0.004f) {
        if (ID2D1SolidColorBrush* ripple = brushes_.SolidBrush(
                ui::ColorFromHex(theme.state_ready, ripple_alpha))) {
            dc_render_target_->DrawEllipse(
                D2D1::Ellipse(D2D1::Point2F(center_x, center_y), ripple_r,
                              ripple_r),
                ripple, 1.6f);
        }
    }

    // Checkmark crossfade over 180 ms: veil the medallion content out, then
    // draw the baked icons::Check glyph in (zero per-frame allocation).
    const float cross = ui::motion::Clamp01(feedback_t_ / 0.180f);
    if (cross > 0.0f && check_icon_geo_) {
        if (ID2D1SolidColorBrush* veil = brushes_.SolidBrush(
                D2D1::ColorF(medal_fill.r, medal_fill.g, medal_fill.b, cross))) {
            dc_render_target_->FillEllipse(
                D2D1::Ellipse(D2D1::Point2F(center_x, center_y), medal_radius,
                              medal_radius),
                veil);
        }
        if (ID2D1SolidColorBrush* check = brushes_.SolidBrush(
                D2D1::ColorF(1.0f, 1.0f, 1.0f, cross))) {
            const D2D1_RECT_F box = D2D1::RectF(
                center_x - 6.5f, center_y - 6.5f, center_x + 6.5f,
                center_y + 6.5f);
            D2D1_MATRIX_3X2_F previous = D2D1::Matrix3x2F::Identity();
            dc_render_target_->GetTransform(&previous);
            dc_render_target_->SetTransform(
                ui::icons::GridMatrix(box) * previous);
            dc_render_target_->DrawGeometry(
                check_icon_geo_, check, ui::icons::kStrokeDip,
                ui::icons::RoundStrokeStyle(d2d_factory_));
            dc_render_target_->SetTransform(previous);
        }
    }
}

// 261227 FR-W2-A (RW2-1-03): re-anchor the beat's rest origin on the LIVE
// window rect. The shake is the last mover between frames, so a live rect that
// is not (origin + the offset this beat last applied) means another path
// relocated the window mid-beat - a right-anchored width morph, a drag, a
// WM_DPICHANGED or the monitor re-clamp. Adopt that position as the new base
// instead of letting the final present snap the window back to beat start.
void FloatingBadge::RebaseFeedbackOrigin() {
    if (!hwnd_ || !feedback_origin_valid_) return;
    RECT rc = {};
    if (!::GetWindowRect(hwnd_, &rc)) return;
    const POINT live = { rc.left, rc.top };
    if (live.x != feedback_origin_.x + feedback_dx_px_ ||
        live.y != feedback_origin_.y) {
        feedback_origin_ = live; // external move: this is the real rest origin
        feedback_dx_px_ = 0;
    }
}

void FloatingBadge::PresentErrorShake(float t_seconds) {
    if (!hwnd_ || !feedback_origin_valid_ || buffer_px_w_ <= 0) return;
    RebaseFeedbackOrigin();
    const float t = ui::motion::Clamp(t_seconds, 0.0f, 0.320f);
    // dx = 4.5 * exp(-6t) * sin(2*pi*3.5*t) DIP (audit §3.3-A row 5).
    const float dx_dip =
        4.5f * std::exp(-6.0f * t) * std::sin(2.0f * kPi * 3.5f * t);
    const int dx_px = static_cast<int>(std::lround(
        static_cast<double>(dx_dip) * static_cast<double>(dpi_) / 96.0));
    POINT pt = feedback_origin_;
    pt.x += dx_px;
    // Compositor-only: the WINDOW ORIGIN moves through PresentAt, so the
    // whole shadow halo travels intact (zero clip, zero D2D redraw).
    if (renderer_.PresentAt(hwnd_, pt, static_cast<UINT>(buffer_px_w_),
                            static_cast<UINT>(PhysH()), current_alpha_)) {
        feedback_dx_px_ = dx_px; // only a committed frame owns the offset
    }
}

void FloatingBadge::PresentErrorRest() {
    if (!hwnd_ || !feedback_origin_valid_) return;
    // 261227 FR-W2-A: commit the FINAL position once, at the current origin -
    // never the stale beat-start capture - so a width-morph anchor, drag or
    // DPI move made during the 320 ms survives the restore.
    RebaseFeedbackOrigin();
    renderer_.PresentAt(hwnd_, feedback_origin_,
                        static_cast<UINT>(buffer_px_w_),
                        static_cast<UINT>(PhysH()), current_alpha_);
    feedback_origin_valid_ = false;
    feedback_dx_px_ = 0;
}

LRESULT CALLBACK FloatingBadge::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    FloatingBadge* self = nullptr;

    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = reinterpret_cast<FloatingBadge*>(cs->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<FloatingBadge*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (!self) {
        if (msg == WM_NCDESTROY) ui::a11y::Remove(hwnd);
        return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    switch (msg) {
        case WM_GETOBJECT:
            return ui::a11y::OnGetObject(hwnd, wParam, lParam);

        case WM_LBUTTONDOWN: {
            self->is_mouse_down_ = true;
            self->is_dragging_ = false;
            // V10F P3-C2: latch the zone under the press so the click-in-place
            // dispatch on WM_LBUTTONUP uses press-zone semantics (a drag
            // anywhere still cancels the click exactly as before).
            self->press_zone_ =
                self->HitTestZone(static_cast<int>(static_cast<short>(LOWORD(lParam))));
            ::GetCursorPos(&self->drag_start_cursor_);
            RECT rc = {};
            ::GetWindowRect(hwnd, &rc);
            self->drag_start_window_ = { rc.left, rc.top };
            ::SetCapture(hwnd);

            self->UpdateAlpha(kFullAlpha);
            self->ResetIdleTimer();
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (self->is_mouse_down_) {
                POINT ptNow = {};
                ::GetCursorPos(&ptNow);
                int dx = ptNow.x - self->drag_start_cursor_.x;
                int dy = ptNow.y - self->drag_start_cursor_.y;

                if (!self->is_dragging_) {
                    // REQ-052 P2: use the system drag threshold. A
                    // registry-set metric of 0 would make abs(d) >= 0 always
                    // true and turn mere click tremor into a drag, silently
                    // swallowing every click - so fall back to the historical
                    // 3px when the metric is unavailable.
                    int dragX = ::GetSystemMetrics(SM_CXDRAG);
                    int dragY = ::GetSystemMetrics(SM_CYDRAG);
                    if (dragX <= 0) dragX = 3;
                    if (dragY <= 0) dragY = 3;
                    if (abs(dx) >= dragX || abs(dy) >= dragY) {
                        self->is_dragging_ = true;
                        ::KillTimer(hwnd, kTimerSingleClick);
                    }
                }

                if (self->is_dragging_) {
                    int newX = self->drag_start_window_.x + dx;
                    int newY = self->drag_start_window_.y + dy;

                    // Multi-monitor aware bounds clamping: find nearest monitor to badge center.
                    // REQ-R15: cursor deltas and monitor rects are PHYSICAL px; the badge
                    // extents must be converted from DIP before they mix. Re-check the
                    // monitor DPI each move so a drag onto a differently-scaled monitor
                    // keeps the pill visually the same physical footprint once it lands.
                    POINT ptCenter = { newX + self->PhysW() / 2, newY + self->PhysH() / 2 };
                    const UINT targetDpi = emebalachat::ui::MonitorDpiAtPoint(ptCenter);
                    bool dpiChanged = false;
                    if (targetDpi != self->dpi_) {
                        self->dpi_ = targetDpi;
                        // REQ-052 P1: ReallocateBuffer destroys the DIB, so the
                        // contents must be re-rendered below; ReallocateBuffer
                        // alone left the badge transparent until the next state
                        // change.
                        self->ReallocateBuffer(self->PhysW(), self->PhysH());
                        dpiChanged = true;
                    }
                    HMONITOR hMon = ::MonitorFromPoint(ptCenter, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi = {};
                    mi.cbSize = sizeof(MONITORINFO);
                    if (::GetMonitorInfoW(hMon, &mi)) {
                        const POINT clamped = emebalachat::ui::ClampWindowOrigin(
                            newX, newY, self->PhysW(), self->PhysH(), 0, mi.rcWork);
                        newX = clamped.x;
                        newY = clamped.y;
                    }

                    // REQ-052 P1: when the DPI change above reallocated the DIB
                    // at a new physical size, the size must actually be applied -
                    // SWP_NOSIZE would leave the window at the old scale and the
                    // blit would be rescaled (ghost pill).
                    ::SetWindowPos(hwnd, HWND_TOPMOST, newX, newY,
                                   self->PhysW(), self->PhysH(),
                                   SWP_NOACTIVATE | (dpiChanged ? 0 : SWP_NOSIZE));
                    if (dpiChanged) {
                        // Full render path restores the destroyed DIB contents;
                        // Render() terminates in UpdateAlpha(current_alpha_), so
                        // the re-blit happens in the same call. Mirrors the
                        // WM_DPICHANGED house pattern in tooltip.cpp /
                        // about_window.cpp (resize -> reallocate -> re-render).
                        self->Render();
                    }
                }
            } else {
                // V10F P3-C2: track which zone the cursor is over, so the hover
                // wash and the WM_SETCURSOR hand cursor follow the real hit boxes.
                // One render per zone change; is_hovered_ stays the whole-pill
                // hover flag it always was.
                const BadgeZone hover_zone =
                    self->HitTestZone(static_cast<int>(static_cast<short>(LOWORD(lParam))));
                const bool zone_changed = (hover_zone != self->hovered_zone_);
                if (zone_changed) {
                    self->hovered_zone_ = hover_zone;
                }
                if (!self->is_hovered_) {
                    self->is_hovered_ = true;
                    // 261227 2A: 140 ms wake (cur -> 217, compositor-only)
                    // plus the 110 ms wash-in when the first hover lands on a
                    // wash zone; the hover border still needs the Render below.
                    self->BeginWake();
                    self->BeginWashForHoveredZone();
                    self->Render(); // Re-render hover border & restore full opacity on hover
                    // 261227 P1-09: the pointer owns the pill while hovered -
                    // kill the idle fade timer ONCE here instead of re-arming it
                    // on every mouse pixel (WM_MOUSELEAVE re-arms the countdown
                    // through ResetIdleTimer() below).
                    ::KillTimer(hwnd, kTimerIdle);

                    TRACKMOUSEEVENT tme = {};
                    tme.cbSize = sizeof(TRACKMOUSEEVENT);
                    tme.dwFlags = TME_LEAVE;
                    tme.hwndTrack = hwnd;
                    ::TrackMouseEvent(&tme);
                } else if (zone_changed) {
                    // 261227 2A: (re)target the wash tween for the new zone
                    // (110 ms in on a wash zone, 150 ms out otherwise).
                    self->BeginWashForHoveredZone();
                    self->Render(); // V10F P3-C2: redraw the zone hover wash
                }
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            if (::GetCapture() == hwnd) {
                ::ReleaseCapture();
            }

            if (self->is_dragging_) {
                self->is_dragging_ = false;
                self->is_mouse_down_ = false;
                if (self->position_callback_) {
                    RECT rcWnd = {};
                    ::GetWindowRect(hwnd, &rcWnd);
                    self->position_callback_(rcWnd.left, rcWnd.top);
                }
            } else if (self->is_mouse_down_) {
                self->is_mouse_down_ = false;
                // Click in place: start single-click timer (sized to the OS
                // double-click window captured at Create) to allow double-click
                // detection.
                // V10F BUG-01 (261104_0001 UI-BUG-3 regression): the callback
                // used to fire here immediately, so a badge double-click
                // (language swap) first toggled pause/cancel before
                // WM_LBUTTONDBLCLK could run, while main.cpp's click contract
                // documents the kTimerSingleClick deferral exactly so a
                // double-click is never swallowed by a cancel. Re-arm the
                // timer: WM_LBUTTONDBLCLK (and a drag start) KillTimer it,
                // WM_TIMER dispatches the callback once the double-click
                // window has passed without a second click.
                // V10F P3-C2 (UX-3 Option A): a click that lands on the
                // language slices or the engine chip is a ZONE action and runs
                // immediately on this message (no 500 ms wait). The double-click
                // cannot double-fire it: WM_LBUTTONDBLCLK skips the legacy swap
                // for exactly these zones. Only the medallion keeps the BUG-01
                // deferral - the same SetTimer call main.cpp's click contract
                // pins stays byte-identical.
                if (BadgeZoneIsImmediate(self->press_zone_)) {
                    self->DispatchZoneClick(self->press_zone_);
                } else if (self->click_callback_) {
                    ::SetTimer(hwnd, kTimerSingleClick, self->single_click_delay_ms_, nullptr);
                }
            }
            // 261227 P1-09: the press ended - restart the one-shot idle-fade
            // countdown from here (a press that outlived the timer killed it).
            self->ResetIdleTimer();
            return 0;
        }

        case WM_LBUTTONDBLCLK: {
            if (::GetCapture() == hwnd) {
                ::ReleaseCapture();
            }
            self->is_mouse_down_ = false;
            self->is_dragging_ = false;
            ::KillTimer(hwnd, kTimerSingleClick); // Cancel pending single-click toggle!

            // V10F P3-C2: a double-click that STARTED on an immediate zone
            // (SRC / arrow / TGT / engine chip) already ran that zone's action
            // on the first WM_LBUTTONUP, so the legacy language swap is skipped
            // there - otherwise the arrow would swap twice (net no-op). A
            // double-click that starts on the medallion or its gap is unchanged:
            // it still swaps languages.
            if (!BadgeZoneIsImmediate(self->press_zone_) && self->double_click_callback_) {
                self->double_click_callback_();
            }
            // 261227 P1-09: the interaction ended - restart the idle-fade countdown.
            self->ResetIdleTimer();
            return 0;
        }

        case WM_RBUTTONUP: {
            if (self->right_click_callback_) {
                self->right_click_callback_();
            }
            return 0;
        }

        case WM_BADGE_SET_STATUS: {
            {
                std::lock_guard<std::mutex> lock(self->data_mutex_);
                self->status_ = EffectiveBadgeStatus(self->effective_active_, self->translating_count_);
                self->current_alpha_ = kFullAlpha;
            }
            // 261227 2A: posted BeginTranslating/pause path - cancel feedback
            // on the Translating/pause edges and restart the orbital clock.
            self->OnStatusChangedGui();
            self->Render();
            ui::a11y::NotifyTextChanged(hwnd);
            self->ResetIdleTimer();
            return 0;
        }

        case WM_BADGE_SET_LANGS: {
            self->Render();
            ui::a11y::NotifyTextChanged(hwnd);
            return 0;
        }

        // V10F P3-C2 (UX-3 Option A): pure re-render notifications for the
        // right mini-tag. The setter already stored the value under
        // data_mutex_ before posting (the SetLanguages discipline), so no
        // wParam payload is read here and a reordered message cannot roll the
        // chip back.
        case WM_BADGE_SET_TAG:
        case WM_BADGE_SET_AUTOSEND: {
            self->Render();
            return 0;
        }

        // 261227 2A (audit §3.3-A transient-feedback row): WM_USER + 207 -
        // one-shot Success/Error/Bypass beat. The payload is the BadgeFeedback
        // enum in wParam (validated fail-soft); status_ is never touched, and
        // a new BeginTranslating/pause cancels the beat through
        // OnStatusChangedGui / CancelFeedback.
        case WM_BADGE_FEEDBACK: {
            if (wParam <= static_cast<WPARAM>(BadgeFeedback::Bypass)) {
                self->StartFeedback(static_cast<BadgeFeedback>(wParam));
            }
            return 0;
        }

        // 261121_0002 (T4 badge progress): progress tick / cancel flag. Both
        // restore full opacity like WM_BADGE_SET_STATUS (a progress run must
        // never sit at the faded 20% alpha), then re-render and restart the
        // idle timer so the numbers never fade away mid-translation.
        case WM_BADGE_SET_PROGRESS: {
            {
                std::lock_guard<std::mutex> lock(self->data_mutex_);
                self->progress_index_ = static_cast<std::size_t>(LOWORD(wParam));
                self->progress_total_ = static_cast<std::size_t>(HIWORD(wParam));
                self->status_ = EffectiveBadgeStatus(self->effective_active_, self->translating_count_);
                self->current_alpha_ = kFullAlpha;
            }
            self->Render();
            ui::a11y::NotifyTextChanged(hwnd);
            self->ResetIdleTimer();
            return 0;
        }

        case WM_BADGE_SET_CANCELLING: {
            {
                std::lock_guard<std::mutex> lock(self->data_mutex_);
                // 261121_0002 (F5): cross-thread PostMessage order is not
                // FIFO, so a "set true" posted before the task-end "set false"
                // clear can arrive AFTER it and leak "Cancelling..." into the
                // next task's Translating arm. RequestCancelTranslation only
                // ever fires while a task is in flight (status_ IS
                // Translating at that moment), so a set-true that observes
                // any other status here is a stale straggler — drop it
                // entirely (no flag, no alpha bump). The set-false clear
                // always applies.
                self->status_ = EffectiveBadgeStatus(self->effective_active_, self->translating_count_);
                if (wParam == 0 || self->status_ == BadgeStatus::Translating) {
                    self->cancelling_ = (wParam != 0);
                    self->current_alpha_ = kFullAlpha;
                }
            }
            self->Render();
            ui::a11y::NotifyTextChanged(hwnd);
            self->ResetIdleTimer();
            return 0;
        }

        case WM_MOUSELEAVE: {
            self->is_hovered_ = false;
            self->hovered_zone_ = BadgeZone::None;
            self->BeginWashForHoveredZone(); // 261227 2A: 150 ms wash-out
            self->Render();
            self->ResetIdleTimer();
            return 0;
        }

        // V10F P3-C2 (UX-3 Option A): zone hover cursors. The medallion keeps
        // the arrow (status toggle / cancel); every clickable zone (the
        // language slices and the engine chip) shows the hand. The zone is
        // resolved from the live cursor rather than the last WM_MOUSEMOVE so
        // the cursor cannot lag a fast sweep across the pill.
        case WM_SETCURSOR: {
            if (LOWORD(lParam) == HTCLIENT) {
                POINT ptCursor = {};
                ::GetCursorPos(&ptCursor);
                ::ScreenToClient(hwnd, &ptCursor);
                if (BadgeZoneIsImmediate(self->HitTestZone(ptCursor.x))) {
                    ::SetCursor(::LoadCursorW(nullptr, MAKEINTRESOURCEW(32649))); // IDC_HAND
                } else {
                    ::SetCursor(::LoadCursorW(nullptr, MAKEINTRESOURCEW(32512))); // IDC_ARROW
                }
                return TRUE;
            }
            return ::DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        case WM_TIMER: {
            // 261227 2A: the coalesced 15 ms choreography tick (auto-kills
            // when every beat has settled). HandleMessage owns its own timer
            // id only, so every arm below is untouched.
            if (self->anim_scheduler_.HandleMessage(hwnd, msg, wParam, lParam)) {
                return 0;
            }
            if (wParam == kTimerSingleClick) {
                ::KillTimer(hwnd, kTimerSingleClick);
                if (self->click_callback_) {
                    self->click_callback_();
                }
            } else if (wParam == kTimerIdle) {
                // If idle for 5 seconds, not hovered, and not mouse-down, fade to
                // the 45% rest level (V10F P3-C2: 20% left the new zone
                // affordances illegible over a dark editor).
                // 261228 (NEW-1): never dim mid-translation. A scope longer
                // than kIdleTimeoutMs with no progress ticks used to fade the
                // busy badge to kIdleAlpha; skip the fade while Translating.
                // The one-shot KillTimer below still runs, and ResetIdleTimer
                // at the EndTranslating / progress edges re-arms the count.
                bool translating_now = false;
                {
                    std::lock_guard<std::mutex> lock(self->data_mutex_);
                    translating_now =
                        (self->status_ == BadgeStatus::Translating);
                }
                if (!translating_now && !self->is_hovered_ &&
                    !self->is_mouse_down_ &&
                    self->current_alpha_ > kIdleAlpha) {
                    // 261227 2A (audit §3.3-A idle row): the 420 ms dim runs
                    // through the compositor-only fast path (UpdateAlpha +
                    // ULW, zero D2D redraw). The pinned instant floor snap
                    // stays for reduced motion, which snaps instead of easing.
                    if (ui::motion::ReducedMotionEnabled()) {
                        self->UpdateAlpha(kIdleAlpha);
                    } else {
                        self->BeginIdleDim();
                    }
                }
                // 261227 P1-09: the idle fade is ONE-SHOT. Once it has fired
                // (alpha settled at kIdleAlpha, or hover/press owns the pill)
                // stop the timer instead of re-firing every kIdleTimeoutMs
                // forever - including while the badge is hidden.
                // ResetIdleTimer() re-arms it on the next interaction
                // (show / mouse leave / press / state change).
                ::KillTimer(hwnd, kTimerIdle);
            } else if (wParam == kTimerDisplayChange) {
                // 261029_0001 U-I (R1-21): the topology burst has settled -
                // re-clamp once, through the same routine Create/drag use.
                ::KillTimer(hwnd, kTimerDisplayChange);
                self->ReclampToVisibleMonitors();
            } else if (wParam == kTimerFeedbackStatic) {
                // 261227 2A: the reduced-motion static feedback tint expires
                // after 300 ms (the animation scheduler runs 0 timers here).
                ::KillTimer(hwnd, kTimerFeedbackStatic);
                self->feedback_active_ = false;
                self->Render();
            }
            return 0;
        }

        case WM_NCDESTROY: {
            ui::a11y::Remove(hwnd);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            return ::DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        // 261029_0001 U-I (R1-21, env research F4): monitor topology change
        // (undock / unplug / resolution change). Windows broadcasts
        // WM_DISPLAYCHANGE to every top-level window, and this badge is a
        // WS_POPUP top-level window, so it hears the event directly - no
        // main.cpp routing needed. A single topology change arrives as a burst
        // (mode set, then the arrangement/DPI settle), so the handler only
        // arms a short timer and each further message restarts it (SetTimer on
        // an existing id resets the countdown). WM_TIMER then re-clamps once.
        case WM_DISPLAYCHANGE: {
            ::SetTimer(hwnd, kTimerDisplayChange, kDisplayChangeDebounceMs, nullptr);
            return 0;
        }

        // 261227 2A: keep the reduced-motion cache in step with the OS
        // "show animations in Windows" toggle (motion.hpp contract), so the
        // choreography snaps or resumes without a restart.
        case WM_SETTINGCHANGE: {
            if (wParam == SPI_SETCLIENTAREAANIMATION) {
                emebalachat::ui::motion::InvalidateReducedMotionCache();
            }
            return ::DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        // 260922_0001 A3 (fix plan §5 A3): live per-monitor DPI change. The
        // badge used to re-scale only during cross-DPI drags (WM_MOUSEMOVE
        // path) or at the next state change, so a display-scaling change on a
        // stationary badge left the physical DIB stale and the DWM compositor
        // upscaled the UpdateLayeredWindow blit — blurry pill text. Ports the
        // 5-step house pattern from tooltip.cpp WM_DPICHANGED (and
        // about_window.cpp): suggested origin + dpi refresh + own-extent
        // resize + buffer reallocation + full re-render.
        case WM_DPICHANGED: {
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            self->dpi_ = emebalachat::ui::WindowDpi(hwnd);
            // Keep our own PhysW()/PhysH() extents (ScaleDipsToPixels
            // rounding) instead of the suggested size: DIB and window rect
            // must match exactly or the blit is rescaled — the very defect
            // being fixed (tooltip.cpp:2174-2176 contract).
            // 261227 P3-03: lParam is nullable on a synthetic / malformed
            // message - skip the suggested-origin move instead of dereferencing.
            if (suggested) {
                ::SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                               self->PhysW(), self->PhysH(),
                               SWP_NOZORDER | SWP_NOACTIVATE);
            }
            self->ReallocateBuffer(self->PhysW(), self->PhysH());
            // Render() terminates in UpdateAlpha(current_alpha_), so the
            // re-blit happens inside this call (no separate Present needed);
            // the A4 reentry_allowed guard applies through it too.
            self->Render();
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            ::BeginPaint(hwnd, &ps);
            ::EndPaint(hwnd, &ps);
            self->Render();
            return 0;
        }

        case WM_DESTROY: {
            return 0;
        }

        default:
            return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

} // namespace emebalachat
