// ---------------------------------------------------------------------------
// 261128_0001 (T16, v0.10.11) — OpenAI opt-in temperature CLIENT suite.
// Included directly by tests/run_tests.cpp after the harness macros exist.
// Covers the client half of the safe-optional OpenAI temperature
// (src/openai_compatible_client.hpp/.cpp: ClampOpenAiClientTemperature + the
// additive 8-argument BuildChatBody overload; config half: T13):
//   (a) the clamp contract mirrors config.cpp's ClampOpenAiTemperature
//       (finite -> [0,2], non-finite -> 0.2, 0 stays meaningful);
//   (b) an ENABLED switch serializes ,"temperature":<finite JSON number>
//       (0.2 default value, 0 and 2 boundaries);
//   (c) a DISABLED switch (and the legacy 6-argument overload) reproduces the
//       pre-261128_0001 body BYTE-FOR-BYTE;
//   (d) invalid inputs clamp (NaN/Inf -> 0.2, >2 -> 2, <0 -> 0) instead of
//       ever emitting a non-finite JSON token;
//   (e) reasoning_effort / stream / the legacy optional pair keep their exact
//       positions and shapes; top_p / top_k / repetition_penalty never appear.
// All fixtures are in-memory strings — no disk, no network, no WinHTTP.
// ---------------------------------------------------------------------------

#include <cmath>
#include <limits>

