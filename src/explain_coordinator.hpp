#pragma once

// ---------------------------------------------------------------------------
// explain_coordinator — 261226_0001 Wave 2 Unit E
// (v0.10.14 blueprint §2.3/§2.4/§2.6/§2.7): the read-only Explain policy core.
//
// This module owns every PURE Explain decision (routing, the SEC-04 cloud input
// cap, the accidental-secret pre-flight detector) plus the small in-memory
// ExplainCache and the ExplainCoordinator that runs ONE explain request on a
// worker thread.
//
// READ-ONLY BY DESIGN: the coordinator never touches the clipboard, the paste
// ledger (last_paste_*), or any input surface. It is not even allowed to name
// the paste helpers: the caller (main.cpp) captures the selection, restores the
// clipboard IMMEDIATELY after the read and BEFORE any network I/O, and only then
// hands the text here. There is no code path from this module to
// PasteAndRestore / a paste-ledger write.
// ---------------------------------------------------------------------------

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include <windows.h>

#include "openai_compatible_client.hpp"

namespace emebalachat {

// 261226_0001 remediation (6-seat review, security seat 2 F2 / security seat 3
// LOW): capacity-scrubbing helpers. Every user-content string in this feature
// (cache values, popover bodies/quotes, transport buffers) is zeroed over its
// FULL CAPACITY, not just its size(), before release.
// 261226_0001 final security remediation (item 2): scrub whenever CAPACITY is
// nonzero - an empty string (size()==0) can still hold a previous buffer's
// bytes (clear()/assign never zero), so the old !empty() guard skipped them
// (the error_body-after-400-retry case). Capacity is in ELEMENT units.
inline void ExplainScrubWString(std::wstring& value) {
    if (value.capacity() != 0) {
        SecureZeroMemory(value.data(), value.capacity() * sizeof(wchar_t));
    }
    value.clear();
}
inline void ExplainScrubString(std::string& value) {
    if (value.capacity() != 0) {
        SecureZeroMemory(value.data(), value.capacity());
    }
    value.clear();
}

// 261226_0001 remediation (security seat 1, item 10): the FOCUSED control of
// the foreground window is an ES_PASSWORD edit (or a RichEdit with a password
// char) - the Explain capture must not read it, BEFORE any clipboard access.
// Returns false on any query failure (fail-open: the clipboard capture itself
// is already guarded by the secret-shape pre-flight).
inline bool IsPasswordStyle(DWORD style) {
    return (style & ES_PASSWORD) != 0;
}
bool IsCaptureSourcePasswordControl(HWND foreground_hwnd);

// ---- pure routing (§2.4) ---------------------------------------------------

// The engine family whose Explain capability is being resolved. Mirrors the
// persisted engine_type tokens: auto / local / google / openai / user_gguf.
enum class ExplainEngine { Auto, Local, Google, OpenAi, UserGguf };

// The five routing inputs. `explain_v1_supported` is the Phase-2 engine-host
// capability flag (always false in Phase 1: the shared engine has no explain
// op yet); `fallback_enabled` is config.explain_allow_openai_fallback;
// `cloud_consent` is the DEDICATED config.explain_cloud_consent (never
// cloud_fallback_enabled, never engine_type == "auto").
struct ExplainRouteInput {
    ExplainEngine engine;
    bool explain_v1_supported;
    bool has_openai_profile;
    bool fallback_enabled;
    bool cloud_consent;
};

// The four reachable routes:
//   OpenAi               - the OpenAI-compatible Explain path (directly or via a
//                          consented fallback);
//   LocalUserGguf        - a local user_gguf host that advertises explain_v1;
//   PromptFallbackToOpenAi - an OpenAI profile exists but consent/fallback are
//                          not both on: the user is ASKED before any egress;
//   SetupRequired        - no OpenAI profile: the honest capability card.
// Hy-MT3/MT2 (local/auto) and Google are NEVER invoked for Explain.
enum class ExplainRoute { OpenAi, LocalUserGguf, PromptFallbackToOpenAi, SetupRequired };

ExplainRoute ResolveExplainRoute(const ExplainRouteInput& input);

// ---- SEC-04 cloud input cap (§0.2 / §2.6) ----------------------------------

// Head-cut a selection to the 4,000 UTF-16 code-unit cloud cap. Surrogate-safe:
// when the cap lands between a high and a low surrogate the pair is dropped
// whole; an EXISTING lone surrogate is preserved if it lies inside the
// retained prefix (the function never manufactures or splits a pair).
std::wstring CapExplainCloudInput(std::wstring_view text);

// ---- SEC-04 accidental secret / password pre-flight (§2.6) -----------------

// ReDoS-safe (single linear pass, bounded lookahead, no backtracking): true
// when the text looks like it contains a credential. Shapes: sk-/AIza/ghp_/
// AKIA/xoxb- API keys, PEM private-key headers, JWT triples, DB connection
// strings carrying user:pass@, "Bearer <token>" headers, password=/secret=
// style assignments, and Luhn-valid 13..19-digit card runs.
bool ContainsSecretShape(std::wstring_view text);

// 261226_0001 final security remediation (item 3): the normalized (ASCII
// lowercased, whitespace dropped) secret scan WITHOUT the 64 KiB raw-scan cap.
// PlanExplainDispatch runs it over the BOUNDED cloud prefix (the exact text
// that would be sent) after the raw full-text scan, so a split key inside the
// first 4,000 units followed by > 64 KiB of filler can no longer evade.
bool ContainsSecretShapeNormalized(std::wstring_view text);

// ---- pure dispatch planner (§2.4 + §2.6 seam) ------------------------------

// The per-run policy snapshot derived from config (GUI thread) and consumed by
// the pure planner + the worker.
struct ExplainRequestPolicy {
    ExplainEngine engine = ExplainEngine::Auto;
    bool explain_v1_supported = false;
    bool has_openai_profile = false;
    bool fallback_enabled = false;
    bool cloud_consent = false;
};
// 261226_0001 remediation (security/review item 2): the ONE policy builder used
// by main.cpp (and by the zero-egress tests) so the drag-bar, hotkey and
// tooltip entry points cannot drift in how they map a config snapshot to the
// planner inputs.
ExplainRequestPolicy MakeExplainRequestPolicy(const std::string& engine_type,
                                              bool has_openai_profile,
                                              bool fallback_enabled,
                                              bool cloud_consent);

std::string ComposeExplainSystemPrompt(ExplainPromptMode mode,
                                       ExplainPromptDetail detail,
                                       std::string_view explain_language,
                                       std::string_view custom_prompt);

// 261229 W6 (vision explain): the image-leg composers. A saved custom explain
// prompt wins verbatim on BOTH legs; the default arm is the image-aware
// built-in (the text built-in describes the <selected_text> envelope, which an
// image run never carries).
std::string BuildExplainImageSystemPrompt(ExplainPromptMode mode,
                                          ExplainPromptDetail detail,
                                          std::string_view explain_language,
                                          std::string_view target_language = std::string_view());
std::string ComposeExplainImageSystemPrompt(ExplainPromptMode mode,
                                            ExplainPromptDetail detail,
                                            std::string_view explain_language,
                                            std::string_view custom_prompt,
                                            std::string_view target_language = std::string_view());


// The pure outcome of one dispatch decision. `egress_allowed` is the ONLY
// permit for a network call: it is true exclusively for the OpenAi route with
// the dedicated consent on. With consent or fallback off it is false, so both
// the drag bar and the hotkey path produce ZERO transport calls.
struct ExplainDispatchPlan {
    ExplainRoute route = ExplainRoute::SetupRequired;
    bool egress_allowed = false;
    bool truncated = false;      // ExplainInputTruncated strip
    bool secret_warning = false; // ExplainSecretWarning gate (Cancel default)
    std::wstring payload;        // capped text (empty when egress is denied)
};

ExplainDispatchPlan PlanExplainDispatch(const ExplainRequestPolicy& policy,
                                        std::wstring_view text,
                                        std::size_t cap_units = kExplainCloudInputCapUnits);

// 261226_0001 final security remediation (item 1 HIGH): the ONE-SHOT consent
// path ([Explain with {p}] / the secret-warning confirm). The consent is bound
// to the canonical origin the card DISPLAYED (`consented_origin`, captured when
// the card was built): when the endpoint origin derived from the live config
// copy differs, the confirm is rejected with `origin_mismatch = true` and
// `dispatch.egress_allowed = false` (caller shows a local error card, zero
// egress) - a profile switch while the card is open is never consent for the
// new host. A matching origin authorizes the OpenAi route for this one request.
struct ExplainOneShotPlan {
    ExplainDispatchPlan dispatch;
    bool origin_mismatch = false;
};

ExplainOneShotPlan PlanExplainOneShot(const ExplainRequestPolicy& policy,
                                      std::wstring_view text,
                                      std::string_view base_url,
                                      std::string_view consented_origin,
                                      std::size_t cap_units = kExplainCloudInputCapUnits);

// 261229_0002 R1 (security #1): the consent preconditions the vision catalog
// probe must obey. The probe (GET /v1/models, authenticated) may run ONLY when
// the planner would allow the cloud run - the resolved explain model exists
// (ResolveExplainModel: the explain override wins, falling back to the
// translate model — pass !explain_model.empty()) AND the origin-bound cloud
// consent is on - or when the user explicitly confirmed this run once (the
// one-shot grant). Without a resolvable explain model the OpenAi route is
// unreachable regardless of the one-shot flag, so the probe is denied too:
// zero network on runs the planner would deny. Pure and headlessly testable.
bool ShouldProbeExplainVision(bool cloud_consent, bool has_explain_model,
                              bool user_confirmed_once);

// 261229_0003 R1 (fix 6, security P2): the clipboard-image consent card NAMES
// the destination (canonical origin) and the explain model from the
// capture-time snapshot. Confirming re-reads the live config, so a profile or
// model change between the offer and the click must drop the staged
// attachment with ZERO egress instead of sending the picture to a model the
// user never saw. Pure: true ONLY when the offered pair is complete and both
// values still equal the live resolution (an empty offer fails closed).
bool ExplainImageOfferStillMatches(std::string_view offered_origin,
                                   std::string_view offered_model,
                                   std::string_view live_origin,
                                   std::string_view live_model);

// ---- the in-memory LRU-20 cache (§2.4) -------------------------------------

// Cache key (261226_0001 remediation, code seat 2 P1 + security seats 1+3):
// the prompt hash, the source LENGTH, a SECOND independent hash (collision
// guard), the canonical endpoint origin, the model id, the prompt mode, the
// detail level (Simpler/Detailed/Standard are different answers) and the
// explanation language. The effective system instruction contributes two
// non-plaintext hashes, so applying a new Explain prompt cannot reuse an answer
// generated under the previous instruction. The plaintext text itself is NEVER
// stored in the key.
struct ExplainCacheKey {
    std::uint64_t prompt_hash = 0;
    std::size_t source_length = 0;
    std::uint64_t second_hash = 0;
    std::string canonical_origin;
    std::string model;
    ExplainPromptMode mode = ExplainPromptMode::Plain;
    ExplainPromptDetail detail = ExplainPromptDetail::Standard;
    std::string explain_lang;
    std::uint64_t system_prompt_hash = 0;
    std::uint64_t system_prompt_hash2 = 0;
    // 261229 W6: the image-leg fingerprint. 0 for every text run (the field is
    // inert there); for an image run it is a byte-hash of the attached file's
    // base64, so two explanations of the SAME path re-serve only while the
    // bytes are unchanged — an edited image under a stable path can never
    // receive the stale description.
    std::uint64_t image_hash = 0;
    // 261229_0002 R1 (security #4): the image leg's collision guard, mirroring
    // the text leg's source_length + second_hash pair - the base64 LENGTH and a
    // second independent byte hash must match too (0 for every text run).
    std::size_t image_length = 0;
    std::uint64_t image_hash2 = 0;

