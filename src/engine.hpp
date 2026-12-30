#pragma once

#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector> // SEC-B2: ScrubControlTokenTexts / CollectControlTokenTexts signatures
#include <windows.h> // DWORD for WaitInferenceIdle

// REQ-043: EngineHostConfig (the persisted "engine_host" block) and the
// engine_host::TryTranslate client seam. The header is self-contained
// (Win32 + STL only) so the other Emebala workspaces can copy it verbatim.
#include "engine_host_client.hpp"

// 261205_0002 S6 (Option A model identity): the shared built-in identity
// decision (ChooseServedBuiltinModel / BuiltinModelChoice) and the frozen
// welcome fallback (BuiltinModelDisplayName). Re-exported here so the Chat
// presentation helper below can name the SAME decision the host serves; the
// header is pure (Win32-free) and already on the Emebala_engine_host include
// path. The welcome fallback itself is NOT a UI identity (see
// ServedModelDisplayStem) and stays frozen in the engine repo.
#include "engine_host_protocol.hpp"

// REQ-045 P4-3 (design §3b, item 3b): the persisted OpenAI Compatible block
// (OpenAiConfig) referenced by SetOpenAiConfig / the openai_config_ member.
#include "openai_compatible_client.hpp"

// 261121_0002 (T3, design-pick.md "Plumbing — Manager"): the per-request
// progress/cancel seam. Leaf STL-only header (see its own contract); the
// TranslationManager::Translate status-aware form carries a defaulted
// trailing TranslationTaskContext& so every existing caller compiles
// unchanged with a default-constructed (byte-identical) context.
#include "translation_progress.hpp"

// REQ-043 (M6 T1, design §4.2/D-1): the llama-independent pure helpers and
// pins (IsValidModelPath, ComputeFileSha256/VerifyModelSha256 + marker cache
// contract, kExpectedModelSha256/kPinnedModelFilename, kLlama* budget
// constants, Scrub/CollectControlTokenTexts, SetGpuOffloadParams) moved
// VERBATIM into the Emebalachat_engine_core static library (physical move,
// no logic change). engine.hpp re-exports the header so every existing
// consumer keeps resolving the names unchanged.
#include "engine_core/engine_core_helpers.hpp"

// REQ-043 (M6 T5, plan §V2-8.6): the direct llama.h dependency is RETIRED
// with the embedded engine. llama.h/HAVE_LLAMA_CPP still reach consumers
// through the re-exported engine_core header below (its own guarded
// include), so the engine_core-linked targets (host / worker / test runner)
// keep resolving the P7-F2 seam; the Chat exe (post-T5: no engine_core
// link, CMake T5) compiles llama-free.

// 261116_0003 P2 (language-menu redesign, plan §4): LanguageEngine,
// LanguageInfo::engine_mask and the per-engine registry views live in the
// config layer (the registry is the lower layer); this include only makes
// the pure mapper below possible. Acyclic: config.hpp never includes
// engine.hpp.
#include "config.hpp"
#include "ui/builtin_model_identity.hpp"

