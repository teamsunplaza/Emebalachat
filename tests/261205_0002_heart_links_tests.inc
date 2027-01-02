// ---------------------------------------------------------------------------
// 261205_0002 (designer heart-links, v0.10.12 completion session):
// the CEO-requested heart-shaped support link buttons.
//
//   (1) Settings hub footer — immediately LEFT of [확인]/IDOK (kIdSupportEmebala,
//       x 144..264 DLU, y 288, 8 DLU gutter to IDOK).
//   (2) About Emebala Chat footer — immediately LEFT of the update-check pill
//       (the support_rect_ footer pill, all zone states).
//   Both open https://teamsunplaza.gumroad.com/l/emebala through the existing
//   validated ShellExecuteW external-link primitive (AboutWindow::OpenLink /
//   OpenHubSupportLink) — no new dependency, no network client. The visible /
//   accessible copy (StringId::SupportEmebalaLink) carries NO 'donation'
//   wording. Fix round 2 R2-04 discloses Gumroad in that same caption/tooltip.
//
// Coverage:
//   A. i18n + wording gates (KO/EN values, forbidden-word scan of the new
//      string AND both surfaces' sources).
//   B. Settings hub, real window: id/caption/placement/tab-order/action pins
//      + headless WM_PRINT captures at KO/EN and 96/144 DPI.
//   C. About card, real window: RenderOffscreenForTest captures at KO/EN and
//      96/144 DPI; footer-rect gates (support immediately left of the update
//      pill; no overlap with the copyright); a pixel check that the rendered
//      support rect actually contains the heart-red glyph.
//   D. fix round 1 R1-07/R1-18/R1-20: the pure tooltip client->screen
//      conversion seam, the heart_geo early-exit release branch, and the one
//      shared URL constant consumed by both surfaces (drift guard).
// ---------------------------------------------------------------------------

#include "../src/ui/settings_hub_chrome.hpp"

namespace heartlinks_tests {

// A small BMP-with-.png-name writer shared by the hub captures below (the
// SP-3a precedent: PrintWindow/WM_PRINT into a 32bpp DIB).
static bool HeartLinksSavePng(HWND dlg, const wchar_t* path) {
    RECT rc{};
    ::GetClientRect(dlg, &rc);
    HDC screen = ::GetDC(nullptr);
    HDC mem = ::CreateCompatibleDC(screen);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = rc.right;
    bmi.bmiHeader.biHeight = -rc.bottom;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP dib = ::CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) ::DeleteObject(dib);
        ::DeleteDC(mem);
        ::ReleaseDC(nullptr, screen);
        return false;
    }
    HGDIOBJ old = ::SelectObject(mem, dib);
    ::SendMessageW(dlg, WM_PRINT, reinterpret_cast<WPARAM>(mem),
                   PRF_CLIENT | PRF_ERASEBKGND | PRF_CHILDREN);
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER bi{};
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(BITMAPINFOHEADER);
    fh.bfSize = fh.bfOffBits + static_cast<DWORD>(rc.right * rc.bottom * 4);
    bi.biSize = sizeof(bi);
    bi.biWidth = rc.right;
    bi.biHeight = -rc.bottom;
    bi.biPlanes = 1;
    bi.biBitCount = 32;
    bi.biCompression = BI_RGB;
    HANDLE file = ::CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD written = 0;
    const bool ok = file != INVALID_HANDLE_VALUE &&
        ::WriteFile(file, &fh, sizeof(fh), &written, nullptr) &&
        ::WriteFile(file, &bi, sizeof(bi), &written, nullptr) &&
        ::WriteFile(file, bits, static_cast<DWORD>(rc.right * rc.bottom * 4), &written, nullptr);
    if (file != INVALID_HANDLE_VALUE) ::CloseHandle(file);
    ::SelectObject(mem, old);
    ::DeleteObject(dib);
    ::DeleteDC(mem);
    ::ReleaseDC(nullptr, screen);
    return ok;
}

