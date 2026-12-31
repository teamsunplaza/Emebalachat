# Emebala Chat Anonymous Telemetry Collector (isolated Worker)

Status: **not deployed**. The client ships in v0.10.14 with the endpoint dark
(activation deferred until the WAF rate-limit protection is confirmed;
decisions.md 2026-12-26 D2). Until then the client's failure handling is
fail-silent: an offline / 429 / 5xx / 404 ping changes nothing locally.

## Endpoint contract

- URL: `POST https://telemetry.emebala.org/v1/ping` (compile-time fixed in
  `src/telemetry_payload.hpp`; never configurable at runtime).
- Request: `Content-Type: application/json` only, and a valid
  `Content-Length` header `<= 1024` is REQUIRED before the body is read
  (`413` on a missing / invalid / over-cap length), body <= 1024 bytes.
- Schema: `schema: 1` exact allowlist (the same builder as the client preview,
  `src/telemetry_payload.cpp::BuildTelemetryPayload`):

```json
{
  "schema": 1,
  "app": "emebala-chat",
  "app_ver": "0.10.14",
  "utc_date": "2026-12-26",
  "os_family": "win11",
  "gpu_class": "cuda_used",
  "engine_mode": "auto",
  "providers": { "local_builtin": 1, "user_gguf": 0, "google": 0, "openai_compat": 1 },
  "builtin_model": "hy-mt3-1.8b-q8_0",
  "user_gguf_bucket": "none",
  "openai_provider_class": "other_https"
}
```

Responses: `204` recorded, `400` malformed / any extra or missing key (the
validator is `additionalProperties: false`), `405` any method other than POST,
`404` any path other than `/v1/ping`, `413` missing / invalid `Content-Length`
or body over 1024 bytes, `503` the `TELEMETRY_AE` binding is missing, `401`
the shared-token gate refused the request (see Auth below), `429` the
per-client daily write cap is exhausted (with `Retry-After: 3600`). No
`Access-Control-Allow-Origin` header is ever emitted.

## Auth, write cap and deployment contract (261231_P2 FIX-055)

- **Shared-token gate (enforced only when bound).** The Worker reads the
  `TELEMETRY_TOKEN` secret binding. When it is set, every `POST /v1/ping` must
  present the matching `x-emebala-token` header; the compare is constant-time
  (`constantTimeEqual`) and a missing/empty/wrong header answers `401` before
  the body is read. When the binding is ABSENT the Worker accepts the write
  (the shipped v0.10.14 client does not send the header yet) and flags the
  `204` response with `x-emebala-auth-warning: TELEMETRY_TOKEN-unbound`.
  `TELEMETRY_DEBUG=1` in the Worker env is the local-dev bypass. Because the
  shipped client sends no token header, binding the token WITHOUT shipping a
  client that sends `x-emebala-token` would 401 every ping; the client-side
  header is a separate change (telemetry_client.cpp is not modified by this
  fix). Resolution for now: enforce-only-when-bound + the warning header.
- **Production MUST bind the token** (`wrangler secret put TELEMETRY_TOKEN`)
  and ship a client that sends `x-emebala-token`; until both land the token
  gate is a no-op that only warns. The token is a bot deterrent shipped in the
  client (not a secret); never log its value.
- **Per-client daily write cap.** `DAILY_WRITE_CAP_PER_CLIENT = 120` writes
  per `CF-Connecting-IP` per UTC day, counted in-isolate (best-effort; the
  Worker contract forbids KV/D1/R2), counted only after payload validation.
  Past the cap: `429` + `Retry-After: 3600`, no data point written. The IP is
  used as a transient map key only and is never stored in a data point.
- **WAF precondition is unchanged:** the Cloudflare Free-plan rate-limit rule
  (1 rule, 10 s period, 10 s block) is a hard activation precondition; the
  Worker cap is an application-level backstop, not a replacement.

Deployment order: (1) bind `TELEMETRY_TOKEN` + deploy the header-sending
client together, or accept the warning and bind the token before any public
announcement; (2) enable the WAF rule; (3) run the smoke tests below
(including `401` on a wrong token once bound, and the warning header absent
once bound).

## Isolation (SEC-05)

- Own Worker, own custom domain (`telemetry.emebala.org`), own dataset
  (`emebala_telemetry`).
- **No KV binding at all**, and specifically NEVER Emebala Reader's
  `RATE_LIMIT_KV` (Free tier: 1,000 writes/day, fail-closed; sharing it would
  knock out login for every Emebala app).
- The Worker stores **no IP address, no User-Agent, no identifier**: it writes
  one Analytics Engine data point with a constant sampling index
  (`emebala_telemetry`), nine allowlisted dimension blobs and five doubles.
- Cloudflare Analytics Engine adds an event timestamp to each point. The
  product copy discloses this and its 3-month retention: the consent modal's
  legal line carries processor (Cloudflare, Inc.), cross-border (US/global
  edge), the Analytics Engine event timestamp + 3-month retention, the
  withdrawal path (Settings -> Account & Privacy) and the contact address; the
  Hub Tab 4 description repeats the processor / cross-border / retention /
  contact / withdrawal disclosures; the consent body carries the
  "unless the data schema changes" clause for the one-time prompt. The WAF rule
  is the only edge rate limit (Free plan: one rule, 10 s period, 10 s block;
  the Worker enforces POST-only and the required Content-Length itself).

## Cloudflare Free-plan WAF limits

- Free plan allows **one** rate-limiting rule with a fixed 10-second period and
  10-second block (`5 POST / 10s / IP -> block 10s` style). The rule cannot
  match on HTTP method on Free; the Worker itself enforces POST-only (405,
  never writes).
- A 1-minute period / 10-minute block rule requires Cloudflare Pro or higher.
- The WAF rule is the only edge rate limit; there is no KV-based counter.

## Activation checklist (do these in order, then flip the client copy only if needed)

1. Confirm the `emebala.org` zone exists in the target Cloudflare account and
   replace the commented `account_id` placeholder in `wrangler.toml`.
2. Create the Analytics Engine dataset binding `TELEMETRY_AE` ->
   `emebala_telemetry` (declared in `wrangler.toml`).
3. Configure the zone WAF rate-limit rule for `telemetry.emebala.org/v1/ping`
   within the Free-plan limits above (1 rule, 10 s period, 10 s block). Confirm
   the rule is active in the dashboard.
4. Dry run: `npx wrangler deploy --dry-run` from this folder; review the bundle
   has no KV/D1/R2 bindings.
5. Deploy: `npx wrangler deploy`. Confirm DNS/TLS for
   `telemetry.emebala.org` resolves to this Worker.
6. Smoke test (never from a user machine without consent):
   - valid schema-1 body -> `204`;
   - body with one extra key -> `400`;
   - `GET /v1/ping` -> `405`;
   - body > 1024 bytes -> `413`;
   - `utc_date` two days away -> `400`;
   - with `TELEMETRY_TOKEN` bound: wrong/missing `x-emebala-token` -> `401`,
     matching header -> `204` with NO `x-emebala-auth-warning` header;
   - with the binding absent: `204` carries
     `x-emebala-auth-warning: TELEMETRY_TOKEN-unbound` (must be fixed before
     public activation).
7. Verify one Analytics Engine point appears with only the allowlisted blobs
   and doubles (no IP / User-Agent columns).
8. Observe 24-48 h of traffic: confirm no 5xx/429 storm (the client never
   retries in-session and caps at one ping per UTC day per install).

Until steps 1-7 pass, keep the Worker undeployed (`telemetry/` is code only;
this unit did not deploy anything).