namespace emebalachat {

// REQ-R01: pure, model-independent head+tail sliding-window truncation of source
// text. Returns `text` unchanged when it already fits (2 * keep_per_side >= size).
// Otherwise keeps the first and last `keep_per_side` UTF-16 code units joined by
// "\n…\n". Cut points are shifted inward so a UTF-16 surrogate pair is never
// split (a lone surrogate would corrupt the UTF-8 conversion and the tokenizer).
// Exposed for unit testing; the engine drives it via a token-count binary search.
// REQ-043 (M6 T1): the DEFINITION stays in engine.cpp (Emebalachat_core) —
// the real caller is the shared engine repo's engine_core/translation_common.cpp
// per-chunk head+tail shrink (resolved through the Emebalachat_core include dir),
// so moving it into engine_core would pin the post-T5 Chat exe to engine_core.
std::wstring TruncateHeadTailWindow(std::wstring_view text, size_t keep_per_side);

// 261205_0002 S6 (Option A model identity): the Chat-side presentation
// boundary for the served-model identity. enginehost::BuiltinModelDisplayName
// is the FROZEN host-welcome fallback (Absent keeps the canonical stem so a
// fresh machine's welcome stays byte-identical to the pre-261203_0001 shape)
// and must never be read as a UI identity; user-visible model lines resolve
// through THIS helper instead so an empty store can never masquerade as MT3.
// One decision rule only - the same enginehost::ChooseServedBuiltinModel the
// host serves - plus the optional user GGUF stem. No filename substring
// heuristic and no second generation detector.
//   user_stem non-empty -> the user GGUF stem (the user route serves it)
//   Canonical           -> "Hy-MT3-1.8B-Q8_0" (kBuiltinCanonicalStem)
//   Legacy              -> "Hy-MT2-1.8B-Q8_0" (kBuiltinLegacyStem)
//   Absent              -> "" (the caller shows the localized unavailable
//                          label, never a hardcoded generation)
// Defined in engine.cpp (Emebalachat_core); pure and unit-pinned.
std::string ServedModelDisplayStem(enginehost::BuiltinModelChoice choice,
                                   std::string_view user_stem);

// REQ-R02 (Batch D1): explicit outcome of TranslationManager::Translate.
// The bare-empty-wstring silent failure (H2 regression, audit §2.1) is replaced
// by a surfaced status so the worker can give user-audible feedback instead of
// dropping the translation without a trace.
enum class TranslationStatus {
    Ok,                  // non-empty translation produced (local, cloud, or fallback)
    InputEmpty,          // caller passed empty text; nothing to do, not a failure
    CloudConsentBlocked, // local engine failed/unavailable and the H2 privacy gate
                         // refused the cloud path (explicit engine_type=local, no consent)
    EngineFailed,        // selected engine (local without fallback, or cloud) returned
                         // empty after all allowed attempts (network/decode failure)
    // REQ-R16: local inference unwound because RequestCancel() was called
    // (app shutdown draining an in-flight decode). Distinct from
    // EngineFailed so callers do not surface a spurious error tone and,
    // critically, so the Auto policy does NOT fall through to a cloud
    // request that would transmit the user's text mid-exit.
    Canceled,
    // REQ-029-B / REQ-043 (M6 T5): preferred=LocalLlama but NO local source
    // can serve (the shared host is absent or disabled; the embedded model
    // was removed), so translation never even started. The cause is distinct from
    // CloudConsentBlocked (the H2 consent gate refusing an allowed cloud
    // fallback), so logs/UI/sound can tell the user precisely "model
    // missing" instead of the old masquerade that reported Google/cloud and
    // then failed silently. Appended AFTER Canceled: existing values keep
    // their integer order (0..4), so log-based diagnostic scripts that
    // static_cast<int>(status) stay compatible.
    LocalModelMissing,
    // V10F-R1 (261122_0002 fix-list round 1, F-11): a multi-frame coordinator
    // run that returns a stitched PREFIX — a later frame failed after earlier
    // frames produced text, and ONLY a preview-opt-in caller (on_chunk_text;
    // translation_coordinator.hpp PartialResultsOptIn) can ever receive this.
    // The text is real but incomplete, so the status must never be the
    // plain-Ok whole-answer attribution. Appended AFTER LocalModelMissing:
    // existing values keep their integer order, so log-based diagnostic
    // scripts that static_cast<int>(status) stay compatible (the same
    // discipline as the LocalModelMissing append above). Consumers that switch
    // on specific statuses treat an unrecognized value like Ok-with-text (the
    // conservative reading: the result is used, no failure surface fires).
    Partial,
    // 261124_0001 (design §2.3 C1): the model file EXISTS on disk but this
    // engine version refused to load it (unknown architecture / unsupported
    // quant / corrupt file all converge to one EnsureLoaded false). The host
    // keeps the frozen v1 model_missing STATUS and refines the cause via the
    // result frame's OPTIONAL error_code member, so the app can word "your
    // engine version may not support this model" instead of the file-missing
    // reinstall guidance. Appended AFTER Partial: existing values keep their
    // integer order (the same append discipline as the LocalModelMissing and
    // Partial appends above).
    LocalModelLoadFailed,
};

// V10F (261122_0002 P3-C4, E2 Option B): the HONEST strict-local failure status
// for a local-seam convergence that has NO cloud consent left to spend.
//
// Before this, every non-served strict-local request reported
// CloudConsentBlocked, so a host that answered "model_missing" — the pinned
// Hy-MT2 registry file is not installed, or a user_gguf pick has no live
// binding (ResolveLocalRequestModelId above sends the empty pin and the host
// answers exactly this) — blamed the H2 privacy gate and sent the user to the
// cloud-consent wording instead of the model-install / repair path. "model_missing"
// is the ONLY local-seam code that names an absent model, so it is the only one
// promoted: every other permanent code (bad_request / unauthorized /
// version_mismatch / pin_mismatch / no_host_binary / ...) and every transient
// code that already survived the REQ-051 retry keeps CloudConsentBlocked (the
// pre-fix status for those paths is unchanged). The Auto policy and the
// consented explicit-local policy never reach this mapping — they take the
// cloud leg above it.
//
// Pure and header-inline so the unit suite pins the mapping directly; the
// downstream consumers (main.cpp's strict-failure modal, worker.cpp's audible
// set) already handle BOTH statuses, so this is a truthfulness change, not a
// new routing surface.
//
// 261124_0001 (design §2.3 C2): the OPTIONAL defaulted 2nd argument carries
// the result frame's OPTIONAL error_code refinement. model_missing +
// "model_load_failed" means the model FILE EXISTS but this engine version
// refused the load (EnsureLoaded's converged false) — a different user story
// from "the file is absent" (re-download/reinstall cannot fix a too-new
// model), so it promotes to its own status. The one-argument form keeps the
// pre-261124 behavior exactly (the defaulted argument is ""), which is also
// the right reading of a host that omitted the member (an old engine).
constexpr TranslationStatus StrictLocalFailureStatus(std::string_view host_err,
                                                     std::string_view host_error_detail = {}) {
    if (host_err == "model_missing") {
        return host_error_detail == "model_load_failed"
                   ? TranslationStatus::LocalModelLoadFailed
                   : TranslationStatus::LocalModelMissing;
    }
    return TranslationStatus::CloudConsentBlocked;
}

// ---- 261123_0001 (handoff §1.2, Bug A): user_gguf model-missing routing ----
//
// The host's model_missing answer for the user_gguf route lumps THREE causes
// (the registry file-missing fast-path, an orchestrator spawn failure, and a
// worker load failure: an HF-incompatible .gguf fails the llama load and maps
// to the same code), and the frozen v1 wire cannot split them. The client
// re-derives the ONE fact that changes the UX headlessly: is the pinned user
// model file actually on disk? Decision table (pinned_model_file_present,
// load_failure_manager_already_shown_this_session) -> route:
//   * (false, *) -> kOpenManager. A file-missing miss is a REAL state change
//     (unregistered / deleted / moved model): the manager is the right fix
//     every time, so this arm is NEVER latched and a later deletion re-opens
//     even after a load-failure session.
//   * (true, false) -> kOpenManager. The file EXISTS but the host could not
//     serve it (the HF-incompatible-model class): the first miss opens the
//     manager, and the CALLER then arms the sticky per-session flag.
//   * (true, true) -> kShowTooltipHint. The same load-failure state recurred:
//     degrade to a quiet tooltip hint instead of re-opening the modal on
//     every translation ("one manager open per load-failure state per
//     session; afterwards the same state switches to the tooltip hint").
// Pure and header-inline (the StrictLocalFailureStatus precedent) so the unit
// suite pins the decision table directly; main.cpp owns the file-presence
// probe and the tooltip/manager routing.
enum class UserGgufMissingRoute { kOpenManager, kShowTooltipHint };

inline UserGgufMissingRoute RouteUserGgufModelMissing(
    bool pinned_model_file_present,
    bool load_failure_manager_already_shown_this_session) {
    if (!pinned_model_file_present) {
        return UserGgufMissingRoute::kOpenManager; // real state change: never latched
    }
    return load_failure_manager_already_shown_this_session
               ? UserGgufMissingRoute::kShowTooltipHint
               : UserGgufMissingRoute::kOpenManager;
}

enum class EngineType {
    // Auto (REQ-R02 policy, documented semantics restored): the local source
    // (REQ-043 M6 T5: the shared inference host) when it can serve;
    // otherwise, AND when a local serving attempt fails, the cloud Google
    // Translate fallback is used even if cloud_fallback_enabled is false.
    // Choosing engine_type=auto IS the consent to the documented "seamless
    // Google Translate fallback" contract below; cloud_fallback_enabled no
    // longer gates it.
    Auto,
    GoogleTranslate,// 100% Free, zero-install, zero-API-key Google Translate via native WinHTTP
    // Strict local: typed text stays on-device. Cloud is used ONLY as fallback after
    // a local failure when the user explicitly enabled cloud_fallback_enabled (H2 gate).
    // REQ-043 (M6 T5) SEMANTIC SHIFT, enum value kept for config.json
    // compatibility: "local" now means "serve through the shared inference
    // host (Emebala.Engine.exe)" — the embedded llama.cpp engine was removed
    // from the Chat app (plan §V2-8.6). The config string
    // engine_type="local" is unchanged; only the serving source moved.
    LocalLlama,
    // REQ-045 P4-3 (design §3b, item 3b): OpenAI Compatible cloud engine.
    // User-supplied base URL + API key; deliberately picking "openai" IS the
    // consent (the user wires their OWN credentials), distinct from the
    // google_consent/cloud_fallback H2 gate. Appended AFTER LocalLlama so the
    // existing values keep their integer order (0..2).
    OpenAi
};

// 261116_0003 P2 (language-menu redesign, plan §4): the pure EngineType ->
// LanguageEngine mapper for the per-engine registry views (config.hpp
// GetLanguagesForEngine). EngineType::Auto resolves to LanguageEngine::Auto,
// which views the Hy-MT2 set — auto prefers local. The user-.gguf route has
// no EngineType enum value of its own ("user_gguf" is a live config-string
// read inside engine.cpp); its view is LanguageEngine::UserGguf, the full
// registry — user-GGUF prompts inject language names free-form
// (research-report §4a), so every registry row is offerable and the P9
// capability probe judges actual support per model.
inline LanguageEngine LanguageEngineFor(EngineType type) {
    switch (type) {
        case EngineType::Auto: return LanguageEngine::Auto;
        case EngineType::GoogleTranslate: return LanguageEngine::Google;
        case EngineType::LocalLlama: return LanguageEngine::HyMt2;
        case EngineType::OpenAi: return LanguageEngine::OpenAi;
    }
    return LanguageEngine::Auto; // unreachable: the enum is closed
}

// R6 Phase 4 (B2, architect plan §4.1 item 3): pure routing seam for
// TranslationManager::Translate, unit-testable headlessly
// (TestR6P4LanguageRouting). PRECONDITION: the local Hy-MT2 engine is ACTIVE
// (model loaded) - engine availability itself stays in RefreshActiveEngine.
// Given the request pair and the user's configuration, returns the engine that
// will ACTUALLY serve the request:
//   * engine_type GoogleTranslate            -> GoogleTranslate (deliberate pick).
//   * LocalPairReliable(src, tgt)            -> LocalLlama (supported pair;
//                                                explicit pins are honored).
//   * unsupported pair, engine_type Auto     -> GoogleTranslate. Selecting
//                                                Auto is the REQ-R02 consent to
//                                                the documented cloud fallback,
//                                                so google_consent does not gate
//                                                this case (same rule as the
//                                                post-inference Auto fallback).
//   * unsupported pair, explicit LocalLlama  -> GoogleTranslate ONLY when the
//                                                user granted cloud consent
//                                                (google_consent); without it
//                                                the pin is respected and the
//                                                request stays local (caller
//                                                logs a routing warning).
//   261116_0003 P2 fix round 2b (PR2-01): on the LIVE user_gguf route
//   (engine_type == "user_gguf") Translate does NOT consult this seam
//   (engine.cpp:683-691) - the user's own model is served first and cloud
//   stays a post-failure decision, so the return value is NOT what serves.
EngineType PlanTranslationRouting(std::string_view src_code,
                                  std::string_view tgt_code,
                                  EngineType engine_type,
                                  bool google_consent);

// ---- REQ-051 (session 260921, symptom B-1): local transient-failure retry --
//
// The user-reported 'sometimes works, sometimes shows the 로컬번역을 사용할 수
// 없습니다 modal' class: a TRANSIENT engine-host failure (pipe connect racing
// the orchestrator's spawn, worker busy/respawning) surfaced through
// CloudConsentBlocked with NO retry. Classification and the retry warrant
// are ONE pure definition (shared by engine.cpp and the unit tests):
//   * Transient = "connect" (orchestrator still booting / spawn in flight),
//     "connect:<numeric errno>" (R1-25 U-H4b: the form the client ACTUALLY
//     emits for every refused/timed-out pipe attempt - see
//     IsEngineHostConnectErrnoCode below), "busy" (the worker manager refused
//     a job while loading), "io" (the pipe died mid-request; the NEXT call
//     respawns), "timeout" (worker-side decode deadline). These are the codes
//     the frozen client's failure contract (engine_host_client.hpp)
//     documents as recoverable-by-retry.
//   * Everything else is Permanent: "disabled", "no_host_binary",
//     "unauthorized", "version_mismatch", "pin_mismatch", "bad_request",
//     "model_missing" and "engine_failed" (a decode that actually ran -
//     retrying a deterministic decode failure only reloads the model).
//     UNKNOWN / empty codes fail PERMANENT (fail-safe: never spend a retry
//     on a code the policy does not recognize).
//   * "connect:peer" (R1-7 peer-identity gate, U-D) stays PERMANENT: the
//     pipe answered from a process that is not the installed host image, so
//     a 400 ms re-attempt would only re-run the same rejection.
enum class EngineHostFailureClass { Transient, Permanent };

// R1-25 (U-H4b, v0.10.4 sweep): the client emits "connect:<os errno>" for
// every refused/timed-out pipe attempt (`"connect:" + std::to_string(last_err)`
// in ConnectAndHandshake); the bare "connect" covers ONLY the empty-candidate
// case. Classifying the literal alone left every real connect failure
// PERMANENT, so the REQ-051 retry - built for exactly the "connect racing the
// orchestrator's spawn" symptom - never fired for it. The errno-suffixed form
// is Transient now; "connect:peer" (letters, not digits) stays Permanent, so
// the R1-7 squatter gate can never be retried. Anything else after the prefix
// (empty, spaces, mixed) is unknown -> Permanent, per the fail-safe rule.
constexpr bool IsEngineHostConnectErrnoCode(std::string_view err_code) {
    constexpr std::string_view kPrefix = "connect:";
    if (err_code.size() <= kPrefix.size() ||
        err_code.substr(0, kPrefix.size()) != kPrefix) {
        return false;
    }
    for (size_t i = kPrefix.size(); i < err_code.size(); ++i) {
        if (err_code[i] < '0' || err_code[i] > '9') return false;
    }
    return true;
}

constexpr EngineHostFailureClass ClassifyEngineHostFailure(std::string_view err_code) {
    return (err_code == "connect" || IsEngineHostConnectErrnoCode(err_code) ||
            err_code == "busy" || err_code == "io" || err_code == "timeout")
               ? EngineHostFailureClass::Transient
               : EngineHostFailureClass::Permanent;
}

// One identical-input retry on a transient local failure, inside the existing
// request machinery: ~400 ms backoff (the handoff's 300-500 ms band), bounded
// by kEngineHostTransientRetryMax (ONE retry - never a loop), and gated on
// the FIRST attempt having failed FAST (<= the ceiling): the second attempt
// rides the client's own pipe budget, so a retry is only warranted when the
// pair stays inside the established request-time envelope - a failure that
// already burned most of that budget (e.g. a cold model load on the user's
// 2.8 GB user_gguf) converges to the honest modal instead of a second long
// wait.
// REQ-051 U-1 FIX 1 (session 260922): the ceiling moved 10 s -> 15 s so the
// one-shot retry still fired after the then-WORKER-SIDE 12 s decode
// wall-clock timeout (kDecodeWallClockBudgetMs): 12 s + 400 ms backoff +
// 12 s ~= 25 s stayed inside the then-frozen 30 s client budget.
// v0.10.12 (261203_0001, confirmed issue 3): the decode floor moved
// 20 s -> 30 s (the 20 s floor was the binding cutoff on slow user GGUFs,
// e.g. ~20.5-21.1 s plamo-3-2b translations), so a decode wall-clock
// exhaust now arrives past the 15 s ceiling and is deemed "already waited
// long enough" - it converges to the honest modal without a second 30 s+
// spend. The 15 s ceiling itself is UNCHANGED: it still gates the FAST
// transients the retry exists for (connect racing the orchestrator's
// spawn / busy / io), which all fail well under 15 s, and the client pipe
// budget is floored at 60 s (V107ClientTimeoutMs minimum), so the retry
// envelope stays inside the client budget.
// v0.10.12 fix round 2 (261203_0001 R1-03): the retry backoff is NOT part of
// the engine's whole-request arithmetic. Any first attempt that could exhaust
// the decode budget (>= 30 s) has already passed this 15 s ceiling, so no retry
// and no +400 ms ever occurs on that path; the engine bounds the request with
// ONE V107ChunkedDeadlineMs deadline instead (see translation_common.hpp), and
// the client timeout derives from the SAME helper, so the two can never invert.
// The REQ-R16 latch outranks everything: a cancel intent never retries and
// never starts a second pipe request.
inline constexpr int kEngineHostTransientRetryMax = 1;
inline constexpr uint32_t kEngineHostTransientRetryBackoffMs = 400;
inline constexpr uint64_t kEngineHostRetryFirstAttemptCeilingMs = 15000;
constexpr bool EngineHostTransientRetryWarranted(std::string_view err_code,
                                                 int retries_so_far,
                                                 uint64_t first_attempt_elapsed_ms,
                                                 bool cancel_requested) {
    return !cancel_requested &&
           ClassifyEngineHostFailure(err_code) == EngineHostFailureClass::Transient &&
           retries_so_far < kEngineHostTransientRetryMax &&
           first_attempt_elapsed_ms <= kEngineHostRetryFirstAttemptCeilingMs;
}

// REQ-060 (engine-idle-eviction-warmup): ONE shared definition of the local
// seam's expected/request model id, consumed by BOTH the outgoing translate
// request's OPTIONAL model_id pin and the REQ-057 served-vs-expected
// diagnosis, so the wire pin and the log check can never disagree about
// which model should serve. Pure and unit-testable.
//   user_gguf_route: config.json engine_type == "user_gguf" — the C1
//                    discriminator, read LIVE so a runtime tray switch is
//                    honored the way the REQ-055 host-side pin read honors it.
//   user_pin:        the C1-gated live user_model_id ("" unless the route is
//                    user_gguf — enginehost::LoadUserModelIdFromConfigLive).
//   bundled_id:      the bundled registry id ("" when the registry names no
//                    bundled entry — the frame then stays unpinned).
// The three pinned boundaries:
//   user_gguf + non-empty pin -> the user id (pin the request to the user's model)
//   user_gguf + empty pin     -> "" (the frame OMITS model_id; the host's
//                                user route answers model_missing — the honest
//                                no-binding failure, never a Hy-MT2 masquerade
//                                under the user-model display stem)
//   any other route           -> the bundled id (the pinned Hy-MT2 registry id)
inline std::string ResolveLocalRequestModelId(bool user_gguf_route,
                                              const std::string& user_pin,
                                              const std::string& bundled_id) {
    if (user_gguf_route) return user_pin;
    return bundled_id;
}

// 261203_0001 SP-4c: local/user_gguf request prompt. The caller has already
// selected the route's scope from the live user_gguf discriminator. The pure
// chain is scope -> common -> builtin (no system); Empty/Builtin/Inherit all
// produce an empty wire prompt, while only a non-empty rendered Custom sets
// system_prompt_custom_nonempty. Rendering happens per request, never at load.
// The engine client owns the peer-capability gate; this helper never touches
// the wire. Out-of-domain UTF-8 is dropped by enginehost::WireSystemPrompt,
// the one domain rule shared with the engine parsers.
void ResolveLocalRequestSystemPrompt(const SystemPromptScopeState& scope,
                                     const SystemPromptScopeState& common,
                                     std::string_view src_code_or_name,
                                     std::string_view tgt_code_or_name,
                                     SystemPromptScopeState& out_system,
                                     bool& system_prompt_custom_nonempty);

// REQ-051 (symptom B-1) ABSOLUTE SECURITY BOUNDARY: the retry re-runs ONLY
// the local engine-host leg (engine_host::TryTranslate). The cloud/openai
// call lambdas below are never invoked by the retry path itself; under
// engine_type=local / user_gguf with cloud_fallback_enabled=false an
// exhausted retry still converges to CloudConsentBlocked with the text
// staying on-device - the policy can delay an already-consented cloud leg
// (Auto / explicit fallback) but can NEVER newly trigger one. The unit tests
// pin both this predicate matrix and the engine.cpp source structure.

// ---- REQ-060 (engine-idle-eviction-warmup): model-pinned requests + warmup --
//
// Declared HERE (not in the engine's published client header, which stays a
// pure protocol surface): the model_id-pinned translate overload and the
// warmup persistent-connection manager entry points. Defined in the shared
// engine repo's src/engine_host_client.cpp.

namespace engine_host {

// 261119 E1-B2a fix R19-01: CHAT'S HELLO IDENTITY, declared once for every
// Chat call site (engine.cpp one-shot x2, the warmup push, and the tests).
// The client no longer carries a compiled-in identity: each consumer names
// itself, which is what stops a consumer from silently inheriting Chat's
// client-policy routing. The values are the FROZEN wire bytes this app has
// always sent — `client_version` is the client-protocol-era version, NOT the
// app release version, and changing it would change the hello bytes the host
// has answered since v0.10.1 (tests/run_tests.cpp pins the emitted hello).
inline const EngineHostClientIdentity kChatEngineHostIdentity{"emebala-chat", "0.10.1"};

// REQ-060: model_id-pinned translation. Identical contract to the REQ-057
// overload plus `model_id` (placed right after `text`): the OPTIONAL served-
// model registry id the request pins to. The frame emits the member ONLY when
// non-empty — an empty pin keeps the exact pre-REQ-060 byte shape and a
// pre-REQ-060 host never sees the member; the translate path reuses the
// frozen connection machinery unchanged.
// 261119 E1-B2a fix R19-01: `identity` is the required leading parameter (pass
// kChatEngineHostIdentity); there is no identity-free overload.
// 261122_0001 A2: OPTIONAL trailing `out_request_id` (DEFAULTED — every
// existing call site compiles unchanged with the id unpublished). When
// non-null, the client RELEASE-stores the request's wire id through it as
// soon as the translate frame is on the wire — before the blocking result
// read — so the local leg's cancel forwarder learns WHICH id to abort mid-
// flight (see CancelTranslateRequest below). Pure publish slot: never
// written on any path that never reached the wire.
// 261123_0001 ctx-pilot: OPTIONAL trailing `context`, DEFAULTED so every
// existing call site compiles unchanged with no fragment. A non-empty
// fragment is the pre-rendered Emebala Reader <context>/<context_translation>
// block built by src/translation_context.hpp from the same-window history
// ring. The CLIENT owns the second half of the gate: the member is emitted
// only when THIS connection's welcome advertised "context_v1", so a legacy or
// restarted host that no longer advertises it gets the frozen v1 frame and the
// fragment is dropped (never truncated, never negotiated). Empty is the
// byte-identical pre-pilot path.
// 261124_0001: OPTIONAL trailing `out_error_detail`, DEFAULTED so every
// existing call site compiles unchanged. On failure it receives the result
// frame's OPTIONAL error_code member ("" when the host omitted it — a
// pre-261124 engine); nullptr keeps the legacy output contract. The engine
// definition (engine_host_client.cpp) and this declaration are the SAME
// RELEASE pair (the signature agreement, the 261123 ctx-pilot precedent).
// 261124_0001 fix-round-1 R1-F07: this declaration is the ONE owner of the
// default (same rule as `out_request_id`/`context` above) — the engine
// definition spells no default, so a translation unit that ever sees both
// declarations still gets a single default (no C2572).
bool TryTranslate(const EngineHostClientIdentity& identity,
                  const EngineHostConfig& cfg,
                  const std::string& src,
                  const std::string& tgt,
                  const std::string& text,
                  const std::string& model_id,
                  std::string& out,
                  std::string& err_code,
                  std::string& served_model,
                  std::atomic<std::uint64_t>* out_request_id = nullptr,
                  std::wstring_view context = {},
                  std::string* out_error_detail = nullptr);

// 261203_0001 SP-4c: the 13-parameter form keeps the historical declaration
// above intact. A 12-argument call still prefers the exact overload, while
// the local bridge supplies the rendered prompt explicitly.
bool TryTranslate(const EngineHostClientIdentity& identity,
                  const EngineHostConfig& cfg,
                  const std::string& src,
                  const std::string& tgt,
                  const std::string& text,
                  const std::string& model_id,
                  std::string& out,
                  std::string& err_code,
                  std::string& served_model,
                  std::atomic<std::uint64_t>* out_request_id,
                  std::wstring_view context,
                  std::string* out_error_detail,
                  std::string_view system_prompt = {});

// 261231 A4 (261230 custom prompt design): the local custom user instruction
// of the SAME pinned form. `custom_prompt` (UTF-8; "" = none) is emitted as
// the OPTIONAL TranslateMsg.custom_prompt member ONLY when non-empty AND the
// connected host advertised "custom_prompt_v1" (the client owns that gate,
// exactly like system_prompt_v1 above). The 13-parameter declaration above
// stays the historical entry point; a 13-argument call binds it unchanged.
bool TryTranslate(const EngineHostClientIdentity& identity,
                  const EngineHostConfig& cfg,
                  const std::string& src,
                  const std::string& tgt,
                  const std::string& text,
                  const std::string& model_id,
                  std::string& out,
                  std::string& err_code,
                  std::string& served_model,
                  std::atomic<std::uint64_t>* out_request_id,
                  std::wstring_view context,
                  std::string* out_error_detail,
                  std::string_view system_prompt,
                  std::string_view custom_prompt = {});

// 261122_0001 A2: the mid-flight local cancel seam — sends the frozen
// {"op":"cancel","id":N} frame for an in-flight request of THIS process so a
// blocked TryTranslate returns promptly with the host's aborted result
// (status=timeout), closing the 261121_0002 limitation "local cancel is
// honored when the pipe request returns". 261122_0001 fix-D (R1-13/a): the
// declaration is PUBLISHED in the engine repo's client header too
// (engine_host_client.hpp, already included above — the pre-A2 "not in the
// engine repo's published client header" claim was A2-session state and is
// stale); this mirrored declaration + contract doc stays so Chat-side
// consumers resolve the seam through engine.hpp alone. The definition lives
// in the shared engine repo's src/engine_host_client.cpp either way, so
// consumers resolve the seam with ZERO new link edges and the Chat exe stays
// llama-free.
// WIRE FACT (frozen, engine-contract.md §7 / C4): the host aborts an
// in-flight job ONLY when the cancel arrives on the OWNING connection — a
// second connection's cancel is a defined NO-OP. The seam therefore writes
// on the in-flight connection itself (via a DuplicateHandle of the published
// pipe handle, the classic full-duplex fix; the blocked caller and its pipe
// state are never touched). `identity` is REQUIRED and FIRST (repo rule),
// validated before any I/O. Best-effort: false (no matching in-flight
// request / identity invalid / host gone) NEVER means the translate failed;
// the caller never branches on the result. Bounded write; at most ONE
// shape-only stderr line; the frame carries no user text.
bool CancelTranslateRequest(const EngineHostClientIdentity& identity,
                            std::uint64_t request_id);

// REQ-060: pushes the engine_host block + the local-route state into the
// warmup manager, which (re)evaluates the persistent warmup connection:
// held while cfg.warmup && cfg.enabled && the ACTIVE engine is the shared
// host (LocalLlama) && the host binary is deployed; torn down otherwise.
// Cheap and non-blocking (snapshot + event signal) — callable from any
// thread, including engine-switch menu handlers.
// 261119 E1-B2a fix R19-01: the identity is pushed too — the warmup hello is a
// hello, and a compiled-in default there would keep a second silent-rebrand
// path alive. Pass kChatEngineHostIdentity.
// WIRING (all inside engine.cpp — main.cpp needs NO changes):
//   * TranslationManager::RefreshActiveEngine pushes on EVERY active-engine
//     refresh, covering the startup config push (SetEngineHostConfig), tray
//     engine switches (SetEngineType), and the OpenAI/user-model setters.
//   * TranslationManager::~TranslationManager calls WarmupShutdown().
void WarmupSetState(const EngineHostClientIdentity& identity,
                    const EngineHostConfig& cfg, bool local_route_active);

// REQ-060: process-exit teardown of the warmup connection and its worker
// thread (pipe cancel + bounded join). Idempotent. Called from
// ~TranslationManager; safe to call again on any shutdown path.
void WarmupShutdown();

} // namespace engine_host

// REQ-043 (M6 T5, design §5 (1)): the ShouldPreloadLocalModel /
// ShouldPreloadOnEngineSwitch preload seams and the
// MigrateLegacyDefaultModelPath migration helper are REMOVED with the
// embedded engine. There is no resident model to warm up (startup or tray
// switch — the shared host spawns its worker on demand), and the model path
// is a legacy config field: the local source lives at the installer-owned
// fixed common location, so nothing is "followed" anymore.

class TranslationManager {
public:
    explicit TranslationManager(
        EngineType preferred_type = EngineType::Auto,
        std::string model_path = ""
    );
    ~TranslationManager();