void TestOpenAiTemperatureClient() {
    std::cout << "[RUN] Testing OpenAI opt-in temperature client (261128_0001 T16)..."
              << std::endl;
    const int failures_before = g_failed_count;

    const std::string model = "test-model";
    const std::string system = "sys";
    const std::string user = "hello";

    // The exact pre-261128_0001 legacy body (no effort, no stream, no pair).
    const std::string kLegacyBody =
        "{\"model\":\"test-model\",\"messages\":[{\"role\":\"system\",\"content\":\"sys\"},"
        "{\"role\":\"user\",\"content\":\"hello\"}]}";

    // ---- 1. the clamp contract (mirror of config.cpp ClampOpenAiTemperature)
    {
        const auto approx = [](float a, float b) { return std::fabs(a - b) < 1e-6f; };
        TEST_CHECK(approx(ClampOpenAiClientTemperature(0.2f), 0.2f),
                   "T16: clamp passes the 0.2 default value through");
        TEST_CHECK(ClampOpenAiClientTemperature(0.0f) == 0.0f,
                   "T16: clamp keeps 0 meaningful (the greedy floor)");
        TEST_CHECK(ClampOpenAiClientTemperature(2.0f) == 2.0f,
                   "T16: clamp keeps the 2 boundary");
        TEST_CHECK(ClampOpenAiClientTemperature(-0.5f) == 0.0f,
                   "T16: a negative value clamps to 0");
        TEST_CHECK(ClampOpenAiClientTemperature(3.0f) == 2.0f,
                   "T16: a value above 2 clamps to 2");
        TEST_CHECK(approx(ClampOpenAiClientTemperature(std::numeric_limits<float>::quiet_NaN()),
                          0.2f),
                   "T16: NaN falls back to the 0.2 default");
        TEST_CHECK(approx(ClampOpenAiClientTemperature(std::numeric_limits<float>::infinity()),
                          0.2f),
                   "T16: +Inf falls back to the 0.2 default");
        TEST_CHECK(approx(ClampOpenAiClientTemperature(-std::numeric_limits<float>::infinity()),
                          0.2f),
                   "T16: -Inf falls back to the 0.2 default");
    }

    // ---- 2. disabled switch == byte-for-byte legacy body -------------------
    {
        const std::string off =
            BuildChatBody(model, system, user, /*reasoning_effort=*/"", /*include_optional_params=*/false,
                          /*stream=*/false, /*send_temperature=*/false, /*temperature=*/0.2f);
        TEST_CHECK(off == kLegacyBody,
                   "T16: disabled switch reproduces the legacy body byte-for-byte");
        // Even a nonsense temperature is invisible while the switch is off.
        const std::string off_nan =
            BuildChatBody(model, system, user, "", false, false, false,
                          std::numeric_limits<float>::quiet_NaN());
        TEST_CHECK(off_nan == kLegacyBody,
                   "T16: disabled switch ignores even a NaN temperature");
        // The legacy 6-argument overload delegates with the switch off.
        const std::string legacy =
            BuildChatBody(model, system, user, "", false, false);
        TEST_CHECK(legacy == kLegacyBody,
                   "T16: the 6-argument overload still emits the legacy shape");
        const std::string legacy_default_stream = BuildChatBody(model, system, user, "", false);
        TEST_CHECK(legacy_default_stream == kLegacyBody,
                   "T16: the 6-argument overload's default stream=false path is unchanged");
    }

    // ---- 3. enabled switch serializes a finite JSON number -----------------
    {
        const std::string on =
            BuildChatBody(model, system, user, "", false, false, true, 0.2f);
        const std::string expected =
            "{\"model\":\"test-model\",\"messages\":[{\"role\":\"system\",\"content\":\"sys\"},"
            "{\"role\":\"user\",\"content\":\"hello\"}],\"temperature\":0.2}";
        TEST_CHECK(on == expected,
                   "T16: enabled 0.2 serializes ,\"temperature\":0.2 before the body close");
    }

    // ---- 4. the 0 and 2 boundaries -----------------------------------------
    {
        const std::string at0 =
            BuildChatBody(model, system, user, "", false, false, true, 0.0f);
        TEST_CHECK(at0.find(",\"temperature\":0}") != std::string::npos,
                   "T16: the 0 boundary serializes as a bare JSON 0 (not omitted)");
        const std::string at2 =
            BuildChatBody(model, system, user, "", false, false, true, 2.0f);
        TEST_CHECK(at2.find(",\"temperature\":2}") != std::string::npos,
                   "T16: the 2 boundary serializes as a bare JSON 2");
    }

    // ---- 5. invalid inputs clamp, never a non-finite token -----------------
    {
        const std::string nan_body =
            BuildChatBody(model, system, user, "", false, false, true,
                          std::numeric_limits<float>::quiet_NaN());
        TEST_CHECK(nan_body.find(",\"temperature\":0.2}") != std::string::npos,
                   "T16: an enabled NaN clamps to the 0.2 default, never 'nan'/'NaN'");
        TEST_CHECK(nan_body.find("nan") == std::string::npos &&
                       nan_body.find("inf") == std::string::npos,
                   "T16: no non-finite token can appear in the serialized body");
        const std::string over =
            BuildChatBody(model, system, user, "", false, false, true, 99.0f);
        TEST_CHECK(over.find(",\"temperature\":2}") != std::string::npos,
                   "T16: an enabled out-of-range value clamps to 2");
        const std::string under =
            BuildChatBody(model, system, user, "", false, false, true, -1.0f);
        TEST_CHECK(under.find(",\"temperature\":0}") != std::string::npos,
                   "T16: an enabled negative value clamps to 0");
    }

    // ---- 6. reasoning_effort / stream / optional pair positions unchanged ----
    {
        const std::string with_effort =
            BuildChatBody(model, system, user, "high", false, false, true, 0.7f);
        const std::string expected =
            "{\"model\":\"test-model\",\"messages\":[{\"role\":\"system\",\"content\":\"sys\"},"
            "{\"role\":\"user\",\"content\":\"hello\"}],\"reasoning_effort\":\"high\","
            "\"temperature\":0.7}";
        TEST_CHECK(with_effort == expected,
                   "T16: reasoning_effort keeps its position and the temperature follows it");
        const std::string with_stream =
            BuildChatBody(model, system, user, "", false, true, true, 0.7f);
        TEST_CHECK(with_stream.find(",\"stream\":true,\"temperature\":0.7}") != std::string::npos,
                   "T16: stream keeps its position and the temperature follows it");
        // reasoning_effort OMISSION is preserved on the new path too.
        const std::string effort_off =
            BuildChatBody(model, system, user, "", false, false, true, 0.7f);
        TEST_CHECK(effort_off.find("reasoning_effort") == std::string::npos,
                   "T16: an empty reasoning_effort stays omitted on the temperature path");
        // 261128_0001 fix-r1-remaining pin update (R1-10 intended behavior,
        // no-duplicate): the opt-in emission and the legacy
        // temperature/max_tokens pair are MUTUALLY EXCLUSIVE — with the
        // switch ON the legacy pair is skipped entirely. (This pin used to
        // freeze a body with TWO temperature keys, whose JSON last-wins
        // semantics would silently zero the user's opt-in value.) With the
        // switch OFF the legacy pair keeps its exact tail — the untouched
        // 2A-2 body-equality pins.
        const std::string with_pair =
            BuildChatBody(model, system, user, "", true, false, true, 0.7f);
        TEST_CHECK(with_pair.find(",\"temperature\":0,\"max_tokens\":8192}") == std::string::npos,
                   "T16: the legacy pair is skipped when the opt-in temperature is emitted "
                   "(no duplicate temperature key)");
        TEST_CHECK(with_pair.find(",\"temperature\":0.7}") != std::string::npos,
                   "T16: the single opt-in temperature keeps the body-tail position");
        {
            std::size_t temp_keys = 0;
            for (std::size_t p = with_pair.find("\"temperature\"");
                 p != std::string::npos;
                 p = with_pair.find("\"temperature\"", p + 1)) {
                ++temp_keys;
            }
            TEST_CHECK(temp_keys == 1,
                       "T16: exactly one temperature key is serialized when both flags are on");
        }
        TEST_CHECK(with_pair.find("max_tokens") == std::string::npos,
                   "T16: no max_tokens rides the skipped legacy pair on the opt-in path");
    }

    // ---- 7. no other sampler keys ever appear ------------------------------
    {
        const std::string on =
            BuildChatBody(model, system, user, "low", true, true, true, 1.5f);
        TEST_CHECK(on.find("top_p") == std::string::npos &&
                       on.find("top_k") == std::string::npos &&
                       on.find("repetition_penalty") == std::string::npos,
                   "T16: top_p / top_k / repetition_penalty are never serialized");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] OpenAI opt-in temperature client (261128_0001 T16) passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] OpenAI opt-in temperature client (261128_0001 T16) FAILED."
                  << std::endl;
    }
}
