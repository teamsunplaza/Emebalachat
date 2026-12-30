// 261226_0001 Wave 0.2 Unit C (v0.10.14 P0 flagship polish, blueprint §7.1-2..5):
// regression suite for the four quick wins -
//   1. Smart-Bypass pulse trigger map (badge_transient.hpp) + `smart_bypass_pulse`
//   2. Tooltip provenance chip builder + bilingual Shift+Click copy text
//   3. First-run "Try it here" sandbox one-shot policy + `sandbox_shown`
//   4. OpenAI HTTP-400 parameter-strip indicator state (OpenAiParamStripState)
// plus the i18n tail pins for the 8 new StringIds (EnumCount 353 -> 361, the P5
// sentinel EnumCount - 281 == LanguageSearchNoMatch; 261229_0003 R1).

void TestSmartBypassPulseTriggerMap() {
    std::cout << "[RUN] Testing Unit C Smart-Bypass pulse trigger map..." << std::endl;
    const int failures_before = g_failed_count;

    // ---- (a) pure trigger map over the fact struct -------------------------
    {
        SmartBypassPulseFacts f; // default: not bypassed
        TEST_CHECK(ClassifySmartBypassPulse(f) == SmartBypassPulseReason::None,
                   "pulse map: a non-bypassed input never pulses");

        f.bypassed = true;
        f.blank = true;
        f.url = true;
        TEST_CHECK(ClassifySmartBypassPulse(f) == SmartBypassPulseReason::None,
                   "pulse map: blank input never pulses even when bypassed");

        f.blank = false;
        f.url = true;
        TEST_CHECK(ClassifySmartBypassPulse(f) == SmartBypassPulseReason::LinkOrNumber,
                   "pulse map: a URL bypass is LinkOrNumber");

        f.url = false;
        f.has_linguistic_content = false;
        TEST_CHECK(ClassifySmartBypassPulse(f) == SmartBypassPulseReason::LinkOrNumber,
                   "pulse map: no linguistic content (digits/emoji/punctuation) is LinkOrNumber");

        f.has_linguistic_content = true;
        f.already_target = true;
        TEST_CHECK(ClassifySmartBypassPulse(f) == SmartBypassPulseReason::AlreadyTarget,
                   "pulse map: an already-target bypass is AlreadyTarget");

        f.already_target = false;
        f.same_pinned_pair = true;
        TEST_CHECK(ClassifySmartBypassPulse(f) == SmartBypassPulseReason::AlreadyTarget,
                   "pulse map: a pinned source==target bypass is AlreadyTarget");

        f.same_pinned_pair = false;
        TEST_CHECK(ClassifySmartBypassPulse(f) == SmartBypassPulseReason::ScriptMismatch,
                   "pulse map: any other bypass falls through to ScriptMismatch");
    }

    // ---- (b) enable switch + StringId mapping + autohide budget ------------
    TEST_CHECK(SmartBypassPulseEnabled(true, SmartBypassPulseReason::AlreadyTarget),
               "pulse map: enabled switch on + named reason => show");
    TEST_CHECK(!SmartBypassPulseEnabled(false, SmartBypassPulseReason::AlreadyTarget),
               "pulse map: enabled switch off suppresses the pulse");
    TEST_CHECK(!SmartBypassPulseEnabled(true, SmartBypassPulseReason::None),
               "pulse map: no reason => no pulse even with the switch on");
    TEST_CHECK(SmartBypassPulseStringId(SmartBypassPulseReason::AlreadyTarget) ==
                   StringId::BypassPulseAlreadyTarget,
               "pulse map: AlreadyTarget maps to StringId::BypassPulseAlreadyTarget");
    TEST_CHECK(SmartBypassPulseStringId(SmartBypassPulseReason::LinkOrNumber) ==
                   StringId::BypassPulseLinkNumber,
               "pulse map: LinkOrNumber maps to StringId::BypassPulseLinkNumber");
    TEST_CHECK(SmartBypassPulseStringId(SmartBypassPulseReason::ScriptMismatch) ==
                   StringId::BypassPulseScriptMismatch,
               "pulse map: ScriptMismatch maps to StringId::BypassPulseScriptMismatch");
    TEST_CHECK(SmartBypassPulseStringId(SmartBypassPulseReason::None) ==
                   StringId::TooltipNoSelection,
               "pulse map: None falls back to the pre-v0.10.14 generic notice id");
    // Volatile so the runtime TEST_CHECK is a genuine comparison (C4127-proof).
    volatile DWORD pulse_autohide_ms = kSmartBypassPulseAutohideMs;
    TEST_CHECK(pulse_autohide_ms == 1200,
               "pulse map: the pulse autohide budget is the blueprint's 1.2 s");

    // ---- (c) runtime classifier over the real ShouldTranslate facts ---------
    TEST_CHECK(ClassifySmartBypassPulseForText(L"\uC548\uB155\uD558\uC138\uC694" /*안녕하세요*/,
                                               "Korean", "Auto Detect") ==
                   SmartBypassPulseReason::AlreadyTarget,
               "pulse map: Korean text under a Korean target => AlreadyTarget");
    TEST_CHECK(ClassifySmartBypassPulseForText(L"https://example.com", "English",
                                               "Auto Detect") ==
                   SmartBypassPulseReason::LinkOrNumber,
               "pulse map: a bare URL => LinkOrNumber");
    TEST_CHECK(ClassifySmartBypassPulseForText(L"12345 !!!", "English", "Auto Detect") ==
                   SmartBypassPulseReason::LinkOrNumber,
               "pulse map: digits + punctuation only => LinkOrNumber");
    TEST_CHECK(ClassifySmartBypassPulseForText(L"Hello world, how are you today?", "Korean",
                                               "Auto Detect") ==
                   SmartBypassPulseReason::None,
               "pulse map: real translatable text never pulses");
    TEST_CHECK(ClassifySmartBypassPulseForText(L"   ", "Korean", "Auto Detect") ==
                   SmartBypassPulseReason::None,
               "pulse map: whitespace-only input never pulses");

    // ---- (d) KO/EN authored strings ----------------------------------------
    const UiLocale initial = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::English);
    TEST_CHECK(I18n::Get(StringId::BypassPulseAlreadyTarget) ==
                   L"Already in the target language",
               "pulse map: English AlreadyTarget copy");
    TEST_CHECK(I18n::Get(StringId::BypassPulseLinkNumber) == L"Link or number skipped",
               "pulse map: English LinkOrNumber copy");
    TEST_CHECK(I18n::Get(StringId::BypassPulseScriptMismatch) == L"Script mismatch",
               "pulse map: English ScriptMismatch copy");
    I18n::SetLocale(UiLocale::Korean);
    TEST_CHECK(I18n::Get(StringId::BypassPulseAlreadyTarget) ==
                   L"\uC774\uBBF8 \uB3C4\uCC29\uC5B4\uB85C \uC785\uB825\uB428",
               "pulse map: Korean AlreadyTarget copy");
    TEST_CHECK(I18n::Get(StringId::BypassPulseLinkNumber) ==
                   L"\uB9C1\uD06C\u00B7\uC22B\uC790 \uAC74\uB108\uB700",
               "pulse map: Korean LinkOrNumber copy");
    TEST_CHECK(I18n::Get(StringId::BypassPulseScriptMismatch) ==
                   L"\uBB38\uC790 \uBD88\uC77C\uCE58",
               "pulse map: Korean ScriptMismatch copy");
    I18n::SetLocale(initial);

    // ---- (e) additive config key `smart_bypass_pulse` (default true) --------
    // 261226_0001 review remediation (P1-3): REAL serialize -> deserialize
    // round trips for BOTH values (ToJsonString -> FromJsonString on a fresh
    // AppConfig), asserting the member AND the Snapshot field, plus the
    // absent-key default. The old "fake" string-search checks are gone.
    {
        AppConfig cfg;
        TEST_CHECK(cfg.smart_bypass_pulse && cfg.GetSnapshot().smart_bypass_pulse,
                   "pulse config: default smart_bypass_pulse is true (member + snapshot)");
        for (const bool value : { false, true }) {
            AppConfig writer;
            writer.SetSmartBypassPulse(value);
            TEST_CHECK(writer.smart_bypass_pulse == value &&
                           writer.GetSnapshot().smart_bypass_pulse == value,
                       "pulse config: locked SetSmartBypassPulse reaches member + snapshot");
            const std::string json = writer.ToJsonString();
            AppConfig reader;
            if (value) {
                // Prove the round trip is not reading a default: flip the
                // reader to the opposite value through the locked verb first.
                reader.SetSmartBypassPulse(false);
            }
            TEST_CHECK(reader.FromJsonString(json),
                       "pulse config: ToJsonString output parses back");
            TEST_CHECK(reader.smart_bypass_pulse == value &&
                           reader.GetSnapshot().smart_bypass_pulse == value,
                       "pulse config: round trip preserves smart_bypass_pulse (member + snapshot)");
        }
        AppConfig absent;
        TEST_CHECK(absent.FromJsonString("{}"), "pulse config: empty JSON parses");
        TEST_CHECK(absent.smart_bypass_pulse && absent.GetSnapshot().smart_bypass_pulse,
                   "pulse config: absent key keeps the compile-time default true");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Unit C Smart-Bypass pulse trigger map passed." << std::endl;
    } else {
        std::cout << "[FAIL] Unit C Smart-Bypass pulse trigger map: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestTooltipProvenanceChipAndBilingualCopy() {
    std::cout << "[RUN] Testing Unit C tooltip provenance chip + bilingual copy..." << std::endl;
    const int failures_before = g_failed_count;

    // ---- (a) short model label ---------------------------------------------
    TEST_CHECK(ShortTooltipModelLabel(L"Hy-MT3-1.8B-Q8_0") == L"Hy-MT3",
               "chip: the Hy-MT3 stem collapses to its brand token");
    TEST_CHECK(ShortTooltipModelLabel(L"  Hy-MT2-1.8B-Q8_0 ") == L"Hy-MT2",
               "chip: the Hy-MT2 stem collapses to its brand token after trim");
    TEST_CHECK(ShortTooltipModelLabel(L"my-model.gguf") == L"my-model.gguf",
               "chip: a short user GGUF stem is kept verbatim");
    TEST_CHECK(ShortTooltipModelLabel(L"a-very-long-custom-model-name-v2.gguf") ==
                   L"a-very-long-cust\u2026",
               "chip: a long stem is capped at 16 chars plus an ellipsis");

    // ---- (b) chip text builder ---------------------------------------------
    {
        TooltipProvenance p;
        TEST_CHECK(BuildTooltipProvenanceChip(p, L"\uB85C\uCEEC").empty(),
                   "chip: absent provenance renders no chip");

        p.present = true;
        p.kind = TooltipEngineKind::Local;
        p.model = L"Hy-MT3-1.8B-Q8_0";
        p.latency_ms = 180;
        TEST_CHECK(BuildTooltipProvenanceChip(p, L"\uB85C\uCEEC") ==
                       L"Hy-MT3 \u00B7 \uB85C\uCEEC 180 ms",
                   "chip: local KO chip is 'Hy-MT3 · 로컬 180 ms'");
        TEST_CHECK(BuildTooltipProvenanceChip(p, L"Local") == L"Hy-MT3 \u00B7 Local 180 ms",
                   "chip: local EN chip is 'Hy-MT3 · Local 180 ms'");
        p.latency_ms = 0;
        TEST_CHECK(BuildTooltipProvenanceChip(p, L"Local") == L"Hy-MT3 \u00B7 Local",
                   "chip: unmeasured latency omits the ms suffix");
        p.model.clear();
        TEST_CHECK(BuildTooltipProvenanceChip(p, L"Local") == L"Local",
                   "chip: an empty local stem still names the local route");

        p.kind = TooltipEngineKind::UserGguf;
        p.model = L"my-model.gguf";
        p.latency_ms = 42;
        TEST_CHECK(BuildTooltipProvenanceChip(p, L"Local") ==
                       L"my-model.gguf \u00B7 Local 42 ms",
               "chip: a user GGUF stem keeps the local tag + latency");

        p.kind = TooltipEngineKind::Google;
        p.model = L"ignored";
        p.latency_ms = 99;
        TEST_CHECK(BuildTooltipProvenanceChip(p, L"Local") == L"Google",
                   "chip: Google is the bare brand token (blueprint form)");

        p.kind = TooltipEngineKind::OpenAi;
        p.model = L"gpt-4o-mini";
        TEST_CHECK(BuildTooltipProvenanceChip(p, L"Local") == L"OpenAI \u00B7 gpt-4o-mini",
                   "chip: OpenAI chip carries the model id");
        p.model.clear();
        TEST_CHECK(BuildTooltipProvenanceChip(p, L"Local") == L"OpenAI",
                   "chip: OpenAI without a model id stays the bare brand token");
    }

    // ---- (c) bilingual copy text -------------------------------------------
    TEST_CHECK(BuildBilingualCopyText(L"\uC548\uB155", L"Hello") ==
                   L"\uC548\uB155\nHello",
               "bilingual copy: Original\\nTranslation");
    TEST_CHECK(BuildBilingualCopyText(L"", L"Hello") == L"Hello",
               "bilingual copy: an empty original degrades to the translation alone");

    // ---- (c2) footer-tag fit (review remediation P2-7) ---------------------
    // The script-aware estimator: Hangul/CJK code points cost ~11 DIP at 11pt
    // (the Latin budget is 6.1), and the fit rule is "skip whole, never clip
    // mid-text".
    {
        const float latin = EstimateTooltipFooterTagWidthDip(L"Google");
        TEST_CHECK(latin > 6.1f * 5.5f && latin < 6.1f * 6.5f,
                   "footer tag: Latin text uses the 6.1 DIP/char budget");
        const float hangul = EstimateTooltipFooterTagWidthDip(L"\uB85C\uCEEC");
        TEST_CHECK(hangul > 10.9f * 2.0f && hangul < 11.1f * 2.0f,
                   "footer tag: Hangul glyphs use the 11.0 DIP/char budget");
        const float mixed = EstimateTooltipFooterTagWidthDip(L"Hy-MT3 \u00B7 \uB85C\uCEEC 180 ms");
        const float mixed_expected = hangul + 6.1f * 16.0f; // 16 Latin chars + 2 Hangul
        TEST_CHECK(mixed > mixed_expected - 0.05f && mixed < mixed_expected + 0.05f,
                   "footer tag: mixed chip counts Latin + wide runs together");
        TEST_CHECK(IsTooltipFooterTagWideCodePoint(0xAC00) &&
                       IsTooltipFooterTagWideCodePoint(0x4E00) &&
                       !IsTooltipFooterTagWideCodePoint('A'),
                   "footer tag: wide-code-point classifier covers Hangul + CJK");
        TEST_CHECK(TooltipFooterTagFits(100.0f, 100.0f) &&
                       TooltipFooterTagFits(99.0f, 100.0f) &&
                       !TooltipFooterTagFits(100.1f, 100.0f) &&
                       !TooltipFooterTagFits(10.0f, 0.0f),
                   "footer tag: fits rule is width <= slot, positive slot only");
        // A KO chip at 11 DIP/char must NOT sneak under a slot that a flat
        // 6.1 DIP/char budget would have let through: 8 Hangul glyphs = 88 DIP.
        TEST_CHECK(!TooltipFooterTagFits(EstimateTooltipFooterTagWidthDip(L"\uB85C\uCEEC\uB85C\uCEEC\uB85C\uCEEC\uB85C\uCEEC"),
                                         72.0f),
                   "footer tag: KO chip wider than the slot is rejected (no mid-text clip)");
    }

    // ---- (d) KO/EN authored strings ----------------------------------------
    const UiLocale initial = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::English);
    TEST_CHECK(I18n::Get(StringId::TooltipChipLocal) == L"Local",
               "chip: English local tag");
    TEST_CHECK(I18n::Get(StringId::TooltipBilingualCopyHint) ==
                   L"Shift+click: copy original + translation",
               "chip: English Shift+click bilingual hint");
    I18n::SetLocale(UiLocale::Korean);
    TEST_CHECK(I18n::Get(StringId::TooltipChipLocal) == L"\uB85C\uCEEC",
               "chip: Korean local tag");
    TEST_CHECK(I18n::Get(StringId::TooltipBilingualCopyHint) ==
                   L"Shift+\uD074\uB9AD: \uC6D0\uBB38+\uBC88\uC5ED \uBCF5\uC0AC",
               "chip: Korean Shift+click bilingual hint");
    I18n::SetLocale(initial);

    // ---- (e) structural pins (payload + call-site wiring) -------------------
    std::string tooltip_hpp, tooltip_cpp, main_src;
    if (ReadRepoSrc(L"src\\ui\\tooltip.hpp", tooltip_hpp) &&
        ReadRepoSrc(L"src\\ui\\tooltip.cpp", tooltip_cpp) &&
        ReadRepoSrc(L"src\\main.cpp", main_src)) {
        TEST_CHECK(tooltip_hpp.find("struct TooltipProvenance") != std::string::npos &&
                       tooltip_hpp.find("BuildTooltipProvenanceChip") != std::string::npos,
                   "chip: tooltip.hpp declares TooltipProvenance + the chip builder");
        TEST_CHECK(tooltip_cpp.find("BuildTooltipProvenanceChip(provenance_") !=
                       std::string::npos,
                   "chip: Render draws the chip from provenance_");
        TEST_CHECK(tooltip_cpp.find("BuildBilingualCopyText(source_text_, translated_text_)") !=
                       std::string::npos,
                   "chip: CopyToClipboard uses BuildBilingualCopyText for the bilingual arm");
        TEST_CHECK(tooltip_cpp.find("GetAsyncKeyState(VK_SHIFT)") != std::string::npos,
                   "chip: the Copy click handler detects Shift via GetAsyncKeyState");
        TEST_CHECK(main_src.find("BuildTooltipProvenanceFor(drag_latency_ms)") !=
                       std::string::npos &&
                       main_src.find("BuildTooltipProvenanceFor(rt_latency_ms)") !=
                           std::string::npos &&
                       main_src.find("BuildTooltipProvenanceFor(dbl_latency_ms)") !=
                           std::string::npos,
                   "chip: all three card producers pass a latency-stamped provenance");
        // 261226_0001 review remediation (P2-7): the tag width is MEASURED by
        // MeasureFooterTagWidthDip (DirectWrite when alive, script-aware
        // estimator otherwise) and cached per tag text — Render itself shapes
        // zero labels (the C1/C2 steady-state pin) and gates on
        // TooltipFooterTagFits (skip whole, never clip).
        TEST_CHECK(tooltip_hpp.find("float MeasureFooterTagWidthDip(const std::wstring& text) const;") !=
                       std::string::npos &&
                       tooltip_hpp.find("footer_tag_measured_key_") != std::string::npos,
                   "chip: tooltip.hpp declares the cached footer-tag measurement");
        TEST_CHECK(tooltip_cpp.find("float TooltipWindow::MeasureFooterTagWidthDip(") !=
                       std::string::npos &&
                       tooltip_cpp.find("MeasureFooterTagWidthDip(tag_text)") != std::string::npos &&
                       tooltip_cpp.find("TooltipFooterTagFits(measured_width, tag_width)") !=
                           std::string::npos &&
                       tooltip_hpp.find("EstimateTooltipFooterTagWidthDip") != std::string::npos,
                   "chip: the measured width is cached per tag text and fitted (skip whole, never clip)");
        // 261226_0001 review remediation (P2-8): the OpenAI chip names the
        // configured model id from the locked Snapshot; the base_url-prefixing
        // ResolveOpenAiModelDisplay is NOT used by the provenance builder.
        const std::size_t prov_pos = main_src.find("auto BuildTooltipProvenanceFor = ");
        const std::size_t prov_end = main_src.find("auto show_smart_bypass_pulse = ", prov_pos);
        TEST_CHECK(prov_pos != std::string::npos && prov_end != std::string::npos &&
                       main_src.substr(prov_pos, prov_end - prov_pos).find(
                           "ResolveOpenAiModelDisplay") == std::string::npos &&
                       main_src.substr(prov_pos, prov_end - prov_pos).find("snap.openai_model") !=
                           std::string::npos,
                   "chip: OpenAI provenance uses snap.openai_model (no base_url leak)");
    } else {
        TEST_CHECK(false, "chip: source files must be readable for the wiring pins");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Unit C tooltip provenance chip + bilingual copy passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] Unit C tooltip provenance chip + bilingual copy: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestFirstRunSandboxOneShot() {
    std::cout << "[RUN] Testing Unit C first-run sandbox one-shot policy..." << std::endl;
    const int failures_before = g_failed_count;

    // ---- (a) eligibility ---------------------------------------------------
    TEST_CHECK(FirstRunSandboxState::ShouldShow(true, false),
               "sandbox: eligible only after this run's privacy notice, never shown");
    TEST_CHECK(!FirstRunSandboxState::ShouldShow(false, false),
               "sandbox: a run without the first-run privacy notice never shows it");
    TEST_CHECK(!FirstRunSandboxState::ShouldShow(true, true),
               "sandbox: the persisted sandbox_shown record suppresses it");
    TEST_CHECK(!FirstRunSandboxState::ShouldShow(false, true),
               "sandbox: both conditions false => never shows");

    // ---- (b) one-shot process latch ----------------------------------------
    {
        FirstRunSandboxState s;
        TEST_CHECK(!s.BeginShow(false, false),
                   "sandbox: ineligible BeginShow returns false");
        TEST_CHECK(!s.shown_once && !s.visible,
                   "sandbox: an ineligible attempt does not consume the latch");
        TEST_CHECK(s.BeginShow(true, false),
                   "sandbox: eligible BeginShow opens the card");
        TEST_CHECK(s.visible && s.shown_once,
                   "sandbox: visible + shown_once after BeginShow");
        TEST_CHECK(!s.BeginShow(true, false),
                   "sandbox: the one-shot latch refuses a second show in the same process");

        // Outside click / Esc / close button dismissal.
        TEST_CHECK(s.OnDismiss(), "sandbox: first dismissal closes the visible card");
        TEST_CHECK(!s.visible, "sandbox: hidden after dismissal");
        TEST_CHECK(!s.OnDismiss(), "sandbox: a second dismissal is a no-op");
        TEST_CHECK(!s.BeginShow(true, false),
                   "sandbox: never re-shows after a dismissal (shown_once latch)");
    }

    // ---- (c) first-success close semantics ---------------------------------
    {
        FirstRunSandboxState s;
        TEST_CHECK(s.BeginShow(true, false), "sandbox: BeginShow for the success path");
        TEST_CHECK(!s.OnFirstSuccess() == false,
                   "sandbox: the first success closes the card once");
        TEST_CHECK(s.succeeded && !s.visible,
                   "sandbox: succeeded + hidden after the first success");
        TEST_CHECK(!s.OnFirstSuccess(), "sandbox: a second success is a no-op");
        TEST_CHECK(!s.OnDismiss(),
                   "sandbox: a late Esc/click after success cannot re-close");
    }

    // ---- (d) a success without a visible card is a no-op --------------------
    {
        FirstRunSandboxState s;
        TEST_CHECK(!s.OnFirstSuccess(),
                   "sandbox: OnFirstSuccess on a never-shown state returns false");
        TEST_CHECK(!s.OnDismiss(), "sandbox: OnDismiss on a never-shown state returns false");
    }

    // ---- (d2) failed window creation rolls the latch back (P1-2) ------------
    {
        FirstRunSandboxState s;
        TEST_CHECK(s.BeginShow(true, false), "sandbox: BeginShow before a failed creation");
        TEST_CHECK(s.AbortShow(), "sandbox: AbortShow rolls back a pending show");
        TEST_CHECK(!s.visible && !s.shown_once && !s.succeeded,
                   "sandbox: AbortShow releases the one-shot latch and leaves no residue");
        TEST_CHECK(!s.AbortShow(), "sandbox: a second AbortShow is a no-op");
        TEST_CHECK(s.BeginShow(true, false),
                   "sandbox: after AbortShow an eligible retry may show the card again");
        TEST_CHECK(s.OnFirstSuccess(), "sandbox: success after the retry");
        TEST_CHECK(!s.AbortShow() && s.succeeded,
                   "sandbox: AbortShow is a no-op after success (the card stays closing)");
    }

    // ---- (e) additive config key `sandbox_shown` (default false) ------------
    // 261226_0001 review remediation (P1-2/P1-3): locked verb SetSandboxShown +
    // Snapshot member + REAL serialize -> deserialize round trips for BOTH
    // values.
    {
        AppConfig cfg;
        TEST_CHECK(!cfg.sandbox_shown && !cfg.GetSnapshot().sandbox_shown,
                   "sandbox config: default sandbox_shown is false (member + snapshot)");
        for (const bool value : { false, true }) {
            AppConfig writer;
            writer.SetSandboxShown(value);
            TEST_CHECK(writer.sandbox_shown == value &&
                           writer.GetSnapshot().sandbox_shown == value,
                       "sandbox config: locked SetSandboxShown reaches member + snapshot");
            const std::string json = writer.ToJsonString();
            AppConfig reader;
            if (value) {
                reader.SetSandboxShown(false); // non-default proof
            }
            TEST_CHECK(reader.FromJsonString(json),
                       "sandbox config: ToJsonString output parses back");
            TEST_CHECK(reader.sandbox_shown == value &&
                           reader.GetSnapshot().sandbox_shown == value,
                       "sandbox config: round trip preserves sandbox_shown (member + snapshot)");
        }
        AppConfig absent;
        TEST_CHECK(absent.FromJsonString("{}"), "sandbox config: empty JSON parses");
        TEST_CHECK(!absent.sandbox_shown && !absent.GetSnapshot().sandbox_shown,
                   "sandbox config: absent key keeps the compile-time default false");
    }

    // ---- (f) KO/EN authored strings ----------------------------------------
    const UiLocale initial = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::English);
    TEST_CHECK(I18n::Get(StringId::SandboxTitle) == L"Try it here",
               "sandbox: English title");
    TEST_CHECK(I18n::Get(StringId::SandboxPlaceholder) == L"Type Korean here and press Enter",
               "sandbox: English prompt");
    I18n::SetLocale(UiLocale::Korean);
    TEST_CHECK(I18n::Get(StringId::SandboxTitle) ==
                   L"\uC5EC\uAE30\uC5D0\uC11C \uBC14\uB85C \uCCB4\uD5D8\uD574 \uBCF4\uC138\uC694",
               "sandbox: Korean title");
    TEST_CHECK(I18n::Get(StringId::SandboxPlaceholder) ==
                   L"\uC5EC\uAE30\uC5D0 \uD55C\uAD6D\uC5B4\uB97C \uC785\uB825\uD558\uACE0 Enter\uB97C "
                   L"\uB20C\uB7EC\uBCF4\uC138\uC694",
               "sandbox: Korean prompt matches the blueprint verbatim");
    I18n::SetLocale(initial);

    // ---- (g) main.cpp wiring pins ------------------------------------------
    std::string main_src;
    if (ReadRepoSrc(L"src\\main.cpp", main_src)) {
        TEST_CHECK(main_src.find("FirstRunSandboxState::ShouldShow(privacy_notice_fired_this_run") !=
                       std::string::npos,
                   "sandbox wiring: eligibility is checked against the privacy-notice run");
        // P1-2: create-then-persist through the locked verb; the raw member
        // write is gone.
        const std::size_t create_call =
            main_src.find("emebalachat::CreateFirstRunSandboxWindow(");
        const std::size_t persist_call =
            main_src.find("config.SetSandboxShown(true);", create_call);
        TEST_CHECK(main_src.find("config.sandbox_shown = true") == std::string::npos &&
                       main_src.find("config.sandbox_shown =") == std::string::npos,
                   "sandbox wiring: no raw config.sandbox_shown write remains (locked verb only)");
        TEST_CHECK(create_call != std::string::npos && persist_call != std::string::npos &&
                       persist_call > create_call &&
                       main_src.find("AbortShow()", create_call) != std::string::npos,
                   "sandbox wiring: sandbox_shown is persisted only AFTER the window was created; failure rolls back");
        TEST_CHECK(main_src.find("kFirstRunSandboxSuccessMsg") != std::string::npos &&
                       main_src.find("kMsgFirstRunSandboxSuccess") != std::string::npos &&
                       main_src.find("kMsgFirstRunSandboxClose") != std::string::npos,
                   "sandbox wiring: cross-thread close/success go through controller messages (P2-6)");
        TEST_CHECK(main_src.find("RequestFirstRunSandboxClose()") != std::string::npos &&
                       main_src.find("FirstRunSandboxOwnsPoint(pt)") != std::string::npos,
                   "sandbox wiring: Esc / outside-click close + own-window exemption are wired");
        TEST_CHECK(main_src.find("DestroyFirstRunSandboxWindow();") != std::string::npos,
                   "sandbox wiring: shutdown tears the card down");
        // P2-4/P2-5/P3: auto-hide timer, DPI handler, dark control colors.
        TEST_CHECK(main_src.find("kFirstRunSandboxAutoHideMs = 10000") != std::string::npos &&
                       main_src.find("ResetFirstRunSandboxAutoHideTimer(") != std::string::npos,
                   "sandbox wiring: ~10 s auto-hide timer exists and is reset on interaction");
        TEST_CHECK(main_src.find("case WM_DPICHANGED:") != std::string::npos &&
                       main_src.find("LayoutFirstRunSandboxChildren(hwnd, new_dpi)") !=
                           std::string::npos,
                   "sandbox wiring: WM_DPICHANGED rescales and re-lays the children (P2-5)");
        TEST_CHECK(main_src.find("case WM_CTLCOLORSTATIC:") != std::string::npos &&
                       main_src.find("case WM_CTLCOLOREDIT:") != std::string::npos &&
                       main_src.find("g_first_run_sandbox_bg_brush") != std::string::npos,
                   "sandbox wiring: dark client surface brushes (P3)");
    } else {
        TEST_CHECK(false, "sandbox wiring: src\\main.cpp must be readable");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Unit C first-run sandbox one-shot policy passed." << std::endl;
    } else {
        std::cout << "[FAIL] Unit C first-run sandbox one-shot policy: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestOpenAiParamStripState() {
    std::cout << "[RUN] Testing Unit C OpenAI 400 parameter-strip state..." << std::endl;
    const int failures_before = g_failed_count;

    // ---- (a) first strip per identity shows once ---------------------------
    {
        OpenAiParamStripState st;
        TEST_CHECK(!st.HasStrip(), "strip state: fresh state has no strip");
        TEST_CHECK(!st.ObserveStrip("gpt-4o", "work", false, false),
                   "strip state: observing no stripped parameter returns false");
        TEST_CHECK(!st.HasStrip(), "strip state: no flags recorded for an empty observation");
        TEST_CHECK(st.ObserveStrip("gpt-4o", "work", true, false),
                   "strip state: the first reasoning_effort strip surfaces the hint");
        TEST_CHECK(st.effort_stripped && !st.temperature_stripped,
                   "strip state: effort flag recorded, temperature not");
        TEST_CHECK(!st.ObserveStrip("gpt-4o", "work", true, false),
                   "strip state: a repeat strip for the same identity is suppressed");
        TEST_CHECK(!st.ObserveStrip("gpt-4o", "work", false, true),
                   "strip state: a temperature strip for the same identity stays suppressed");
        TEST_CHECK(st.temperature_stripped,
                   "strip state: the suppressed temperature strip is still recorded");
    }

    // ---- (b) profile change resets suppression -----------------------------
    {
        OpenAiParamStripState st;
        TEST_CHECK(st.ObserveStrip("gpt-4o", "work", true, false),
                   "strip state: first strip under profile work surfaces");
        st.OnIdentityChanged("gpt-4o", "personal");
        TEST_CHECK(!st.HasStrip() && !st.hint_shown,
                   "strip state: a profile change clears the recorded strip + suppression");
        TEST_CHECK(st.ObserveStrip("gpt-4o", "personal", false, true),
                   "strip state: the first strip under the new profile surfaces again");
    }

    // ---- (c) model change resets suppression -------------------------------
    {
        OpenAiParamStripState st;
        TEST_CHECK(st.ObserveStrip("gpt-4o", "work", true, false),
                   "strip state: first strip under gpt-4o surfaces");
        st.OnIdentityChanged("gpt-4.1-mini", "work");
        TEST_CHECK(!st.HasStrip() && !st.hint_shown,
                   "strip state: a model change clears the recorded strip + suppression");
        TEST_CHECK(st.ObserveStrip("gpt-4.1-mini", "work", true, true),
                   "strip state: the first strip under the new model surfaces again");
        TEST_CHECK(st.effort_stripped && st.temperature_stripped,
                   "strip state: both flags recorded");
        // Same identity again: OnIdentityChanged is a no-op, suppression stays.
        st.OnIdentityChanged("gpt-4.1-mini", "work");
        TEST_CHECK(st.hint_shown && !st.ObserveStrip("gpt-4.1-mini", "work", true, false),
                   "strip state: a same-identity change keeps the suppression");
        // Direct observation of a different identity resets implicitly.
        TEST_CHECK(st.ObserveStrip("other-model", "", false, true),
                   "strip state: ObserveStrip for a new identity resets and surfaces");
    }

    // ---- (d) Reset ---------------------------------------------------------
    {
        OpenAiParamStripState st;
        st.ObserveStrip("gpt-4o", "work", true, false);
        st.Reset();
        TEST_CHECK(!st.HasStrip() && !st.hint_shown && st.identity.empty(),
                   "strip state: Reset clears identity, flags and suppression");
        TEST_CHECK(st.ObserveStrip("gpt-4o", "work", true, false),
                   "strip state: after Reset the next strip surfaces again");
    }

    // ---- (e) KO/EN authored string -----------------------------------------
    const UiLocale initial = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::English);
    TEST_CHECK(I18n::Get(StringId::OpenAiParamStrippedHint) ==
                   L"Some parameters were excluded for this model",
               "strip state: English hint copy");
    I18n::SetLocale(UiLocale::Korean);
    TEST_CHECK(I18n::Get(StringId::OpenAiParamStrippedHint) ==
                   L"\uC77C\uBD80 \uB9E4\uAC1C\uBCC0\uC218\uAC00 \uC774 \uBAA8\uB378\uC5D0\uC11C "
                   L"\uC81C\uC678\uB418\uC5C8\uC2B5\uB2C8\uB2E4",
               "strip state: Korean hint copy");
    I18n::SetLocale(initial);

    // ---- (f) main.cpp reset wiring + surface pin ---------------------------
    // 261226_0001 review remediation (P1-1/P2-9): the real observer wrapper is
    // registered once (SetOpenAiParamStripObserver), only enqueues the event
    // for the GUI thread (EnqueueOpenAiParamStripEventForGui → controller
    // kMsgOpenAiParamStrip → DrainOpenAiParamStripOnGuiThread → ObserveStrip),
    // and is cleared at shutdown (SetOpenAiParamStripObserver(nullptr)).
    std::string main_src, tooltip_hpp;
    if (ReadRepoSrc(L"src\\main.cpp", main_src) &&
        ReadRepoSrc(L"src\\ui\\tooltip.hpp", tooltip_hpp)) {
        TEST_CHECK(main_src.find("SyncOpenAiStripIdentity(config);") != std::string::npos &&
                       main_src.find("SyncOpenAiStripIdentity(cfg);") != std::string::npos,
                   "strip state: every SetOpenAiConfig publish resets the identity");
        TEST_CHECK(main_src.find("struct OpenAiParamStripState") == std::string::npos &&
                       tooltip_hpp.find("struct OpenAiParamStripState") != std::string::npos,
                   "strip state: the state machine lives in tooltip.hpp");
        TEST_CHECK(main_src.find("EnqueueOpenAiParamStripEventForGui(config, model, effort,") !=
                       std::string::npos,
                   "strip state: the registered observer only enqueues for the GUI thread");
        TEST_CHECK(main_src.find("DrainOpenAiParamStripOnGuiThread();") != std::string::npos &&
                       main_src.find("kMsgOpenAiParamStrip") != std::string::npos,
                   "strip state: ObserveStrip runs on the GUI thread via the controller drain");
        TEST_CHECK(main_src.find("g_openai_param_strip.ObserveStrip(") != std::string::npos,
                   "strip state: the GUI-thread drain calls ObserveStrip");
        // No worker-thread ObserveStrip: the only ObserveStrip call in main.cpp
        // sits inside DrainOpenAiParamStripOnGuiThread.
        const std::size_t observe_pos = main_src.find("g_openai_param_strip.ObserveStrip(");
        const std::size_t drain_pos = main_src.find("void DrainOpenAiParamStripOnGuiThread()");
        TEST_CHECK(observe_pos != std::string::npos && drain_pos != std::string::npos &&
                       observe_pos > drain_pos &&
                       main_src.find("g_openai_param_strip.ObserveStrip(", observe_pos + 1) ==
                           std::string::npos,
                   "strip state: exactly one ObserveStrip call site, inside the GUI-thread drain");
    } else {
        TEST_CHECK(false, "strip state: source files must be readable");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Unit C OpenAI 400 parameter-strip state passed." << std::endl;
    } else {
        std::cout << "[FAIL] Unit C OpenAI 400 parameter-strip state: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestUnitCPolishI18nSentinelPins() {
    std::cout << "[RUN] Testing Unit C i18n sentinel pins (EnumCount 361)..." << std::endl;
    const int failures_before = g_failed_count;

    volatile int enum_count = static_cast<int>(StringId::EnumCount);
    volatile int close_btn = static_cast<int>(StringId::SystemPromptCloseBtn);
    volatile int pulse_target = static_cast<int>(StringId::BypassPulseAlreadyTarget);
    volatile int pulse_link = static_cast<int>(StringId::BypassPulseLinkNumber);
    volatile int pulse_script = static_cast<int>(StringId::BypassPulseScriptMismatch);
    volatile int chip_local = static_cast<int>(StringId::TooltipChipLocal);
    volatile int copy_hint = static_cast<int>(StringId::TooltipBilingualCopyHint);
    volatile int sandbox_title = static_cast<int>(StringId::SandboxTitle);
    volatile int sandbox_prompt = static_cast<int>(StringId::SandboxPlaceholder);
    volatile int strip_hint = static_cast<int>(StringId::OpenAiParamStrippedHint);
    volatile int hub_features = static_cast<int>(StringId::HubTabFeatures);
    volatile int hub_account = static_cast<int>(StringId::HubTabAccount);
    volatile int tray_auto = static_cast<int>(StringId::TrayEngineAuto);
    volatile int no_match = static_cast<int>(StringId::LanguageSearchNoMatch);

    volatile int explain_first = static_cast<int>(StringId::SettingsExplainOnDrag);
    volatile int explain_last = static_cast<int>(StringId::ExplainModeContext);
    // 261230: EnumCount is 493 after the five 261230 tail ids + the two
    // prompt-reference ids.
    TEST_CHECK(enum_count == 493,
               "Unit C i18n: StringId::EnumCount is 493 (435 + the 2 FIX-1 F1 "
               "supporter-notice ids + the later Wave 2/3/5B/261229/261230 tail ids)");
    TEST_CHECK(pulse_target == close_btn + 1 && pulse_link == pulse_target + 1 &&
                   pulse_script == pulse_link + 1 && chip_local == pulse_script + 1 &&
                   copy_hint == chip_local + 1 && sandbox_title == copy_hint + 1 &&
                   sandbox_prompt == sandbox_title + 1 && strip_hint == sandbox_prompt + 1 &&
                   strip_hint + 1 == hub_features &&
                   hub_features + 1 == hub_account && hub_account + 1 == tray_auto &&
                   tray_auto + 1 == explain_first && explain_last == explain_first + 23 &&
                   explain_last + 1 == static_cast<int>(StringId::AccountAuthDisabled) &&
                   static_cast<int>(StringId::AuthResetSentExpiry) + 1 == static_cast<int>(StringId::TelemetryConsentTitle) &&
                   static_cast<int>(StringId::TelemetryPreviewTitle) == static_cast<int>(StringId::TelemetryConsentTitle) + 16 &&
                   static_cast<int>(StringId::TelemetryPreviewTitle) + 1 == static_cast<int>(StringId::SupporterNoticeTitle) &&
                   static_cast<int>(StringId::SupporterNoticeBody) + 1 == static_cast<int>(StringId::OpenAiSectionConnection) && static_cast<int>(StringId::OpenAiSectionConnection) + 1 == static_cast<int>(StringId::OpenAiSectionTranslateModel) && static_cast<int>(StringId::OpenAiSectionTranslateModel) + 1 == static_cast<int>(StringId::OpenAiSectionExplainModel) && static_cast<int>(StringId::OpenAiSectionExplainModel) + 1 == static_cast<int>(StringId::OpenAiExplainModelLabel) && static_cast<int>(StringId::OpenAiExplainModelLabel) + 1 == static_cast<int>(StringId::OpenAiExplainModelSameAsTranslate) && static_cast<int>(StringId::OpenAiExplainModelSameAsTranslate) + 1 == static_cast<int>(StringId::OpenAiExplainModelHint) && static_cast<int>(StringId::OpenAiExplainModelHint) + 1 == static_cast<int>(StringId::OpenAiSectionParameters) && static_cast<int>(StringId::OpenAiSectionParameters) + 49 == enum_count,
               "Unit C i18n: the 8 new ids are contiguous at the enum tail right before EnumCount");
    TEST_CHECK(enum_count - 281 == no_match,
               "Unit C i18n: the P5 sentinel moved from EnumCount - 176 to EnumCount - 281");

    // All 8 resolve non-empty in every authored locale (English trailing default).
    const auto& locales = GetSupportedUiLocales();
    const StringId new_ids[] = {
        StringId::BypassPulseAlreadyTarget, StringId::BypassPulseLinkNumber,
        StringId::BypassPulseScriptMismatch, StringId::TooltipChipLocal,
        StringId::TooltipBilingualCopyHint, StringId::SandboxTitle,
        StringId::SandboxPlaceholder, StringId::OpenAiParamStrippedHint,
    };
    const UiLocale initial = I18n::GetCurrentLocale();
    int empty_cells = 0;
    int emdash_cells = 0;
    for (const UiLocaleEntry& entry : locales) {
        I18n::SetLocale(entry.locale);
        for (StringId id : new_ids) {
            const std::wstring value = I18n::Get(id);
            if (value.empty()) ++empty_cells;
            if (value.find(L"\u2014") != std::wstring::npos) ++emdash_cells;
        }
    }
    I18n::SetLocale(initial);
    TEST_CHECK(empty_cells == 0,
               "Unit C i18n: all 8 new strings resolve non-empty in every authored locale");
    TEST_CHECK(emdash_cells == 0,
               "Unit C i18n: no new string carries an em-dash (R14-10 rule)");

    // Structural pins: the English positional table keeps the AUTO chip LAST and
    // the new tail block sits immediately before it.
    std::string i18n_cpp;
    if (ReadRepoSrc(L"src\\i18n.cpp", i18n_cpp)) {
        TEST_CHECK(i18n_cpp.find(
                       "    L\"Some parameters were excluded for this model\",\n"
                       "    L\"Features & Prompts\",\n"
                       "    L\"Account & Privacy\",\n"
                       "    L\"Auto (local first, cloud fallback)\",\n"
                       "    // 261226_0001 Wave 2 Unit E: slots 364..387, before the AUTO chip closer\n"
                       "    // (positional, same MSVC C7556 rule as every other tail block; the AUTO\n"
                       "    // chip stays this table's LAST initializer per the P9b-3 U5 tail pin).\n"
                       "    L\"Show the Explain button on the drag bar\",\n"
                       "    L\"Translate\",\n"
                       "    L\"Explain\",\n"
                       "    L\"Explain\",\n"
                       "    L\"Selected text\",\n"
                       "    L\"Generating an explanation...\",\n"
                       "    L\"Simpler\",\n"
                       "    L\"Detailed\",\n"
                       "    L\"View translation\",\n"
                       "    L\"Cancel\",\n"
                       "    L\"Explanation cancelled.\",\n"
                       "    L\"Could not create an explanation.\",\n"
                       "    L\"The current engine cannot explain text.\",\n"
                       "    L\"OpenAI-compatible settings...\",\n"
                       "    L\"Explain with {p}\",\n"
                       "    L\"This explanation depends on the host's explain_v1 support.\",\n"
                       "    L\"The input was trimmed to 4,000 characters.\",\n"
                       "    L\"There is nothing to explain.\",\n"
                       "    L\"The selected text will be sent to the configured OpenAI-compatible endpoint.\",\n"
                       "    L\"Explain sends the selected text to {p}. Continue?\",\n"
                       "    L\"The selected text may contain a secret, key, or password.\",\n"
                       "    L\"Plain\",\n"
                       "    L\"Summary\",\n"
                       "    L\"Context\",\n"
                       "    // 261226_0001 Wave 3 Unit F (T3-Auth): slots 389..417, before the AUTO\n"
                       "    // chip closer (positional, same MSVC C7556 rule as every other tail\n"
                       "    // block; the AUTO chip stays this table's LAST initializer).\n"
                       "    L\"Account sign-in is not available yet.\",\n"
                       "    L\"Signed in as {e}\",\n"
                       "    L\"Sign in / Create account…\",\n"
                       "    L\"Sign out\",\n"
                       "    L\"Edit profile or delete your account in Emebala Reader.\",\n"
                       "    L\"Emebala Account\",\n"
                       "    L\"Sign in\",\n"
                       "    L\"Create account\",\n"
                       "    L\"Forgot password?\",\n"
                       "    L\"Waiting for Google…\",\n"
                       "    L\"Email\",\n"
                       "    L\"Password\",\n"
                       "    L\"Show password\",\n"
                       "    L\"{n}/256\",\n"
                       "    L\"I am 16 or older\",\n"
                       "    L\"I accept the Terms of Service\",\n"
                       "    L\"I accept the Privacy Policy\",\n"
                       "    L\"15–256 characters (up to 1024 bytes)\",\n"
                       "    L\"Continue with Google\",\n"
                       "    L\"Continue\",\n"
                       "    L\"If the address is valid, we sent an email. Check your inbox.\",\n"
                       "    L\"Email or password is incorrect.\",\n"
                       "    L\"That email is already registered.\",\n"
                       "    L\"Too many attempts. Wait a moment and try again.\",\n"
                       "    L\"Could not reach the account service. Check your connection and try again.\",\n"
                       "    L\"Your consent is required to create the account. Please try again.\",\n"
                       "    L\"An unverified account already exists for this email. Sign in with email to verify it.\",\n"
                       "    L\"This account has been locked.\",\n"
                       "    L\"Something went wrong. Please try again.\",\n"
                       "    L\"If the address is valid, we sent a reset link. It is valid for 30 minutes.\",\n"
                       "    // 261226_0001 Wave 4a Unit G (T4a telemetry): slots 418..434, before the\n"
                       "    // AUTO chip closer (positional, same MSVC C7556 rule as every other tail\n"
                       "    // block; the AUTO chip stays this table's LAST initializer).\n"
                       "    L\"Optional anonymous usage statistics\",\n"
                       "    L\"This app can optionally send one anonymous usage summary once per UTC day. It is off by default, and nothing is sent unless you enable it.\\n\"\n"
                       "    L\"\\n\"\n"
                       "    L\"The summary contains only app version, OS family (Win10/11), engine mode, provider class, official model or GGUF size tier, GPU mode, and UTC date. It never includes translation text or personal information.\\n\"\n"
                       "    L\"\\n\"\n"
                       "    L\"Why this data is collected:\\n\"\n"
                       "    L\"- We prioritize fixes and prompt tuning for the engines and model families people actually use.\\n\"\n"
                       "    L\"- We improve GPU/CPU acceleration heuristics for real-world hardware.\\n\"\n"
                       "    L\"\\n\"\n"
                       "    L\"What is never collected or stored:\\n\"\n"
                       "    L\"- Typed or translated text, clipboard content, window titles, prompts, or presets\\n\"\n"
                       "    L\"- API keys, personal .gguf filenames/paths, private server URLs, or custom model names\\n\"\n"
                       "    L\"- Name, email, Emebala account ID, device ID, or language pairs\\n\"\n"
                       "    L\"- Your IP address is never logged, hashed, or stored (used transiently by Cloudflare only for HTTPS delivery and rate limiting)\\n\"\n"
                       "    L\"\\n\"\n"
                       "    L\"Saying no changes nothing - every feature stays 100% identical and free forever. We will not ask again unless the data schema changes, and you can inspect the exact JSON or change this anytime under Settings -> Account & Privacy.\",\n"
                       "    L\"Preview exact JSON packet\\u2026\",\n"
                       "    L\"Inspect source on GitHub\",\n"
                       "    L\"Privacy Policy\",\n"
                       "    L\"Share Anonymous Stats\",\n"
                       "    L\"Don't Share\",\n"
                       "    L\"Processor & transfer: Cloudflare, Inc. (US/global edge) \\u00B7 Timing/method: max 1 HTTPS POST per UTC day after opt-in \\u00B7 Retention: Workers Analytics Engine records an event timestamp, automatically purged after 3 months (no IP, User-Agent, or identifier stored) \\u00B7 Withdraw: choose Don't share anytime under Settings -> Account & Privacy \\u00B7 Contact: teamsunplaza@gmail.com\",\n"
                       "    L\"Sent at most once per UTC day to a separate unauthenticated endpoint - never linked to any Emebala account.\",\n"
                       "    L\"Anonymous usage stats\",\n"
                       "    L\"Share anonymous usage stats (optional \\u00B7 off by default)\",\n"
                       "    L\"Don't share\",\n"
                       "    L\"Sends only app version, OS family (Win10/11), engine mode, provider class, official model/GGUF size tier, GPU mode, and UTC date once per day; never text, keys, filenames, account IDs, or stored IPs. Processor & cross-border transfer: Cloudflare, Inc. (US/global edge). Retention: Workers Analytics Engine records an event timestamp, automatically purged after 3 months. Contact: teamsunplaza@gmail.com. Withdraw: choose Don't share anytime here; turning it off cancels an in-flight request immediately.\",\n"
                       "    L\"Preview Exact JSON\\u2026\",\n"
                       "    L\"Last sent: Never\",\n"
                       "    L\"Last sent: {d} (UTC)\",\n"
                       "    L\"Exact JSON to be sent\",\n"
                       "    // 261226_0001 FIX-1 F1 (v0.10.14): slots 435..436, before the AUTO chip\n"
                       "    // closer (positional, same MSVC C7556 rule as every other tail block; the\n"
                       "    // AUTO chip stays this table's LAST initializer).\n"
                       "    L\"Try every feature without signing up\",\n"
                       "    L\"ID: {id}\\nPW: {pw}\",\n"
                       "    // 261226_0001 F8 (v0.10.14): slots 437..443, before the AUTO chip closer\n"
                       "    // (positional, same MSVC C7556 rule as every other tail block; the AUTO\n"
                       "    // chip stays this table's LAST initializer).\n"
                       "    L\"Connection\",\n"
                       "    L\"Translate model\",\n"
                       "    L\"Explain model\",\n"
                       "    L\"Explain model\",\n"
                       "    L\"Same as the translate model\",\n"
                       "    L\"Leave empty to use the translate model. Explain only runs on this OpenAI endpoint.\",\n"
                       "    L\"Parameters\",\n"
                       "    L\"Translation prompts\",\n"
                       "    L\"Explain prompts\",\n"
                       "    L\"Choose the instruction that wins for translation. The preview shows what the active request sends.\",\n"
                       "    L\"One instruction for every drag Explain request. It replaces the built-in mode prompt when nonempty.\",\n"
                       "    L\"Resolution ladder\",\n"
                       "    L\"Sent from: {s}\",\n"
                       "    L\"Explain feature, single scope · sent with drag Explain\",\n"
                       "    L\"Sends this instruction with every Explain request.\",\n"
                       "    L\"Use the built-in mode instruction\",\n"
                       "    L\"Plain text replaces the built-in instruction entirely. {source} and {target} stay literal.\",\n"
                       "    L\"Inspect all presets\",\n"
                       "    L\"Common\",\n"
                       "    L\"OpenAI\",\n"
                       "    L\"Local\",\n"
                       "    L\"User GGUF\",\n"
                       "    L\"Profile\",\n"
                       "    L\"Common — the base instruction for every engine\",\n"
                       "    L\"OpenAI — custom instructions for OpenAI requests\",\n"
                       "    L\"Local — used for Hy-MT local translation\",\n"
                       "    L\"User GGUF — carried in the model chat template\",\n"
                       "    L\"Profile — takes priority for this OpenAI profile\",\n"
                       "    // 261226_0001 fix5b: slots for the About tutorial-rewatch row label +\n"
                       "    // hover hint (positional, ahead of the AUTO chip so it stays this\n"
                       "    // table's LAST initializer — the P9b-3 U5 tail pin).\n"
                       "    L\"Replay the interactive tutorial\",\n"
                       "    L\"A 36-second, wordless animated tour\",\n"
                       "    // 261227 5B: the About account-row caption + the hub Explain hotkey and\n"
                       "    // fallback captions (positional, ahead of the AUTO chip so it stays this\n"
                       "    // table's LAST initializer).\n"
                       "    L\"Free account · Sync\",\n"
                       "    L\"Allow OpenAI fallback\",\n"
                       "    L\"Explain selection\",\n"
                       "    // 261229_0003 B U8: the prompt provenance line, edit-as-custom, the clear\n"
                       "    // Inherit label, the image-explain set, the vision line + action and the\n"
                       "    // drag image mode (positional, ahead of the AUTO chip so it stays this\n"
                       "    // table's LAST initializer).\n"
                       "    L\"Currently sent text · source: {scope} ({mode})\",\n"
                       "    L\"Edit as Custom\",\n"
                       "    L\"Inherit (default)\",\n"
                       "    L\"Explain this image?\",\n"
                       "    L\"The image is sent only on confirm and is never logged; later images to the same provider are sent without asking again.\",\n"
                       "    L\"Explain image\",\n"
                       "    L\"(image)\",\n"
                       "    L\"Image explanations need a vision-capable model\",\n"
                       "    L\"Open explain model settings\",\n"
                       "    L\"Image explain\",\n"
                       "    L\"No system prompt is sent\",\n"
                       "    L\"Screen region image explanation\\n\"\n"
                       "    L\"Send the selected screen region image to the explain model. Continue?\",\n"
                       "    L\"Manage account page…\",\n"
                       "    L\"Could not open the account page. Please try again in a moment.\",\n"
                       "    L\"Sign in to use this feature.\",\n"
                       "    L\"To use every feature without an account, type the shared support account (ID/PW) shown in the sign-in window.\",\n"
                       "    L\"Could not verify vision support\",\n"
                       "    L\"Could not confirm whether this model supports vision (images). \"\n"
                       "    L\"Trust this model as a vision model and send the image?\",\n"
                       "    L\"Trust as vision model\",\n"
                       "    L\"This engine has no system-role slot. A saved custom instruction is sent as part of the user message, before the official instruction below; hosts older than the custom_prompt_v1 capability ignore it.\",\n"
                       "    L\"<text to translate>\",\n"
                       "    L\"Image translate\",\n"
                       "    L\"Auto - local for supported languages, cloud for the rest\",\n};") !=
                       std::string::npos,
                   "Unit C i18n: the English positional tail carries the new block before the AUTO chip");
        TEST_CHECK(i18n_cpp.find("case StringId::OpenAiParamStrippedHint: return s.openai_param_stripped_hint;") !=
                       std::string::npos &&
                       i18n_cpp.find("case StringId::BypassPulseAlreadyTarget: return s.bypass_pulse_already_target;") !=
                           std::string::npos,
                   "Unit C i18n: the Get() switch maps the new ids");
    } else {
        TEST_CHECK(false, "Unit C i18n: src\\i18n.cpp must be readable");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Unit C i18n sentinel pins (EnumCount 361) passed." << std::endl;
    } else {
        std::cout << "[FAIL] Unit C i18n sentinel pins (EnumCount 361): "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// 261226_0001 Wave 0.2 follow-up (Unit C wire): the two event seams the
// t0-polish report left blocked by its write set -
//   1. the typing-path Smart-Bypass pulse callback (worker.hpp / worker.cpp),
//   2. the OpenAI HTTP-400 parameter-strip observer (openai_compatible_client).
// Both are tested through their PRODUCTION definitions (TypingBypassPulseReason,
// ClassifyOpenAiParamStripEvent, Set/EmitOpenAiParamStripEvent) plus source
// pins that the call sites sit where the contract says they do.
void TestUnitCWireBypassPulseAndStripEvent() {
    std::cout << "[RUN] Testing Unit C wire completion (bypass pulse + strip event)..." << std::endl;
    const int failures_before = g_failed_count;

    // ---- (a) TypingBypassPulseReason truth grid over the real classifier ---
    {
        // An empty capture is never a smart bypass: the R5 / paste-window
        // notices own that surface, so the pulse seam must answer None even
        // when the text would classify as a bypass.
        TEST_CHECK(TypingBypassPulseReason(true, false, L"안녕하세요",
                                           "Korean", "Auto Detect") ==
                       SmartBypassPulseReason::None,
                   "typing pulse: an empty capture never fires (None)");
        // Translation continues: there is no skip to name.
        TEST_CHECK(TypingBypassPulseReason(false, true, L"안녕하세요",
                                           "English", "Auto Detect") ==
                       SmartBypassPulseReason::None,
                   "typing pulse: a capture that translates never fires (None)");
        // The bypass arm's whole-line decision on a URL -> LinkOrNumber.
        TEST_CHECK(TypingBypassPulseReason(false, false, L"https://example.com/page",
                                           "English", "Auto Detect") ==
                       SmartBypassPulseReason::LinkOrNumber,
                   "typing pulse: a URL bypass names LinkOrNumber");
        // The WS2 tail shape (digits only) -> LinkOrNumber.
        TEST_CHECK(TypingBypassPulseReason(false, false, L"12345 67890",
                                           "English", "Auto Detect") ==
                       SmartBypassPulseReason::LinkOrNumber,
                   "typing pulse: a digits-only bypass names LinkOrNumber");
        // Already-target text under a Korean target (the ShouldTranslate step-5
        // bypass the worker's was_smart_bypassed flag reports) -> AlreadyTarget.
        TEST_CHECK(TypingBypassPulseReason(false, false, L"안녕하세요",
                                           "Korean", "Auto Detect") ==
                       SmartBypassPulseReason::AlreadyTarget,
                   "typing pulse: already-target text names AlreadyTarget");
        // Pinned source == target (ShouldTranslate step 7) -> AlreadyTarget.
        TEST_CHECK(TypingBypassPulseReason(false, false, L"안녕하세요",
                                           "Korean", "Korean") ==
                       SmartBypassPulseReason::AlreadyTarget,
                   "typing pulse: a pinned source==target bypass names AlreadyTarget");
        // The helper never invents a reason for non-bypassed text: even with
        // both bypass flags forced, ShouldTranslate itself still answers
        // "translate" for Korean -> English, so the classifier returns None.
        // (The bypass arms above prove the naming path is live - this pins
        // that the reason comes from the TEXT, not from the flags alone.)
        TEST_CHECK(TypingBypassPulseReason(false, false, L"안녕하세요",
                                           "English", "Auto Detect") ==
                       SmartBypassPulseReason::None,
                   "typing pulse: a translatable capture answers None even with bypass flags set");
    }

    // ---- (b) worker seam source pins (the call site + registration seam) ---
    {
        std::string worker_hpp, worker_cpp;
        if (ReadRepoSrc(L"src\\worker.hpp", worker_hpp) &&
            ReadRepoSrc(L"src\\worker.cpp", worker_cpp)) {
            TEST_CHECK(worker_hpp.find("SetSmartBypassBypassedCallback") != std::string::npos,
                       "typing pulse: worker.hpp exposes the callback seam");
            TEST_CHECK(worker_hpp.find("TypingBypassPulseReason") != std::string::npos,
                       "typing pulse: worker.hpp carries the shared pure helper");
            TEST_CHECK(worker_cpp.find("smart_bypass_bypassed_cb_(pulse_reason)") !=
                           std::string::npos,
                       "typing pulse: worker.cpp fires the registered callback with the reason");
            const std::size_t arm_pos = worker_cpp.find("decision=bypass_pipeline");
            const std::size_t fire_pos = worker_cpp.find("smart_bypass_bypassed_cb_(pulse_reason)");
            TEST_CHECK(arm_pos != std::string::npos && fire_pos != std::string::npos &&
                           fire_pos > arm_pos && (fire_pos - arm_pos) < 1500,
                       "typing pulse: the fire sits inside the bypass send-through arm");
        } else {
            TEST_CHECK(false, "typing pulse: src\\worker.hpp/.cpp must be readable");
        }
    }

    // ---- (c) ClassifyOpenAiParamStripEvent grid ----------------------------
    TEST_CHECK(ClassifyOpenAiParamStripEvent(400, true, false) ==
                   OpenAiParamStripEvent::Effort,
               "strip wire: 400 with effort on the wire classifies Effort");
    TEST_CHECK(ClassifyOpenAiParamStripEvent(400, true, true) ==
                   OpenAiParamStripEvent::Effort,
               "strip wire: the effort arm takes precedence (its position in ChatCompletion)");
    TEST_CHECK(ClassifyOpenAiParamStripEvent(400, false, true) ==
                   OpenAiParamStripEvent::Temperature,
               "strip wire: 400 with temperature on the wire classifies Temperature");
    TEST_CHECK(ClassifyOpenAiParamStripEvent(400, false, false) ==
                   OpenAiParamStripEvent::None,
               "strip wire: a 400 with neither key on the wire emits nothing");
    TEST_CHECK(ClassifyOpenAiParamStripEvent(500, true, true) ==
                   OpenAiParamStripEvent::None,
               "strip wire: a non-400 retry never classifies a strip");
    TEST_CHECK(ClassifyOpenAiParamStripEvent(429, true, true) ==
                   OpenAiParamStripEvent::None,
               "strip wire: a 429 never classifies a strip");
    TEST_CHECK(ClassifyOpenAiParamStripEvent(0, true, true) ==
                   OpenAiParamStripEvent::None,
               "strip wire: a transport failure (status 0) never classifies a strip");

    // ---- (d) simulated request: exactly one event per stripped request -----
    {
        // Effort rejected on attempt 1, retry succeeds: ONE Effort event, no
        // repeat on the retry or on a later chunk of the same request (the
        // request-scoped flag turns the key off exactly like production).
        OpenAiConfig cfg{};
        cfg.model = "gpt-4o-mini";
        cfg.reasoning_effort = "low";
        OpenAiRequestRetryState st;
        int effort_events = 0;
        int temp_events = 0;
        auto simulate_attempt = [&](unsigned long status) {
            const bool with_effort = ShouldSendOpenAiReasoningEffort(st, cfg);
            const bool send_temp = ShouldSendOpenAiTemperature(st, cfg);
            const OpenAiParamStripEvent ev =
                ClassifyOpenAiParamStripEvent(status, with_effort, send_temp);
            if (ev == OpenAiParamStripEvent::Effort) ++effort_events;
            if (ev == OpenAiParamStripEvent::Temperature) ++temp_events;
            // mirror the two production arms' request-scoped flag writes
            if (status == 400 && with_effort) {
                st.effort_rejected = true;
            } else if (status == 400 && send_temp) {
                st.temperature_rejected = true;
            }
            return ev;
        };
        TEST_CHECK(simulate_attempt(400) == OpenAiParamStripEvent::Effort,
                   "strip wire: the first 400 emits the Effort event");
        TEST_CHECK(simulate_attempt(200) == OpenAiParamStripEvent::None,
                   "strip wire: the stripped retry succeeds with no second event");
        TEST_CHECK(effort_events == 1 && temp_events == 0,
                   "strip wire: exactly one event for the stripped request");
        TEST_CHECK(simulate_attempt(400) == OpenAiParamStripEvent::None &&
                       effort_events == 1,
                   "strip wire: a later chunk's 400 with the key already off emits nothing");
    }
    {
        // Temperature-only request (opt-in on, no effort spec): one Temperature
        // event; the follow-up 400 of the stripped retry classifies None.
        OpenAiConfig cfg{};
        cfg.model = "gpt-4o-mini";
        cfg.send_temperature = true;
        OpenAiRequestRetryState st;
        int temp_events = 0;
        int effort_events = 0;
        auto simulate_attempt = [&](unsigned long status) {
            const bool with_effort = ShouldSendOpenAiReasoningEffort(st, cfg);
            const bool send_temp = ShouldSendOpenAiTemperature(st, cfg);
            const OpenAiParamStripEvent ev =
                ClassifyOpenAiParamStripEvent(status, with_effort, send_temp);
            if (ev == OpenAiParamStripEvent::Effort) ++effort_events;
            if (ev == OpenAiParamStripEvent::Temperature) ++temp_events;
            if (status == 400 && with_effort) {
                st.effort_rejected = true;
            } else if (status == 400 && send_temp) {
                st.temperature_rejected = true;
            }
            return ev;
        };
        TEST_CHECK(simulate_attempt(400) == OpenAiParamStripEvent::Temperature,
                   "strip wire: a temperature 400 emits the Temperature event");
        TEST_CHECK(simulate_attempt(400) == OpenAiParamStripEvent::None,
                   "strip wire: the stripped retry's 400 emits nothing");
        TEST_CHECK(temp_events == 1 && effort_events == 0,
                   "strip wire: exactly one temperature event per stripped request");
        // A pure non-400 failure sequence with both keys on the wire: zero
        // events (the "not on non-400 retries" contract).
        OpenAiConfig fail_cfg{};
        fail_cfg.model = "gpt-4o-mini";
        fail_cfg.reasoning_effort = "low";
        fail_cfg.send_temperature = true;
        OpenAiRequestRetryState fail_st;
        int fail_events = 0;
        for (unsigned long status : {500UL, 429UL, 401UL, 0UL}) {
            const OpenAiParamStripEvent ev = ClassifyOpenAiParamStripEvent(
                status, ShouldSendOpenAiReasoningEffort(fail_st, fail_cfg),
                ShouldSendOpenAiTemperature(fail_st, fail_cfg));
            if (ev != OpenAiParamStripEvent::None) ++fail_events;
        }
        TEST_CHECK(fail_events == 0,
                   "strip wire: non-400 failures with both keys on the wire emit zero events");
    }

    // ---- (e) the registered observer path (the wiring main.cpp will add) ---
    {
        OpenAiParamStripState st;
        int call_count = 0;
        int shown = 0;
        std::string last_model;
        SetOpenAiParamStripObserver([&](const std::string& model, bool effort,
                                        bool temperature) {
            ++call_count;
            last_model = model;
            // exactly main.cpp's planned wrapper: ObserveStrip latches once
            // per identity, the hint surfaces only on true.
            if (st.ObserveStrip(model, "work", effort, temperature)) {
                ++shown;
            }
        });
        EmitOpenAiParamStripEvent("gpt-4o-mini", OpenAiParamStripEvent::Effort);
        TEST_CHECK(call_count == 1 && shown == 1 && last_model == "gpt-4o-mini",
                   "strip wire: the first strip reaches the observer and surfaces once");
        EmitOpenAiParamStripEvent("gpt-4o-mini", OpenAiParamStripEvent::Temperature);
        TEST_CHECK(call_count == 2 && shown == 1,
                   "strip wire: a second strip of the same identity stays suppressed");
        TEST_CHECK(st.effort_stripped && st.temperature_stripped,
                   "strip wire: both stripped keys are recorded by the observer path");
        // Model change: ObserveStrip's identity reset re-arms suppression
        // (SyncOpenAiStripIdentity's contract, exercised through the wire).
        EmitOpenAiParamStripEvent("other-model", OpenAiParamStripEvent::Effort);
        TEST_CHECK(call_count == 3 && shown == 2,
                   "strip wire: a model change resets suppression and surfaces again");
        // None never reaches the observer.
        EmitOpenAiParamStripEvent("other-model", OpenAiParamStripEvent::None);
        TEST_CHECK(call_count == 3, "strip wire: a None event never reaches the observer");
        // Clearing the observer leaves the emit path a safe no-op.
        SetOpenAiParamStripObserver(nullptr);
        EmitOpenAiParamStripEvent("other-model", OpenAiParamStripEvent::Effort);
        TEST_CHECK(call_count == 3,
                   "strip wire: with no observer registered the emit is a no-op");
    }

    // ---- (f) client source pins (single emission site on the attempt path) -
    {
        std::string client_cpp;
        if (ReadRepoSrc(L"src\\openai_compatible_client.cpp", client_cpp)) {
            const std::size_t emit_pos =
                client_cpp.find("ClassifyOpenAiParamStripEvent(status, with_effort, send_temp)");
            const std::size_t arm_pos = client_cpp.find("if (status == 400 && with_effort)");
            const std::size_t set_pos = client_cpp.find("SetOpenAiParamStripObserver");
            TEST_CHECK(emit_pos != std::string::npos,
                       "strip wire: ChatCompletion emits through the pure classifier");
            TEST_CHECK(arm_pos != std::string::npos && emit_pos != std::string::npos &&
                           emit_pos < arm_pos,
                       "strip wire: the single emission site sits on the attempt path ahead of both 400 arms");
            TEST_CHECK(set_pos != std::string::npos,
                       "strip wire: the client TU defines the observer registration seam");
        } else {
            TEST_CHECK(false, "strip wire: src\\openai_compatible_client.cpp must be readable");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Unit C wire completion (bypass pulse + strip event) passed." << std::endl;
    } else {
        std::cout << "[FAIL] Unit C wire completion (bypass pulse + strip event): "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// 261226_0001 Wave 0.2 Unit C review remediation (3-seat review pass):
// source pins for the two landed wrappers (typing-path bypass pulse + OpenAI
// 400 strip observer), the sandbox cross-thread hardening, the create-before-
// persist order, and the GUI-thread-confined strip state.
void TestUnitCRemediationPins() {
    std::cout << "[RUN] Testing Unit C review remediation pins..." << std::endl;
    const int failures_before = g_failed_count;
    auto count_of = [](const std::string& haystack, const std::string& needle) {
        std::size_t n = 0;
        for (std::size_t at = haystack.find(needle); at != std::string::npos;
             at = haystack.find(needle, at + needle.size())) {
            ++n;
        }
        return n;
    };

    std::string main_src, worker_hpp, client_hpp;
    if (ReadRepoSrc(L"src\\main.cpp", main_src) &&
        ReadRepoSrc(L"src\\worker.hpp", worker_hpp) &&
        ReadRepoSrc(L"src\\openai_compatible_client.hpp", client_hpp)) {
        // ---- P1-1: both wrappers registered exactly once --------------------
        TEST_CHECK(worker_hpp.find("SetSmartBypassBypassedCallback") != std::string::npos &&
                       client_hpp.find("SetOpenAiParamStripObserver") != std::string::npos,
                   "remediation: wire seams exist in worker.hpp / openai_compatible_client.hpp");
        const std::size_t bypass_reg = main_src.find("worker.SetSmartBypassBypassedCallback(");
        TEST_CHECK(bypass_reg != std::string::npos &&
                       count_of(main_src, "worker.SetSmartBypassBypassedCallback(") == 1,
                   "remediation: worker.SetSmartBypassBypassedCallback registered exactly once");
        const std::size_t strip_reg = main_src.find("emebalachat::SetOpenAiParamStripObserver(");
        TEST_CHECK(strip_reg != std::string::npos &&
                       count_of(main_src, "emebalachat::SetOpenAiParamStripObserver(") == 2 &&
                       count_of(main_src, "emebalachat::SetOpenAiParamStripObserver(nullptr);") == 1,
                   "remediation: SetOpenAiParamStripObserver registered exactly once and cleared once");
        const std::size_t worker_start = main_src.find("worker.Start();");
        const std::size_t engine_unavail = main_src.find("worker.SetEngineUnavailableCallback(");
        const std::size_t tooltip_destroy = main_src.find("tooltip.Destroy();");
        const std::size_t strip_clear =
            main_src.find("emebalachat::SetOpenAiParamStripObserver(nullptr);");
        TEST_CHECK(bypass_reg != std::string::npos && engine_unavail != std::string::npos &&
                       worker_start != std::string::npos &&
                       bypass_reg < engine_unavail && engine_unavail < worker_start,
                   "remediation: typing-pulse callback registers before worker.Start() and before "
                   "the engine-unavailable anchor (P5-F1 last-callback pin preserved)");
        TEST_CHECK(strip_reg != std::string::npos && strip_clear != std::string::npos &&
                       tooltip_destroy != std::string::npos &&
                       strip_reg < worker_start && strip_clear < tooltip_destroy,
                   "remediation: strip observer registers before worker.Start() and clears at shutdown");
        const std::size_t bypass_end = main_src.find("});", bypass_reg);
        if (bypass_reg != std::string::npos && bypass_end != std::string::npos) {
            const std::string bypass_wrapper =
                main_src.substr(bypass_reg, bypass_end - bypass_reg);
            TEST_CHECK(bypass_wrapper.find("smart_bypass_pulse") != std::string::npos &&
                           bypass_wrapper.find("SmartBypassPulseEnabled") != std::string::npos,
                       "remediation: typing-pulse wrapper gates on the smart_bypass_pulse snapshot");
            TEST_CHECK(bypass_wrapper.find("GetCursorPos") != std::string::npos &&
                           bypass_wrapper.find("pt.x + 12, pt.y + 12") != std::string::npos &&
                           bypass_wrapper.find("kSmartBypassPulseAutohideMs") != std::string::npos &&
                           bypass_wrapper.find("ShowMessageThreadSafe") != std::string::npos,
                       "remediation: typing-pulse wrapper anchors at cursor + 12 and uses the 1.2 s autohide");
        } else {
            TEST_CHECK(false, "remediation: typing-pulse wrapper body must be locatable");
        }
        // ---- P2-6: sandbox cross-thread state is atomic + marshalled --------
        TEST_CHECK(main_src.find("std::atomic<HWND> g_first_run_sandbox_hwnd_atomic{nullptr};") !=
                           std::string::npos &&
                       main_src.find("std::atomic<bool> g_first_run_sandbox_visible{false};") !=
                           std::string::npos &&
                       main_src.find("std::atomic<HWND> g_first_run_sandbox_success_target{nullptr};") !=
                           std::string::npos,
                   "remediation: sandbox hwnd/visible/success-target are atomic publications");
        TEST_CHECK(main_src.find("kMsgFirstRunSandboxClose") != std::string::npos &&
                       main_src.find("kMsgFirstRunSandboxSuccess") != std::string::npos &&
                       main_src.find("HandleFirstRunSandboxCloseOnGuiThread()") != std::string::npos &&
                       main_src.find("HandleFirstRunSandboxSuccessOnGuiThread()") != std::string::npos,
                   "remediation: hook/mouse/worker sandbox requests marshal to the GUI thread");
        // ---- P2-9: strip identity confined to the GUI thread ----------------
        const std::size_t strip_handler = main_src.find("if (msg == kMsgOpenAiParamStrip) {");
        TEST_CHECK(main_src.find("std::mutex g_pending_openai_param_strip_mu;") != std::string::npos &&
                       main_src.find("g_pending_openai_param_strip_events") != std::string::npos &&
                       strip_handler != std::string::npos &&
                       main_src.substr(strip_handler, 400)
                               .find("DrainOpenAiParamStripOnGuiThread();") != std::string::npos,
                   "remediation: strip events queue under a mutex and drain on the GUI thread");
        // ---- P2-8: no unlocked OpenAI config reads in the provenance builder -
        const std::size_t prov_pos = main_src.find("auto BuildTooltipProvenanceFor = ");
        const std::size_t prov_end = main_src.find("auto show_smart_bypass_pulse = ", prov_pos);
        TEST_CHECK(prov_pos != std::string::npos && prov_end != std::string::npos &&
                       main_src.substr(prov_pos, prov_end - prov_pos).find("config.openai") ==
                           std::string::npos &&
                       main_src.substr(prov_pos, prov_end - prov_pos).find("snap.openai_model") !=
                           std::string::npos,
                   "remediation: provenance reads only the locked Snapshot (no config.openai / base_url)");
    } else {
        TEST_CHECK(false, "remediation: source files must be readable");
    }

    // ---- config Snapshot fields for the new identity/record reads -----------
    {
        AppConfig cfg;
        const AppConfig::Snapshot snap = cfg.GetSnapshot();
        TEST_CHECK(!snap.sandbox_shown && snap.openai_model.empty() && snap.openai_profile.empty(),
                   "remediation: fresh Snapshot carries sandbox_shown=false and empty OpenAI identity");
        cfg.SetSandboxShown(true);
        OpenAiConfig openai_cfg;
        openai_cfg.model = "gpt-4o-mini";
        cfg.SetOpenAiConfig(openai_cfg);
        const AppConfig::Snapshot after = cfg.GetSnapshot();
        TEST_CHECK(after.sandbox_shown && after.openai_model == "gpt-4o-mini",
                   "remediation: Snapshot exposes sandbox_shown + openai_model under the lock");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Unit C review remediation pins passed." << std::endl;
    } else {
        std::cout << "[FAIL] Unit C review remediation pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