    // Sets preferred engine type and refreshes active engine state
    void SetEngineType(EngineType type);
    EngineType GetEngineType() const;

    // Sets model file path and verifies existence on disk
    void SetModelPath(std::string_view path);
    std::string GetModelPath() const;

    // REQ-043 (plan §5.1-2; M6 T5): pushes the persisted engine_host config
    // block into the manager (main.cpp applies it right after LoadFromFile,
    // the I3 pattern). Translate() consults it at the local-serving seam:
    // when enabled, the shared inference host IS the local engine; on host
    // failure the §V2-8.6 UX chain applies (cloud when consented, honest
    // failure otherwise — there is no embedded fallback anymore).
    void SetEngineHostConfig(const EngineHostConfig& cfg);

    // REQ-045 P4-3 (design §3b, item 3b): pushes the persisted OpenAI
    // Compatible block (base_url / model / DPAPI key blob + integrity digest /
    // http consent) into the manager. main.cpp applies it right after
    // LoadFromFile (the I3 pattern, same as SetEngineHostConfig). Translate()
    // consults it when preferred_type_ == EngineType::OpenAi; the user
    // selecting "openai" IS the consent (their own credentials), distinct
    // from the google_consent/cloud_fallback H2 gate.
    void SetOpenAiConfig(const OpenAiConfig& cfg);

