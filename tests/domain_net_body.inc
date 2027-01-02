// ===========================================================================
// Wave-C (270101): legacy inline code of tests/run_tests.cpp sliced into the
// net domain executable (top-level item granularity, original order).
// Shared helpers live in tests/test_harness.hpp; runner meta pins in
// tests/tests_runner_meta.inc. Included by tests/tests_domain_net.cpp and by
// the full-runner tests/run_tests.cpp.
// ===========================================================================


void TestGoogleTranslateModule() {
    std::cout << "[RUN] Testing Google Translate Engine..." << std::endl;
    const int failures_before = g_failed_count;

    // 1. Language code mapping
    TEST_CHECK(GoogleTranslate::MapLanguageCode("AUTO") == "auto", "Map AUTO to auto");
    TEST_CHECK(GoogleTranslate::MapLanguageCode("KO") == "ko", "Map KO to ko");
    TEST_CHECK(GoogleTranslate::MapLanguageCode("EN") == "en", "Map EN to en");
    TEST_CHECK(GoogleTranslate::MapLanguageCode("VI") == "vi", "Map VI to vi");
    TEST_CHECK(GoogleTranslate::MapLanguageCode("ZH-CN") == "zh-CN", "Map ZH-CN to zh-CN");
    TEST_CHECK(GoogleTranslate::MapLanguageCode("FIL") == "tl", "Map FIL to tl");
    TEST_CHECK(GoogleTranslate::MapLanguageCode("Korean") == "ko", "Map Korean by name to ko");
    TEST_CHECK(GoogleTranslate::MapLanguageCode("Vietnamese") == "vi", "Map Vietnamese by name to vi");

    // 2. URL encoding
    TEST_CHECK(GoogleTranslate::UrlEncode("hello world") == "hello%20world", "UrlEncode space");
    TEST_CHECK(GoogleTranslate::UrlEncode("abc-123_.~") == "abc-123_.~", "UrlEncode unreserved");
    TEST_CHECK(GoogleTranslate::UrlEncode("안녕") == "%EC%95%88%EB%85%95", "UrlEncode UTF-8 Korean");

    // 3. Response JSON parsing
    // Format A (dict-chrome-ex single)
    std::string json_a = "[[\"hello\", \"ko\"]]";
    TEST_CHECK(GoogleTranslate::ParseResponseJson(json_a) == L"hello", "Parse dict-chrome-ex single");

    // Format B (dict-chrome-ex multi-segment)
    std::string json_b = "[[\"hello. \", \"ko\"], [\"Nice to meet you.\", \"ko\"]]";
    TEST_CHECK(GoogleTranslate::ParseResponseJson(json_b) == L"hello. Nice to meet you.", "Parse dict-chrome-ex multi-segment");

    // Format C (gtx multi-array)
    std::string json_c = "[[[\"hello\", \"안녕하세요\", null, null, 10]], null, \"ko\"]";
    TEST_CHECK(GoogleTranslate::ParseResponseJson(json_c) == L"hello", "Parse gtx format");

    // BUG-8 (v0.10.5): the segment-tail skip tracks nested '[' / ']' depth AND
    // string literals. A ']' inside a translated sentence, or inside a nested
    // sub-array of a segment, must not desync the outer parse.
    std::string json_nested =
        "[[[\"he]llo\", \"\xEC\x9B\x90\xEB\xAC\xB8\", [\"alt\", \"a]b\"], 10], "
        "[\"world\", \"\xEC\x9B\x90\xEB\xAC\xB8\", null, 9]], null, \"ko\"]";
    TEST_CHECK(GoogleTranslate::ParseResponseJson(json_nested) == L"he]lloworld",
               "BUG-8: ']' inside the translated sentence + a nested sub-array parse to the concatenated segments");
    std::string json_late =
        "[[[\"first\", \"ko\", null], [\"wo]rld\", \"ko\", null]], null, \"en\"]";
    TEST_CHECK(GoogleTranslate::ParseResponseJson(json_late) == L"firstwo]rld",
               "BUG-8: a ']' inside a later segment's sentence parses");

    // Format D (escaped characters)
    std::string json_d = "[[\"Line 1\\nLine 2 with \\\"quotes\\\"\", \"en\"]]";
    TEST_CHECK(GoogleTranslate::ParseResponseJson(json_d) == L"Line 1\nLine 2 with \"quotes\"", "Parse escaped chars");

    // Format E (UTF-16 surrogate pairs for emojis e.g. Rocket \uD83D\uDE80)
    std::string json_e = "[[\"Launch \\uD83D\\uDE80\", \"en\"]]";
    TEST_CHECK(GoogleTranslate::ParseResponseJson(json_e) == L"Launch \U0001F680" || GoogleTranslate::ParseResponseJson(json_e) == L"Launch 🚀",
               "Parse UTF-16 surrogate pair rocket emoji");

    // 4. Live network translation test
    std::wstring live_res = GoogleTranslate::Translate(L"안녕하세요", "KO", "EN");
    TEST_CHECK(!live_res.empty(), "GoogleTranslate live call returned text");
    std::cout << "  [LIVE GT RESULT]: '안녕하세요' -> '" << ToUtf8(live_res) << "'" << std::endl;

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Google Translate Engine tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] Google Translate Engine tests: " << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---------------------------------------------------------------------------
// REF-3.5 (session 260910_0006 T4): differential pins for the shared JSON
// \uXXXX escape decoder (AppendJsonUnicodeEscape in unicode_utils) and the
// two call sites that now route through it (config.cpp SimpleJsonReader::
// ParseString, google_translate.cpp ParseJsonString).
//
// Group 1/2 pins freeze PRE-REFACTOR behavior of google_translate's valid
// paths and must be GREEN against the old parser (written test-first, run
// green before the call-site refactor). Group 3 pins the NEW-behavior fix:
// a malformed lone surrogate must yield exactly ONE U+FFFD (EF BF BD in
// UTF-8, one U+FFFD unit after ToUtf16). Those Group 3 checks are RED
// against the old parser (it emitted corrupt WTF-8 ED A0 BD / ED B0 80,
// which Windows MultiByteToWideChar(CP_UTF8,0,...) rejects into TWO U+FFFD
// units - measured, see T4 report) and turn GREEN only after the call site
// adopts the shared defense. Group 4 unit-tests the helper's position
// arithmetic directly, including the config.cpp rollback semantics on a
// failed pair lookahead. Group 5 extends the config.cpp pins (sections 7a
// -7f in TestConfigModule already cover pair/BMP/lone cases): truncation,
// non-hex, permissive stoul prefix, unknown-escape fallback - all preserved
// bit-for-bit (green before AND after the refactor; config behavior never
// changes).
void TestRef35JsonEscapePins() {
    std::cout << "[RUN] Testing REF-3.5 shared JSON \\u-escape differential pins..." << std::endl;
    const int failures_before = g_failed_count;

    // ---- Group 1: google_translate ParseJsonString valid paths (GREEN on old code) ----
    // BMP non-ASCII: \uD55C \uAC00 -> 한 가 (3-byte UTF-8 branch)
    TEST_CHECK(GoogleTranslate::ParseResponseJson("[[\"\\uD55C \\uAC00\", \"en\"]]") == L"한 가",
               "REF-3.5 GT pin: BMP escapes decode 한 가");
    // Astral pair beyond the rocket case: \uD801\uDD50 -> U+10550 (4-byte branch)
    TEST_CHECK(GoogleTranslate::ParseResponseJson("[[\"\\uD801\\uDD50\", \"en\"]]") == L"\U00010550",
               "REF-3.5 GT pin: U+10550 surrogate pair decodes");
    // Full standard escape set incl. \/ \b \f (Format D only covered \n and \")
    TEST_CHECK(GoogleTranslate::ParseResponseJson("[[\"a\\/b\\bc\\fd\\re\\tf\", \"en\"]]")
                   == L"a/b\bc\fd\re\tf",
               "REF-3.5 GT pin: all 8 non-unicode escapes decode");
    // Unknown escape fallback: default arm copies the escape char verbatim ('\x' -> 'x')
    TEST_CHECK(GoogleTranslate::ParseResponseJson("[[\"\\x y\", \"en\"]]") == L"x y",
               "REF-3.5 GT pin: unknown escape falls back to literal char");
    // Permissive stoul hex-prefix parse: \"\\u12zz\" consumes 4 chars \"12zz\",
    // decodes to U+0012 (old code did this; the shared helper keeps it).
    TEST_CHECK(GoogleTranslate::ParseResponseJson("[[\"\\u12zz\", \"en\"]]") == L"\x12",
               "REF-3.5 GT pin: permissive hex-prefix \\u12zz decodes to U+0012");
    // Truncated escape: source ENDS inside the 4 hex digits (`AB"]` gives
    // stoul only the prefix "AB", but the closing quote was consumed, so the
    // scan runs off the end -> whole string parse fails).
    TEST_CHECK(GoogleTranslate::ParseResponseJson("[[\"ab\\uAB\"]") == L"",
               "REF-3.5 GT pin: truncated \\u escape fails string");
    // Non-hex escape: stoul throws -> whole string parse fails.
    TEST_CHECK(GoogleTranslate::ParseResponseJson("[[\"\\uZZZZ\", \"en\"]]") == L"",
               "REF-3.5 GT pin: non-hex \\uZZZZ fails string");
    // Backslash as the FINAL character of the source fails (no escape char).
    TEST_CHECK(GoogleTranslate::ParseResponseJson("[[\"ab\\") == L"",
               "REF-3.5 GT pin: trailing backslash fails string");

    // ---- Group 3 (NEW behavior, RED until google_translate adopts the helper):
    // malformed lone surrogates must produce exactly one U+FFFD, never the
    // old corrupt WTF-8 (which ToUtf16 surfaced as two U+FFFD units). ----
    TEST_CHECK(GoogleTranslate::ParseResponseJson("[[\"A\\uD83Dx\", \"en\"]]") == L"A\uFFFDx",
               "REF-3.5 GT fix: lone high mid-string -> exactly ONE U+FFFD");
    TEST_CHECK(GoogleTranslate::ParseResponseJson("[[\"\\uD83D\\u0041\", \"en\"]]") == L"\uFFFDA",
               "REF-3.5 GT fix: lone high + non-low escape -> U+FFFD then A, second escape survives");
    TEST_CHECK(GoogleTranslate::ParseResponseJson("[[\"\\uDC00!\", \"en\"]]") == L"\uFFFD!",
               "REF-3.5 GT fix: lone low surrogate -> exactly ONE U+FFFD");
    TEST_CHECK(GoogleTranslate::ParseResponseJson("[[\"\\uD83D\", \"en\"]]") == L"\uFFFD",
               "REF-3.5 GT fix: lone high at end of string -> exactly ONE U+FFFD");

    // ---- Group 4: shared helper direct unit tests (position arithmetic +
    // rollback semantics, extracted from the config.cpp reference). ----
    // src is the raw escape text WITHOUT the surrounding quotes; pos starts
    // at the first hex digit (index 2 = after "\\u").
    {
        // Valid pair: consumes all 12 chars (2 + 6 + 4), emits F0 9F 9A 80.
        std::string src = "\\uD83D\\uDE80";
        std::string out;
        std::size_t pos = 2;
        TEST_CHECK(AppendJsonUnicodeEscape(out, src, pos), "REF-3.5 helper: pair returns true");
        TEST_CHECK(out == "\xF0\x9F\x9A\x80", "REF-3.5 helper: pair emits 4-byte UTF-8 rocket");
        TEST_CHECK(pos == src.size(), "REF-3.5 helper: pair consumes all 12 chars");
    }
    {
        // High + valid-hex-but-NOT-low: rollback. pos lands back on the
        // '\\' of the second escape (save_pos semantics from config.cpp).
        std::string src = "\\uD83D\\u0041";
        std::string out;
        std::size_t pos = 2;
        TEST_CHECK(AppendJsonUnicodeEscape(out, src, pos), "REF-3.5 helper: high+non-low returns true");
        TEST_CHECK(out == "\xEF\xBF\xBD", "REF-3.5 helper: high+non-low emits U+FFFD");
        TEST_CHECK(pos == 6, "REF-3.5 helper: failed lookahead rolls pos back to second escape's '\\'");
    }
    {
        // High + non-hex candidate: read_hex4 throws inside the lookahead ->
        // rollback, U+FFFD, and the caller will fail on the second escape
        // when it re-parses it (mirrors config.cpp 7e + failure composition).
        std::string src = "\\uD83D\\uZZ!!";
        std::string out;
        std::size_t pos = 2;
        TEST_CHECK(AppendJsonUnicodeEscape(out, src, pos), "REF-3.5 helper: high+bad-hex returns true (first escape decoded)");
        TEST_CHECK(out == "\xEF\xBF\xBD", "REF-3.5 helper: high+bad-hex emits U+FFFD");
        TEST_CHECK(pos == 6, "REF-3.5 helper: bad-hex lookahead also rolls back");
    }
    {
        // Lone low surrogate: 4 chars consumed, no lookahead attempted.
        std::string src = "\\uDC00!";
        std::string out;
        std::size_t pos = 2;
        TEST_CHECK(AppendJsonUnicodeEscape(out, src, pos), "REF-3.5 helper: lone low returns true");
        TEST_CHECK(out == "\xEF\xBF\xBD", "REF-3.5 helper: lone low emits U+FFFD");
        TEST_CHECK(pos == 6, "REF-3.5 helper: lone low consumes exactly the 4 hex digits");
    }
    {
        // High at EOS of buffer: lookahead cannot match, no out-of-range read.
        std::string src = "\\uD83D";
        std::string out;
        std::size_t pos = 2;
        TEST_CHECK(AppendJsonUnicodeEscape(out, src, pos), "REF-3.5 helper: high at buffer end returns true");
        TEST_CHECK(out == "\xEF\xBF\xBD", "REF-3.5 helper: high at buffer end emits U+FFFD");
        TEST_CHECK(pos == 6, "REF-3.5 helper: high at buffer end consumes 4 hex digits");
    }
    {
        // Truncation and non-hex first escape -> false, pos unchanged at
        // truncation; on stoul-throw pos has ALREADY advanced 4 (read_hex4
        // advances before parsing - config.cpp reference semantics).
        std::string src = "\\uAB";
        std::string out;
        std::size_t pos = 2;
        TEST_CHECK(!AppendJsonUnicodeEscape(out, src, pos), "REF-3.5 helper: truncated escape returns false");
        TEST_CHECK(pos == 2, "REF-3.5 helper: truncation leaves pos untouched");
        std::string src2 = "\\uZZZZ";
        std::string out2;
        std::size_t pos2 = 2;
        TEST_CHECK(!AppendJsonUnicodeEscape(out2, src2, pos2), "REF-3.5 helper: non-hex escape returns false");
    }
    {
        // ASCII-range escape: 1-byte emit path.
        std::string src = "\\u0041";
        std::string out;
        std::size_t pos = 2;
        TEST_CHECK(AppendJsonUnicodeEscape(out, src, pos), "REF-3.5 helper: \\u0041 returns true");
        TEST_CHECK(out == "A", "REF-3.5 helper: \\u0041 emits 'A'");
    }

    // ---- Group 5: config.cpp preserved-behavior extension pins (public
    // FromJsonString seam; green BEFORE and AFTER - config must not change). ----
    {
        AppConfig cfg;
        // Input genuinely ends 2 hex digits after "\\u" (pos_ + 4 > size_),
        // so read_hex4 fails before stoul's prefix tolerance can apply.
        TEST_CHECK(!cfg.FromJsonString("{\"drag_hotkey\": \"ab\\uAB"),
                   "REF-3.5 CFG pin: truncated \\u escape fails config parse");
        AppConfig cfg2;
        TEST_CHECK(!cfg2.FromJsonString("{\"drag_hotkey\": \"\\uZZZZ\"}"),
                   "REF-3.5 CFG pin: non-hex \\uZZZZ fails config parse");
        AppConfig cfg3;
        TEST_CHECK(cfg3.FromJsonString("{\"drag_hotkey\": \"\\u12zz\"}") && cfg3.drag_hotkey == "\x12",
                   "REF-3.5 CFG pin: permissive hex-prefix \\u12zz keeps U+0012 behavior");
        AppConfig cfg4;
        TEST_CHECK(cfg4.FromJsonString("{\"drag_hotkey\": \"a\\/b\\x\"}") && cfg4.drag_hotkey == "a/bx",
                   "REF-3.5 CFG pin: slash + unknown-escape fallback preserved");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REF-3.5 JSON escape pin tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] REF-3.5 JSON escape pin tests: " << (g_failed_count - failures_before)
                  << " check(s) failed." << std::endl;
    }
}

