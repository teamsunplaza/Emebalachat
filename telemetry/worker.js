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
// NOT DEPLOYED in the v0.10.14 code unit: activation waits for the WAF rate
// limit confirmation (see README.md). The client treats every failure as a
// silent no-op.

const MAX_BODY_BYTES = 1024;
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
    const payload = validatePayload(parsed, Date.now());
    if (payload === null) return plainResponse(400);
    if (!recordPoint(env, payload)) {
      // Missing binding is an operator error; answer 503 so the client's
      // fail-silent path swallows it and nothing is lost locally.
      return plainResponse(503);
    }
    return plainResponse(204);
  },
};

export { validatePayload };