    // REQ-051 U-2 (live bug U-2, cosmetic): the display stem for the
    // user-model (.gguf) route. Empty (default) = the pinned Hy-MT2 route.
    // main.cpp resolves the stem from config (registry files[0] stem, raw
    // user_model_id fallback — the same resolution the tray label uses) and
    // pushes it whenever the user_gguf route activates; switching to any
    // other engine clears it. Purely display: tooltip + diagnostic lines.
    void SetUserModelDisplayStem(std::string_view stem);

    // 261203_0001 SP-4c: one atomic local-prompt publication for both routes.
    // main.cpp pushes all three AppConfig scopes together so the next request
    // cannot mix an old common prompt with a new route prompt. ResolveLocal-
    // RequestSystemPrompt folds them per request; this setter does not render.
    void SetLocalSystemPrompts(const SystemPromptScopeState& common,
                               const SystemPromptScopeState& local,
                               const SystemPromptScopeState& user_gguf);

    // Returns user-facing name of the currently active engine. R1-19: only the
    // internal unavailable state is mapped to LocalModelUnavailable here, so
    // the active UI locale is honored without altering any user GGUF stem.
    std::string GetActiveEngineName() const;

    // 261205_0002 S6 (Option A model identity): the served-model identity for
    // user-visible model lines (settings hub / system-prompt editor).
    // RefreshActiveEngine publishes an official built-in stem only for
    // kOfficialStemKnown; FamilyOnly, Unknown, and Absent leave that stem empty.
    // An independent user GGUF stem is always preserved. Empty is the honest
    // "unavailable" representation: the caller renders the localized label and
    // must never fall back to an MT3 name, a menu label, or a config preference.
    // Fed by the same RefreshActiveEngine decision that drives
    // GetActiveEngineName, so the two can never disagree about which model
    // serves. The frozen host welcome contract (Absent -> canonical stem on the
    // wire) is unaffected.
    std::string GetActiveModelDisplay() const;

