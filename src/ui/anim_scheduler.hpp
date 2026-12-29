#pragma once

// 261227_0001 T2-1C (design animation audit 3.2): one demand-driven WM_TIMER.
// 261227 FR-W1-1: preserve registrations across Attach, snap reduced motion
// synchronously without SetTimer, and use a 15 ms interval for ~60 FPS.
//
// GUI-thread-only contract: every method and callback runs on the thread that
// owns the attached HWND. There are no internal locks. The owner WndProc must
// pump messages and forward WM_TIMER to HandleMessage(); this also keeps ticks
// flowing inside nested TrackPopupMenuEx/DialogBox modal loops.
//
// Reduced-motion callbacks run synchronously from Register()/Attach(). They must
// call Spring1D::SnapToTarget() (Tween::Update() already snaps) instead of
// integrating the finite terminal dt as an ordinary animation frame.

#include "motion.hpp"

#include <Windows.h>

#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <utility>

namespace emebalachat::ui {

class AnimationScheduler {
public:
    using Callback = std::function<void(float dt_seconds)>;

    static constexpr UINT_PTR kTimerId = 0x7FF0;
    static constexpr UINT kIntervalMs = 15;
    static constexpr int kInvalidId = 0;
    static constexpr float kReducedMotionFinalDtSeconds = 1.0f;

    AnimationScheduler() = default;
    ~AnimationScheduler() { Detach(); }

    AnimationScheduler(const AnimationScheduler&) = delete;
    AnimationScheduler& operator=(const AnimationScheduler&) = delete;
    AnimationScheduler(AnimationScheduler&&) = delete;
    AnimationScheduler& operator=(AnimationScheduler&&) = delete;

    void Attach(HWND owner) noexcept {
        const bool same_owner = owner_ && ::IsWindow(owner_) && owner_ == owner;
        if (!same_owner) {
            StopTimer();
            owner_ = nullptr;
            clock_.Resync();
        }
        if (!owner || !::IsWindow(owner)) return;
        owner_ = owner;
        clock_.Resync();
        if (!dispatching_) ArmTimer();
    }

    void Detach() noexcept {
        StopTimer();
        owner_ = nullptr;
        entries_.clear();
        clock_.Resync();
    }

    int Register(Callback callback) {
        if (!callback || next_id_ == (std::numeric_limits<int>::max)()) return kInvalidId;
        auto entry = std::make_shared<Entry>();
        entry->id = next_id_;
        entry->callback = std::move(callback);
        const int id = entry->id;
        entries_.emplace(id, std::move(entry));
        ++next_id_;
        if (!dispatching_) ArmTimer();
        return id;
    }

    void Unregister(int id) noexcept {
        if (id != kInvalidId) entries_.erase(id);
        if (entries_.empty()) StopTimer();
    }

    // Returns true when the message belongs to this scheduler, including stale
    // WM_TIMER messages delivered after KillTimer(). The owner must return 0.
    bool HandleMessage(HWND hwnd, UINT message, WPARAM wparam, LPARAM) noexcept {
        if (message != WM_TIMER || !owner_ || hwnd != owner_ || wparam != kTimerId) return false;
        if (!::IsWindow(owner_)) {
            Detach();
            return true;
        }
        if (!timer_active_ || dispatching_) return true;

        if (motion::ReducedMotionEnabled()) {
            StopTimer();
            Dispatch(kReducedMotionFinalDtSeconds, true, true);
        } else {
            Dispatch(clock_.DeltaSeconds(), false, false);
            if (entries_.empty()) {
                StopTimer();
            } else if (!timer_active_) {
                ArmTimer();
            }
        }
        return true;
    }

private:
    struct Entry {
        int id = kInvalidId;
        Callback callback;
        bool reduced_terminal_sent = false;
    };

    void Dispatch(float dt, bool terminal, bool force_terminal) noexcept {
        if (dispatching_) return;
        dispatching_ = true;
        if (!terminal) {
            for (auto& [id, entry] : entries_) {
                (void)id;
                entry->reduced_terminal_sent = false;
            }
        }
        auto it = entries_.begin();
        while (it != entries_.end()) {
            auto entry = it->second;
            if (terminal && !force_terminal && entry->reduced_terminal_sent) {
                ++it;
                continue;
            }
            if (terminal) entry->reduced_terminal_sent = true;
            ++it;
            try {
                entry->callback(dt);
            } catch (...) {
                entries_.erase(entry->id);
            }
            it = entries_.upper_bound(entry->id);
        }
        dispatching_ = false;
    }

    void DispatchPendingReducedMotion() noexcept {
        StopTimer();
        Dispatch(kReducedMotionFinalDtSeconds, true, false);
        StopTimer();
    }

    void StopTimer() noexcept {
        if (owner_ && ::IsWindow(owner_)) {
            if (timer_active_) ::KillTimer(owner_, kTimerId);
        }
        timer_active_ = false;
    }

    void ArmTimer() noexcept {
        if (!owner_ || dispatching_ || entries_.empty()) return;
        if (!::IsWindow(owner_)) {
            Detach();
            return;
        }
        if (motion::ReducedMotionEnabled()) {
            DispatchPendingReducedMotion();
            return;
        }
        for (auto& [id, entry] : entries_) {
            (void)id;
            entry->reduced_terminal_sent = false;
        }
        if (timer_active_) return;
        clock_.Resync();
        timer_active_ = ::SetTimer(owner_, kTimerId, kIntervalMs, nullptr) != 0;
    }

    HWND owner_ = nullptr;
    bool timer_active_ = false;
    bool dispatching_ = false;
    int next_id_ = 1;
    std::map<int, std::shared_ptr<Entry>> entries_;
    motion::MotionClock clock_;
};

} // namespace emebalachat::ui
