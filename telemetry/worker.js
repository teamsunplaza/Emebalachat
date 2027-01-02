// Emebala Chat anonymous telemetry collector (schema 1)
// 261226_0001 Wave 4a Unit G (T4a telemetry, blueprint §4.4 / decisions.md D2)
//
// ISOLATED WORKER: own custom domain (telemetry.emebala.org). It has NO KV
// namespace, NO D1, NO R2 and NEVER touches Emebala_Reader's RATE_LIMIT_KV
// (Reader's Free-tier KV is fail-closed at 1,000 writes/day; sharing it would
// knock out login across Emebala apps).
//
// Contract:
//   * POST /v1/ping only, Content-Type: application/json only;
//   * body <= 1024 bytes, exact schema-1 allowlist (additionalProperties:false
//     -> 400 on ANY extra key, missing key, wrong type or unknown enum);
//   * utc_date must be within +-1 day of server UTC;
//   * writes ONE Analytics Engine data point to the `emebala_telemetry`
//     dataset: a constant sampling index, the allowlisted dimension blobs and
//     0/1 doubles only. No IP, no User-Agent, no identifier is stored by this
//     Worker; Analytics Engine adds its own event timestamp, which the privacy
//     copy discloses (3-month retention);
//   * no Access-Control-Allow-Origin header;
//   * 204 on success, fail-silent-friendly status codes otherwise.
//
// 261231_P2 FIX-055 (deployment precondition, revised): the shared-token
// gate is ENFORCED-ONLY-WHEN-BOUND. When `TELEMETRY_TOKEN` is bound in the
// Worker environment every request must present the matching
// `x-emebala-token` header (constant-time compare; 401 otherwise). When the
// binding is ABSENT the Worker accepts writes (the shipped v0.10.14 client
// does not send the header yet) but flags the response with
// `x-emebala-auth-warning: TELEMETRY_TOKEN-unbound` — production deployment
// MUST bind the token (see README.md) and pair it with the WAF rule.
// `TELEMETRY_DEBUG === "1"` is the local-dev bypass. The token is a bot
// deterrent shipped in the client, not a secret, so its value is never
// logged. A per-client per-UTC-day write cap (in-isolate, best-effort: no
// KV/D1/R2 by contract) answers 429 past the cap. Both failure codes are
// already fail-silent on the client (the ping is an optional no-op).
//
// NOT DEPLOYED in the v0.10.14 code unit: activation waits for the WAF rate
// limit confirmation (see README.md). The client treats every failure as a
// silent no-op.

const MAX_BODY_BYTES = 1024;
// 261231_P2 FIX-055: shared token header + per-client daily write cap.
const AUTH_TOKEN_HEADER = "x-emebala-token";
const AUTH_WARNING_HEADER = "x-emebala-auth-warning";
const AUTH_UNBOUND_WARNING = "TELEMETRY_TOKEN-unbound";
const DAILY_WRITE_CAP_PER_CLIENT = 120;
const ALLOWED_KEYS = [
  "schema",
  "app",
  "app_ver",
  "utc_date",
  "os_family",
  "gpu_class",
  "engine_mode",
  "providers",
  "builtin_model",
  "user_gguf_bucket",
  "openai_provider_class",
];
const ALLOWED_PROVIDER_KEYS = [
  "local_builtin",
  "user_gguf",
  "google",
  "openai_compat",
];
const OS_FAMILIES = ["win10", "win11", "other"];
const GPU_CLASSES = ["cuda_used", "vulkan_used", "cpu_only", "unknown"];
const ENGINE_MODES = ["auto", "local", "google", "openai", "user_gguf"];
const BUILTIN_MODELS = [
  "hy-mt3-1.8b-q8_0",
  "hy-mt2-1.8b-q8_0",
  "builtin-family-only",
  "builtin-absent",
  "builtin-unknown",
];
const USER_GGUF_BUCKETS = [
  "none",
  "custom_lt_2gb",
  "custom_2_5gb",
  "custom_gt_5gb",
  "custom_unknown",
];
const OPENAI_PROVIDER_CLASSES = [
  "none",
  "openai_official",
  "anthropic_compat",
  "google_gemini_compat",
  "openrouter",
  "local_loopback",
  "other_https",
  "other_http",
];

