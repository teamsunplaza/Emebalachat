// 261229_0003 B (U6, vision explain): the clipboard-image capture leg — a
// Ctrl+C over a picture puts CF_PNG / CF_DIBV5 / CF_DIB / CF_BITMAP on the
// clipboard with EMPTY text, and this suite pins the normalization seam that
// lets that picture reach the EXISTING explain attach channel. All
// hermetic (no window, no socket, no clipboard write, no temp files):
//   * the format priority table (PNG > DIBV5 > DIB > BITMAP) as a pure pick;
//   * a synthetic DIB / DIBV5 fixture converts to real PNG bytes (signature
//     89 50 4E 47) with the right dimensions, through the production WIC
//     chain (no test-side encoder is trusted);
//   * the metadata strip: a source PNG carrying a tEXt chunk re-encodes to
//     a PNG with NO textual chunks and no source keyword;
//   * the cap boundaries (15 MiB / 16 MP / 4096 long edge) — pure classifier
//     and scale-math pins plus a REAL WIC downscale (5000x100 -> 4096x82)
//     and the pre-decode byte-cap reject;
//   * ClassifyExplainImageCandidate, the consent-unit seam verdict;
//   * coordinator-stays-clipboard-free + capture-scope ordering source pins
//     (read BEFORE RestoreNow, exactly one call site);
//   * the staging-buffer scrub pins (main.cpp ScopedSecretScrub + the
//     win32_input DIB staging SecureZeroMemory);
//   * the consent-absent ZERO-EGRESS pin still green (denied image run never
//     reaches transport / cache / sinks);
//   * the "(이미지)" mirror constant pins + ShouldExplain accepting it.

