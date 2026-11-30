# Security

- Only Google OAuth 2.0 login; PKCE + `state`; secure HttpOnly `__Host-` cookies; `sameSite=lax`; CSRF double-submit `X-CSRF-Token`.
- TikTok/YouTube official OAuth 2.0; `state` + PKCE for TikTok; offline refresh; `access_token`/`refresh_token` encrypted **AES-256-GCM** (`TOKEN_ENCRYPTION_KEY`, 32-byte base64); no token leakage to frontend/worker.
- Secrets only in `.env` / `.docker/secrets` / CI secrets; `.env.example` has placeholders; `.gitignore` excludes `.env*`, keys, `config.local.json`; worker gets no DB/social/JWT secrets.
- Helmet security headers; strict CORS allowlist; CSRF; Zod/class-validator whitelist; no `forbidNonWhitelisted` bypass; JSON size limits; no stack traces in prod.
- Rate limiting `express-rate-limit` + Nginx `limit_req`/`limit_conn`; auth stricter; `limit_req_zone`; recommend **Cloudflare WAF + Bot Fight Mode + DDoS + real_ip** in front.
- Nginx reverse proxy; no public backend/worker ports; `internal` network; `no-new-privileges`; `cap_drop=ALL`; `read_only`; `tmpfs`.
- Worker no internet; no DB; read-only `input`; write-only `output`; path validation `..`/symlink; no shell string; `subtitles` paths safe cwd.
- DB least privilege; TLS; `scram-sha-256`; `FOR UPDATE SKIP LOCKED`; parameterized queries; `CSRF`; JWT short expiry; refresh rotation target.
- Scheduler `PUBLISH_MODE=mock` default; `PUBLISH_MODE=live` only with real official keys. No scraping; no bypass; no captcha; honest API errors; no additional per-post confirmation in live mode.