    // 261206_0001 Wave 1A: typed built-in model identity snapshot resolved by
    // RefreshActiveEngine under mutex_, distinguishing Canonical, Legacy,
    // FamilyOnly, Absent, and Unknown.
    BuiltinModelIdentity GetActiveBuiltinModelIdentity() const;

    // REQ-043 (M6 T5) SEMANTIC SHIFT: returns true when a local source can
    // serve — i.e. the shared inference host is deployed and enabled. The
    // name and signature are kept for callers/config compatibility; there is
    // no embedded model file to check anymore.
    bool IsLocalModelAvailable() const;

    // Privacy consent gate (H2 fix, REQ-R02 policy update): when false, post-local-
    // failure cloud fallback is refused for an explicit engine_type=local choice
    // (strict on-device semantics preserved). It does NOT gate engine_type=auto:
    // Auto's documented contract ("seamless Google Translate fallback") is the
    // consent. An explicit engine_type=google choice always uses the cloud.
    // Whenever no translation is produced, Translate() reports why via
    // TranslationStatus instead of failing silently.
    void SetCloudFallbackEnabled(bool enabled);
    bool IsCloudFallbackEnabled() const;

    // REQ-043 (M6 T5, plan §V2-8.6 failure UX): CLIENT-INTERNAL repair
    // signal for the T6 bootstrapper UI — the number of consecutive
    // engine-host failures observed by Translate(). Zeroed on every host
    // success. Deliberately NOT a TranslationStatus and NEVER a protocol
    // status: the wire status enum is frozen (§V2-4.5) and must not grow
    // client-UI states. The spawn leg of the UX chain lives inside the
    // engine-host client (cfg.spawn); this counter covers the "failure
    // persists" leg that the one-click repair flow consumes.
    int HostFailureStreak() const;

