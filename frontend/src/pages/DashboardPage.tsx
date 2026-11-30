import { useEffect, useState } from 'react';
import { Link } from 'react-router-dom';
import { api } from '../api/client';

type Clip = { id: string; filePath: string; title?: string | null; score?: number; startSec: number; endSec: number; createdAt: string };

export default function DashboardPage() {
  const [clips, setClips] = useState<Clip[]>([]);
  const [error, setError] = useState('');
  useEffect(() => { api<Clip[]>('/clips').then(setClips).catch((e) => setError(String(e))); }, []);
  return (
    <main className="mx-auto max-w-6xl p-8">
      <div className="mb-6 flex items-center justify-between">
        <h1 className="text-3xl font-bold">Dashboard</h1>
        <nav className="flex gap-3 text-sm">
          <Link className="rounded-lg border border-zinc-700 px-3 py-2" to="/profile">Profile</Link>
          <Link className="rounded-lg border border-zinc-700 px-3 py-2" to="/scheduler">Scheduler</Link>
        </nav>
      </div>
      {error && <p className="text-red-400">{error}</p>}
      <div className="grid gap-4 md:grid-cols-2 lg:grid-cols-3">
        {clips.map((clip) => (
          <article key={clip.id} className="rounded-2xl border border-zinc-800 bg-zinc-900 p-4">
            <h2 className="font-semibold">{clip.title ?? 'Untitled clip'}</h2>
            <p className="text-sm text-zinc-400">{clip.startSec.toFixed(2)}–{clip.endSec.toFixed(2)} sec</p>
            <Link className="mt-4 inline-block rounded-lg bg-emerald-500 px-3 py-2 font-medium text-zinc-950" to={`/editor/${clip.id}`}>Open editor</Link>
          </article>
        ))}
      </div>
      {!clips.length && !error && <p className="text-zinc-400">Пока нет клипов. Бэкенд добавит их после рендера C++ worker.</p>}
    </main>
  );
}
