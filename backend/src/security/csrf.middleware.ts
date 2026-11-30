import { randomBytes } from 'crypto';
import { NextFunction, Request, Response } from 'express';

const COOKIE = '__Host-tiktokcliper_csrf';
const HEADER = 'x-csrf-token';
const UNSAFE = new Set(['POST', 'PUT', 'PATCH', 'DELETE']);

function parseCookies(req: Request): Record<string, string> {
  const result: Record<string, string> = {};
  for (const part of (req.headers.cookie ?? '').split(';')) {
    const [k, ...v] = part.trim().split('=');
    if (k) result[k] = decodeURIComponent(v.join('='));
  }
  return result;
}

export function csrfMiddleware(req: Request, res: Response, next: NextFunction): void {
  const cookies = parseCookies(req);
  let token = cookies[COOKIE];
  if (!token) {
    token = randomBytes(32).toString('base64url');
    res.cookie(COOKIE, token, {
      httpOnly: false,
      secure: process.env.NODE_ENV === 'production',
      sameSite: 'lax',
      path: '/',
      maxAge: 24 * 60 * 60 * 1000,
    });
  }

  // CSRF protects cookie-based auth. Bearer-token API calls still receive token support,
  // and all unsafe methods must send X-CSRF-Token matching the non-HttpOnly cookie.
  if (UNSAFE.has(req.method.toUpperCase())) {
    const header = req.header(HEADER);
    const auth = req.header('authorization') ?? '';
    const cookieAuth = !!cookies['__Host-tiktokcliper_access'];
    if ((cookieAuth || true) && (!header || header !== token)) {
      res.status(403).json({ statusCode: 403, message: 'CSRF token invalid or missing' });
      return;
    }
    void auth; // bearer JWT APIs are still CSRF-safe, but token is required above for uniform hardening
  }
  next();
}