    // Translates input text from source language to target language.
    // Thread-safe: concurrent requests stay SERIALIZED (translate_mutex_ is
    // held for the whole request), while the routing/consent state the request
    // needs is read through ONE short-lock snapshot taken at request time and
    // the repair signal is recorded through two short-lock recorders — so tray
    // and GUI-thread accessors (GetActiveEngineName / SetEngineType /
    // HostFailureStreak) never queue behind a 30 s host pipe or a ~16 s cloud
    // call (R1-11, session 261029_0001, v0.10.4 sweep; code review F-02).
    // The 3-arg form is kept for existing callers; it discards the status.
    std::wstring Translate(
        std::wstring_view text,
        std::string_view src_code_or_name,
        std::string_view tgt_code_or_name
    );

    // REQ-R02: status-aware form. When the returned string is empty, *out_status
    // (if non-null) tells the caller WHY (privacy gate vs. engine failure) so the
    // worker can surface audible/visible feedback. When non-empty, status is Ok.
    // 261121_0002 (design-pick.md "Plumbing — Manager"): optional per-request
    // progress/cancel context, DEFAULTED so every existing caller compiles
    // unchanged and a default-constructed ctx reproduces the pre-feature
    // behavior byte-for-byte. The cloud legs poll ctx.cancel between chunks
    // and unwind with {} (indistinguishable from a failure at the client
    // layer — the manager maps empty+cancel to TranslationStatus::Canceled
    // BEFORE any failure attribution); the local leg polls the token around
    // the pipe request (discarding a completed response), blocks the
    // Auto->cloud fallback with it, and feeds it to the REQ-051 transient-
    // retry warrant so a cancelled task never starts the retry pipe request.
    // 261122_0001 A2: mid-request the local leg ALSO forwards the token to
    // the engine-host cancel seam (a bounded helper thread fires
    // CancelTranslateRequest with the wire id TryTranslate published), so a
    // cancelled local request returns PROMPTLY with the host's aborted
    // answer instead of waiting out the full pipe budget.
    // 261122_0001 fix-B (R1-05/R1-09): the seam watch is PER PIPE ATTEMPT —
    // the published id is retracted the moment each attempt returns and the
    // one-shot forwarder is re-armed before the REQ-051 transient retry, so
    // the retry (reconnect/backoff window and flight included) is watched
    // with its own fresh id and a cancel can never fire a stale attempt-1
    // frame. The only deliberately unwatched window is the inter-attempt
    // gap, which the leg's own cancel checks above converge to Canceled
    // before any new pipe request starts.
    // ctx.on_chunk receives the local plan-known (0, n) tick before the pipe
    // request (the badge's chunk-count label); the cloud legs tick (i+1, n)
    // themselves. The REQ-R16 RequestCancel() shutdown latch below is
    // UNTOUCHED — the user token is per-request and separate.
    //
    // V10F (261122_0002 P2-B) — the long-form / cancel-bridge additions. The
    // parameter stays `const&`, so Translate() works on ONE internal copy for
    // the whole request; a caller's context is never mutated:
    //   * ABORT BRIDGE: when ctx.abort is null the copy points it at this
    //     manager's shutdown latch (cancel_requested_, a member that outlives
    //     the call), and a null ctx.cancel is aliased to the same seam so the
    //     existing cloud chunk loops honor an exit intent without a client
    //     edit. The local forwarder and the two cloud forwarders consume the
    //     seam: on a trip they call GoogleTranslate::RequestAbortCurrent /
    //     OpenAiCompatibleClient::RequestAbortCurrent (P2-A's in-flight
    //     HINTERNET close) and then the engine-host cancel frame, so blocking
    //     budgets no longer have to run out.
    //   * PREVIEW: when ctx.on_chunk_text is installed it is invoked with the
    //     CUMULATIVE stitched translation after every completed chunk, on the
    //     CALLING thread (marshalling is the receiver's job), on every engine
    //     path.
    //   * PARTIAL OPT-IN: the same callback's presence lets a multi-frame
    //     local run return the stitched prefix a later frame failure already
    //     produced (translation_coordinator.hpp PartialResultsOptIn) instead
    //     of all-or-nothing.
    //   * LONG FORM: a source whose JSON-escaped size cannot fit one 1 MiB
    //     engine-host frame is served locally as several <=768 KiB frames
    //     through the pure coordinator (rolling prev_source/prev_target pair,
    //     per-frame output validation, between-frame cancel). Below that size
    //     the single-request path is byte-identical to the pre-V10F build.
    //   * RISK-03: ctx.out_error_detail (non-null) receives the sanitized
    //     failure cause; it is cleared at request entry.
    std::wstring Translate(
        std::wstring_view text,
        std::string_view src_code_or_name,
        std::string_view tgt_code_or_name,
        TranslationStatus* out_status,
        const TranslationTaskContext& ctx = {}
    );