// ---- REQ-R05: per-endpoint HTTP profile (Chrome UA + 8 s budget) ----
// HttpGet selects its (UA, timeouts) pair and the Chrome header set from the
// request path via the pure constexpr GoogleTranslate::RequestProfileForPath /
// IsDictChromeExEndpoint functions, so the exact production wiring is pinned
// headlessly: compile-time for the budget, runtime for string content.
void TestGoogleHttpProfile() {
    std::cout << "[RUN] Testing REQ-R05 Google HTTP Profile..." << std::endl;
    const int failures_before = g_failed_count;

    constexpr std::wstring_view kChromePath =
        L"/translate_a/t?client=dict-chrome-ex&sl=ko&tl=en&q=test";
    constexpr std::wstring_view kGtxPath =
        L"/translate_a/single?client=gtx&sl=ko&tl=en&dt=t&q=test";

    // 1. Compile-time pins of the production wiring (same constexpr functions
    //    HttpGet calls at runtime; cannot regress without failing the build).
    static_assert(GoogleTranslate::IsDictChromeExEndpoint(kChromePath),
                  "REQ-R05: Translate()'s primary path must be detected as dict-chrome-ex");
    static_assert(!GoogleTranslate::IsDictChromeExEndpoint(kGtxPath),
                  "REQ-R05: gtx fallback path must NOT take the Chrome profile");
    static_assert(GoogleTranslate::RequestProfileForPath(kChromePath).resolve_ms
                      + GoogleTranslate::RequestProfileForPath(kChromePath).connect_ms
                      + GoogleTranslate::RequestProfileForPath(kChromePath).send_ms
                      + GoogleTranslate::RequestProfileForPath(kChromePath).receive_ms
                      <= 8000,
                  "REQ-R05: Chrome profile budget must never exceed 8 s (anti 16 s lockup)");
    static_assert(GoogleTranslate::RequestProfileForPath(kChromePath).user_agent == kChromeUserAgent,
                  "REQ-R05: Chrome profile must send the Chrome UA");
    static_assert(GoogleTranslate::RequestProfileForPath(kGtxPath).user_agent == kProductUserAgent,
                  "REQ-R05: gtx profile keeps the truthful product UA (L4 honesty)");

    // 2. UA string correctness: standard Chrome desktop token, NUL-terminated,
    //    and NOT the Emebalachat token on the Chrome endpoint.
    {
        const std::wstring_view ua = GoogleTranslate::ChromeUserAgent();
        TEST_CHECK(ua ==
                       L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
                       L"(KHTML, like Gecko) Chrome/128.0.0.0 Safari/537.36",
                   "REQ-R05: Chrome UA matches the pinned stable-desktop string");
        TEST_CHECK(ua.find(L"Chrome/128.0.0.0") != std::wstring_view::npos,
                   "REQ-R05: UA carries the Chrome/<major> token gatekeepers check");
        TEST_CHECK(ua.find(L"Emebalachat") == std::wstring_view::npos,
                   "REQ-R05: dict-chrome-ex profile never advertises the blocked product UA");
        TEST_CHECK(ua.data()[ua.size()] == L'\0',
                   "REQ-R05: UA view is NUL-terminated (WinHttpOpen takes wchar_t*)");
    }

    // 3. Chrome-typical header construction: WinHttpSendRequest format.
    {
        const std::wstring headers = GoogleTranslate::ChromeAdditionalHeaders();
        TEST_CHECK(headers.find(L"Accept: */*\r\n") != std::wstring::npos,
                   "REQ-R05: Accept header present with CRLF terminator");
        TEST_CHECK(headers.find(L"Accept-Language: en-US,en;q=0.9\r\n") != std::wstring::npos,
                   "REQ-R05: Chrome-typical Accept-Language present");
        TEST_CHECK(headers.size() >= 2 && headers[headers.size() - 2] == L'\r' && headers[headers.size() - 1] == L'\n',
                   "REQ-R05: header block is CRLF-terminated (WinHTTP contract)");
        // WinHTTP rejects line breaks that are not part of a CRLF pair; check
        // every LF is immediately preceded by a CR (the real no-bare-LF rule).
        bool no_bare_lf = true;
        for (size_t nl = headers.find(L'\n'); nl != std::wstring::npos; nl = headers.find(L'\n', nl + 1)) {
            if (nl == 0 || headers[nl - 1] != L'\r') {
                no_bare_lf = false;
                break;
            }
        }
        TEST_CHECK(no_bare_lf, "REQ-R05: every LF belongs to a CRLF pair (no bare LF)");
        // No leading junk: the block must begin with a header field name.
        TEST_CHECK(!headers.empty() && headers[0] != L' ' && headers[0] != L'\r' && headers[0] != L'\n',
                   "REQ-R05: header block starts with a field name (no leading CRLF/space)");
        TEST_CHECK(headers.find(L"Accept-Encoding") == std::wstring::npos,
                   "REQ-R05: no Accept-Encoding claim (WinHTTP cannot inflate gzip)");
    }

    // 4. Runtime endpoint detection incl. negative/adversarial inputs.
    {
        TEST_CHECK(GoogleTranslate::IsDictChromeExEndpoint(kChromePath),
                   "REQ-R05: runtime detection of the primary endpoint");
        TEST_CHECK(!GoogleTranslate::IsDictChromeExEndpoint(L"/translate_a/t?client=gtx&sl=ko&tl=en&q=x"),
                   "REQ-R05: same path prefix with gtx client is not Chrome");
        TEST_CHECK(!GoogleTranslate::IsDictChromeExEndpoint(L""),
                   "REQ-R05: empty path is not Chrome");
        TEST_CHECK(!GoogleTranslate::IsDictChromeExEndpoint(L"client=dict-chrome"),
                   "REQ-R05: truncated token must not match");

        const GoogleHttpProfile chrome = GoogleTranslate::RequestProfileForPath(kChromePath);
        TEST_CHECK(chrome.resolve_ms == 1500 && chrome.connect_ms == 2000 &&
                       chrome.send_ms == 2000 && chrome.receive_ms == 2500,
                   "REQ-R05: Chrome phase split is 1500/2000/2000/2500 ms");
        TEST_CHECK(chrome.resolve_ms + chrome.connect_ms + chrome.send_ms + chrome.receive_ms == 8000,
                   "REQ-R05: Chrome total budget is exactly 8 s (was 16 s, audit 2.4)");
        TEST_CHECK(chrome.user_agent == GoogleTranslate::ChromeUserAgent(),
                   "REQ-R05: Chrome profile UA wiring equals ChromeUserAgent()");

        const GoogleHttpProfile gtx = GoogleTranslate::RequestProfileForPath(kGtxPath);
        TEST_CHECK(gtx.resolve_ms == 3000 && gtx.connect_ms == 3000 &&
                       gtx.send_ms == 5000 && gtx.receive_ms == 5000,
                   "REQ-R05: gtx profile keeps the previous 3/3/5/5 s split");
        TEST_CHECK(gtx.user_agent.find(L"Emebalachat/") == 0,
                   "REQ-R05: gtx profile sends the honest product UA");
    }

    // 5. R1-18a (v0.10.4 sweep, sec step5 F-03): the redirect policy is
    //    disabled on the SESSION handle before the request is created, exactly
    //    like the OpenAI-compatible client. A regression here silently replays
    //    the query text (user content) to any 30x target, and no runtime test
    //    can observe a redirect without a hostile endpoint, so the wiring is
    //    pinned at the source level.
    {
        const std::filesystem::path src_path = ResolveRepoFile(L"src\\google_translate.cpp");
        if (src_path.empty()) {
            std::cout << "[SKIP] src/google_translate.cpp not resolvable; R1-18a redirect pin "
                         "skipped." << std::endl;
        } else {
            std::ifstream in(src_path, std::ios::binary);
            const std::string src((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            const size_t policy_pos = src.find("WINHTTP_OPTION_REDIRECT_POLICY");
            const size_t connect_pos = src.find("::WinHttpConnect(");
            TEST_CHECK(policy_pos != std::string::npos,
                       "R1-18a: HttpGet disables the WinHTTP redirect policy");
            TEST_CHECK(policy_pos != std::string::npos && connect_pos != std::string::npos &&
                           policy_pos < connect_pos,
                       "R1-18a: the policy is set on the session BEFORE the request is opened");
            // 6-seat remediation #5: the pin now requires the NAMED constant
            // (winhttp.h: NEVER == 0, ALWAYS == 2 — the old raw `= 0` was
            // already NEVER, but the name is what a reviewer should see).
            TEST_CHECK(src.find("DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;") !=
                           std::string::npos,
                       "R1-18a: the policy is set with the named "
                       "WINHTTP_OPTION_REDIRECT_POLICY_NEVER constant (value 0 per winhttp.h)");
            // R2-11 (261029_0001): the SET result must be checked. Ignoring it
            // left a failed policy set invisible (WinHTTP default = FOLLOW), so
            // the CWE-601 protection could be off with no trace anywhere.
            TEST_CHECK(src.find("if (!::WinHttpSetOption(hSession.get(), WINHTTP_OPTION_REDIRECT_POLICY,") !=
                           std::string::npos &&
                           src.find("GOOGLE_T/HttpGet/004") != std::string::npos,
                       "R2-11: a failed redirect-policy set fails OPEN but is logged shape-only (004)");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REQ-R05 Google HTTP Profile tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] REQ-R05 Google HTTP Profile tests: " << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}


// REF-3.4 differential pin (written BEFORE the 36-branch if-chain collapse):
// freezes MapLanguageCode's output for EVERY reachable input class so the
// refactor to 4 special cases + ASCII-lowercase(norm) cannot silently change
// behavior. Expected values are an INDEPENDENT hand-written table (transcribed
// from Google's supported-translate-languages list, not from the
// implementation), so a broken refactor fails here rather than re-deriving
// the bug. Reachability premise (verified in config.cpp):
// NormalizeLanguageCode returns one of the 90 registry codes (all uppercase,
// e.g. "KO", "ZH-CN", "FIL") or "AUTO" for every unresolvable token, so the
// old chain's raw-input lowercase fallback was dead code and MapLanguageCode
// is fully determined by norm -> google mapping.
void TestRef34MapLanguageCodePins() {
    std::cout << "[RUN] Testing REF-3.4 MapLanguageCode differential pins..." << std::endl;
    const int failures_before = g_failed_count;

    // Independent expected mapping: canonical registry code -> Google BCP-47.
    // All rows are plain ASCII-lowercase of the code EXCEPT the five marked
    // special (AUTO lowercase works; the 4 real specials must stay branches).
    // 261116_0003 P2: the 9 new rows are all lowercase-equal (GU->gu, ...,
    // YUE->yue) — the "4 real specials" note stays accurate, and MapLanguageCode
    // gained ZERO new exceptions.
    // 261116_0003 P3: the 43 tranche A+B rows are all lowercase-equal too
    // (BS->bs, ..., GOM->gom) — still ZERO new exceptions; the fresh Google
    // NMT-table fetch that backs every code's kLangGoogle bit is recorded in
    // the P3 coder report.
    struct ExpectedMap { const char* code; const char* google; };
    static constexpr ExpectedMap kExpected[] = {
        {"AUTO",  "auto"},
        {"EN",    "en"},
        {"KO",    "ko"},
        {"VI",    "vi"},
        {"ZH-CN", "zh-CN"}, // special: lowercase would be zh-cn
        {"ZH-TW", "zh-TW"}, // special: lowercase would be zh-tw
        {"JA",    "ja"},
        {"ES",    "es"},
        {"FR",    "fr"},
        {"DE",    "de"},
        {"RU",    "ru"},
        {"TH",    "th"},
        {"AR",    "ar"},
        {"PT",    "pt"},
        {"IT",    "it"},
        {"ID",    "id"},
        {"MS",    "ms"},
        {"FIL",   "tl"},    // special: Tagalog ISO code
        {"KM",    "km"},
        {"LO",    "lo"},
        {"HI",    "hi"},
        {"BN",    "bn"},
        {"TR",    "tr"},
        {"PL",    "pl"},
        {"NL",    "nl"},
        {"UK",    "uk"},
        {"FA",    "fa"},
        {"UR",    "ur"},
        {"HE",    "iw"},    // special: Google legacy Hebrew code
        {"CS",    "cs"},
        {"HU",    "hu"},
        {"SV",    "sv"},
        {"EL",    "el"},
        {"RO",    "ro"},
        {"DA",    "da"},
        {"FI",    "fi"},
        {"NO",    "no"},
        {"MY",    "my"},
        // 261116_0003 P2: the 9 Hy-MT2-official rows (all ASCII-lowercase-
        // equal; Google's NMT list carries gu/te/mr/ta/kk/mn/ug/yue — BO's
        // absence from Google's table is pinned in the engine-mask view test,
        // not here, since this pin is about the CODE MAPPING form only).
        {"GU",    "gu"},
        {"TE",    "te"},
        {"MR",    "mr"},
        {"TA",    "ta"},
        {"BO",    "bo"},
        {"KK",    "kk"},
        {"MN",    "mn"},
        {"UG",    "ug"},
        {"YUE",   "yue"},
        // 261116_0003 P3: tranche A (26, all ASCII-lowercase-equal).
        {"BS",    "bs"},
        {"SR",    "sr"},
        {"HR",    "hr"},
        {"SL",    "sl"},
        {"SK",    "sk"},
        {"BG",    "bg"},
        {"LT",    "lt"},
        {"LV",    "lv"},
        {"ET",    "et"},
        {"AF",    "af"},
        {"CA",    "ca"},
        {"IS",    "is"},
        {"SQ",    "sq"},
        {"MK",    "mk"},
        {"CY",    "cy"},
        {"GA",    "ga"},
        {"EU",    "eu"},
        {"GL",    "gl"},
        {"SW",    "sw"},
        {"HT",    "ht"},
        {"UZ",    "uz"},
        {"AZ",    "az"},
        {"BE",    "be"},
        {"KY",    "ky"},
        {"TG",    "tg"},
        {"EO",    "eo"},
        // 261116_0003 P3: tranche B (17, all ASCII-lowercase-equal).
        {"HY",    "hy"},
        {"KA",    "ka"},
        {"SI",    "si"},
        {"ML",    "ml"},
        {"KN",    "kn"},
        {"PA",    "pa"},
        {"OR",    "or"},
        {"AM",    "am"},
        {"TI",    "ti"},
        {"PS",    "ps"},
        {"SD",    "sd"},
        {"NE",    "ne"},
        {"AS",    "as"},
        {"DZ",    "dz"},
        {"SA",    "sa"},
        {"MAI",   "mai"},
        {"GOM",   "gom"},
        // 261203_0001 U7a: 18 appended rows. MapLanguageCode is a mechanical
        // lowercase transform; Google OFFERABILITY is pinned separately above.
        {"NN",    "nn"},
        {"GD",    "gd"},
        {"LB",    "lb"},
        {"MT",    "mt"},
        {"YI",    "yi"},
        {"TK",    "tk"},
        {"TT",    "tt"},
        {"BA",    "ba"},
        {"JV",    "jv"},
        {"SU",    "su"},
        {"CEB",   "ceb"},
        {"WAR",   "war"},
        {"SO",    "so"},
        {"MG",    "mg"},
        {"KU",    "ku"},
        {"CKB",   "ckb"},
        {"KK-ARAB", "kk-arab"},
        {"MN-MONG", "mn-mong"},
    };
    auto expectedFor = [](std::string_view code) -> const char* {
        for (const auto& e : kExpected) {
            if (code == e.code) return e.google;
        }
        return nullptr;
    };

    // 1. The pin table must cover the ENTIRE live registry (guards against a
    //    future registry row added without a pin).
    const auto& langs = GetSupportedLanguages();
    TEST_CHECK(langs.size() == std::size(kExpected),
               "REF-3.4: registry size matches pin table size (add a pin row when adding a locale)");
    for (const auto& l : langs) {
        const char* exp = expectedFor(l.code);
        TEST_CHECK(exp != nullptr && GoogleTranslate::MapLanguageCode(l.code) == exp,
                   ("REF-3.4: MapLanguageCode(registry code " + l.code + ") matches independent pin").c_str());
    }

    // 2. Case-insensitive entry: raw lowercase / mixed-case codes normalize
    //    through FindLanguageByCode before mapping, so they must equal the
    //    uppercase-input result.
    static constexpr const char* kCaseInputs[][2] = {
        {"ko", "ko"}, {"Ko", "ko"}, {"zh-cn", "zh-CN"}, {"Zh-Tw", "zh-TW"},
        {"fil", "tl"}, {"Fil", "tl"}, {"he", "iw"}, {"He", "iw"},
        {"auto", "auto"}, {"Auto", "auto"},
    };
    for (const auto& in : kCaseInputs) {
        TEST_CHECK(GoogleTranslate::MapLanguageCode(in[0]) == in[1],
                   (std::string("REF-3.4: mixed-case input '") + in[0] + "' maps through registry").c_str());
    }

    // 3. Name inputs (English + native + display name) resolve via the
    //    registry, then map identically to codes.
    static constexpr const char* kNameInputs[][2] = {
        {"Korean", "ko"},
        {"Auto Detect", "auto"},
        {"Chinese Simplified", "zh-CN"},
        {"Chinese Traditional", "zh-TW"},
        {"Filipino", "tl"},
        {"Hebrew", "iw"},
        {"한국어", "ko"},   // native name lookup
    };
    for (const auto& in : kNameInputs) {
        TEST_CHECK(GoogleTranslate::MapLanguageCode(in[0]) == in[1],
                   (std::string("REF-3.4: name input '") + in[0] + "' resolves via registry").c_str());
    }

    // 4. Junk inputs: NormalizeLanguageCode degrades ANY unresolvable token to
    //    "AUTO" -> "auto". This is why the old raw-lowercase fallback was
    //    unreachable; pin it so the refactor cannot introduce a different
    //    junk path (e.g. accidentally lowercasing the raw token).
    static constexpr const char* kJunk[] = {"", "xx", "klingon", "iw", "iw-il", "zh_CN"};
    for (const char* junk : kJunk) {
        TEST_CHECK(GoogleTranslate::MapLanguageCode(junk) == "auto",
                   (std::string("REF-3.4: junk input '") + junk + "' degrades to auto").c_str());
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REF-3.4 MapLanguageCode pin tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] REF-3.4 MapLanguageCode pin tests: " << (g_failed_count - failures_before)
                  << " check(s) failed." << std::endl;
    }
}


// REQ-046 P4-3 (Tech Gate 필수-5): template style bit pins. The dialog template
// builder is now a public emebalachat symbol (declaration in
// openai_settings_window.hpp), so the unit suite instantiates it directly and
// reads DLGTEMPLATE.style — no DialogBoxIndirectParamW, no modal loop, fully
// headless. This pins the three flags the Rev2 §C design mandates:
//   WS_VISIBLE        — the dialog actually SHOWS (absence produced the
//                       "최소화된 창, 입력 불가" symptom)
//   DS_CENTER         — centered on the owner screen
//   DS_SETFOREGROUND  — brought to the foreground (Tech Gate 권고-6)
void TestReq046OpenAiTemplateStyle() {
    std::cout << "[TEST] REQ-046 P4-3 OpenAI dialog template style bits..." << std::endl;
    const int failures_before = g_failed_count;

    TemplateBuilder tb;
    tb.Begin(L"probe", 210, 130, /*itemCount=*/0);
    const DLGTEMPLATE* dt = tb.Get();
    TEST_CHECK(dt != nullptr, "template builder returns a non-null DLGTEMPLATE");
    if (dt) {
        TEST_CHECK((dt->style & WS_VISIBLE) != 0,
                   "template style includes WS_VISIBLE (dialog shows)");
        TEST_CHECK((dt->style & DS_CENTER) != 0,
                   "template style includes DS_CENTER (centered)");
        TEST_CHECK((dt->style & DS_SETFOREGROUND) != 0,
                   "template style includes DS_SETFOREGROUND (foreground guarantee)");
        // Baseline style bits that must survive the edit (regression guard).
        TEST_CHECK((dt->style & WS_POPUP) != 0 && (dt->style & WS_CAPTION) != 0 &&
                   (dt->style & WS_SYSMENU) != 0 && (dt->style & DS_SETFONT) != 0 &&
                   (dt->style & DS_MODALFRAME) != 0,
                   "template style keeps the pre-existing WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_SETFONT|DS_MODALFRAME bits");
        TEST_CHECK(dt->cdit == 0, "cdit field round-trips the Begin() itemCount");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REQ-046 P4-3 OpenAI template style bits passed." << std::endl;
    } else {
        std::cout << "[FAIL] REQ-046 P4-3 OpenAI template style bits: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// REQ-046 P4-3 (Tech Gate 필수-4): the http://127.0.0.1:<port>/v1 base URL that
// a local mock server serves classifies as OpenAiUrlSecurity::Http, and the
// two client entry points (ListModels / ChatCompletion) enforce the documented
// gate: Http + http_consent_given=false -> reject (empty result); Http +
// http_consent_given=true -> allowed through to the transport layer. The
// unit level proves the CLASSIFICATION + GATE LOGIC; the live round-trip
// against a real mock server is gated on EMEBALA_REQ046_MOCK_PORT (see the
// report for the dynamic run output).
void TestReq046OpenAiLocalhostConsent() {
    std::cout << "[TEST] REQ-046 P4-3 OpenAI localhost http consent gate..." << std::endl;
    const int failures_before = g_failed_count;

    // Classification pins: loopback forms must all classify Http (never
    // Invalid/Https) so the consent path is reachable for local mocks.
    TEST_CHECK(ClassifyOpenAiBaseUrl("http://127.0.0.1:8080/v1") == OpenAiUrlSecurity::Http,
               "http://127.0.0.1:8080/v1 classified Http (mock-server shape)");
    TEST_CHECK(ClassifyOpenAiBaseUrl("http://127.0.0.1:8080") == OpenAiUrlSecurity::Http,
               "http://127.0.0.1:8080 (no path) classified Http");
    TEST_CHECK(ClassifyOpenAiBaseUrl("http://localhost:11434/v1") == OpenAiUrlSecurity::Http,
               "http://localhost:11434/v1 classified Http");
    TEST_CHECK(ClassifyOpenAiBaseUrl("https://127.0.0.1:8443/v1") == OpenAiUrlSecurity::Https,
               "https loopback classified Https (not Http)");

    // Gate-logic pins (mirrors openai_compatible_client.cpp L584 / L617):
    // (sec == Http && !consent) -> rejected. Prove the rejection happens
    // BEFORE any network I/O by pointing at a guaranteed-closed port: if the
    // gate leaked, the call would attempt a connection and (worst case) hang
    // on a blackhole — the closed-port form returns immediately either way,
    // and the empty result with consent=false proves the gate fired.
    {
        OpenAiConfig cfg;
        cfg.base_url = "http://127.0.0.1:1/v1";  // port 1: nothing listens
        cfg.model = "mock-model";
        cfg.http_consent_given = false;
        const std::vector<std::string> models =
            OpenAiCompatibleClient::ListModels(cfg);
        TEST_CHECK(models.empty(),
                   "ListModels rejects http:// without consent (gate fires pre-transport)");
    }
    {
        OpenAiConfig cfg;
        cfg.base_url = "http://127.0.0.1:1/v1";
        cfg.model = "mock-model";
        cfg.http_consent_given = false;
        const std::wstring out =
            OpenAiCompatibleClient::ChatCompletion(cfg, "en", "ko", L"hello");
        TEST_CHECK(out.empty(),
                   "ChatCompletion rejects http:// without consent (gate fires pre-transport)");
    }

    // Dynamic mock round-trip (필수-4 live proof): only when the env var is
    // set by the harness that started tools_tmp_req046_openai_mock.py. The
    // mock serves /v1/models + /v1/chat/completions on 127.0.0.1:<port>.
    // (_dupenv_s: the secure getenv — keeps the suite C4996-clean under /W4.)
    char* port_env_buf = nullptr;
    size_t port_env_len = 0;
    const bool have_mock_port =
        _dupenv_s(&port_env_buf, &port_env_len, "EMEBALA_REQ046_MOCK_PORT") == 0 &&
        port_env_buf != nullptr;
    if (have_mock_port) {
        // Copy the port out BEFORE freeing the env buffer — REQ-050's second
        // leg (bare-host base) needs it too (reading it after free() was a
        // use-after-free that produced a garbage base URL).
        const std::string mock_port = port_env_buf;
        free(port_env_buf);
        const std::string base = "http://127.0.0.1:" + mock_port + "/v1";
        OpenAiConfig cfg;
        cfg.base_url = base;
        cfg.model = "mock-model";
        // The client requires a DPAPI-protected key (WithUnprotectedKey fails
        // closed on an empty api_key_dpapi — openai_compatible_client.cpp
        // L467), so protect a dummy key and pin its integrity digest the same
        // way the settings dialog does on save.
        std::string dummy_key = "sk-req046-mock-dummy-key";
        TEST_CHECK(ProtectOpenAiApiKey(dummy_key, cfg.api_key_dpapi) &&
                   !cfg.api_key_dpapi.empty(),
                   "mock setup: DPAPI-protect the dummy key");
        TEST_CHECK(OpenAiSha256Hex(std::string("sk-req046-mock-dummy-key"),
                                   cfg.api_key_sha256),
                   "mock setup: integrity digest for the dummy key");
        cfg.http_consent_given = true;  // Tech Gate 필수-4: consent REQUIRED for http

        const std::vector<std::string> models =
            OpenAiCompatibleClient::ListModels(cfg);
        TEST_CHECK(!models.empty() &&
                   std::find(models.begin(), models.end(), "mock-model") != models.end(),
                   "mock /v1/models round-trip returns the mock model id");

        const std::wstring out =
            OpenAiCompatibleClient::ChatCompletion(cfg, "en", "ko", L"hello");
        // REQ-050: the req050 mock (tools_tmp_req050/openai_mock_server.py)
        // returns "MOCK-TRANSLATED"; the stale req046 tmp mock returned
        // "mock-translation". The req050 mock is the canonical one now.
        TEST_CHECK(out == L"MOCK-TRANSLATED",
                   "mock /v1/chat/completions round-trip returns the mock translation");

        // REQ-050: the second confirmed root cause was the DOUBLE /v1 path
        // (base ".../v1" + "/v1/models" -> ".../v1/v1/models" -> 404). The
        // live proof therefore exercises BOTH canonical base forms: with and
        // without the /v1 prefix. (The mock matches on path SUFFIX, so the
        // old buggy join could still pass that leg — the req050 mock probe
        // under tools_tmp_req050/ pins the exact paths; here we prove the
        // base-URL forms end-to-end.) The /v1 leg above already covers the
        // prefixed form; this leg covers the bare-host form.
        const std::string base_no_v1 = "http://127.0.0.1:" + mock_port;
        OpenAiConfig cfg2;
        cfg2.base_url = base_no_v1;  // no /v1 prefix: client must assume /v1
        cfg2.model = "mock-model";
        cfg2.api_key_dpapi = cfg.api_key_dpapi;
        cfg2.api_key_sha256 = cfg.api_key_sha256;
        cfg2.http_consent_given = true;
        const std::vector<std::string> models2 =
            OpenAiCompatibleClient::ListModels(cfg2);
        TEST_CHECK(!models2.empty() &&
                   std::find(models2.begin(), models2.end(), "mock-model") != models2.end(),
                   "REQ-050: mock round-trip with base http://host:port (no /v1) succeeds");
        const std::wstring out2 =
            OpenAiCompatibleClient::ChatCompletion(cfg2, "en", "ko", L"hello");
        TEST_CHECK(out2 == L"MOCK-TRANSLATED",
                   "REQ-050: chat round-trip with base http://host:port (no /v1) succeeds");
    } else {
        std::cout << "[SKIP] EMEBALA_REQ046_MOCK_PORT not set; live mock round-trip skipped "
                     "(run tools_tmp_req046_openai_mock.py + set the env var for the dynamic proof)."
                  << std::endl;
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REQ-046 P4-3 OpenAI localhost http consent gate passed." << std::endl;
    } else {
        std::cout << "[FAIL] REQ-046 P4-3 OpenAI localhost http consent gate: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// REQ-046 P4-3 (Rev2 C-1): structural pin — the OpenAI settings dialog must be
// parented to g_hControllerWnd, never nullptr. nullptr parent is what produced
// the ownerless "minimized window" symptom (no activation/foreground transfer).
void TestReq046OpenAiDialogParent() {
    std::cout << "[TEST] REQ-046 P4-3 OpenAI dialog parent handle pin..." << std::endl;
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
        std::cout << "[SKIP] src/main.cpp not resolvable from the test CWD; REQ-046 P4-3 parent pin skipped."
                  << std::endl;
        return;
    }

    // 1. The nullptr-parent call shape is gone (0 hits required).
    TEST_CHECK(main_src.find("ShowOpenAiSettingsDialog(/*parent=*/nullptr") == std::string::npos,
               "main: ShowOpenAiSettingsDialog(nullptr) removed");
    // 2. The g_hControllerWnd-parent call shape exists.
    // 270101 WAVE-D Phase 3: the deferred handler is ControllerWndProc's, in
    // src/app_controller.cpp.
    std::string ctrl_src;
    const bool ctrl_read = ReadAppControllerSrc(ctrl_src);
    TEST_CHECK(ctrl_read, "main: the controller source is readable for the parent pin");
    TEST_CHECK(ctrl_src.find("ShowOpenAiSettingsDialog(\n                    /*parent=*/emebalachat::g_hControllerWnd, edited)") != std::string::npos ||
               ctrl_src.find("/*parent=*/emebalachat::g_hControllerWnd, edited") != std::string::npos,
               "main: ShowOpenAiSettingsDialog parented to g_hControllerWnd");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REQ-046 P4-3 OpenAI dialog parent pin passed." << std::endl;
    } else {
        std::cout << "[FAIL] REQ-046 P4-3 OpenAI dialog parent pin: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}


// ---------------------------------------------------------------------------
// U-H3 (session 261029_0001, v0.10.4 sweep): the data-preservation gates.
//   R1-12 (code review mimoflash F-03, docs mining N2): a successful model
//       download must never overwrite a damaged/locked registry.json with a
//       bundled-only document. The write decision is ShouldPersistRegistryMerge
//       (src/model_downloader.cpp); coverage = its truth table, the write
//       sequence order in the production source, the user-entry survival of a
//       permitted merge (real writer, real files), and the fresh-machine
//       schema_version defect the gate would otherwise lock in.
//   R1-13 (code review mimoflash F-04): a hand-malformed config.json must stay
//       recoverable. Coverage = real LoadFromFile/SaveToFile round-trips: the
//       original bytes land in config.json.bak, an existing .bak is never
//       clobbered, and a healthy config never grows a .bak.
//   R1-24 (docs mining N2/N3/N4): comment truth for the early-Ok path, the
//       empty-store-dir offer gate, and the prompt cancel entry.
// ---------------------------------------------------------------------------

// The R1-12 gate lives in src/model_downloader.cpp; this unit's file boundary
// is the .cpp (the header is frozen for the sweep), so the seam is declared
// here instead of widening the header. The definition must keep this exact
// signature or this binary fails to link.
namespace emebalachat {
namespace modeldownloader {
bool ShouldPersistRegistryMerge(engine_host_registry::LoadStatus status);
} // namespace modeldownloader
} // namespace emebalachat

void TestR112R113DataPreservation() {
    std::cout << "[RUN] Testing R1-12/R1-13/R1-24 data-preservation gates..." << std::endl;
    const int failures_before = g_failed_count;

    namespace md = emebalachat::modeldownloader;
    namespace ehr = emebalachat::engine_host_registry;

    auto read_bytes = [](const std::filesystem::path& p) {
        std::ifstream in(p, std::ios::binary);
        if (!in) return std::string{};
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    auto write_bytes = [](const std::filesystem::path& p, const std::string& s) {
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        out << s;
        return static_cast<bool>(out);
    };
    auto read_source = [&read_bytes](const wchar_t* rel) {
        const std::filesystem::path p = ResolveRepoFile(rel);
        return p.empty() ? std::string{} : read_bytes(p);
    };

    std::error_code ec;
    const std::filesystem::path root =
        std::filesystem::temp_directory_path(ec) /
        ("emebala_uh3_gates_" + std::to_string(::GetCurrentProcessId()));
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);

    // ---- R1-12: the write-decision truth table ----------------------------
    TEST_CHECK(md::ShouldPersistRegistryMerge(ehr::LoadStatus::Ok),
               "R1-12: a clean registry (Ok) may be merged + rewritten");
    TEST_CHECK(md::ShouldPersistRegistryMerge(ehr::LoadStatus::Missing),
               "R1-12: a missing registry (fresh machine) is the bundled doc's first write");
    TEST_CHECK(!md::ShouldPersistRegistryMerge(ehr::LoadStatus::ReadError),
               "R1-12: a locked/unreadable registry.json is NEVER overwritten");
    TEST_CHECK(!md::ShouldPersistRegistryMerge(ehr::LoadStatus::Malformed),
               "R1-12: a structurally broken registry.json is NEVER overwritten");
    TEST_CHECK(!md::ShouldPersistRegistryMerge(ehr::LoadStatus::NotJson),
               "R1-12: a non-object document is NEVER overwritten");
    TEST_CHECK(!md::ShouldPersistRegistryMerge(ehr::LoadStatus::SchemaVersion),
               "R1-12: a future/absent schema_version is NEVER overwritten");
    TEST_CHECK(!md::ShouldPersistRegistryMerge(ehr::LoadStatus::Malformed) &&
                   !md::ShouldPersistRegistryMerge(ehr::LoadStatus::ReadError),
               "R1-12: exactly Ok + Missing pass (the other four statuses fail closed)");

    // ---- R1-12: a damaged document is refused and survives byte-identical --
    // LoadDefaultRegistry = ReadTextFileUtf8 + ParseRegistryJson, so parsing the
    // same bytes pins the status the production load would return. Two damage
    // shapes are covered: an unterminated document (NotJson) and a valid object
    // with a wrong-typed models[] (Malformed) — the hand-edit and interrupted-
    // writer classes.
    {
        const std::string truncated = "{\n  \"schema_version\": 1,\n  \"models\": [\n";
        const std::string wrong_typed = "{\n  \"schema_version\": 1,\n  \"models\": \"nope\"\n}\n";
        TEST_CHECK(ehr::ParseRegistryJson(truncated).status == ehr::LoadStatus::NotJson,
                   "R1-12: an unterminated registry.json parses as NotJson (empty registry)");
        const ehr::LoadResult parsed = ehr::ParseRegistryJson(wrong_typed);
        TEST_CHECK(parsed.status == ehr::LoadStatus::Malformed,
                   "R1-12: a wrong-typed models[] parses as Malformed (empty registry)");
        TEST_CHECK(parsed.registry.models.empty(),
                   "R1-12: the failed load hands back an EMPTY registry (the clobber vector)");
        const std::filesystem::path reg_path = root / L"registry.json";
        TEST_CHECK(write_bytes(reg_path, wrong_typed), "R1-12: damaged fixture written");
        // The production sequence: load -> gate -> refused, so no merge and no
        // write ever reach the file.
        TEST_CHECK(!md::ShouldPersistRegistryMerge(parsed.status),
                   "R1-12: the gate refuses the merge for that status");
        TEST_CHECK(read_bytes(reg_path) == wrong_typed,
                   "R1-12: the damaged registry.json is still byte-identical (nothing wrote it)");
    }

    // ---- R1-12: a permitted merge keeps every origin:"user" entry ---------
    {
        ehr::Registry user_reg;
        user_reg.schema_version = ehr::kRegistrySchemaVersion;
        ehr::ModelEntry user_entry;
        user_entry.id = "user-milmmt";
        user_entry.family = "ggml-translate";
        user_entry.files = {"MiLMMT-Q4.gguf"};
        user_entry.origin = "user";
        user_reg.models.push_back(user_entry);
        const std::string doc = ehr::SerializeRegistry(user_reg);
        const std::filesystem::path merge_dir = root / L"merge_store";
        std::filesystem::create_directories(merge_dir, ec);
        TEST_CHECK(write_bytes(merge_dir / L"registry.json", doc),
                   "R1-12: healthy registry fixture written");

        const ehr::LoadResult loaded = ehr::ParseRegistryJson(doc);
        TEST_CHECK(loaded.status == ehr::LoadStatus::Ok,
                   "R1-12: the healthy document loads Ok (gate opens)");
        if (md::ShouldPersistRegistryMerge(loaded.status)) {
            ehr::Registry merged = loaded.registry;
            md::MergeBundledEntry(merged);
            const ehr::WriteOutcome wo = ehr::WriteRegistryAtomically(merged, merge_dir);
            TEST_CHECK(wo == ehr::WriteOutcome::Ok, "R1-12: the merged document lands");
            const ehr::LoadResult back = ehr::ParseRegistryJson(
                read_bytes(merge_dir / L"registry.json"));
            bool kept_user = false;
            for (const auto& m : back.registry.models) {
                if (m.id == "user-milmmt" && m.origin == "user") kept_user = true;
            }
            TEST_CHECK(back.status == ehr::LoadStatus::Ok && kept_user,
                       "R1-12: the user entry survives the bundled merge (the data the "
                       "old code destroyed)");
            TEST_CHECK(back.registry.models.size() == 2,
                       "R1-12: the merge APPENDS the bundled slot next to the user entry");
        } else {
            TEST_CHECK(false, "R1-12: the gate must open for an Ok document");
            TEST_CHECK(false, "R1-12: user entry survival (skipped: gate closed)");
            TEST_CHECK(false, "R1-12: bundled slot appended (skipped: gate closed)");
        }
    }

    // ---- R1-12: fresh-machine schema_version (adjacent defect, fixed) -----
    // A default-constructed Registry carries schema_version 0 and the serializer
    // writes it verbatim, so the pre-fix Missing-branch merge produced a
    // document the parser rejects: the download manufactured the damaged state
    // the new gate then refuses. The production assignment is pinned below.
    {
        ehr::Registry fresh; // schema_version == 0, exactly the Missing shape
        md::MergeBundledEntry(fresh);
        const ehr::LoadResult without_fix = ehr::ParseRegistryJson(ehr::SerializeRegistry(fresh));
        TEST_CHECK(without_fix.status == ehr::LoadStatus::SchemaVersion,
                   "R1-12: a schema_version-0 document is REJECTED on the next load "
                   "(why the Missing branch must set the version)");
        fresh.schema_version = ehr::kRegistrySchemaVersion;
        const ehr::LoadResult with_fix = ehr::ParseRegistryJson(ehr::SerializeRegistry(fresh));
        TEST_CHECK(with_fix.status == ehr::LoadStatus::Ok &&
                       with_fix.registry.models.size() == 1 &&
                       with_fix.registry.models[0].id == md::kBundledRegistryId,
                   "R1-12: with schema_version set, the fresh-machine doc round-trips to the "
                   "pinned bundled entry");
    }

    // ---- R1-12/R1-24: production-source pins ------------------------------
    {
        const std::string md_src = read_source(L"src\\model_downloader.cpp");
        TEST_CHECK(!md_src.empty(), "R1-12: model_downloader.cpp resolvable for the pins");
        // 261203_0001 M1-09 A-3/A-7: the pre-transfer probe stays ungated and
        // decision-only. The final fresh read, damage gate, conflict re-check,
        // merge, and publication all live in ONE transaction after transfer.
        if (!md_src.empty()) {
            size_t gate_calls = 0;
            for (size_t p = md_src.find("!ShouldPersistRegistryMerge(");
                 p != std::string::npos;
                 p = md_src.find("!ShouldPersistRegistryMerge(", p + 1)) {
                ++gate_calls;
            }
            TEST_CHECK(gate_calls == 2,
                       "R1-12/M1-09 A-7: the gate guards BOTH the decision-only "
                       "pre-flight probe and the in-transaction fresh write");
            const size_t preflight_read = md_src.find(
                "const auto preflight = engine_host_registry::LoadDefaultRegistry();");
            const size_t pre_gate = md_src.find(
                "if (!ShouldPersistRegistryMerge(preflight.status))", preflight_read);
            const size_t transfer = md_src.find("if (!verified_in_place) {", pre_gate);
            const size_t txn = md_src.find(
                "engine_host_registry::UpdateRegistryTransaction(", transfer);
            const size_t post_gate = md_src.find("!ShouldPersistRegistryMerge(status)",
                                                 txn);
            const size_t missing_schema = md_src.find(
                "reg.schema_version = engine_host_registry::kRegistrySchemaVersion;",
                post_gate);
            const size_t merge_at = md_src.find("merged = MergeBundledEntry(reg)",
                                                missing_schema);
            const size_t conflict_abort = md_src.find(
                "return engine_host_registry::MergeVerdict::Abort;", merge_at);
            const size_t txn_write = md_src.find(
                "return engine_host_registry::MergeVerdict::Write;", merge_at);
            const size_t outcome_gate = md_src.find(
                "if (write_out != engine_host_registry::WriteOutcome::Ok)",
                txn_write);
            const size_t artifacts = md_src.find("InstallBundledArtifacts(final_path);",
                                                 outcome_gate);
            TEST_CHECK(pre_gate != std::string::npos &&
                           preflight_read != std::string::npos &&
                           transfer != std::string::npos && txn != std::string::npos &&
                           post_gate != std::string::npos &&
                           missing_schema != std::string::npos && merge_at != std::string::npos &&
                           conflict_abort != std::string::npos &&
                           txn_write != std::string::npos &&
                           outcome_gate != std::string::npos && artifacts != std::string::npos &&
                           preflight_read < pre_gate && pre_gate < transfer &&
                           transfer < txn && txn < post_gate &&
                           post_gate < missing_schema && missing_schema < merge_at &&
                           merge_at < conflict_abort && conflict_abort < txn_write &&
                           txn_write < outcome_gate && outcome_gate < artifacts,
                       "R1-12/M1-09 A-7: downloader keeps the probe outside the transfer, "
                       "then in one transaction checks fresh damage, seeds Missing "
                       "schema, rechecks conflict, merges/writes, and checks the "
                       "outcome before installing sidecars");
            TEST_CHECK(md_src.find("WriteRegistryAtomically(") == std::string::npos &&
                           md_src.find("HasBundledIdConflict(preflight.registry)") !=
                               std::string::npos,
                       "R1-12/M1-09 A-7: downloader has no ungated final write; the "
                       "pre-transfer conflict check remains decision-only");
            TEST_CHECK(md_src.find("if (registry_refused)") != std::string::npos &&
                           md_src.find("if (conflict_seen)") != std::string::npos &&
                           md_src.find("if (write_out != engine_host_registry::WriteOutcome::Ok)") !=
                               std::string::npos,
                       "R1-12/M1-09 A-7: callback abort reasons and non-Ok write outcomes "
                       "retain distinct fail-closed downloader verdicts");

            // 261203_0001 MT3 phase 2 (U3-downloader): the early-Ok path is
            // gone — a store already holding the canonical file skips ONLY
            // the transfer and still runs the registry merge (the N2 gap is
            // closed by the fall-through; no re-download of a valid MT3).
            // 261203_0001 bugfix round 1 (M1-05): the present path no longer
            // trusts filename existence either — it verifies the existing
            // bytes against the pin/size and, on mismatch, falls through INTO
            // the transfer so the re-download REPLACES the suspect file.
            TEST_CHECK(md_src.find("is_regular_file(final_path, ec)") != std::string::npos,
                       "R1-24 (N2)/261203_0001: the already-present gate still short-circuits "
                       "the transfer");
            TEST_CHECK(md_src.find("VerifyExistingModelFile(final_path, kModelSha256Pin, "
                                   "kModelExpectedBytes)") != std::string::npos &&
                           md_src.find("verified_in_place") != std::string::npos,
                       "M1-05/261203_0001: the present path verifies existing bytes and gates the "
                       "transfer on the verdict (verified_in_place)");
            const size_t present_gate = md_src.find("is_regular_file(final_path, ec)");
            TEST_CHECK(present_gate != std::string::npos && present_gate < txn &&
                           txn < artifacts,
                       "R1-24 (N2)/M1-09 A-7: the present-file gate precedes the "
                       "post-transfer transaction and the transaction precedes "
                       "sidecar installation, so both verified paths converge");
            TEST_CHECK(md_src.find("InstallBundledArtifacts(final_path)") != std::string::npos &&
                           md_src.find("if (placed_here)") == std::string::npos,
                       "M1-13/261203_0001: marker + license are installed for BOTH paths "
                       "(no placed_here gate remains)");

            // R1-24 (N4): the cancel entry check precedes any I/O.
            const size_t cancel_at =
                md_src.find("if (cancel.load(std::memory_order_relaxed)) return FetchOutcome::Cancelled;");
            const size_t mkdir_at = md_src.find("std::filesystem::create_directories(dir, ec)");
            TEST_CHECK(cancel_at != std::string::npos && mkdir_at != std::string::npos &&
                           cancel_at < mkdir_at,
                       "R1-24 (N4): an already-requested cancel returns before any store I/O");
            TEST_CHECK(md_src.find("30 s receive timeout") != std::string::npos,
                       "R1-24 (N4): the real cancel bound (one blocked read bounded by the 30 s "
                       "receive timeout) is documented truthfully");
        }

        const std::string main_src = read_source(L"src\\main.cpp");
        TEST_CHECK(!main_src.empty(), "R1-24: main.cpp resolvable for the offer-gate pin");
        // 270101 WAVE-D Phase 3: the helper moved to src/app_controller.cpp.
        const std::string ctrl_src = read_source(L"src\\app_controller.cpp");
        if (!main_src.empty()) {
            const size_t gate_at = ctrl_src.find("const bool store_dir_resolvable =");
            const size_t offer_at = ctrl_src.find("OfferModelDownload(nullptr)");
            TEST_CHECK(gate_at != std::string::npos && offer_at != std::string::npos &&
                           gate_at < offer_at,
                       "R1-24 (N3): the offer is gated on a resolvable store dir before the "
                       "dialog can show its [Download] button");
            TEST_CHECK(ctrl_src.find("DefaultModelsDir().empty()") != std::string::npos,
                       "R1-24 (N3): the gate reads DefaultModelsDir(), the same seam the "
                       "downloader fails on");
        }
    }

    // ---- R1-24 (N4) behavioural: an already-cancelled fetch is a no-op ----
    {
        // Worst case if the entry check is ever removed: DownloadUpdate's own
        // first line still returns Cancelled, so this can never start a transfer.
        std::atomic<bool> cancelled{true};
        const md::FetchOutcome out = md::FetchAndInstallModel({}, cancelled, {});
        TEST_CHECK(out == md::FetchOutcome::Cancelled,
                   "R1-24 (N4): an already-cancelled fetch returns Cancelled without a transfer");
    }

    // ---- R1-13: a malformed config is preserved as config.json.bak --------
    {
        const std::filesystem::path malformed_path = root / L"malformed" / L"config.json";
        std::filesystem::create_directories(malformed_path.parent_path(), ec);
        const std::string malformed =
            "{\n  \"ui_language\": \"Korean\",\n  \"engine_type\": ";
        const std::filesystem::path bak = malformed_path.string() + ".bak";
        TEST_CHECK(write_bytes(malformed_path, malformed), "R1-13: malformed fixture written");

        emebalachat::AppConfig cfg;
        TEST_CHECK(!cfg.LoadFromFile(malformed_path),
                   "R1-13: a hand-malformed config fails to load (defaults retained)");
        TEST_CHECK(cfg.ui_language == "auto",
                   "R1-13: on the failed load every field is still at its default");
        TEST_CHECK(std::filesystem::exists(bak),
                   "R1-13: the original was copied to config.json.bak at load time");
        TEST_CHECK(read_bytes(bak) == malformed,
                   "R1-13: the .bak holds the user's exact bytes");
        TEST_CHECK(read_bytes(malformed_path) == malformed,
                   "R1-13: the malformed config.json is untouched by the load");

        // The exit save (and every other save) then replaces the live file; the
        // rescue copy must survive that unchanged.
        TEST_CHECK(cfg.SaveToFile(malformed_path),
                   "R1-13: the exit-save shape rewrites the live config");
        const std::string rewritten = read_bytes(malformed_path);
        TEST_CHECK(!rewritten.empty() && rewritten != malformed,
                   "R1-13: the live config.json is a healthy document again");
        TEST_CHECK(read_bytes(bak) == malformed,
                   "R1-13: the .bak is NOT overwritten by the save");

        // A second malformation must not clobber the first rescue copy.
        const std::string malformed2 = "{ \"target_language\": ";
        TEST_CHECK(write_bytes(malformed_path, malformed2), "R1-13: second malformed fixture");
        emebalachat::AppConfig cfg2;
        TEST_CHECK(!cfg2.LoadFromFile(malformed_path),
                   "R1-13: the second malformation also fails to load");
        TEST_CHECK(read_bytes(bak) == malformed,
                   "R1-13: an existing .bak is never overwritten (first rescue copy kept)");
    }

    // ---- R1-13: healthy configs never grow a .bak (zero noise) ------------
    {
        const std::filesystem::path healthy_dir = root / L"healthy";
        const std::filesystem::path healthy_path = healthy_dir / L"config.json";
        std::filesystem::create_directories(healthy_dir, ec);
        emebalachat::AppConfig writer;
        writer.SetUiLanguage("Korean");
        TEST_CHECK(writer.SaveToFile(healthy_path), "R1-13: healthy fixture written");
        const std::string before = read_bytes(healthy_path);
        const std::filesystem::path bak = healthy_path.string() + ".bak";

        emebalachat::AppConfig reader;
        TEST_CHECK(reader.LoadFromFile(healthy_path),
                   "R1-13: the healthy config loads");
        TEST_CHECK(reader.SaveToFile(healthy_path), "R1-13: the healthy round-trip saves");
        TEST_CHECK(!std::filesystem::exists(bak),
                   "R1-13: a healthy round-trip writes NO .bak (zero noise)");
        TEST_CHECK(read_bytes(healthy_path) == before,
                   "R1-13: the healthy round-trip is byte-stable (no spurious rewrite)");
    }

    std::filesystem::remove_all(root, ec);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] R1-12/R1-13/R1-24 data-preservation gates passed." << std::endl;
    } else {
        std::cout << "[FAIL] R1-12/R1-13/R1-24 data-preservation gates: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}


// ---- v0.10.5 (261104_0001): VersionNewer numeric compare -------------------
// Backend P2-1 replaced the lexicographic bundled > installed compare with a
// numeric major.minor.patch(.build) segment compare. The pre-fix compare
// mis-ordered every mixed-width pair ("0.10.5" > "0.9.9" was FALSE, so the
// 0.10.10 component upgrade would have been refused). These pins exercise the
// semantics through the exported decision seams (the same surfaces the
// installer/repair flow calls).
void TestV0105VersionNewerPins() {
    std::cout << "[RUN] Testing v0.10.5 VersionNewer numeric compare pins..." << std::endl;
    const int failures_before = g_failed_count;
    namespace ehc = emebalachat::engine_host_components;
    using R = ehc::ReplaceDecision;

    // Mixed-width numeric order (the P2-1 fix): bundled 0.10.5 vs installed
    // 0.9.9 must REPLACE (lexicographic "0.10.5" < "0.9.9" would have kept).
    const ehc::BundleComponent bundle_0105{"0.10.5", 2};
    const auto inst_099 = ehc::ParseComponentsJson(
        "{\"schema_version\":1,\"components\":{\"orchestrator\":{\"version\":\"0.9.9\",\"abi_version\":2}}}");
    TEST_CHECK(inst_099.status == ehc::LoadStatus::Ok, "v0.10.5 pin: 0.9.9 fixture parses");
    TEST_CHECK(ehc::NeedsOrchestratorReplace(inst_099.file, bundle_0105) == R::Replace,
               "P2-1: bundled 0.10.5 vs installed 0.9.9 -> Replace (numeric, not lexicographic)");

    // Same-width build bump: 0.10.10 > 0.10.9 must REPLACE.
    const ehc::BundleComponent bundle_01010{"0.10.10", 2};
    const auto inst_0109 = ehc::ParseComponentsJson(
        "{\"schema_version\":1,\"components\":{\"orchestrator\":{\"version\":\"0.10.9\",\"abi_version\":2}}}");
    TEST_CHECK(inst_0109.status == ehc::LoadStatus::Ok, "v0.10.5 pin: 0.10.9 fixture parses");
    TEST_CHECK(ehc::NeedsOrchestratorReplace(inst_0109.file, bundle_01010) == R::Replace,
               "P2-1: bundled 0.10.10 vs installed 0.10.9 -> Replace (build segment compares)");

    // Downgrade + equality keep the historical answers.
    const ehc::BundleComponent bundle_0104{"0.10.4", 2};
    const auto inst_0105 = ehc::ParseComponentsJson(
        "{\"schema_version\":1,\"components\":{\"orchestrator\":{\"version\":\"0.10.5\",\"abi_version\":2}}}");
    TEST_CHECK(ehc::NeedsOrchestratorReplace(inst_0105.file, bundle_0104) == R::Keep,
               "P2-1: bundled 0.10.4 vs installed 0.10.5 -> Keep (downgrade)");
    TEST_CHECK(ehc::NeedsOrchestratorReplace(inst_0105.file, bundle_0105) == R::Keep,
               "P2-1: identical versions -> Keep");

    // The generic component seam agrees (ggml-translate worker family).
    TEST_CHECK(ehc::NeedsComponentReplace(inst_099.file, "ggml-translate",
                                          ehc::BundleComponent{"0.10.5", 1}) == R::Replace,
               "P2-1: NeedsComponentReplace agrees on the mixed-width pair");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] v0.10.5 VersionNewer numeric compare pins passed." << std::endl;
    } else {
        std::cout << "[FAIL] v0.10.5 VersionNewer numeric compare pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
