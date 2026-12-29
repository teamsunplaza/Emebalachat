#pragma once

// -----------------------------------------------------------------------------
// 260922_0001 A1 (UI audit fix): pure tray single-click debounce state machine.
//
// Why header-only: tests/run_tests.cpp links Emebalachat_core ONLY and never
// includes main.cpp (the GUI entry TU is deliberately excluded from the test
// binary). The decision logic therefore lives in an inline, OS-free function
// that the unit suite can call directly, while kControllerWndProc consumes it
// for the real WM_LBUTTONUP / WM_LBUTTONDBLCLK / WM_TIMER wiring.
//
// Contract (see badge.cpp:768 kTimerSingleClick for the in-app precedent):
//   * Every WM_LBUTTONUP (re)arms the debounce timer -> N rapid single clicks
//     collapse to ONE toggle, evaluated at the LAST click.
//   * WM_LBUTTONDBLCLK cancels the pending arm -> a double-click never toggles
//     the engine (it only flips the badge, handled by the caller).
//   * With no pending arm, a stray timer expiry is a no-op.
// -----------------------------------------------------------------------------

namespace emebalachat {

// Observed tray-icon event fed into the state machine.
enum class TrayToggleEvent {
    kLeftButtonUp,     // WM_LBUTTONUP on the tray icon
    kLeftButtonDblClk, // WM_LBUTTONDBLCLK on the tray icon
    kTimerExpired,     // the debounce timer fired (WM_TIMER, kTimerTrayToggle)
};

// Action the caller must take for the observed event.
enum class TrayToggleAction {
    kArmTimer,    // (re)start the debounce timer; do NOT toggle yet
    kCancelTimer, // cancel the pending arm (double-click path)
    kToggleNow,   // timer expired with a pending arm -> toggle the engine now
    kNone,        // no-op (stray expiry, nothing pending)
};

struct TrayToggleDecision {
    TrayToggleAction action;
    bool timer_pending;   // armed state to carry into the next event
    // 261226_0001 remediation (F-02b): a WM_LBUTTONDBLCLK was processed in the
    // CURRENT click sequence, so the trailing WM_LBUTTONUP belongs to that pair
    // and must not start a new one.
    bool sequence_dblclk = false;
};

// Pure transition function. `timer_pending` is the debounce timer's armed
// state BEFORE this event; the returned `timer_pending` is the state AFTER.
// `sequence_dblclk` is the carried "a DBLCLK already happened in this pair"
// term (the third field of the returned decision).
//
// The trailing-UP rule is what makes the pair commit exactly ONE action in
// every band: a double-click is DBLCLK *then* UP, so without consuming that UP
// the (cap, OS-window] band toggled twice (once at the cap, once from the
// re-armed trailing click) while the badge arm was already suppressed.
inline TrayToggleDecision TrayToggleDebounceStateMachine(TrayToggleEvent event,
                                                         bool timer_pending,
                                                         bool sequence_dblclk = false) {
    switch (event) {
        case TrayToggleEvent::kLeftButtonUp:
            if (sequence_dblclk) {
                // Consume the pair's trailing UP: no re-arm, no second toggle.
                return { TrayToggleAction::kNone, false, false };
            }
            return { TrayToggleAction::kArmTimer, true, false };
        case TrayToggleEvent::kLeftButtonDblClk:
            return { TrayToggleAction::kCancelTimer, false, true };
        case TrayToggleEvent::kTimerExpired:
            if (timer_pending) {
                return { TrayToggleAction::kToggleNow, false, sequence_dblclk };
            }
            return { TrayToggleAction::kNone, false, sequence_dblclk };
    }
    return { TrayToggleAction::kNone, timer_pending, sequence_dblclk };
}

// 261226_0001 T1-IA (locked D6): the single-click arbitration window is
// min(GetDoubleClickTime(), 300ms). The OS value follows the user's mouse
// settings and can reach 900ms, which made a pause click feel broken on a slow
// double-click setting; the 300ms cap keeps the deliberate double-click
// reachable while the single click lands promptly. Pure so the suite pins the
// rule without a live timer.
inline constexpr unsigned long kTrayToggleMaxArmMs = 300;
inline constexpr unsigned long TrayToggleArmMs(unsigned long double_click_time) {
    return double_click_time < kTrayToggleMaxArmMs ? double_click_time
                                                   : kTrayToggleMaxArmMs;
}

// 261226_0001 T1-IA review remediation (F-01): the SECOND click of a pair must
// not add a second action. The arm is capped at 300ms while the OS keeps its own
// (larger) double-click window, so an interval in (300ms, GetDoubleClickTime()]
// used to fire the single-toggle at 300ms AND then run the WM_LBUTTONDBLCLK arm.
// One gesture, two actions. Rule: a double-click that lands after a toggle has
// ALREADY committed inside the OS window is the same gesture - it adds nothing;
// a double-click with no landed toggle (the normal case, interval <= 300ms)
// commits its own badge action.
inline constexpr bool TrayDoubleClickAddsAction(bool toggle_landed,
                                                unsigned long long since_landed_ms,
                                                unsigned long long double_click_ms) {
    if (!toggle_landed) return true;
    return since_landed_ms > double_click_ms;
}

} // namespace emebalachat