namespace image_capture_test {

// The 8-byte PNG signature (89 50 4E 47 0D 0A 1A 0A).
constexpr std::uint8_t kPngSig[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};

std::string ReadSourceForTest(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::string();
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

std::size_t OccursForTest(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return 0;
    std::size_t n = 0;
    std::size_t pos = 0;
    while ((pos = haystack.find(needle, pos)) != std::string::npos) {
        ++n;
        pos += needle.size();
    }
    return n;
}

// CRC-32 (PNG chunk checksum polynomial), bitwise, no tables.
std::uint32_t Crc32ForTest(const void* data, std::size_t n) {
    const auto* p = static_cast<const std::uint8_t*>(data);
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < n; ++i) {
        crc ^= p[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

// A synthetic 32bpp BI_RGB DIB (BITMAPINFOHEADER + bottom-up BGRA bits) —
// exactly the CF_DIB payload shape the clipboard carries.
std::vector<std::uint8_t> BuildDibForTest(std::uint32_t w, std::uint32_t h) {
    std::vector<std::uint8_t> dib(sizeof(BITMAPINFOHEADER) +
                                  static_cast<std::size_t>(w) * h * 4u);
    BITMAPINFOHEADER hdr{};
    hdr.biSize = sizeof(BITMAPINFOHEADER);
    hdr.biWidth = static_cast<LONG>(w);
    hdr.biHeight = static_cast<LONG>(h);
    hdr.biPlanes = 1;
    hdr.biBitCount = 32;
    hdr.biCompression = BI_RGB;
    hdr.biSizeImage = w * h * 4u;
    memcpy(dib.data(), &hdr, sizeof(hdr));
    for (std::size_t i = sizeof(BITMAPINFOHEADER); i < dib.size(); ++i) {
        dib[i] = static_cast<std::uint8_t>((i * 37u + 11u) & 0xFFu);
    }
    return dib;
}

// A synthetic CF_DIBV5 payload: same layout with the 124-byte V5 header.
std::vector<std::uint8_t> BuildDibV5ForTest(std::uint32_t w, std::uint32_t h) {
    std::vector<std::uint8_t> dib(sizeof(BITMAPV5HEADER) +
                                  static_cast<std::size_t>(w) * h * 4u);
    BITMAPV5HEADER hdr{};
    hdr.bV5Size = sizeof(BITMAPV5HEADER);
    hdr.bV5Width = static_cast<LONG>(w);
    hdr.bV5Height = static_cast<LONG>(h);
    hdr.bV5Planes = 1;
    hdr.bV5BitCount = 32;
    hdr.bV5Compression = BI_RGB;
    hdr.bV5SizeImage = w * h * 4u;
    memcpy(dib.data(), &hdr, sizeof(hdr));
    for (std::size_t i = sizeof(BITMAPV5HEADER); i < dib.size(); ++i) {
        dib[i] = static_cast<std::uint8_t>((i * 53u + 7u) & 0xFFu);
    }
    return dib;
}

bool HasPngSignatureForTest(const std::vector<std::uint8_t>& png) {
    return png.size() >= 8 &&
           memcmp(png.data(), kPngSig, sizeof(kPngSig)) == 0;
}

// Insert a tEXt chunk right after the IHDR chunk (PNG layout: 8-byte
// signature, then [len(4) BE][type(4)][data][crc(4) BE]; IHDR is first with
// len=13, so its end sits at offset 8+4+4+13+4 = 33). Returns empty when the
// input is not a plausible PNG.
std::vector<std::uint8_t> InsertTextChunkForTest(const std::vector<std::uint8_t>& png,
                                                 const std::string& keyword,
                                                 const std::string& text) {
    if (png.size() < 33 || !HasPngSignatureForTest(png)) return {};
    if (memcmp(png.data() + 12, "IHDR", 4) != 0) return {};
    const std::string payload = keyword + std::string(1, '\0') + text;
    const std::uint32_t len = static_cast<std::uint32_t>(payload.size());
    std::vector<std::uint8_t> chunk;
    chunk.reserve(12 + payload.size());
    chunk.push_back(static_cast<std::uint8_t>((len >> 24) & 0xFFu));
    chunk.push_back(static_cast<std::uint8_t>((len >> 16) & 0xFFu));
    chunk.push_back(static_cast<std::uint8_t>((len >> 8) & 0xFFu));
    chunk.push_back(static_cast<std::uint8_t>(len & 0xFFu));
    const char type[4] = {'t', 'E', 'X', 't'};
    chunk.insert(chunk.end(), type, type + 4);
    chunk.insert(chunk.end(), payload.begin(), payload.end());
    std::string crc_input(type, 4);
    crc_input += payload;
    const std::uint32_t crc = Crc32ForTest(crc_input.data(), crc_input.size());
    chunk.push_back(static_cast<std::uint8_t>((crc >> 24) & 0xFFu));
    chunk.push_back(static_cast<std::uint8_t>((crc >> 16) & 0xFFu));
    chunk.push_back(static_cast<std::uint8_t>((crc >> 8) & 0xFFu));
    chunk.push_back(static_cast<std::uint8_t>(crc & 0xFFu));

    std::vector<std::uint8_t> out;
    out.reserve(png.size() + chunk.size());
    out.insert(out.end(), png.begin(), png.begin() + 33);
    out.insert(out.end(), chunk.begin(), chunk.end());
    out.insert(out.end(), png.begin() + 33, png.end());
    return out;
}

} // namespace image_capture_test

void Test261229BImageCaptureSuite() {
    std::cout << "[RUN] Testing 261229_0003 B clipboard-image capture leg..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat;

    // ---- (1) format priority table (pure) ----------------------------------
    {
        const UINT kFakePng = 0xC0DEu; // registered-format range, synthetic id
        UINT only_bitmap[] = {CF_BITMAP};
        TEST_CHECK(SelectClipboardImageFormat(kFakePng, only_bitmap, 1) == CF_BITMAP,
                   "U6 priority: with only CF_BITMAP present, BITMAP is chosen");
        UINT dibv5_pair[] = {CF_DIBV5, CF_BITMAP};
        TEST_CHECK(SelectClipboardImageFormat(kFakePng, dibv5_pair, 2) == CF_DIBV5,
                   "U6 priority: CF_DIBV5 outranks CF_BITMAP");
        UINT dib_pair[] = {CF_DIB, CF_BITMAP};
        TEST_CHECK(SelectClipboardImageFormat(kFakePng, dib_pair, 2) == CF_DIB,
                   "U6 priority: CF_DIB outranks CF_BITMAP");
        UINT scrambled[] = {CF_BITMAP, CF_DIB, kFakePng, CF_DIBV5};
        TEST_CHECK(SelectClipboardImageFormat(kFakePng, scrambled, 4) == kFakePng,
                   "U6 priority: PNG wins regardless of enumeration order "
                   "(PNG > DIBV5 > DIB > BITMAP)");
        UINT dibv5_vs_dib[] = {CF_DIB, CF_DIBV5};
        TEST_CHECK(SelectClipboardImageFormat(kFakePng, dibv5_vs_dib, 2) == CF_DIBV5,
                   "U6 priority: CF_DIBV5 outranks CF_DIB");
        UINT no_image[] = {CF_UNICODETEXT, CF_HDROP};
        TEST_CHECK(SelectClipboardImageFormat(kFakePng, no_image, 2) == 0,
                   "U6 priority: a text/drop-only clipboard yields no image format");
        TEST_CHECK(SelectClipboardImageFormat(kFakePng, nullptr, 0) == 0,
                   "U6 priority: an empty availability list yields 0 (fail soft)");
        UINT zero_png[] = {0, CF_DIB};
        TEST_CHECK(SelectClipboardImageFormat(0, zero_png, 2) == CF_DIB,
                   "U6 priority: a 0 PNG id (registration failed) is skipped, "
                   "never matched as slot 0");
        // The production registration is a real registered-format id.
        const UINT real_png = ClipboardImagePngFormatId();
        TEST_CHECK(real_png != 0 && real_png >= 0xC000u && real_png != CF_DIB &&
                       real_png != CF_DIBV5 && real_png != CF_BITMAP,
                   "U6 priority: ClipboardImagePngFormatId is a registered format id");
        UINT real_pair[] = {CF_BITMAP, real_png};
        TEST_CHECK(SelectClipboardImageFormat(real_png, real_pair, 2) == real_png,
                   "U6 priority: the real PNG id wins when present");
    }

    // ---- (2) synthetic DIB -> real PNG (signature + dimensions) ------------
    {
        const std::vector<std::uint8_t> dib = image_capture_test::BuildDibForTest(3, 2);
        ClipboardImagePng res = NormalizeClipboardImageSource(dib.data(), dib.size(), CF_DIB);
        TEST_CHECK(!res.png.empty(),
                   "U6 dib: a synthetic 3x2 CF_DIB payload normalizes to PNG");
        if (!res.png.empty()) {
            TEST_CHECK(image_capture_test::HasPngSignatureForTest(res.png),
                       "U6 dib: the output starts with the 8-byte PNG signature "
                       "(89 50 4E 47 0D 0A 1A 0A)");
            TEST_CHECK(res.width == 3 && res.height == 2,
                       "U6 dib: the PNG dimensions match the DIB source (3x2)");
        }
        const std::vector<std::uint8_t> dib_v5 =
            image_capture_test::BuildDibV5ForTest(3, 2);
        ClipboardImagePng res_v5 =
            NormalizeClipboardImageSource(dib_v5.data(), dib_v5.size(), CF_DIBV5);
        TEST_CHECK(!res_v5.png.empty() &&
                       image_capture_test::HasPngSignatureForTest(res_v5.png) &&
                       res_v5.width == 3 && res_v5.height == 2,
                   "U6 dibv5: a synthetic CF_DIBV5 payload normalizes the same way");
        // Fail-soft negatives: wrong format id (handle, not bytes), garbage
        // bytes, null/empty input — every one returns empty, never a partial.
        TEST_CHECK(NormalizeClipboardImageSource(dib.data(), dib.size(), CF_BITMAP).png.empty(),
                   "U6 dib: CF_BITMAP is refused by the byte-source entry point");
        TEST_CHECK(NormalizeClipboardImageSource(dib.data(), dib.size(), CF_UNICODETEXT).png
                       .empty(),
                   "U6 dib: a foreign format id is refused");
        const std::uint8_t garbage[16] = {0xDE, 0xAD, 0xBE, 0xEF, 1, 2, 3, 4,
                                          5,   6,   7,   8,   9, 10, 11, 12};
        TEST_CHECK(
            NormalizeClipboardImageSource(garbage, sizeof(garbage),
                                          ClipboardImagePngFormatId()).png.empty(),
            "U6 dib: corrupt PNG bytes fail soft to empty");
        TEST_CHECK(NormalizeClipboardImageSource(nullptr, 0, CF_DIB).png.empty(),
                   "U6 dib: null/empty input fails soft to empty");
    }

    // ---- (3) metadata strip: a tEXt chunk never survives the re-encode -----
    {
        const std::vector<std::uint8_t> dib = image_capture_test::BuildDibForTest(3, 2);
        ClipboardImagePng clean =
            NormalizeClipboardImageSource(dib.data(), dib.size(), CF_DIB);
        TEST_CHECK(!clean.png.empty(), "U6 meta: fixture PNG produced");
        const std::vector<std::uint8_t> with_text = image_capture_test::InsertTextChunkForTest(
            clean.png, "Comment", "U6-SECRET-META-KEYWORD");
        TEST_CHECK(!with_text.empty() &&
                       std::string(with_text.begin(), with_text.end()).find("tEXt") !=
                           std::string::npos &&
                       std::string(with_text.begin(), with_text.end()).find(
                           "U6-SECRET-META-KEYWORD") != std::string::npos,
                   "U6 meta: the source PNG really carries the tEXt chunk");
        ClipboardImagePng stripped = NormalizeClipboardImageSource(
            with_text.data(), with_text.size(), ClipboardImagePngFormatId());
        TEST_CHECK(!stripped.png.empty() &&
                       image_capture_test::HasPngSignatureForTest(stripped.png),
                   "U6 meta: the tainted source still normalizes (tEXt is legal PNG)");
        if (!stripped.png.empty()) {
            const std::string out(stripped.png.begin(), stripped.png.end());
            TEST_CHECK(out.find("tEXt") == std::string::npos &&
                           out.find("zTXt") == std::string::npos &&
                           out.find("iTXt") == std::string::npos,
                       "U6 meta: the re-encoded PNG carries NO textual chunk "
                       "(WIC re-encode strips metadata by construction)");
            TEST_CHECK(out.find("U6-SECRET-META-KEYWORD") == std::string::npos,
                       "U6 meta: the source keyword never reaches the output");
            TEST_CHECK(stripped.width == 3 && stripped.height == 2,
                       "U6 meta: the strip does not disturb the geometry");
        }
    }

    // ---- (4) cap boundaries: 15 MiB / 16 MP / 4096 long edge ---------------
    {
        volatile std::size_t cap_bytes = kClipboardImageMaxSourceBytes;
        TEST_CHECK(cap_bytes == 15728640 && cap_bytes == kMaxExplainImageFileBytes,
                   "U6 caps: the source byte cap is exactly 15 MiB AND equal to "
                   "the file leg's kMaxExplainImageFileBytes");
        volatile std::uint64_t cap_pixels = kClipboardImageMaxPixels;
        TEST_CHECK(cap_pixels == 16ull * 1024ull * 1024ull &&
                       cap_pixels == 4096ull * 4096ull,
                   "U6 caps: the pixel cap is exactly 16 MP (4096^2)");
        volatile std::uint32_t cap_edge = kClipboardImageMaxLongEdge;
        TEST_CHECK(cap_edge == 4096, "U6 caps: the long-edge cap is exactly 4096");

        TEST_CHECK(ClassifyClipboardImageSourceCap(kClipboardImageMaxSourceBytes, 0, 0) ==
                       ClipboardImageSourceCap::kWithinCaps,
                   "U6 caps: exactly 15 MiB is inclusive (within caps)");
        TEST_CHECK(ClassifyClipboardImageSourceCap(kClipboardImageMaxSourceBytes + 1, 0, 0) ==
                       ClipboardImageSourceCap::kBytesTooLarge,
                   "U6 caps: 15 MiB + 1 rejects before any decode");
        TEST_CHECK(ClassifyClipboardImageSourceCap(100, 4096, 4096) ==
                       ClipboardImageSourceCap::kWithinCaps,
                   "U6 caps: exactly 16 MP (4096x4096) is inclusive");
        TEST_CHECK(ClassifyClipboardImageSourceCap(100, 4097, 4096) ==
                       ClipboardImageSourceCap::kPixelsTooLarge &&
                       ClassifyClipboardImageSourceCap(100, 4096, 4097) ==
                           ClipboardImageSourceCap::kPixelsTooLarge,
                   "U6 caps: one pixel over 16 MP rejects");
        TEST_CHECK(ClassifyClipboardImageSourceCap(100, 0, 0) ==
                       ClipboardImageSourceCap::kWithinCaps,
                   "U6 caps: unknown dimensions (0x0) evaluate the byte cap alone");

        // Downscale math (pure): at-cap and under-cap pass through untouched
        // (never upscale); over-cap scales preserving aspect, min 1 px.
        // 261229_0003 B: every condition is wrapped in ONE extra paren layer —
        // the commas inside ClipboardImageScale{a, b} would otherwise split the
        // TEST_CHECK macro arguments (braces do not protect, parens do).
        TEST_CHECK((ScaleClipboardImageToLongEdge(4096, 1000, 4096) ==
                    ClipboardImageScale{4096, 1000}),
                   "U6 scale: a source AT the long edge is unchanged");
        TEST_CHECK((ScaleClipboardImageToLongEdge(100, 50, 4096) ==
                    ClipboardImageScale{100, 50}),
                   "U6 scale: a small source is NEVER upscaled");
        TEST_CHECK((ScaleClipboardImageToLongEdge(4097, 1000, 4096) ==
                    ClipboardImageScale{4096, 1000}),
                   "U6 scale: 4097 long edge drops to exactly 4096");
        TEST_CHECK((ScaleClipboardImageToLongEdge(8192, 4096, 4096) ==
                    ClipboardImageScale{4096, 2048}),
                   "U6 scale: 2:1 aspect survives the downscale");
        TEST_CHECK((ScaleClipboardImageToLongEdge(5000, 100, 4096) ==
                    ClipboardImageScale{4096, 82}),
                   "U6 scale: a wide source rounds to the nearest aspect pair");
        TEST_CHECK((ScaleClipboardImageToLongEdge(0, 100, 4096) ==
                        ClipboardImageScale{0, 100} &&
                    ScaleClipboardImageToLongEdge(100, 50, 0) ==
                        ClipboardImageScale{100, 50}),
                   "U6 scale: degenerate inputs pass through (guard clauses)");
        TEST_CHECK((ScaleClipboardImageToLongEdge(100000, 1, 4096) ==
                    ClipboardImageScale{4096, 1}),
                   "U6 scale: an extreme 100000:1 source keeps 1 px on the short side");
    }

    // ---- (5) REAL WIC downscale path + pre-decode byte-cap reject ----------
    {
        const std::uint32_t src_w = 5000;
        const std::uint32_t src_h = 100;
        const std::vector<std::uint8_t> dib = image_capture_test::BuildDibForTest(src_w, src_h);
        ClipboardImagePng res = NormalizeClipboardImageSource(dib.data(), dib.size(), CF_DIB);
        TEST_CHECK(!res.png.empty(), "U6 downscale: the 5000x100 fixture normalizes");
        if (!res.png.empty()) {
            const ClipboardImageScale expect =
                ScaleClipboardImageToLongEdge(src_w, src_h, kClipboardImageMaxLongEdge);
            TEST_CHECK(res.width == expect.width && res.height == expect.height &&
                           res.width == 4096 && res.height == 82,
                       "U6 downscale: the WIC chain downscales 5000x100 to 4096x82 "
                       "(aspect preserved, matches the pure scale math)");
            TEST_CHECK(image_capture_test::HasPngSignatureForTest(res.png),
                       "U6 downscale: the downscaled output is a real PNG");
            TEST_CHECK(res.png.size() < kClipboardImageMaxSourceBytes,
                       "U6 downscale: the output stays under the 15 MiB byte cap");
        }
        // Pre-decode byte cap: an over-15-MiB source never reaches WIC.
        const std::vector<std::uint8_t> oversize(kClipboardImageMaxSourceBytes + 1, 0);
        TEST_CHECK(NormalizeClipboardImageSource(oversize.data(), oversize.size(), CF_DIB)
                       .png.empty(),
                   "U6 caps: a 15 MiB + 1 source is rejected before the decode");
    }

    // ---- (6) ClassifyExplainImageCandidate (the consent-unit seam) ---------
    {
        TEST_CHECK(ClassifyExplainImageCandidate(false, 100, 3, 2) ==
                       ExplainImageCandidateVerdict::kNoCandidate,
                   "U6 seam: no normalized image -> kNoCandidate (text path byte-identical)");
        TEST_CHECK(ClassifyExplainImageCandidate(true, 0, 3, 2) ==
                       ExplainImageCandidateVerdict::kNoCandidate &&
                       ClassifyExplainImageCandidate(true, 100, 0, 2) ==
                           ExplainImageCandidateVerdict::kNoCandidate,
                   "U6 seam: zero bytes or zero dimensions -> kNoCandidate");
        TEST_CHECK(ClassifyExplainImageCandidate(true, kClipboardImageMaxSourceBytes,
                                                 kClipboardImageMaxLongEdge,
                                                 kClipboardImageMaxLongEdge) ==
                       ExplainImageCandidateVerdict::kAttach,
                   "U6 seam: all caps at their inclusive boundaries still attach");
        TEST_CHECK(ClassifyExplainImageCandidate(true, kClipboardImageMaxSourceBytes + 1, 3,
                                                 2) ==
                       ExplainImageCandidateVerdict::kRejectedCap,
                   "U6 seam: over the 15 MiB cap -> kRejectedCap");
        TEST_CHECK(ClassifyExplainImageCandidate(true, 100, 4096, 4097) ==
                       ExplainImageCandidateVerdict::kRejectedCap,
                   "U6 seam: over the 16 MP cap -> kRejectedCap");
        TEST_CHECK(ClassifyExplainImageCandidate(true, 100, 4097, 100) ==
                       ExplainImageCandidateVerdict::kRejectedCap,
                   "U6 seam: a long edge over 4096 (normalizer bypassed) fails CLOSED");
        TEST_CHECK(ClassifyExplainImageCandidate(true, 100, 3, 2) ==
                       ExplainImageCandidateVerdict::kAttach,
                   "U6 seam: a small within-caps candidate -> kAttach (staging only)");
    }

    // ---- (7) coordinator stays clipboard-free + capture-scope ordering -----
    {
        const std::filesystem::path coord_cpp = ResolveRepoFile(L"src\\explain_coordinator.cpp");
        TEST_CHECK(!coord_cpp.empty(), "U6 pins: explain_coordinator.cpp resolves");
        if (!coord_cpp.empty()) {
            const std::string src = image_capture_test::ReadSourceForTest(coord_cpp);
            TEST_CHECK(src.find("OpenClipboard") == std::string::npos &&
                           src.find("GetClipboardData") == std::string::npos &&
                           src.find("SetClipboardText") == std::string::npos &&
                           src.find("PasteAndRestore") == std::string::npos &&
                           src.find("RestoreClipboard") == std::string::npos &&
                           src.find("ReadClipboardImagePng") == std::string::npos,
                       "U6 pins: the Explain coordinator stays clipboard-free "
                       "(bytes only cross the boundary in main.cpp)");
        }
        const std::filesystem::path main_cpp = ResolveRepoFile(L"src\\main.cpp");
        TEST_CHECK(!main_cpp.empty(), "U6 pins: main.cpp resolves");
        if (!main_cpp.empty()) {
            const std::string src = image_capture_test::ReadSourceForTest(main_cpp);
            const std::size_t drop_at = src.find("GetClipboardDroppedFile()");
            const std::size_t read_at = src.find("ReadClipboardImagePng()");
            const std::size_t restore_at =
                read_at == std::string::npos
                    ? std::string::npos
                    : src.find("clipboard_restore.RestoreNow();", read_at);
            TEST_CHECK(drop_at != std::string::npos && read_at != std::string::npos &&
                           restore_at != std::string::npos && drop_at < read_at &&
                           read_at < restore_at,
                       "U6 pins: the image read sits inside the capture scope, "
                       "after the file drop read and BEFORE RestoreNow (the "
                       "capture is still live on the clipboard)");
            TEST_CHECK(image_capture_test::OccursForTest(src, "ReadClipboardImagePng(") == 1,
                       "U6 pins: exactly ONE clipboard-image read call site");
            TEST_CHECK(src.find("if (text.empty() && dropped_file.empty())") !=
                           std::string::npos,
                       "U6 pins: the read only runs when BOTH the text and file "
                       "legs saw nothing");
            // Both image legs reach the SAME gate; the notice stays the fallback.
            TEST_CHECK(image_capture_test::OccursForTest(src, "GateExplainImageAttachment(") ==
                           2,
                       "U6 pins: the clipboard leg reuses the SAME gate helper "
                       "as the file leg (exactly two call sites)");
            TEST_CHECK(src.find("ExplainNothingToExplain") != std::string::npos,
                       "U6 pins: the existing 'nothing to explain' notice remains "
                       "the fallback for every rejection");
            // The planner's consent ordering is untouched: the probe gate and
            // the consent evaluation still precede any network/egress point.
            // 261230 (vision trust): the deferred-vision guard now returns the
            // three-way verdict's proceed value (the probe outcome is no longer
            // a bool); the consent ordering itself is unchanged.
            TEST_CHECK(src.find("bool cloud_consent = snap.explain_cloud_consent;") !=
                           std::string::npos &&
                           src.find("if (!vision_probe_allowed) return emebalachat::"
                                    "ExplainVisionVerdict::Vision;") !=
                               std::string::npos,
                       "U6 pins: the consent evaluation and the deferred-vision "
                       "guard remain in place (egress ordering unchanged)");
        }
    }

    // ---- (8) staging-buffer scrub pins -------------------------------------
    {
        const std::filesystem::path main_cpp = ResolveRepoFile(L"src\\main.cpp");
        if (!main_cpp.empty()) {
            const std::string src = image_capture_test::ReadSourceForTest(main_cpp);
            TEST_CHECK(src.find("ScopedSecretScrub clipboard_image_scrub{clipboard_image_png}") !=
                           std::string::npos,
                       "U6 scrub: the main.cpp staging buffer rides a ScopedSecretScrub "
                       "(zeroized on every exit path of the run scope)");
            TEST_CHECK(src.find("SecureZeroMemory(img.png.data(), img.png.size())") !=
                           std::string::npos,
                       "U6 scrub: the reader's own product copy is zeroized at "
                       "the staging site (every copy scrubs)");
        }
        const std::filesystem::path input_cpp = ResolveRepoFile(L"src\\win32_input.cpp");
        if (!input_cpp.empty()) {
            const std::string src = image_capture_test::ReadSourceForTest(input_cpp);
            // 261229_0003 R1 (fix 5): the manual scrub became the
            // ScopedScrubBuffer RAII guard (capacity(), every exit path).
            TEST_CHECK(src.find("const ScopedScrubBuffer bmp_scrub(bmp_container);") !=
                           std::string::npos &&
                           src.find("SecureZeroMemory(buf.data(), buf.capacity())") !=
                               std::string::npos,
                       "U6 scrub: the win32_input DIB staging copy rides the "
                       "ScopedScrubBuffer RAII guard (full capacity, every path)");
            TEST_CHECK(src.find("ScopedGlobalLockBytes lock(hg);") != std::string::npos &&
                           src.find("SecureZeroMemory(p, scrub_bytes)") != std::string::npos &&
                           src.find("const ScopedCoUninit co(::CoInitializeEx(nullptr, "
                                    "COINIT_APARTMENTTHREADED));") != std::string::npos,
                       "R1 fix 5: the HGLOBAL lock and the COM apartment ride RAII "
                       "guards (unlock + scrub + CoUninitialize on every exit)");
            TEST_CHECK(src.find("::GetObjectW(hbm, sizeof(bm), &bm)") != std::string::npos &&
                           src.find("static_cast<std::uint64_t>(dib->biClrUsed) * 4ull") !=
                               std::string::npos,
                       "R1 fix 5: CF_BITMAP dims are capped before "
                       "CreateBitmapFromHBITMAP and the palette math is 64-bit");
            TEST_CHECK(src.find("CreateStreamOnHGlobal") != std::string::npos &&
                           src.find("InitializeFromFilename") == std::string::npos,
                       "U6 scrub: the PNG encode sink is an in-memory IStream "
                       "(the normalizer never touches a temp file)");
        }
    }

    // ---- (9) consent-absent ZERO-EGRESS pin (still green) ------------------
    {
        ExplainCoordinator coordinator;
        ExplainRun denied; // default plan: SetupRequired, egress_allowed false
        denied.request.text = L"C:\\pics\\cat.png";
        denied.request.image_mime = "image/png";
        denied.request.image_base64 = "AAA";
        int done_calls = 0;
        int failed_calls = 0;
        ExplainSinks sinks;
        sinks.on_done = [&done_calls](const std::wstring&) { ++done_calls; };
        sinks.on_failed = [&failed_calls](const std::wstring&) { ++failed_calls; };
        TEST_CHECK(!coordinator.Run(denied, nullptr, nullptr, sinks) &&
                       done_calls == 0 && failed_calls == 0,
                   "U6 egress: a consent-absent image run still never reaches "
                   "the transport, the cache or a sink");
    }

    // ---- (10) mirror constant + eligibility --------------------------------
    {
        const std::filesystem::path main_cpp = ResolveRepoFile(L"src\\main.cpp");
        if (!main_cpp.empty()) {
            const std::string src = image_capture_test::ReadSourceForTest(main_cpp);
            // 261229_0003 B U7: the mirror literal was swapped for the
            // ExplainImageMirrorLabel StringId (ONE named constant referencing it).
            TEST_CHECK(src.find("kExplainClipboardImageMirrorText") != std::string::npos &&
                           src.find("StringId::ExplainImageMirrorLabel") != std::string::npos &&
                           src.find("L\"(이미지)\"") == std::string::npos,
                       "U7 mirror: the clipboard-image mirror text is the named "
                       "constant referencing the localized ExplainImageMirrorLabel "
                       "StringId (no hard-coded literal left in main.cpp)");
        }
        // The mirror text must pass the explain eligibility gate, or the
        // attach would be thrown away by the existing "nothing to explain"
        // conclusion one line later. Both locale forms of the StringId pass.
        TEST_CHECK(ShouldExplain(I18n::Get(StringId::ExplainImageMirrorLabel)),
                   "U7 mirror: ShouldExplain accepts the localized mirror label");
        TEST_CHECK(ShouldExplain(L"(이미지)") && ShouldExplain(L"(image)"),
                   "U7 mirror: ShouldExplain accepts both locale forms of the label");
        TEST_CHECK(!ShouldExplain(L""),
                   "U6 mirror: empty text still fails ShouldExplain (unchanged)");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261229_0003 B clipboard-image capture leg suite passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261229_0003 B clipboard-image capture leg suite: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
