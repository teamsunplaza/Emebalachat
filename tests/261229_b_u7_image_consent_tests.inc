// 261229_0003 B (U7 + U5 tails): the clipboard-image consent popover variant,
// the vision-required failure taxonomy, the mirror StringId swap, and the U5
// OpenAI-window pins (prompt-strip mode chip label, temperature read-only lock,
// themed field pair for read-only/disabled edits, the offscreen after-capture).
//
// Hermetic: the OpenAI dialog is created hidden through the production test
// seam; the capture goes through WM_PRINT (the same route as Sp3aSavePng) into
// docs/261229_0003_session_settings-ux-b/openai-after-B.png. No socket, no
// real config write, no visible window.

namespace b_u7_tests {

std::string ReadSrc(const wchar_t* rel) {
    const std::filesystem::path p = ResolveRepoFile(rel);
    if (p.empty()) return std::string();
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::string();
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

// Top-down 32bpp BGRA capture of a dialog via WM_PRINT (PRF_CLIENT|PRF_CHILDREN)
// — the Sp3aSavePng route. Returns the DIB bits and dimensions.
bool CaptureDialogBgra(HWND dlg, std::vector<BYTE>& out, int& w, int& h) {
    RECT rc{};
    if (dlg == nullptr || ::GetClientRect(dlg, &rc) == FALSE) return false;
    w = rc.right;
    h = rc.bottom;
    if (w <= 0 || h <= 0) return false;
    HDC screen = ::GetDC(nullptr);
    HDC mem = ::CreateCompatibleDC(screen);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = ::CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (dib && bits) {
        HGDIOBJ old = ::SelectObject(mem, dib);
        ::SendMessageW(dlg, WM_PRINT, reinterpret_cast<WPARAM>(mem),
                       PRF_CLIENT | PRF_ERASEBKGND | PRF_CHILDREN);
        GdiFlush();
        out.assign(static_cast<const BYTE*>(bits),
                   static_cast<const BYTE*>(bits) + static_cast<size_t>(w) * h * 4);
        ok = true;
        ::SelectObject(mem, old);
    }
    if (dib) ::DeleteObject(dib);
    ::DeleteDC(mem);
    ::ReleaseDC(nullptr, screen);
    return ok;
}

// Counts near-white pixels (min(r,g,b) >= 200) inside a child's rect mapped to
// the dialog client, over the whole rect.
int CountNearWhiteInChild(HWND dlg, const std::vector<BYTE>& bgra, int w, int h,
                          WORD id, int& total) {
    total = 0;
    HWND ctl = ::GetDlgItem(dlg, id);
    if (ctl == nullptr || bgra.empty()) return 0;
    RECT cr{};
    ::GetWindowRect(ctl, &cr);
    ::MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&cr), 2);
    const int x0 = (std::max)(0, static_cast<int>(cr.left));
    const int y0 = (std::max)(0, static_cast<int>(cr.top));
    const int x1 = (std::min)(w, static_cast<int>(cr.right));
    const int y1 = (std::min)(h, static_cast<int>(cr.bottom));
    int wh = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const BYTE* p = &bgra[(static_cast<size_t>(y) * w + x) * 4];
            ++total;
            if ((std::min)({p[0], p[1], p[2]}) >= 200) ++wh;
        }
    }
    return wh;
}

bool IsSolidBrushColor(HBRUSH b, COLORREF expect) {
    LOGBRUSH lb{};
    if (b == nullptr || ::GetObjectW(b, sizeof(lb), &lb) == 0 || lb.lbStyle != BS_SOLID) {
        return false;
    }
    return lb.lbColor == expect;
}

} // namespace b_u7_tests

