// 261231_P2 (Phase 2, updater / cloud transport): pins for FIX-032 (release
// digest pin map), FIX-033 (plaintext-http consent allowlist), FIX-036
// (Content-Length saturation), FIX-037 (HTTP-400 retry backoff), FIX-039
// (model-verify DIAG path removal) and FIX-040 (whitespace identity contract).
// Staged as an .inc next to the runner; entry point:
// Test261231Phase2Transport().
#include "model_verify_sample.hpp"  // 270102 E4-A: canonical Emebala_common header
#include "../src/openai_compatible_client.hpp"
#include "../src/update_checker.hpp"

#include <array>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace phase2_transport_test {

bool ReadSource(const std::wstring& relative, std::string& out) {
    const std::filesystem::path path = ResolveRepoFile(relative);
    if (path.empty()) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !out.empty();
}

std::size_t CountOf(const std::string& haystack, const std::string& needle) {
    std::size_t n = 0;
    for (std::size_t at = haystack.find(needle); at != std::string::npos;
         at = haystack.find(needle, at + needle.size())) {
        ++n;
    }
    return n;
}

// DPAPI-protects a fixture key and pins its integrity digest the way the
// settings dialog does on save (ProtectOpenAiApiKey scrubs its argument, so
// the digest is computed over a copy first).
bool ProtectFixtureKey(OpenAiConfig& cfg) {
    const std::string key_copy = "sk-test-key-0123456789abcdef";
    std::string key = key_copy;
    std::string protected_key;
    std::string digest;
    if (!OpenAiSha256Hex(key_copy, digest)) return false;
    if (!ProtectOpenAiApiKey(key, protected_key)) return false;
    cfg.api_key_dpapi = protected_key;
    cfg.api_key_sha256 = digest;
    return true;
}

} // namespace phase2_transport_test

