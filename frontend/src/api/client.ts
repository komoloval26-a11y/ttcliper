const API_BASE = import.meta.env.VITE_API_BASE_URL ?? '/api';

function readCookie(name: string): string | null {
  const raw = document.cookie.split(';').map((s) => s.trim());
  for (const part of raw) {
    const [k, ...v] = part.split('=');
    if (k === name) return decodeURIComponent(v.join('='));
  }
  return null;
}

async function csrfToken(): Promise<string> {
  const existing = readCookie('__Host-tiktokcliper_csrf');
  if (existing) return existing;
  await fetch(`${API_BASE}/auth/csrf`, { credentials: 'include' });
  return readCookie('__Host-tiktokcliper_csrf') ?? '';
}

export async function api<T>(path: string, init: RequestInit = {}): Promise<T> {
  const method = (init.method ?? 'GET').toUpperCase();
  const headers = new Headers(init.headers);
  if (init.body && !headers.has('Content-Type')) headers.set('Content-Type', 'application/json');
  if (['POST', 'PATCH', 'PUT', 'DELETE'].includes(method)) {
    headers.set('X-CSRF-Token', await csrfToken());
  }
  const res = await fetch(`${API_BASE}${path}`, { ...init, headers, credentials: 'include' });
  if (!res.ok) {
    const text = await res.text();
    throw new Error(text || `${res.status} ${res.statusText}`);
  }
  if (res.status === 204) return undefined as T;
  return (await res.json()) as T;
}

export function loginUrl(): string { return `${API_BASE}/auth/google`; }
