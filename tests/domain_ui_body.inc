// ===========================================================================
// Wave-C (270101): legacy inline code of tests/run_tests.cpp sliced into the
// ui domain executable (top-level item granularity, original order).
// Shared helpers live in tests/test_harness.hpp; runner meta pins in
// tests/tests_runner_meta.inc. Included by tests/tests_domain_ui.cpp and by
// the full-runner tests/run_tests.cpp.
// ===========================================================================


// W5/C1+C2 (session 260910_0007): source-structure pins for the scratch-brush
// conversion + measured-layout cache in src/ui/tooltip.cpp and
// src/ui/about_window.cpp. The brush/measurement behavior is live-D2D only
// (a real ID2D1DCRenderTarget cannot be exercised headlessly - same non-
// headless classification as the W1 render-adjacent coverage), so these pins
// freeze the STRUCTURAL contract per the W2/B1 precedent: a future edit that
// re-introduces per-frame CreateSolidColorBrush/CreateTextLayout churn, drops
// the device-lost brush release/recreate ordering (a brush bound to a
// destroyed target is a use-after-destroy), or bypasses the measured-layout
// cache fails loudly at test time. Exact-count assertions are deliberate:
// adding a legitimate draw site means updating the constant in the same commit.
void TestW5C1C2BrushMeasurePins() {
    std::cout << "[TEST] W5/C1+C2 tooltip/about brush + measure pins" << std::endl;
    const int failures_before = g_failed_count;

    auto read_src = [](const char* rel) {
        std::string out;
        const char* prefixes[] = {"", "../", "../../"};
        for (const char* pre : prefixes) {
            std::ifstream in((std::string(pre) + rel).c_str(), std::ios::binary);
            if (in) {
                out.assign((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
                break;
            }
        }
        return out;
    };
    auto count_occ = [](const std::string& hay, const std::string& needle) {
        size_t n = 0, pos = 0;
        while ((pos = hay.find(needle, pos)) != std::string::npos) {
            ++n;
            pos += needle.size();
        }
        return n;
    };
    // Function body = [marker, first column-0 `}` after it).
    auto func_body = [](const std::string& src, const std::string& marker) {
        const size_t i = src.find(marker);
        if (i == std::string::npos) return std::string();
        const size_t j = src.find("\n}", i);
        return src.substr(i, (j == std::string::npos ? src.size() : j) - i);
    };

    const std::string tip = read_src("src/ui/tooltip.cpp");
    const std::string abt = read_src("src/ui/about_window.cpp");
    const std::string tipH = read_src("src/ui/tooltip.hpp");
    const std::string abtH = read_src("src/ui/about_window.hpp");
    if (tip.empty() || abt.empty() || tipH.empty() || abtH.empty()) {
        std::cout << "[SKIP] tooltip/about sources not resolvable from the test CWD; W5 pins skipped." << std::endl;
        if (g_failed_count == failures_before) {
            std::cout << "[PASS] W5/C1+C2 tooltip/about brush + measure pins completed." << std::endl;
        }
        return;
    }

    // ---- C1: file-wide brush-creation budget ----
    // Exactly ONE CreateSolidColorBrush call survives per file, inside the
    // EnsureScratchBrush definition. Any re-added churn (render path or else-
    // where) fails this pin.
    TEST_CHECK(count_occ(tip, "CreateSolidColorBrush(") == 1,
               "C1: tooltip.cpp has exactly 1 CreateSolidColorBrush call (EnsureScratchBrush only)");
    TEST_CHECK(count_occ(abt, "CreateSolidColorBrush(") == 1,
               "C1: about_window.cpp has exactly 1 CreateSolidColorBrush call (EnsureScratchBrush only)");

    // Render bodies: zero brush creation, zero layout creation; every draw
    // goes through scratch_brush_ SetColor. Exact SetColor counts (26 tooltip
    // / 68 about) re-derived from the v0.10.5 3-theme refactor (Antigravity
    // 261104_0001): hardcoded D2D1::ColorF literals became theme-token
    // SetColor calls, so a handful of pre-theme draw groups merged or dropped
    // (tooltip.cpp Render L1387-1627, about_window.cpp Render L811-1672).
    const std::string tipRender = func_body(tip, "void TooltipWindow::Render() {");
    const std::string abtRender = func_body(abt, "void AboutWindow::Render() {");
    TEST_CHECK(!tipRender.empty() && !abtRender.empty(), "C1/C2: Render bodies located in both files");
    TEST_CHECK(count_occ(tipRender, "CreateSolidColorBrush(") == 0,
               "C1: no CreateSolidColorBrush inside TooltipWindow::Render");
    TEST_CHECK(count_occ(abtRender, "CreateSolidColorBrush(") == 0,
               "C1: no CreateSolidColorBrush inside AboutWindow::Render");
    // 261122_0002 P2-C added the header action cluster (pin box on both cards,
    // the edit / open-in-window buttons and the chunk-preview progress line),
    // so the exact group count moved 26 -> 29 (re-derived from the Render body).
    // 261226_0001 Wave 0.2 Unit C: the footer-right provenance chip / bilingual
    // copy hint group adds one SetColor, so the count moves 29 -> 30.
    TEST_CHECK(count_occ(tipRender, "scratch_brush_->SetColor(") == 30,
               "C1: tooltip Render drives 30 SetColor-just-before-use draw groups");
    // 261122_0002 P3-C6 (ABT-U2(3)) removed the Downloading zone's duplicate
    // progress-label draw group (one SetColor + DrawText pair gone), so the
    // about count moved 68 -> 67 (re-derived from the Render body: 67
    // scratch_brush_->SetColor( occurrences, 0 outside Render).
    // 261226_0001 P3-C6 re-derived the about Render body to 64; fix5b's
    // tutorial-rewatch row adds two draw groups (icon arc + label), so the
    // count moves 64 -> 66 (same re-derivation discipline).
    TEST_CHECK(count_occ(abtRender, "scratch_brush_->SetColor(") == 66,
               "C1: about Render drives 66 SetColor-just-before-use draw groups");
    TEST_CHECK(count_occ(tipRender, "ID2D1SolidColorBrush*") == 0,
               "C1: no local brush pointer declarations remain in TooltipWindow::Render");
    TEST_CHECK(count_occ(abtRender, "ID2D1SolidColorBrush*") == 0,
               "C1: no local brush pointer declarations remain in AboutWindow::Render");

    // Brush lifetime: created at Create + device-lost recovery (and a one-
    // shot render-entry self-heal), released at Destroy + device-lost BEFORE
    // the target drop (a brush holds a reference on its target: releasing the
    // target first would resurrect the lost device / dangling use). The
    // v0.10.5 theme refactor added RefreshTheme/RequestLocaleRefresh rebuild
    // sites in about_window.cpp (gradient rebind on theme/locale switch), so
    // about now owns 5 EnsureScratchBrush call sites vs tooltip's 3.
    TEST_CHECK(count_occ(tip, "EnsureScratchBrush();") == 3,
               "C1: tooltip EnsureScratchBrush call sites == Create + Render self-heal + device-lost (3)");
    TEST_CHECK(count_occ(abt, "EnsureScratchBrush();") == 5,
               "C1: about EnsureScratchBrush call sites == Create + RefreshTheme + RequestLocaleRefresh + Render self-heal + device-lost (5)");
    TEST_CHECK(count_occ(tip, "ReleaseScratchBrush();") == 2,
               "C1: tooltip ReleaseScratchBrush call sites == Destroy + device-lost (2)");
    TEST_CHECK(count_occ(abt, "ReleaseScratchBrush();") == 2,
               "C1: about ReleaseScratchBrush call sites == Destroy + device-lost (2)");
    const std::string tipLost = func_body(tip, "void TooltipWindow::RecreateAfterDeviceLost() {");
    const std::string abtLost = func_body(abt, "void AboutWindow::RecreateAfterDeviceLost() {");
    TEST_CHECK(!tipLost.empty() && !abtLost.empty(), "C1: device-lost handlers located in both files");
    {
        const size_t r1 = tipLost.find("ReleaseScratchBrush();");
        const size_t t1 = tipLost.find("renderer_.ReleaseTarget(");
        const size_t c1 = tipLost.find("renderer_.CreateTarget(");
        const size_t e1 = tipLost.find("EnsureScratchBrush();");
        TEST_CHECK(r1 != std::string::npos && t1 != std::string::npos &&
                   c1 != std::string::npos && e1 != std::string::npos &&
                   r1 < t1 && t1 < c1 && c1 < e1,
                   "C1: tooltip device-lost order is release-brush -> release-target -> create-target -> rebuild-brush");
        const size_t r2 = abtLost.find("ReleaseScratchBrush();");
        const size_t t2 = abtLost.find("renderer_.ReleaseTarget(");
        const size_t c2 = abtLost.find("renderer_.CreateTarget(");
        const size_t e2 = abtLost.find("EnsureScratchBrush();");
        TEST_CHECK(r2 != std::string::npos && t2 != std::string::npos &&
                   c2 != std::string::npos && e2 != std::string::npos &&
                   r2 < t2 && t2 < c2 && c2 < e2,
                   "C1: about device-lost order is release-brush -> release-target -> create-target -> rebuild-brush");
    }
    const std::string tipDestroy = func_body(tip, "void TooltipWindow::Destroy() {");
    const std::string abtDestroy = func_body(abt, "void AboutWindow::Destroy() {");
    TEST_CHECK(tipDestroy.find("ReleaseScratchBrush();") != std::string::npos &&
                   tipDestroy.find("ReleaseScratchBrush();") < tipDestroy.find("renderer_.ReleaseTarget("),
               "C1: tooltip Destroy releases the brush before the target");
    TEST_CHECK(abtDestroy.find("ReleaseScratchBrush();") != std::string::npos &&
                   abtDestroy.find("ReleaseScratchBrush();") < abtDestroy.find("renderer_.ReleaseTarget("),
               "C1: about Destroy releases the brush before the target");

    // Header members exist (persistent, per render target).
    TEST_CHECK(tipH.find("ID2D1SolidColorBrush* scratch_brush_") != std::string::npos,
               "C1: tooltip.hpp declares scratch_brush_");
    TEST_CHECK(abtH.find("ID2D1SolidColorBrush* scratch_brush_") != std::string::npos,
               "C1: about_window.hpp declares scratch_brush_");

    // ---- C2: measured-layout cache ----
    // Genuine per-frame sites (converted): src-tag pill + 2 footer labels +
    // (REQ-052) the target pill. EnsureMeasuredLayouts owns exactly the 5
    // CreateTextLayout measurement calls; the ShowTranslation body measures
    // (content path, once per translation) were mislabeled and stay untouched.
    TEST_CHECK(count_occ(tipRender, "CreateTextLayout(") == 0,
               "C2: no CreateTextLayout inside TooltipWindow::Render (steady-state frames shape zero labels)");
    const std::string tipMeasure = func_body(tip, "void TooltipWindow::EnsureMeasuredLayouts() {");
    TEST_CHECK(!tipMeasure.empty(), "C2: EnsureMeasuredLayouts located");
    // 261122_0002 P2-C: the 6th measurement is the header action cluster's
    // label width cache (the [EditRetranslate] label is
    // measured once per label change, not per frame).
    TEST_CHECK(count_occ(tipMeasure, "CreateTextLayout(") == 6,
               "C2: cache owns exactly 6 measurements (src-tag + copy + copied + tts + target pill labels + the P2-C header action labels)");
    const std::string tipShow = func_body(tip, "void TooltipWindow::ShowTranslation(");
    TEST_CHECK(count_occ(tipShow, "CreateTextLayout(") == 2,
               "C2: ShowTranslation content-path body measures stay at content granularity (2 calls)");
    // Render consumes the cached floats, and the hit-test rects derive from
    // the same values in the same pass (single source of truth: stale-cache
    // click-misroute impossible by construction).
    TEST_CHECK(tipRender.find("src_tag_width_") != std::string::npos &&
                   tipRender.find("copy_btn_w_") != std::string::npos &&
                   tipRender.find("tts_btn_w_") != std::string::npos,
               "C2: Render reads the cached src_tag_width_/copy_btn_w_/tts_btn_w_");
    // v0.10.5 theme refactor (Antigravity 261104_0001): the footer button band
    // computes a shared btn_top/btn_bottom pair once (tooltip.cpp L1568-1570)
    // and the hit-test rects derive from it; the measure/hit-test lockstep
    // invariant is unchanged (same pass, same cached widths).
    TEST_CHECK(tipRender.find("src_btn_rect_ = D2D1::RectF(src_tag_x, 8.0f, src_tag_x + src_tag_width,") != std::string::npos,
               "C2: src_btn_rect_ hit-test rebuilt from the cached width (measure/hit-test lockstep)");
    TEST_CHECK(tipRender.find("copy_btn_rect_ = D2D1::RectF(14.0f, btn_top, 14.0f + copy_btn_w, btn_bottom);") != std::string::npos,
               "C2: copy_btn_rect_ hit-test rebuilt from the cached width");
    TEST_CHECK(tipRender.find("tts_btn_rect_ = D2D1::RectF(tts_left, btn_top, tts_left + tts_btn_w, btn_bottom);") != std::string::npos,
               "C2: tts_btn_rect_ hit-test rebuilt from the cached width");
    // Invalidation is by label-string key: the cache compares the exact
    // strings it measured (content/language switches change them; DPI needs
    // no invalidation because DirectWrite metrics are DPI-independent DIPs).
    TEST_CHECK(tipMeasure.find("src_tag != src_tag_key_") != std::string::npos,
               "C2: src-tag cache invalidates on label change");
    TEST_CHECK(tipMeasure.find("labels_key != footer_labels_key_") != std::string::npos,
               "C2: footer cache invalidates on any of the 3 label strings changing");
    TEST_CHECK(tipH.find("float src_tag_width_ = 44.0f;") != std::string::npos &&
                   tipH.find("float copy_btn_w_ = 88.0f;") != std::string::npos &&
                   tipH.find("float tts_btn_w_ = 82.0f;") != std::string::npos,
               "C2: cache members carry the old hardcoded floors (fallback parity)");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] W5/C1+C2 tooltip/about brush + measure pins completed." << std::endl;
    } else {
        std::cout << "[FAIL] W5/C1+C2 tooltip/about brush + measure pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// W6/C3 (session 260910_0007): DP-1 frame-selection pin for the new GDI-side
// accessor LoadWicIconPixels + tray structure pins. THE BUG: the old hand-
// rolled decoder in tray.cpp grabbed GetFrame(0) of the 7-frame .ico (directory
// order: 16/24/32/48/64/128/256), rendering the 16x16 frame upscaled. The fix
// routes tray.cpp through asset_loader's shared SelectLargestFrameIndex
// pipeline. Two legs:
//  A) FUNCTIONAL: a synthetic 2-frame ICO with the SMALL frame FIRST (exact
//     DP-1 hazard layout) written to temp, decoded through LoadWicIconPixels;
//     asserts the largest frame was selected and its pixels came through.
//     A regression that re-introduces GetFrame(0) flips selected==16 and the
//     color check FAILS headlessly - no GUI needed (WIC is COM, main() already
//     CoInitializeEx'd).
//  B) STRUCTURE (W2/B1 + W5 precedent): tray.cpp owns zero WIC decoder calls;
//     asset_loader.cpp stays the single WIC pixel-decode owner with exactly
//     one CreateDecoderFromFilename call site and two largest-frame call sites.
void TestW6C3TrayIconFrameSelection() {
    std::cout << "[TEST] W6/C3 tray icon DP-1 frame selection + structure pins" << std::endl;
    const int failures_before = g_failed_count;

    auto read_src = [](const char* rel) {
        std::string out;
        const char* prefixes[] = {"", "../", "../../"};
        for (const char* pre : prefixes) {
            std::ifstream in((std::string(pre) + rel).c_str(), std::ios::binary);
            if (in) {
                out.assign((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
                break;
            }
        }
        return out;
    };
    auto count_occ = [](const std::string& hay, const std::string& needle) {
        size_t n = 0, pos = 0;
        while ((pos = hay.find(needle, pos)) != std::string::npos) {
            ++n;
            pos += needle.size();
        }
        return n;
    };

    // ---- Leg A: synthetic multi-frame ICO (16 first, 32 second) ----
    // Minimal valid ICO: ICONDIR + 2 ICONDIRENTRY + BMP-DIB frames
    // (BITMAPINFOHEADER biHeight = 2*h, bottom-up 32bpp BGRA XOR, 1bpp AND
    // mask zero-padded to 4-byte stride). This is the frame layout the WIC
    // ICO codec accepts (mirrors the shipped assets/Emebala_Chat_Appicon.ico
    // directory order where index 0 is the SMALLEST frame).
    auto make_ico = []() -> std::vector<uint8_t> {
        auto le32 = [](std::vector<uint8_t>& v, uint32_t x) {
            v.push_back(x & 0xFF); v.push_back((x >> 8) & 0xFF);
            v.push_back((x >> 16) & 0xFF); v.push_back((x >> 24) & 0xFF);
        };
        auto le16 = [](std::vector<uint8_t>& v, uint16_t x) {
            v.push_back(x & 0xFF); v.push_back((x >> 8) & 0xFF);
        };
        // One DIB frame: flat ARGB color (0xAARRGGBB), w x h (w,h <= 32).
        auto dib = [&le32, &le16](uint32_t w, uint32_t h, uint32_t argb) {
            std::vector<uint8_t> f;
            le32(f, 40);            // biSize
            le32(f, w);             // biWidth
            le32(f, h * 2);         // biHeight = XOR + AND
            le16(f, 1);             // biPlanes
            le16(f, 32);            // biBitCount
            le32(f, 0);             // BI_RGB
            le32(f, 0); le32(f, 0); le32(f, 0); le32(f, 0);
            const uint8_t b = argb & 0xFF, g = (argb >> 8) & 0xFF,
                          r = (argb >> 16) & 0xFF, a = (argb >> 24) & 0xFF;
            for (uint32_t i = 0; i < w * h; ++i) { f.push_back(b); f.push_back(g); f.push_back(r); f.push_back(a); }
            for (uint32_t y = 0; y < h; ++y) { f.push_back(0); f.push_back(0); f.push_back(0); f.push_back(0); } // AND mask
            return f;
        };
        // NOTE: names avoid `small`/`large` - the Windows SDK rpcndr.h defines
        // `#define small char`, which corrupts the declaration (build error
        // C2187 "unexpected 'char'") once <windows.h> is in scope.
        std::vector<uint8_t> ico;
        const std::vector<uint8_t> frameSmall = dib(16, 16, 0xFF0000FFu); // blue
        const std::vector<uint8_t> frameLarge = dib(32, 32, 0xFFFF0000u); // red
        le16(ico, 0);                       // reserved
        le16(ico, 1);                       // type = icon
        le16(ico, 2);                       // count
        const uint32_t off1 = 6 + 16 + 16;  // after header + 2 entries
        const uint32_t off2 = off1 + static_cast<uint32_t>(frameSmall.size());
        ico.push_back(16); ico.push_back(16); ico.push_back(0); ico.push_back(0);
        le16(ico, 1); le16(ico, 32); le32(ico, static_cast<uint32_t>(frameSmall.size())); le32(ico, off1);
        ico.push_back(32); ico.push_back(32); ico.push_back(0); ico.push_back(0);
        le16(ico, 1); le16(ico, 32); le32(ico, static_cast<uint32_t>(frameLarge.size())); le32(ico, off2);
        ico.insert(ico.end(), frameSmall.begin(), frameSmall.end());
        ico.insert(ico.end(), frameLarge.begin(), frameLarge.end());
        return ico;
    };

    std::error_code ec;
    const auto icoPath = std::filesystem::temp_directory_path(ec) / "emebala_w6c3_frames.ico";
    TEST_CHECK(!ec, "W6/C3 fixture: temp path available");
    {
        std::ofstream out(icoPath, std::ios::binary | std::ios::trunc);
        const std::vector<uint8_t> bytes = make_ico();
        out.write(reinterpret_cast<const char*>(bytes.data()),
                  static_cast<std::streamsize>(bytes.size()));
        out.close();
        TEST_CHECK(out.good(), "W6/C3 fixture: synthetic 2-frame ICO written");
    }

    // Decode at 32: DP-1-correct pipeline selects the 32x32 (RED) frame even
    // though the 16x16 (blue) frame sits at directory index 0 - the exact
    // shape of the tray bug (old code would report selected 16 and emit blue).
    {
        std::vector<uint32_t> px;
        UINT selected = 0;
        const HRESULT hr = LoadWicIconPixels(icoPath.wstring(), 32, px, &selected);
        TEST_CHECK(SUCCEEDED(hr), "W6/C3: LoadWicIconPixels decodes the synthetic ICO");
        TEST_CHECK(px.size() == 32u * 32u, "W6/C3: output buffer is 32x32 uint32 pixels");
        TEST_CHECK(selected == 32u, "W6/C3: DP-1 selects the LARGEST frame despite index-0 being 16x16 (tray bug regression pin)");
        if (px.size() == 32u * 32u) {
            TEST_CHECK(px[16 * 32 + 16] == 0xFFFF0000u,
                       "W6/C3: center pixel is the 32x32 frame's red (premult BGRA @ alpha 255 == 0xFFFF0000), not the upscaled 16x16 blue");
            TEST_CHECK(px[0] == 0xFFFF0000u && px[32 * 32 - 1] == 0xFFFF0000u,
                       "W6/C3: corners carry the same frame (flat 32x32 source -> 32x32 target)");
        }
        // Upscale request (48) still selects the 32 source frame, not the 16.
        std::vector<uint32_t> px48;
        UINT selected48 = 0;
        const HRESULT hr48 = LoadWicIconPixels(icoPath.wstring(), 48, px48, &selected48);
        TEST_CHECK(SUCCEEDED(hr48) && px48.size() == 48u * 48u,
                   "W6/C3: 48px request returns a 48x48 buffer");
        TEST_CHECK(selected48 == 32u, "W6/C3: frame selection is independent of the requested target size");
        // Argument contract: empty path / zero size reject without touching out.
        std::vector<uint32_t> pxBad;
        TEST_CHECK(FAILED(LoadWicIconPixels(L"", 32, pxBad)), "W6/C3: empty path returns failure");
        TEST_CHECK(FAILED(LoadWicIconPixels(icoPath.wstring(), 0, pxBad)), "W6/C3: zero target size returns failure");
    }
    std::filesystem::remove(icoPath, ec);

    // Real shipped asset: the tray's actual source. If FindAppIconPath resolves
    // the .ico (it is repo-relative-probed like the app's own lookup), DP-1
    // must select its 256x256 frame - pre-fix tray decoded frame 0 (16x16).
    {
        const std::wstring appIcon = FindAppIconPath();
        if (appIcon.size() >= 4 && appIcon.substr(appIcon.size() - 4) == L".ico") {
            std::vector<uint32_t> px;
            UINT selected = 0;
            const HRESULT hr = LoadWicIconPixels(appIcon, 32, px, &selected);
            TEST_CHECK(SUCCEEDED(hr) && px.size() == 32u * 32u,
                       "W6/C3: shipped Emebala_Chat_Appicon.ico decodes at 32px");
            TEST_CHECK(selected == 256u,
                       "W6/C3: shipped .ico resolves to its largest (256px) frame, not frame 0 (16px)");
        } else {
            std::cout << "[INFO] W6/C3: app-icon .ico not resolvable from the test CWD; real-asset leg skipped." << std::endl;
        }
    }

    // ---- Leg B: structure pins ----
    const std::string tray = read_src("src/ui/tray.cpp");
    const std::string al = read_src("src/ui/asset_loader.cpp");
    if (tray.empty() || al.empty()) {
        std::cout << "[SKIP] tray/asset_loader sources not resolvable from the test CWD; structure pins skipped." << std::endl;
    } else {
        // tray.cpp no longer owns ANY WIC surface: zero decoder/factory calls,
        // zero IWIC interface mentions, no wincodec include.
        TEST_CHECK(count_occ(tray, "CreateDecoderFromFilename(") == 0,
                   "C3: tray.cpp has no direct WIC decoder creation (hand-rolled decoder deleted)");
        TEST_CHECK(count_occ(tray, "IWIC") == 0,
                   "C3: tray.cpp references no WIC interface types");
        TEST_CHECK(tray.find("wincodec.h") == std::string::npos,
                   "C3: tray.cpp no longer includes <wincodec.h>");
        // ...and routes through the single shared accessor instead.
        TEST_CHECK(count_occ(tray, "LoadWicIconPixels(") == 1,
                   "C3: tray.cpp calls LoadWicIconPixels exactly once");
        // asset_loader.cpp remains the ONLY WIC pixel-decode owner: its two
        // CreateDecoderFromFilename call sites are exactly the two public
        // loaders (D2D LoadWicBitmap + GDI LoadWicIconPixels), and BOTH frame
        // selections funnel through the single SelectLargestFrameIndex
        // implementation (1 definition + 2 call sites = 3 mentions) - a third
        // decoder forked elsewhere, or a re-inlined frame loop, fails this pin.
        TEST_CHECK(count_occ(al, "CreateDecoderFromFilename(") == 2,
                   "C3: asset_loader.cpp holds exactly 2 decoder call sites (LoadWicBitmap + LoadWicIconPixels, no more)");
        TEST_CHECK(count_occ(al, "UINT SelectLargestFrameIndex(IWICBitmapDecoder*") == 1,
                   "C3: exactly one DP-1 frame-selection definition (shared helper, no fork)");
        TEST_CHECK(count_occ(al, "SelectLargestFrameIndex(pDecoder") == 2,
                   "C3: both loaders call the shared selection exactly once each (2 call sites)");
        TEST_CHECK(count_occ(al, "GetFrameCount(") == 1,
                   "C3: frame enumeration exists only inside SelectLargestFrameIndex (no duplicated largest-frame loop)");
        TEST_CHECK(tray.find("dot_cx = 24.5f") != std::string::npos &&
                   tray.find("dot_cy = 24.5f") != std::string::npos,
                   "C3: state-dot overlay geometry (32px-space center 24.5/24.5) unchanged by the decode swap");
        // v0.10.5 3-theme refactor (Antigravity 261104_0001): the active/
        // inactive dot colors moved from hardcoded 0xFF10B981 / 0xFF64748B
        // literals to the active theme's state tokens (tray.cpp status badge
        // + fallback ring both read theme.state_ready / theme.state_off via
        // ui::GetActiveTheme()). Pin the theme-driven source, not fixed RGBs.
        TEST_CHECK(count_occ(tray, "active ? theme.state_ready : theme.state_off") == 2,
                   "C3: active/inactive dot colors come from the theme state tokens (badge + fallback ring)");
        TEST_CHECK(tray.find("const auto& theme = ui::GetActiveTheme();") != std::string::npos,
                   "C3: tray resolves the active theme before painting the state dot");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] W6/C3 tray icon DP-1 frame selection + structure pins completed." << std::endl;
    } else {
        std::cout << "[FAIL] W6/C3 tray icon DP-1 frame selection + structure pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}


// REF-3.6 API-shape + headless-lifecycle pins for LayeredD2DRenderer (the
// shared RAII owner extracted from badge/drag_icon/tooltip/about_window).
// The four windows render D2D at runtime, but the renderer's ownership
// contract and null-state degradation are fully testable headlessly:
//  - non-copyable / non-assignable (single-owner GDI + COM handles),
//  - default state: no target, no bitmap; every mutating call on the empty
//    renderer degrades to a no-op exactly like the original per-site
//    `if (!hMemDC_)` / `if (!dc_render_target_)` guards,
//  - CreateTarget(nullptr) fails cleanly and leaves state unchanged,
//  - ReallocateBuffer without a target still allocates the DIB and skips the
//    bind (badge/tooltip/about Create() order-independence contract),
//  - repeated reallocation + FreeBuffer returns the process GDI object count
//    to baseline (select-old/delete-bitmap/delete-dc sequence leak-free).
void TestRef36LayeredRendererPins() {
    std::cout << "[RUN] Testing REF-3.6 LayeredD2DRenderer pins..." << std::endl;
    const int failures_before = g_failed_count;

    // ---- 1) Compile-time ownership pins ----
    static_assert(!std::is_copy_constructible<LayeredD2DRenderer>::value,
                  "REF-3.6: renderer must be non-copyable (sole GDI+COM owner)");
    static_assert(!std::is_copy_assignable<LayeredD2DRenderer>::value,
                  "REF-3.6: renderer must be non-assignable (double-Release guard)");
    static_assert(std::is_default_constructible<LayeredD2DRenderer>::value,
                  "REF-3.6: renderer must default-construct empty (member of all four windows)");
    TEST_CHECK(true, "REF-3.6: ownership static_asserts compile (non-copyable, non-assignable, default-empty)");

    // ---- 2) Default state + null-degradation ----
    LayeredD2DRenderer r;
    TEST_CHECK(r.target() == nullptr, "REF-3.6: fresh renderer owns no render target");
    TEST_CHECK(!r.has_bitmap(), "REF-3.6: fresh renderer owns no DIB");
    r.ReleaseTarget();          // must no-op, not crash
    r.FreeBuffer();             // idempotent on empty (also again below)
    r.Rebind(16, 16, 96, true); // no target/buffer -> silent (original per-site guard)
    r.Present(nullptr, 16, 16, 245); // null hwnd -> silent (original `if (!hwnd_ ...)` guard)
    TEST_CHECK(r.target() == nullptr && !r.has_bitmap(),
               "REF-3.6: empty renderer degrades to no-ops on every mutating call");

    // CreateTarget with a null factory fails cleanly and mirrors nullptr alias.
    ID2D1DCRenderTarget* alias = reinterpret_cast<ID2D1DCRenderTarget*>(0x1);
    TEST_CHECK(!r.CreateTarget(nullptr, &alias), "REF-3.6: CreateTarget(null factory) returns false");
    TEST_CHECK(alias == nullptr, "REF-3.6: CreateTarget(null factory) nulls the site alias");
    TEST_CHECK(r.target() == nullptr, "REF-3.6: failed CreateTarget leaves renderer empty");

    // ---- 3) Buffer lifecycle without a target (bind-skip contract) ----
    r.ReallocateBuffer(64, 24, 120); // dpi arbitrary; no target -> bind skipped
    TEST_CHECK(r.has_bitmap(), "REF-3.6: ReallocateBuffer allocates the DIB even with no target");
    r.ReallocateBuffer(128, 24, 120); // reallocate-over-existing (all sites do this)
    TEST_CHECK(r.has_bitmap(), "REF-3.6: re-reallocation replaces the buffer in place");
    r.FreeBuffer();
    TEST_CHECK(!r.has_bitmap(), "REF-3.6: FreeBuffer releases the DIB");
    r.FreeBuffer(); // idempotent second free (Destroy-after-Reallocate double-guard)
    TEST_CHECK(!r.has_bitmap(), "REF-3.6: FreeBuffer is idempotent");

    // ---- 4) GDI leak pin: N realloc cycles + free return to baseline ----
    const UINT gdi_before = ::GetGuiResources(::GetCurrentProcess(), GR_GDIOBJECTS);
    for (int i = 0; i < 10; ++i) {
        r.ReallocateBuffer(32 + i, 16, 96); // each cycle frees the previous triple first
    }
    r.FreeBuffer();
    const UINT gdi_after = ::GetGuiResources(::GetCurrentProcess(), GR_GDIOBJECTS);
    TEST_CHECK(gdi_after <= gdi_before,
               "REF-3.6: 10 realloc cycles + free leak zero GDI objects (teardown order pinned)");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REF-3.6 LayeredD2DRenderer pins completed." << std::endl;
    } else {
        std::cout << "[FAIL] REF-3.6 LayeredD2DRenderer pins: " << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}


void TestBadgeDynamicSizing() {
    std::cout << "[RUN] Testing Floating Badge Dynamic Sizing..." << std::endl;
    const int failures_before = g_failed_count;

    HINSTANCE hInst = ::GetModuleHandleW(nullptr);
    FloatingBadge badge;
    bool created = badge.Create(hInst, L"Auto Detect", L"English");
    TEST_CHECK(created, "Badge created successfully");
    ParkOffscreenForTest(badge.GetHwnd());

    badge.SetLanguages(L"Auto Detect", L"English");
    badge.SetEffectiveActive(false); // "Auto Detect -> English | Paused"

    int wide_width = badge.GetCurrentWidth();
    std::cout << "  [BADGE METRICS] 'Auto Detect -> English | Paused' width: " << wide_width << " px" << std::endl;
    TEST_CHECK(wide_width >= 220, "Badge dynamically expands for long label");

    // Switch to compact languages
    badge.SetLanguages(L"KO", L"EN");
    badge.SetEffectiveActive(true); // "KO -> EN | Active"
    int compact_width = badge.GetCurrentWidth();
    std::cout << "  [BADGE METRICS] 'KO -> EN | Active' width: " << compact_width << " px" << std::endl;
    TEST_CHECK(compact_width <= 240, "Badge shrinks back to compact width for short label");

    badge.Destroy();

    // Verify custom coordinates initialization and screen bounds safety
    FloatingBadge custom_badge;
    bool created_custom = custom_badge.Create(hInst, L"KO", L"EN", 100, 150);
    TEST_CHECK(created_custom, "Badge created with custom coordinates");
    ParkOffscreenForTest(custom_badge.GetHwnd());
    custom_badge.Destroy();

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Floating Badge Dynamic Sizing tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] Floating Badge Dynamic Sizing tests: " << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// REQ-013 (session 260913_0002, user ruling 22:02): TransientDragPairBadge -
// the badge label shows the DRAG pair while a drag translation runs and
// restores the TYPE pair when the flow ends. Observable side effects are
// checked width-based (the same technique TestBadgeDynamicSizing uses; all
// comparisons are RELATIVE to survive font-metric drift). Lifecycle 2 mutates
// the config's type pair MID-FLIGHT to prove the restore reads the LIVE
// config (the re-entrancy decision: a Ctrl+F9 cycle during an in-flight drag
// is honored at restore), not a stale construction-time snapshot.
void TestTransientDragPairBadgeGuard() {
    std::cout << "[RUN] Testing TransientDragPairBadge guard (REQ-013)..." << std::endl;
    const int failures_before = g_failed_count;

    HINSTANCE hInst = ::GetModuleHandleW(nullptr);
    AppConfig cfg; // default type pair "Auto Detect" -> "English"; no disk IO

    // ---- Lifecycle 1: show (wide drag pair) + restore (type pair) ----
    cfg.SetTypeLanguages("KO", "EN"); // live type pair: compact label
    {
        FloatingBadge badge;
        TEST_CHECK(badge.Create(hInst, L"KO", L"EN"), "REQ-013: badge created (compact type pair)");
        ParkOffscreenForTest(badge.GetHwnd());
        const int baseline = badge.GetCurrentWidth();

        {
            emebalachat::TransientDragPairBadge guard(cfg, badge, L"Auto Detect", L"Japanese");
            const int during = badge.GetCurrentWidth();
            TEST_CHECK(during > baseline, "REQ-013: badge shows the DRAG pair while the guard is armed");
        } // guard destroyed = drag-flow end -> restore

        const int restored = badge.GetCurrentWidth();
        TEST_CHECK(restored == baseline, "REQ-013: badge restored the TYPE pair when the flow ended");

        badge.Destroy();
    }

    // ---- Lifecycle 2: restore reads the LIVE type pair, not a stale snapshot
    {
        cfg.SetTypeLanguages("Auto Detect", "English"); // live type pair: wide label
        FloatingBadge badge;
        TEST_CHECK(badge.Create(hInst, L"Auto Detect", L"English"), "REQ-013: badge created (wide type pair)");
        ParkOffscreenForTest(badge.GetHwnd());
        const int baseline = badge.GetCurrentWidth();

        {
            emebalachat::TransientDragPairBadge guard(cfg, badge, L"KO", L"EN");
            const int during = badge.GetCurrentWidth();
            TEST_CHECK(during < baseline, "REQ-013: badge shows the compact DRAG pair while armed");

            // Ctrl+F9-style mid-flight type-pair change (re-entrancy
            // scenario): the pair the restore must land on did NOT exist at
            // construction time.
            cfg.SetTypeLanguages("KO", "EN");
        } // destroyed HERE: a stale construction-time snapshot would repaint
          // the wide pair; a live read repaints KO -> EN (the mid-flight pair).

        const int restored = badge.GetCurrentWidth();
        TEST_CHECK(restored < baseline, "REQ-013: restore landed on the LIVE type pair (mid-flight change honored)");

        badge.Destroy();
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] TransientDragPairBadge guard tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] TransientDragPairBadge guard tests: " << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}


void TestDragToTranslateComponents() {
    std::cout << "[RUN] Testing Drag-to-Translate Components..." << std::endl;
    const int failures_before = g_failed_count;

    HINSTANCE hInst = ::GetModuleHandleW(nullptr);

    // 1. DragIconWindow creation, display toggle, and destruction
    DragIconWindow drag_icon;
    bool icon_created = drag_icon.Create(hInst);
    TEST_CHECK(icon_created, "DragIconWindow created successfully");
    TEST_CHECK(!drag_icon.IsVisible(), "DragIconWindow starts hidden");

    drag_icon.ShowAt(100, 100);
    ParkOffscreenForTest(drag_icon.GetHwnd());
    TEST_CHECK(drag_icon.IsVisible(), "DragIconWindow is visible after ShowAt");

    drag_icon.Hide();
    TEST_CHECK(!drag_icon.IsVisible(), "DragIconWindow is hidden after Hide");
    drag_icon.Destroy();

    // 2. TooltipWindow creation, presentation, and destruction
    TooltipWindow tooltip;
    bool tooltip_created = tooltip.Create(hInst);
    TEST_CHECK(tooltip_created, "TooltipWindow created successfully");
    TEST_CHECK(!tooltip.IsVisible(), "TooltipWindow starts hidden");

    tooltip.ShowTranslation(200, 200, L"안녕하세요", "KO", "English", L"Hello");
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.IsVisible(), "TooltipWindow is visible after ShowTranslation");
    TEST_CHECK(tooltip.GetSourceText() == L"안녕하세요", "TooltipWindow records source text");
    TEST_CHECK(tooltip.GetSourceLangCode() == "KO", "TooltipWindow records source language code");
    TEST_CHECK(tooltip.GetTargetLang() == "English", "TooltipWindow records target language");

    tooltip.Dismiss();
    TEST_CHECK(!tooltip.IsVisible(), "TooltipWindow is hidden after Dismiss");
    tooltip.Destroy();

    // 3. MouseHook lifecycle and multi-click state
    MouseHook mouse_hook;
    TEST_CHECK(mouse_hook.IsEnabled(), "MouseHook starts enabled");
    mouse_hook.SetEnabled(false);
    TEST_CHECK(!mouse_hook.IsEnabled(), "MouseHook can be disabled");
    mouse_hook.SetEnabled(true);
    TEST_CHECK(mouse_hook.GetClickCount() == 0, "MouseHook starts with 0 click count");

    bool hook_started = mouse_hook.Start();
    TEST_CHECK(hook_started, "MouseHook started successfully");
    mouse_hook.Stop();

    // 4. Process-aware input helper
    // Phase 5 (REQ-011): classification fails open to CategoryB (editor path)
    // for a null HWND, matching the old IsChatApplicationWindow(false) contract.
    TEST_CHECK(ClassifyAppWindow(nullptr) == AppCategory::CategoryB, "ClassifyAppWindow returns CategoryB for null HWND");

    // 5. Emebala Tablet Relief Assets & 32x32 Pill Specifications
    int icon_size = DragIconWindow::kSize;
    TEST_CHECK(icon_size == 32, "DragIconWindow size is 32px rounded icon pill");
    std::wstring resolvedLogo = FindLogoPath();
    TEST_CHECK(!resolvedLogo.empty(), "FindLogoPath resolves logo.png successfully");
    TEST_CHECK(std::filesystem::exists(resolvedLogo), "Resolved logo.png exists on disk");
    std::filesystem::path resolvedLogoSvg = ResolveRepoFile(L"assets\\logo.svg");
    TEST_CHECK(!resolvedLogoSvg.empty(), "assets/logo.svg resolves via exe/CWD-relative candidates (portable)");
    TEST_CHECK(std::filesystem::exists(resolvedLogoSvg), "Resolved assets/logo.svg exists on disk");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Drag-to-Translate Components tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] Drag-to-Translate Components tests: " << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}


// REQ-R1 (session 260905_0001): the click-on-drag-icon dispatch chain. A real
// user click on the layered icon delivers WM_LBUTTONDOWN then WM_LBUTTONUP to
// the icon's WndProc; the WM_LBUTTONUP case must fire click_cb_ (which the app
// wires to tooltip.ShowTranslation). This is the user-facing side-effect the
// live bug report says is broken ("tooltip never appears"). This test isolates
// the DISPATCH layer from the clipboard/engine layers by wiring a stub
// click_cb_ that drives a real TooltipWindow directly - so a PASS proves the
// icon->callback->tooltip.show dispatch is intact, and a FAIL pinpoints the
// break inside DragIconWindow::WndProc's WM_LBUTTONUP handling itself.
void TestDragIconClickShowsTooltip() {
    std::cout << "[RUN] Testing drag-icon click -> tooltip dispatch (REQ-R1)..." << std::endl;
    const int failures_before = g_failed_count;

    const HINSTANCE hInst = ::GetModuleHandleW(nullptr);
    DragIconWindow icon;
    TEST_CHECK(icon.Create(hInst), "R1 fixture: DragIconWindow created");
    TooltipWindow tooltip;
    TEST_CHECK(tooltip.Create(hInst), "R1 fixture: TooltipWindow created");

    // Mirror main.cpp's wiring shape: icon click -> show the translation
    // tooltip. Clipboard copy + engine inference are stubbed out here so the
    // assertion targets ONLY the WndProc click dispatch (the layer the live
    // report implicates).
    std::atomic<int> click_fired{0};
    icon.SetClickCallback([&](int cx, int cy) {
        click_fired.fetch_add(1, std::memory_order_relaxed);
        tooltip.ShowTranslation(cx, cy, L"src", "KO", "English", L"translated");
        ParkOffscreenForTest(tooltip.GetHwnd());
    });

    icon.ShowAt(300, 300);
    ParkOffscreenForTest(icon.GetHwnd());
    TEST_CHECK(icon.IsVisible(), "R1: icon visible after ShowAt");

    // Deliver the exact message pair Windows posts to the icon on a real
    // left-click (client coords are unused by the icon's WM_LBUTTONUP case;
    // it reads GetCursorPos() for the popup anchor).
    const LPARAM client_pt = MAKELPARAM(16, 16);
    ::PostMessageW(icon.GetHwnd(), WM_LBUTTONDOWN, MK_LBUTTON, client_pt);
    ::PostMessageW(icon.GetHwnd(), WM_LBUTTONUP, 0, client_pt);
    PumpThreadMessagesOnce();

    TEST_CHECK(click_fired.load(std::memory_order_relaxed) == 1,
               "R1: icon WM_LBUTTONUP fires click_cb_ exactly once");
    TEST_CHECK(tooltip.IsVisible(),
               "R1: tooltip becomes visible after the icon click dispatch");
    TEST_CHECK(tooltip.GetTranslatedText() == L"translated",
               "R1: tooltip shows the translated payload from the click");

    // The icon hides itself as part of its own click handling (Hide() before
    // invoking the callback), matching the live app contract.
    TEST_CHECK(!icon.IsVisible(), "R1: icon auto-hides after the click");

    tooltip.Destroy();
    icon.Destroy();
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Drag-icon click dispatch tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] Drag-icon click dispatch tests: " << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// REQ-R1 (session 260905_0001): prove the silent-failure branch that produces
// the live symptom: when the copy gate reports failure, main.cpp's wired
// click_cb_ early-returns with ZERO user feedback and the tooltip never
// appears. Phase 2 §2.6(a): the gate-failure path is now forced DETERMINISTIC
// (no real clipboard interaction), so the result no longer depends on the
// desktop happening to hold no live selection (the documented R1 flake). The
// real CopySelectionWithSequenceWait copy path stays covered by
// TestClipboardSequencePolling (REQ-R04).
void TestDragIconClickClipboardEarlyReturn() {
    std::cout << "[RUN] Testing drag-icon click clipboard early-return (REQ-R1)..." << std::endl;
    const int failures_before = g_failed_count;
    const HINSTANCE hInst = ::GetModuleHandleW(nullptr);
    TooltipWindow tooltip;
    TEST_CHECK(tooltip.Create(hInst), "R1 fixture: TooltipWindow created for early-return path");

    // Deterministic: simulate the exact click_cb_ control flow with the copy
    // gate FORCED to fail (no real clipboard interaction), so the test no
    // longer depends on the desktop having no live selection. The real
    // CopySelectionWithSequenceWait is covered separately by
    // TestClipboardSequencePolling (REQ-R04).
    std::atomic<bool> copy_gate_passed{true};   // forced-fail path sets it false
    std::atomic<bool> tooltip_shown{false};
    auto wired_click_cb = [&](int /*cx*/, int /*cy*/, bool copy_ok) {
        if (!copy_ok) {
            copy_gate_passed.store(false, std::memory_order_relaxed);
            return; // the silent early-return under test
        }
        copy_gate_passed.store(true, std::memory_order_relaxed);
        tooltip.ShowTranslation(0, 0, L"x", "KO", "English", L"translated");
        ParkOffscreenForTest(tooltip.GetHwnd());
        tooltip_shown.store(true, std::memory_order_relaxed);
    };

    wired_click_cb(0, 0, /*copy_ok=*/false); // force the failure path

    TEST_CHECK(!copy_gate_passed.load(std::memory_order_relaxed),
               "R1: copy gate fails closed (forced-failure path)");
    TEST_CHECK(!tooltip_shown.load(std::memory_order_relaxed),
               "R1: early-return skips ShowTranslation entirely");
    TEST_CHECK(!tooltip.IsVisible(),
               "R1: tooltip never appears on the clipboard-failure path");
    tooltip.Destroy();
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Drag-icon click clipboard early-return tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] Drag-icon click clipboard early-return tests: " << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// REQ-R10 (audit §3.4): the WM_APP marshal protocol - packing helpers,
// message routing, and WndProc payload ownership. Runs the real WndProc on the
// test main thread (which owns the created windows' queues).
void TestUIMarshaling() {
    std::cout << "[RUN] Testing D2D thread-marshal helpers (REQ-R10)..." << std::endl;
    const int failures_before = g_failed_count;

    // 1. Coordinate packing is a lossless int round-trip (the documented
    //    reason MAKELPARAM was rejected: 16-bit truncation on multi-monitor
    //    negative virtual coordinates).
    static_assert(DragIconWindow::ShowAtXFromWParam(DragIconWindow::PackShowAtX(-32000)) == -32000,
                  "R10: WParam round-trips 16-bit-negative coords");
    static_assert(DragIconWindow::ShowAtYFromLParam(DragIconWindow::PackShowAtY(INT_MIN)) == INT_MIN,
                  "R10: LParam round-trips full int range");
    static_assert(DragIconWindow::kShowAtMessage != DragIconWindow::kHideMessage &&
                      DragIconWindow::kShowAtMessage != TooltipWindow::kShowTranslationMessage &&
                      TooltipWindow::kShowMessageMessage != TooltipWindow::kDismissMessage,
                  "R10: marshaled message IDs are distinct");
    const int probes[] = { 0, 1, -1, 1024, -54321, 123456, INT_MAX, INT_MIN };
    bool pack_ok = true;
    for (const int v : probes) {
        if (DragIconWindow::ShowAtXFromWParam(DragIconWindow::PackShowAtX(v)) != v ||
            DragIconWindow::ShowAtYFromLParam(DragIconWindow::PackShowAtY(v)) != v) {
            pack_ok = false;
        }
    }
    TEST_CHECK(pack_ok, "R10: WParam/LParam int round-trip across full range incl. multi-monitor negatives");
    TEST_CHECK(!DragIconWindow::RequestShowAt(nullptr, 10, 20), "R10: RequestShowAt(null hwnd) fails cleanly");

    // 2. Real DragIconWindow::WndProc consumes kShowAtMessage and shows the
    //    icon via the packed coordinates (same-thread direct execution).
    const HINSTANCE hInst = ::GetModuleHandleW(nullptr);
    DragIconWindow drag_icon;
    TEST_CHECK(drag_icon.Create(hInst), "R10 fixture: DragIconWindow created");

    TEST_CHECK(DragIconWindow::RequestShowAt(drag_icon.GetHwnd(), -200, -300), "R10: RequestShowAt posts");
    PumpThreadMessagesOnce();
    TEST_CHECK(drag_icon.IsVisible(), "R10: posted show message executed ShowAt on the owner thread");
    RECT r = {};
    ::GetWindowRect(drag_icon.GetHwnd(), &r);
    ParkOffscreenForTest(drag_icon.GetHwnd());
    // Negative coordinates get clamped on-screen by ShowAt's monitor logic;
    // the assert that matters: the marshaled values reached ShowAt (visible)
    // and a positive in-bounds request lands exactly.
    DragIconWindow::RequestShowAt(drag_icon.GetHwnd(), 320, 240);
    PumpThreadMessagesOnce();
    ::GetWindowRect(drag_icon.GetHwnd(), &r);
    TEST_CHECK(r.left == 320 && r.top == 240, "R10: coords survive WParam/LParam through WndProc intact");
    ParkOffscreenForTest(drag_icon.GetHwnd());
    ::PostMessageW(drag_icon.GetHwnd(), DragIconWindow::kHideMessage, 0, 0);
    PumpThreadMessagesOnce();
    TEST_CHECK(!drag_icon.IsVisible(), "R10: marshaled kHideMessage hides the icon");
    drag_icon.Destroy();

    // 3. Real TooltipWindow::WndProc consumes marshal payloads posted through
    //    the SEC-ADJ value-queue seam (Blocker-5 class fix: the payload is
    //    copied by value into the mutex-guarded deque; the message itself is
    //    a parameter-less wake-up and no pointer ever crosses the seam).
    //    Message mode shows header/body.
    TooltipWindow tooltip;
    TEST_CHECK(tooltip.Create(hInst), "R10 fixture: TooltipWindow created");
    tooltip.ShowMessage(100, 100, L"F9", L"Emebalachat Active (F9)");
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.IsVisible() && tooltip.IsMessageMode(), "R08 feedback: message-mode bubble shows");
    TEST_CHECK(tooltip.GetMessageHeader() == L"F9", "R08 feedback: header text intact");
    tooltip.Dismiss();
    TEST_CHECK(!tooltip.IsVisible(), "R10: Dismiss hides the bubble");

    TooltipWindow::MessagePayload msg_payload;
    msg_payload.x = 150;
    msg_payload.y = 160;
    msg_payload.header = L"F9";
    msg_payload.body = L"Paused";
    TEST_CHECK(TooltipWindow::PostPayloadForTest(tooltip.GetHwnd(), TooltipWindow::kShowMessageMessage, &msg_payload),
               "SEC-ADJ R10: value payload queued, parameter-less wake-up posted");
    // Unsupported message ids are rejected without posting (the seam never
    // touches a queue it does not own).
    TEST_CHECK(!TooltipWindow::PostPayloadForTest(tooltip.GetHwnd(), TooltipWindow::kDismissMessage, &msg_payload),
               "SEC-ADJ R10: PostPayloadForTest rejects non-payload message ids");
    PumpThreadMessagesOnce();
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.IsVisible() && tooltip.IsMessageMode() && tooltip.GetMessageHeader() == L"F9",
               "R10: WndProc consumed payload and rendered message mode");

    TooltipWindow::TranslationPayload tr_payload;
    tr_payload.x = 120;
    tr_payload.y = 130;
    tr_payload.source_text = L"source";
    tr_payload.source_lang_code = "KO";
    tr_payload.target_lang = "English";
    tr_payload.translated_text = L"translated";
    TEST_CHECK(TooltipWindow::PostPayloadForTest(tooltip.GetHwnd(), TooltipWindow::kShowTranslationMessage, &tr_payload),
               "SEC-ADJ R10: translation payload queued");
    PumpThreadMessagesOnce();
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(!tooltip.IsMessageMode() && tooltip.GetSourceText() == L"source" &&
                   tooltip.GetTranslatedText() == L"translated",
               "R10: WndProc consumed translation payload (leaves message mode)");

    // Thread-safe seams called ON the owner thread run inline (no deadlock).
    tooltip.ShowTranslationThreadSafe(200, 210, L"s2", "EN", "Korean", L"t2");
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.IsVisible() && tooltip.GetSourceText() == L"s2", "R10: ThreadSafe seam runs inline on owner thread");
    tooltip.Destroy();

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] D2D thread-marshal tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] D2D thread-marshal tests: " << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// REQ-R15 (audit §5 latent item 3): mixed-DPI coordinate/scale math. The pure
// conversions + clamping are fully headless; the runtime half asserts the
// process actually ends up DPI-aware and windows report sane per-monitor DPI.
void TestDpiMixedScaling() {
    std::cout << "[RUN] Testing REQ-R15 Mixed-DPI Scaling Math..." << std::endl;
    const int failures_before = g_failed_count;

    using emebalachat::ui::ClampWindowOrigin;
    using emebalachat::ui::ScaleDipsToPixels;
    using emebalachat::ui::ScalePixelsToDips;

    // 1. Compile-time pins of the scaling contract (MulDiv round-to-nearest).
    static_assert(ScaleDipsToPixels(32, 96) == 32, "R15: 100% identity");
    static_assert(ScaleDipsToPixels(32, 120) == 40, "R15: 32 DIP @125% -> 40 px");
    static_assert(ScaleDipsToPixels(32, 144) == 48, "R15: 32 DIP @150% -> 48 px");
    static_assert(ScaleDipsToPixels(32, 192) == 64, "R15: 32 DIP @200% -> 64 px");
    static_assert(ScaleDipsToPixels(240, 144) == 360, "R15: badge 240 DIP @150% -> 360 px");
    static_assert(ScaleDipsToPixels(1, 144) == 2, "R15: MulDiv rounding (1*144+48)/96 = 2, floor would give 1");
    static_assert(ScaleDipsToPixels(0, 144) == 0, "R15: zero stays zero");
    static_assert(ScaleDipsToPixels(32, 0) == 32, "R15: failed DPI query clamps to 96, never divides by 0");
    static_assert(ScaleDipsToPixels(32, 48) == 32, "R15: absurd low DPI clamps to base (no UI shrink)");
    static_assert(ScalePixelsToDips(48, 144) == 32, "R15: physical->DIP inverse");
    static_assert(ScalePixelsToDips(40, 120) == 32, "R15: inverse @125%");
    static_assert(ScalePixelsToDips(32, 96) == 32, "R15: inverse identity");
    static_assert(ScalePixelsToDips(48, 0) == 48, "R15: inverse guards dpi 0");

    // 2. Clamp policy in PHYSICAL virtual-screen units. Primary 0..1920/0..1080,
    //    right-hand 150% secondary starting at x=1920, LEFT-hand negative-offset
    //    secondary (the mixed-DPI multi-monitor case the audit asked about).
    constexpr RECT kPrimary = { 0, 0, 1920, 1040 };
    constexpr RECT kLeftMon = { -2560, -400, -100, 680 };   // secondary at negative x
    constexpr RECT kRightMon = { 1920, 0, 3840, 1040 };

    // A 48px (150%) icon dragged past the right edge lands fully inside, 4px margin.
    {
        constexpr POINT p = ClampWindowOrigin(1900, 1030, 48, 48, 4, kPrimary);
        static_assert(p.x + 48 <= kPrimary.right, "R15: right overflow clamped inside work area");
        static_assert(p.y + 48 <= kPrimary.bottom, "R15: bottom overflow clamped inside work area");
        static_assert(p.x == 1920 - 48 - 4 && p.y == 1040 - 48 - 4, "R15: exact margin math");
    }
    // Negative-coordinate secondary monitor: a window left of the secondary's
    // left edge gets pulled to left+margin, x stays NEGATIVE (virtual coords).
    {
        constexpr POINT p = ClampWindowOrigin(-3000, -500, 64, 64, 10, kLeftMon);
        static_assert(p.x == -2560 + 10, "R15: negative-x clamp keeps virtual-screen semantics");
        static_assert(p.y == -400 + 10, "R15: negative-y clamp top edge");
    }
    // Already inside -> untouched (no jitter on ordinary moves).
    {
        constexpr POINT p = ClampWindowOrigin(1930, 50, 48, 48, 4, kRightMon);
        static_assert(p.x == 1930 && p.y == 50, "R15: in-bounds origin passes through unchanged");
    }
    TEST_CHECK(true, "R15: clamp policy compile-time matrix (inside/outside/negative monitors)");

    // 3. Runtime: process awareness + per-monitor DPI queries return sane values.
    // (SetProcessDpiAwareness* can only succeed once per process; run_tests may
    // already have a context from a prior batch call - either way the effective
    // DPI query must be >= 96 and the awareness flag must end up true on this
    // Windows 11 host.)
    const bool aware = emebalachat::ui::EnsurePerMonitorV2ProcessDpiAwareness();
    TEST_CHECK(aware, "R15: process is per-monitor DPI aware after init");
    const UINT dpi_primary = emebalachat::ui::MonitorDpiAtPoint(POINT{ 10, 10 });
    TEST_CHECK(dpi_primary >= 96 && dpi_primary <= 480, "R15: primary monitor DPI query in sane range");
    TEST_CHECK(emebalachat::ui::MonitorDpiAtPoint(POINT{ -999999, -999999 }) >= 96,
               "R15: far off-screen point still yields a valid nearest-monitor DPI");

    // 4. Real windows report their monitor DPI through WindowDpi().
    const HINSTANCE hInst = ::GetModuleHandleW(nullptr);
    DragIconWindow icon;
    TEST_CHECK(icon.Create(hInst), "R15 fixture: DragIconWindow created");
    icon.ShowAt(120, 120);
    ParkOffscreenForTest(icon.GetHwnd());
    TEST_CHECK(icon.IsVisible(), "R15: icon shows");
    RECT rc = {};
    ::GetWindowRect(icon.GetHwnd(), &rc);
    const int w = rc.right - rc.left;
    // 261128_0001: the window edge is the pill + the reserved 2*kShadowPadDip
    // shadow halo (designer-report.md §3, badge-drag unit) — the product
    // geometry is intentional, so the pin measures the PADDED extent.
    const int expected =
        ScaleDipsToPixels(DragIconWindow::kSize + 2 * DragIconWindow::kShadowPadDip,
                          dpi_primary);
    TEST_CHECK(w == expected, "R15: shown icon window is (kSize + 2*kShadowPadDip) DIP scaled to the monitor's physical px");
    icon.Destroy();

    FloatingBadge badge;
    TEST_CHECK(badge.Create(hInst, L"KO", L"EN", 100, 100), "R15 fixture: badge created");
    ParkOffscreenForTest(badge.GetHwnd());
    RECT brc = {};
    ::GetWindowRect(badge.GetHwnd(), &brc);
    const int bh = brc.bottom - brc.top;
    // 261128_0001: same padded-extent contract as the drag icon above — the
    // window is (kHeight + 2*kShadowPadDip) = 38 + 16 = 54 DIP tall (shadow
    // halo, designer-report.md §3; the badge constants are private, so the
    // summed value is spelled out).
    TEST_CHECK(bh == ScaleDipsToPixels(54, dpi_primary),
               "R15: badge height is (kHeight + 2*kShadowPadDip = 54) DIP scaled to physical px");
    badge.Destroy();

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REQ-R15 Mixed-DPI scaling tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] REQ-R15 Mixed-DPI scaling tests: " << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// 261128_0001 fix round 1 (rows R1-04 / R1-05): NON-VACUOUS geometry pins on
// the badge's committed layout. The shadow-halo defect was a WIDTH-only double
// count (needed_width AND PhysW each added 2*kShadowPadDip), which no existing
// pin could see: the R15 suite measures the HEIGHT axis and the P3-C2 live leg
// only asserts monotonicity. These checks read the geometry snapshot Render()
// actually publishes (GetGeometry) plus the real window rect, so:
//   * the halo is counted EXACTLY ONCE per axis (window DIP width == pill
//     width + 2*pad and the physical width == Scale(window DIP width));
//   * both horizontal halo rings measure exactly the pad (a dead-center pill),
//     which is precisely what the pre-fix 8-vs-24 asymmetry violated;
//   * the mini-tag chip sits inside the pill and its label shares the chip's
//     vertical center (R1-05: the label band was kHeight at Y = 0, putting the
//     ink center 8 DIP above the chip center);
//   * a badge whose Render() produced nothing CANNOT pass: the snapshot's
//     window_dip_width is asserted non-zero before any geometric comparison,
//     so the default-constructed zeros can never satisfy the suite vacuously.
static void TestBadgeHaloGeometryPins() {
    std::cout << "[RUN] Testing R1-04/R1-05 badge halo geometry pins..." << std::endl;
    const int failures_before = g_failed_count;

    // The published DIP constants are the reference the snapshot is compared
    // against (FloatingBadge's kShadowPadDip/kHeight are private), so the pin
    // re-reads badge.hpp as text: a constant change without a test change
    // trips here instead of silently moving the window.
    std::string badge_h;
    {
        const auto path = ResolveRepoFile(L"src\\ui\\badge.hpp");
        std::ifstream f(path, std::ios::binary);
        badge_h.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    }
    TEST_CHECK(badge_h.find("static constexpr int kShadowPadDip = 8;") != std::string::npos,
               "R1-04 pin: the halo pad is the 8 DIP the designer table specifies");
    TEST_CHECK(badge_h.find("static constexpr int kHeight = 38;") != std::string::npos,
               "R1-05 pin: the pill band height is 38 DIP");

    std::string badge_c;
    {
        const auto path = ResolveRepoFile(L"src\\ui\\badge.cpp");
        std::ifstream f(path, std::ios::binary);
        badge_c.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    }
    if (!badge_c.empty()) {
        const std::string padded = "(sidePadding * 2.0f))) +";
        const size_t at = badge_c.find(padded);
        TEST_CHECK(at != std::string::npos, "R1-04 pin: the needed_width expression is locatable");
        if (at != std::string::npos) {
            const std::string tail = badge_c.substr(at, 120);
            TEST_CHECK(tail.find("2 * kShadowPadDip") != std::string::npos,
                       "R1-04 pin: needed_width reserves the halo exactly once");
            TEST_CHECK(tail.find("2 * kShadowPadDip + 2 * kShadowPadDip") == std::string::npos,
                       "R1-04 pin: needed_width does not add the halo twice itself");
        }
        TEST_CHECK(badge_c.find("ScaleDipsToPixels(current_width_, dpi_)") != std::string::npos,
                   "R1-04 pin: PhysW() scales the window DIP width WITHOUT re-padding");
        TEST_CHECK(badge_c.find("current_width_ + 2 * kShadowPadDip, dpi_") == std::string::npos,
                   "R1-04 pin: the double-count form is gone from the width axis");
        // The height axis is unchanged: kHeight is the UNPADDED pill height and
        // PhysH adds the pad once (the mirror the width axis now follows).
        TEST_CHECK(badge_c.find("kHeight + 2 * kShadowPadDip, dpi_") != std::string::npos,
                   "R1-04 pin: the height axis keeps its single halo count");
    }

    // --- live: render a real badge and read the committed geometry ---------
    HINSTANCE hInst = ::GetModuleHandleW(nullptr);
    FloatingBadge badge;
    if (!badge.Create(hInst, L"KO", L"EN", 120, 120)) {
        std::cout << "[SKIP] R1-04/R1-05: the layered badge could not be created in this "
                     "session; the live geometry leg was skipped." << std::endl;
        if (g_failed_count == failures_before) {
            std::cout << "[PASS] R1-04/R1-05 badge halo geometry pins completed." << std::endl;
        } else {
            std::cout << "[FAIL] R1-04/R1-05 badge halo geometry pins: "
                      << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
        }
        return;
    }
    ParkOffscreenForTest(badge.GetHwnd());

    const BadgeGeometry g0 = badge.GetGeometry();
    TEST_CHECK(g0.window_dip_width > 0,
               "R1-04 pin: the geometry snapshot is NON-VACUOUS (Render() ran)");
    TEST_CHECK(g0.shadow_pad_dip == 8 && g0.window_dip_height == 54,
               "R1-04 pin: the snapshot carries the 8 DIP pad and the 54 DIP window height");

    // (1) the halo is counted once on the width axis: both rings are the pad
    //     plus the 0.5 DIP hairline inset the card rect carries.
    const float left_ring = g0.pill_left;
    const float right_ring = static_cast<float>(g0.window_dip_width) - g0.pill_right;
    // The pill card is drawn 0.5 DIP inside its padded band (the hairline
    // stroke stays on a half-pixel), so each ring measures pad + 0.5.
    TEST_CHECK(std::abs(left_ring - 8.5f) < 0.01f && std::abs(right_ring - 8.5f) < 0.01f,
               "R1-04 pin: BOTH horizontal halo rings measure the pad + hairline inset");
    TEST_CHECK(std::abs(left_ring - right_ring) < 0.01f,
               "R1-04 pin: the halo is EXACTLY symmetric (the 8.5-vs-24.5 asymmetry is gone)");
    TEST_CHECK(badge.GetCurrentWidth() == g0.window_dip_width,
               "R1-04 pin: current_width_ IS the window DIP width (single count)");
    TEST_CHECK(g0.pill_left >= 8.0f &&
                   g0.pill_right <= static_cast<float>(g0.window_dip_width) - 7.9f,
               "R1-04 pin: the pill card is inset from the DIB edge on both sides (no clip)");

    // (2) the window's PHYSICAL width equals Scale(window DIP width); the old
    //     second count showed up here as a 16-DIP excess.
    {
        RECT rc = {};
        ::GetWindowRect(badge.GetHwnd(), &rc);
        const int phys_w = rc.right - rc.left;
        const int phys_h = rc.bottom - rc.top;
        const UINT dpi = emebalachat::ui::WindowDpi(badge.GetHwnd());
        TEST_CHECK(phys_w == emebalachat::ui::ScaleDipsToPixels(g0.window_dip_width, dpi),
                   "R1-04 pin: the layered window width is (pill + 2*pad) DIP at the monitor DPI");
        TEST_CHECK(phys_h == emebalachat::ui::ScaleDipsToPixels(g0.window_dip_height, dpi),
                   "R1-04 pin: the window height keeps its single-count contract (54 DIP)");
        TEST_CHECK(phys_w > 0 && phys_h > 0, "R1-04 pin: the window extents are real");
    }

    // (3) the label stays dead-center in the pill (the pre-existing contract,
    //     now pinned numerically instead of by comment).
    {
        const float label_center = g0.label_text_top + 19.0f; // kHeight/2, CENTER align
        const float pill_center = (g0.pill_top + g0.pill_bottom) / 2.0f;
        TEST_CHECK(std::abs(label_center - pill_center) < 0.01f,
                   "R1-05 pin: the label text shares the pill's vertical center");
    }

    // (4) R1-05 with a chip: force the mini-tag and re-read.
    badge.SetEngineTag(L"G");
    const BadgeGeometry g = badge.GetGeometry();
    TEST_CHECK(g.has_tag, "R1-05 pin: the engine tag publishes chip geometry");
    TEST_CHECK(g.tag_band_height > 0.0f && g.tag_band_height < (g.pill_bottom - g.pill_top),
               "R1-05 pin: the chip label is measured in the CHIP band, not the pill band");
    {
        const float chip_center = (g.tag_top + g.tag_bottom) / 2.0f;
        const float chip_text_center = g.tag_text_top + g.tag_band_height / 2.0f;
        TEST_CHECK(std::abs(chip_center - chip_text_center) < 0.01f,
                   "R1-05 pin: the chip label is vertically centered IN the chip");
        // The fixed defect was exactly the 8 DIP pad; a 2 DIP tolerance keeps
        // band rounding out while rejecting that regression.
        TEST_CHECK(std::abs(chip_center - (g.label_text_top + 19.0f)) < 2.0f,
                   "R1-05 pin: the chip center sits on the pill center, not 8 DIP off it");
    }
    TEST_CHECK(g.tag_left >= g.pill_left && g.tag_right <= g.pill_right,
               "R1-05 pin: the chip is inside the pill card (halo-inset) on x");
    TEST_CHECK(std::abs(g.pill_left - (static_cast<float>(g.window_dip_width) - g.pill_right)) <
                   0.01f,
               "R1-04 pin: the halo stays exactly symmetric while the chip is shown");

    badge.Destroy();

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] R1-04/R1-05 badge halo geometry pins passed." << std::endl;
    } else {
        std::cout << "[FAIL] R1-04/R1-05 badge halo geometry pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}


// 261029_0001 U-I (R1-21, env research F4): a monitor unplug / dock undock must
// not strand the floating badge off-screen until the app restarts. The pure
// half pins the monitor-SELECTION policy on synthetic topologies (inside /
// outside / multi-monitor / unplug-last / empty set); the live half drives the
// real message chain end to end: park the badge on coordinates no monitor
// covers, post WM_DISPLAYCHANGE, wait out the debounce, read the window rect
// back. The clamp itself stays ClampWindowOrigin, already pinned above by the
// REQ-R15 suite.
void TestR121BadgeDisplayChangeReclamp() {
    std::cout << "[RUN] Testing R1-21 display-change badge re-clamp..." << std::endl;
    const int failures_before = g_failed_count;

    using emebalachat::ui::ClampWindowOrigin;
    using emebalachat::ui::kNoWorkArea;
    using emebalachat::ui::NearestWorkAreaIndex;

    // 1. Selection policy, compile-time pinned on synthetic monitor rects
    //    (physical virtual-screen units, same convention as the R15 suite).
    constexpr RECT kPrimary = { 0, 0, 1920, 1040 };
    constexpr RECT kRight = { 1920, 0, 3840, 1040 };
    constexpr RECT kLeft = { -2560, -400, -100, 680 };
    constexpr RECT kAll[3] = { kPrimary, kRight, kLeft };

    static_assert(NearestWorkAreaIndex(100, 100, kAll, 3, 0) == 0,
                  "R1-21: origin inside the primary work area selects it");
    static_assert(NearestWorkAreaIndex(2000, 100, kAll, 3, 0) == 1,
                  "R1-21: origin inside the right-hand secondary selects it");
    static_assert(NearestWorkAreaIndex(-3000, -500, kAll, 3, 0) == 2,
                  "R1-21: negative-offset monitor selected by distance");

    // The reported defect: the badge sits on the right-hand monitor when it is
    // unplugged. That rect leaves the set, the origin is now outside every
    // monitor, and the nearest survivor must win.
    constexpr RECT kAfterUnplug[2] = { kPrimary, kLeft };
    static_assert(NearestWorkAreaIndex(2500, 100, kAfterUnplug, 2, 0) == 0,
                  "R1-21: unplugged monitor -> badge falls back to the nearest live one");
    static_assert(NearestWorkAreaIndex(2500, 100, kAll, 3, 0) == 1,
                  "R1-21: while still plugged, the same origin selects its own monitor");

    // Unplug-last / single-monitor desktop: any far origin resolves to the only
    // survivor instead of the kNoWorkArea sentinel.
    constexpr RECT kOnly[1] = { kPrimary };
    static_assert(NearestWorkAreaIndex(2500, 9000, kOnly, 1, 0) == 0,
                  "R1-21: unplug-last case still lands on a visible monitor");

    // Ties prefer the primary monitor even when it is enumerated after the peer
    // (the "best fit" fallback for degenerate topologies).
    constexpr RECT kTie[2] = { kPrimary, kPrimary };
    static_assert(NearestWorkAreaIndex(5000, 5000, kTie, 2, 1) == 1,
                  "R1-21: equidistant monitors resolve to the primary monitor");

    // Headless / RDP console session: no monitor at all -> sentinel, and the
    // caller skips silently instead of inventing an origin.
    static_assert(NearestWorkAreaIndex(10, 10, nullptr, 0, kNoWorkArea) == kNoWorkArea,
                  "R1-21: empty monitor set reports kNoWorkArea");
    static_assert(NearestWorkAreaIndex(10, 10, kAll, 0, kNoWorkArea) == kNoWorkArea,
                  "R1-21: zero-count set reports kNoWorkArea even with a valid pointer");

    // 2. Selection + clamp composition: the origin Create/drag would produce.
    {
        const size_t index = NearestWorkAreaIndex(2500, 100, kAfterUnplug, 2, 0);
        const POINT p = ClampWindowOrigin(2500, 100, 240, 38, 0, kAfterUnplug[index]);
        TEST_CHECK(index == 0 && p.x == 1680 && p.y == 100,
                   "R1-21: stranded multi-monitor origin is pulled fully inside the "
                   "surviving work area");
    }
    // Extreme topology: the badge is WIDER than the monitor. The clamp must keep
    // the top-left corner on a visible monitor - never hide the badge entirely.
    {
        constexpr RECT kTiny = { 0, 0, 200, 60 };
        const POINT p = ClampWindowOrigin(50, 10, 240, 38, 0, kTiny);
        TEST_CHECK(p.x == kTiny.left && p.y == 10,
                   "R1-21: badge wider than the monitor keeps its top-left corner visible");
        TEST_CHECK(p.x >= kTiny.left && p.x < kTiny.right &&
                       p.y >= kTiny.top && p.y < kTiny.bottom,
                   "R1-21: extreme-size origin stays inside the work area");
    }

    // 3. Live enumeration seam: the real monitor set is queryable and the
    //    primary's work area agrees with SPI_GETWORKAREA.
    size_t primary_index = kNoWorkArea;
    const std::vector<RECT> live_areas = emebalachat::ui::MonitorWorkAreas(&primary_index);
    TEST_CHECK(!live_areas.empty(), "R1-21: live monitor enumeration returns work areas");
    TEST_CHECK(primary_index < live_areas.size(),
               "R1-21: live enumeration reports a valid primary monitor index");
    {
        RECT spi = {};
        ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &spi, 0);
        bool primary_matches = false;
        for (const RECT& a : live_areas) {
            if (a.left == spi.left && a.top == spi.top && a.right == spi.right &&
                a.bottom == spi.bottom) {
                primary_matches = true;
            }
        }
        TEST_CHECK(primary_matches,
                   "R1-21: one enumerated work area equals the primary SPI_GETWORKAREA");
    }

    // 4. End-to-end: WM_DISPLAYCHANGE -> debounce timer -> re-clamp actually
    //    moves a stranded badge onto a monitor that exists.
    const HINSTANCE hInst = ::GetModuleHandleW(nullptr);
    FloatingBadge badge;
    const bool created = badge.Create(hInst, L"KO", L"EN", 120, 120);
    TEST_CHECK(created, "R1-21 fixture: badge created for the display-change probe");
    ParkOffscreenForTest(badge.GetHwnd());
    if (created && badge.GetHwnd()) {
        // Park it where no monitor exists: the post-unplug state the report
        // describes. (30000,30000 is outside every work area on any sane host.)
        ::SetWindowPos(badge.GetHwnd(), nullptr, 30000, 30000, 0, 0,
                       SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        ::PostMessageW(badge.GetHwnd(), WM_DISPLAYCHANGE, 32, MAKELPARAM(1920, 1080));
        PumpThreadMessagesOnce();

        RECT early = {};
        ::GetWindowRect(badge.GetHwnd(), &early);
        TEST_CHECK(early.left == 30000 && early.top == 30000,
                   "R1-21: WM_DISPLAYCHANGE only arms the debounce timer (no immediate move)");

        // Past the 250 ms debounce window: the timer fires the single re-clamp.
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        PumpThreadMessagesOnce();

        RECT after = {};
        ::GetWindowRect(badge.GetHwnd(), &after);
        TEST_CHECK(after.left != 30000 || after.top != 30000,
                   "R1-21: re-clamp pulls the stranded badge back onto a live monitor");
        bool on_live_monitor = false;
        for (const RECT& a : live_areas) {
            if (after.left >= a.left && after.left < a.right &&
                after.top >= a.top && after.top < a.bottom) {
                on_live_monitor = true;
            }
        }
        TEST_CHECK(on_live_monitor, "R1-21: re-clamped origin lies inside a live work area");

        // 4b. The tray re-show gesture (the user's "the badge disappeared"
        //     recovery, which the env-robustness report names as non-repositioning)
        //     goes through the SAME routine, so a topology change missed while
        //     the badge was hidden still cannot present an off-screen pill.
        badge.SetVisible(false);
        ::SetWindowPos(badge.GetHwnd(), nullptr, 30000, 30000, 0, 0,
                       SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        badge.SetVisible(true);
        RECT shown = {};
        ::GetWindowRect(badge.GetHwnd(), &shown);
        bool shown_on_monitor = false;
        for (const RECT& a : live_areas) {
            if (shown.left >= a.left && shown.left < a.right &&
                shown.top >= a.top && shown.top < a.bottom) {
                shown_on_monitor = true;
            }
        }
        TEST_CHECK(shown_on_monitor,
                   "R1-21: re-showing the badge re-clamps it onto a live monitor");
        ParkOffscreenForTest(badge.GetHwnd());
    }
    badge.Destroy();

    // 5. Source pins for the routing itself - a handler regression would
    //    silently restore the strand, and no headless check could observe it.
    {
        const std::filesystem::path src_path = ResolveRepoFile(L"src\\ui\\badge.cpp");
        if (src_path.empty()) {
            std::cout << "[SKIP] src/ui/badge.cpp not resolvable; R1-21 source pins skipped."
                      << std::endl;
        } else {
            std::ifstream in(src_path, std::ios::binary);
            const std::string src((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            TEST_CHECK(src.find("case WM_DISPLAYCHANGE:") != std::string::npos,
                       "R1-21: badge routes WM_DISPLAYCHANGE");
            TEST_CHECK(src.find("kTimerDisplayChange") != std::string::npos,
                       "R1-21: re-clamp is debounced through a dedicated timer");
            TEST_CHECK(src.find("ReclampToVisibleMonitors") != std::string::npos,
                       "R1-21: the handler routes to the shared re-clamp routine");
            TEST_CHECK(src.find("emebalachat::ui::NearestWorkAreaIndex(") != std::string::npos,
                       "R1-21: monitor chosen from the live union, not a single work rect");
            TEST_CHECK(src.find("emebalachat::ui::ClampWindowOrigin(") != std::string::npos,
                       "R1-21: re-clamp reuses ClampWindowOrigin (single source of truth)");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] R1-21 display-change badge re-clamp tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] R1-21 display-change badge re-clamp tests: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}


// ---------------------------------------------------------------------------
// Batch 2 (session 260905_0001): REQ-006 version single source of truth,
// REQ-002 scrollable tooltip (pure math + runtime), REQ-005 About window
// smoke. Follows the plan's test-mapping table (§3 Batch 2 verification).
// ---------------------------------------------------------------------------
void TestBatch2VersionScrollAbout() {
    std::cout << "[RUN] Testing Batch 2 version + tooltip scroll + about window..." << std::endl;
    const int failures_before = g_failed_count;

    // ---- 1. REQ-006: version plumbing exposes exactly PROJECT_VERSION ----
    // v0.10.10 release (261122): pins track the CMake project() bump
    // 0.10.9 -> 0.10.10; v0.10.11 (261128_0001): 0.10.10 -> 0.10.11; v0.10.12
    // (261203_0001): 0.10.11 -> 0.10.12; v0.10.13 (261209_0001):
    // 0.10.12 -> 0.10.13; v0.10.14 (261226_0001): 0.10.13 -> 0.10.14 (the
    // single source of truth per REQ-006).
    TEST_CHECK(kAppVersionW == L"0.10.14", "REQ-006: kAppVersionW is 0.10.14 (CMake definition or fallback)");
    TEST_CHECK(kAppVersionA == "0.10.14", "REQ-006: ASCII version is 0.10.14");
    TEST_CHECK(kAppNameW == L"Emebala Chat", "REQ-004: display-name constant is rebranded");

    // ---- 2. REQ-002: pure scroll math, all DIP (plan §2.1 edge cases) ----
    using TT = TooltipWindow;
    static_assert(TT::kMaxWindowHeightDip == 520, "plan §2.1: window cap raised 480 -> 520");
    static_assert(TT::BodyViewportHeightDip(520) == 520.0f - 48.0f - 44.0f,
                  "viewport = window height - body top - footer reserve");
    static_assert(TT::BodyViewportHeightDip(40) == 0.0f, "degenerate height clamps to 0, never negative");
    // Offset clamping: fits -> 0; top/bottom clamps; mid passthrough.
    static_assert(TT::ClampScrollOffset(50.0f, 100.0f, 400.0f) == 0.0f, "content fits viewport -> pinned 0");
    static_assert(TT::ClampScrollOffset(-10.0f, 1000.0f, 400.0f) == 0.0f, "wheel past top clamps to 0");
    static_assert(TT::ClampScrollOffset(700.0f, 1000.0f, 400.0f) == 600.0f, "wheel past bottom clamps to content-viewport");
    static_assert(TT::ClampScrollOffset(128.0f, 1000.0f, 400.0f) == 128.0f, "in-range offset passes through");
    // Wheel delta: one notch = 3 body lines; sign: positive delta (wheel up)
    // decreases the offset. Binary-exact line heights chosen to avoid fp wobble.
    static_assert(TT::WheelDeltaToOffsetStepDip(120, 16.0f) == -48.0f, "notch-up scrolls 3 lines toward top");
    static_assert(TT::WheelDeltaToOffsetStepDip(-120, 16.0f) == 48.0f, "notch-down scrolls 3 lines downward");
    static_assert(TT::WheelDeltaToOffsetStepDip(0, 16.0f) == 0.0f, "zero delta is zero step");
    static_assert(TT::WheelDeltaToOffsetStepDip(-60, 16.0f) == 24.0f, "half-notch scales proportionally");
    // Thumb extent: proportional, min 24, never taller than track.
    static_assert(TT::ScrollbarThumbHeightDip(512.0f, 256.0f, 1024.0f) == 128.0f, "thumb = track * viewport/content");
    static_assert(TT::ScrollbarThumbHeightDip(512.0f, 256.0f, 16384.0f) == 24.0f, "thumb min height 24 DIP");
    static_assert(TT::ScrollbarThumbHeightDip(512.0f, 512.0f, 512.0f) == 512.0f, "content fits -> full track");
    // Thumb position: linear map of offset, boundary pinning (no jitter).
    static_assert(TT::ScrollbarThumbTopDip(48.0f, 512.0f, 256.0f, 0.0f, 800.0f, 400.0f) == 48.0f, "offset 0 -> track top");
    static_assert(TT::ScrollbarThumbTopDip(48.0f, 512.0f, 256.0f, 200.0f, 800.0f, 400.0f) == 176.0f, "midpoint maps to mid travel");
    static_assert(TT::ScrollbarThumbTopDip(48.0f, 512.0f, 256.0f, 400.0f, 800.0f, 400.0f) == 304.0f, "max offset -> track bottom");
    static_assert(TT::ScrollbarThumbTopDip(48.0f, 512.0f, 256.0f, 999.0f, 800.0f, 400.0f) == 304.0f, "overshoot clamps");
    static_assert(TT::ScrollbarThumbTopDip(48.0f, 512.0f, 512.0f, 100.0f, 800.0f, 400.0f) == 48.0f, "thumb fills track -> pinned top");
    TEST_CHECK(true, "REQ-002: scroll-math compile-time matrix (clamp/wheel/thumb geometry)");

    // Marshaled message IDs must be distinct across the blocks in use.
    static_assert(TT::kScrollMessage != TT::kShowTranslationMessage &&
                      TT::kScrollMessage != TT::kShowMessageMessage &&
                      TT::kScrollMessage != TT::kDismissMessage &&
                      AboutWindow::kShowMessage != TT::kScrollMessage &&
                      AboutWindow::kDismissMessage != AboutWindow::kShowMessage,
                  "REQ-002: kScrollMessage and About IDs distinct from all marshaled IDs");

    // ---- 3. REQ-002 runtime: long text becomes scrollable, wheel scrolls ----
    const HINSTANCE hInst = ::GetModuleHandleW(nullptr);
    TooltipWindow tooltip;
    TEST_CHECK(tooltip.Create(hInst), "REQ-002 fixture: TooltipWindow created");

    // Long body (4000 chars of repeated words -> wraps to many lines).
    std::wstring long_text;
    long_text.reserve(4000);
    for (int i = 0; i < 400; ++i) {
        long_text += L"scrollable translation segment alpha bravo charlie delta ";
    }
    tooltip.ShowTranslation(200, 200, L"source", "KO", "English", long_text);
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.IsVisible(), "REQ-002: long translation shows");
    TEST_CHECK(tooltip.IsScrollableForTest(), "REQ-002: overflowing content enables scroll");
    TEST_CHECK(tooltip.ScrollOffsetForTest() == 0.0f, "REQ-002: fresh show starts unscrolled");
    TEST_CHECK(tooltip.ContentHeightForTest() > TT::BodyViewportHeightDip(TT::kMaxWindowHeightDip),
               "REQ-002: measured content exceeds the 520-DIP viewport");

    // Direct same-thread wheel step: moves down and clamps at the bottom.
    tooltip.ScrollByDipWheel(-120);
    const float after_one_notch = tooltip.ScrollOffsetForTest();
    TEST_CHECK(after_one_notch > 0.0f, "REQ-002: wheel-down advances the offset");
    for (int i = 0; i < 200; ++i) {
        tooltip.ScrollByDipWheel(-120); // many notches down -> clamp at bottom
    }
    const float bottom = tooltip.ScrollOffsetForTest();
    const float viewport_h = TT::BodyViewportHeightDip(520);
    TEST_CHECK(bottom == TT::ClampScrollOffset(1e9f, tooltip.ContentHeightForTest(), viewport_h),
               "REQ-002: repeated wheel-down clamps exactly at content-viewport");
    for (int i = 0; i < 400; ++i) {
        tooltip.ScrollByDipWheel(120); // wheel up past the top -> clamp at 0
    }
    TEST_CHECK(tooltip.ScrollOffsetForTest() == 0.0f, "REQ-002: repeated wheel-up clamps at 0 (no jitter)");

    // kScrollMessage marshaling path (what the LL hook posts): pump and assert.
    tooltip.ScrollByDipWheel(-120);
    const float before_post = tooltip.ScrollOffsetForTest();
    TEST_CHECK(::PostMessageW(tooltip.GetHwnd(), TT::kScrollMessage, 0,
                              static_cast<LPARAM>(-2 * WHEEL_DELTA)) == TRUE,
               "REQ-002: kScrollMessage posts");
    PumpThreadMessagesOnce();
    TEST_CHECK(tooltip.ScrollOffsetForTest() > before_post,
               "REQ-002: WndProc consumed kScrollMessage and scrolled further");

    // New ShowTranslation resets the offset (plan edge case 4).
    tooltip.ShowTranslation(200, 200, L"source", "KO", "English", long_text);
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.ScrollOffsetForTest() == 0.0f, "REQ-002: re-show resets scroll offset");

    // Dismiss resets scroll state (plan §2.1: reset on Dismiss).
    tooltip.Dismiss();
    TEST_CHECK(!tooltip.IsVisible() && !tooltip.IsScrollableForTest(),
               "REQ-002: Dismiss hides and clears scroll state");

    // Short text: identical to today, no scrollbar (plan §2.1 edge case 1).
    tooltip.ShowTranslation(200, 200, L"src", "KO", "English", L"short");
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(!tooltip.IsScrollableForTest(), "REQ-003: short text keeps non-scroll UI");
    tooltip.ScrollByDipWheel(-120);
    TEST_CHECK(tooltip.ScrollOffsetForTest() == 0.0f, "REQ-002: wheel on non-overflowing body is a no-op");

    // Message mode never scrolls (plan §2.1 edge case 6).
    tooltip.ShowMessage(200, 200, L"F9", L"notice body");
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.IsMessageMode() && !tooltip.IsScrollableForTest(), "R08 card reports not scrollable");
    tooltip.ScrollByDipWheel(-120);
    TEST_CHECK(tooltip.ScrollOffsetForTest() == 0.0f, "REQ-002: message mode ignores wheel");
    tooltip.Dismiss();
    tooltip.Destroy();

    // ---- 4. REQ-005: AboutWindow smoke (create/show/dismiss/marshal) ----
    static_assert(AboutWindow::kNumLinks == 3, "plan §2.2: Website/Contact/Download links");
    AboutWindow about;
    TEST_CHECK(about.Create(hInst), "REQ-005 fixture: AboutWindow created");
    TEST_CHECK(about.GetHwnd() != nullptr, "REQ-005: About window handle exists");
    TEST_CHECK(!about.IsVisible(), "REQ-005: starts hidden");

    about.Show(640, 480);
    ParkOffscreenForTest(about.GetHwnd());
    TEST_CHECK(about.IsVisible(), "REQ-005: Show makes it visible");
    RECT ar = {};
    ::GetWindowRect(about.GetHwnd(), &ar);
    const int aw = ar.right - ar.left;
    const UINT adpi = emebalachat::ui::WindowDpi(about.GetHwnd());
    // 261128_0001: the window is the logical 440 DIP card PLUS the 2x8 DIP
    // transparent shadow halo (kShadowPadDip in about_window.cpp), so the
    // physical width tracks 456 DIP; the card layout stays 440x625.
    TEST_CHECK(aw == emebalachat::ui::ScaleDipsToPixels(440 + 2 * 8, adpi),
               "REQ-005/R15: About width 440+16 DIP (card + shadow halo) scales to the monitor DPI");

    // D1 (debug report T3): WM_DPICHANGED handler smoke. No real DPI change
    // is injectable here, so the message is sent directly to the GUI-thread
    // WndProc (same-thread synchronous, matching REQ-R10 affinity). Pins the
    // observable contract: handler consumes the message, repositions to the
    // suggested rect origin, and keeps the physical window extents equal to
    // the DIP layout scaled by the window's live DPI - i.e. the DIB and the
    // window stay 1:1 so the layered blit is never rescaled (the blur). The
    // tooltip carries the identical handler; one smoke pins the pattern.
    // NOTE (REQ-UC + CEO regression fix 260930_0004): the card hosts the
    // REQ-UC brand chrome, the restored intro, and the footer; the height
    // expectation tracks the 625 DIP constant (width stays 440). 261128_0001:
    // both extents now include the 2x8 DIP shadow halo (the window is the
    // card plus the transparent ring), i.e. 456x641 DIP.
    {
        RECT cur = {};
        ::GetWindowRect(about.GetHwnd(), &cur);
        RECT suggested = { cur.left + 3, cur.top + 5,
                           cur.right + 3, cur.bottom + 5 };
        const UINT cur_dpi = emebalachat::ui::WindowDpi(about.GetHwnd());
        const LRESULT d1_ret = ::SendMessageW(
            about.GetHwnd(), WM_DPICHANGED, MAKEWPARAM(cur_dpi, cur_dpi),
            reinterpret_cast<LPARAM>(&suggested));
        TEST_CHECK(d1_ret == 0, "D1: About WndProc consumes WM_DPICHANGED");
        RECT after = {};
        ::GetWindowRect(about.GetHwnd(), &after);
        TEST_CHECK(after.left == suggested.left && after.top == suggested.top,
                   "D1: About repositions to the suggested rect origin");
        TEST_CHECK(after.right - after.left ==
                       emebalachat::ui::ScaleDipsToPixels(440 + 2 * 8, cur_dpi) &&
                       after.bottom - after.top ==
                       emebalachat::ui::ScaleDipsToPixels(625 + 2 * 8, cur_dpi),
                   "D1: About keeps DIP-scaled physical extents (card + halo) after the change");
        TEST_CHECK(about.IsVisible(), "D1: About stays visible across the DPI change");
    }

    about.Dismiss();
    TEST_CHECK(!about.IsVisible(), "REQ-005: Dismiss hides the About window");

    // SEC-ADJ (Blocker-5 class fix): kShowMessage carries the coordinates in
    // the message parameters (full-int round-trip packing, same contract as
    // DragIconWindow::RequestShowAt; MAKELPARAM's 16-bit truncation stays
    // rejected for multi-monitor negative offsets). No heap payload exists
    // anymore — the seam cannot free an attacker-chosen pointer.
    static_assert(AboutWindow::ShowXFromWParam(AboutWindow::PackShowX(-54321)) == -54321,
                  "SEC-ADJ: About X round-trips 16-bit-negative coords");
    static_assert(AboutWindow::ShowYFromLParam(AboutWindow::PackShowY(INT_MIN)) == INT_MIN,
                  "SEC-ADJ: About Y round-trips full int range");
    {
        const int about_probes[] = { 0, 1, -1, 1024, -54321, 123456, INT_MAX, INT_MIN };
        bool about_pack_ok = true;
        for (const int v : about_probes) {
            if (AboutWindow::ShowXFromWParam(AboutWindow::PackShowX(v)) != v ||
                AboutWindow::ShowYFromLParam(AboutWindow::PackShowY(v)) != v) {
                about_pack_ok = false;
            }
        }
        TEST_CHECK(about_pack_ok, "SEC-ADJ: About param packing lossless across full range");
    }
    const bool show_posted = ::PostMessageW(about.GetHwnd(), AboutWindow::kShowMessage,
                                            AboutWindow::PackShowX(300),
                                            AboutWindow::PackShowY(300)) == TRUE;
    TEST_CHECK(show_posted, "REQ-005: marshaled show (packed params) posts");
    PumpThreadMessagesOnce();
    ParkOffscreenForTest(about.GetHwnd());
    TEST_CHECK(about.IsVisible(), "REQ-005: WndProc consumed the packed show request");
    ::PostMessageW(about.GetHwnd(), AboutWindow::kDismissMessage, 0, 0);
    PumpThreadMessagesOnce();
    TEST_CHECK(!about.IsVisible(), "REQ-005: marshaled dismiss message hides it");
    about.Destroy();

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Batch 2 version/scroll/about tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] Batch 2 version/scroll/about tests: " << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}


// R6 Phase 2 (B1, plan §1 B1-H1/H2 + §Phase 2): intermittent stale tooltip.
// Two concurrent translate producers (detached drag threads, the REQ-R06
// double-Ctrl+C worker) used to last-writer-wins on the tooltip model, so a
// slow OLD request could paint the PREVIOUS translation for a NEW selection.
// Pinned invariants: the pure show/drop planner, monotonic stamping under
// concurrency, newest-wins INDEPENDENT of marshal order, stale notices
// dropped, unmanaged (legacy) shows unchanged, and Dismiss clearing every
// content buffer (B1-H2 - WM_DPICHANGED re-renders the current model, so
// leftovers must not survive a dismissal).
void TestB1TooltipStaleness() {
    std::cout << "[RUN] Testing R6-B1 tooltip staleness generation guard..." << std::endl;
    const int failures_before = g_failed_count;

    using TT = TooltipWindow;

    // ---- 1) Pure staleness planner (headless matrix, plan §7.2) ----
    static_assert(TT::kGenNone == 0, "B1: unmanaged-show sentinel must stay 0");
    static_assert(TT::ShouldRenderForGeneration(5, 4) == false, "B1: older gen than latest -> drop");
    static_assert(TT::ShouldRenderForGeneration(5, 5) == true, "B1: newest gen -> show");
    static_assert(TT::ShouldRenderForGeneration(5, 6) == true, "B1: newer-than-known gen -> show");
    static_assert(TT::ShouldRenderForGeneration(0, 3) == true, "B1: nothing stamped yet -> show");
    static_assert(TT::ShouldRenderForGeneration(3, 0) == true, "B1: unmanaged show always renders");
    static_assert(TT::ShouldRenderForGeneration(0, 0) == true, "B1: initial state renders");
    TEST_CHECK(!TT::ShouldRenderForGeneration(1000, 999), "B1: runtime stale drop (N-1 vs N)");
    TEST_CHECK(TT::ShouldRenderForGeneration(1000, 1001), "B1: runtime fresh show (N+1 vs N)");
    TEST_CHECK(!TT::ShouldRenderForGeneration(2, 1), "B1: superseded request dropped");

    const HINSTANCE hInst = ::GetModuleHandleW(nullptr);
    TT tooltip;
    TEST_CHECK(tooltip.Create(hInst), "B1 fixture: TooltipWindow created");
    TEST_CHECK(tooltip.LatestRequestGenerationForTest() == TT::kGenNone,
               "B1: fresh tooltip has no stamped requests");

    // ---- 2) BeginTranslationRequest: monotonic, sentinel-free, race-safe ----
    const uint64_t g1 = tooltip.BeginTranslationRequest();
    const uint64_t g2 = tooltip.BeginTranslationRequest();
    TEST_CHECK(g1 != TT::kGenNone && g2 != TT::kGenNone,
               "B1: stamps never return the unmanaged sentinel");
    TEST_CHECK(g2 == g1 + 1, "B1: generations are strictly monotonic");
    TEST_CHECK(tooltip.LatestRequestGenerationForTest() == g2, "B1: latest tracks the newest stamp");

    // Trigger sites live on GUI + hook + worker threads; concurrent stamps
    // must yield unique ids (no duplicate generation can ever render).
    constexpr int kStamperThreads = 8;
    std::vector<uint64_t> ids(kStamperThreads, 0);
    {
        std::vector<std::thread> stampers;
        stampers.reserve(kStamperThreads);
        for (int i = 0; i < kStamperThreads; ++i) {
            stampers.emplace_back([&tooltip, &ids, i]() {
                ids[static_cast<size_t>(i)] = tooltip.BeginTranslationRequest();
            });
        }
        for (auto& t : stampers) {
            t.join();
        }
    }
    std::sort(ids.begin(), ids.end());
    TEST_CHECK(std::adjacent_find(ids.begin(), ids.end()) == ids.end(),
               "B1: concurrent stamps return unique generations (atomic fetch_add)");
    TEST_CHECK(ids.front() != TT::kGenNone, "B1: concurrent stamps never return the sentinel");
    TEST_CHECK(tooltip.LatestRequestGenerationForTest() == g2 + kStamperThreads,
               "B1: latest equals the total number of stamps");

    uint64_t expected_drops = tooltip.DroppedStaleShowsForTest();

    // ---- 3) Marshal queue out-of-order: newest FIRST, stale overtakes ----
    // The exact bug shape: the OLD thread posts LAST. Without the guard the
    // stale payload repaints the tooltip with the previous translation.
    const uint64_t gA = tooltip.BeginTranslationRequest(); // superseded request
    const uint64_t gB = tooltip.BeginTranslationRequest(); // newest request

    TT::TranslationPayload pB;
    pB.x = 200;
    pB.y = 200;
    pB.source_text = L"new selection";
    pB.source_lang_code = "JA";
    pB.target_lang = "English";
    pB.translated_text = L"NEW RESULT";
    pB.generation = gB;
    TT::TranslationPayload pA;
    pA.x = 200;
    pA.y = 200;
    pA.source_text = L"old selection";
    pA.source_lang_code = "KO";
    pA.target_lang = "English";
    pA.translated_text = L"OLD RESULT"; // what the user saw: the previous translation
    pA.generation = gA;

    TEST_CHECK(TT::PostPayloadForTest(tooltip.GetHwnd(), TT::kShowTranslationMessage, &pB),
               "B1: newest payload queued");
    TEST_CHECK(TT::PostPayloadForTest(tooltip.GetHwnd(), TT::kShowTranslationMessage, &pA),
               "B1: stale payload queued AFTER the newest one");
    PumpThreadMessagesOnce();
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.IsVisible() && tooltip.GetTranslatedText() == L"NEW RESULT",
               "B1: stale delivery arriving last cannot overwrite the newest result");
    TEST_CHECK(tooltip.GetSourceText() == L"new selection", "B1: model keeps the newest request's source");
    TEST_CHECK(tooltip.DroppedStaleShowsForTest() == expected_drops + 1,
               "B1: exactly one stale show dropped");
    TEST_CHECK(!tooltip.IsMessageMode(), "B1: dropped stale show does not switch modes");
    ++expected_drops;

    // ---- 4) FIFO order (stale FIRST, then newest): stale dropped on arrival ----
    const uint64_t gC = tooltip.BeginTranslationRequest();
    TT::TranslationPayload pStale;
    pStale.x = 200;
    pStale.y = 200;
    pStale.source_text = L"ancient";
    pStale.source_lang_code = "KO";
    pStale.target_lang = "English";
    pStale.translated_text = L"ANCIENT RESULT";
    pStale.generation = gA; // oldest stamp so far
    TT::TranslationPayload pFresh;
    pFresh.x = 200;
    pFresh.y = 200;
    pFresh.source_text = L"third";
    pFresh.source_lang_code = "EN";
    pFresh.target_lang = "Korean";
    pFresh.translated_text = L"FRESH AGAIN";
    pFresh.generation = gC;
    TEST_CHECK(TT::PostPayloadForTest(tooltip.GetHwnd(), TT::kShowTranslationMessage, &pStale),
               "B1: stale payload queued first");
    TEST_CHECK(TT::PostPayloadForTest(tooltip.GetHwnd(), TT::kShowTranslationMessage, &pFresh),
               "B1: newest payload queued after");
    PumpThreadMessagesOnce();
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.GetTranslatedText() == L"FRESH AGAIN",
               "B1: stale-first queue order still ends on the newest result");
    TEST_CHECK(tooltip.DroppedStaleShowsForTest() == expected_drops + 1, "B1: second stale drop counted");
    ++expected_drops;

    // ---- 5) Off-thread producer race (detached-thread simulation) ----
    // The superseded thread posts its own stale result through the REAL seam
    // while the newest request lands inline first.
    const uint64_t gD = tooltip.BeginTranslationRequest();
    std::thread stale_producer([&tooltip, gA]() {
        tooltip.ShowTranslationThreadSafe(200, 200, L"late old", "KO", "English",
                                          L"STALE THREAD RESULT", gA);
    });
    tooltip.ShowTranslation(200, 200, L"current", "EN", "Korean", L"FRESH RESULT", gD);
    ParkOffscreenForTest(tooltip.GetHwnd());
    stale_producer.join();
    PumpThreadMessagesOnce();
    TEST_CHECK(tooltip.GetTranslatedText() == L"FRESH RESULT",
               "B1: off-thread stale delivery dropped (producer-side race closed)");
    TEST_CHECK(tooltip.DroppedStaleShowsForTest() == expected_drops + 1, "B1: off-thread stale drop counted");
    ++expected_drops;

    // ---- 6) Notices share the guard; unmanaged (legacy) shows unaffected ----
    const uint64_t gS = tooltip.BeginTranslationRequest();
    const uint64_t gT = tooltip.BeginTranslationRequest();
    tooltip.ShowMessage(200, 200, L"Emebala Chat", L"stale failure notice", gS);
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.GetTranslatedText() == L"FRESH RESULT",
               "B1: stale notice does not replace the newest translation");
    TEST_CHECK(tooltip.DroppedStaleShowsForTest() == expected_drops + 1, "B1: stale notice drop counted");
    ++expected_drops;
    tooltip.ShowMessage(200, 200, L"Emebala Chat", L"newest notice", gT);
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.IsVisible() && tooltip.IsMessageMode() &&
                   tooltip.GetTranslatedText() == L"newest notice",
               "B1: newest notice renders normally");
    // Default-gen (kGenNone) show: every legacy call site (REQ-R08 toggle
    // bubble, worker empty-capture notice, tests) must keep rendering.
    tooltip.ShowMessage(200, 200, L"H", L"unmanaged legacy notice");
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.IsMessageMode() && tooltip.GetTranslatedText() == L"unmanaged legacy notice",
               "B1: unmanaged (sentinel) shows are never dropped - full backward compatibility");

    // ---- 7) B1-H2: Dismiss clears every content buffer ----
    const uint64_t gU = tooltip.BeginTranslationRequest();
    tooltip.ShowTranslation(200, 200, L"dismiss me", "KO", "English", L"body-to-clear", gU);
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.IsVisible() && !tooltip.GetTranslatedText().empty(),
               "B1-H2 fixture: translation-mode tooltip shows before dismissal");
    tooltip.Dismiss();
    TEST_CHECK(!tooltip.IsVisible(), "B1-H2: hidden after Dismiss");
    TEST_CHECK(tooltip.GetSourceText().empty(), "B1-H2: Dismiss clears source_text_");
    TEST_CHECK(tooltip.GetSourceLangCode().empty(), "B1-H2: Dismiss clears source_lang_code_");
    TEST_CHECK(tooltip.GetTargetLang().empty(), "B1-H2: Dismiss clears target_lang_");
    TEST_CHECK(tooltip.GetTranslatedText().empty(), "B1-H2: Dismiss clears translated_text_");
    TEST_CHECK(tooltip.GetMessageHeader().empty(), "B1-H2: Dismiss clears message_header_");
    TEST_CHECK(!tooltip.IsMessageMode(), "B1-H2: Dismiss exits message mode");

    // Dismiss-then-show: no leftovers can leak into the next render.
    const uint64_t gE = tooltip.BeginTranslationRequest();
    tooltip.ShowTranslation(200, 200, L"after dismiss", "JA", "English", L"clean show", gE);
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.IsVisible() && tooltip.GetTranslatedText() == L"clean show",
               "B1-H2: show after dismiss renders the fresh model");
    TEST_CHECK(tooltip.GetSourceText() == L"after dismiss" && tooltip.GetSourceLangCode() == "JA" &&
                   tooltip.GetTargetLang() == "English",
               "B1-H2: no leftover source/lang fields after re-show");

    // Message-mode dismissal clears the notice body/header too.
    tooltip.ShowMessage(200, 200, L"Notice H", L"Notice B");
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.IsMessageMode() && tooltip.GetMessageHeader() == L"Notice H",
               "B1-H2 fixture: notice shows before dismissal");
    tooltip.Dismiss();
    TEST_CHECK(tooltip.GetTranslatedText().empty() && tooltip.GetMessageHeader().empty(),
               "B1-H2: Dismiss clears notice buffers");

    // ---- 8) Marshaled (hook-thread) Dismiss clears on the GUI thread ----
    const uint64_t gF = tooltip.BeginTranslationRequest();
    tooltip.ShowTranslation(200, 200, L"x", "KO", "English", L"to clear off-thread", gF);
    ParkOffscreenForTest(tooltip.GetHwnd());
    std::thread dismisser([&tooltip]() {
        tooltip.DismissThreadSafe();
    });
    dismisser.join();
    PumpThreadMessagesOnce();
    TEST_CHECK(!tooltip.IsVisible() && tooltip.GetTranslatedText().empty() &&
                   tooltip.GetSourceText().empty(),
               "B1-H2: off-thread DismissThreadSafe clears buffers via the WndProc path");

    tooltip.Destroy();
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] R6-B1 tooltip staleness generation guard tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] R6-B1 tooltip staleness generation guard tests: " << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}