void Test261231Phase2Transport() {
    std::cout << "[RUN] Testing 261231_P2 updater/transport fixes..." << std::endl;
    const int failures_before = g_failed_count;

    std::string update_h;
    std::string client_hpp;
    std::string client_cpp;
    std::string google_cpp;
    std::string verify_h;
    TEST_CHECK(phase2_transport_test::ReadSource(L"src\\update_checker.hpp", update_h) &&
                   phase2_transport_test::ReadSource(L"src\\openai_compatible_client.hpp", client_hpp) &&
                   phase2_transport_test::ReadSource(L"src\\openai_compatible_client.cpp", client_cpp) &&
                   phase2_transport_test::ReadSource(L"src\\google_translate.cpp", google_cpp) &&
                   phase2_transport_test::ReadSource(L"src\\model_verify_sample.hpp", verify_h),
               "261231_P2 transport: the five source files resolve for the pins");

    // ---- FIX-032: the compiled-in release digest pin map --------------------
    {
        const std::string digest_a(64, 'a');
        std::string digest_a_upper(64, 'A');
        const std::string digest_b(64, 'b');

        const std::span<const updatelogic::PinnedReleaseDigest> shipped(
            updatelogic::kPinnedReleaseDigests);
        const bool shipped_empty = shipped.empty();
        TEST_CHECK(shipped_empty,
                   "FIX-032: the compiled-in pin table ships EMPTY (zero behavior change)");
        TEST_CHECK(updatelogic::VerifyReleaseAgainstPinnedMap("v0.10.14", digest_a, shipped) ==
                       updatelogic::PinnedDigestVerdict::Unpinned,
                   "FIX-032: an empty table passes every release through (Unpinned)");

        const std::array<updatelogic::PinnedReleaseDigest, 2> table{{
            {"v0.10.14", digest_a},
            {"v0.11.0", digest_b},
        }};
        TEST_CHECK(updatelogic::VerifyReleaseAgainstPinnedMap("v0.11.0", digest_b, table) ==
                       updatelogic::PinnedDigestVerdict::Match,
                   "FIX-032: a pinned tag with the pinned digest matches");
        TEST_CHECK(updatelogic::VerifyReleaseAgainstPinnedMap("0.10.14", digest_a, table) ==
                       updatelogic::PinnedDigestVerdict::Match,
                   "FIX-032: a pin matches with or without the leading 'v'");
        TEST_CHECK(updatelogic::VerifyReleaseAgainstPinnedMap("V0.10.14", digest_a_upper, table) ==
                       updatelogic::PinnedDigestVerdict::Match,
                   "FIX-032: tag and digest compares are ASCII case-insensitive");
        TEST_CHECK(updatelogic::VerifyReleaseAgainstPinnedMap("v0.11.0", digest_a, table) ==
                       updatelogic::PinnedDigestVerdict::Mismatch,
                   "FIX-032: a pinned tag with another digest is a Mismatch (fail closed)");
        TEST_CHECK(updatelogic::VerifyReleaseAgainstPinnedMap("v0.11.0", "", table) ==
                       updatelogic::PinnedDigestVerdict::Mismatch,
                   "FIX-032: a pinned tag with NO advertised digest is a Mismatch (fail closed)");
        TEST_CHECK(updatelogic::VerifyReleaseAgainstPinnedMap("v0.12.0", digest_a, table) ==
                       updatelogic::PinnedDigestVerdict::Unpinned,
                   "FIX-032: a tag newer than the table has no pin and passes through (Unpinned)");
        TEST_CHECK(updatelogic::VerifyReleaseAgainstPinnedMap("", digest_a, table) ==
                       updatelogic::PinnedDigestVerdict::Unpinned,
                   "FIX-032: an empty tag can never match a pin (pass-through, ParseVersion rejects it earlier)");

        const std::array<updatelogic::PinnedReleaseDigest, 1> malformed_pin{
            {{"v0.11.0", "not-a-sha256"}}};
        TEST_CHECK(updatelogic::VerifyReleaseAgainstPinnedMap("v0.11.0", "not-a-sha256",
                                                              malformed_pin) ==
                       updatelogic::PinnedDigestVerdict::Mismatch,
                   "FIX-032: a malformed pin entry can never Match (fail closed)");
        const std::string short_digest = digest_b.substr(1);
        const std::array<updatelogic::PinnedReleaseDigest, 1> short_pin{{{"v0.11.0", short_digest}}};
        TEST_CHECK(updatelogic::VerifyReleaseAgainstPinnedMap("v0.11.0", short_digest, short_pin) ==
                       updatelogic::PinnedDigestVerdict::Mismatch,
                   "FIX-032: a 63-char pin entry is malformed (fail closed)");

        TEST_CHECK(update_h.find("VerifyReleaseAgainstPinnedMap(") != std::string::npos &&
                       update_h.find("info->tag, notes_digest, updatelogic::kPinnedReleaseDigests)") !=
                           std::string::npos &&
                       update_h.find("UPDATE/Check/003") != std::string::npos,
                   "FIX-032: CheckForUpdate withholds a release whose digest contradicts the pin");
        TEST_CHECK(update_h.find("std::array<PinnedReleaseDigest, 0> kPinnedReleaseDigests") !=
                       std::string::npos,
                   "FIX-032: the shipped pin table is a zero-entry compiled-in array");
        TEST_CHECK(update_h.find("WinVerifyTrust") != std::string::npos &&
                       update_h.find("WinVerifyTrust(") == std::string::npos,
                   "FIX-032: WinVerifyTrust stays the documented future upgrade (not called yet)");
    }

    // ---- FIX-033: the plaintext-http consent allowlist ----------------------
    {
        struct Row {
            const char* origin;
            bool expected;
        };
        const Row rows[] = {
            // Loopback: consented http stays reachable (270101 W1R-SEC-07
            // dropped the link-local carve-out: link-local is on-the-wire L2
            // traffic and 169.254.169.254 is cloud IMDS).
            {"127.0.0.1:8080", true},
            {"127.0.0.1:1", true},
            {"http://127.0.0.1:8080/v1", true},
            {"http://127.0.0.1:1/v1", true},
            {"http://127.7.8.9:11434/v1", true},
            {"localhost:11434", true},
            {"LOCALHOST:8000", true},
            {"http://localhost:11434/v1", true},
            {"[::1]:11434", true},
            {"http://[::1]:11434/v1", true},
            {"http://[::1]/v1", true},
            {"http://[::ffff:127.0.0.1]:8080/v1", true},
            // Link-local (169.254.0.0/16 incl. cloud IMDS, fe80::/10) and the
            // v4-mapped link-local form: REFUSED since 270101 W1R-SEC-07.
            {"169.254.10.20:8080", false},
            {"http://169.254.169.254/latest", false},
            {"http://[fe80::1]:8080/v1", false},
            {"[fe80::1%12]:8080", false},
            {"[::ffff:169.254.1.1]", false},
            // Everything else: refused (fail closed).
            {"192.168.1.5:8080", false},
            {"http://192.168.1.5:8080/v1", false},
            {"http://10.0.0.5:11434/v1", false},
            {"http://172.16.0.10:8080/v1", false},
            {"http://api.example.com:8080/v1", false},
            {"example.com:80", false},
            {"0.0.0.0:8080", false},
            {"http://0.0.0.0:8080/v1", false},
            {"[::]:8080", false},
            {"http://[::]:8080/v1", false},
            {"[2001:db8::1]:8080", false},
            {"http://[::ffff:192.168.1.5]:8080/v1", false},
            {"http://[::127.0.0.1]:8080/v1", false}, // deprecated v4-compatible: not ::1
            {"127.1:8080", false},                   // shorthand form: refused
            {"127.000.000.001:8080", false},         // octal-ambiguous form: refused
            {"::1", false},                          // unbracketed literal: not an origin
            {"", false},
            {"http://", false},
            {"http://[::1:8080", false},
            {"http://127.0.0.1:abc/v1", false},
            {"ftp://127.0.0.1:21", false},
        };
        for (const Row& row : rows) {
            TEST_CHECK(IsLoopbackOrLinkLocal(row.origin) == row.expected,
                       std::string("FIX-033: IsLoopbackOrLinkLocal('") + row.origin + "') == " +
                           (row.expected ? "true" : "false"));
        }
        TEST_CHECK(std::string(OpenAiHttpConsentRefusalReason("http://127.0.0.1:8080/v1")).empty() &&
                       std::string(OpenAiHttpConsentRefusalReason("http://[::1]:11434/v1")).empty() &&
                       std::string(OpenAiHttpConsentRefusalReason("http://192.168.1.5:8080/v1")) ==
                           std::string("not-loopback-or-link-local"),
                   "FIX-033: the refusal reason token is empty for loopback and names the class otherwise");
    }

    // ---- FIX-033: the consent gates (behavioral + source pins) -------------
    {
        OpenAiConfig loopback_cfg;
        loopback_cfg.base_url = "http://127.0.0.1:1/v1"; // nothing listens on port 1
        loopback_cfg.model = "m";
        loopback_cfg.http_consent_given = true;
        loopback_cfg.http_consent_origin = "127.0.0.1:1";
        const bool key_ok = phase2_transport_test::ProtectFixtureKey(loopback_cfg);
        TEST_CHECK(key_ok, "FIX-033: the fixture key protects (DPAPI) for the gate matrix");

        OpenAiExplainRequest request;
        request.text = L"hello";
        request.system_prompt = "s";

        // Loopback loop: the consented 127.0.0.1 origin still reaches the
        // transport (attempt counter +1). The refused port makes the attempt
        // fail fast; the counter is incremented BEFORE the POST.
        const std::uint64_t before_loopback = OpenAiCompatibleClient::ExplainTransportAttempts();
        const OpenAiChatResult loopback_result =
            OpenAiCompatibleClient::ExplainCompletion(loopback_cfg, request, {});
        const std::uint64_t after_loopback = OpenAiCompatibleClient::ExplainTransportAttempts();
        TEST_CHECK(after_loopback == before_loopback + 1 && loopback_result.content.empty(),
                   "FIX-033: a consented http loopback origin (127.0.0.1) still reaches the transport");

        // LAN loop: same fixture, TEST-NET-1 origin (192.0.2.1). The gate must
        // refuse BEFORE any connection attempt: zero transport attempts and an
        // immediate return (a connect attempt would wait the 5 s timeout).
        OpenAiConfig lan_cfg = loopback_cfg;
        lan_cfg.base_url = "http://192.0.2.1:9/v1";
        lan_cfg.http_consent_origin = "192.0.2.1:9";
        const ULONGLONG lan_started = ::GetTickCount64();
        const std::uint64_t before_lan = OpenAiCompatibleClient::ExplainTransportAttempts();
        const OpenAiChatResult lan_result =
            OpenAiCompatibleClient::ExplainCompletion(lan_cfg, request, {});
        const ULONGLONG lan_elapsed = ::GetTickCount64() - lan_started;
        TEST_CHECK(OpenAiCompatibleClient::ExplainTransportAttempts() == before_lan &&
                       lan_result.content.empty(),
                   "FIX-033: a consented non-loopback http origin (192.0.2.1) is refused pre-transport "
                   "(zero attempts)");
        TEST_CHECK(lan_elapsed < 1500,
                   "FIX-033: the non-loopback refusal is immediate (no connect wait)");

        const ULONGLONG chat_started = ::GetTickCount64();
        const std::wstring chat_lan_out =
            OpenAiCompatibleClient::ChatCompletion(lan_cfg, "en", "ko", L"hello");
        const ULONGLONG chat_elapsed = ::GetTickCount64() - chat_started;
        TEST_CHECK(chat_lan_out.empty() && chat_elapsed < 1500,
                   "FIX-033: ChatCompletion refuses a consented non-loopback http origin before transport");

        std::vector<std::string> ids{"stale"};
        std::vector<OpenAiModelCapability> caps(1);
        const ULONGLONG fetch_started = ::GetTickCount64();
        const bool fetched = OpenAiCompatibleClient::FetchModelsAndCapabilities(lan_cfg, &ids, &caps);
        const ULONGLONG fetch_elapsed = ::GetTickCount64() - fetch_started;
        TEST_CHECK(!fetched && ids.empty() && caps.empty() && fetch_elapsed < 1500,
                   "FIX-033: FetchModelsAndCapabilities refuses a consented non-loopback http origin");

        // The loopback origin STILL passes the ListModels gate (the attempt
        // itself fails on the closed port, so the call returns false, but the
        // source pin below fixes which arm fired).
        TEST_CHECK(client_cpp.find("OPENAI/ListModels/003") != std::string::npos &&
                       client_cpp.find("OPENAI/ChatCompletion/017") != std::string::npos &&
                       client_cpp.find("OPENAI/ExplainCompletion/017") != std::string::npos,
                   "FIX-033: all three request gates carry the loopback refusal DIAG");
        TEST_CHECK(phase2_transport_test::CountOf(
                       client_cpp, "OpenAiPlaintextConsentVerdict(cfg.base_url)") == 3,
                   "R-03: each gate refuses through the one resolution-aware verdict "
                   "(pure class check + NAME GetAddrInfoW proof)");
        TEST_CHECK(phase2_transport_test::CountOf(
                       client_cpp, "OpenAiUrlSecurity::Http && !cfg.http_consent_given") == 3,
                   "FIX-033: the BUG-07 boolean gates stay exactly three (additive arm)");
        TEST_CHECK(client_cpp.find("const char* const refuse = OpenAiPlaintextConsentVerdict("
                                   "cfg.base_url);") != std::string::npos &&
                       client_cpp.find("(reason=%s)") != std::string::npos,
                   "R-03: the refusal DIAG carries the verdict reason token");
        TEST_CHECK(client_hpp.find("inline bool IsLoopbackOrLinkLocal(std::string_view origin)") !=
                       std::string::npos &&
                       client_hpp.find("OpenAiHttpConsentRefusalReason(") != std::string::npos,
                   "FIX-033: the allowlist predicate and reason token live in the client header");
    }

    // ---- FIX-036: saturating Content-Length parse ---------------------------
    {
        using updatelogic::ParseContentLengthSaturating;
        const std::uint64_t kMax64 = (std::numeric_limits<std::uint64_t>::max)();
        TEST_CHECK(ParseContentLengthSaturating(L"734003200") == 734003200ull,
                   "FIX-036: a plain Content-Length parses exactly");
        TEST_CHECK(ParseContentLengthSaturating(L"0") == 0ull &&
                       ParseContentLengthSaturating(L"") == 0ull,
                   "FIX-036: zero and empty values parse to 0");
        TEST_CHECK(ParseContentLengthSaturating(L" 123 \r") == 123ull,
                   "FIX-036: non-digit characters are still ignored (raw header tolerance)");
        TEST_CHECK(ParseContentLengthSaturating(L"18446744073709551615") == kMax64,
                   "FIX-036: UINT64_MAX itself parses to UINT64_MAX");
        TEST_CHECK(ParseContentLengthSaturating(L"18446744073709551616") == kMax64,
                   "FIX-036: UINT64_MAX+1 saturates (the legacy loop wrapped to 0)");
        TEST_CHECK(ParseContentLengthSaturating(L"999999999999999999999999999999") == kMax64,
                   "FIX-036: an absurd digit run clamps at UINT64_MAX");
        TEST_CHECK(updatelogic::CheckDownloadCapCapped(
                       0, ParseContentLengthSaturating(L"18446744073709551617"), 0,
                       updatelogic::kMaxDownloadBytes, updatelogic::kDownloadAdvertisedSlack) ==
                       updatelogic::DownloadCapStatus::OverAbsoluteCap,
                   "FIX-036: the saturated value is classified over the absolute cap (fail closed)");
        TEST_CHECK(updatelogic::CheckDownloadCapCapped(
                       0, ParseContentLengthSaturating(L"734003200"), 734003200,
                       updatelogic::kMaxDownloadBytes, updatelogic::kDownloadAdvertisedSlack) ==
                       updatelogic::DownloadCapStatus::WithinCap,
                   "FIX-036: an ordinary Content-Length still passes the cap check");
        TEST_CHECK(update_h.find("total = updatelogic::ParseContentLengthSaturating(length);") !=
                           std::string::npos &&
                       update_h.find("total = total * 10 + static_cast<unsigned>(c - L'0');") ==
                           std::string::npos,
                   "FIX-036: DownloadUpdate parses Content-Length through the saturating helper");
    }

    // ---- FIX-037: the HTTP-400 parameter-retry backoff ----------------------
    {
        const OpenAiParamRetryPlan effort_400 = PlanOpenAiParamRetry(400, true, false, 0);
        TEST_CHECK(effort_400.retry && effort_400.backoff_ms == 400,
                   "FIX-037: HTTP 400 with reasoning_effort on the wire schedules a 400 ms backoff");
        const OpenAiParamRetryPlan temp_400 = PlanOpenAiParamRetry(400, false, true, 0);
        TEST_CHECK(temp_400.retry && temp_400.backoff_ms == 400,
                   "FIX-037: HTTP 400 with temperature on the wire schedules a 400 ms backoff");
        const OpenAiParamRetryPlan both_400 = PlanOpenAiParamRetry(400, true, true, 0);
        TEST_CHECK(both_400.retry && both_400.backoff_ms == 400,
                   "FIX-037: HTTP 400 with both keys on the wire schedules the same backoff");
        const OpenAiParamRetryPlan nothing_400 = PlanOpenAiParamRetry(400, false, false, 0);
        TEST_CHECK(!nothing_400.retry && nothing_400.backoff_ms == 0,
                   "FIX-037: a plain 400 with no strip key plans no retry");
        const OpenAiParamRetryPlan transport_0 = PlanOpenAiParamRetry(0, true, true, 0);
        TEST_CHECK(!transport_0.retry && transport_0.backoff_ms == 0,
                   "FIX-037: a transport failure (status 0) schedules NO retry (attempt counter stays put)");
        TEST_CHECK(!PlanOpenAiParamRetry(500, true, true, 0).retry &&
                       !PlanOpenAiParamRetry(200, true, true, 0).retry &&
                       !PlanOpenAiParamRetry(429, true, true, 0).retry,
                   "FIX-037: only HTTP 400 enters the parameter retry path");
        const OpenAiParamRetryPlan honour = PlanOpenAiParamRetry(400, true, false, 2000);
        TEST_CHECK(honour.retry && honour.backoff_ms == 2000,
                   "FIX-037: Retry-After extends the backoff when it asks for longer");
        const OpenAiParamRetryPlan bounded = PlanOpenAiParamRetry(400, true, false, 600000);
        TEST_CHECK(bounded.retry && bounded.backoff_ms == kOpenAiRetryAfterMaxMs &&
                       bounded.backoff_ms == 5000,
                   "FIX-037: Retry-After is clamped at 5 s");
        const OpenAiParamRetryPlan floor_plan = PlanOpenAiParamRetry(400, true, false, 100);
        TEST_CHECK(floor_plan.retry && floor_plan.backoff_ms == 400,
                   "FIX-037: a smaller Retry-After never undercuts the fixed 400 ms floor");

        TEST_CHECK(ParseOpenAiRetryAfterMs("3", 5000) == 3000 &&
                       ParseOpenAiRetryAfterMs(" 2\t", 5000) == 2000 &&
                       ParseOpenAiRetryAfterMs("0", 5000) == 0,
                   "FIX-037: Retry-After delta-seconds parse to milliseconds");
        TEST_CHECK(ParseOpenAiRetryAfterMs("6", 5000) == 5000 &&
                       ParseOpenAiRetryAfterMs("99999999999999999999999999", 5000) == 5000,
                   "FIX-037: Retry-After saturates at the clamp");
        TEST_CHECK(ParseOpenAiRetryAfterMs("Wed, 21 Oct 2015 07:28:00 GMT", 5000) == 0 &&
                       ParseOpenAiRetryAfterMs("", 5000) == 0 &&
                       ParseOpenAiRetryAfterMs("abc", 5000) == 0,
                   "FIX-037: non-numeric or date Retry-After values are treated as absent");

        // Behavioral: an unreachable https loopback base fails at the transport
        // (status 0), and the Explain loop makes EXACTLY ONE attempt — no
        // parameter retry and no backoff.
        OpenAiConfig unreachable;
        unreachable.base_url = "https://127.0.0.1:1/v1";
        unreachable.model = "m";
        const bool unreachable_key_ok = phase2_transport_test::ProtectFixtureKey(unreachable);
        OpenAiExplainRequest request;
        request.text = L"hello";
        request.system_prompt = "s";
        const std::uint64_t before_unreachable = OpenAiCompatibleClient::ExplainTransportAttempts();
        const OpenAiChatResult unreachable_result =
            OpenAiCompatibleClient::ExplainCompletion(unreachable, request, {});
        TEST_CHECK(unreachable_key_ok &&
                       OpenAiCompatibleClient::ExplainTransportAttempts() == before_unreachable + 1 &&
                       unreachable_result.content.empty(),
                   "FIX-037: a transport failure (status 0) makes exactly one Explain attempt (no retry)");

        TEST_CHECK(client_cpp.find("std::uint64_t* out_retry_after_ms = nullptr)") !=
                           std::string::npos &&
                       client_cpp.find("WINHTTP_QUERY_CUSTOM, L\"Retry-After\"") != std::string::npos,
                   "FIX-037: HttpRequest reads Retry-After on a non-200 response");
        TEST_CHECK(phase2_transport_test::CountOf(
                       client_cpp,
                       "PlanOpenAiParamRetry(status, with_effort, send_temp, retry_after_ms)") == 2,
                   "FIX-037: both attempt loops (ChatCompletion + ExplainCompletion) consult the pure plan");
        TEST_CHECK(phase2_transport_test::CountOf(
                       client_cpp,
                       "SleepOpenAiRetryBackoff(retry_plan.backoff_ms, ctx.cancel, ctx.abort)") == 4,
                   "FIX-037: each 400 arm (2 in Chat, 2 in Explain) waits the backoff before its retry");

        const std::string chat_loop_head = "for (int attempt = 0; attempt < max_attempts; ++attempt) {";
        const std::size_t chat_loop = client_cpp.find(chat_loop_head);
        const std::size_t chat_loop_end =
            client_cpp.find("if (status == 0 && (stream_aborted", chat_loop);
        if (chat_loop != std::string::npos && chat_loop_end != std::string::npos &&
            chat_loop < chat_loop_end) {
            const std::string body = client_cpp.substr(chat_loop, chat_loop_end - chat_loop);
            TEST_CHECK(phase2_transport_test::CountOf(body, "continue;") == 2 &&
                           phase2_transport_test::CountOf(
                               body, "SleepOpenAiRetryBackoff(retry_plan.backoff_ms") == 2,
                       "FIX-037: the Chat attempt loop retries ONLY through the two 400 arms "
                       "(each after its backoff)");
        } else {
            TEST_CHECK(false, "FIX-037: the Chat attempt loop body was not located");
        }
        const std::size_t explain_loop = client_cpp.find(chat_loop_head, chat_loop + 1);
        const std::size_t explain_loop_end = explain_loop == std::string::npos
                                                 ? std::string::npos
                                                 : client_cpp.find(
                                                       "RequestSlotAbortedFor(OpenAiRequestSlotPurpose::Explain)",
                                                       explain_loop);
        if (explain_loop != std::string::npos && explain_loop_end != std::string::npos) {
            const std::string body =
                client_cpp.substr(explain_loop, explain_loop_end - explain_loop);
            TEST_CHECK(phase2_transport_test::CountOf(body, "continue;") == 2 &&
                           phase2_transport_test::CountOf(
                               body, "SleepOpenAiRetryBackoff(retry_plan.backoff_ms") == 2,
                       "FIX-037: the Explain attempt loop retries ONLY through the two 400 arms "
                       "(each after its backoff)");
        } else {
            TEST_CHECK(false, "FIX-037: the Explain attempt loop body was not located");
        }
    }

    // ---- FIX-039: model-verify failure DIAG carries no path -----------------
    {
        TEST_CHECK(verify_h.find("ENGINE/ComputeSampleSha256/010: CreateFileW failed (err=%lu)\\n") !=
                       std::string::npos,
                   "FIX-039: the CreateFileW failure DIAG carries the error code only");
        TEST_CHECK(verify_h.find("path=%s") == std::string::npos &&
                       verify_h.find("file.string().c_str()") == std::string::npos,
                   "FIX-039: no path or path-conversion remains in any model-verify DIAG");
    }

    // ---- FIX-040: whitespace-only identity contract (aligned with Google) ---
    {
        OpenAiConfig ws_cfg;
        ws_cfg.base_url = "https://127.0.0.1:9/v1"; // never contacted: identity short-circuit
        ws_cfg.model = "m";
        const bool ws_key_ok = phase2_transport_test::ProtectFixtureKey(ws_cfg);
        const std::wstring ws = L"   \n\t  ";
        const std::wstring ws_out = OpenAiCompatibleClient::ChatCompletion(ws_cfg, "en", "ko", ws);
        TEST_CHECK(ws_key_ok && ws_out == ws,
                   "FIX-040: whitespace-only ChatCompletion returns the original text (identity Ok)");
        TEST_CHECK(OpenAiCompatibleClient::ChatCompletion(ws_cfg, "en", "ko", L"").empty(),
                   "FIX-040: an empty source still returns empty (no request)");

        const std::size_t openai_plan = client_cpp.find("if (chunks.empty()) {");
        const std::size_t openai_identity =
            openai_plan == std::string::npos
                ? std::string::npos
                : client_cpp.find("\n        return std::wstring(text);", openai_plan);
        TEST_CHECK(openai_plan != std::string::npos && openai_identity != std::string::npos &&
                       openai_identity - openai_plan < 900,
                   "FIX-040: the OpenAI empty-plan arm returns std::wstring(text)");
        const std::size_t google_plan = google_cpp.find("if (chunks.empty()) {");
        TEST_CHECK(google_plan != std::string::npos &&
                       google_cpp.find("return std::wstring(text);", google_plan) !=
                           std::string::npos,
                   "FIX-040: the Google identity-Ok contract the OpenAI arm is aligned to");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261231_P2 updater/transport fixes passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261231_P2 updater/transport fixes: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
