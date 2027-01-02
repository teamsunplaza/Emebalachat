// 261231 (CEO image-flow fixes): FIX 1 — the ImageConsent footer status
// cluster must never paint under the accent confirm CTA (the planner now
// reserves its width and seats it left of the right button cluster); FIX 2 —
// the image-send consent card is persisted ONCE per app lifetime as the
// in-block "explain_image_consent_once" key; FIX 3 — a UIA Group candidate
// wins the element-expansion walk only when the bounded subtree scan finds no
// text-bearing descendant (Chrome/Edge's alt-text-free <img>).
//
// Hermetic: pure planner calls + AppConfig round trips + source pins. No
// window, socket or config write is performed.

namespace fix261231_tests {

std::string ReadSrc261231(const wchar_t* rel) {
    const std::filesystem::path p = ResolveRepoFile(rel);
    if (p.empty()) return std::string();
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::string();
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

} // namespace fix261231_tests

void Test261231ImageFlowFixes() {
    std::cout << "[RUN] Testing 261231 image-flow fixes (footer CTA overlap, one-time "
                 "consent, Group element gate)..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat;
    namespace f31 = fix261231_tests;

    // ---- FIX 1: the status cluster never overlaps the confirm CTA ----------
    {
        ExplainFooterLabelWidthsDip lw{};
        lw.cancel = 22.0f;
        lw.image_confirm = 58.0f;
        lw.image_explain = 60.0f;
        lw.status = 90.0f;
        bool all_clear = true;
        bool same_row = true;
        bool band_clear = true;
        for (float width : {340.0f, 460.0f, 720.0f}) {
            const float footer_top = 336.0f;
            const ExplainFooterPlan plan = PlanExplainPopoverFooter(
                width, footer_top, ExplainPopoverState::ImageConsent, lw);
            if (plan.button_count != 2 || !plan.show_status) {
                all_clear = false;
                break;
            }
            const ExplainFooterButtonPlan& cancel = plan.buttons[0];
            const ExplainFooterButtonPlan& confirm = plan.buttons[1];
            // 261231 FIX 1: the cluster sits min_center (8 DIP) LEFT of the
            // right button cluster instead of sharing its exact span.
            if (plan.status_rect_dip.right_dip > confirm.rect_dip.left_dip - 8.0f + 0.01f ||
                plan.spinner_rect_dip.left_dip < cancel.rect_dip.right_dip + 8.0f - 0.01f ||
                plan.spinner_rect_dip.right_dip + 6.0f >
                    plan.status_rect_dip.left_dip + 0.01f ||
                plan.spinner_rect_dip.left_dip < 0.0f ||
                plan.status_rect_dip.right_dip > width - 14.0f + 0.01f) {
                all_clear = false;
            }
            if (plan.status_rect_dip.top_dip != confirm.rect_dip.top_dip ||
                cancel.rect_dip.top_dip != confirm.rect_dip.top_dip) {
                same_row = false;
            }
            // Every button and the cluster start at least the 9 DIP button-top
            // inset below the footer band edge, so the band fill/hairline can
            // never cover a button top.
            if (cancel.rect_dip.top_dip < footer_top + kExplainPopoverFooterButtonTopDip - 0.01f ||
                confirm.rect_dip.top_dip < footer_top + kExplainPopoverFooterButtonTopDip - 0.01f ||
                plan.status_rect_dip.top_dip <
                    footer_top + kExplainPopoverFooterButtonTopDip - 0.01f) {
                band_clear = false;
            }
        }
        TEST_CHECK(all_clear,
                   "261231 FIX 1: the ImageConsent status cluster clears the confirm CTA "
                   "by 8 DIP and the Cancel button at 340/460/720 DIP (no overdraw)");
        TEST_CHECK(same_row,
                   "261231 FIX 1: Cancel, the confirm CTA and the cluster share one row");
        TEST_CHECK(band_clear,
                   "261231 FIX 1: footer buttons and the cluster sit below the 44 DIP "
                   "footer band edge (the band never covers a button top)");

        // The narrowest legal card keeps the cluster on the row, not clipped.
        const ExplainFooterPlan narrow = PlanExplainPopoverFooter(
            340.0f, 196.0f, ExplainPopoverState::ImageConsent, lw);
        TEST_CHECK(narrow.status_rect_dip.left_dip >= 14.0f &&
                       narrow.status_rect_dip.right_dip <= 326.0f &&
                       narrow.spinner_rect_dip.left_dip >= 14.0f,
                   "261231 FIX 1: at the 340 DIP minimum the cluster stays inside the "
                   "14 DIP padding");

        const std::string cpp = f31::ReadSrc261231(L"src\\ui\\explain_popover_window.cpp");
        TEST_CHECK(!cpp.empty() && cpp.find("261231 FIX 1") != std::string::npos &&
                       cpp.find("right_buttons_left") != std::string::npos &&
                       cpp.find("status_natural_w") != std::string::npos,
                   "261231 FIX 1 src: the planner reserves the status width and seats the "
                   "cluster left of the right buttons");
    }

    // ---- FIX 2: the one-time image consent persists in the openai block ----
    {
        AppConfig cfg;
        const std::string untouched = cfg.ToJsonString();
        TEST_CHECK(untouched.find("explain_image_consent_once") == std::string::npos &&
                       !cfg.GetSnapshot().explain_image_consent_once,
                   "261231 FIX 2: a fresh config emits no explain_image_consent_once key "
                   "(pre-261231 files round-trip byte-identical)");
        cfg.SetExplainImageConsentOnce(true, "https://api.openai.com");
        TEST_CHECK(cfg.GetSnapshot().explain_image_consent_once,
                   "261231 FIX 2: the locked verb reaches the Snapshot the explain run "
                   "start reads");
        const std::string json = cfg.ToJsonString();
        const std::size_t openai_at = json.find("\"openai\": {");
        const std::size_t key_at = json.find("\"explain_image_consent_once\"");
        TEST_CHECK(openai_at != std::string::npos && key_at != std::string::npos &&
                       key_at > openai_at,
                   "261231 FIX 2: the key serializes INSIDE the openai block");
        TEST_CHECK(json.find("\"explain_image_consent_once\": true") != std::string::npos,
                   "261231 FIX 2: the grant serializes as the boolean true");
        // 261231 FIX 5: the grant carries the canonical origin it was shown
        // for, inside the same block and only while the flag is true.
        const std::size_t origin_at = json.find("\"explain_image_consent_origin\"");
        TEST_CHECK(origin_at != std::string::npos && origin_at > key_at &&
                       json.find("\"explain_image_consent_origin\": "
                                 "\"https://api.openai.com\"") != std::string::npos,
                   "261231 FIX 5: the grant persists the canonical origin beside the flag");
        AppConfig loaded;
        TEST_CHECK(loaded.FromJsonString(json) &&
                       loaded.GetSnapshot().explain_image_consent_once &&
                       loaded.GetSnapshot().explain_image_consent_origin ==
                           "https://api.openai.com",
                   "261231 FIX 2: the grant survives the save/load round trip");
        AppConfig fresh;
        TEST_CHECK(fresh.FromJsonString("{ \"engine_type\": \"openai\" }") &&
                       !fresh.GetSnapshot().explain_image_consent_once &&
                       fresh.GetSnapshot().explain_image_consent_origin.empty(),
                   "261231 FIX 2: an absent key reads as NOT consented (the card shows)");
        AppConfig off;
        TEST_CHECK(off.FromJsonString(
                       "{ \"openai\": { \"model\": \"gpt-4o\", "
                       "\"explain_image_consent_once\": false } }") &&
                       !off.GetSnapshot().explain_image_consent_once,
                   "261231 FIX 2: an explicit false reads as not consented");
        AppConfig malformed;
        TEST_CHECK(malformed.FromJsonString(
                       "{ \"openai\": { \"explain_image_consent_once\": \"yes\" } }") &&
                       !malformed.GetSnapshot().explain_image_consent_once,
                   "261231 FIX 2: a non-boolean hand edit stays not consented (fail closed)");
        // 261231 FIX 7: the tolerant load used to accept "TRUE"/"True"; the
        // exact-literal discipline now reads every non-"true" spelling as off.
        AppConfig upper;
        TEST_CHECK(upper.FromJsonString(
                       "{ \"openai\": { \"explain_image_consent_once\": \"TRUE\" } }") &&
                       !upper.GetSnapshot().explain_image_consent_once,
                   "261231 FIX 7: a case-variant string never grants the once status");
        AppConfig origin_only;
        TEST_CHECK(origin_only.FromJsonString(
                       "{ \"openai\": { \"explain_image_consent_origin\": "
                       "\"https://api.openai.com\" } }") &&
                       !origin_only.GetSnapshot().explain_image_consent_once,
                   "261231 FIX 5: an origin without the flag grants nothing");
        AppConfig revoked;
        revoked.SetExplainImageConsentOnce(true, "https://api.openai.com");
        revoked.SetExplainImageConsentOnce(false);
        const std::string revoked_json = revoked.ToJsonString();
        TEST_CHECK(revoked_json.find("explain_image_consent_once") == std::string::npos &&
                       revoked_json.find("explain_image_consent_origin") ==
                           std::string::npos,
                   "261231 FIX 2: clearing the record drops the key again");
        TEST_CHECK(revoked.GetSnapshot().explain_image_consent_origin.empty(),
                   "261231 FIX 5: clearing the record drops the bound origin too");
    }

    // ---- FIX 2: main.cpp gate + first-confirm persistence -------------------
    {
        const std::string src = f31::ReadSrc261231(L"src\\main.cpp");
        TEST_CHECK(!src.empty(), "261231 FIX 2 src: main.cpp readable");
        const std::size_t consent_at =
            src.find("p.state = emebalachat::ExplainPopoverState::ImageConsent;");
        // 261231 FIX 5: the gate is the (flag AND canonical origin) pair.
        const std::size_t gate_at =
            src.find("!image_consent_for_this_origin");
        const std::size_t gate_bind_at =
            src.find("snap.explain_image_consent_origin == pinned_origin");
        TEST_CHECK(gate_at != std::string::npos && consent_at != std::string::npos &&
                       gate_bind_at != std::string::npos && gate_bind_at < gate_at &&
                       gate_at < consent_at,
                   "261231 FIX 2 src: the ImageConsent interception is gated by the "
                   "persisted snapshot flag bound to the current canonical origin");
        const std::size_t confirm_at = src.find("cbs.on_confirm_image = [&]");
        const std::size_t persist_at =
            src.find("config.SetExplainImageConsentOnce(true, offered_origin);",
                     confirm_at);
        const std::size_t save_at = src.find("config.SaveToFile();", persist_at);
        const std::size_t submit_at =
            src.find("submit_explain_text(", persist_at);
        TEST_CHECK(confirm_at != std::string::npos && persist_at != std::string::npos &&
                       save_at != std::string::npos && submit_at != std::string::npos &&
                       confirm_at < persist_at && persist_at < save_at &&
                       save_at < submit_at,
                   "261231 FIX 2 src: the FIRST image confirm persists the record (and "
                   "saves it) before the confirmed re-submit");
        TEST_CHECK(src.find("AddOpenAiVisionTrustedModel") != std::string::npos &&
                       src.find("p.state = emebalachat::ExplainPopoverState::VisionTrust;") !=
                           std::string::npos &&
                       src.find("cbs.on_confirm_vision_trust") != std::string::npos,
                   "261231 FIX 2: the per-(origin, model) vision-trust card is unchanged");
        // No new UI text: the flag is a config-only record.
        // FIX-073 (C4127): volatile witness keeps the runtime pin genuine.
        const volatile int observed_enum_count = static_cast<int>(StringId::EnumCount);
        TEST_CHECK(observed_enum_count == 450,
                   "261231 FIX 2: StringId::EnumCount stays 450 (no new UI string)");
        const std::string cfg_cpp = f31::ReadSrc261231(L"src\\config.cpp");
        const std::string cfg_storage_cpp = f31::ReadSrc261231(L"src\\config_storage.cpp");
        const std::string cfg_hpp = f31::ReadSrc261231(L"src\\config.hpp");
        TEST_CHECK(cfg_storage_cpp.find("ParseOpenAiExplainImageConsentOnce") != std::string::npos &&
                       cfg_cpp.find("SetExplainImageConsentOnce") != std::string::npos &&
                       cfg_hpp.find("explain_image_consent_once") != std::string::npos,
                   "261231 FIX 2 src: storage has the parser, config.cpp has the locked verb and the header declares the member/snapshot field");
    }

    // ---- FIX 3: the Group gate + bounded subtree text probe ----------------
    {
        const std::string hpp = f31::ReadSrc261231(L"src\\win32_input.hpp");
        const std::string cpp = f31::ReadSrc261231(L"src\\win32_input.cpp");
        TEST_CHECK(!hpp.empty() && !cpp.empty(),
                   "261231 FIX 3 src: win32_input.hpp/.cpp readable");
        TEST_CHECK(hpp.find("kScreenCaptureElementTextScanMaxNodes = 64") !=
                       std::string::npos,
                   "261231 FIX 3: the subtree probe is capped at 64 nodes");
        TEST_CHECK(cpp.find("UIA_GroupControlTypeId") != std::string::npos &&
                       cpp.find("UIA_ImageControlTypeId") != std::string::npos &&
                       cpp.find("is_image || is_group") != std::string::npos,
                   "261231 FIX 3: the ControlType gate accepts Image always and Group as "
                   "a candidate");
        TEST_CHECK(cpp.find("ElementSubtreeHasText(") != std::string::npos &&
                       cpp.find("GetFirstChildElement(") != std::string::npos &&
                       cpp.find("GetNextSiblingElement(") != std::string::npos &&
                       cpp.find("kScreenCaptureElementTextScanMaxNodes") != std::string::npos,
                   "261231 FIX 3: the Group gate runs the bounded raw-view subtree scan "
                   "(first child + next sibling)");
        TEST_CHECK(cpp.find("UIA_TextControlTypeId") != std::string::npos &&
                       cpp.find("UIA_EditControlTypeId") != std::string::npos &&
                       cpp.find("UIA_DocumentControlTypeId") != std::string::npos &&
                       cpp.find("get_CurrentName(&name)") != std::string::npos,
                   "261231 FIX 3: a Text/Edit/Document descendant or a named nested Group "
                   "rejects the Group candidate");
        const std::size_t probe_call = cpp.find("ElementSubtreeHasText(walker.Get()");
        TEST_CHECK(probe_call == std::string::npos &&
                       cpp.find("UiaElementTextProbeTree text_tree(walker.Get());") !=
                           std::string::npos &&
                       cpp.find("if (is_group) {") != std::string::npos,
                   "261231 FIX 3: only a Group candidate pays the text scan (Image stays "
                   "unconditional)");
        TEST_CHECK(cpp.find("ClassifyElementExpandCandidate(drag, bounds)") !=
                           std::string::npos &&
                       cpp.find("ClassifyClipboardImageSourceCap(0, ") != std::string::npos &&
                       cpp.find("kScreenCaptureElementExpandBudgetMs") != std::string::npos &&
                       cpp.find("depth < kScreenCaptureElementExpandMaxAncestorDepth") !=
                           std::string::npos &&
                       cpp.find("cancel->load(") != std::string::npos,
                   "261231 FIX 3: the geometry classifier, 16 MP cap, budget, depth cap "
                   "and cancel poll are unchanged");
    }

    // ---- FIX 3 hardening: fake-tree behavior of the bounded text probe -----
    // 261231 review (3 seats): the probe runs over ElementTextProbeTree, so
    // the traversal itself is exercised with a fake raw-view tree: the
    // candidate's own Name, any named descendant, budget exhaustion (fail
    // closed), nested named Groups and cross-level sibling enumeration.
    {
        using emebalachat::ElementSubtreeHasText;
        using emebalachat::ElementTextProbeTree;
        using emebalachat::ElementTextProbeType;

        struct FakeNode {
            ElementTextProbeType type = ElementTextProbeType::kOther;
            bool named = false;
            const FakeNode* first_child = nullptr;
            const FakeNode* next_sibling = nullptr;
        };
        struct FakeTree final : ElementTextProbeTree {
            ElementTextProbeType ControlType(const void* node) const override {
                return static_cast<const FakeNode*>(node)->type;
            }
            bool HasNonEmptyName(const void* node) const override {
                return static_cast<const FakeNode*>(node)->named;
            }
            bool FirstChild(const void* node, void*& out) override {
                out = const_cast<FakeNode*>(
                    static_cast<const FakeNode*>(node)->first_child);
                return out != nullptr;
            }
            bool NextSibling(const void* node, void*& out) override {
                out = const_cast<FakeNode*>(
                    static_cast<const FakeNode*>(node)->next_sibling);
                return out != nullptr;
            }
        } fake;

        // Root's OWN Name rejects it even with no children at all (the scan
        // used to start at the first child, so this Group passed).
        {
            const FakeNode root{ElementTextProbeType::kGroup, /*named=*/true};
            int budget = emebalachat::kScreenCaptureElementTextScanMaxNodes;
            TEST_CHECK(ElementSubtreeHasText(fake, &root, budget),
                       "261231 FIX 3b: a named candidate Group is text-bearing (its own "
                       "Name rejects it)");
        }
        // A bare <img> wrapper: unnamed Group, unnamed Image child -> accepted.
        {
            const FakeNode image{ElementTextProbeType::kImage, /*named=*/false};
            const FakeNode root{ElementTextProbeType::kGroup, /*named=*/false, &image};
            int budget = emebalachat::kScreenCaptureElementTextScanMaxNodes;
            TEST_CHECK(!ElementSubtreeHasText(fake, &root, budget),
                       "261231 FIX 3b: an unnamed Group holding an unnamed Image is NOT "
                       "text-bearing (the alt-text-free <img> case stays capturable)");
        }
        // Nested named Group (text-wrapper shape) two levels down.
        {
            const FakeNode nested{ElementTextProbeType::kGroup, /*named=*/true};
            const FakeNode mid{ElementTextProbeType::kGroup, /*named=*/false, &nested};
            const FakeNode root{ElementTextProbeType::kGroup, /*named=*/false, &mid};
            int budget = emebalachat::kScreenCaptureElementTextScanMaxNodes;
            TEST_CHECK(ElementSubtreeHasText(fake, &root, budget),
                       "261231 FIX 3b: a nested named Group rejects the candidate");
        }
        // A Hyperlink/Button/Static-style name on a plain descendant rejects.
        {
            const FakeNode link{ElementTextProbeType::kOther, /*named=*/true};
            const FakeNode root{ElementTextProbeType::kGroup, /*named=*/false, &link};
            int budget = emebalachat::kScreenCaptureElementTextScanMaxNodes;
            TEST_CHECK(ElementSubtreeHasText(fake, &root, budget),
                       "261231 FIX 3b: any named descendant (Hyperlink/Button/Static) is "
                       "text-bearing");
        }
        // Sibling enumeration ACROSS levels: the Text run is the second
        // sibling of the first child's child.
        {
            const FakeNode text{ElementTextProbeType::kText, /*named=*/false};
            const FakeNode second{ElementTextProbeType::kOther, /*named=*/false, &text};
            const FakeNode first{ElementTextProbeType::kOther, /*named=*/false, nullptr,
                                 &second};
            const FakeNode root{ElementTextProbeType::kGroup, /*named=*/false, &first};
            int budget = emebalachat::kScreenCaptureElementTextScanMaxNodes;
            TEST_CHECK(ElementSubtreeHasText(fake, &root, budget),
                       "261231 FIX 3b: the scan follows next-sibling links across levels "
                       "to the Text run");
        }
        // Image-control descendants do not reject on their own (only a Name or
        // a Text/Edit/Document type does).
        {
            const FakeNode edit{ElementTextProbeType::kEdit, /*named=*/false};
            const FakeNode root{ElementTextProbeType::kGroup, /*named=*/false, &edit};
            int budget = emebalachat::kScreenCaptureElementTextScanMaxNodes;
            TEST_CHECK(ElementSubtreeHasText(fake, &root, budget),
                       "261231 FIX 3b: an Edit descendant is text-bearing");
        }
        // Budget exhaustion FAILS CLOSED: a long chain of unnamed generic
        // nodes with a tiny budget answers "text-bearing" (reject the Group).
        {
            const FakeNode n5{ElementTextProbeType::kOther, false};
            const FakeNode n4{ElementTextProbeType::kOther, false, nullptr, &n5};
            const FakeNode n3{ElementTextProbeType::kOther, false, &n4};
            const FakeNode n2{ElementTextProbeType::kOther, false, &n3};
            const FakeNode n1{ElementTextProbeType::kOther, false, &n2};
            const FakeNode root{ElementTextProbeType::kGroup, false, &n1};
            int budget = 2;
            TEST_CHECK(ElementSubtreeHasText(fake, &root, budget),
                       "261231 FIX 3b: running out of the 64-node budget rejects the "
                       "Group (fail closed)");
            int zero = 0;
            const FakeNode bare{ElementTextProbeType::kGroup, false};
            TEST_CHECK(ElementSubtreeHasText(fake, &bare, zero),
                       "261231 FIX 3b: an exhausted budget at call entry is text-bearing");
        }
        // Root with no children and no name: nothing proven, Group accepted.
        {
            const FakeNode root{ElementTextProbeType::kGroup, /*named=*/false};
            int budget = emebalachat::kScreenCaptureElementTextScanMaxNodes;
            TEST_CHECK(!ElementSubtreeHasText(fake, &root, budget),
                       "261231 FIX 3b: an empty unnamed Group is not text-bearing");
        }
    }

    // ---- FIX 4: a stale ImageTranslate mode never survives a re-show -------
    {
        const std::string pop =
            f31::ReadSrc261231(L"src\\ui\\explain_popover_window.cpp");
        const std::size_t allow_at =
            pop.find("image_translate_allowed_ = payload.image_translate_allowed;");
        const std::size_t clamp_at = pop.find(
            "if (!image_translate_allowed_ && mode_ == ExplainPromptMode::ImageTranslate) {");
        TEST_CHECK(!pop.empty() && allow_at != std::string::npos &&
                       clamp_at != std::string::npos && allow_at < clamp_at &&
                       pop.find("mode_ = ExplainPromptMode::Plain;", clamp_at) !=
                           std::string::npos,
                   "261231 FIX 4: ApplyShow clamps a stale ImageTranslate mode to Plain when "
                   "the new run cannot offer image translation");
        const std::string hpp = f31::ReadSrc261231(L"src\\ui\\explain_popover_window.hpp");
        TEST_CHECK(hpp.find("kExplainPopoverModeSegmentTextInsetDip") != std::string::npos &&
                       hpp.find("image_segment_label_width_dip = 0.0f") !=
                           std::string::npos,
                   "261231 FIX 3: the mode-pill planner accepts the measured 4th label width");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261231 image-flow fixes suite passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261231 image-flow fixes suite: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