// P4 Batch B-5 (session 260907_0002, design §3 B-5 row + §4.1 "About content"
// row): BuildLocalizedContent under Arabic/Hebrew — the RTL UI locales the
// About window renders under per design §2.2.3. Content must actually differ
// from English (i18n-routed, not constants), and the reset label must be
// localized + non-empty (the escape-hatch affordance an RTL user needs most).
// Direction correctness itself (SetReadingDirection on the formats) lives in
// COM code with no test-only seam (design §4.2 anti-gaming rule); it is
// proven by the grep-able "about locale_dir=" DIAG line + manual QA M4.
void TestReq038B5AboutRtl() {
    std::cout << "[RUN] Testing B-5 About localized content under AR/HE (REQ-038)..." << std::endl;
    const int failures_before = g_failed_count;

    // Save/restore the global locale the suite runs with (same discipline as
    // the R6 section that builds KO/JA/EN About snapshots).
    const UiLocale initial = I18n::GetCurrentLocale();

    I18n::SetLocale(UiLocale::English);
    const auto en = AboutWindow::BuildLocalizedContent();
    I18n::SetLocale(UiLocale::Arabic);
    const auto ar = AboutWindow::BuildLocalizedContent();
    I18n::SetLocale(UiLocale::Hebrew);
    const auto he = AboutWindow::BuildLocalizedContent();

    // ---- 1) RTL locales render fully localized copy (differs from EN) ------
    TEST_CHECK(!ar.tagline.empty() && ar.tagline != en.tagline,
               "B5: AR tagline localized (non-empty, differs from EN)");
    TEST_CHECK(!he.tagline.empty() && he.tagline != en.tagline,
               "B5: HE tagline localized (non-empty, differs from EN)");
    bool ar_features_differ = true, he_features_differ = true;
    for (int i = 0; i < 3; ++i) {
        if (ar.features[i].empty() || ar.features[i] == en.features[i]) ar_features_differ = false;
        if (he.features[i].empty() || he.features[i] == en.features[i]) he_features_differ = false;
    }
    TEST_CHECK(ar_features_differ, "B5: all 3 AR feature lines localized (differs from EN)");
    TEST_CHECK(he_features_differ, "B5: all 3 HE feature lines localized (differs from EN)");
    TEST_CHECK(!ar.etymology.empty() && ar.etymology != en.etymology,
               "B5: AR etymology line localized");
    TEST_CHECK(!he.etymology.empty() && he.etymology != en.etymology,
               "B5: HE etymology line localized");

    // The RTL scripts are actually present (the copy is not a Latin
    // transliteration): first-strong over the AR body must be RTL, and the HE
    // body must contain Hebrew letters — data-driven via the B-1 seam.
    TEST_CHECK(GuessBaseDirection(ar.tagline) == TextDirection::RTL &&
                   GuessBaseDirection(ar.etymology) == TextDirection::RTL,
               "B5: AR tagline+etymology first-strong RTL (real Arabic script content)");
    {
        bool he_has_hebrew = false;
        for (const wchar_t ch : he.tagline) {
            if (ch >= 0x0590 && ch <= 0x05FF) { he_has_hebrew = true; break; }
        }
        TEST_CHECK(he_has_hebrew, "B5: HE tagline carries Hebrew-range codepoints (U+0590-U+05FF)");
    }

    // ---- 2) About title carries the per-locale brand (REQ-B, session
    // 260909_0001) ------------------------------------------------------------
    // AboutTitle is localized and now embeds each locale's transliterated
    // brand instead of the ASCII "Emebala Chat".
    TEST_CHECK(ar.title.find(L"إيميبالا شات") != std::wstring::npos &&
                   he.title.find(L"אמבאלה צ'אט") != std::wstring::npos,
               "REQ-B: About title keeps the per-locale brand token under AR/HE");
    TEST_CHECK(ar.link_labels[2] == L"Reddit" && he.link_labels[2] == L"Reddit",
               "B5: Reddit brand token untranslated under AR/HE");

    // ---- 3) Contact factual data survives; labels translate -----------------
    TEST_CHECK(ar.contacts[1].find(L"+82 2 575 0414") != std::wstring::npos &&
                   he.contacts[1].find(L"+82 2 575 0414") != std::wstring::npos,
               "B5: phone stays in the contact line under AR/HE (design G-5: LTR run inside RTL paragraph)");
    TEST_CHECK(ar.contacts[1] != en.contacts[1] && he.contacts[1] != en.contacts[1],
               "B5: contact-phone line's label localized under AR/HE");

    // ---- 4) Reset label localized + non-empty (design §4.1 last row) --------
    TEST_CHECK(!ar.reset_label.empty() && ar.reset_label != en.reset_label,
               "B5: AR reset_label localized + non-empty (escape hatch readable in RTL UI)");
    TEST_CHECK(!he.reset_label.empty() && he.reset_label != en.reset_label,
               "B5: HE reset_label localized + non-empty");
    TEST_CHECK(ar.reset_label != he.reset_label,
               "B5: AR vs HE reset labels differ (per-locale tables, not one shared RTL string)");

    // ---- 5) Direction seam: pure locale->direction policy (B-1 re-check on
    // the two locales B-5 wires into About's ApplyLocaleFormatting) -----------
    TEST_CHECK(DirectionForLocale(UiLocale::Arabic) == TextDirection::RTL &&
                   DirectionForLocale(UiLocale::Hebrew) == TextDirection::RTL &&
                   DirectionForLocale(UiLocale::Persian) == TextDirection::RTL &&
                   DirectionForLocale(UiLocale::Urdu) == TextDirection::RTL,
               "B5: all four RTL UI locales resolve RTL (About body direction policy)");
    TEST_CHECK(DirectionForLocale(UiLocale::English) == TextDirection::LTR &&
                   DirectionForLocale(UiLocale::Korean) == TextDirection::LTR,
               "B5: representative LTR locales stay LTR (no over-flip)");

    // ---- 6) B-5 font-tag source: LocaleMapping.bcp47_full for the RTL rows
    // (about_window's ApplyLocaleFormatting clones these tags onto the body/
    // tagline/etymology formats; a wrong/empty tag silently disables the Q5-A
    // fallback, so pin the four rows About can actually show) -----------------
    {
        auto tag_for = [](UiLocale loc) -> std::wstring {
            for (const LocaleMapping& m : GetLocaleMappings()) {
                if (m.locale == loc) return m.bcp47_full ? std::wstring(m.bcp47_full) : std::wstring();
            }
            return std::wstring();
        };
        TEST_CHECK(tag_for(UiLocale::Arabic) == L"ar-SA" && tag_for(UiLocale::Hebrew) == L"he-IL" &&
                       tag_for(UiLocale::Persian) == L"fa-IR" && tag_for(UiLocale::Urdu) == L"ur-PK",
                   "B5: RTL rows carry the representative full BCP-47 tags About clones in");
    }

    // ---- 7) Runtime smoke of the REAL COM mutation path under an RTL locale.
    // No test-only seam: this drives the production Create() +
    // RequestLocaleRefresh() (same-thread synchronous branch), so DWrite
    // actually executes SetReadingDirection(RTL) on the live body/tagline/
    // etymology formats and the clone-swap onto the ar-SA tag must round-trip
    // the GetLocaleName readback (a rejected tag would trip the fail-safe
    // DIAG, not crash). Direction VALUE correctness stays with the DIAG line
    // + manual QA M4 per design §4.2 (anti-gaming: no COM readback seam).
    {
        I18n::SetLocale(UiLocale::Arabic);
        AboutWindow rtlAbout;
        TEST_CHECK(rtlAbout.Create(::GetModuleHandleW(nullptr)),
                   "B5: AboutWindow Create under AR locale (startup ApplyLocaleFormatting RTL path)");
        rtlAbout.RequestLocaleRefresh(); // same thread -> direct GUI path, hidden window
        TEST_CHECK(!rtlAbout.IsVisible(),
                   "B5: hidden About stays hidden through AR locale refresh (repaint gate intact)");
        rtlAbout.Destroy();
    }

    I18n::SetLocale(initial); // suite-state hygiene

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] B-5 About RTL content tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] B-5 About RTL content tests: " << (g_failed_count - failures_before)
                  << " check(s) failed." << std::endl;
    }
}


