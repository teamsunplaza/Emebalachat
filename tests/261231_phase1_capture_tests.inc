// 261231_P1 (Phase 1, group 2): pins for the two Explain fixes of the
// 261231 audit.
//
//   FIX-010 (privacy): the ApplyExplainJob capture preamble hid the tooltip
//   and the drag bar but never the Explain popover. A PINNED popover is
//   WS_EX_TOPMOST and refuses every user route out (CloseSelf / Esc / the
//   outside-click arm all bail on pinned_), so the previous explanation text
//   leaked into the vision payload through the BitBlt. The fix adds a
//   pin-releasing dismiss (PostDismiss -> DrainDismiss -> DoDismiss) plus a
//   bounded hidden-wait; a wait timeout SKIPS the capture.
//
//   FIX-011 (silent hotkey loss): the hub's explain-hotkey apply block
//   unregistered the combo and, on RegisterHotKey failure, logged one opt-in
//   DIAG line and left the global hotkey dead until restart. It now mirrors
//   the translation-hotkey R1-13 contract: keep the previous spec, re-register
//   it on failure, surface the restart hint, and keep the new string in config
//   so the hub's one save persists the user's edit.
//
// Coverage shape: the capture-preamble ordering and the hotkey failure
// contract are static callback bodies inside main.cpp (the GUI entry TU is
// deliberately NOT linked into run_tests.exe), so they are pinned by source
// scans - the established convention. The popover dismiss itself IS exercised
// behaviourally on a real (offscreen-parked) popover, including a genuine
// pinned card driven through the popover's own input path. Nothing here shows
// a window on the user's desktop (ParkOffscreenForTest).
namespace emebalachat {
// 261231_P1 (FIX-010): defined in src/ui/explain_popover_window.cpp at
// ::emebalachat scope (the free-function form of the spec's
// DismissForCapture()/WaitForHidden() pair; explain_popover_window.hpp is not
// owned by this unit).
void ExplainPopoverDismissForCapture(ExplainPopoverWindow& popover);
bool ExplainPopoverWaitForHidden(const ExplainPopoverWindow& popover,
                                 unsigned timeout_ms);
} // namespace emebalachat

namespace phase1_capture_test {

// Send the popover a real pin click (down + up) at the centre of the pin
// pill. Coordinates are derived from the public layout seams: the header plan
// is card-space DIP and WM_LBUTTONDOWN divides client pixels by the DPI scale
// before subtracting the shadow-halo pad, so the inverse is
// (dip + pad) * scale.
void ClickPinPill(emebalachat::ExplainPopoverWindow& popover) {
    HWND hwnd = popover.GetHwnd();
    if (!hwnd) return;
    const emebalachat::ExplainPopoverLayout layout = popover.LayoutForTest();
    const emebalachat::ExplainPopoverHeaderPlan header = popover.HeaderPlanForTest();
    RECT client = {};
    ::GetClientRect(hwnd, &client);
    const float pad = popover.ShadowPadDipForTest();
    const float total_w_dip = layout.width_dip + 2.0f * pad;
    const float scale = total_w_dip > 0.0f && client.right > 0
                            ? static_cast<float>(client.right) / total_w_dip
                            : 1.0f;
    const float cx_dip = (header.pin_rect_dip.left_dip + header.pin_rect_dip.right_dip) * 0.5f;
    const float cy_dip = (header.pin_rect_dip.top_dip + header.pin_rect_dip.bottom_dip) * 0.5f;
    const int x_px = static_cast<int>((cx_dip + pad) * scale);
    const int y_px = static_cast<int>((cy_dip + pad) * scale);
    ::SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x_px, y_px));
    ::SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(x_px, y_px));
}

} // namespace phase1_capture_test