    bool operator==(const ExplainCacheKey& other) const {
        return prompt_hash == other.prompt_hash &&
               source_length == other.source_length &&
               second_hash == other.second_hash &&
               canonical_origin == other.canonical_origin && model == other.model &&
               mode == other.mode && detail == other.detail &&
               explain_lang == other.explain_lang &&
               system_prompt_hash == other.system_prompt_hash &&
               system_prompt_hash2 == other.system_prompt_hash2 &&
               image_hash == other.image_hash &&
               image_length == other.image_length &&
               image_hash2 == other.image_hash2;
    }
};

// FNV-1a 64 over a raw byte buffer (the image fingerprint; the UTF-16 text
// hashes below stay untouched for the text leg).
std::uint64_t ExplainBytesHash(std::string_view bytes);
// 261229_0002 R1: the second independent byte mix (djb2-xor over the reversed
// order) for the image leg's collision guard, the ExplainTextHash2 twin.
std::uint64_t ExplainBytesHash2(std::string_view bytes);

// FNV-1a 64 over the UTF-16 code units (stable, cheap, no secret material) and
// a second independent 64-bit mix for the collision guard.
std::uint64_t ExplainTextHash(std::wstring_view text);
std::uint64_t ExplainTextHash2(std::wstring_view text);

// Bounded LRU of completed explanations (default 20 entries). Results are user
// content, so ClearZeroize() SecureZeroMemory's every stored string; the
// coordinator calls it from main.cpp's shutdown sweep.
class ExplainCache {
public:
    static constexpr std::size_t kCapacity = 20;