const APP_VER_RE = /^[0-9A-Za-z._-]{1,32}$/;
const UTC_DATE_RE = /^(\d{4})-(\d{2})-(\d{2})$/;

function plainResponse(status, extraHeaders) {
  return new Response(null, {
    status,
    headers: { "Cache-Control": "no-store", ...(extraHeaders || {}) },
  });
}

// 261231_P2 FIX-055: constant-time string compare (no early exit on the first
// differing byte). Pure and exported so the Node test pins it directly; a
// length mismatch is folded into the accumulator instead of short-circuiting.
function constantTimeEqual(a, b) {
  if (typeof a !== "string" || typeof b !== "string") return false;
  const len = Math.max(a.length, b.length);
  let diff = a.length ^ b.length;
  for (let i = 0; i < len; ++i) {
    const ca = i < a.length ? a.charCodeAt(i) : 0;
    const cb = i < b.length ? b.charCodeAt(i) : 0;
    diff |= ca ^ cb;
  }
  return diff === 0;
}

// 261231_P2 FIX-055 (revised): true when the environment carries a non-empty
// TELEMETRY_TOKEN binding. The gate is enforced ONLY when this holds.
function tokenBindingPresent(env) {
  return !!env && typeof env.TELEMETRY_TOKEN === "string" && env.TELEMETRY_TOKEN.length > 0;
}

// 261231_P2 FIX-055 (revised): the shared-token gate.
//   * TELEMETRY_DEBUG === "1"            -> local-dev bypass (never production);
//   * no TELEMETRY_TOKEN binding         -> accept (unbound deployment) and the
//                                           response carries the warning header;
//   * binding present                    -> the presented header must equal the
//                                           bound token in constant time (401
//                                           otherwise: an empty/missing header
//                                           fails).
function authorizeRequest(request, env) {
  if (env && env.TELEMETRY_DEBUG === "1") return true;
  if (!tokenBindingPresent(env)) return true; // enforced-only-when-bound
  const presented = request.headers.get(AUTH_TOKEN_HEADER);
  if (presented === null || presented.length === 0) return false;
  return constantTimeEqual(presented, env.TELEMETRY_TOKEN);
}

// 261231_P2 FIX-055: the extra response headers a SUCCESSFUL write carries.
// An unbound deployment (no TELEMETRY_TOKEN) is accepted but flagged so the
// activation smoke test can see it; a bound deployment adds nothing.
function authWarningHeaders(env) {
  if (tokenBindingPresent(env)) return undefined;
  const headers = {};
  headers[AUTH_WARNING_HEADER] = AUTH_UNBOUND_WARNING;
  return headers;
}

// 261231_P2 FIX-055: per-client, per-UTC-day write counter (in-isolate only;
// the Worker contract forbids KV/D1/R2 here so this is best-effort memory and
// resets on isolate recycle). Returns the count AFTER this write, or the cap+1
// when the client is already at/over the cap (the caller answers 429).
//
// 270101 W1R-Map-bound (readiness Map-bound finding): the Map is BOUNDED —
// every write first evicts entries recorded for a different UTC date (a stale
// date can only grow the map), and a full map at the hard cap evicts its
// OLDEST entry (Map insertion order) before the insert — never a full clear,
// so one attacker cannot reset every client's same-day counter (270101
// security review R-04).
const dailyWriteCounts = new Map();
const DAILY_WRITE_COUNT_MAX_KEYS = 10000;

function bumpDailyWriteCount(clientKey, utcDate, cap) {
  const date = String(utcDate || "");
  const key = String(clientKey || "unknown") + "|" + date;
  // Evict every entry whose date differs from THIS write's date (O(n), n is
  // hard-capped below, so the walk stays bounded too).
  if (dailyWriteCounts.size > 0) {
    for (const existing of dailyWriteCounts.keys()) {
      const sep = existing.indexOf("|");
      if (sep === -1 || existing.slice(sep + 1) !== date) {
        dailyWriteCounts.delete(existing);
      }
    }
  }
  const current = dailyWriteCounts.get(key) || 0;
  if (current >= cap) return current + 1;
  if (!dailyWriteCounts.has(key) && dailyWriteCounts.size >= DAILY_WRITE_COUNT_MAX_KEYS) {
    // Hard cap: evict the oldest entry (insertion order) — memory-safe
    // WITHOUT wiping other clients' same-day counters.
    const oldest = dailyWriteCounts.keys().next();
    if (!oldest.done) dailyWriteCounts.delete(oldest.value);
  }
  dailyWriteCounts.set(key, current + 1);
  return current + 1;
}