void Test261231Phase1Capture() {
    std::cout << "[RUN] Testing 261231 Phase-1 explain capture + hotkey failure pins..."
              << std::endl;
    const int failures_before = g_failed_count;

    // ---- (a) capture preamble references the popover hide (source pins) ----
    std::string main_src;
    const bool main_ok = ReadRepoSrc(L"src\\main.cpp", main_src);
    TEST_CHECK(main_ok,
               "261231 P1: src\\main.cpp must be readable for the preamble pins");
    if (main_ok) {
        const std::size_t capture_at = main_src.find("CaptureScreenRectPng(cap_rect)");
        const std::size_t dismiss_at =
            main_src.find("ExplainPopoverDismissForCapture(explain_popover)");
        const std::size_t wait_at =
            main_src.find("else if (!emebalachat::ExplainPopoverWaitForHidden(");
        const std::size_t skip_reason_at = main_src.find("MAIN/Explain/017");
        TEST_CHECK(capture_at != std::string::npos && dismiss_at != std::string::npos &&
                       wait_at != std::string::npos && skip_reason_at != std::string::npos,
                   "261231 P1 FIX-010: main.cpp carries the popover dismiss, the bounded "
                   "hidden-wait and the skip reason");
        TEST_CHECK(dismiss_at < wait_at && wait_at < skip_reason_at &&
                       skip_reason_at < capture_at,
                   "261231 P1 FIX-010: dismiss -> bounded wait -> skip reason all precede "
                   "the BitBlt");
        // 261231_P1 F1 (security re-review): a re-arm visibility guard sits
        // AFTER the bounded wait and IMMEDIATELY before the BitBlt, so a show
        // that drained in that gap still skips the capture.
        const std::size_t rearm_at = main_src.find(
            "} else if (explain_popover.IsVisible()) {", wait_at);
        TEST_CHECK(rearm_at != std::string::npos && wait_at < rearm_at &&
                       rearm_at < capture_at,
                   "261231 P1 FIX-010 F1: the pre-BitBlt re-arm guard sits between the "
                   "bounded wait and CaptureScreenRectPng");
        // The dismiss sits with the tooltip/drag hides, i.e. the capture
        // preamble, and BEFORE the bounded waits that gate the capture.
        const std::size_t tooltip_dismiss_at = main_src.rfind(
            "tooltip.DismissThreadSafe();", dismiss_at);
        const std::size_t drag_hide_at = main_src.rfind("drag_icon.Hide();", dismiss_at);
        TEST_CHECK(tooltip_dismiss_at != std::string::npos &&
                       drag_hide_at != std::string::npos && tooltip_dismiss_at < dismiss_at &&
                       drag_hide_at < dismiss_at,
                   "261231 P1 FIX-010: the popover dismiss joins the tooltip/drag-icon "
                   "hides of the capture preamble");
        // The wait's false arm is a SKIP (the BitBlt stays in the final else).
        const std::size_t popover_arm = main_src.find(
            "else if (!emebalachat::ExplainPopoverWaitForHidden(", capture_at > 4000 ? capture_at - 4000 : 0);
        if (popover_arm != std::string::npos && popover_arm < capture_at) {
            const std::string arm = main_src.substr(popover_arm, capture_at - popover_arm);
            TEST_CHECK(arm.find("screen capture skipped") != std::string::npos,
                       "261231 P1 FIX-010: the timeout arm hands the BitBlt to the final "
                       "else (skip-rather-than-leak)");
        }
    }

    // ---- (b)/(c) real popover: pinned dismiss + bounded wait ---------------
    {
        using namespace emebalachat;
        const HINSTANCE hInst = ::GetModuleHandleW(nullptr);
        ExplainPopoverWindow popover;
        const bool created = popover.Create(hInst);
        TEST_CHECK(created, "261231 P1: the Explain popover creates for the dismiss pin");
        if (created) {
            HWND hwnd = popover.GetHwnd();
            int dismissed_calls = 0;
            ExplainPopoverCallbacks cbs;
            cbs.on_dismissed = [&dismissed_calls]() { ++dismissed_calls; };
            popover.SetCallbacks(std::move(cbs));

            // A hidden popover: the dismiss is a no-op (nothing to leak).
            ExplainPopoverDismissForCapture(popover);
            for (int i = 0; i < 5; ++i) PumpThreadMessagesOnce();
            TEST_CHECK(dismissed_calls == 0,
                       "261231 P1 FIX-010: a hidden popover is not dismissed (no idle "
                       "on_dismissed callback)");

            // 261231_P1 F1 (security re-review): a QUEUED-but-undrained show is
            // still "not hidden" for capture purposes - it WILL present. The
            // dismiss must be posted for it too, or the card appears unchecked
            // right after the capture decision.
            {
                ExplainShowPayload queued;
                queued.gen = 7309;
                queued.state = ExplainPopoverState::Complete;
                queued.source_text = L"queued show";
                popover.PostShow(std::move(queued));
                TEST_CHECK(!popover.IsVisible(),
                           "261231 P1 FIX-010 F1: the queued show has not presented yet");
                ExplainPopoverDismissForCapture(popover);
                for (int i = 0; i < 200 && popover.IsVisible(); ++i) {
                    PumpThreadMessagesOnce();
                    ::Sleep(1);
                }
                for (int i = 0; i < 5; ++i) PumpThreadMessagesOnce();
                TEST_CHECK(!popover.IsVisible() && dismissed_calls == 1,
                           "261231 P1 FIX-010 F1: a queued show is dismissed before it can "
                           "present");
            }

            // Present a Complete card (the state that offers the pin).
            ExplainShowPayload show;
            show.gen = 7310;
            show.state = ExplainPopoverState::Complete;
            show.source_text = L"prior explanation quote";
            show.initial_body = L"previous explanation body";
            popover.PostShow(std::move(show));
            for (int i = 0; i < 200 && !popover.IsVisible(); ++i) {
                PumpThreadMessagesOnce();
                ::Sleep(1);
            }
            ParkOffscreenForTest(hwnd);
            TEST_CHECK(popover.IsVisible(),
                       "261231 P1: the popover presents before the capture-preamble pin");

            // (c) a visible card cannot be confirmed hidden within a zero
            // budget - the exact primitive the capture preamble converts into
            // "skip the BitBlt".
            TEST_CHECK(!ExplainPopoverWaitForHidden(popover, 0),
                       "261231 P1 FIX-010: a visible popover fails the zero-budget "
                       "hidden-wait (the capture would be skipped)");
            // The dismiss alone (posted, never pumped) does NOT satisfy the
            // wait: the bounded wait observes the window, not the post.
            ExplainPopoverDismissForCapture(popover);
            TEST_CHECK(!ExplainPopoverWaitForHidden(popover, 40),
                       "261231 P1 FIX-010: an un-drained dismiss times the bounded wait "
                       "out (skip, never a leak)");
            for (int i = 0; i < 200 && popover.IsVisible(); ++i) {
                PumpThreadMessagesOnce();
                ::Sleep(1);
            }
            TEST_CHECK(!popover.IsVisible() &&
                           ExplainPopoverWaitForHidden(popover, 1000) &&
                           dismissed_calls == 2,
                       "261231 P1 FIX-010: after the GUI thread drains the post the card is "
                       "hidden and the wait confirms it");
            TEST_CHECK(!popover.IsPinned(),
                       "261231 P1 FIX-010: the capture dismiss never leaves the card pinned");

            // (b) a genuinely PINNED card: drive the pin pill, then the same
            // dismiss route must release the pin AND hide the card.
            ExplainShowPayload again;
            again.gen = 7311;
            again.state = ExplainPopoverState::Complete;
            again.source_text = L"second quote";
            again.initial_body = L"second body";
            popover.PostShow(std::move(again));
            for (int i = 0; i < 200 && !popover.IsVisible(); ++i) {
                PumpThreadMessagesOnce();
                ::Sleep(1);
            }
            ParkOffscreenForTest(hwnd);
            phase1_capture_test::ClickPinPill(popover);
            TEST_CHECK(popover.IsVisible() && popover.IsPinned(),
                       "261231 P1: the pin pill really pins a visible card");
            ExplainPopoverDismissForCapture(popover);
            for (int i = 0; i < 200 && popover.IsVisible(); ++i) {
                PumpThreadMessagesOnce();
                ::Sleep(1);
            }
            TEST_CHECK(!popover.IsVisible() && !popover.IsPinned() &&
                           ExplainPopoverWaitForHidden(popover, 1000),
                       "261231 P1 FIX-010: a PINNED card is dismissed (pin released) before "
                       "the capture");

            popover.Destroy();
        }
    }

    // ---- (b) the dismiss route is the pin-releasing DoDismiss path ---------
    {
        std::string pop_cpp;
        const bool pop_ok = ReadRepoSrc(L"src\\ui\\explain_popover_window.cpp", pop_cpp);
        TEST_CHECK(pop_ok,
                   "261231 P1: explain_popover_window.cpp must be readable for the route "
                   "pins");
        if (pop_ok) {
            const std::size_t dismiss_fn =
                pop_cpp.find("void ExplainPopoverDismissForCapture(");
            const std::size_t wait_fn = pop_cpp.find("bool ExplainPopoverWaitForHidden(");
            TEST_CHECK(dismiss_fn != std::string::npos && wait_fn != std::string::npos &&
                           dismiss_fn < wait_fn,
                       "261231 P1 FIX-010: the two capture-preamble entry points are defined");
            if (dismiss_fn != std::string::npos && wait_fn != std::string::npos &&
                dismiss_fn < wait_fn) {
                const std::string dismiss_body =
                    pop_cpp.substr(dismiss_fn, wait_fn - dismiss_fn);
                TEST_CHECK(dismiss_body.find("popover.PostDismiss();") != std::string::npos &&
                               dismiss_body.find("CloseSelf(") == std::string::npos &&
                               dismiss_body.find("!HasQueuedShow(hwnd)") != std::string::npos,
                           "261231 P1 FIX-010: the dismiss posts PostDismiss (never the "
                           "pin-gated CloseSelf) and treats a queued show as visible");
            }
            // 261231_P1 F1: the queued-show bookkeeping is wired at the real
            // post/drain seams (mark before the wake-up, clear when the GUI
            // thread swaps the queue).
            {
                const std::size_t post_show_def =
                    pop_cpp.find("void ExplainPopoverWindow::PostShow(");
                const std::size_t mark_at =
                    post_show_def == std::string::npos
                        ? std::string::npos
                        : pop_cpp.find("MarkShowQueued(hwnd_);", post_show_def);
                const std::size_t wake_at = mark_at == std::string::npos
                                                ? std::string::npos
                                                : pop_cpp.find("kMsgExplainShow", mark_at);
                const std::size_t drain_show_def =
                    pop_cpp.find("void ExplainPopoverWindow::DrainShow() {");
                const std::size_t clear_at =
                    drain_show_def == std::string::npos
                        ? std::string::npos
                        : pop_cpp.find("ClearQueuedShows(hwnd_);", drain_show_def);
                TEST_CHECK(mark_at != std::string::npos && wake_at != std::string::npos &&
                               mark_at < wake_at && clear_at != std::string::npos,
                           "261231 P1 FIX-010 F1: PostShow marks the queued show BEFORE its "
                           "wake-up and DrainShow clears the mark");
            }
            if (wait_fn != std::string::npos) {
                const std::size_t wait_end = pop_cpp.find("\n}\n", wait_fn);
                const std::string wait_body =
                    pop_cpp.substr(wait_fn, wait_end == std::string::npos ? 600
                                                                          : wait_end - wait_fn);
                TEST_CHECK(wait_body.find("::IsWindowVisible(hwnd)") != std::string::npos &&
                               wait_body.find("::Sleep(kPollStepMs)") != std::string::npos &&
                               wait_body.find("waited >= timeout_ms") != std::string::npos,
                           "261231 P1 FIX-010: the wait is the bounded visibility poll "
                           "(TooltipWindow::WaitForCardHidden mirror)");
            }
            // DrainDismiss calls DoDismiss with NO pin gate; DoDismiss clears
            // pinned_ BEFORE hiding. CloseSelf keeps its user-facing pin gate.
            const std::size_t drain_def =
                pop_cpp.find("void ExplainPopoverWindow::DrainDismiss() {");
            const std::size_t do_def =
                pop_cpp.find("void ExplainPopoverWindow::DoDismiss() {");
            const std::size_t pin_clear = pop_cpp.find("pinned_ = false;", do_def);
            const std::size_t hide_at =
                pin_clear == std::string::npos
                    ? std::string::npos
                    : pop_cpp.find("::ShowWindow(hwnd_, SW_HIDE);", pin_clear);
            TEST_CHECK(do_def != std::string::npos && pin_clear != std::string::npos &&
                           hide_at != std::string::npos && do_def < pin_clear &&
                           pin_clear < hide_at,
                       "261231 P1 FIX-010: DoDismiss clears pinned_ before the SW_HIDE");
            TEST_CHECK(drain_def != std::string::npos && do_def != std::string::npos &&
                           pop_cpp.find("DoDismiss();", drain_def) != std::string::npos,
                       "261231 P1 FIX-010: DrainDismiss runs DoDismiss");
            if (drain_def != std::string::npos) {
                const std::size_t next_fn = pop_cpp.find(
                    "void ExplainPopoverWindow::", drain_def + 1);
                const std::string drain_body = pop_cpp.substr(
                    drain_def, next_fn == std::string::npos ? 400 : next_fn - drain_def);
                TEST_CHECK(drain_body.find("pinned_") == std::string::npos,
                           "261231 P1 FIX-010: DrainDismiss applies no pin gate (the pin "
                           "route still releases)");
            }
            TEST_CHECK(pop_cpp.find("if (pinned_) return; // a pinned popover ignores closes") !=
                           std::string::npos,
                       "261231 P1 FIX-010: the user close route keeps its pin gate (only the "
                       "capture path releases the pin)");
        }
    }

    // ---- (d) hotkey failure: previous spec re-registered + hint ------------
    if (main_ok) {
        const std::size_t prev_at = main_src.find(
            "const std::string prev_hotkey_explain = config.hotkey_explain_selection;");
        const std::size_t apply_at = prev_at == std::string::npos
                                         ? std::string::npos
                                         : main_src.find(
                                               "config.SetHotkeyExplainSelection("
                                               "extra.hotkey_explain_selection);",
                                               prev_at);
        const std::size_t unreg_at = prev_at == std::string::npos
                                         ? std::string::npos
                                         : main_src.find(
                                               "::UnregisterHotKey(hController, "
                                               "emebalachat::kExplainHotkeyId);",
                                               prev_at);
        const std::size_t reg_lam = unreg_at == std::string::npos
                                        ? std::string::npos
                                        : main_src.find("register_explain_hotkey", unreg_at);
        const std::size_t restore_at =
            reg_lam == std::string::npos
                ? std::string::npos
                : main_src.find("register_explain_hotkey(prev_explain_spec)", reg_lam);
        const std::size_t hint_at =
            restore_at == std::string::npos
                ? std::string::npos
                : main_src.find("StringId::HotkeyReapplyRestartHint", restore_at);
        const std::size_t failed_box_at =
            restore_at == std::string::npos
                ? std::string::npos
                : main_src.find("StringId::HotkeyReapplyFailedBody", restore_at);
        TEST_CHECK(prev_at != std::string::npos && apply_at != std::string::npos &&
                       prev_at < apply_at,
                   "261231 P1 FIX-011: the PRE-change explain spec is captured before the "
                   "locked setter overwrites it");
        TEST_CHECK(reg_lam != std::string::npos && unreg_at != std::string::npos &&
                       restore_at != std::string::npos && hint_at != std::string::npos &&
                       failed_box_at != std::string::npos,
                   "261231 P1 FIX-011: the failure path keeps a re-register of the previous "
                   "spec and BOTH restart-hint boxes");
        TEST_CHECK(unreg_at < restore_at && restore_at < hint_at,
                   "261231 P1 FIX-011: on failure the previous binding is registered back "
                   "BEFORE the user-visible hint is shown");
        if (restore_at != std::string::npos) {
            const std::size_t fail_branch = main_src.rfind(
                "if (explain_spec.valid && !register_explain_hotkey(explain_spec)) {",
                restore_at);
            TEST_CHECK(fail_branch != std::string::npos,
                       "261231 P1 FIX-011: the restore lives inside the RegisterHotKey "
                       "failure branch");
            if (fail_branch != std::string::npos) {
                const std::string branch = main_src.substr(fail_branch, 2400);
                // Both outcomes reach ONE user-visible surface (the shared
                // parented foreground notice helper), so the explain hotkey
                // never fails silently either.
                std::size_t notice_pos = fail_branch;
                int notice_calls = 0;
                while ((notice_pos = main_src.find("show_hotkey_reapply_notice(",
                                                  notice_pos)) != std::string::npos) {
                    ++notice_calls;
                    notice_pos += 1;
                }
                TEST_CHECK(notice_calls == 2,
                           "261231 P1 FIX-011: both failure arms raise the user-visible notice");
                TEST_CHECK(branch.find("StringId::HotkeyReapplyRestartHint") !=
                                   std::string::npos &&
                               branch.find("StringId::HotkeyReapplyFailedBody") !=
                                   std::string::npos,
                           "261231 P1 FIX-011: the arms surface the existing restart-hint and "
                           "failure-body idioms");
                // The translation path's persist posture: the NEW string stays
                // in config (one save persists the edit; it compiles at the
                // next start). No rollback write exists in the failure arm.
                TEST_CHECK(branch.find("SetHotkeyExplainSelection") == std::string::npos,
                           "261231 P1 FIX-011: the failure arm never rolls the config back "
                           "(the R1-13 keep-the-new-edit contract)");
            }
        }
        // The shared notice helper is the parented foreground box and lives
        // BEFORE the R1-13 region, so the existing translation-path pin still
        // counts exactly the two declared surfaces there.
        const std::size_t helper_at =
            main_src.find("const auto show_hotkey_reapply_notice =");
        const std::size_t helper_box = helper_at == std::string::npos
                                           ? std::string::npos
                                           : main_src.find("::MessageBoxW(", helper_at);
        TEST_CHECK(helper_at != std::string::npos && helper_box != std::string::npos &&
                       helper_at < prev_at && helper_box < prev_at &&
                       main_src.find("MB_SETFOREGROUND", helper_box) != std::string::npos &&
                       main_src.find("emebalachat::g_hControllerWnd", helper_box) !=
                           std::string::npos,
                   "261231 P1 FIX-011: the shared hint surface is a parented foreground "
                   "notice declared ahead of the R1-13 region");
        // An explicit empty / invalid combo is the user turning the hotkey
        // OFF: the unregister is the whole apply and must not be treated as a
        // failure (no restore, no hint box).
        TEST_CHECK(main_src.find(
                       "if (explain_spec.valid && !register_explain_hotkey(explain_spec)) {") !=
                       std::string::npos,
                   "261231 P1 FIX-011: only a VALID new combo can fail (clearing the combo "
                   "stays a silent unregister)");
        // The old single-line silent-failure shape is gone: inside the hub
        // callback both failure arms log, and each has already attempted the
        // previous binding. (The startup registration logs the same token once;
        // the count below is scoped to the hub block.)
        std::size_t log_pos = prev_at == std::string::npos ? 0 : prev_at;
        std::size_t log_count = 0;
        while ((log_pos = main_src.find("explain_hotkey_register_failed", log_pos)) !=
               std::string::npos) {
            ++log_count;
            log_pos += 1;
        }
        TEST_CHECK(log_count == 2,
                   "261231 P1 FIX-011: the hub block has exactly the two failure-arm logs "
                   "(restored / not restored); no bare silent arm remains");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261231 Phase-1 explain capture + hotkey failure pins passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261231 Phase-1 explain capture + hotkey failure pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