void Test261229BU7ImageConsentSuite() {
    std::cout << "[RUN] Testing 261229_0003 B U7 image-consent popover + vision taxonomy..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat;
    namespace b7 = b_u7_tests;

    // ---- (1) footer plans for the two new states ---------------------------
    {
        ExplainFooterLabelWidthsDip lw{};
        lw.cancel = 22.0f;
        lw.image_confirm = 58.0f;
        lw.configure_explain_model = 118.0f;
        lw.image_explain = 60.0f;
        lw.status = 90.0f;

        const ExplainFooterPlan consent = PlanExplainPopoverFooter(
            460.0f, 336.0f, ExplainPopoverState::ImageConsent, lw);
        TEST_CHECK(consent.button_count == 2 && consent.show_status,
                   "U7 plan: ImageConsent shows Cancel + confirm + the image cluster");
        if (consent.button_count == 2) {
            TEST_CHECK(consent.buttons[0].action == ExplainFooterAction::Cancel &&
                           !consent.buttons[0].primary &&
                           consent.buttons[0].rect_dip.left_dip == 14.0f,
                       "U7 plan: ImageConsent's left button is Cancel at the 14 DIP pad");
            TEST_CHECK(consent.buttons[1].action == ExplainFooterAction::ImageConfirm &&
                           consent.buttons[1].primary && !consent.buttons[1].icon &&
                           consent.buttons[1].rect_dip.right_dip == 446.0f,
                       "U7 plan: ImageConsent's confirm is the accent CTA (primary, no "
                       "icon) ending at the right pad");
            TEST_CHECK(consent.buttons[0].rect_dip.right_dip + 7.9f <=
                           consent.buttons[1].rect_dip.left_dip,
                       "U7 plan: the two footer buttons never overlap");
        }
        // The image cluster reserves icon (16) + gap (6) before its label.
        // 261231 FIX 1: the cluster is seated min_center LEFT of the confirm
        // CTA (it used to share the CTA's exact right-aligned span and paint
        // over the button).
        TEST_CHECK(consent.status_rect_dip.right_dip <=
                       consent.buttons[1].rect_dip.left_dip - 8.0f + 0.01f &&
                       consent.spinner_rect_dip.right_dip + 6.0f ==
                           consent.status_rect_dip.left_dip &&
                       (consent.spinner_rect_dip.right_dip -
                        consent.spinner_rect_dip.left_dip) == 16.0f &&
                       consent.spinner_rect_dip.left_dip >=
                           consent.buttons[0].rect_dip.right_dip,
                   "261231 FIX 1: the ImageConsent status cluster is the 16 DIP icon slot "
                   "+ 6 DIP gap + label, seated clear of BOTH footer buttons");

        // Narrow 340: still inside the 14 DIP padding, no overlap.
        const ExplainFooterPlan consent_narrow = PlanExplainPopoverFooter(
            340.0f, 196.0f, ExplainPopoverState::ImageConsent, lw);
        TEST_CHECK(consent_narrow.button_count == 2 &&
                       consent_narrow.buttons[0].rect_dip.left_dip == 14.0f &&
                       consent_narrow.buttons[1].rect_dip.right_dip == 326.0f &&
                       consent_narrow.buttons[0].rect_dip.right_dip + 7.9f <=
                           consent_narrow.buttons[1].rect_dip.left_dip,
                   "U7 plan: ImageConsent fits the 340 DIP minimum footer");

        const ExplainFooterPlan vision = PlanExplainPopoverFooter(
            460.0f, 336.0f, ExplainPopoverState::VisionRequired, lw);
        TEST_CHECK(vision.button_count == 1 &&
                       vision.buttons[0].action ==
                           ExplainFooterAction::ConfigureExplainModel &&
                       !vision.buttons[0].primary && !vision.show_status &&
                       vision.buttons[0].rect_dip.right_dip == 446.0f,
                   "U7 plan: VisionRequired shows the single jump action "
                   "(ConfigureExplainModel) at the right pad");
        const ExplainFooterPlan vision_narrow = PlanExplainPopoverFooter(
            340.0f, 196.0f, ExplainPopoverState::VisionRequired, lw);
        TEST_CHECK(vision_narrow.button_count == 1 &&
                       vision_narrow.buttons[0].rect_dip.left_dip >= 14.0f - 0.01f &&
                       vision_narrow.buttons[0].rect_dip.right_dip <= 326.0f + 0.01f,
                   "U7 plan: VisionRequired's jump action fits the 340 DIP footer");
    }

    // ---- (2) the popover source: title, body, labels, hit targets ----------
    {
        const std::string cpp = b7::ReadSrc(L"src\\ui\\explain_popover_window.cpp");
        TEST_CHECK(!cpp.empty(), "U7 src: explain_popover_window.cpp readable");
        TEST_CHECK(cpp.find("StringId::ExplainImageOfferTitle") != std::string::npos &&
                       cpp.find("StringId::ExplainImageOfferPrivacy") != std::string::npos &&
                       cpp.find("StringId::ExplainImageConfirm") != std::string::npos &&
                       cpp.find("StringId::ExplainNeedsVisionModel") != std::string::npos &&
                       cpp.find("StringId::ExplainNeedsVisionAction") != std::string::npos,
                   "U7 src: the popover renders the landed image-explain StringIds "
                   "(offer title, privacy line, confirm, vision line, vision action)");
        TEST_CHECK(cpp.find("StringId::DragModeImageExplain") != std::string::npos &&
                       cpp.find("IconKind::Explain") != std::string::npos,
                   "U7 src: the consent card's secondary label/icon affordance is "
                   "DragModeImageExplain + the Explain icon");
        TEST_CHECK(cpp.find("callbacks_.on_confirm_image(gen, mode_, detail_)") !=
                       std::string::npos,
                   "U7 src: the confirm hit target fires on_confirm_image");
        TEST_CHECK(cpp.find("state_ == ExplainPopoverState::ImageConsent") !=
                       std::string::npos &&
                       cpp.find("state_ == ExplainPopoverState::SecretWarning ||") !=
                           std::string::npos,
                   "U7 src: the ImageConsent card's default Cancel dismisses "
                   "(DoDismiss -> on_dismissed drops the staged image)");
        const std::string hpp = b7::ReadSrc(L"src\\ui\\explain_popover_window.hpp");
        TEST_CHECK(hpp.find("ImageConsent") != std::string::npos &&
                       hpp.find("VisionRequired") != std::string::npos &&
                       hpp.find("on_confirm_image") != std::string::npos,
                   "U7 src: the popover header exposes the ImageConsent / "
                   "VisionRequired states and the on_confirm_image callback");
    }

    // ---- (3) main.cpp: consent interception before egress + taxonomy -------
    {
        const std::string src = b7::ReadSrc(L"src\\main.cpp");
        TEST_CHECK(!src.empty(), "U7 src: main.cpp readable");
        const std::size_t consent_at =
            src.find("p.state = emebalachat::ExplainPopoverState::ImageConsent;");
        const std::size_t planner_at = src.find("emebalachat::PlanExplainDispatch(policy, text);");
        const std::size_t coord_at = src.find("explain_coordinator.Run(run");
        TEST_CHECK(consent_at != std::string::npos && planner_at != std::string::npos &&
                       coord_at != std::string::npos && consent_at < planner_at &&
                       consent_at < coord_at,
                   "U7 consent: the clipboard-image consent card is posted BEFORE the "
                   "planner and the coordinator (no egress on capture)");
        const std::size_t mirror_at =
            src.find("explain_image_requires_consent =\n                job.image_requires_consent || clipboard_image_requires_consent;");
        TEST_CHECK(mirror_at != std::string::npos && mirror_at < consent_at,
                   "U7 consent: the mirror records the clipboard-origin flag before the "
                   "interception reads it");
        TEST_CHECK(src.find("if (is_image_run && !job.image_consent_confirmed &&") !=
                       std::string::npos &&
                       src.find("(clipboard_image_requires_consent || job.image_requires_consent)") !=
                           std::string::npos,
                   "U7 consent: only a clipboard-sourced image asks (file-drop images "
                   "keep the existing flow) and a confirmed job never re-asks");
        TEST_CHECK(src.find("clipboard_image_requires_consent = true;") != std::string::npos &&
                       src.find("p.state = emebalachat::ExplainPopoverState::VisionRequired;") !=
                           std::string::npos &&
                       src.find("StringId::ExplainNeedsVisionModel") != std::string::npos,
                   "U7 taxonomy: the non-vision / model-empty clipboard image routes to "
                   "VisionRequired with ExplainNeedsVisionModel");
        // The failed-vision branch no longer shows "nothing to explain".
        // 261230 (vision trust): the gate is three-way now — it resolves the
        // carried-image verdict and branches Unknown -> VisionTrust,
        // NotVision -> VisionRequired.
        const std::size_t vision_retry =
            src.find("const emebalachat::ExplainVisionVerdict carried_vision = resolve_vision();");
        TEST_CHECK(vision_retry != std::string::npos, "U7 taxonomy: the carried-image "
                   "vision gate exists");
        if (vision_retry != std::string::npos) {
            const std::string branch = src.substr(vision_retry, 2200);
            TEST_CHECK(branch.find("ExplainPopoverState::VisionRequired") != std::string::npos &&
                           branch.find("ExplainPopoverState::VisionTrust") != std::string::npos &&
                           branch.find("ExplainNothingToExplain") == std::string::npos,
                       "U7 taxonomy: the carried-image non-vision branch shows the "
                       "vision-required card, never the text-only notice");
        }
        // Consent-confirm carries the confirmation flags to submit_explain_text.
        TEST_CHECK(src.find("cbs.on_confirm_image = [&]") != std::string::npos &&
                       src.find("/*requires_consent=*/true,\n                                /*consent_confirmed=*/true") !=
                           std::string::npos,
                   "U7 consent: the confirm callback re-submits with the confirmation flag");
        // The vision-required jump action reuses the ONE OpenAI opener seam.
        const std::string popover_cpp = b7::ReadSrc(L"src\\ui\\explain_popover_window.cpp");
        TEST_CHECK(src.find("cbs.on_configure_openai = [&open_openai_settings_deferred]") !=
                           std::string::npos &&
                       popover_cpp.find(
                           "if (callbacks_.on_configure_openai) callbacks_.on_configure_openai();") !=
                           std::string::npos &&
                       popover_cpp.find("case ExplainFooterAction::ConfigureExplainModel: return HitTarget::Configure;") !=
                           std::string::npos,
                   "U7 taxonomy: the jump action opens the OpenAI settings dialog via "
                   "the existing on_configure_openai seam (same HitTarget::Configure)");
        // Mirror drops the consent flags on dismiss.
        const std::size_t drop = src.find("explain_image_requires_consent = false;");
        TEST_CHECK(drop != std::string::npos, "U7 consent: dismiss/cancel clears the "
                   "staged consent flags");
    }

    // ---- (4) mirror StringId swap ------------------------------------------
    {
        const std::string src = b7::ReadSrc(L"src\\main.cpp");
        TEST_CHECK(src.find("const std::wstring kExplainClipboardImageMirrorText =") !=
                           std::string::npos &&
                       src.find("emebalachat::I18n::Get(emebalachat::StringId::ExplainImageMirrorLabel)") !=
                           std::string::npos,
                   "U7 mirror: the named constant references the ExplainImageMirrorLabel "
                   "StringId");
        TEST_CHECK(src.find("L\"(이미지)\"") == std::string::npos,
                   "U7 mirror: the hard-coded Korean literal is gone from main.cpp");
        const std::wstring mirror_label = I18n::Get(StringId::ExplainImageMirrorLabel);
        TEST_CHECK(!mirror_label.empty(),
                   "U7 mirror: ExplainImageMirrorLabel resolves in the active locale");
    }

    // ---- (5) U5: prompt-strip mode chip + read-only temperature fields -----
    {
        const std::string dlg = b7::ReadSrc(L"src\\ui\\openai_settings_window.cpp");
        TEST_CHECK(!dlg.empty(), "U5 src: openai_settings_window.cpp readable");
        // Strip mode chip label: the clear Inherit label, not the old "적용".
        // Anchor on the DEFINITION (the file also has a forward declaration).
        const std::size_t sync = dlg.find("void SyncOpenAiPromptStrip(HWND dlg, const SystemPromptScopeState& form,\n                           bool notice_fold) {");
        TEST_CHECK(sync != std::string::npos, "U5 strip: SyncOpenAiPromptStrip located");
        if (sync != std::string::npos) {
            const std::string body = dlg.substr(sync, 1400);
            TEST_CHECK(body.find("StringId::SystemPromptModeInheritClear") !=
                           std::string::npos &&
                           body.find("StringId::SystemPromptModeInherit;") ==
                               std::string::npos,
                       "U5 strip: the Inherit chip label is SystemPromptModeInheritClear "
                       "(the old '적용' label is retired from the strip)");
        }
        TEST_CHECK(dlg.find("OpenAiSurfaceRole::ModeChip") != std::string::npos &&
                       dlg.find("{IDC_SP_PROMPT_MODE, OpenAiSurfaceRole::ModeChip}") !=
                           std::string::npos,
                   "U5 strip: the mode read-out is painted by the compact ModeChip "
                   "painter (chip hugging its text, not a full-width pill)");
        // The temperature value edits are read-only-locked, never disabled.
        TEST_CHECK(dlg.find("SetOpenAiTempEditReadOnly(dlg, IDC_TEMP_VALUE, !form.send);") !=
                       std::string::npos &&
                       dlg.find("SetOpenAiTempEditReadOnly(dlg, IDC_EXPLAIN_TEMP_VALUE, !form.send);") !=
                           std::string::npos &&
                       dlg.find("EM_SETREADONLY") != std::string::npos,
                   "U5 chrome: both temperature value edits use the EM_SETREADONLY lock "
                   "(a WS_DISABLED edit paints the near-white system face)");
        TEST_CHECK(dlg.find("::EnableWindow(value, form.send ? TRUE : FALSE);") ==
                       std::string::npos,
                   "U5 chrome: no EnableWindow(WS_DISABLED) temperature value lock remains");
        // The dialog answers the read-only/disabled EDIT's WM_CTLCOLORSTATIC
        // with the themed field pair.
        TEST_CHECK(dlg.find("::lstrcmpiW(cls, L\"Edit\") == 0") != std::string::npos &&
                       dlg.find("::SetBkColor(dc, brushes.edit_bg);") != std::string::npos,
                   "U5 chrome: the dialog's WM_CTLCOLOR* arm answers any Edit control "
                   "with the themed surface_elevated field pair");
    }

    // ---- (6) U5 live CTLCOLOR + state + offscreen capture ------------------
    {
        const UiLocale saved_locale = I18n::GetCurrentLocale();
        I18n::SetLocale(UiLocale::Korean);
        const ::ui::ThemeId saved_theme = ::ui::GetActiveThemeId();
        ::ui::SetActiveTheme(::ui::ThemeId::Fluent);
        ::CreateDirectoryW(L"docs", nullptr);
        ::CreateDirectoryW(L"docs/261229_0003_session_settings-ux-b", nullptr);

        HWND parent = ::CreateWindowExW(0, L"Message", nullptr, 0, 0, 0, 0, 0, nullptr,
                                        nullptr, ::GetModuleHandleW(nullptr), nullptr);
        OpenAiConfig cfg;
        cfg.base_url = "https://api.openai.com";
        cfg.model = "gpt-4o-mini";
        OpenAiDeclaredLanguagesFold decl;
        OpenAiProfilesFold fold;
        HWND dlg = CreateOpenAiSettingsDialogForTest(parent, cfg, decl, fold, nullptr);
        TEST_CHECK(dlg != nullptr && !::IsWindowVisible(dlg),
                   "U5: hidden OpenAI dialog created for the field pins");
        if (dlg != nullptr) {
            const ::ui::ThemeTokens& t = ::ui::GetActiveTheme();
            const COLORREF field = RGB((t.surface_elevated >> 16) & 0xFF,
                                       (t.surface_elevated >> 8) & 0xFF,
                                       t.surface_elevated & 0xFF);
            const COLORREF ink = RGB((t.text_primary >> 16) & 0xFF,
                                     (t.text_primary >> 8) & 0xFF,
                                     t.text_primary & 0xFF);
            for (WORD id : {WORD(120) /* IDC_TEMP_VALUE */, WORD(136) /* IDC_EXPLAIN_TEMP_VALUE */}) {
                HWND edit = ::GetDlgItem(dlg, id);
                TEST_CHECK(edit != nullptr, "U5: temperature value edit exists");
                if (edit == nullptr) continue;
                TEST_CHECK(::IsWindowEnabled(edit) != FALSE,
                           "U5: the Auto-mode temperature value edit stays enabled (read-only, "
                           "never WS_DISABLED)");
                const LONG style = ::GetWindowLongW(edit, GWL_STYLE);
                TEST_CHECK((style & ES_READONLY) != 0,
                           "U5: the Auto-mode temperature value edit is read-only-locked");
                HDC dc = ::CreateCompatibleDC(nullptr);
                HBRUSH ans_static = reinterpret_cast<HBRUSH>(::SendMessageW(
                    dlg, WM_CTLCOLORSTATIC, reinterpret_cast<WPARAM>(dc),
                    reinterpret_cast<LPARAM>(edit)));
                const COLORREF bk_static = ::GetBkColor(dc);
                const COLORREF tx_static = ::GetTextColor(dc);
                HBRUSH ans_edit = reinterpret_cast<HBRUSH>(::SendMessageW(
                    dlg, WM_CTLCOLOREDIT, reinterpret_cast<WPARAM>(dc),
                    reinterpret_cast<LPARAM>(edit)));
                TEST_CHECK(b7::IsSolidBrushColor(ans_static, field) && bk_static == field &&
                               tx_static == ink,
                           "U5: the Edit's WM_CTLCOLORSTATIC answer is the themed "
                           "surface_elevated field pair (never COLOR_BTNFACE #F0F0F0)");
                TEST_CHECK(b7::IsSolidBrushColor(ans_edit, field),
                           "U5: the Edit's WM_CTLCOLOREDIT answer is the same field brush");
                ::DeleteDC(dc);
            }
            // Switch both legs to Custom: the lock releases, the edit still dark.
            for (WORD id : {WORD(119) /* IDC_TEMP_MODE */, WORD(135) /* IDC_EXPLAIN_TEMP_MODE */}) {
                HWND mode = ::GetDlgItem(dlg, id);
                if (mode == nullptr) continue;
                ::SendMessageW(mode, CB_SETCURSEL, 1, 0);
                ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(id, CBN_SELCHANGE),
                               reinterpret_cast<LPARAM>(mode));
            }
            for (WORD id : {WORD(120), WORD(136)}) {
                HWND edit = ::GetDlgItem(dlg, id);
                if (edit == nullptr) continue;
                TEST_CHECK(::IsWindowEnabled(edit) != FALSE &&
                               (::GetWindowLongW(edit, GWL_STYLE) & ES_READONLY) == 0,
                           "U5: Custom mode unlocks the temperature value edit");
            }
            // The strip mode chip text is the clear Inherit label.
            wchar_t strip_text[256] = {};
            ::GetWindowTextW(::GetDlgItem(dlg, kOpenAiPromptStripModeId), strip_text, 255);
            TEST_CHECK(std::wstring(strip_text) ==
                           I18n::Get(StringId::SystemPromptModeInheritClear),
                       "U5 strip: the live dialog's mode chip reads '상속(기본)' "
                       "(SystemPromptModeInheritClear), never '적용'");

            // Offscreen capture -> openai-after-B.png + zero near-white scan.
            std::vector<BYTE> bgra;
            int w = 0, h = 0;
            const bool captured = b7::CaptureDialogBgra(dlg, bgra, w, h);
            TEST_CHECK(captured && w > 0 && h > 0,
                       "U5 capture: the OpenAI dialog rendered offscreen via WM_PRINT");
            if (captured) {
                int total = 0;
                const WORD checked_ids[] = {120, 136, 119, 135, 113, 133};
                int near_white = 0;
                for (WORD id : checked_ids) {
                    int n = 0;
                    near_white += b7::CountNearWhiteInChild(dlg, bgra, w, h, id, n);
                    total += n;
                }
                const double near_white_pct =
                    total > 0 ? 100.0 * near_white / total : 0.0;
                std::cout << "[NOTE] U5 capture: " << w << "x" << h << " near-white in "
                          << "temperature/reasoning controls = " << near_white << " / "
                          << total << " (" << near_white_pct << "%)" << std::endl;
                // The light text_primary GLYPH ink inside a dark field is the only
                // near-white that may remain; a white/light field FACE would paint
                // most of the rect near-white (the pre-fix disabled edit measured
                // #F0F0F0 over ~80% of its area). The pin holds the near-white
                // share to a glyph-only fraction (<= 3%) of the scanned rects.
                TEST_CHECK(total > 0 && near_white_pct <= 3.0,
                           "U5 capture: no near-white field face inside the temperature / "
                           "reasoning combos and value edits (near-white <= 3% glyph ink; "
                           "the default theme paints dark fields)");
                const bool saved = fix4_popover_tests::SavePng(
                    L"docs/261229_0003_session_settings-ux-b/openai-after-B.png",
                    bgra.data(), w, h);
                TEST_CHECK(saved,
                           "U5 capture: saved docs/261229_0003_session_settings-ux-b/"
                           "openai-after-B.png");
            }
        }
        CloseOpenAiSettingsDialogForTest();
        if (parent) ::DestroyWindow(parent);
        ::ui::SetActiveTheme(saved_theme);
        I18n::SetLocale(saved_locale);
    }

    // ---- (8) 261229_0003 R1 (fix 6): the consent offer is BOUND to the
    // destination it displayed - an offer/confirm destination mismatch drops
    // the attachment with ZERO egress --------------------------------------
    {
        TEST_CHECK(ExplainImageOfferStillMatches("https://api.example.com", "gpt-4o",
                                                 "https://api.example.com", "gpt-4o"),
                   "R1 fix 6: a matching origin+model keeps the offer valid");
        TEST_CHECK(!ExplainImageOfferStillMatches("https://api.example.com", "gpt-4o",
                                                  "https://api.example.com", "gpt-4o-mini") &&
                       !ExplainImageOfferStillMatches("https://api.example.com", "gpt-4o",
                                                      "https://evil.example.com", "gpt-4o"),
                   "R1 fix 6: a model or host change between the offer and the confirm "
                   "invalidates the offer");
        TEST_CHECK(!ExplainImageOfferStillMatches("", "", "https://api.example.com", "gpt-4o") &&
                       !ExplainImageOfferStillMatches("https://api.example.com", "",
                                                      "https://api.example.com", "gpt-4o"),
                   "R1 fix 6: an unbound (empty) offer fails closed");
        const std::string main_src = b7::ReadSrc(L"src\\main.cpp");
        TEST_CHECK(main_src.find("explain_image_offer_origin = pinned_origin;") != std::string::npos &&
                       main_src.find("explain_image_offer_model = explain_model;") != std::string::npos,
                   "R1 fix 6: the mirror records the offered origin+model at staging time");
        const std::size_t confirm_at = main_src.find("cbs.on_confirm_image = [&]");
        const std::size_t check_at = main_src.find("ExplainImageOfferStillMatches(", confirm_at);
        const std::size_t drop_at = main_src.find("DropExplainImageMirror();", check_at);
        const std::size_t submit_at = main_src.find("submit_explain_text(", check_at);
        TEST_CHECK(confirm_at != std::string::npos && check_at != std::string::npos &&
                       confirm_at < check_at && check_at < drop_at && drop_at < submit_at,
                   "R1 fix 6: on_confirm_image validates the live origin+model BEFORE "
                   "submit, and the mismatch branch drops the attachment and returns");
        const std::size_t once_at = main_src.find("cbs.on_use_openai_once =");
        const std::size_t once_check =
            main_src.find("ExplainImageOfferStillMatches(", once_at);
        const std::size_t once_drop =
            main_src.find("DropExplainImageMirror();", once_check);
        const std::size_t once_submit =
            main_src.find("submit_explain_text(", once_check);
        const std::size_t next_callback =
            main_src.find("cbs.on_confirm_image =", once_at);
        TEST_CHECK(once_at != std::string::npos && once_check != std::string::npos &&
                       once_check > once_at && once_check < next_callback &&
                       once_check < once_drop && once_drop < once_submit &&
                       once_submit < next_callback,
                   "261230: use-openai-once revalidates the image offer before "
                   "resubmit and drops the attachment on mismatch");
        const std::string coord_hpp = b7::ReadSrc(L"src\\explain_coordinator.hpp");
        TEST_CHECK(coord_hpp.find("ExplainImageOfferStillMatches") != std::string::npos,
                   "R1 fix 6: the pure offer-binding predicate is declared in the header");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261229_0003 B U7 image-consent + U5 tail suite passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261229_0003 B U7 image-consent + U5 tail suite: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