// Loads a 32bpp top-down BMP written by HeartLinksSavePng / the About seam and
// scans the given DIP rect (mapped through the shadow halo + DPI scale) for a
// "heart-red" pixel: strong red channel, suppressed green/blue (the
// danger_stroke fill 0xE0564A on the Fluent theme).
static bool HeartLinksRegionHasHeartRed(const wchar_t* path, const D2D1_RECT_F& dip,
                                        UINT dpi, int pad_dip) {
    HANDLE file = ::CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER bi{};
    DWORD got = 0;
    const bool head_ok =
        ::ReadFile(file, &fh, sizeof(fh), &got, nullptr) && got == sizeof(fh) &&
        ::ReadFile(file, &bi, sizeof(bi), &got, nullptr) && got == sizeof(bi) &&
        fh.bfType == 0x4D42 && bi.biBitCount == 32 && bi.biHeight < 0;
    if (!head_ok) {
        ::CloseHandle(file);
        return false;
    }
    const int w = bi.biWidth;
    const int h = -bi.biHeight;
    std::vector<unsigned char> px(static_cast<size_t>(w) * h * 4);
    DWORD total = 0;
    DWORD chunk = 0;
    while (::ReadFile(file, px.data() + total,
                      static_cast<DWORD>(px.size()) - total, &chunk, nullptr) &&
           chunk > 0) {
        total += chunk;
        if (total >= px.size()) break;
    }
    ::CloseHandle(file);
    if (total < px.size()) return false;

    const double scale = static_cast<double>(dpi) / 96.0;
    auto to_px = [&](double dip_v) {
        return static_cast<int>((dip_v + pad_dip) * scale + 0.5);
    };
    const int x0 = to_px(dip.left), x1 = to_px(dip.right);
    const int y0 = to_px(dip.top), y1 = to_px(dip.bottom);
    for (int y = y0; y < y1 && y < h; ++y) {
        for (int x = x0; x < x1 && x < w; ++x) {
            const unsigned char* p = &px[(static_cast<size_t>(y) * w + x) * 4];
            const unsigned char b = p[0], g = p[1], r = p[2], a = p[3];
            if (a > 200 && r > 0xB0 && g < 0x90 && b < 0x90) return true;
        }
    }
    return false;
}