function resetDailyWriteCountsForTest() {
  dailyWriteCounts.clear();
}

function isPlainObject(value) {
  return (
    value !== null &&
    typeof value === "object" &&
    !Array.isArray(value) &&
    Object.getPrototypeOf(value) === Object.prototype
  );
}

function hasExactKeys(obj, allowed) {
  const keys = Object.keys(obj);
  if (keys.length !== allowed.length) return false;
  for (const key of keys) {
    if (!allowed.includes(key)) return false;
  }
  for (const key of allowed) {
    if (!Object.prototype.hasOwnProperty.call(obj, key)) return false;
  }
  return true;
}

function parseUtcDateMs(text) {
  const m = UTC_DATE_RE.exec(text);
  if (!m) return null;
  const year = Number(m[1]);
  const month = Number(m[2]);
  const day = Number(m[3]);
  if (month < 1 || month > 12 || day < 1 || day > 31) return null;
  const ms = Date.UTC(year, month - 1, day);
  const check = new Date(ms);
  if (
    check.getUTCFullYear() !== year ||
    check.getUTCMonth() !== month - 1 ||
    check.getUTCDate() !== day
  ) {
    return null;
  }
  return ms;
}

// Returns a normalized copy of the payload, or null when ANY rule fails.
function validatePayload(value, nowMs) {
  if (!isPlainObject(value)) return null;
  if (!hasExactKeys(value, ALLOWED_KEYS)) return null;
  if (value.schema !== 1) return null;
  if (value.app !== "emebala-chat") return null;
  if (typeof value.app_ver !== "string" || !APP_VER_RE.test(value.app_ver)) {
    return null;
  }
  if (typeof value.utc_date !== "string") return null;
  const dateMs = parseUtcDateMs(value.utc_date);
  if (dateMs === null) return null;
  const dayMs = 24 * 60 * 60 * 1000;
  // Compare against the SERVER'S UTC DATE (midnight), not the current
  // instant: a client date one day behind must stay valid all day long.
  const now = new Date(nowMs);
  const todayMs = Date.UTC(now.getUTCFullYear(), now.getUTCMonth(), now.getUTCDate());
  if (Math.abs(dateMs - todayMs) > dayMs) return null; // +-1 day of server UTC date
  if (!OS_FAMILIES.includes(value.os_family)) return null;
  if (!GPU_CLASSES.includes(value.gpu_class)) return null;
  if (!ENGINE_MODES.includes(value.engine_mode)) return null;
  if (!isPlainObject(value.providers)) return null;
  if (!hasExactKeys(value.providers, ALLOWED_PROVIDER_KEYS)) return null;
  for (const key of ALLOWED_PROVIDER_KEYS) {
    const flag = value.providers[key];
    if (flag !== 0 && flag !== 1) return null;
  }
  if (!BUILTIN_MODELS.includes(value.builtin_model)) return null;
  if (!USER_GGUF_BUCKETS.includes(value.user_gguf_bucket)) return null;
  if (!OPENAI_PROVIDER_CLASSES.includes(value.openai_provider_class)) return null;
  return {
    schema: 1,
    app: "emebala-chat",
    app_ver: value.app_ver,
    utc_date: value.utc_date,
    os_family: value.os_family,
    gpu_class: value.gpu_class,
    engine_mode: value.engine_mode,
    providers: {
      local_builtin: value.providers.local_builtin,
      user_gguf: value.providers.user_gguf,
      google: value.providers.google,
      openai_compat: value.providers.openai_compat,
    },
    builtin_model: value.builtin_model,
    user_gguf_bucket: value.user_gguf_bucket,
    openai_provider_class: value.openai_provider_class,
  };
}