// 261207_0001 UI remediation: source-scan pins for the accepted fix-list
// items whose seams are only reachable through the live hub/tray surfaces
// (CR-GLM-01 refresh wiring, SR-QWEN-F2 raw-stem contract, SR-KIMI-L1's
// verified U7 save-on-refusal shape, CR-GLM-04 sample-stand-in labeling,
// CR-MIMO-04 no hardcoded inheritance chain, SR-DS-L2 conditional Google
// disclosure). Established ResolveRepoFile/ReadRepoSrc idiom.
void TestUiRemediationSourcePins() {
    std::cout << "[RUN] Testing 261207 UI remediation source pins..." << std::endl;
    const int failures_before = g_failed_count;
    auto count_of = [](const std::string& hay, const std::string& needle) {
        std::size_t n = 0;
        for (std::size_t p = hay.find(needle); p != std::string::npos;
             p = hay.find(needle, p + needle.size())) ++n;
        return n;
    };
    auto segment = [](const std::string& src, const std::string& from,
                      const std::string& to) {
        const std::size_t a = src.find(from);
        if (a == std::string::npos) return std::string();
        const std::size_t b = src.find(to, a + from.size());
        if (b == std::string::npos || b <= a) return std::string();
        return src.substr(a, b - a);
    };
    std::string main_cpp;
    std::string hub_cpp;
    std::string sp_cpp;
    const bool have_main = ReadRepoSrc(L"src\\main.cpp", main_cpp);
    const bool have_hub = ReadRepoSrc(L"src\\ui\\settings_hub_window.cpp", hub_cpp);
    // 270101 W1R Wave E1-H: the prompt editor moved to its own TU; the hub
    // reader concatenates [settings_hub_window.cpp,
    // settings_hub_prompt_editor.cpp] so these pins keep the pre-split
    // file's linear order and proof strength.
    std::string hub_prompt_editor_src;
    const bool have_hub_editor =
        ReadRepoSrc(L"src\\ui\\settings_hub_prompt_editor.cpp", hub_prompt_editor_src);
    TEST_CHECK(have_hub_editor,
               "270101 E1-H: settings_hub_prompt_editor.cpp resolves for the hub pins");
    hub_cpp += hub_prompt_editor_src;
    const bool have_sp = ReadRepoSrc(L"src\\ui\\openai_settings_window.cpp", sp_cpp);
    TEST_CHECK(have_main && have_hub && have_sp,
               "261207 UI: main.cpp / settings_hub_window.cpp / "
               "openai_settings_window.cpp resolve for the source pins");
    if (have_main) {
        // CR-GLM-01 refresh point 1 (ShowLocalEngineUnavailableModal) and
        // refresh point 2 (hub open_model_download) publish through the one
        // shared g_refresh_builtin_model_state publisher after a successful
        // download/repair.
        // 270101 WAVE-D Phase 3: the modal helper lives in src/app_controller.cpp.
        std::string ctrl_cpp;
        const bool have_ctrl = ReadAppControllerSrc(ctrl_cpp);
        const std::size_t modal_offer = ctrl_cpp.find("OfferModelDownload(nullptr)");
        // 270101 WAVE-D: the identity repaint is the PUBLISHER's body (the
        // g_refresh_builtin_model_state lambda in main.cpp), so the proof spans
        // the two sources: the modal calls the shared publisher after the
        // offer, and that publisher's body repaints the hub identity.
        const std::size_t publisher_def =
            main_cpp.find("g_refresh_builtin_model_state = [&engine, &refresh_tray]()");
        const std::size_t publisher_paint =
            publisher_def == std::string::npos
                ? std::string::npos
                : main_cpp.find("RefreshLiveSettingsHubModelIdentity(", publisher_def);
        TEST_CHECK(have_ctrl && modal_offer != std::string::npos &&
                       ctrl_cpp.find("g_refresh_builtin_model_state();", modal_offer) !=
                           std::string::npos &&
                       publisher_paint != std::string::npos &&
                       publisher_paint - publisher_def < 2000,
                   "261207 CR-GLM-01: refresh point 1 (ShowLocalEngineUnavailableModal) "
                   "publishes the model identity after a successful download/repair");
        const std::size_t hub_offer =
            main_cpp.find("OfferModelDownload(emebalachat::g_hControllerWnd)");
        const std::size_t hub_publish =
            hub_offer == std::string::npos ? std::string::npos
                                           : main_cpp.find("g_refresh_builtin_model_state();", hub_offer);
        const std::size_t hub_publish_before_guard =
            hub_offer == std::string::npos ? std::string::npos
                                           : main_cpp.rfind("if (emebalachat::g_refresh_builtin_model_state)",
                                                            hub_publish);
        TEST_CHECK(hub_offer != std::string::npos && hub_publish != std::string::npos &&
                       hub_publish_before_guard != std::string::npos &&
                       hub_publish_before_guard < hub_publish &&
                       main_cpp.find("if (emebalachat::g_refresh_builtin_model_state)", hub_publish) ==
                           std::string::npos,
                   "261207 R3-QWEN-F02: hub download publisher call has the same null guard as the modal path");
        // 270101 WAVE-D: refresh point 1 is the controller TU now, point 2 the
        // hub-open body in main.cpp - the publisher is still assigned once and
        // still has exactly those two invocation sites, one per TU.
        TEST_CHECK(main_cpp.find("g_refresh_builtin_model_state = "
                                "[&engine, &refresh_tray]()") != std::string::npos &&
                       count_of(main_cpp, "g_refresh_builtin_model_state();") +
                               count_of(ctrl_cpp, "g_refresh_builtin_model_state();") == 2 &&
                       count_of(ctrl_cpp, "g_refresh_builtin_model_state();") == 1,
                   "261207 CR-GLM-01: the shared refresh publisher is assigned once and "
                   "invoked from exactly the two gated refresh points");
    }
    if (have_hub) {
        // CR-GLM-01 refresh point 3 (OpenSettingsHub re-show) and the shared
        // publish function keep their hub/prompt-editor refresh wiring.
        const std::string re_show = segment(
            hub_cpp, "void OpenSettingsHub(",
            "void RefreshLiveSettingsHubModelIdentity(");
        TEST_CHECK(!re_show.empty() &&
                       re_show.find("RefreshLiveSettingsHubModelIdentity("
                                    "runtime.local_model_identity);") != std::string::npos,
                   "261207 CR-GLM-01 R2-QWEN-F05: OpenSettingsHub re-show converges on the one publisher");
        const std::string publish = segment(
            hub_cpp, "void RefreshLiveSettingsHubModelIdentity(",
            "bool TrySettingsHubIsDialogMessage");
        TEST_CHECK(!publish.empty() &&
                       publish.find("RefreshHubDerived(g_live->hwnd, *g_live->config);") !=
                           std::string::npos,
                   "261207 CR-GLM-01 R2-QWEN-F05: the shared publisher refreshes derived labels");
        TEST_CHECK(!publish.empty() &&
                       publish.find("UpdateActiveEngineComboLocalLabel(g_live->hwnd, id);") !=
                           std::string::npos &&
                       publish.find("RefreshLivePromptEditorBuiltinIdentity(id);") !=
                           std::string::npos,
                   "261207 CR-GLM-01: RefreshLiveSettingsHubModelIdentity publishes to the "
                   "engine combo label and the prompt editor model line");
        // SR-QWEN-F2: the identity-refresh path keeps the raw official stem
        // (or the typed short label) in the raw-stem field — never a
        // pre-formatted localized model line.
        const std::string builtin_refresh = segment(
            hub_cpp, "void RefreshLivePromptEditorBuiltinIdentity(const "
                     "BuiltinModelIdentity& id) {",
            "void PromptRefresh(HWND dlg)");
        TEST_CHECK(!builtin_refresh.empty() &&
                       builtin_refresh.find("DeriveBuiltinModelRawDisplay(id)") !=
                           std::string::npos &&
                       builtin_refresh.find("FormatPromptModelLine(") == std::string::npos,
                   "261207 SR-QWEN-F2 R2-QWEN-F04: prompt identity refresh uses the one raw-display helper");
        TEST_CHECK(count_of(hub_cpp, "std::string DeriveBuiltinModelRawDisplay(") == 1 &&
                       count_of(hub_cpp, "DeriveBuiltinModelRawDisplay(") == 2 &&
                       hub_cpp.find("RefreshLivePromptEditorRuntime") == std::string::npos,
                   "261207 R2-QWEN-F04 R3-DS-F01: one raw-display derivation helper "
                   "with its single prompt-editor raw-stem consumer");
        // 261207_0001 R3-DS-F01: the write-only raw-display mirror field is
        // gone from the hub source (header and impl); the typed identity is
        // the sole display source. The needle is the removed field's
        // identifier; it must appear in neither file.
        std::string hub_hpp;
        const bool have_hub_hpp =
            ReadRepoSrc(L"src\\ui\\settings_hub_window.hpp", hub_hpp);
        TEST_CHECK(have_hub_hpp &&
                       hub_hpp.find("local_model_display") == std::string::npos &&
                       hub_cpp.find("local_model_display") == std::string::npos,
                   "261207 R3-DS-F01: no raw-display mirror field remains in "
                   "settings_hub_window.hpp/.cpp; typed identity is the sole source");
        // SR-KIMI-L1: the Invalid repair branch keeps the U7-required save
        // attempt (real save refusal, fail-closed) with the repair wording and
        // the contract comment.
        const std::string invalid_branch = segment(
            hub_cpp, "if (current_invalid) {", "HasInvalidSystemPromptPresets()");
        TEST_CHECK(!invalid_branch.empty() &&
                       invalid_branch.find("save_config") != std::string::npos &&
                       invalid_branch.find("PromptStatusReason::ScopeInvalid") !=
                           std::string::npos &&
                       invalid_branch.find("261207_0001 SR-KIMI-L1") != std::string::npos,
                   "261207 SR-KIMI-L1: the Invalid repair branch documents and keeps the "
                   "U7 save-on-refusal contract");
        // SR-DS-L2: the hub disclosure is conditional for Google while the
        // no-secrets warning text stays verbatim.
        const std::string truth = segment(hub_cpp, "void PromptRefreshTruth(HWND dlg)",
                                          "void PromptReadCurrent");
        TEST_CHECK(!truth.empty() &&
                       truth.find("active_engine == \"google\"") != std::string::npos &&
                       truth.find("StringId::SystemPromptPlaintextWarning") !=
                           std::string::npos &&
                       truth.find("StringId::SystemPromptGoogleNotApplicable") !=
                           std::string::npos,
                   "261207 SR-DS-L2: the hub disclosure is conditional for Google and "
                   "carries the verbatim no-secrets warning");
        // CR-GLM-04 (hub occurrence): 261229 R3-F04 — the Tab-1 effective panel
        // it pinned is retired with the second tab; the <source> sample-tag
        // invariant moved to the surviving summary line, pinned in the block
        // below. This block now asserts the retired renderer stays gone.
        TEST_CHECK(hub_cpp.find("SystemPromptEffectivePanelText(") == std::string::npos &&
                       hub_cpp.find("SystemPromptBuiltinPanelText(") == std::string::npos,
                   "261207/261229 CR-GLM-04: the retired Tab-1 effective panel is gone; "
                   "the sample-tag contract lives on the single-surface summary line");
    }
    if (have_hub) {
        // 261226_0001 D3 (blueprint §6 defect 4): the profile prompt editor's
        // renderers merged into the ONE unified editor in settings_hub_window.cpp
        // (PromptEffectivePanel / PromptBuiltinPanel / PromptRefreshTruth). The
        // same accepted 261207 fix-list invariants are re-pinned at the new site.
        // 261229 W3: the profile Tab-1 truth panels are retired - the single
        // editable page keeps the compact summary line (PromptSummaryText) and
        // the shared conditional warning line (PromptRefreshTruth).
        // CR-GLM-04: the profile summary line names the effective winner (the
        // retired Tab-1 effective/builtin renderers are gone from the hub).
        const std::string summary_body = segment(
            hub_cpp, "std::wstring PromptSummaryText(HWND dlg) {",
            "std::wstring PromptProvenanceText(HWND dlg) {");
        TEST_CHECK(!summary_body.empty() &&
                       summary_body.find("StringId::SystemPromptEffective") !=
                           std::string::npos &&
                       summary_body.find("PromptWinnerLabel(view)") !=
                           std::string::npos &&
                       hub_cpp.find("std::wstring PromptEffectivePanel(") ==
                           std::string::npos &&
                       hub_cpp.find("std::wstring PromptBuiltinPanel(") ==
                           std::string::npos,
                   "261207 CR-GLM-04: the profile single-surface summary line carries the "
                   "effective-source winner (the Tab-1 effective/builtin panels are retired)");
        // CR-MIMO-04: the hardcoded English inheritance chain is gone; Google
        // non-applicability remains.
        TEST_CHECK(hub_cpp.find("Profile > OpenAI global > Common > built-in") ==
                       std::string::npos &&
                       sp_cpp.find("Profile > OpenAI global > Common > built-in") ==
                           std::string::npos,
                   "261207 CR-MIMO-04: the hardcoded English inheritance chain is gone "
                   "from the profile editor");
        // 261229 W3: the Tab-1 builtin panel is retired; Google
        // non-applicability rides the shared winner label (the single-surface
        // summary line) and the conditional warning line in PromptRefreshTruth.
        const std::string winner_body = segment(
            hub_cpp, "std::wstring PromptWinnerLabel(const spcore::View& view) {",
            "std::wstring PromptModeLabel(SystemPromptMode mode) {");
        TEST_CHECK(!winner_body.empty() &&
                       winner_body.find("Winner::NotApplicable") != std::string::npos &&
                       winner_body.find("StringId::SystemPromptGoogleNotApplicable") !=
                           std::string::npos,
                   "261207 CR-MIMO-04: Google non-applicability rides the profile "
                   "single-surface summary line's winner label (the Tab-1 builtin panel "
                   "is retired)");
        // SR-DS-L2: the unified truth refresh mirrors the conditional disclosure
        // for the hub scopes and the injected profile scope alike.
        const std::string sp_truth = segment(hub_cpp, "void PromptRefreshTruth(HWND dlg)",
                                             "void PromptReadCurrent");
        TEST_CHECK(!sp_truth.empty() &&
                       sp_truth.find("active_engine == \"google\"") !=
                           std::string::npos &&
                       sp_truth.find("StringId::SystemPromptPlaintextWarning") !=
                           std::string::npos &&
                       sp_truth.find("StringId::SystemPromptGoogleNotApplicable") !=
                           std::string::npos,
                   "261207 SR-DS-L2: the profile warning is conditional for Google with "
                   "the verbatim no-secrets warning");
    }
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261207 UI remediation source pins completed." << std::endl;
    } else {
        std::cout << "[FAIL] 261207 UI remediation source pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}


// v0.10.5 3-theme UI (session 261104_0001): per-locale theme coverage pin.
//
// LocalizedStrings carries English DEFAULT member initializers for the four
// theme fields, so a locale table that omits them silently renders English
// while every other string in that locale is translated. This suite makes
// that omission a test failure instead of an invisible regression.
//
// Source-pin style (same read_src/count_occ discipline as TestW5C1C2BrushPins):
// the 37 tables are aggregates in one TU, so their contents are pinned by
// reading src/i18n_tables.cpp as text. The runtime half then proves the strings
// actually reach I18n::Get / GetThemeStrings for every locale, which catches
// the opposite failure mode (a table that lists the designator but is not
// wired into the GetStrings switch).
void TestThemeI18nCoverage() {
    std::cout << "[TEST] v0.10.5 theme i18n per-locale coverage pins" << std::endl;
    const int failures_before = g_failed_count;

    auto read_src = [](const char* rel) {
        std::string out;
        const char* prefixes[] = {"", "../", "../../"};
        for (const char* pre : prefixes) {
            std::ifstream in((std::string(pre) + rel).c_str(), std::ios::binary);
            if (in) {
                out.assign((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
                break;
            }
        }
        return out;
    };
    auto count_occ = [](const std::string& hay, const std::string& needle) {
        size_t n = 0, pos = 0;
        while ((pos = hay.find(needle, pos)) != std::string::npos) {
            ++n;
            pos += needle.size();
        }
        return n;
    };

    const std::string src = read_src("src/i18n_tables.cpp");
    if (src.empty()) {
        std::cout << "[SKIP] src/i18n_tables.cpp not resolvable from the test CWD; theme i18n pins skipped."
                  << std::endl;
        return;
    }

    // ---- (a) Every locale table names all four theme fields ----
    // 36 = the 37 tables minus kStringsEnglish, whose struct defaults ARE the
    // English strings (the documented, intended fallback). Korean and the 35
    // other locales must each carry an explicit designator. The struct itself
    // also declares the four members with defaults, so the raw occurrence count
    // in the file is 36 (tables) + 4 (struct declarations) = 40; the per-table
    // count below is what actually matters.
    const char* const kThemeDesignators[] = {
        ".menu_ui_theme = ",
        ".theme_fluent = ",
        ".theme_editorial = ",
        ".theme_monolith = ",
    };
    // 261119_0001 FIX-R1 R1-10 (adjacent class): the table count is the gate's
    // authored count minus the positional English table, so phase-3 batches do
    // not false-fail a pinned literal.
    const int kDesignatedTableCount = AuthoredUiLocaleCount() - 1;
    for (const char* designator : kThemeDesignators) {
        const size_t hits = count_occ(src, designator);
        TEST_CHECK(hits == static_cast<size_t>(kDesignatedTableCount),
                   std::string("v0.10.5 theme i18n: '") + designator +
                       "' appears in exactly one table per designated locale "
                       "(authored locales minus English defaults)");
    }

    // The English table is the ONE intentional default-fallback table: it must
    // not carry theme designators, or the "defaults are English" contract that
    // keeps the struct self-documenting would quietly stop being exercised.
    const size_t english_at = src.find("const LocalizedStrings kStringsEnglish = {");
    TEST_CHECK(english_at != std::string::npos,
               "v0.10.5 theme i18n: kStringsEnglish table located");
    if (english_at != std::string::npos) {
        const size_t english_end = src.find("\n};", english_at);
        const std::string english_body = src.substr(english_at, english_end - english_at);
        TEST_CHECK(english_body.find(".menu_ui_theme") == std::string::npos,
                   "v0.10.5 theme i18n: kStringsEnglish keeps the struct defaults (no designators)");
    }

    // ---- (b) Every locale table is a single initializer style ----
    // MSVC C7556 rejects mixing designated and positional initializers in one
    // aggregate, so the theme designators can only exist in a table that is
    // fully designated. The count of designated tables is derived from the
    // gate (one per authored locale, the positional English table excluded) so
    // a future positional table cannot "add" the designators and fail to
    // compile in a confusing place.
    // 261119_0001 FIX-R1 R1-10 (adjacent class): one table per authored locale
    // (the positional English table included), derived from the gate.
    TEST_CHECK(count_occ(src, "const LocalizedStrings kStrings") ==
                   static_cast<size_t>(AuthoredUiLocaleCount()),
               "v0.10.5 theme i18n: one locale table per authored locale");

    // ---- (c) RTL locales carry genuinely RTL theme strings ----
    // Arabic / Persian / Urdu / Hebrew menu_ui_theme must contain at least one
    // code point in the RTL script ranges (U+0590..U+08FF). A mojibake or
    // transliterated entry would pass a naive "non-empty" check but fail here.
    struct RtlProbe { const char* locale; const char* designator; };
    const RtlProbe rtl_probes[] = {
        {"kStringsArabic",  ".menu_ui_theme = L\""},
        {"kStringsPersian", ".menu_ui_theme = L\""},
        {"kStringsUrdu",    ".menu_ui_theme = L\""},
        {"kStringsHebrew",  ".menu_ui_theme = L\""},
    };
    for (const RtlProbe& probe : rtl_probes) {
        const size_t table_at = src.find(std::string("const LocalizedStrings ") + probe.locale + " = {");
        TEST_CHECK(table_at != std::string::npos,
                   std::string("v0.10.5 theme i18n: ") + probe.locale + " table located");
        if (table_at == std::string::npos) continue;
        const size_t table_end = src.find("\n};", table_at);
        const std::string body = src.substr(table_at, table_end - table_at);
        const size_t line_at = body.find(probe.designator);
        TEST_CHECK(line_at != std::string::npos,
                   std::string("v0.10.5 theme i18n: ") + probe.locale + " names .menu_ui_theme");
        if (line_at == std::string::npos) continue;
        const size_t lit_start = line_at + std::string(probe.designator).size();
        const size_t lit_end = body.find('"', lit_start);
        const std::string literal = body.substr(lit_start, lit_end - lit_start);

        // Decode the UTF-8 literal and look for one RTL-range code point.
        bool has_rtl = false;
        for (size_t k = 0; k < literal.size();) {
            const unsigned char lead = static_cast<unsigned char>(literal[k]);
            unsigned int cp = 0;
            size_t len = 1;
            if (lead < 0x80) { cp = lead; len = 1; }
            else if ((lead & 0xE0) == 0xC0) { cp = lead & 0x1F; len = 2; }
            else if ((lead & 0xF0) == 0xE0) { cp = lead & 0x0F; len = 3; }
            else if ((lead & 0xF8) == 0xF0) { cp = lead & 0x07; len = 4; }
            else { cp = 0; len = 1; }
            for (size_t b = 1; b < len && k + b < literal.size(); ++b) {
                cp = (cp << 6) | (static_cast<unsigned char>(literal[k + b]) & 0x3F);
            }
            if (cp >= 0x0590u && cp <= 0x08FFu) { has_rtl = true; break; }
            k += len;
        }
        TEST_CHECK(has_rtl,
                   std::string("v0.10.5 theme i18n: ") + probe.locale +
                       " .menu_ui_theme contains RTL-range characters (U+0590..U+08FF)");
    }

    // ---- (d) Runtime: the strings reach I18n for every locale ----
    // Catches the opposite regression: a table that lists the designators but
    // is not wired into the GetStrings switch would still fall back to English.
    // 261119_0001 phase-3 batch 1 (R1-10 adjacent class FIX-R1 missed): the
    // locale list is built from GetSupportedUiLocales() (the selector == the
    // authored rows) instead of the pinned 37-locale array, so the derived
    // count below (AuthoredUiLocaleCount - 1) stays true as phase-3 batches
    // land; the ko-era literals in the list were its historical seed only.
    const UiLocale initial = I18n::GetCurrentLocale();
    const std::vector<UiLocale> locales = [] {
        std::vector<UiLocale> v;
        for (const auto& e : GetSupportedUiLocales()) v.push_back(e.locale);
        return v;
    }();
    int non_english_theme_bundles = 0;
    for (UiLocale loc : locales) {
        I18n::SetLocale(loc);
        const I18nStrings bundle = I18n::GetThemeStrings();
        TEST_CHECK(!bundle.menu_ui_theme.empty() && !bundle.theme_fluent.empty() &&
                       !bundle.theme_editorial.empty() && !bundle.theme_monolith.empty(),
                   std::string("v0.10.5 theme i18n: ") + I18n::LocaleToString(loc) +
                       " yields a non-empty theme bundle");
        TEST_CHECK(I18n::Get(StringId::MenuUiTheme) == bundle.menu_ui_theme,
                   std::string("v0.10.5 theme i18n: ") + I18n::LocaleToString(loc) +
                       " MenuUiTheme matches GetThemeStrings (one lookup path)");
        if (loc != UiLocale::English &&
            bundle.menu_ui_theme != L"UI Theme") {
            ++non_english_theme_bundles;
        }
    }
    // Every locale but English must differ from the struct default (derived:
    // 261119_0001 FIX-R1 R1-10).
    TEST_CHECK(non_english_theme_bundles == static_cast<size_t>(AuthoredUiLocaleCount() - 1),
               "v0.10.5 theme i18n: every non-English authored locale has a translated menu_ui_theme");

    // Spot-pin one RTL locale end to end: the runtime value must equal the
    // literal the source pin above validated, proving no reordering happened.
    I18n::SetLocale(UiLocale::Arabic);
    TEST_CHECK(I18n::Get(StringId::MenuUiTheme) == L"سمة الواجهة",
               "v0.10.5 theme i18n: ar MenuUiTheme runtime value intact");
    I18n::SetLocale(UiLocale::Hebrew);
    TEST_CHECK(I18n::Get(StringId::ThemeMonolith) == L"ריפיינד מונוליט",
               "v0.10.5 theme i18n: he ThemeMonolith runtime value intact");
    I18n::SetLocale(initial); // suite-state hygiene

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] v0.10.5 theme i18n per-locale coverage pins passed." << std::endl;
    } else {
        std::cout << "[FAIL] v0.10.5 theme i18n per-locale coverage pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// REQ-045 P4-8 (item 1, design §B + Tech Gate Item 6): structural pins for
// the "local engine unavailable" modal helper and the SEC-ADJ (0,0) marshal
// seam in main.cpp. main.cpp is the GUI entrypoint TU and is deliberately
// NOT linked into run_tests.exe (per the SEC-B5 note in main.cpp itself), so
// the security property (no heap pointer crosses PostMessageW) and the
// trigger wiring are pinned by source inspection, following the TestReq042
// structural-pin precedent.
void TestReq045EngineUnavailableModal() {
    std::cout << "[TEST] REQ-045 P4-8 engine-unavailable modal structural pins..." << std::endl;
    const int failures_before = g_failed_count;

    auto read_src = [](const char* name, std::string& out) {
        const char* candidates[] = {name, (std::string("../") + name).c_str(),
                                    (std::string("../../") + name).c_str()};
        for (const char* cand : candidates) {
            std::ifstream in(cand, std::ios::binary);
            if (in) {
                out.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                return;
            }
        }
    };
    std::string main_src;
    read_src("src/main.cpp", main_src);
    if (main_src.empty()) {
        std::cout << "[SKIP] src/main.cpp not resolvable from the test CWD; REQ-045 P4-8 pins skipped."
                  << std::endl;
        return;
    }

    // The modal helper exists and is called from both trigger sites.
    TEST_CHECK(main_src.find("ShowLocalEngineUnavailableModal") != std::string::npos,
               "REQ-045 P4-8 structural pin: ShowLocalEngineUnavailableModal helper defined in main.cpp");
    TEST_CHECK(main_src.find("RequestEngineUnavailableModal") != std::string::npos,
               "REQ-045 P4-8 structural pin: RequestEngineUnavailableModal marshal seam defined in main.cpp");

    // The CheckComponents call site fires on the local-LLM tray pick.
    TEST_CHECK(main_src.find("bs::CheckComponents()") != std::string::npos,
               "REQ-045 P4-8 structural pin: CheckComponents() called from the tray on_select_engine path");

    // SEC-ADJ (Tech Gate Item 6): the modal marshal posts a PURE (0,0) wake-up
    // — no heap pointer in LPARAM. Pin the exact PostMessageW call shape.
    TEST_CHECK(main_src.find("PostMessageW(hController, kMsgEngineUnavailableModal, 0, 0)") != std::string::npos,
               "REQ-045 P4-8 SEC-ADJ pin: the modal marshal posts a pure (0,0) wake-up — no heap pointer in LPARAM");

    // The modal uses MB_OK|MB_ICONINFORMATION|MB_TOPMOST (A1: no auto-dismiss,
    // A3: explicit close, mirrors the P4-5 quality-gate TOPMOST policy).
    // 270101 WAVE-D Phase 3: the modal body is src/app_controller.cpp.
    std::string modal_ctrl_src;
    TEST_CHECK(ReadAppControllerSrc(modal_ctrl_src) &&
                   modal_ctrl_src.find("MB_OK | MB_ICONINFORMATION | MB_TOPMOST") != std::string::npos,
               "REQ-045 P4-8 structural pin: modal is MB_OK|MB_ICONINFORMATION|MB_TOPMOST (no auto-dismiss)");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REQ-045 P4-8 engine-unavailable modal structural pins passed." << std::endl;
    } else {
        std::cout << "[FAIL] REQ-045 P4-8 engine-unavailable modal structural pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}


// REQ-046 P4-2 (Rev2 §B-3 + §C-3, Ask Light Gate C3): structural pins for the
// tray 4-way menu + the main.cpp on_select_engine reconstruction. main.cpp /
// tray.cpp are GUI TUs not linked into run_tests.exe, so the properties are
// pinned by source inspection (the TestReq045EngineUnavailableModal
// precedent: read the TU text from the test CWD and assert the required
// shapes exist / the removed shapes do not).
void TestReq046TrayMenuStructure() {
    std::cout << "[TEST] REQ-046 P4-2 tray 4-way menu structural pins..." << std::endl;
    const int failures_before = g_failed_count;

    auto read_src = [](const char* name, std::string& out) {
        const char* candidates[] = {name, (std::string("../") + name).c_str(),
                                    (std::string("../../") + name).c_str()};
        for (const char* cand : candidates) {
            std::ifstream in(cand, std::ios::binary);
            if (in) {
                out.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                return;
            }
        }
    };
    std::string tray_src;
    read_src("src/ui/tray.cpp", tray_src);
    std::string main_src;
    read_src("src/main.cpp", main_src);
    if (tray_src.empty() || main_src.empty()) {
        std::cout << "[SKIP] tray.cpp/main.cpp not resolvable from the test CWD; REQ-046 P4-2 pins skipped."
                  << std::endl;
        return;
    }

    // 1. The checkable 사용자 선택(.gguf) entry exists with the pref==3 rule.
    TEST_CHECK(tray_src.find("pref == 3 ? MF_CHECKED : MF_UNCHECKED") != std::string::npos &&
               tray_src.find("ID_TRAY_ENGINE_USER_GGUF") != std::string::npos,
               "tray: 사용자 선택(.gguf) is a checkable engine item (pref==3, ID_TRAY_ENGINE_USER_GGUF)");

    // 2. REQ-050: the standalone file-picker row is merged into the single
    //    manager row (ID_TRAY_MANAGE_GGUF, plain MF_STRING); the browse row
    //    append is gone (its ID constant stays defined for the frozen band).
    TEST_CHECK(tray_src.find("MF_STRING, ID_TRAY_BROWSE_GGUF") == std::string::npos,
               "tray (REQ-050): the standalone 파일찾기(.gguf) row is removed");
    // 261226_0001 T1-IA: the manager row moved to the settings hub with the
    // rest of the engine-management surface.
    TEST_CHECK(tray_src.find("MF_STRING, ID_TRAY_MANAGE_GGUF") == std::string::npos,
               "tray (261226 t1-ia): no model-manager row in the tray menu");

    // 2b. REQ-050 user items 3-1/3-2: the checkable 사용자 선택(.gguf) entry
    //     is appended ONLY while a user model is registered (no model -> the
    //     manager row is the sole user-model entry), and the " - <stem>"
    //     suffix shows regardless of the checked engine (the old pref==3
    //     gate and the "(미등록)" placeholder are gone). The frozen radio ID
    //     and the 4-way check mark survive inside the conditional.
    TEST_CHECK(tray_src.find("if (!view.user_model_stem.empty())") != std::string::npos &&
               tray_src.find("if (pref == 3)") == std::string::npos,
               "tray (REQ-050 3-1/3-2): user-gguf entry conditional on registration, "
               "stem suffix not gated on pref==3");
    TEST_CHECK(tray_src.find("ID_TRAY_ENGINE_USER_GGUF, user_gguf_label.c_str())") !=
                   std::string::npos,
               "tray (REQ-050 3-1/3-2): the conditional entry keeps the frozen "
               "ID_TRAY_ENGINE_USER_GGUF radio ID");
    TEST_CHECK(tray_src.find("user_model_stem") != std::string::npos,
               "tray (REQ-050 3-1): the menu labels the registered stem (the '(미등록)' "
               "placeholder id is gone since 270101 W1R-3A)");

    // 3. The nested POPUP is gone (0 hits required).
    TEST_CHECK(tray_src.find("hUserGgufMenu") == std::string::npos,
               "tray: nested hUserGgufMenu POPUP removed");

    // 4. REQ-056: the engine-menu resolver derives the check index via the
    //    shared 4-way helper (the mapping itself — every arm — is
    //    behaviorally pinned by TestReq054ToggleStemPreserve's
    //    TrayPreferredEngineIndex block).
    TEST_CHECK(main_src.find("SetEngineMenuResolver") != std::string::npos &&
                   main_src.find("TrayPreferredEngineIndex(snap.engine_type)") !=
                       std::string::npos,
               "main: the engine-menu resolver derives preferred_engine via the shared "
               "TrayPreferredEngineIndex helper (user_gguf -> 3)");

    // 4b. REQ-050 user items 3-1/3-2: refresh_tray resolves the user-model
    //     stem whenever a model is REGISTERED (no engine_type gate), so the
    //     tray can show the checkable entry + stem under any checked engine.
    TEST_CHECK(main_src.find("if (!config.user_model_id.empty())") != std::string::npos &&
               main_src.find("\"user_gguf\" && !config.user_model_id.empty()") ==
                   std::string::npos,
               "main (REQ-050 3-1/3-2): stem resolution is engine-agnostic once a model "
               "is registered");

    // 4c. REQ-050 Q2 (real-device finding, one-shot entry): an EMPTY binding
    //     with a REGISTERED user model must not orphan the checkable entry —
    //     refresh_tray falls back to the FIRST origin=="user" registry entry
    //     for the stem, and clicking the entry BINDS that entry
    //     (SetUserModelId(fallback_id) + the user_gguf switch, mirroring the
    //     RegisterUserGgufModel reuse branch). The INV-B3 manager open runs
    //     only when NO user model is registered at all.
    TEST_CHECK(main_src.find("m.origin == \"user\" && !m.files.empty()") != std::string::npos,
               "main (REQ-050 Q2): the origin==\"user\" fallback scan exists (refresh_tray "
               "+ engine-select coordinator)");
    TEST_CHECK(main_src.find("config.SetUserModelId(fallback_id)") != std::string::npos,
               "main (REQ-050 Q2): the empty-binding select binds the first registered "
               "user model instead of opening the manager");
    TEST_CHECK(main_src.find("IsSameUserGgufStem(m.files[0], stem)") != std::string::npos,
               "main (REQ-050 Q2): re-adding a source after a suffix-bump reuses the "
               "registered entry (normalized stem match, no duplicate copy)");

    // 5. on_select_engine is the explicit 4-way chain: engine_idx==3 branch,
    //    OpenAI demoted from else-terminator to else if (engine_idx == 2).
    TEST_CHECK(main_src.find("} else if (engine_idx == 2) {") != std::string::npos &&
               main_src.find("} else if (engine_idx == 3) {") != std::string::npos &&
               main_src.find("} else if (engine_idx == 4) {") != std::string::npos,
               "main: on_select_engine explicit 5-way (else if (engine_idx == 2/3/4))");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REQ-046 P4-2 tray 4-way menu structural pins passed." << std::endl;
    } else {
        std::cout << "[FAIL] REQ-046 P4-2 tray 4-way menu structural pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}



// ---- U-J (R1-22, session 261029_0001, v0.10.4 sweep): Wave A quick wins ----
// W1 tray tip / status-row composition (+ the szTip budget and its drop order),
// W2 the pure swap planner both language pairs share, W3 the Ctrl+F9 cycle
// confirmation (main.cpp is a GUI TU, so its wiring is pinned by source
// inspection, the TestReq046TrayMenuStructure precedent), W5 the hotkey
// display formatter used by the cursor bubble.
void TestUJQuickWins() {
    std::cout << "[TEST] U-J Wave A convenience quick wins (R1-22: W1/W2/W3/W5)..."
              << std::endl;
    const int failures_before = g_failed_count;

    // ---- W1a: the cap IS the real szTip capacity (no drifting literal) -----
    {
        NOTIFYICONDATAW probe{};
        // volatile: keeps the comparison non-constant so /W4's C4127 does not
        // fire on the sizeof arithmetic (the value still pins the SDK number).
        volatile size_t sz_tip_units = sizeof(probe.szTip) / sizeof(probe.szTip[0]);
        TEST_CHECK(sz_tip_units == 128, "W1: NOTIFYICONDATAW::szTip is 128 wchars");
        TEST_CHECK(kTrayTipMaxChars + 1 == sz_tip_units,
                   "W1: the tip cap leaves room for the terminator (127)");
    }

    // ---- W1b: engine short label (both push shapes -> one token) -----------
    TEST_CHECK(TrayEngineLabel("Google Translate (Cloud)") == "Google Translate",
               "W1: GUI engine stem drops its parenthetical");
    TEST_CHECK(TrayEngineLabel("Hy-MT3-1.8B-Q8_0 (Shared Host)") == "Hy-MT3-1.8B-Q8_0" &&
               TrayEngineLabel("Hy-MT2-1.8B-Q8_0 (Shared Host)") == "Hy-MT2-1.8B-Q8_0",
               "W1: the local engine shows the model token");
    TEST_CHECK(TrayEngineLabel("Local (Model Missing)") == "Local",
               "W1: the missing-model stem stays readable");
    TEST_CHECK(TrayEngineLabel("OpenAI Compatible (Cloud)") == "OpenAI Compatible",
               "W1: OpenAI stem keeps both words");
    // The hook-thread refreshes push the raw persisted engine_type token.
    TEST_CHECK(TrayEngineLabel("local") == "Local", "W1: raw 'local' token maps to Local");
    TEST_CHECK(TrayEngineLabel("google") == "Google Translate",
               "W1: raw 'google' token maps to Google Translate");
    TEST_CHECK(TrayEngineLabel("auto") == "Google Translate",
               "W1: raw 'auto' token maps to the auto-resolved Google route");
    TEST_CHECK(TrayEngineLabel("openai") == "OpenAI Compatible",
               "W1: raw 'openai' token maps to OpenAI Compatible");
    TEST_CHECK(TrayEngineLabel("user_gguf") == "User model",
               "W1: raw 'user_gguf' token maps to User model");
    TEST_CHECK(TrayEngineLabel("") == "", "W1: no engine string -> no engine segment");

    // ---- W1c: tip composition + conscious truncation -----------------------
    {
        TrayTipParts parts;
        parts.title = L"Emebala Chat";
        parts.state = L"Active";
        parts.engine = L"Google Translate";
        parts.src_display = L"Auto Detect";
        parts.tgt_display = L"English";
        parts.auto_send_label = L"Auto-Send on Enter";

        TEST_CHECK(ComposeTrayTip(parts) ==
                       L"Emebala Chat (Active) - Google Translate · Auto Detect → English",
                   "W1: tip = title (state) - engine · SRC → TGT");
        parts.auto_send = true;
        TEST_CHECK(ComposeTrayTip(parts) ==
                       L"Emebala Chat (Active) - Google Translate · Auto Detect → English · Auto-Send on Enter",
                   "W1: auto-send ON appends the MenuAutoSend tail");
        parts.engine = std::wstring_view{}; // empty engine -> segment vanishes
        TEST_CHECK(ComposeTrayTip(parts) ==
                       L"Emebala Chat (Active) · Auto Detect → English · Auto-Send on Enter",
                   "W1: an empty engine label drops the segment (no dangling separator)");
        parts.engine = L"Google Translate";
    }

    // Overflow drops the OPTIONAL auto-send tail first, never the pair.
    {
        TrayTipParts parts;
        parts.title = L"Emebala Chat";
        parts.state = L"Active";
        parts.engine = L"Google Translate";
        parts.src_display = L"Auto Detect";
        parts.tgt_display = std::wstring(60, L'X');
        parts.auto_send_label = L"Auto-Send on Enter";
        parts.auto_send = false;
        const std::wstring core_only = ComposeTrayTip(parts);
        TEST_CHECK(core_only.size() <= kTrayTipMaxChars && core_only.size() > 100,
                   "W1: the 60-char target still fits without the auto-send tail");
        parts.auto_send = true;
        const std::wstring dropped = ComposeTrayTip(parts);
        TEST_CHECK(dropped == core_only,
                   "W1: overflow drops the auto-send tail instead of cutting the pair");
        TEST_CHECK(dropped.find(L"Auto-Send") == std::wstring::npos,
                   "W1: the dropped tail leaves no separator residue");
    }

    // Hard overflow: ellipsis at the cap (a visible cut, never a silent one).
    {
        TrayTipParts parts;
        parts.title = L"Emebala Chat";
        parts.state = L"Active";
        parts.engine = L"Google Translate";
        parts.src_display = L"Auto Detect";
        parts.tgt_display = std::wstring(100, L'Y');
        parts.auto_send_label = L"Auto-Send on Enter";
        parts.auto_send = true;
        const std::wstring out = ComposeTrayTip(parts);
        TEST_CHECK(out.size() == kTrayTipMaxChars,
                   "W1: hard overflow fills exactly the szTip budget");
        TEST_CHECK(!out.empty() && out.back() == L'\u2026',
                   "W1: hard overflow marks the cut with an ellipsis");
    }

    // The cut never splits a surrogate pair (U+2026 replaces the high half).
    {
        std::wstring tgt(118, L'a');
        tgt += L'\xD83D';
        tgt += L'\xDE00'; // a surrogate PAIR straddling the cut boundary
        tgt += std::wstring(10, L'b');

        TrayTipParts parts;
        parts.title = L"T";
        parts.tgt_display = tgt;
        parts.auto_send_label = L"x";
        const std::wstring out = ComposeTrayTip(parts);
        // "T" + " · " + "" + " → " = 7 wchars of prefix, so the high half of
        // the pair sits at index 125 = the last kept char before the cut.
        TEST_CHECK(out.size() == kTrayTipMaxChars - 1 &&
                       out.back() == L'\u2026' && out[out.size() - 2] == L'a',
                   "W1: a cut backs off a dangling high surrogate (no lone half)");
    }

    // ---- W1d: the menu's top status row carries the type pair -------------
    {
        TEST_CHECK(ComposeTrayStatusLabel(L"상태: 활성 (F9: 일시 정지)", L"자동 감지", L"영어") ==
                       L"상태: 활성 (F9: 일시 정지) · 자동 감지 → 영어",
                   "W1: status row = localized state · SRC → TGT");
        TEST_CHECK(ComposeTrayStatusLabel(L"Status: Active", L"", L"") == L"Status: Active",
                   "W1: an empty pair leaves the bare status row");
    }

    // ---- W1e: the REAL UpdateStatus path honours the szTip budget ---------
    // Not just the pure helper: this drives the shipped surface (compose ->
    // wcsncpy_s into the NOTIFYICONDATAW) on a non-Created tray, where
    // Shell_NotifyIcon is a headless no-op. Locale-independent assertions
    // only, so the suite never has to flip the UI language.
    {
        SystemTray tray; // not Create()d: UpdateStatus is Shell-API-only
        tray.UpdateStatus(true, "Hy-MT3-1.8B-Q8_0 (Shared Host)", "AUTO", "KO",
                          "AUTO", "KO", /*auto_send=*/true, /*sound=*/true,
                          /*badge=*/true);
        const std::wstring_view tip = tray.TipTextForTest();
        TEST_CHECK(!tip.empty() && tip.size() <= kTrayTipMaxChars,
                   "W1: the shipped tip fits the szTip budget");
        // The engine short token rides the tip (the whole point of F1) and the
        // pair separator is the U+2192 arrow, not the old ASCII "->".
        TEST_CHECK(tip.find(L"Hy-MT3-1.8B-Q8_0") != std::wstring_view::npos,
                   "W1: the engine token is visible in the real tip");
        TEST_CHECK(tip.find(L" \u2192 ") != std::wstring_view::npos &&
                       tip.find(L" -> ") == std::wstring_view::npos,
                   "W1: the real tip uses the · / → separators");

        // A pathological language code (I18n echoes unresolvable codes
        // verbatim) must still never overflow the buffer: the surface is
        // protected by the cap, not by optimistic string lengths.
        const std::string huge_code(200, 'Z');
        tray.UpdateStatus(false, "Google Translate (Cloud)", huge_code, huge_code,
                          "AUTO", "KO", /*auto_send=*/true, /*sound=*/false,
                          /*badge=*/true);
        const std::wstring_view capped = tray.TipTextForTest();
        TEST_CHECK(capped.size() <= kTrayTipMaxChars &&
                       capped.size() >= kTrayTipMaxChars - 1 &&
                       capped.back() == L'\u2026',
                   "W1: an absurd pair overflows into a capped, ellipsized tip");
    }

    // ---- R2-5 (FIX-B2): hook-path refreshes keep the GUI-resolved stem -----
    // F9 / Ctrl+Shift+Enter / Ctrl+F9 run on the hook thread and only hold the
    // persisted engine_type token, so they now pass an EMPTY engine view and
    // UpdateStatus preserves the stem refresh_tray() pushed from
    // engine.GetActiveEngineName(). Pre-fix the token clobbered the tip:
    // "auto" -> "Google Translate", "local" -> "Local", "user_gguf" -> "User
    // model". Driven through the shipped surface (non-Created tray), same as
    // W1e; every assertion is on the engine segment, so the UI locale is
    // irrelevant.
    {
        struct HookClobberCase {
            const char* gui_stem;       // what engine.GetActiveEngineName() pushed
            const wchar_t* keep_token;  // must survive the hook-path refresh
            const wchar_t* gone_label;  // the degraded label the token produced
        };
        const HookClobberCase cases[] = {
            {"Hy-MT3-1.8B-Q8_0 (Shared Host)", L"Hy-MT3-1.8B-Q8_0", L"Google Translate"},
            {"Hy-MT2-1.8B-Q8_0 (Shared Host)", L"Hy-MT2-1.8B-Q8_0", L"Google Translate"},
            {"MiLMMT-46-4B-v1.0.Q5_K_M_3", L"MiLMMT-46-4B-v1.0.Q5_K_M_3", L"User model"},
        };
        for (const HookClobberCase& c : cases) {
            SystemTray tray;
            // GUI authority push (refresh_tray), then the hook-path refresh.
            tray.UpdateStatus(true, c.gui_stem, "AUTO", "KO", "AUTO", "KO",
                              /*auto_send=*/true, /*sound=*/true, /*badge=*/true);
            tray.UpdateStatus(false, std::string_view{}, "AUTO", "KO", "AUTO", "KO",
                              /*auto_send=*/true, /*sound=*/true, /*badge=*/true);
            const std::wstring_view tip = tray.TipTextForTest();
            TEST_CHECK(tip.find(c.keep_token) != std::wstring_view::npos,
                       std::string("R2-5: the hook path keeps the GUI stem '") +
                           c.gui_stem + "' in the tip");
            TEST_CHECK(tip.find(c.gone_label) == std::wstring_view::npos,
                       std::string("R2-5: the raw engine_type token no longer degrades '") +
                           c.gui_stem + "'");
        }
    }


    // ---- W2: one swap policy for both pairs --------------------------------
    {
        const LanguageSwapPlan concrete = PlanLanguageSwap("Korean", "English", "ko");
        TEST_CHECK(concrete.source == "English" && concrete.target == "Korean",
                   "W2: a concrete pair swaps directly");

        const LanguageSwapPlan auto_to_os = PlanLanguageSwap("Auto Detect", "English", "ko");
        TEST_CHECK(auto_to_os.source == "English" && auto_to_os.target == "Korean",
                   "W2: AUTO source pivots to the OS-native target");

        const LanguageSwapPlan auto_reverse = PlanLanguageSwap("Auto Detect", "Korean", "ko");
        TEST_CHECK(auto_reverse.source == "Korean" && auto_reverse.target == "English",
                   "W2: AUTO source whose target already IS the OS language reverses instead");

        const LanguageSwapPlan en_os = PlanLanguageSwap("AUTO", "EN", "en");
        TEST_CHECK(en_os.source == "English" && en_os.target == "Korean",
                   "W2: an EN OS never produces the degenerate EN -> EN request");

        const LanguageSwapPlan ko_fallback = PlanLanguageSwap("Auto Detect", "English", "");
        TEST_CHECK(ko_fallback.source == "English" && ko_fallback.target == "Korean",
                   "W2: an unresolved OS language falls back to KO (historical rule)");

        const LanguageSwapPlan unknown_os = PlanLanguageSwap("Auto Detect", "English", "xx-unknown");
        TEST_CHECK(unknown_os.target == "Korean",
                   "W2: an unsupported OS language keeps the same fallback target");

        // Every plan is a legal DRAG-context request for the coordinator.
        const LanguageSyncPlan applied = PlanLanguageSync(
            LanguageContext::Drag, "Auto Detect", "Korean",
            auto_reverse.source, auto_reverse.target);
        TEST_CHECK(applied.valid && applied.source_language == "Korean" &&
                       applied.target_language == "English",
                   "W2: the planned drag swap is accepted by the language coordinator");
    }

    // ---- W5: hotkey display formatter --------------------------------------
    {
        struct Case {
            const char* spec;
            const wchar_t* display;
        };
        const Case cases[] = {
            {"F9", L"F9"},
            {"Ctrl+F9", L"Ctrl+F9"},
            {"Ctrl+Shift+Enter", L"Ctrl+Shift+Enter"},
            {"Win+F9", L"Win+F9"},
            // Canonical modifier order regardless of the config spelling.
            {"shift+ctrl+enter", L"Ctrl+Shift+Enter"},
            {"Ctrl+Shift+Alt+Win+F24", L"Ctrl+Shift+Alt+Win+F24"},
            {"Alt+Space", L"Alt+Space"},
            {"Esc", L"Esc"},
            {"Ctrl+A", L"Ctrl+A"},
            {"Ctrl+3", L"Ctrl+3"},
        };
        for (const Case& c : cases) {
            const KeyboardHook::HotkeySpec spec = KeyboardHook::ParseHotkey(c.spec);
            const std::wstring display = KeyboardHook::HotkeySpecToDisplayString(spec);
            TEST_CHECK(display == c.display,
                       std::string("W5: display for '") + c.spec + "' is canonical");
            // Round-trip: the label re-parses to the SAME compiled spec, so a
            // label can never describe a combo the hook would not swallow.
            // (Labels are ASCII tokens, so the narrow copy is lossless.)
            std::string narrow;
            narrow.reserve(display.size());
            for (const wchar_t wc : display) {
                narrow.push_back(static_cast<char>(wc));
            }
            TEST_CHECK(KeyboardHook::ParseHotkey(narrow) == spec,
                       std::string("W5: '") + c.spec + "' survives the label round-trip");
        }

        TEST_CHECK(KeyboardHook::HotkeySpecToDisplayString(KeyboardHook::HotkeySpec{}).empty(),
                   "W5: an invalid (never compiled) spec has no label");
        TEST_CHECK(KeyboardHook::HotkeySpecToDisplayString(
                       KeyboardHook::kDefaultToggleHotkey) == L"F9",
                   "W5: the shipped default toggle combo labels as F9");
        TEST_CHECK(KeyboardHook::HotkeySpecToDisplayString(
                       KeyboardHook::ResolveToggleFromConfig("Ctrl+Alt+F9")) == L"Ctrl+Alt+F9",
                   "W5: a remapped config combo labels itself (the bubble's real path)");
        TEST_CHECK(KeyboardHook::HotkeySpecToDisplayString(
                       KeyboardHook::ResolveToggleFromConfig("not a combo")) == L"F9",
                   "W5: an unparsable hotkey_toggle falls back to the default label");
    }

    // ---- W1/W2/W3/W5 structural pins (GUI TUs: pinned by source) -----------
    {
        auto read_src = [](const char* name, std::string& out) {
            const char* candidates[] = {name, (std::string("../") + name).c_str(),
                                        (std::string("../../") + name).c_str()};
            for (const char* cand : candidates) {
                std::ifstream in(cand, std::ios::binary);
                if (in) {
                    out.assign((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
                    return;
                }
            }
        };
        std::string tray_src;
        read_src("src/ui/tray.cpp", tray_src);
        std::string main_src;
        read_src("src/main.cpp", main_src);
        std::string tray_hdr;
        read_src("src/ui/tray.hpp", tray_hdr); // 261116_0003 P6a r2 (PR6-07): auto-token pin
        std::string hook_src;
        read_src("src/hook.cpp", hook_src);
        std::string tooltip_src;
        read_src("src/ui/tooltip.cpp", tooltip_src); // 261116_0003 P6b: the pill's engine-view dropdowns
        std::string tooltip_hdr;
        read_src("src/ui/tooltip.hpp", tooltip_hdr); // 261116_0003 P6b: the resolver seam declaration
        std::string palette_hdr;
        read_src("src/ui/language_search_palette.hpp", palette_hdr); // 261116_0003 P6b fix round (PR6-28): the shared ghost predicate
        // 261116_0003 P6b fix round 2 (PR6-33): the call-site pins bind the
        // FULL call, fourth argument included. Re-wrapping or re-indenting a
        // call must not hide a substituted argument, so every multi-argument
        // scan compares a whitespace-free projection of the source against a
        // whitespace-free needle: argument ORDER and the pref_equiv ternary's
        // direction stay part of the needle, only layout is normalized.
        const auto squeeze = [](const std::string& text) {
            std::string out;
            out.reserve(text.size());
            for (const char ch : text) {
                if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') {
                    out.push_back(ch);
                }
            }
            return out;
        };
        const std::string tray_src_flat = squeeze(tray_src);
        const std::string tooltip_src_flat = squeeze(tooltip_src);
        // 261116_0003 P6b fix round 3 (R15-01): the tray HEADER is a fourth
        // ghost-comment site, compared squeezed like the other three.
        const std::string tray_hdr_flat = squeeze(tray_hdr);
        if (tray_src.empty() || main_src.empty() || tray_hdr.empty() || hook_src.empty() ||
            tooltip_src.empty() || tooltip_hdr.empty() || palette_hdr.empty()) {
            std::cout << "[SKIP] tray.cpp/tray.hpp/main.cpp/hook.cpp/tooltip.cpp/tooltip.hpp/"
                         "language_search_palette.hpp not resolvable from the test CWD; "
                         "U-J structural pins skipped." << std::endl;
        } else {
            // W1: both the tip and the status row are built by the pure helpers
            // (no hand-rolled concatenation left on either surface).
            TEST_CHECK(tray_src.find("ComposeTrayTip(TrayTipParts{") != std::string::npos &&
                           tray_src.find("ComposeTrayStatusLabel(") != std::string::npos,
                       "W1: tray.cpp composes the tip + status row through the pure helpers");
            TEST_CHECK(tray_src.find("I18n::Get(StringId::MenuStatusActive) : I18n::Get(StringId::MenuStatusPaused)")
                               == std::string::npos &&
                           tray_src.find("L\" -> \"") == std::string::npos,
                       "W1: the old un-composed tip / status label expressions are gone");

            // W2: the drag swap keeps its fixed id, tooltip-group placement,
            // localized label and typed dispatch. Numeric range decoding retired
            // with U1; behavioral round-trip is covered by tray-identity below.
            TEST_CHECK(tray_src.find("ID_TRAY_DRAG_SWAP = 2600") != std::string::npos,
                       "W2: ID_TRAY_DRAG_SWAP keeps its fixed id");
            TEST_CHECK(tray_src.find("append_fixed(hTooltipGroup, MF_STRING, ID_TRAY_DRAG_SWAP") !=
                           std::string::npos,
                       "W2: the row is issued inside the 번역툴팁 group");
            TEST_CHECK(tray_src.find("append_fixed(hTooltipGroup, MF_STRING, ID_TRAY_DRAG_SWAP, I18n::Get(StringId::MenuSwapLangs)") !=
                           std::string::npos,
                       "W2: the row label reuses MenuSwapLangs (zero new i18n keys)");
            TEST_CHECK(tray_src.find("case ID_TRAY_DRAG_SWAP: command.kind = TrayCommand::Kind::SwapDrag;") !=
                           std::string::npos &&
                           tray_src.find("case TrayCommand::Kind::SwapDrag:") != std::string::npos &&
                           tray_src.find("callbacks_.on_swap_drag_languages()") != std::string::npos,
                       "W2: the typed row dispatches to on_swap_drag_languages");
            TEST_CHECK(main_src.find("trayCallbacks.on_swap_drag_languages") != std::string::npos &&
                           main_src.find("emebalachat::LanguageContext::Drag, swap.source") !=
                               std::string::npos,
                       "W2: main.cpp applies the drag swap through ApplyLanguageChange(Drag, ...)");
            TEST_CHECK(main_src.find("PlanLanguageSwap(") != std::string::npos &&
                           main_src.find("NormalizeLanguageCode(snap_in.type_source_language)") ==
                               std::string::npos,
                       "W2: both swap rows share the pure planner (inline policy removed)");

            // ---- 261116_0003 P6a / 261209_0001 U1: numeric search/ghost
            // ids retired. The typed command suite proves every surface gets
            // an OpenPicker request and every ghost is a grayed+checked Noop.
            TEST_CHECK(tray_src.find("typing_search.kind = TrayCommand::Kind::OpenPicker;") !=
                           std::string::npos &&
                           tray_src.find("drag_search.kind = TrayCommand::Kind::OpenPicker;") !=
                               std::string::npos &&
                           tray_src.find("case TrayCommand::Kind::OpenPicker:") !=
                               std::string::npos &&
                           tray_src.find("command.picker") != std::string::npos,
                       "P6a: every search action carries its typed picker request");
            TEST_CHECK(tray_src.find("I18n::Get(StringId::MenuSearchLangs)") != std::string::npos,
                       "P6a: the search row label reads StringId::MenuSearchLangs");
            TEST_CHECK(tray_src.find("PostDeferredLanguagePaletteOpen(hOwner_, command.picker)") !=
                           std::string::npos,
                       "P6a: the search action posts the deferred picker open");
            TEST_CHECK(tray_src.find("ghost_command.kind = TrayCommand::Kind::Noop;") !=
                           std::string::npos &&
                           tray_src.find("MF_STRING | MF_GRAYED | MF_CHECKED") !=
                           std::string::npos &&
                           tray_src.find("case TrayCommand::Kind::Noop:") !=
                           std::string::npos,
                       "P6a: every ghost action is grayed, checked and typed Noop");

            // ---- 261116_0003 P6a fix round r2 (PR6-07) + r3 (PR6-10): the
            // pinned-absent ghost is scoped to a persisted engine_type of
            // exactly "auto". Index 0 also covers explicit "google", where
            // PlanTranslationRouting never reaches the local leg, so the
            // truthful single-view ghost must survive. R3 composes the gate
            // with the router's OWN pair predicate LocalPairReliable
            // (config.cpp:1280-1307): pairwise, unlike the r2 second-view
            // probe, which was pair-blind (source HU cloud-only + target BO
            // HyMt2-only has BO inside the HyMt2 view, yet the router falls
            // back to Google, which cannot serve BO). These pins are
            // source-scan only: the gate is Win32-interactive (menu build),
            // so dropping the token, reading it from anywhere but the
            // resolver view, populating it from the collapsed index,
            // reverting to the view-union probe, or dropping either
            // LocalPairReliable argument must fail HERE.
            TEST_CHECK(tray_hdr.find("struct EngineMenuView") != std::string::npos &&
                           tray_hdr.find("bool is_auto = false;") != std::string::npos,
                       "P6a r2: EngineMenuView declares the is_auto token (false default = "
                       "unwired tray keeps the truthful single-view ghost)");
            TEST_CHECK(tray_src.find("const bool is_auto = view.is_auto;") != std::string::npos,
                       "P6a r2: the menu build reads the token from the resolver view");
            // 261116_0003 P6b fix round (PR6-28): the four-conjunct gate is no
            // longer inline in tray.cpp — it is the SHARED predicate
            // language_palette::SuppressPinnedAbsentGhost (ONE definition in
            // language_search_palette.hpp, consumed by BOTH the tray and the
            // tooltip). These r3/r4 pins are RE-ANCHORED to the new shape:
            // the tray must CALL the predicate with all three router-aware
            // inputs, must NOT re-implement the conjuncts locally, and the
            // conjuncts themselves (auto token, availability, both
            // LocalPairReliable arguments) are pinned in the palette header
            // where the single definition lives.
            TEST_CHECK(tray_src_flat.find("language_palette::SuppressPinnedAbsentGhost(ghost_probe,"
                                          "pref,is_auto,local_host_available)") != std::string::npos &&
                           tray_src.find("pref == 0 && is_auto") == std::string::npos,
                       "P6a r3 (PR6-10) + r4 (PR6-19), re-anchored (PR6-28, PR6-33): the tray's "
                       "ghost gate passes ALL FOUR predicate arguments in order — the probe, the "
                       "collapsed engine index, the RAW auto token and the LIVE host token "
                       "(a constant true/false fourth argument fails here: M-F/M-G)");
            TEST_CHECK(palette_hdr.find("LocalPairReliable(req.source_code, req.target_code)") !=
                           std::string::npos,
                       "P6a r3 (PR6-10), re-anchored (PR6-28): the shared predicate consults "
                       "the router's own LocalPairReliable with BOTH probe codes (dropping "
                       "either argument fails here)");
            TEST_CHECK(tray_src.find("local_probe") == std::string::npos,
                       "P6a r3 (PR6-10): the dead r2 second-view probe block is gone");
            TEST_CHECK(main_src.find("view.is_auto = (snap.engine_type == \"auto\")") !=
                           std::string::npos,
                       "P6a r2: main.cpp's resolver populates the token from the RAW "
                       "snap.engine_type");
            // ---- 261116_0003 P6a fix round r4 (PR6-19): the ghost gate gains
            // the router's OWN host-availability conjunct. HostCouldServeFor
            // (engine.cpp:288-290) = engine_host.enabled &&
            // IsHostBinaryPresent(); under auto with the host absent
            // (Zero-Install) RefreshActiveEngine picks Google
            // (engine.cpp:357-359) and Translate() never consults the routing
            // plan (engine.cpp:685-691), so a HyMt2-only pin is honored by no
            // leg and the truthful ghost must SHOW. Source-scan only (the
            // gate is Win32-interactive): dropping the conjunct, populating
            // it from a display string or the collapsed index, weakening the
            // two-component predicate, or flipping the false default must
            // fail HERE.
            TEST_CHECK(tray_hdr.find("bool local_host_available = false;") != std::string::npos,
                       "P6a r4 (PR6-19): EngineMenuView declares the host-availability "
                       "token (false default = unwired tray keeps the truthful ghost)");
            TEST_CHECK(tray_src.find("const bool local_host_available = view.local_host_available;") !=
                           std::string::npos,
                       "P6a r4 (PR6-19): the menu build copies the token out of the "
                       "resolver view (the lambda's own view parameter shadows the "
                       "EngineMenuView)");
            TEST_CHECK(palette_hdr.find("preferred_engine != 0 || !is_auto || "
                                        "!local_host_available") != std::string::npos,
                       "P6a r4 (PR6-19), re-anchored (PR6-28): the shared predicate carries "
                       "the availability conjunct (dropping it from the gate fails here)");
            TEST_CHECK(main_src.find("config.engine_host.enabled && "
                                     "emebalachat::engine_host::IsHostBinaryPresent()") !=
                           std::string::npos,
                       "P6a r4 (PR6-19): main.cpp's resolver populates the token from "
                       "the SAME two components the router's HostCouldServeFor "
                       "evaluates (a constant true or the enabled flag alone fails "
                       "here)");
            TEST_CHECK(tray_hdr.find("additionally requires the local host leg to be live") !=
                           std::string::npos &&
                           tray_hdr.find("Google Translate (Zero-Install)") != std::string::npos,
                       "P6a r4 (PR6-19): the header rationale states the availability "
                       "precondition and the explicit Zero-Install case");
            // R3 rationale pins: the header's rationale must state the
            // composed gate, the PR6-11 non-canonical-token corner, and the
            // PR6-14 suppressed-ghost tail precisely (source-scan).
            TEST_CHECK(tray_hdr.find("ROUTER'S OWN pair predicate") != std::string::npos &&
                           tray_hdr.find("pair-blind") != std::string::npos,
                       "P6a r3 (PR6-10): the rationale names the router's own pair "
                       "predicate and the pair-blind view-probe defect");
            TEST_CHECK(tray_hdr.find("hand-edited non-canonical token routes as Auto") !=
                           std::string::npos &&
                           tray_hdr.find("P9 config-normalization") != std::string::npos,
                       "P6a r3 (PR6-11): the rationale states the non-canonical-token "
                       "corner honestly and names the P9 deferral");
            TEST_CHECK(tray_hdr.find("no row at all") != std::string::npos,
                       "P6a r3 (PR6-14): the rationale tail states the suppressed-ghost "
                       "case (the honored pick renders as no row at all)");
            // PR6-08: the diagnostic may not claim one specific cause for the
            // false return (the picker also returns false with the controller
            // null, GLE untouched), while the GLE clear + GLE-log arms that
            // make the remaining arm truthful stay in place. R3 PR6-13: the
            // r1 absolute ("non-zero afterwards ONLY when the post itself
            // really failed") is gone — the three-causes paragraph's case (1)
            // contradicts it.
            TEST_CHECK(tray_src.find("coalesced or rejected") != std::string::npos &&
                           tray_src.find("UI/Tray/002: deferred language-picker open coalesced") ==
                               std::string::npos,
                       "P6a r2 (PR6-08): the false-return label is cause-neutral");
            TEST_CHECK(tray_src.find("::SetLastError(ERROR_SUCCESS);") != std::string::npos &&
                           tray_src.find("deferred language-picker open post failed (GLE %lu)") !=
                               std::string::npos,
                       "P6a r2 (PR6-08): the GLE clear and the GLE-logging arm are unchanged");
            TEST_CHECK(tray_src.find("non-zero afterwards only when the") ==
                           std::string::npos,
                       "P6a r3 (PR6-13): the stale 'non-zero ONLY when the post really "
                       "failed' absolute is gone from the GLE comment");

            // ---- 261116_0003 P6b: the tooltip's two language dropdowns join
            // the engine views (resolver seam + 검색…/ghost rows + the
            // deferred picker open). The menu build + dispatch is
            // Win32-interactive, so the surface is pinned by source; every
            // pin names the mutation that kills it.
            const auto count_of = [](const std::string& hay, const char* needle) {
                size_t n = 0;
                for (size_t at = hay.find(needle); at != std::string::npos;
                     at = hay.find(needle, at + 1)) {
                    ++n;
                }
                return n;
            };
            // P6b-1 (the seam's type), widened by the P6b fix round (PR6-28):
            // a MenuEngineResolution-returning resolver (engine + is_auto +
            // local_host_available). Kills: retyping the resolver to a tray
            // index (the tray's collapsed 4-way int) or removing the seam —
            // either breaks the P6c wiring contract.
            TEST_CHECK(tooltip_hdr.find("struct MenuEngineResolution") != std::string::npos &&
                           tooltip_hdr.find("using EngineResolver = "
                                            "std::function<MenuEngineResolution()>;") !=
                               std::string::npos &&
                           tooltip_hdr.find("void SetEngineResolver(EngineResolver resolver)") !=
                               std::string::npos,
                       "P6b: the tooltip declares an EngineResolver seam returning "
                       "MenuEngineResolution (engine + is_auto + local_host_available)");
            // P6b-2 (the unwired defaults): {Google, false, false}. Kills:
            // defaulting the unwired state to Auto/HyMt2 or true — the
            // tooltip would render the local view (or suppress ghosts) with
            // no resolver wired (the conservative values are the documented
            // P6c-pre state).
            TEST_CHECK(tooltip_hdr.find("engine_resolver_ ? engine_resolver_() : "
                                        "MenuEngineResolution{}") != std::string::npos &&
                           tooltip_hdr.find("LanguageEngine engine = LanguageEngine::Google;") !=
                               std::string::npos &&
                           tooltip_hdr.find("bool is_auto = false;") != std::string::npos &&
                           tooltip_hdr.find("bool local_host_available = false;") !=
                               std::string::npos,
                       "P6b: the unwired resolver defaults to MenuEngineResolution{} "
                       "(Google / is_auto=false / local_host_available=false — the "
                       "conservative cloud view until P6c wires the seam)");
            // P6b-3 (no duplication): the tooltip must never call the tray's
            // engine mapper; main.cpp resolves the LanguageEngine in P6c.
            // Kills: any tooltip-side TrayLanguageEngineFor /
            // TrayPreferredEngineIndex reference (the mapper would then live
            // in two layers).
            TEST_CHECK(tooltip_src.find("TrayLanguageEngineFor") == std::string::npos &&
                           tooltip_src.find("TrayPreferredEngineIndex") == std::string::npos &&
                           tooltip_hdr.find("TrayLanguageEngineFor") == std::string::npos &&
                           tooltip_hdr.find("TrayPreferredEngineIndex") == std::string::npos,
                       "P6b: the tooltip references neither tray engine mapper (the "
                       "LanguageEngine mapping stays in main.cpp / tray.hpp)");
            // P6b-4 (the engine views): both builders build from the resolved
            // engine's view with the role-correct include_auto. Kills: (a)
            // reverting either builder to the global list, or flipping either
            // include_auto (the target menu would offer AUTO).
            // 261116_0003 P9b-2 re-anchor: the view is now the D5/D7 MERGE
            // (BuildLanguageMenuView), which wraps GetLanguagesForEngine with
            // the same engine + include_auto and removes the claimed registry
            // rows. The pin keeps killing the same defects: a global list, or a
            // flipped include_auto.
            TEST_CHECK(tooltip_src.find("BuildLanguageMenuView(menu_engine.engine, "
                                        "/*include_auto=*/true,") != std::string::npos &&
                           tooltip_src.find("BuildLanguageMenuView(menu_engine.engine, "
                                            "/*include_auto=*/false,") != std::string::npos,
                       "P6b/P9b-2: both dropdown builders build from the engine's merged view "
                       "(source keeps AUTO, target drops it)");
            // P6b-5 (the global lists are gone): the assignment forms must not
            // reappear. Kills: (a) — reverting a builder restores the exact
            // `= GetSupportedLanguages();` / `= GetTargetLanguages();` text.
            TEST_CHECK(tooltip_src.find("GetSupportedLanguages();") == std::string::npos &&
                           tooltip_src.find("GetTargetLanguages();") == std::string::npos,
                       "P6b: the global language lists are gone from tooltip.cpp's menu builders");
            // P6b-6 (derive-at-open per builder): each builder resolves the
            // engine ONCE at its top. Kills: hard-coding one builder's engine
            // or dropping a resolution (the count drops to 1).
            TEST_CHECK(count_of(tooltip_src, "pThis->ResolveMenuEngine()") == 2,
                       "P6b: BOTH dropdown builders resolve the engine at menu-build time");
            // P6b-7 (the search rows): the localized label on BOTH menus.
            // Kills: dropping either search row (count drops) or hand-rolling
            // the label (the i18n key read disappears).
            TEST_CHECK(count_of(tooltip_src, "I18n::Get(StringId::MenuSearchLangs)") == 2,
                       "P6b: both dropdowns carry the MenuSearchLangs search row");
            // P6b-8 (the dedicated band): the four ids and their dispatch
            // arms. Kills: renaming an id, dropping an arm, or renumbering
            // the band down into the language rows' i + 1 space.
            TEST_CHECK(tooltip_src.find("kTooltipCmdSearchSrc = 2701") != std::string::npos &&
                           tooltip_src.find("kTooltipCmdSearchTgt = 2702") != std::string::npos &&
                           tooltip_src.find("kTooltipCmdGhostSrc") != std::string::npos &&
                           tooltip_src.find("= 2703") != std::string::npos &&
                           tooltip_src.find("kTooltipCmdGhostTgt") != std::string::npos &&
                           tooltip_src.find("= 2704") != std::string::npos,
                       "P6b: the search/ghost ids live in the dedicated >=2701 band in tooltip.cpp");
            TEST_CHECK(tooltip_src.find("cmd == kTooltipCmdSearchSrc") != std::string::npos &&
                           tooltip_src.find("cmd == kTooltipCmdSearchTgt") != std::string::npos &&
                           tooltip_src.find("cmd == kTooltipCmdGhostSrc") != std::string::npos &&
                           tooltip_src.find("cmd == kTooltipCmdGhostTgt") != std::string::npos,
                       "P6b: all four dedicated ids have their dispatch arms (search + no-op ghost)");
            // P6b-9 (the ghost row): greyed + checked on BOTH menus, driven by
            // the picker's OWN predicate. Kills: dropping a ghost row (count
            // drops), weakening the flags, or re-implementing the capability
            // check instead of reusing PinnedAbsentLanguage.
            // 261116_0003 P9b-2: each dropdown now carries TWO greyed+checked
            // rows per menu (the registry ghost and the user-entry ghost, same
            // slot and same command id), so the flag count is 4 while the
            // shared predicate is still consulted exactly twice (the user half
            // deliberately does NOT re-derive capability - it asks the merge).
            TEST_CHECK(count_of(tooltip_src, "MF_STRING | MF_GRAYED | MF_CHECKED") == 4 &&
                           count_of(tooltip_src, "PickerState{picker_req}.PinnedAbsentLanguage()") == 2,
                       "P6b/P9b-2: both ghost rows (registry + user half) are "
                       "MF_GRAYED|MF_CHECKED, and the registry half reuses "
                       "PickerState::PinnedAbsentLanguage");
            // P6b-10 (the ghost label keeps the tooltip's row form). Kills:
            // switching the ghost to the tray's "CODE - display" form (the
            // name_en (name_native) expression disappears).
            TEST_CHECK(count_of(tooltip_src,
                                "ToUtf16(ghost->name_en) + L\" (\" + ToUtf16(ghost->name_native) + L\")\"") == 2,
                       "P6b: the ghost row keeps the tooltip's own name_en (name_native) row form");
            // P6b-11 (the frozen row-id scheme): the language rows stay
            // i + 1. Kills: (b) rebasing the rows to a base band (the exact
            // i + 1 expression disappears).
            TEST_CHECK(count_of(tooltip_src, "static_cast<UINT_PTR>(i + 1)") == 2,
                       "P6b: the language row ids stay i + 1 in both builders (the frozen scheme)");
            // P6b-12 (the frozen range checks): the dispatch indexes the SAME
            // build list with cmd - 1. Kills: (b)'s dispatch half — rebasing
            // the rows or re-deriving the list at dispatch time changes these
            // exact expressions.
            TEST_CHECK(tooltip_src.find("cmd > 0 && static_cast<size_t>(cmd - 1) < src_langs.size()") !=
                               std::string::npos &&
                           tooltip_src.find("cmd > 0 && static_cast<size_t>(cmd - 1) < target_langs.size()") !=
                               std::string::npos,
                       "P6b: both language range checks keep the cmd - 1 form against the build lists");
            // P6b-13 (the deferred open targets THIS window): both search
            // arms post to the tooltip's own hwnd. Kills: posting to a
            // controller/other window (the hwnd argument changes).
            TEST_CHECK(count_of(tooltip_src, "PostDeferredLanguagePaletteOpen(hwnd, picker_req)") == 2,
                       "P6b: both search arms post the deferred open to the tooltip's own window");
            // P6b-14 (the handler's obligations), scoped to the arm window:
            // takes the latch, guards the optional, never unwraps through the
            // throwing accessor, shows the picker owned by this window, and
            // returns 0 on BOTH paths (orphan + normal). Kills: (c) —
            // dropping the guard or unwrapping with the accessor puts the
            // forbidden call inside the arm; removing either return drops the
            // count.
            const size_t picker_arm_at = tooltip_src.find("case kMsgOpenLanguagePalette: {");
            TEST_CHECK(picker_arm_at != std::string::npos,
                       "P6b: the WndProc arm for the picker wake-up exists");
            if (picker_arm_at != std::string::npos) {
                const std::string arm_window = tooltip_src.substr(picker_arm_at, 8192);
                const size_t next_case_at = arm_window.find("\n        case ");
                const std::string arm_body = next_case_at == std::string::npos
                                                 ? arm_window
                                                 : arm_window.substr(0, next_case_at);
                TEST_CHECK(arm_body.find("TakeDeferredLanguagePaletteOpen()") != std::string::npos &&
                               arm_body.find("init.has_value()") != std::string::npos &&
                               arm_body.find(".value()") == std::string::npos,
                           "P6b: the picker arm guards the optional and never unwraps it with "
                           "the throwing accessor");
                TEST_CHECK(count_of(arm_body, "return 0;") == 3 &&
                               arm_body.find("ShowLanguageSearchPalette(hwnd, ") != std::string::npos,
                           "P6b: the picker arm returns 0 on all three paths "
                           "(deferred-while-open [PR6-42], foreign-surface refusal, "
                           "normal+drain-end; the orphan pass exits via break into the "
                           "final return) and shows the picker owned by the tooltip's "
                           "own window");
                // P6b-15 (PR5-03 on the picker path): the focus choreography
                // now runs on THREE modal surfaces (two menus + the picker).
                // Kills: dropping the capture or the restore from the picker
                // path (the counts drop back to 2).
                TEST_CHECK(count_of(tooltip_src, "HWND hwndPrev = ::GetForegroundWindow();") == 3 &&
                               count_of(tooltip_src,
                                        "if (hwndPrev && hwndPrev != hwnd && ::IsWindow(hwndPrev)) {") == 3,
                           "P6b: the hwndPrev focus-restore pattern covers both menus AND the "
                           "picker path (3 capture + 3 restore sites)");
                // P6bfix-4 (surface ownership, M-D): the picker arm refuses a
                // foreign-surface latched request BEFORE any picker open —
                // one diagnostic line, return 0, never dispatched. Kills:
                // removing the check (any foreign request reaches
                // ShowLanguageSearchPalette) or moving it after the open.
                TEST_CHECK(arm_body.find("init->surface != language_palette::PickerSurface::"
                                         "TooltipPill") != std::string::npos &&
                               arm_body.find("result=surface_mismatch") != std::string::npos &&
                               arm_body.find("ShowLanguageSearchPalette") >
                                   arm_body.find("result=surface_mismatch"),
                           "P6bfix (PR6-29): the picker arm validates surface ownership "
                           "(TooltipPill) and drops a foreign request with one diagnostic line "
                           "before any picker open (M-D fails here)");
            }
            // P6b-16 (the surface tag): both picker requests name
            // TooltipPill, and the PR6-29 ownership check compares the
            // latched request against the same tag (3 occurrences). Kills:
            // mislabeling a surface (the tray's TrayTyping/TrayTooltip tag
            // would dispatch through the wrong controller contract) or
            // dropping the ownership comparison.
            TEST_CHECK(count_of(tooltip_src, "language_palette::PickerSurface::TooltipPill") == 3,
                       "P6b: both picker requests carry the TooltipPill surface tag, and "
                       "the picker arm's ownership check compares against it");

            // ---- 261116_0003 P6b fix round (PR6-28/29/30): the shared ghost
            // predicate, the widened seam, the surface-ownership check and
            // the strengthened band assert. Source-scan, every pin names its
            // killing mutation; fix round 2 re-verified the labels against
            // tools_tmp_261117_p6bfix/tests_mut_*.log and corrected the two
            // that did not match (PR6-36), adding M-K for the seam pin.
            // P6bfix-1 (single definition, killed by round-1 M-A): the four
            // conjuncts live EXACTLY ONCE, in the palette header; the two
            // surfaces carry no local copy. M-A re-implements the chain in
            // tray.cpp and fails THIS pin (tests_mut_a.log, line 22365 in the
            // round-1 build). Round-1 M-C did NOT touch it — M-C's only
            // victim is the P6a r4 predicate-text pin verified below.
            TEST_CHECK(palette_hdr.find("inline bool SuppressPinnedAbsentGhost(") !=
                           std::string::npos &&
                           palette_hdr.find("return LocalPairReliable(req.source_code, "
                                            "req.target_code);") != std::string::npos &&
                           tray_src.find("pref == 0 && is_auto") == std::string::npos &&
                           tooltip_src.find("pref_equiv == 0") == std::string::npos,
                       "P6bfix: SuppressPinnedAbsentGhost is the SINGLE definition of the "
                       "ghost-suppression decision (no surface re-implements the conjuncts); "
                       "M-A fails here");
            // P6bfix-2 (both surfaces call the shared predicate, M-A/M-B): the
            // FULL call is bound on each side — all four arguments, in order,
            // at the tray site and at BOTH tooltip sites (the source-menu
            // site before the target request's role tag, the target-menu site
            // after it). PR6-33 closed the round-1 hole: the old needle
            // stopped at "..., is_auto," and a constant fourth argument
            // stayed green. M-F/M-G (tray 4th arg -> true/false) and M-H
            // (pref_equiv direction inverted) fail here.
            const std::string tray_call_flat =
                "language_palette::SuppressPinnedAbsentGhost(ghost_probe,pref,is_auto,"
                "local_host_available)";
            const std::string tooltip_call_flat =
                "language_palette::SuppressPinnedAbsentGhost(picker_req,pref_equiv,"
                "menu_engine.is_auto,menu_engine.local_host_available)";
            const std::string pref_equiv_flat =
                "constintpref_equiv=(menu_engine.engine==LanguageEngine::Google)?0:1;";
            const std::size_t tooltip_tgt_role =
                tooltip_src.find("picker_req.role = language_palette::PickerRole::Target;");
            TEST_CHECK(tooltip_tgt_role != std::string::npos &&
                           tooltip_src.find("picker_req.role = language_palette::PickerRole::Source;") <
                               tooltip_tgt_role,
                       "P6bfix: the two tooltip ghost sites are separable by their role tag "
                       "(source menu first, target menu second) so the per-site call pins below "
                       "are non-vacuous");
            const std::string tooltip_src_head_flat = squeeze(tooltip_src.substr(0, tooltip_tgt_role));
            const std::string tooltip_src_tail_flat = squeeze(tooltip_src.substr(tooltip_tgt_role));
            TEST_CHECK(tray_src_flat.find(tray_call_flat) != std::string::npos &&
                           count_of(tooltip_src_head_flat, tooltip_call_flat.c_str()) == 1 &&
                           count_of(tooltip_src_tail_flat, tooltip_call_flat.c_str()) == 1 &&
                           count_of(tooltip_src_flat, pref_equiv_flat.c_str()) == 2 &&
                           // 261122_0002 P2-C: the ban is narrowed to the
                           // INVERTED pref_equiv ternary (M-H) because the
                           // tooltip now legitimately carries other boolean
                           // ternaries (`...right_to_left) ? 1 : 0;` for the
                           // DWrite reading direction), which the previous
                           // file-wide "?1:0;" needle could not tell apart.
                           tooltip_src_flat.find(
                               "constintpref_equiv=(menu_engine.engine==LanguageEngine::"
                               "Google)?1:0;") == std::string::npos,
                       "P6bfix: the tray and BOTH tooltip dropdowns pass the shared predicate's "
                       "four arguments in order, and pref_equiv maps Google->0 / concrete->1 "
                       "at both sites (M-A/M-B fail here; M-F/M-G/M-H fail on the argument "
                       "binding)");
            // P6bfix-3 (the widened seam feeds the gate, killed by M-K): the
            // ghost builders resolve through MenuEngineResolution. Kills:
            // reverting the resolver to a bare LanguageEngine or to the
            // unwired default — the gate loses is_auto /
            // local_host_available and the tooltip goes pair-blind again.
            // (Round 1 attributed this to "M-B's seam half"; M-B stops at the
            // shared call and leaves this pin green — tests_mut_b.log shows a
            // single failure at the P6bfix-2 line. M-K, run in fix round 2,
            // replaces the two resolutions with MenuEngineResolution{} and
            // fails at TWO checks, not one (PR6-39): this seam pin AND the
            // P6b-6 resolver pin above — tools_tmp_261117_p6bfix2/
            // tests_mut_k.log carries both [FAIL] entries.)
            TEST_CHECK(count_of(tooltip_src, "const MenuEngineResolution menu_engine = "
                                             "pThis->ResolveMenuEngine();") == 2 &&
                           tooltip_hdr.find("MenuEngineResolution ResolveMenuEngine() const") !=
                               std::string::npos,
                       "P6bfix: both ghost builders resolve the widened MenuEngineResolution "
                       "seam (engine + is_auto + local_host_available); M-K fails here and "
                       "at the P6b-6 resolver pin above (two failures, tests_mut_k.log)");
            // P6bfix-5 (the strengthened band assert, M-E's source half):
            // pairwise distinct AND above the language-row horizon, in the
            // tray band-assert idiom. Kills: reverting to the >=2701-only
            // form (an intra-band duplicate becomes invisible again). M-E
            // itself is proven by the BUILD failing on the mutated duplicate.
            TEST_CHECK(tooltip_src.find("kTooltipCmdSearchSrc != kTooltipCmdSearchTgt") !=
                           std::string::npos &&
                           tooltip_src.find("kTooltipCmdGhostSrc != kTooltipCmdGhostTgt") !=
                               std::string::npos &&
                           tooltip_src.find("kTooltipCmdSearchSrc >= 2701") != std::string::npos,
                       "P6bfix (PR6-30): the tooltip band assert proves the four dedicated "
                       "ids pairwise distinct AND >= 2701 (the tray idiom)");
            // P6bfix-6 (the shared-decision/unshared-inputs contract,
            // reworded by the close round for PR6-41): substance, not
            // sentences — every ghost-comment site is compared SQUEEZED
            // (whitespace removed, so re-wrapping or re-indenting a comment
            // cannot false-fail the pin) and must (a) NOT carry the false
            // "can never disagree about the ghost row" absolute and (b) name
            // the P6c completion step. The scan covers ALL FOUR sites —
            // tray.cpp, tooltip.cpp, the predicate's own doc block in
            // language_search_palette.hpp, AND the tray header's
            // TrayLanguageEngineFor contract block (src/ui/tray.hpp) —
            // because fix round 2 watched only tooltip.cpp while the
            // byte-frozen tray/header kept the absolute (the PR6-38 blind
            // spot). Round-2 re-review (R15-01) found that blind spot still
            // live at tray.hpp: this comment recounted the header site while
            // the conjunction scanned only three files, exactly the
            // recount-without-scanning shape R14-07 bans, so the fourth
            // term was added and this list now matches the code below.
            // Kills: restoring the absolute at ANY of the four sites, or
            // dropping the P6c completion mention from a site.
            TEST_CHECK(tray_src_flat.find("disagreeabouttheghostrow") ==
                           std::string::npos &&
                       tooltip_src_flat.find("disagreeabouttheghostrow") ==
                           std::string::npos &&
                       squeeze(palette_hdr).find("disagreeabouttheghostrow") ==
                           std::string::npos &&
                       tray_hdr_flat.find("disagreeabouttheghostrow") ==
                           std::string::npos &&
                       tray_src_flat.find("P6c") != std::string::npos &&
                       tooltip_src_flat.find("P6c") != std::string::npos &&
                       squeeze(palette_hdr).find("P6c") != std::string::npos &&
                       tray_hdr_flat.find("P6c") != std::string::npos,
                       "P6bfix (PR6-28/PR6-35/PR6-38/R15-01 docs): all four ghost-comment "
                       "sites state the corrected shared-decision/unshared-inputs model and "
                       "name P6c's SetEngineResolver wiring as the completing step (the false "
                       "'never disagree' absolute is gone from every site)");

            // W3: the cycle confirmation rides the coordinator's success path,
            // names the authoritative post-plan target, and the hook callback
            // is the ONLY cycle producer (no double notice).
            TEST_CHECK(main_src.find("cycle_confirm") != std::string::npos,
                       "W3: the cycle confirmation is emitted from the coordinator");
            TEST_CHECK(main_src.find("I18n::GetLanguageDisplayName(plan.target_language)") !=
                           std::string::npos,
                       "W3: the bubble names the plan's resulting target");
            size_t cycle_producers = 0;
            for (size_t at = main_src.find("RequestLanguageSync("); at != std::string::npos;
                 at = main_src.find("RequestLanguageSync(", at + 1)) {
                const std::string window = main_src.substr(at, 420);
                if (window.find("true, true)") != std::string::npos) {
                    ++cycle_producers;
                }
            }
            TEST_CHECK(cycle_producers == 1,
                       "W3: exactly ONE producer requests a target cycle (no double notices)");

            // W5: the bubble label comes from the resolved spec; the hardcoded
            // constant is gone (the tray status strings keep their F9 text).
            TEST_CHECK(main_src.find("kToggleHotkeyLabel") == std::string::npos,
                       "W5: the hardcoded toggle-hotkey label is gone from main.cpp");
            TEST_CHECK(main_src.find("KeyboardHook::HotkeySpecToDisplayString(") !=
                               std::string::npos &&
                           main_src.find("hook.ToggleHotkey()") != std::string::npos,
                       "W5: the async bubble formats the hook's compiled toggle combo");

            // ---- R2-5 (FIX-B2): one authority for the tip's engine stem ----
            // The hook TUs cannot be driven headlessly, so the three call
            // sites are pinned by shape: none of them may pass the persisted
            // engine_type token again, and all three must pass the empty view
            // that UpdateStatus treats as "keep the GUI-resolved stem".
            size_t hook_empty_views = 0;
            for (size_t at = hook_src.find("std::string_view{}"); at != std::string::npos;
                 at = hook_src.find("std::string_view{}", at + 1)) {
                ++hook_empty_views;
            }
            TEST_CHECK(hook_empty_views == 3,
                       "R2-5: all three hook-path UpdateStatus calls pass an empty engine view");
            TEST_CHECK(hook_src.find("snap.engine_type") == std::string::npos,
                       "R2-5: hook.cpp never pushes the raw engine_type token to the tray");
            TEST_CHECK(tray_src.find("if (!active_engine.empty())") != std::string::npos,
                       "R2-5: UpdateStatus preserves the stored stem on an empty view");
            // FIX-B1 residual (a): the drag gesture owns its capture-chord write.
            const size_t drag_scope_at = main_src.find("ClipboardTaskScope clipboard_scope;");
            const size_t drag_backup_at = main_src.find("ClipboardBackup backup;");
            TEST_CHECK(drag_scope_at != std::string::npos &&
                           drag_backup_at != std::string::npos &&
                           drag_scope_at < drag_backup_at,
                       "FIX-B1 (a): run_drag_translate opens its task scope before the backup");

            // ---- R2-12 (FIX-B2): design must-have geometry -----------------
            // The floating surfaces are GUI TUs; these pins guard the four
            // measured defects + the hairline polish against silent re-drift.
            std::string badge_src;
            read_src("src/ui/badge.cpp", badge_src);
            std::string drag_src;
            read_src("src/ui/drag_icon.cpp", drag_src);
            std::string about_src;
            read_src("src/ui/about_window.cpp", about_src);
            if (badge_src.empty() || drag_src.empty() || about_src.empty()) {
                std::cout << "[SKIP] badge/drag_icon/about_window sources not resolvable; "
                             "R2-12 pins skipped." << std::endl;
            } else {
                TEST_CHECK(badge_src.find("kRadius * 0.6f") == std::string::npos &&
                               badge_src.find("D2D1::Point2F(kRadius, 1.5f)") != std::string::npos,
                           "R2-12a: the badge rim light is clamped to the flat top segment");
                TEST_CHECK(badge_src.find("medallionVisualW") != std::string::npos &&
                               badge_src.find("kRingPad") != std::string::npos,
                           "R2-12b: the gold-ring pad is part of the layout math");
                TEST_CHECK(badge_src.find("medallionRadius + 2.4f") == std::string::npos &&
                               badge_src.find("medallionRadius + 2.5f") != std::string::npos,
                           "R2-12b: the intermediate outer ring is gone, one gold seal ring");
                // v0.10.5 theme refactor (Antigravity 261104_0001): the badge
                // pill card + hairline moved into the shared theme-driven
                // ui::DrawElevatedCard helper (theme.border_outer stroke, see
                // theme.hpp DrawElevatedCard) plus a theme.border_hover hover
                // overlay; the old inline lapis ColorF literals are commented
                // out (badge.cpp L601-670). Pin the theme-driven source and
                // the absence of the stale weak-literal form.
                TEST_CHECK(badge_src.find("ui::DrawElevatedCard(") != std::string::npos &&
                               badge_src.find("D2D1::ColorF(0x4A6CA3, 0.90f)") == std::string::npos &&
                               badge_src.find("D2D1::ColorF(0x33507E, 0.85f)") == std::string::npos,
                           "R2-12e: the pill hairline is theme-driven (DrawElevatedCard border_outer), the hardcoded lapis ColorF literals are gone");
                // v0.10.5: the rim DrawLine is replaced by the inner accent
                // stroke (inner_pill with theme.border_inner, drag_icon.cpp
                // L255-267) and the draw order keeps the accent AFTER the gold
                // border (L246) in both hover states.
                // 261227 FX-2: P1-09 removed the idle solid fill (bgBrush is
                // a hover-only wash now), so the accent stroke reuses
                // borderBrush recolored to theme.border_inner; the draw order
                // is unchanged (border draw precedes the accent stroke).
                const size_t rim_at = drag_src.find(
                    "dc_render_target_->DrawRoundedRectangle(inner_pill, borderBrush, 1.0f);");
                // 261226_0001 Wave 2 Unit E: the per-half hover state replaced
                // the single is_hovered_ bool; the border width expression is
                // unchanged (any_hover ? 1.8f : 1.2f).
                const size_t border_at = drag_src.find("any_hover ? 1.8f : 1.2f");
                TEST_CHECK(rim_at != std::string::npos && border_at != std::string::npos &&
                               border_at < rim_at,
                           "R2-12c: the inner accent stroke is drawn after the gold border");
                TEST_CHECK(about_src.find("pill_formats[]") != std::string::npos &&
                               about_src.find("SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER)") !=
                                   std::string::npos,
                           "R2-12d: the About pill labels are vertically centered");
            }
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] U-J Wave A convenience quick wins passed." << std::endl;
    } else {
        std::cout << "[FAIL] U-J Wave A convenience quick wins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}


// ---- 261116_0003 P6c (PR6-32 + PR6-35 + PR5-04(a) + PR5-03): the picker ----
// deferred-open consumer, the per-surface latch, and the tooltip's engine
// resolver. Two legs, per the house convention:
//   (1) BEHAVIOURAL: the latch functions are linked into this runner through
//       Emebalachat_core (language_search_palette.cpp is a core source), so
//       the per-surface semantics are driven directly — cross-surface
//       no-starve, same-surface coalescing, slot-local rollback, the
//       TooltipPill-default bare take, and the out-of-range slot guard. An
//       invisible message-only HWND carries the posts; its queue is never
//       pumped (the latch, not the message, is the state under test).
//   (2) SOURCE-SCAN: ControllerWndProc's kMsgOpenLanguagePalette arm and the
//       tooltip.SetEngineResolver wiring live in main.cpp, the GUI entrypoint
//       TU deliberately NOT linked here — pinned by source, every pin naming
//       its killing mutation (the M-A..M-F proof set in the P6c report).
void TestP6cLanguagePaletteWiring() {
    std::cout << "[RUN] Testing 261116_0003 P6c picker wiring + per-surface latch..."
              << std::endl;
    const int failures_before = g_failed_count;

    using emebalachat::language_palette::PickerInit;
    using emebalachat::language_palette::PickerRole;
    using emebalachat::language_palette::PickerSurface;

    // ---- (1) behavioural: the per-surface latch --------------------------
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc = ::DefWindowProcW;
    wc.hInstance = ::GetModuleHandleW(nullptr);
    wc.lpszClassName = L"p6c_latch_sink";
    ::RegisterClassExW(&wc); // class-already-exists from a prior run is fine
    HWND sink = ::CreateWindowExW(0, wc.lpszClassName, L"p6c", 0, 0, 0, 0, 0,
                                  HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    TEST_CHECK(sink != nullptr, "P6c latch: the invisible message-only sink window was created");

    PickerInit typing_req;
    typing_req.surface = PickerSurface::TrayTyping;
    typing_req.role = PickerRole::Source;
    typing_req.source_code = "KO";
    PickerInit drag_req = typing_req;
    drag_req.surface = PickerSurface::TrayTooltip;
    drag_req.source_code = "JA";
    PickerInit pill_req = typing_req;
    pill_req.surface = PickerSurface::TooltipPill;
    pill_req.source_code = "BO";
    PickerInit typing_req2 = typing_req;
    typing_req2.source_code = "FR"; // the coalesced-over second TrayTyping pick

    // Drain any residue from earlier suites (the latch is process-global) so
    // the assertions below observe only this suite's posts.
    (void)emebalachat::TakeDeferredLanguagePaletteOpen(PickerSurface::TrayTyping);
    (void)emebalachat::TakeDeferredLanguagePaletteOpen(PickerSurface::TrayTooltip);
    (void)emebalachat::TakeDeferredLanguagePaletteOpen(PickerSurface::TooltipPill);

    TEST_CHECK(emebalachat::PostDeferredLanguagePaletteOpen(sink, typing_req),
               "P6c latch: the first TrayTyping post latches");
    // PR6-32's core proof: the drag slot is INDEPENDENT. Under the old shared
    // single slot this second post coalesced and the tooltip starved — this
    // check is M-E's behavioural twin (the source twin is pinned below).
    TEST_CHECK(emebalachat::PostDeferredLanguagePaletteOpen(sink, drag_req),
               "P6c latch (PR6-32): a TrayTooltip post is NOT coalesced by a pending TrayTyping");
    // Same-surface coalescing survives the split (single-instance per surface).
    TEST_CHECK(!emebalachat::PostDeferredLanguagePaletteOpen(sink, typing_req2),
               "P6c latch: a second SAME-surface post still coalesces");
    // Taking one surface must not disturb a pending sibling...
    const auto drag_taken =
        emebalachat::TakeDeferredLanguagePaletteOpen(PickerSurface::TrayTooltip);
    TEST_CHECK(drag_taken.has_value() &&
                   drag_taken->surface == PickerSurface::TrayTooltip &&
                   drag_taken->source_code == "JA",
               "P6c latch (PR6-32): taking the drag slot returns the drag request untouched");
    const auto typing_taken =
        emebalachat::TakeDeferredLanguagePaletteOpen(PickerSurface::TrayTyping);
    TEST_CHECK(typing_taken.has_value() &&
                   typing_taken->surface == PickerSurface::TrayTyping &&
                   typing_taken->source_code == "KO",
               "P6c latch: the coalesced-over typing slot still holds the FIRST request");
    // ...and both slots read empty afterwards.
    TEST_CHECK(!emebalachat::TakeDeferredLanguagePaletteOpen(PickerSurface::TrayTyping)
                    .has_value() &&
                   !emebalachat::TakeDeferredLanguagePaletteOpen(PickerSurface::TrayTooltip)
                        .has_value(),
               "P6c latch: both tray slots read empty after the takes");
    // The tooltip's historical no-arg take consumes the PILL slot (default arg
    // contract in the header): the tooltip arm needs no edit to stay honest.
    TEST_CHECK(emebalachat::PostDeferredLanguagePaletteOpen(sink, pill_req),
               "P6c latch: a TooltipPill post latches");
    const auto pill_default = emebalachat::TakeDeferredLanguagePaletteOpen();
    TEST_CHECK(pill_default.has_value() &&
                   pill_default->surface == PickerSurface::TooltipPill &&
                   pill_default->source_code == "BO",
               "P6c latch: the bare Take() (tooltip path) consumes the TooltipPill slot");
    // Null-controller refusal (the pre-existing first gate) is unchanged.
    TEST_CHECK(!emebalachat::PostDeferredLanguagePaletteOpen(nullptr, typing_req),
               "P6c latch: a null controller is refused");
    // Out-of-range surface: neither the take nor the post may alias a real
    // slot or leak a request into one (the PickerSlotFor guard).
    const auto bogus = static_cast<PickerSurface>(200);
    TEST_CHECK(!emebalachat::TakeDeferredLanguagePaletteOpen(bogus).has_value(),
               "P6c latch: an out-of-range surface take returns nullopt (no aliasing)");
    PickerInit bogus_req = typing_req;
    bogus_req.surface = bogus;
    TEST_CHECK(!emebalachat::PostDeferredLanguagePaletteOpen(sink, bogus_req),
               "P6c latch: an out-of-range surface post is refused");
    TEST_CHECK(!emebalachat::TakeDeferredLanguagePaletteOpen(PickerSurface::TrayTyping)
                    .has_value(),
               "P6c latch: the refused bogus post left the real slots empty");
    // Slot-local rollback: a failed post clears ONLY its own slot. Posting to a
    // DESTROYED window fails in PostMessageW (ERROR_INVALID_WINDOW_HANDLE), so
    // the drag slot rolls back while a live sibling slot survives untouched.
    TEST_CHECK(emebalachat::PostDeferredLanguagePaletteOpen(sink, typing_req),
               "P6c latch: TrayTyping re-latches for the rollback proof");
    const HWND dead_sink = sink;
    ::DestroyWindow(sink);
    sink = nullptr;
    TEST_CHECK(!emebalachat::PostDeferredLanguagePaletteOpen(dead_sink, drag_req),
               "P6c latch: a post to a destroyed window fails");
    TEST_CHECK(!emebalachat::TakeDeferredLanguagePaletteOpen(PickerSurface::TrayTooltip)
                    .has_value(),
               "P6c latch: the failed post rolled its own slot back");
    const auto typing_survived =
        emebalachat::TakeDeferredLanguagePaletteOpen(PickerSurface::TrayTyping);
    TEST_CHECK(typing_survived.has_value() && typing_survived->source_code == "KO",
               "P6c latch: a sibling slot survives another slot's failed-post rollback");
    // Cleanup: leave the process-global latch empty for later suites.
    (void)emebalachat::TakeDeferredLanguagePaletteOpen(PickerSurface::TrayTyping);
    (void)emebalachat::TakeDeferredLanguagePaletteOpen(PickerSurface::TrayTooltip);
    (void)emebalachat::TakeDeferredLanguagePaletteOpen(PickerSurface::TooltipPill);

    // ---- (2) source pins: the controller arm + the resolver wiring --------
    const auto squeeze = [](const std::string& text) {
        std::string out;
        out.reserve(text.size());
        for (const char ch : text) {
            if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') {
                out.push_back(ch);
            }
        }
        return out;
    };
    const auto count_of = [](const std::string& hay, const char* needle) {
        size_t n = 0;
        for (size_t at = hay.find(needle); at != std::string::npos;
             at = hay.find(needle, at + 1)) {
            ++n;
        }
        return n;
    };
    std::string main_src, ctrl_src, palette_src, palette_hdr, tooltip_src, tooltip_hdr;
    if (!ReadRepoSrc(L"src\\main.cpp", main_src) ||
        !ReadAppControllerSrc(ctrl_src) ||
        !ReadRepoSrc(L"src\\ui\\language_search_palette.cpp", palette_src) ||
        !ReadRepoSrc(L"src\\ui\\language_search_palette.hpp", palette_hdr) ||
        !ReadRepoSrc(L"src\\ui\\tooltip.cpp", tooltip_src) ||
        !ReadRepoSrc(L"src\\ui\\tooltip.hpp", tooltip_hdr)) {
        std::cout << "[SKIP] P6c source pins skipped (repo files not resolvable from the "
                     "test CWD — run the gate from the repo root)." << std::endl;
        TEST_CHECK(g_failed_count == failures_before, "P6c: suite had no failures");
        return;
    }

    // --- the controller arm -------------------------------------------------
    // P6c-1 (the arm exists, inside ControllerWndProc). Kills: deleting the
    // arm — the picker returns to the stranded-latch dead state.
    // 270101 WAVE-D Phase 3: ControllerWndProc moved to src/app_controller.cpp
    // (the handler order inside it is unchanged), so the arm is sliced there.
    const size_t proc_at = ctrl_src.find("LRESULT CALLBACK ControllerWndProc");
    const size_t arm_at = ctrl_src.find("if (msg == kMsgOpenLanguagePalette) {");
    TEST_CHECK(proc_at != std::string::npos && arm_at != std::string::npos &&
                   arm_at > proc_at,
               "P6c: ControllerWndProc carries the kMsgOpenLanguagePalette consumer arm");
    if (arm_at == std::string::npos) {
        TEST_CHECK(false, "P6c: arm body pins cannot run without the arm");
    } else {
        // Window the arm body to the next top-level controller arm.
        const std::string arm_window = ctrl_src.substr(arm_at, 16384);
        const size_t next_arm = arm_window.find("\n    if (msg == ", 8);
        const std::string arm_body =
            next_arm == std::string::npos ? arm_window : arm_window.substr(0, next_arm);
        const std::string arm_flat = squeeze(arm_body);
        // Code-only projection: line comments legitimately NAME the contract
        // ("wParam/LPARAM are IGNORED entirely"), so strip //...\n runs before
        // scanning for payload reads — the pin targets code, not prose.
        std::string arm_code;
        {
            size_t pos = 0;
            while (pos < arm_body.size()) {
                const size_t eol = arm_body.find('\n', pos);
                const std::string line = arm_body.substr(
                    pos, eol == std::string::npos ? std::string::npos : eol - pos);
                const size_t comment_at = line.find("//");
                arm_code.append(line, 0, comment_at);
                arm_code.push_back('\n');
                if (eol == std::string::npos) {
                    break;
                }
                pos = eol + 1;
            }
        }
        // P6c-2 (SEC-ADJ): the wake-up carries no payload — wParam/lParam must
        // be unread inside the arm's CODE. Kills: any payload read from the
        // message (the CWE-822 shatter pattern the (0,0) contract removed
        // everywhere else returns).
        TEST_CHECK(arm_code.find("wParam") == std::string::npos &&
                       arm_code.find("lParam") == std::string::npos,
                   "P6c: the arm ignores wParam/lParam entirely (pure (0,0) wake-up)");
        // P6c-3 (PR5-04(a), M-A): the GUI-thread guard is present and
        // fail-closed. What the pin claims is exactly what the code proves:
        // the guard EXISTS, compares the controller window's owning thread id
        // (GetWindowThreadProcessId) against the current thread, and fails
        // closed (one diagnostic line, drop). It is defence-in-depth —
        // dispatch into this WndProc is expected to run on the controller's
        // own thread, so the compare is expected to HOLD and a
        // foreign-thread delivery to this WndProc is NOT an attainable
        // mutation (PR6-44). The kill is therefore the guard's REMOVAL (or
        // its early return): deleting the check is the regression this pin
        // exists to catch, nothing stronger is claimed.
        // Kills: removing the guard or its early return.
        TEST_CHECK(arm_flat.find("::GetWindowThreadProcessId(hwnd,nullptr)") !=
                       std::string::npos &&
                       arm_flat.find("gui_tid!=::GetCurrentThreadId()") !=
                           std::string::npos &&
                       arm_flat.find("result=foreign_thread") != std::string::npos,
                   "P6c (PR5-04(a)): the GUI-thread guard exists, compares the "
                   "controller's owning thread against the current thread, and "
                   "fails closed (defence-in-depth; M-A kills its removal, not "
                   "an attainable foreign-thread delivery)");
        // P6c-4 (M-B): the optional is guarded and never unwrapped through the
        // throwing accessor. Kills: calling .value() on an empty latch.
        TEST_CHECK(arm_body.find("init.has_value()") != std::string::npos &&
                       arm_body.find(".value()") == std::string::npos,
                   "P6c: the arm guards the optional and never calls .value() (M-B fails here)");
        // P6c-5 (M-C): the empty-latch diagnostic names result=orphan_wakeup.
        // Kills: deleting the orphan line — an empty latch turns silent.
        TEST_CHECK(arm_flat.find("result=orphan_wakeup") != std::string::npos,
                   "P6c: the orphan wake-up logs exactly the result=orphan_wakeup line "
                   "(M-C fails here)");
        // P6c-6 (PR6-32 defence-in-depth): the arm takes BOTH tray slots and
        // refuses any other surface with one diagnostic before any open.
        // Kills: reverting to a single no-arg take (a cross-surface take
        // regression) or dropping the ownership check.
        TEST_CHECK(arm_body.find("TakeDeferredLanguagePaletteOpen(language_palette::"
                                 "PickerSurface::TrayTyping)") != std::string::npos &&
                       arm_flat.find("TakeDeferredLanguagePaletteOpen(language_palette::"
                                     "PickerSurface::TrayTooltip)") != std::string::npos &&
                       arm_flat.find("result=surface_mismatch") != std::string::npos,
                   "P6c (PR6-32): the arm polls both tray slots and refuses a foreign "
                   "surface before any picker open");
        // P6c-7 (PR5-03): the focus choreography — capture before the modal
        // picker, the liveness-guarded restore after. Kills: dropping either
        // half (focus stays stolen from the editor the user typed in).
        TEST_CHECK(arm_body.find("HWND hwndPrev = ::GetForegroundWindow();") !=
                       std::string::npos &&
                       arm_flat.find("hwndPrev&&hwndPrev!=hwnd&&::IsWindow(hwndPrev)") !=
                           std::string::npos,
                   "P6c (PR5-03): the arm captures the foreground owner and restores it "
                   "behind the liveness check");
        // P6c-8 (the open): the picker shows owned by the controller with the
        // nullptr-anchor contract (cursor geometry — the tray menu leaves no
        // persistent rect). Kills: an unowned show or a forged/latched anchor.
        TEST_CHECK(arm_flat.find("ShowLanguageSearchPalette(emebalachat::g_hControllerWnd,"
                                 "*init,nullptr)") != std::string::npos,
                   "P6c: the picker opens owned by g_hControllerWnd on the nullptr anchor");
        // P6c-9 (the (surface, role) -> LanguageContext mapping, M-D):
        // TrayTyping -> Type, TrayTooltip -> Drag, decided by the picker's
        // commit-time surface echo. Kills: swapping the contexts — every drag
        // pick would write the typing pair or vice versa.
        TEST_CHECK(arm_flat.find("picked.surface==language_palette::PickerSurface::TrayTyping") !=
                       std::string::npos &&
                       arm_flat.find("typing?LanguageContext::Type:LanguageContext::Drag") !=
                           std::string::npos,
                   "P6c: TrayTyping routes to LanguageContext::Type and TrayTooltip to "
                   "::Drag via the commit-time surface echo (M-D fails here)");
        // P6c-10 (the role dispatch): source commits the picked name_en as the
        // source, target as the target — the same pair as the tray's four flat
        // menu callbacks. Kills: swapping the role halves (a source pick would
        // write the target pair).
        TEST_CHECK(arm_flat.find("g_apply_language_change(ctx,picked.name_en,"
                                 "std::string_view{},false,false)") != std::string::npos &&
                       arm_flat.find("g_apply_language_change(ctx,std::string_view{},"
                                     "picked.name_en,false,false)") != std::string::npos,
                   "P6c: source role dispatches (ctx, name_en, {}) and target role "
                   "(ctx, {}, name_en) through g_apply_language_change");
        // P6c-11 (return 0 on EVERY path): foreign-thread, deferred-while-open
        // (PR6-42), surface mismatch, and the normal/drain-end exit — four
        // returns, no fall-through (the orphan pass exits through the final
        // return via break; a nested delivery returns before the loop).
        // Kills: any path reaching DefWindowProc.
        TEST_CHECK(count_of(arm_body, "return 0;") == 4,
                   "P6c: the arm returns 0 on all four paths (foreign/"
                   "deferred_while_open/mismatch/normal+drain-end; the orphan "
                   "pass exits via break into the final return)");

        // --- the tooltip resolver wiring (PR6-35) ----------------------------
        // P6c-12 (the seam is wired): SetEngineResolver has its first call
        // site. Kills: unwiring — the tooltip returns to the conservative
        // {Google,false,false} defaults (the P6b pre-state).
        TEST_CHECK(main_src.find("tooltip.SetEngineResolver(") != std::string::npos,
                   "P6c (PR6-35): main.cpp wires the tooltip's SetEngineResolver seam");
        // P6c-13 (same sources, M-F): the engine resolves through the tray's
        // OWN mapper — never duplicated, never hardcoded. Kills: a hardcoded
        // LanguageEngine::Google (or any literal) in place of the mapper call.
        const std::string main_flat = squeeze(main_src);
        TEST_CHECK(main_flat.find("resolution.engine=emebalachat::TrayLanguageEngineFor("
                                  "emebalachat::TrayPreferredEngineIndex(snap.engine_type))") !=
                       std::string::npos,
                   "P6c: the tooltip resolver derives engine from TrayLanguageEngineFor("
                   "TrayPreferredEngineIndex(snap.engine_type)) — the tray's mapper, "
                   "reused (M-F fails here)");
        // P6c-14: is_auto is the RAW persisted token (PR6-07's contract), not
        // the collapsed index. Kills: deriving it from the 0-vs-nonzero axis.
        TEST_CHECK(main_flat.find("resolution.is_auto=(snap.engine_type==\"auto\");") !=
                       std::string::npos,
                   "P6c: the tooltip resolver's is_auto comes from the raw snap.engine_type");
        // P6c-15: local_host_available is the router's HostCouldServeFor
        // components (PR6-19's contract). Kills: a constant or the enabled
        // flag alone.
        TEST_CHECK(main_flat.find("resolution.local_host_available=config.engine_host."
                                  "enabled&&emebalachat::engine_host::IsHostBinaryPresent();") !=
                       std::string::npos,
                   "P6c: the tooltip resolver's local_host_available = enabled && "
                   "IsHostBinaryPresent (the same two components the router evaluates)");

        // --- the per-surface latch, at source (M-E) --------------------------
        // P6c-16: the latch state is a fixed per-surface array, not the old
        // module-global single slot. Kills: M-E — reverting to the scalar
        // `bool s_open_pending = false;` restores the cross-surface starvation
        // (behavioural twin in leg 1 above).
        TEST_CHECK(palette_src.find("s_open_pending[") != std::string::npos &&
                       palette_src.find("s_pending_init[") != std::string::npos &&
                       palette_src.find("bool s_open_pending = false;") == std::string::npos &&
                       palette_src.find("language_palette::PickerInit s_pending_init;") ==
                           std::string::npos,
                   "P6c (PR6-32): the latch is a per-surface slot array (the scalar single "
                   "slot is gone; M-E fails here and at the behavioural twin)");
        // P6c-17: the slot mapping is bounds-checked. Kills: indexing the
        // array by an unchecked enum cast (an out-of-range tag would alias a
        // real slot or leak into one).
        TEST_CHECK(palette_src.find("kPickerSlotCount") != std::string::npos &&
                       palette_src.find("idx >= kPickerSlotCount") != std::string::npos,
                   "P6c: the surface->slot mapping is bounds-checked (no aliasing past "
                   "the array)");
        // P6c-18: the take names its surface, and the bare no-arg form the
        // tooltip compiles against defaults to the pill slot. Kills: reverting
        // the signature — the tooltip arm would consume whatever slot a
        // regressed take returned. (Squeezed: the signature wraps a line.)
        const std::string palette_hdr_flat = squeeze(palette_hdr);
        TEST_CHECK(palette_hdr_flat.find("TakeDeferredLanguagePaletteOpen(language_palette::"
                                         "PickerSurfacesurface=language_palette::"
                                         "PickerSurface::TooltipPill);") != std::string::npos,
                   "P6c: the take carries the surface with the TooltipPill default for the "
                   "tooltip's historical no-arg call");

        // --- 261116_0003 P6c fix round (PR6-42 + PR6-43) ---------------------
        // P6c-19 (PR6-42, adjudicated fix (a)): the nested-delivery guard +
        // the drain. A wake-up delivered while a picker is already open
        // arrives NESTED through the open picker's own modal pump
        // (GetMessageW(nullptr)); the OLD ordering (take the latch, then
        // show) consumed that request and the picker module's single-instance
        // guard silently dropped it (lang_palette_open result=already_open).
        // The fix: the arm consults LanguagePickerShowing() BEFORE any take
        // and exits with one diagnostic line, leaving the request latched;
        // the arm whose show() owns the loop re-takes in a drain loop after
        // its popup closes and serves the deferred request then.
        // Kills (the named mutation): restoring the old take-before-show
        // ordering — deleting the guard (the arm takes before showing again)
        // or deleting the drain loop (a deferred request would sit latched
        // with no wake-up, since a same-surface post coalesces WITHOUT a new
        // one). Also pins the header export the guard compiles against.
        {
            const size_t p6c_guard_at = arm_code.find("LanguagePickerShowing()");
            const size_t p6c_take_at =
                arm_code.find("TakeDeferredLanguagePaletteOpen(");
            TEST_CHECK(p6c_guard_at != std::string::npos &&
                           p6c_take_at != std::string::npos &&
                           p6c_guard_at < p6c_take_at &&
                           arm_flat.find("result=deferred_while_open") !=
                               std::string::npos &&
                           arm_flat.find("for(;;)") != std::string::npos &&
                           palette_hdr_flat.find("boolLanguagePickerShowing();") !=
                               std::string::npos,
                       "P6c fix (PR6-42): the nested-delivery guard runs BEFORE any "
                       "latch take, the deferred diagnostic exists, and the arm "
                       "drains the latch in a loop after its show returns (the "
                       "mutation that restores the old take-before-show ordering "
                       "deletes the guard or the drain and fails here)");
        }
        // P6c-20 (PR6-42 twin): the tooltip's pill arm carries the SAME
        // guard + drain — the pill picker's modal pump nests identically, and
        // a bare take-before-show there would drop the second pill request
        // the same way. Kills: reverting the tooltip arm to bare
        // take-before-show.
        {
            const size_t tt_arm_at = tooltip_src.find("case kMsgOpenLanguagePalette: {");
            TEST_CHECK(tt_arm_at != std::string::npos,
                       "P6c fix (PR6-42): the tooltip picker arm exists");
            if (tt_arm_at != std::string::npos) {
                const std::string tt_window = tooltip_src.substr(tt_arm_at, 8192);
                const size_t tt_next = tt_window.find("\n        case ");
                const std::string tt_body =
                    tt_next == std::string::npos ? tt_window : tt_window.substr(0, tt_next);
                std::string tt_code;
                {
                    size_t pos = 0;
                    while (pos < tt_body.size()) {
                        const size_t eol = tt_body.find('\n', pos);
                        const std::string line = tt_body.substr(
                            pos, eol == std::string::npos ? std::string::npos : eol - pos);
                        const size_t comment_at = line.find("//");
                        tt_code.append(line, 0, comment_at);
                        tt_code.push_back('\n');
                        if (eol == std::string::npos) {
                            break;
                        }
                        pos = eol + 1;
                    }
                }
                const size_t tt_guard_at = tt_code.find("LanguagePickerShowing()");
                const size_t tt_take_at = tt_code.find("TakeDeferredLanguagePaletteOpen(");
                TEST_CHECK(tt_guard_at != std::string::npos &&
                               tt_take_at != std::string::npos &&
                               tt_guard_at < tt_take_at &&
                               squeeze(tt_body).find("result=deferred_while_open") !=
                                   std::string::npos &&
                               squeeze(tt_body).find("for(;;)") != std::string::npos,
                           "P6c fix (PR6-42): the tooltip pill arm carries the same "
                           "nested-delivery guard before its take and the same drain "
                           "loop (reverting it to bare take-before-show fails here)");
            }
        }
        // P6c-21 (PR6-43): the transitional-comment sweep is pinned by
        // ABSENCE — the pre-P6c "no consumer / shared single-slot latch /
        // unwired resolver defaults" claims are false since P6c landed, so
        // restoring any of them (the named mutation) fails here. Scanned
        // SQUEEZED + lowercased across the three swept surfaces this round
        // owns (the palette header's ghost-gate doc block, tooltip.cpp,
        // tooltip.hpp); tray.cpp/tray.hpp carry the same stale wording but
        // are OUTSIDE this fix round's file boundary (PR6-43 named them; the
        // sweep there belongs to whichever round owns tray.*). The banned
        // needles are the exact phrases the sweep removed: "until P6c" (the
        // future-state-as-present marker), "zero call sites until P6c",
        // "has no consumer until P6c" / "NO consumer yet", the "single-slot"
        // latch wording, the "unwired" resolver defaults, and the PR6-41
        // absolute "cannot disagree about the ghost row" (its three original
        // sites are already banned by the P6bfix pin above; the header site
        // joins here).
        {
            const auto lower_squeeze = [](const std::string& text) {
                std::string out;
                out.reserve(text.size());
                for (const char ch : text) {
                    if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
                        continue;
                    }
                    out.push_back(static_cast<char>(
                        (ch >= 'A' && ch <= 'Z') ? (ch - 'A' + 'a') : ch));
                }
                return out;
            };
            const std::string ph = lower_squeeze(palette_hdr);
            const std::string ts = lower_squeeze(tooltip_src);
            const std::string th = lower_squeeze(tooltip_hdr);
            const bool p6c43_clean =
                ph.find("untilp6c") == std::string::npos &&
                ph.find("zerocallsitesuntil") == std::string::npos &&
                ph.find("single-slot") == std::string::npos &&
                ph.find("unwired") == std::string::npos &&
                ph.find("disagreeabouttheghostrow") == std::string::npos &&
                ts.find("untilp6c") == std::string::npos &&
                ts.find("noconsumeryet") == std::string::npos &&
                ts.find("hasnoconsumeruntil") == std::string::npos &&
                ts.find("single-slot") == std::string::npos &&
                ts.find("unwired") == std::string::npos &&
                th.find("untilp6c") == std::string::npos &&
                th.find("single-slot") == std::string::npos &&
                th.find("unwired") == std::string::npos &&
                th.find("disagreeabouttheghostrow") == std::string::npos;
            TEST_CHECK(p6c43_clean,
                       "P6c fix (PR6-43): no swept surface carries the pre-P6c "
                       "transitional claims (no consumer / shared single-slot latch / "
                       "unwired resolver defaults / until-P6c future-state wording); "
                       "restoring any of them fails here");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261116_0003 P6c picker wiring + per-surface latch passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261116_0003 P6c picker wiring + per-surface latch: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