    bool Lookup(const ExplainCacheKey& key, std::wstring& out);
    void Store(const ExplainCacheKey& key, std::wstring value);
    void ClearZeroize();
    std::size_t Size() const;

private:
    struct Entry {
        ExplainCacheKey key;
        std::wstring value;
        std::uint64_t last_used = 0;
    };
    mutable std::mutex mu_;
    std::vector<Entry> entries_;
    std::uint64_t clock_ = 0;
};

// ---- the coordinator -------------------------------------------------------

// Everything one explain run needs, assembled on the GUI thread from a locked
// config snapshot (never a raw config member read on the worker thread).
struct ExplainRun {
    ExplainDispatchPlan dispatch;      // route + consent + cap + secret verdict
    OpenAiExplainRequest request;      // capped text + mode/detail/lang/system
    OpenAiConfig openai;               // OpenAI request shape (DPAPI-wrapped key)
    std::string engine_id;             // provenance chip identity
    std::string destination_host;      // host named in the consent prompt (never logged)
    bool allow_cloud = false;          // mirrors dispatch.egress_allowed
};

// Sinks invoked on the coordinator's calling (worker) thread. Any may be empty.
struct ExplainSinks {
    std::function<void(const std::wstring& cumulative)> on_delta;
    std::function<void(const std::wstring& content)> on_done;
    std::function<void(const std::wstring& detail)> on_failed;
};

// Runs ONE explain request. Read-only by construction (see the header banner).
class ExplainCoordinator {
public:
    // Cache-only result: true when a cached explanation answered the run
    // without any transport call (sinks.on_done receives the value).
    bool TryCacheHit(const ExplainRun& run, const ExplainSinks& sinks);

    // Full run. 261226_0001 remediation (code seat 2 P1 / security seats 1+3):
    // AUTHORIZATION comes FIRST - a run the planner denied (egress_allowed ==
    // false or allow_cloud == false) returns false BEFORE any cache lookup, so
    // a denied session can never read previously cached content either. Only an
    // authorized run consults the cache, then (on a miss) the single OpenAI
    // transport call both the key identity and the pinned destination origin
    // travel with the request. `cancel` is polled through the task context; a
    // cancel leaves every sink untouched except the transport's own unwinding.
    // Returns true when an explanation was produced (cache or transport).
    bool Run(const ExplainRun& run,
             const std::atomic<bool>* cancel,
             const std::atomic<bool>* abort,
             const ExplainSinks& sinks);

    ExplainCache& Cache() { return cache_; }
    void ClearAtShutdown() { cache_.ClearZeroize(); }

    static ExplainCacheKey MakeKey(const ExplainRun& run);

private:
    ExplainCache cache_;
};

// The registry language name for the current UI locale ("Korean" for ko, ...);
// the explanation language default (blueprint §2.4: explanation language = the
// user's UI language, not the translated target).
std::string ExplainLanguageForUiLocale();

} // namespace emebalachat
