import { loginUrl } from '../api/client';

export default function LoginPage() {
  return (
    <main className="mx-auto flex min-h-screen max-w-md flex-col justify-center gap-6 p-8">
      <div>
        <h1 className="text-3xl font-bold">TiktokCliper</h1>
        <p className="mt-2 text-zinc-400">VOD → вертикальные TikTok-клипы. Только OAuth 2.0 Google.</p>
      </div>
      <a className="rounded-xl bg-white px-4 py-3 text-center font-semibold text-zinc-950 hover:bg-zinc-200" href={loginUrl()}>
        Войти через Google
      </a>
      <p className="text-xs text-zinc-500">Секреты хранятся на сервере. CSRF + Helmet + rate limit + HttpOnly cookies.</p>
    </main>
  );
}