function recordPoint(env, payload) {
  if (!env || !env.TELEMETRY_AE || typeof env.TELEMETRY_AE.writeDataPoint !== "function") {
    return false;
  }
  // Constant sampling index (<= 32 bytes), allowlisted dimensions ONLY.
  env.TELEMETRY_AE.writeDataPoint({
    indexes: ["emebala_telemetry"],
    blobs: [
      payload.app,
      payload.app_ver,
      payload.utc_date,
      payload.os_family,
      payload.gpu_class,
      payload.engine_mode,
      payload.builtin_model,
      payload.user_gguf_bucket,
      payload.openai_provider_class,
    ],
    doubles: [
      payload.schema,
      payload.providers.local_builtin,
      payload.providers.user_gguf,
      payload.providers.google,
      payload.providers.openai_compat,
    ],
  });
  return true;
}

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    if (url.pathname !== "/v1/ping") {
      return plainResponse(404);
    }
    if (request.method !== "POST") {
      return plainResponse(405, { Allow: "POST" });
    }
    // 261231_P2 FIX-055 (revised): shared-token gate BEFORE the body is read.
    // 401 on a missing/wrong token while TELEMETRY_TOKEN is bound; an unbound
    // deployment accepts and flags the response (authWarningHeaders below).
    // CF-Connecting-IP is the per-client cap key; it is never stored in a data
    // point (the payload allowlist has no IP field).
    if (!authorizeRequest(request, env)) {
      return plainResponse(401);
    }
    const clientKey = request.headers.get("cf-connecting-ip") || "unknown";
    const contentType = (request.headers.get("content-type") || "")
      .split(";")[0]
      .trim()
      .toLowerCase();
    if (contentType !== "application/json") {
      return plainResponse(400);
    }
    // Require an explicit, valid Content-Length <= 1024 BEFORE reading the body
    // (remediation security MEDIUM). Missing, non-integer, non-positive or
    // over-cap length -> 413 and the body is never read; the post-read byte
    // check below stays as defense in depth.
    const declaredLength = request.headers.get("content-length");
    if (declaredLength === null) return plainResponse(413);
    const declared = Number(declaredLength);
    if (!Number.isInteger(declared) || declared <= 0 || declared > MAX_BODY_BYTES) {
      return plainResponse(413);
    }
    let buffer;
    try {
      buffer = await request.arrayBuffer();
    } catch {
      return plainResponse(400);
    }
    if (buffer.byteLength === 0) return plainResponse(400);
    if (buffer.byteLength > MAX_BODY_BYTES) return plainResponse(413);
    let parsed;
    try {
      parsed = JSON.parse(new TextDecoder("utf-8", { fatal: true }).decode(buffer));
    } catch {
      return plainResponse(400);
    }
    const nowMs = Date.now();
    const payload = validatePayload(parsed, nowMs);
    if (payload === null) return plainResponse(400);
    // 261231_P2 FIX-055: per-client daily write cap (in-isolate, best-effort).
    // Counted only after the payload passed validation so junk bodies cannot
    // burn the client's budget; a valid ping past the cap answers 429 and does
    // NOT write a data point.
    const utcDate = new Date(nowMs).toISOString().slice(0, 10);
    if (bumpDailyWriteCount(clientKey, utcDate, DAILY_WRITE_CAP_PER_CLIENT) >
        DAILY_WRITE_CAP_PER_CLIENT) {
      return plainResponse(429, { "Retry-After": "3600" });
    }
    if (!recordPoint(env, payload)) {
      // Missing binding is an operator error; answer 503 so the client's
      // fail-silent path swallows it and nothing is lost locally.
      return plainResponse(503);
    }
    return plainResponse(204, authWarningHeaders(env));
  },
};

export {
  validatePayload,
  constantTimeEqual,
  tokenBindingPresent,
  authorizeRequest,
  authWarningHeaders,
  bumpDailyWriteCount,
  resetDailyWriteCountsForTest,
  DAILY_WRITE_CAP_PER_CLIENT,
  AUTH_TOKEN_HEADER,
  AUTH_WARNING_HEADER,
  AUTH_UNBOUND_WARNING,
};