    // REQ-043 (M6 T5): PreloadLocalModel/UnloadLocalModel are REMOVED with
    // the embedded engine (nothing resident to load/unload — the shared
    // host's worker process owns the model lifecycle).

    // ---- REQ-R16 (audit §5 latent item 4): shutdown latch ----
    //
    // Requests cancellation of any in-flight or queued Translate(). REQ-043
    // (M6 T5): with the embedded engine gone there is no llama decode to
    // unwind — the latch now guards the surviving engines: an in-flight or
    // queued cloud WinHTTP request and an in-flight engine-host pipe request
    // short-circuit to Canceled instead of starting work that could transmit
    // user text after an exit intent. Safe to call at any time from any
    // thread. SHUTDOWN LATCH SEMANTICS: once requested, every subsequent
    // Translate() also short-circuits (the flag is only cleared when a
    // NEW manager is constructed) - this is deliberate: the seam exists to
    // drain requests before process exit, not to pause/resume translation.
    void RequestCancel();

    // True while a cancellation request is pending.
    // Exposed for the shutdown watchdog and the headless seam tests.
    bool IsCancelRequested();

    // V10F (E1, 261122_0002 P1-U4): ANY-cancel predicate for the local leg's
    // retry / fallback / cloud-entry gates — the REQ-R16 shutdown latch
    // (cancel_requested_) OR the per-request user token (ctx.cancel). Before
    // this helper those gates consulted only ChunkLoopCancelRequested, so a
    // shutdown latched while a pipe request was in flight let the Auto /
    // consented-local fallback start a cloud request and transmit the user's
    // text mid-exit. Exposed for the unit suite (the truth table pins both
    // operands).
    bool IsAnyCancelRequested(const TranslationTaskContext& ctx) const;