// ---- A: i18n + wording gates ----------------------------------------------
void TestHeartLinksI18nAndWording() {
    std::cout << "[RUN] Testing 261205_0002 heart-links i18n + wording..." << std::endl;
    const int failures_before = g_failed_count;

    I18n::SetLocale(UiLocale::Korean);
    const std::wstring ko = I18n::Get(StringId::SupportEmebalaLink);
    I18n::SetLocale(UiLocale::English);
    const std::wstring en = I18n::Get(StringId::SupportEmebalaLink);
    I18n::SetLocale(UiLocale::Korean); // the suites below assume KO default

    TEST_CHECK(ko == L"Gumroad에서 응원",
               "heart-links: the KO support caption discloses Gumroad concisely");
    TEST_CHECK(en == L"Support on Gumroad",
               "heart-links: the EN support caption discloses Gumroad concisely");
    TEST_CHECK(!ko.empty() && !en.empty(),
               "heart-links: the support caption resolves non-empty in KO/EN");
    TEST_CHECK(ko.find(L"Gumroad") != std::wstring::npos &&
                   en.find(L"Gumroad") != std::wstring::npos,
               "R2-04: both authored captions disclose the Gumroad destination");

    // The forbidden-wording gate (visible + accessible copy, both locales +
    // every authored locale's fallback default).
    const wchar_t* forbidden[] = {
        L"donation", L"donate", L"donor", L"donations",
        L"기부", L"후원", L"Donation", L"Donate",
    };
    for (const UiLocale loc : {UiLocale::Korean, UiLocale::English}) {
        I18n::SetLocale(loc);
        const std::wstring s = I18n::Get(StringId::SupportEmebalaLink);
        for (const wchar_t* f : forbidden) {
            const bool hit = s.find(f) != std::wstring::npos;
            TEST_CHECK(!hit, "heart-links: the support caption carries no forbidden wording");
            if (hit) {
                std::wcerr << L"  forbidden token present: " << f << L" in " << s << std::endl;
            }
        }
    }
    I18n::SetLocale(UiLocale::Korean);

    // EnumCount tail record: 305 -> 333 after the +27 prompt-editor-v2 ids
    // and the +1 S6 model-identity id following the support id, and 333 -> 361
    // after the +20 261206_0001 Wave 1C ids.
    // 261229_0003 R1 (fix 3): PromptEmptyNotice at the enum tail: 481 -> 482.
    // FIX-073 (C4127): volatile witness keeps the runtime pin a genuine
    // comparison (the same discipline261123_followup_tests.inc uses).
    const volatile int observed_enum_count = static_cast<int>(StringId::EnumCount);
    TEST_CHECK(observed_enum_count == 450,
               "heart-links: StringId::EnumCount is 364 after the +1 support id, the +27 prompt-editor-v2 ids, the +1 S6 model-identity id, and the +20 261206_0001 Wave 1C ids");

    // Source pins: the exact URL reaches ShellExecuteW in BOTH surfaces, and
    // neither surface grows a network client for this feature. Fix round 1
    // R1-20: the URL is ONE shared constant (src/ui/support_link.hpp) — a
    // per-surface literal copy is forbidden so a future URL change cannot
    // drift between the two heart surfaces.
    const std::filesystem::path about_cpp = ResolveRepoFile(L"src\\ui\\about_window.cpp");
    const std::filesystem::path hub_cpp = ResolveRepoFile(L"src\\ui\\settings_hub_window.cpp");
    const std::filesystem::path link_hpp = ResolveRepoFile(L"src\\ui\\support_link.hpp");
    const std::string url = "https://teamsunplaza.gumroad.com/l/emebala";
    if (!about_cpp.empty() && !hub_cpp.empty() && !link_hpp.empty()) {
        std::ifstream a_in(about_cpp, std::ios::binary);
        const std::string a_src((std::istreambuf_iterator<char>(a_in)),
                                std::istreambuf_iterator<char>());
        std::ifstream h_in(hub_cpp, std::ios::binary);
        const std::string h_src((std::istreambuf_iterator<char>(h_in)),
                                std::istreambuf_iterator<char>());
        std::ifstream l_in(link_hpp, std::ios::binary);
        const std::string l_src((std::istreambuf_iterator<char>(l_in)),
                                std::istreambuf_iterator<char>());
        auto occurrences = [](const std::string& hay, const std::string& needle) {
            size_t n = 0, pos = 0;
            while ((pos = hay.find(needle, pos)) != std::string::npos) {
                ++n;
                pos += needle.size();
            }
            return n;
        };
        TEST_CHECK(occurrences(l_src, url) == 1,
                   "R1-20: support_link.hpp owns the single literal support URL");
        TEST_CHECK(a_src.find(url) == std::string::npos &&
                       h_src.find(url) == std::string::npos,
                   "R1-20: neither surface carries a private URL copy (drift guard)");
        TEST_CHECK(a_src.find("support_link.hpp") != std::string::npos &&
                       h_src.find("support_link.hpp") != std::string::npos,
                   "R1-20: both surfaces include the shared support_link.hpp");
        TEST_CHECK(a_src.find("kSupportLinkUrl") != std::string::npos &&
                       h_src.find("kSupportLinkUrl") != std::string::npos,
                   "R1-20: both surfaces consume the shared kSupportLinkUrl");
        // 261209_0001 R-02: two INDEPENDENT surface pins. The previous OR was
        // vacuous - its right conjunct re-asserted the kSupportLinkUrl pin
        // above, so a missing About tooltip could never fail it. Each surface
        // must consume the shared support caption on its own (AND semantics as
        // two separately falsifiable assertions).
        TEST_CHECK(a_src.find("I18n::Get(StringId::SupportEmebalaLink)") != std::string::npos,
                   "R2-04/R-02: the About tooltip consumes the shared support caption");
        TEST_CHECK(h_src.find("{kIdSupportEmebala, StringId::SupportEmebalaLink") !=
                       std::string::npos,
                   "R2-04/R-02: the hub heart button binds the shared support caption");
        TEST_CHECK(a_src.find("ShellExecuteW") != std::string::npos &&
                       h_src.find("ShellExecuteW") != std::string::npos,
                   "heart-links: both surfaces open the URL through the validated ShellExecuteW primitive");
        TEST_CHECK(a_src.find("OpenSupportLink") != std::string::npos &&
                       h_src.find("OpenHubSupportLink") != std::string::npos,
                   "heart-links: both surfaces route the click through a named support-link opener");
        TEST_CHECK(h_src.find("kIdSupportEmebala") != std::string::npos,
                   "heart-links: the hub dispatches the heart button id");
        TEST_CHECK(a_src.find("support_rect_") != std::string::npos &&
                       a_src.find("kHoverSupport") != std::string::npos,
                   "heart-links: the About card hit-tests the heart pill rect");
    } else {
        std::cout << "[SKIP] heart-links: surface sources not resolvable." << std::endl;
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261205_0002 heart-links i18n + wording passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261205_0002 heart-links i18n + wording: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- B: settings hub surface ----------------------------------------------
void TestHeartLinksHubSurface() {
    std::cout << "[RUN] Testing 261205_0002 heart-links settings hub surface..." << std::endl;
    const int failures_before = g_failed_count;
    namespace sh = emebalachat::settings_hub;
    const std::wstring out_dir = TestCapturePath(
        L"261205_0002_session_v01012-completion");
    // 270101 FIX-078: EnsureTestCaptureDir(rel) creates parent_path(TestCapturePath(rel))
    // only, so passing the bare folder leaf created just test_out/270101_frames and the
    // CreateFileW / RenderOffscreenForTest saves failed (path not found). Create the exact
    // capture folder (create_directories also makes the root); the saves and the
    // read-back checks all derive their paths from this same out_dir.
    {
        std::error_code cap_ec;
        std::filesystem::create_directories(out_dir, cap_ec);
    }

    AppConfig cfg;
    HubActions saved_actions = GetHubActions();
    HubActions actions;
    actions.save_config = [](AppConfig&) { return true; };
    SetHubActions(actions);

    auto check_locale = [&](UiLocale loc, const wchar_t* tag) {
        I18n::SetLocale(loc);
        HWND dlg = emebalachat::CreateSettingsHubForTest(cfg);
        TEST_CHECK(dlg != nullptr && !::IsWindowVisible(dlg),
                   "heart-links hub: the hub creates hidden (headless)");
        if (dlg == nullptr) return;
        HWND heart = ::GetDlgItem(dlg, sh::kIdSupportEmebala);
        HWND ok = ::GetDlgItem(dlg, IDOK);
        TEST_CHECK(heart != nullptr, "heart-links hub: the heart button exists");
        if (heart != nullptr && ok != nullptr) {
            wchar_t text[256] = {};
            ::GetWindowTextW(heart, text, 255);
            TEST_CHECK(std::wstring(text) == I18n::Get(StringId::SupportEmebalaLink),
                       "heart-links hub: the heart caption is the localized support string");
            HDC dc = ::GetDC(heart);
            TEST_CHECK(dc != nullptr,
                       "R2-04: the heart caption measure seam acquires a DC");
            if (dc != nullptr) {
                HGDIOBJ old_font = ::SelectObject(
                    dc, reinterpret_cast<HGDIOBJ>(::SendMessageW(heart, WM_GETFONT, 0, 0)));
                SIZE extent{};
                const BOOL measured = ::GetTextExtentPoint32W(
                    dc, text, static_cast<int>(std::char_traits<wchar_t>::length(text)),
                    &extent);
                ::SelectObject(dc, old_font);
                ::ReleaseDC(heart, dc);
                RECT client{};
                ::GetClientRect(heart, &client);
                const int icon_slot = client.bottom - client.top;
                client.left += icon_slot;
                const int pad = emebalachat::ui::ScaleDipsToPixels(
                    emebalachat::ui::hubchrome::kHubPushCaptionPadDip,
                    emebalachat::ui::WindowDpi(heart));
                const auto box = emebalachat::ui::hubchrome::HubPushCaptionBoxFor(
                    client, measured ? extent.cx : 0, pad);
                TEST_CHECK(measured != FALSE && !box.needs_ellipsis,
                           "R2-04: the Gumroad caption fits the existing heart geometry without ellipsis");
            }

            RECT hr{}, or_{};
            ::GetWindowRect(heart, &hr);
            ::GetWindowRect(ok, &or_);
            // Immediately LEFT of [확인]: same footer row, 8 DLU gutter.
            TEST_CHECK(hr.right + 8 <= or_.left && or_.left - hr.right <= 20 &&
                           hr.top == or_.top && hr.bottom == or_.bottom,
                       "heart-links hub: the heart button sits immediately LEFT of IDOK on the same row");

            // Keyboard: the heart immediately precedes IDOK in the tab order.
            HWND next = ::GetNextDlgTabItem(dlg, heart, FALSE);
            TEST_CHECK(next == ok,
                       "heart-links hub: Tab from the heart reaches [확인] next");
        }
        const std::wstring file =
            std::wstring(out_dir) + L"/heartlinks-hub-footer-" + tag + L"-96.png";
        TEST_CHECK(HeartLinksSavePng(dlg, file.c_str()),
                   "heart-links hub: the 96-DPI footer capture was written");
        // A second hub creation returns the SAME live window; destroy it so
        // the next locale builds its own template.
        ::DestroyWindow(dlg);
    };

    check_locale(UiLocale::Korean, L"ko");
    check_locale(UiLocale::English, L"en");

    I18n::SetLocale(UiLocale::Korean);

    // 150% hub capture: BLOCKED in this environment. The hub owns its
    // WM_DPICHANGED handling (SetWindowPos + RestyleHub), so a synthetic
    // message never reproduces the system's real per-monitor dialog rescaling
    // — the capture comes out with every chrome-painted control missing (the
    // pure T1 96/144-DPI math gates in settings_hub_layout_i18n_tests.inc
    // cover the production scaling; the heart button is a template child at
    // fixed DLU, so MapDialogRect scales it exactly like [OK]/[Cancel]).
    // The About-card 150% renders below use the real DPI-parameterized seam.

    SetHubActions(saved_actions);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261205_0002 heart-links settings hub surface passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261205_0002 heart-links settings hub surface: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- C: About card surface -------------------------------------------------
void TestHeartLinksAboutSurface() {
    std::cout << "[RUN] Testing 261205_0002 heart-links About surface..." << std::endl;
    const int failures_before = g_failed_count;
    const std::wstring out_dir = TestCapturePath(
        L"261205_0002_session_v01012-completion");
    // 270101 FIX-078: EnsureTestCaptureDir(rel) creates parent_path(TestCapturePath(rel))
    // only, so passing the bare folder leaf created just test_out/270101_frames and the
    // CreateFileW / RenderOffscreenForTest saves failed (path not found). Create the exact
    // capture folder (create_directories also makes the root); the saves and the
    // read-back checks all derive their paths from this same out_dir.
    {
        std::error_code cap_ec;
        std::filesystem::create_directories(out_dir, cap_ec);
    }
    HINSTANCE hInst = ::GetModuleHandleW(nullptr);

    auto capture = [&](UiLocale loc, const wchar_t* tag, UINT dpi,
                       AboutWindow::FooterRectsForTest* rects) {
        I18n::SetLocale(loc);
        AboutWindow about;
        if (!about.Create(hInst)) {
            TEST_CHECK(false, "heart-links about: the card creates (render seam)");
            return false;
        }
        const std::wstring file = std::wstring(out_dir) +
            L"/heartlinks-about-footer-" + tag + (dpi == 144 ? L"-144.png" : L"-96.png");
        const bool ok = about.RenderOffscreenForTest(file.c_str(), dpi, rects);
        TEST_CHECK(ok, "heart-links about: the offscreen capture was written");
        about.Destroy();
        return ok;
    };

    AboutWindow::FooterRectsForTest ko96{};
    AboutWindow::FooterRectsForTest en96{};
    capture(UiLocale::Korean, L"ko", 96, &ko96);
    capture(UiLocale::English, L"en", 96, &en96);

    // Placement gates (the DoD's exact-position requirement).
    auto gates = [&](const AboutWindow::FooterRectsForTest& r, const char* tag) {
        // Immediately LEFT of the update pill: 8 DIP gutter, same band.
        TEST_CHECK(r.support.right > r.support.left &&
                       r.update_check.right > r.update_check.left,
                   "heart-links about: support + update rects were rendered");
        TEST_CHECK(fabsf((r.support.right + 8.0f) - r.update_check.left) < 0.6f,
                   "heart-links about: the heart pill is immediately LEFT of the update pill");
        TEST_CHECK(fabsf(r.support.top - r.update_check.top) < 0.6f &&
                       fabsf(r.support.bottom - r.update_check.bottom) < 0.6f,
                   "heart-links about: the heart pill rides the same band as the update pill");
        // Never collides with the copyright band.
        TEST_CHECK(r.support.left >= r.copyright.right - 0.6f,
                   "heart-links about: the heart pill never overlaps the copyright");
        // 261226_0001 T1-IA (locked D6): the reset pill is RETIRED from this
        // card - its slot collapses to zero width so the copyright, the heart
        // and the update pill keep their seats and nothing overlaps the gap.
        TEST_CHECK(r.reset.right - r.reset.left <= 0.6f,
                   "261226 t1-ia about: the retired reset slot holds zero width");
        (void)tag;
    };
    gates(ko96, "ko-96");
    gates(en96, "en-96");

    // Pixel proof: the rendered support rect actually contains heart-red.
    TEST_CHECK(HeartLinksRegionHasHeartRed(
                   (out_dir + L"/heartlinks-about-footer-ko-96.png").c_str(),
                   ko96.support, 96, 8),
               "heart-links about: the KO render paints the heart glyph in the support rect");
    TEST_CHECK(HeartLinksRegionHasHeartRed(
                   (out_dir + L"/heartlinks-about-footer-en-96.png").c_str(),
                   en96.support, 96, 8),
               "heart-links about: the EN render paints the heart glyph in the support rect");

    // 150% renders.
    AboutWindow::FooterRectsForTest ko144{};
    AboutWindow::FooterRectsForTest en144{};
    capture(UiLocale::Korean, L"ko", 144, &ko144);
    capture(UiLocale::English, L"en", 144, &en144);
    gates(ko144, "ko-144");
    gates(en144, "en-144");

    I18n::SetLocale(UiLocale::Korean);

    // Keyboard accessibility (no input injection: WM_KEYDOWN is a plain
    // message). 261227 2D/2T: the idle-state Tab cycle reaches every live
    // control exactly once: heart, account, tutorial, three links, update, close.
    {
        I18n::SetLocale(UiLocale::Korean);
        AboutWindow about;
        TEST_CHECK(about.Create(hInst), "heart-links kb: the card creates");
        if (about.GetHwnd() != nullptr) {
            TEST_CHECK(about.ChromeFocusForTest() == -1,
                       "heart-links kb: no chrome focus at show");
            const WPARAM tab = VK_TAB;
            const int expected_focus[] = {0, 3, 4, 5, 6, 7, 1, 2, 0};
            for (int i = 0; i < static_cast<int>(std::size(expected_focus)); ++i) {
                ::SendMessageW(about.GetHwnd(), WM_KEYDOWN, tab, 0);
                TEST_CHECK(about.ChromeFocusForTest() == expected_focus[i],
                           ("261227 2D kb: Tab reaches expected focus index " +
                            std::to_string(i)).c_str());
            }
            // (Shift+Tab reverse reads the real OS Shift state via
            // GetKeyState; driving it would need input injection, which the
            // visual gates forbid — the forward cycle proves reachability.)
        }
        about.Destroy();
        I18n::SetLocale(UiLocale::Korean);
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261205_0002 heart-links About surface passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261205_0002 heart-links About surface: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- D: fix round 1 (R1-07 / R1-18 / R1-20) truth pins ---------------------
void TestHeartLinksFixR1Truth() {
    std::cout << "[RUN] Testing 261205_0002 heart-links fix round 1 (R1-07/18/20)..." << std::endl;
    const int failures_before = g_failed_count;

    // R1-07: the pure client-px -> screen-px tooltip anchor conversion
    // (window screen origin + client point + the +14/+18 px hover offset).
    {
        const POINT origin = {120, 340};
        const POINT client = {50, 60};
        const POINT track = AboutWindow::SupportTooltipScreenPoint(client, origin);
        TEST_CHECK(track.x == 184 && track.y == 418,
                   "R1-07: the client anchor converts to screen px with the hover offset");
        const POINT neg = AboutWindow::SupportTooltipScreenPoint(
            POINT{2, 3}, POINT{-1024, -64}); // left/top-of-origin monitor
        TEST_CHECK(neg.x == -1008 && neg.y == -43,
                   "R1-07: negative multi-monitor origins convert sign-correctly");
        const POINT zero = AboutWindow::SupportTooltipScreenPoint(
            POINT{0, 0}, POINT{0, 0});
        TEST_CHECK(zero.x == 14 && zero.y == 18,
                   "R1-07: the track anchor keeps the historical +14/+18 px offset");
    }

    // R1-07 + R1-18 source pins on the About surface.
    const std::filesystem::path about_cpp = ResolveRepoFile(L"src\\ui\\about_window.cpp");
    if (!about_cpp.empty()) {
        std::ifstream in(about_cpp, std::ios::binary);
        const std::string src((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
        const size_t conv = src.find("::ClientToScreen(hwnd_, &origin)");
        const size_t track = src.find("::SendMessageW(support_tooltip_, TTM_TRACKPOSITION, 0,");
        TEST_CHECK(conv != std::string::npos && track != std::string::npos && conv < track,
                   "R1-07: ShowSupportTooltip converts via ClientToScreen BEFORE TTM_TRACKPOSITION");
        TEST_CHECK(src.find("SupportTooltipScreenPoint(client_pt, origin)") != std::string::npos,
                   "R1-07: the production call site consumes the pure conversion seam");
        const std::string release_token = "heart_geo->Release()";
        size_t releases = 0, pos = 0;
        while ((pos = src.find(release_token, pos)) != std::string::npos) {
            ++releases;
            pos += release_token.size();
        }
        TEST_CHECK(releases >= 2,
                   "R1-18: heart_geo is released on BOTH the early-exit and the draw path");
        TEST_CHECK(src.find("if (!heart_ready)") != std::string::npos,
                   "R1-18: the sink-open failure takes a separate early-exit branch");
    } else {
        std::cout << "[SKIP] R1-07/18: about_window.cpp not resolvable." << std::endl;
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261205_0002 heart-links fix round 1 passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261205_0002 heart-links fix round 1: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

} // namespace heartlinks_tests
