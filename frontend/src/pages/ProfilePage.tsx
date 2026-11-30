import { useEffect, useState } from 'react';
import { api } from '../api/client';

type Social = { id: string; platform: string; providerAccountId: string };

export default function ProfilePage() {
  const [accounts, setAccounts] = useState<Social[]>([]);
  useEffect(() => { api<Social[]>('/social/accounts').then(setAccounts).catch(() => setAccounts([])); }, []);
  return (
    <main className="mx-auto max-w-3xl p-8">
      <h1 className="mb-6 text-3xl font-bold">Profile</h1>
      <section className="space-y-3 rounded-2xl border border-zinc-800 bg-zinc-900 p-5">
        <h2 className="text-xl font-semibold">Соцсети</h2>
        <a className="block rounded-lg border border-zinc-700 px-4 py-3 hover:bg-zinc-800" href="/api/social/tiktok">Привязать TikTok</a>
        <a className="block rounded-lg border border-zinc-700 px-4 py-3 hover:bg-zinc-800" href="/api/social/youtube">Привязать YouTube</a>
        <ul className="mt-4 space-y-2 text-sm text-zinc-400">
          {accounts.map((a) => <li key={a.id}>{a.platform}: {a.providerAccountId}</li>)}
          {!accounts.length && <li>Аккаунты пока не привязаны.</li>}
        </ul>
      </section>
      <button
        className="mt-4 rounded-lg border border-red-500 px-4 py-2 text-red-300"
        onClick={async () => { await api('/auth/logout', { method: 'POST' }); window.location.href = '/'; }}
      >Выйти</button>
    </main>
  );
}