    // REQ-R16 watchdog helper: returns true once the REQUEST-SPANNING lock is
    // free again, i.e. every in-flight Translate() (cloud WinHTTP or
    // engine-host pipe — translate_mutex_ is held across the whole call) has
    // unwound. Call after RequestCancel() to get a BOUNDED, observable
    // confirmation that no request is still in flight before the process
    // exits. Deliberately never touches mutex_ (the state lock): that lock is
    // short-held and would prove nothing about a request in flight.
    bool WaitInferenceIdle(DWORD timeout_ms);

    // Sets sampling parameters for local LLM generation
    void SetSamplingParams(float temp, float top_p, int top_k, float rep_pen);
    float GetTemperature() const;
    float GetTopP() const;
    int GetTopK() const;
    float GetRepetitionPenalty() const;

private:
    void RefreshActiveEngine();
    // REQ-043 (plan §5.1-2; M6 T5): the shared inference host is THE local
    // serving source (the embedded engine was removed). Availability =
    // engine_host.enabled + the fixed host binary present (cheap existence
    // check via the self-contained client). Caller holds mutex_. The former
    // HAVE_LLAMA_CPP guard is REMOVED (design §5 (1): closes the P2 §3(3)
    // hazard where a llama-free Chat build lost its local source entirely —
    // a no-llama Chat build now keeps host routing; only the worker carries
    // llama).
    bool HostCouldServeLocked() const;

    // R1-11 (session 261029_0001, v0.10.4 sweep; code review F-02): the
    // §V2-8.6 repair signal is recorded through these two SHORT-LOCK helpers
    // instead of being touched under the request span. NoteHostSuccess clears
    // it; NoteHostFailure increments and returns the post-increment value for
    // the caller's diagnostic line (the /044 and /047 lines keep logging the
    // same number they logged before the split).
    void NoteHostSuccess();
    int NoteHostFailure();

    // R1-11: the REQUEST-SPANNING lock. Held for the whole Translate() (the
    // engine-host pipe may take up to 30 s, the cloud call ~16 s), which is
    // what keeps concurrent requests serialized exactly as before — and what
    // WaitInferenceIdle() probes to prove no request is in flight. No getter,
    // setter or tray/GUI path ever takes it, so the display seams never block
    // on I/O. Lock order: translate_mutex_ -> mutex_ (never the reverse).
    std::mutex translate_mutex_;

    // R1-11: the STATE lock. Guards every field below. Only ever held for a
    // copy-in / copy-out (Translate's request snapshot, the recorders above,
    // the getters/setters) — NEVER across a translate, network or pipe call.
    mutable std::mutex mutex_;

    EngineType preferred_type_ = EngineType::Auto;
    std::string model_path_;
    EngineType active_type_ = EngineType::GoogleTranslate;
    std::string active_name_ = "Google Translate";
    // R1-19: display-only unavailable/unknown/family-only states, independent
    // of the name bytes so a user GGUF stem that matches a sentinel remains
    // verbatim.
    bool active_name_unavailable_ = false;
    bool active_name_family_only_ = false;
    bool active_name_unknown_ = false;
    BuiltinModelIdentity active_builtin_identity_;
    // 261205_0002 S6: the served-model identity published by
    // RefreshActiveEngine. Only kOfficialStemKnown can publish an official
    // built-in stem; FamilyOnly, Unknown, and Absent publish an empty built-in
    // stem, while a user GGUF stem is preserved. Guarded by mutex_ like
    // active_name_ and read through GetActiveModelDisplay().
    std::string model_display_stem_;
    bool local_model_available_ = false;
    bool cloud_fallback_enabled_ = false;
    // REQ-043: engine_host.enabled gates the host-first routing inside
    // Translate(). Runtime-writable (main.cpp's engine-host settings
    // coordinator), so Translate() COPIES the block under mutex_ at request
    // time and uses the copy for the whole request (R1-11) — a concurrent
    // setter can then never mutate the block mid-request.
    EngineHostConfig engine_host_config_;

    // REQ-045 P4-3 (design §3b): the persisted OpenAI Compatible block that
    // drives the OpenAi serving leg of Translate(). Runtime-writable through
    // SetOpenAiConfig, so Translate() copies it under mutex_ at request time
    // (same R1-11 discipline as engine_host_config_).
    OpenAiConfig openai_config_;

    // 261203_0001 SP-4c: copied together under mutex_ into every request
    // snapshot. Scope selection happens per request from the live route.
    SystemPromptScopeState common_system_prompt_;
    SystemPromptScopeState local_system_prompt_;
    SystemPromptScopeState user_gguf_system_prompt_;

    // REQ-051 U-2: the user-model (.gguf) route's display stem ("" = pinned
    // Hy-MT2). Startup/runtime write from the GUI thread only (main.cpp's
    // engine-select coordinator); read by RefreshActiveEngine under mutex_.
    std::string user_model_stem_;

    float temperature_ = 0.0f;
    float top_p_ = 0.6f;
    int top_k_ = 20;
    float repetition_penalty_ = 1.0f; // v0.10.7 (U4/R2-C): shipped default is penalty-free greedy

    // REQ-043 (M6 T5): consecutive engine-host failures (the repair signal
    // getter above); guarded by mutex_ like the rest of the manager state and
    // written only through the two recorders above (R1-11). The
    // TranslationManager::LlamaEngine member is REMOVED with the embedded
    // engine.
    int host_fail_streak_ = 0;

    // REQ-R16: shutdown latch. Written via RequestCancel() without taking
    // either mutex (the point is to signal a thread that IS holding
    // translate_mutex_ inside a request), read by every Translate() leg -
    // std::atomic keeps all sides race-free.
    std::atomic<bool> cancel_requested_{false};
};

} // namespace emebalachat
