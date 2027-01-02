// ---------------------------------------------------------------------------
// 270101_netsec_tests.inc — 270101 W1R-SEC-06 / SEC-07 / SEC-08 / SEC-13
// plus the telemetry worker dailyWriteCounts Map bound (wave1-readiness).
//
// Pure/headless: no network, no window, no live transport. The DPAPI leg
// runs against the real per-user scope (same as the REQ-045 suite) but
// touches no files. Wiring (integrator): #include this file in the .inc
// cluster and call netsec_tests::RunNetSecSuite() at the end of main()'s
// sequence — this file does NOT edit run_tests.cpp itself.
// ---------------------------------------------------------------------------

#include "explain_coordinator.hpp"    // ContainsSecretShape (SEC-08 seam)
#include "openai_compatible_client.hpp" // validator, allowlist, DPAPI pair

#include <windows.h>  // win32 base first
#include <wincrypt.h> // REQ-045 pattern: DPAPI CryptProtectData / UI_FORBIDDEN

#include <fstream>
#include <iostream>
#include <string>
#include <string_view>

#pragma comment(lib, "crypt32.lib")

namespace netsec_tests {

std::string LoadNetSecSource(const wchar_t* relative_path) {
    std::string source;
    if (!ReadRepoSrc(relative_path, source)) return std::string{};
    return source;
}

// ---- 270101 W1R-SEC-06: strict HTTP header-value validator ---------------
void TestNetSecHeaderValidator() {
    std::cout << "[RUN] Testing 270101 W1R-SEC-06 header-value validator..."
              << std::endl;
    const int failures_before = g_failed_count;

    // Accept: printable ASCII 0x21..0x7E only.
    TEST_CHECK(emebalachat::IsSafeHttpHeaderValue("sk-abcDEF1234567890"),
               "270101 W1R-SEC-06: an ordinary ASCII key passes");
    TEST_CHECK(emebalachat::IsSafeHttpHeaderValue(""),
               "270101 W1R-SEC-06: the empty value is vacuously safe "
               "(call sites only validate non-empty values)");
    for (unsigned int value = 0x21u; value <= 0x7Eu; ++value) {
        const std::string value_str(1, static_cast<char>(value));
        TEST_CHECK(emebalachat::IsSafeHttpHeaderValue(value_str),
                   "270101 W1R-SEC-06: every printable ASCII byte passes");
    }

    // Reject: CR/LF (the injection vector), other controls, SP, DEL, non-ASCII.
    const std::string crlf_cases[] = {
        "a\rb", "a\nb", "a\r\nb", "\r\nX-Injected: 1", "key\r\nHost: evil",
    };
    for (const std::string& value : crlf_cases) {
        TEST_CHECK(!emebalachat::IsSafeHttpHeaderValue(value),
                   "270101 W1R-SEC-06: CR/LF in a header value is refused");
    }
    for (unsigned int value = 0u; value <= 0x20u; ++value) {
        const std::string value_str(1, static_cast<char>(value));
        TEST_CHECK(!emebalachat::IsSafeHttpHeaderValue(value_str),
                   "270101 W1R-SEC-06: every NUL..SP control byte is refused");
    }
    const unsigned char rejected_high[] = {0x7Fu, 0x80u, 0xC3u, 0xFFu};
    for (const unsigned char value : rejected_high) {
        const std::string value_str(1, static_cast<char>(value));
        TEST_CHECK(!emebalachat::IsSafeHttpHeaderValue(value_str),
                   "270101 W1R-SEC-06: DEL and non-ASCII bytes are refused");
    }
    const std::string embedded_nul("ab\0cd", 5);
    TEST_CHECK(!emebalachat::IsSafeHttpHeaderValue(embedded_nul),
               "270101 W1R-SEC-06: an embedded NUL is refused (length-aware)");
    TEST_CHECK(!emebalachat::IsSafeHttpHeaderValue("caf\xC3\xA9"),
               "270101 W1R-SEC-06: a UTF-8 sequence is refused");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 W1R-SEC-06 header-value validator completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 270101 W1R-SEC-06 header-value validator: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// ---- 270101 W1R-SEC-07 (+ SEC-06 URL rule): plaintext allowlist ----------
void TestNetSecPlaintextAllowlist() {
    std::cout << "[RUN] Testing 270101 W1R-SEC-07 plaintext allowlist..."
              << std::endl;
    const int failures_before = g_failed_count;

    // 127.0.0.0/8, ::1, localhost and the v4-mapped loopback stay allowed.
    TEST_CHECK(emebalachat::IsLoopbackOrLinkLocal("127.0.0.1:8080"),
               "270101 W1R-SEC-07: 127.0.0.1 stays allowed for plaintext http");
    TEST_CHECK(emebalachat::IsLoopbackOrLinkLocal("http://127.7.8.9:11434/v1"),
               "270101 W1R-SEC-07: the rest of 127.0.0.0/8 stays allowed");
    TEST_CHECK(emebalachat::IsLoopbackOrLinkLocal("localhost:11434"),
               "270101 W1R-SEC-07: localhost stays allowed");
    TEST_CHECK(emebalachat::IsLoopbackOrLinkLocal("http://[::1]:11434/v1"),
               "270101 W1R-SEC-07: ::1 stays allowed");
    TEST_CHECK(emebalachat::IsLoopbackOrLinkLocal("http://[::ffff:127.0.0.1]:8080/v1"),
               "270101 W1R-SEC-07: v4-mapped 127.0.0.1 stays allowed");

    // 270101 W1R-SEC-07: link-local (incl. cloud IMDS) is refused everywhere.
    TEST_CHECK(!emebalachat::IsLoopbackOrLinkLocal("169.254.169.254"),
               "270101 W1R-SEC-07: bare 169.254.169.254 (cloud IMDS) is refused");
    TEST_CHECK(!emebalachat::IsLoopbackOrLinkLocal("169.254.10.20:8080"),
               "270101 W1R-SEC-07: a stored 169.254.x.x origin is refused");
    TEST_CHECK(!emebalachat::IsLoopbackOrLinkLocal("http://169.254.169.254/latest"),
               "270101 W1R-SEC-07: an IMDS base URL is refused");
    TEST_CHECK(!emebalachat::IsLoopbackOrLinkLocal("http://[fe80::1]:8080/v1"),
               "270101 W1R-SEC-07: fe80::1 is refused");
    TEST_CHECK(!emebalachat::IsLoopbackOrLinkLocal("[fe80::1%12]:8080"),
               "270101 W1R-SEC-07: a zone-scoped fe80 address is refused");
    TEST_CHECK(!emebalachat::IsLoopbackOrLinkLocal("http://[::ffff:169.254.1.1]:8080/v1"),
               "270101 W1R-SEC-07: v4-mapped 169.254.x.x is refused");

    // The settings-row reason token follows the same predicate.
    TEST_CHECK(std::string(emebalachat::OpenAiHttpConsentRefusalReason(
                           "http://169.254.169.254/latest")) !=
                       std::string(),
               "270101 W1R-SEC-07: the refusal token names the IMDS origin");
    TEST_CHECK(emebalachat::OpenAiHttpConsentRefusalReason("http://127.0.0.1:8080/v1")[0] ==
                   '\0',
               "270101 W1R-SEC-07: loopback still carries no refusal token");

    // 270101 W1R-SEC-06: DecomposeBaseUrl refuses control bytes in host/path.
    std::wstring host;
    std::wstring prefix;
    unsigned short port = 0;
    bool https = false;
    TEST_CHECK(emebalachat::DecomposeBaseUrl("http://127.0.0.1:8080/v1", host, port,
                                             https, prefix) &&
                   host == L"127.0.0.1" && port == 8080 && !https &&
                   prefix == L"/v1",
               "270101 W1R-SEC-06 control: a clean base still decomposes");
    TEST_CHECK(!emebalachat::DecomposeBaseUrl("http://exa mple:8080/v1", host, port,
                                              https, prefix),
               "270101 W1R-SEC-06: a space in the host is refused");
    TEST_CHECK(!emebalachat::DecomposeBaseUrl("http://ho\rst/v1", host, port, https,
                                              prefix),
               "270101 W1R-SEC-06: a CR in the host is refused");
    TEST_CHECK(!emebalachat::DecomposeBaseUrl("http://host/v\r\nX", host, port, https,
                                              prefix),
               "270101 W1R-SEC-06: CRLF in the path is refused");
    TEST_CHECK(!emebalachat::DecomposeBaseUrl("http://host/a\x01", host, port, https,
                                              prefix),
               "270101 W1R-SEC-06: a control byte in the path is refused");
    TEST_CHECK(emebalachat::DecomposeBaseUrl("http://host/\xC3\xA9", host, port, https,
                                             prefix) &&
                   host == L"host",
               "270101 W1R-SEC-06: a non-ASCII path byte stays allowed "
               "(URL grammar, not header grammar)");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 W1R-SEC-07 plaintext allowlist completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 270101 W1R-SEC-07 plaintext allowlist: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// ---- 270101 W1R-R-03: plaintext-http NAME resolution gate ----------------
void TestNetSecLocalhostResolutionGate() {
    std::cout << "[RUN] Testing 270101 W1R-R-03 localhost resolution gate..."
              << std::endl;
    const int failures_before = g_failed_count;

    using emebalachat::AllAddressesLoopbackFromPairs;
    using emebalachat::OpenAiPlaintextConsentVerdict;

    // Verdict semantics: "" = plaintext http may leave for this origin.
    // NAME origins are resolved FOR REAL at decision time (hosts-file lookup,
    // no AI_ADDRCONFIG) — localhost must come back loopback-only to pass.
    TEST_CHECK(std::string(OpenAiPlaintextConsentVerdict("localhost:11434")).empty(),
               "270101 W1R-R-03: localhost resolving to loopback is allowed");
    TEST_CHECK(std::string(OpenAiPlaintextConsentVerdict("LOCALHOST:8000")).empty(),
               "270101 W1R-R-03: a case variant of localhost still resolves loopback-only");
    TEST_CHECK(std::string(OpenAiPlaintextConsentVerdict("http://localhost:11434/v1")).empty(),
               "270101 W1R-R-03: a full localhost base URL resolves loopback-only");

    // Numeric literals keep the pure checks — no resolution is attempted.
    TEST_CHECK(std::string(OpenAiPlaintextConsentVerdict("127.0.0.1:8080")).empty() &&
                   std::string(OpenAiPlaintextConsentVerdict("http://127.7.8.9:11434/v1"))
                       .empty() &&
                   std::string(OpenAiPlaintextConsentVerdict("http://[::1]:11434/v1")).empty(),
               "270101 W1R-R-03: numeric loopback origins stay allowed without a lookup");

    // Layer-1 refusals keep the original token (no lookup is attempted).
    TEST_CHECK(std::string(OpenAiPlaintextConsentVerdict("169.254.169.254")) ==
                       std::string("not-loopback-or-link-local"),
               "270101 W1R-R-03: bare IMDS still refuses with the class token");
    TEST_CHECK(std::string(OpenAiPlaintextConsentVerdict("http://169.254.169.254/latest")) ==
                       std::string("not-loopback-or-link-local"),
               "270101 W1R-R-03: an IMDS base URL still refuses with the class token");
    TEST_CHECK(std::string(OpenAiPlaintextConsentVerdict("192.168.1.5:8080")) ==
                       std::string("not-loopback-or-link-local"),
               "270101 W1R-R-03: a LAN origin still refuses with the class token");
    TEST_CHECK(std::string(OpenAiPlaintextConsentVerdict("")) ==
                       std::string("not-loopback-or-link-local"),
               "270101 W1R-R-03: an empty origin refuses (fail closed)");

    // Injected addrinfo vectors through the FromPairs seam (the unit TU cannot
    // include <winsock2.h>, so the chain is built inside the owning .cpp from
    // these (family, address-bytes) pairs and handed to the production
    // AllAddressesLoopback). Family values are the fixed Windows constants
    // (ws2def.h: AF_INET=2, AF_INET6=23).
    constexpr int kAfInet = 2;
    constexpr int kAfInet6 = 23;
    const unsigned char addr_loop4[16] = {127, 0, 0, 1};
    const unsigned char addr_imds[16] = {169, 254, 169, 254};
    const unsigned char addr_lan[16] = {192, 168, 1, 5};
    unsigned char addr_v6loop[16] = {};
    addr_v6loop[15] = 1; // ::1
    unsigned char addr_v6ll[16] = {};
    addr_v6ll[0] = 0xFE;
    addr_v6ll[1] = 0x80;
    addr_v6ll[15] = 1; // fe80::1
    unsigned char addr_v6_mapped_loop[16] = {};
    addr_v6_mapped_loop[10] = 0xFF;
    addr_v6_mapped_loop[11] = 0xFF;
    addr_v6_mapped_loop[12] = 127; // ::ffff:127.0.0.1
    unsigned char addr_v6_mapped_imds[16] = {};
    addr_v6_mapped_imds[10] = 0xFF;
    addr_v6_mapped_imds[11] = 0xFF;
    addr_v6_mapped_imds[12] = 169;
    addr_v6_mapped_imds[13] = 254;
    addr_v6_mapped_imds[14] = 169;
    addr_v6_mapped_imds[15] = 254; // ::ffff:169.254.169.254

    TEST_CHECK(AllAddressesLoopbackFromPairs(&kAfInet, addr_loop4, 1),
               "270101 W1R-R-03: a 127.0.0.1 vector classifies loopback");
    TEST_CHECK(AllAddressesLoopbackFromPairs(&kAfInet6, addr_v6loop, 1),
               "270101 W1R-R-03: a ::1 vector classifies loopback");
    TEST_CHECK(AllAddressesLoopbackFromPairs(&kAfInet6, addr_v6_mapped_loop, 1),
               "270101 W1R-R-03: ::ffff:127.0.0.1 classifies loopback (embedded 127/8)");
    TEST_CHECK(!AllAddressesLoopbackFromPairs(&kAfInet, addr_imds, 1),
               "270101 W1R-R-03: a 169.254.169.254 vector (cloud IMDS) is refused");
    TEST_CHECK(!AllAddressesLoopbackFromPairs(&kAfInet, addr_lan, 1),
               "270101 W1R-R-03: a 192.168.1.5 vector is refused");
    TEST_CHECK(!AllAddressesLoopbackFromPairs(&kAfInet6, addr_v6ll, 1),
               "270101 W1R-R-03: a fe80::1 vector is refused");
    TEST_CHECK(!AllAddressesLoopbackFromPairs(&kAfInet6, addr_v6_mapped_imds, 1),
               "270101 W1R-R-03: ::ffff:169.254.169.254 (v4-mapped IMDS) is refused");

    // EVERY address must be loopback: one bad entry fails the whole chain.
    const int mixed_families[2] = {kAfInet, kAfInet};
    unsigned char mixed_bytes[32] = {};
    mixed_bytes[0] = 127;
    mixed_bytes[3] = 1;              // slot 0: 127.0.0.1
    mixed_bytes[16] = 192;           // slot 1: 192.168.1.5
    mixed_bytes[17] = 168;
    mixed_bytes[18] = 1;
    mixed_bytes[19] = 5;
    TEST_CHECK(!AllAddressesLoopbackFromPairs(mixed_families, mixed_bytes, 2),
               "270101 W1R-R-03: a mixed loopback+LAN chain is refused (ANY non-loopback)");
    const int all_loop_families[2] = {kAfInet, kAfInet6};
    unsigned char all_loop_bytes[32] = {};
    all_loop_bytes[0] = 127;
    all_loop_bytes[3] = 1;
    all_loop_bytes[16 + 15] = 1;
    TEST_CHECK(AllAddressesLoopbackFromPairs(all_loop_families, all_loop_bytes, 2),
               "270101 W1R-R-03: an all-loopback v4+v6 chain is allowed");

    // Fail-closed shapes: unknown family, empty count, null inputs.
    const int kAfUnknown = 17;
    TEST_CHECK(!AllAddressesLoopbackFromPairs(&kAfUnknown, addr_loop4, 1),
               "270101 W1R-R-03: an unexpected address family is refused");
    TEST_CHECK(!AllAddressesLoopbackFromPairs(&kAfInet, addr_loop4, 0),
               "270101 W1R-R-03: an empty chain is refused");
    TEST_CHECK(!AllAddressesLoopbackFromPairs(nullptr, addr_loop4, 1) &&
                   !AllAddressesLoopbackFromPairs(&kAfInet, nullptr, 1),
               "270101 W1R-R-03: null seam inputs are refused");

    // Structure pins: the resolution call shape and the three enforcement sites.
    const std::string openai_cpp =
        LoadNetSecSource(L"src\\openai_compatible_client.cpp");
    const std::string openai_hpp =
        LoadNetSecSource(L"src\\openai_compatible_client.hpp");
    TEST_CHECK(!openai_cpp.empty() && !openai_hpp.empty(),
               "270101 W1R-R-03: both client sources resolve for the pins");
    TEST_CHECK(openai_cpp.find("::GetAddrInfoW(") != std::string::npos &&
                   openai_cpp.find("::FreeAddrInfoW(") != std::string::npos &&
                   openai_cpp.find("AI_NUMERICSERV") != std::string::npos,
               "270101 W1R-R-03: the gate resolves with GetAddrInfoW/AI_NUMERICSERV "
               "and frees the list");
    TEST_CHECK(openai_cpp.find("AI_ADDRCONFIG") == std::string::npos,
               "270101 W1R-R-03: no AI_ADDRCONFIG — localhost must resolve even offline");
    const auto count_of = [](const std::string& hay, const std::string& needle) {
        std::size_t n = 0;
        std::size_t pos = 0;
        while ((pos = hay.find(needle, pos)) != std::string::npos) {
            ++n;
            pos += needle.size();
        }
        return n;
    };
    TEST_CHECK(count_of(openai_cpp, "OpenAiPlaintextConsentVerdict(cfg.base_url)") == 3,
               "270101 W1R-R-03: all three request gates route through the one verdict");
    TEST_CHECK(openai_hpp.find("const char* OpenAiPlaintextConsentVerdict("
                               "std::string_view origin);") != std::string::npos &&
                   openai_hpp.find("bool AllAddressesLoopback(const ::addrinfoW* list);") !=
                       std::string::npos,
               "270101 W1R-R-03: the verdict and classifier are declared in the header");
    TEST_CHECK(openai_hpp.find("struct addrinfoW;") != std::string::npos &&
                   openai_hpp.find("#include <windows.h>") == std::string::npos &&
                   openai_hpp.find("#include <winsock") == std::string::npos,
               "270101 W1R-R-03: the header stays Win32-free (forward declaration only)");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 W1R-R-03 localhost resolution gate completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 270101 W1R-R-03 localhost resolution gate: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// ---- 270101 W1R-SEC-08: lowercase / split secret shapes ------------------
void TestNetSecSecretScanCase() {
    std::cout << "[RUN] Testing 270101 W1R-SEC-08 secret-scan case coverage..."
              << std::endl;
    const int failures_before = g_failed_count;

    using emebalachat::ContainsSecretShape;

    // Lowercase shapes: the raw pass enters on L'a' too (pre-fix dead code).
    const std::wstring aiza_lower = L"aiza" + std::wstring(20, L'9');
    TEST_CHECK(ContainsSecretShape(aiza_lower),
               "270101 W1R-SEC-08: a lowercase aiza... shape is detected");
    const std::wstring akia_lower = L"akia" + std::wstring(16, L'7');
    TEST_CHECK(ContainsSecretShape(akia_lower),
               "270101 W1R-SEC-08: a lowercase akia... shape is detected");

    // Split shapes: the normalized pass strips whitespace and lowercases
    // BEFORE scanning, so these only fire when the branch enters on L'a'.
    TEST_CHECK(ContainsSecretShape(L"AIza 01234567890123456789"),
               "270101 W1R-SEC-08: a whitespace-split AIza key is detected");
    TEST_CHECK(ContainsSecretShape(L"AKIA 0123456789abcdef"),
               "270101 W1R-SEC-08: a whitespace-split AKIA key is detected");
    TEST_CHECK(ContainsSecretShape(L"a i z a 01234567890123456789"),
               "270101 W1R-SEC-08: a fully-split lowercase aiza shape is detected");

    // Negatives: too-short runs and prose stay undetected.
    TEST_CHECK(!ContainsSecretShape(L"aiza123"),
               "270101 W1R-SEC-08: an aiza shape with a short run stays negative");
    TEST_CHECK(!ContainsSecretShape(L"akia9"),
               "270101 W1R-SEC-08: an akia shape with a short run stays negative");
    TEST_CHECK(!ContainsSecretShape(L"this prose mentions aiza but nothing follows"),
               "270101 W1R-SEC-08: prose around a short aiza token stays negative");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 W1R-SEC-08 secret-scan case coverage completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 270101 W1R-SEC-08 secret-scan case coverage: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// ---- 270101 W1R-SEC-13: DPAPI entropy round-trip + legacy fallback -------
void TestNetSecDpapiEntropy() {
    std::cout << "[RUN] Testing 270101 W1R-SEC-13 DPAPI entropy round-trip..."
              << std::endl;
    const int failures_before = g_failed_count;

    // Round-trip through the entropy-based protect/unprotect pair.
    const std::string expected = "sk-netsec-roundtrip-0123456789";
    std::string writable(expected);
    std::string blob;
    TEST_CHECK(emebalachat::ProtectOpenAiApiKey(writable, blob) && !blob.empty(),
               "270101 W1R-SEC-13: the entropy protect produces a blob");
    // Protect scrubs `writable` in place (OF-01 contract) — never read it again.
    std::string recovered;
    TEST_CHECK(emebalachat::UnprotectOpenAiApiKey(blob, recovered) &&
                   recovered == expected,
               "270101 W1R-SEC-13: the entropy blob round-trips");
    if (!recovered.empty()) {
        SecureZeroMemory(recovered.data(), recovered.capacity());
    }
    SecureZeroMemory(writable.data(), writable.capacity());

    // Legacy nullptr-entropy blob: built here with the PRE-fix parameters
    // (NULL entropy, flags 0) straight through CryptProtectData, then
    // decrypted through UnprotectOpenAiApiKey's fallback attempt.
    std::string legacy_plain = "sk-netsec-legacy-9876543210";
    DATA_BLOB in{};
    in.pbData = reinterpret_cast<BYTE*>(&legacy_plain[0]);
    in.cbData = static_cast<DWORD>(legacy_plain.size());
    DATA_BLOB legacy_out{};
    const BOOL legacy_ok =
        ::CryptProtectData(&in, L"EmebalaChat OpenAI API Key", nullptr, nullptr,
                           nullptr, 0, &legacy_out);
    TEST_CHECK(legacy_ok != FALSE,
               "270101 W1R-SEC-13: the legacy fixture blob protects "
               "(NULL entropy, flags 0 — the pre-fix shape)");
    std::string legacy_b64;
    if (legacy_ok) {
        legacy_b64 = emebalachat::Base64EncodeBytes(legacy_out.pbData,
                                                    legacy_out.cbData);
        SecureZeroMemory(legacy_out.pbData, legacy_out.cbData);
        ::LocalFree(legacy_out.pbData);
    }
    std::string legacy_recovered;
    TEST_CHECK(!legacy_b64.empty() &&
                   emebalachat::UnprotectOpenAiApiKey(legacy_b64,
                                                      legacy_recovered) &&
                   legacy_recovered == legacy_plain,
               "270101 W1R-SEC-13: a legacy nullptr-entropy blob decrypts "
               "via the fallback (existing user configs keep working)");
    if (!legacy_recovered.empty()) {
        SecureZeroMemory(legacy_recovered.data(), legacy_recovered.capacity());
    }
    SecureZeroMemory(legacy_plain.data(), legacy_plain.capacity());

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 W1R-SEC-13 DPAPI entropy round-trip completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 270101 W1R-SEC-13 DPAPI entropy round-trip: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// ---- 270101 W1R source pins (enforcement sites + worker bound) -----------
void TestNetSecSourcePins() {
    std::cout << "[RUN] Testing 270101 W1R netsec source pins..." << std::endl;
    const int failures_before = g_failed_count;

    const std::string openai_cpp =
        LoadNetSecSource(L"src\\openai_compatible_client.cpp");
    const std::string openai_hpp =
        LoadNetSecSource(L"src\\openai_compatible_client.hpp");
    const std::string auth_cpp = LoadNetSecSource(L"src\\auth_client.cpp");
    const std::string explain_cpp = LoadNetSecSource(L"src\\explain_coordinator.cpp");
    const std::string worker_js = LoadNetSecSource(L"telemetry\\worker.js");
    TEST_CHECK(!openai_cpp.empty() && !openai_hpp.empty() && !auth_cpp.empty() &&
                   !explain_cpp.empty() && !worker_js.empty(),
               "270101 W1R: every remediated source resolves for the pins");

    // SEC-06: the three enforcement sites plus the shared validator.
    TEST_CHECK(openai_cpp.find("IsSafeHttpHeaderValue(auth_header)") !=
                       std::string::npos &&
                   openai_cpp.find("OPENAI/HttpRequest/009") != std::string::npos,
               "270101 W1R-SEC-06: HttpRequest validates the Authorization "
               "value fail-closed");
    TEST_CHECK(auth_cpp.find("IsSafeHttpHeaderValue(bearer_token)") !=
                       std::string::npos &&
                   auth_cpp.find("AUTH/Transport/008") != std::string::npos,
               "270101 W1R-SEC-06: the auth transport validates the bearer "
               "fail-closed");
    TEST_CHECK(openai_cpp.find("if (c <= 0x20u || c == 0x7Fu) return false;") !=
                       std::string::npos,
               "270101 W1R-SEC-06: DecomposeBaseUrl refuses control/DEL bytes "
               "in host and path");
    TEST_CHECK(openai_hpp.find(
                       "inline bool IsSafeHttpHeaderValue(std::string_view value)") !=
                       std::string::npos,
               "270101 W1R-SEC-06: the shared validator lives in the client header");

    // SEC-07: the link-local carve-outs are gone; loopback remains.
    TEST_CHECK(openai_hpp.find("169 && octets[1] == 254") == std::string::npos &&
                   openai_hpp.find("0xFE80u") == std::string::npos,
               "270101 W1R-SEC-07: 169.254/16 and fe80::/10 are no longer allowed");
    TEST_CHECK(openai_hpp.find("if (octets[0] == 127) return true") !=
                   std::string::npos,
               "270101 W1R-SEC-07: 127.0.0.0/8 remains allowed");

    // F-06: the auth handle accessor reads under the mutex and honors abort.
    TEST_CHECK(auth_cpp.find("std::lock_guard<std::mutex> lock(state_->mu);\n"
                             "        return state_->closed_by_abort ? nullptr : "
                             "state_->handle;") != std::string::npos,
               "270101 W1R-F-06: ScopedAuthRequest::get() reads the handle "
               "under state_->mu and returns nullptr after abort");

    // SEC-08: the AIza/AKIA branch enters on lowercase too.
    TEST_CHECK(explain_cpp.find("if (c == L'A' || c == L'a')") != std::string::npos,
               "270101 W1R-SEC-08: the AIza/AKIA branch enters on lowercase too");

    // SEC-13: entropy + UI forbidden, with a second (legacy) unprotect attempt.
    TEST_CHECK(openai_cpp.find("kOpenAiKeyDpapiEntropy") != std::string::npos &&
                   openai_cpp.find("CRYPTPROTECT_UI_FORBIDDEN") != std::string::npos,
               "270101 W1R-SEC-13: the OpenAI DPAPI pair uses entropy and "
               "CRYPTPROTECT_UI_FORBIDDEN");
    const std::size_t unprot_at =
        openai_cpp.find("bool UnprotectOpenAiApiKey(");
    const std::size_t unprot_end =
        (unprot_at == std::string::npos)
            ? std::string::npos
            : openai_cpp.find("\n}", unprot_at);
    TEST_CHECK(unprot_at != std::string::npos && unprot_end != std::string::npos &&
                   unprot_end > unprot_at,
               "270101 W1R-SEC-13: the Unprotect body resolves for the "
               "fallback pin");
    if (unprot_at != std::string::npos && unprot_end != std::string::npos &&
        unprot_end > unprot_at) {
        const std::string body =
            openai_cpp.substr(unprot_at, unprot_end - unprot_at);
        const std::size_t first_call = body.find("::CryptUnprotectData(");
        const std::size_t second_call =
            (first_call == std::string::npos)
                ? std::string::npos
                : body.find("::CryptUnprotectData(", first_call + 1);
        TEST_CHECK(first_call != std::string::npos &&
                       second_call != std::string::npos &&
                       body.find("CRYPTPROTECT_UI_FORBIDDEN") != std::string::npos,
                   "270101 W1R-SEC-13: Unprotect tries entropy first and "
                   "falls back to a second (legacy) attempt, UI forbidden");
    }

    // DRIFT-14: the worker comment names the value the response actually emits.
    TEST_CHECK(worker_js.find("token-binding-absent") == std::string::npos &&
                   worker_js.find("x-emebala-auth-warning: TELEMETRY_TOKEN-unbound") !=
                       std::string::npos,
               "270101 W1R-DRIFT-14: the worker comment names the emitted "
               "warning value");

    // readiness Map bound: per-write date eviction + hard cap + clear.
    TEST_CHECK(worker_js.find("DAILY_WRITE_COUNT_MAX_KEYS = 10000") !=
                       std::string::npos &&
                   worker_js.find("dailyWriteCounts.delete(") != std::string::npos &&
                   worker_js.find("dailyWriteCounts.clear();") != std::string::npos,
               "270101 W1R-Map-bound: the daily-write Map evicts stale dates "
               "and hard-caps with clear-on-overflow");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 W1R netsec source pins completed." << std::endl;
    } else {
        std::cout << "[FAIL] 270101 W1R netsec source pins: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

void RunNetSecSuite() {
    TestNetSecHeaderValidator();
    TestNetSecPlaintextAllowlist();
    TestNetSecLocalhostResolutionGate();
    TestNetSecSecretScanCase();
    TestNetSecDpapiEntropy();
    TestNetSecSourcePins();
}

} // namespace netsec_tests
