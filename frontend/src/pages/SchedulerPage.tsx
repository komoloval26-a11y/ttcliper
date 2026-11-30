import { useEffect, useState } from 'react';
import { api } from '../api/client';

type Clip = { id: string; title?: string | null };
type Scheduled = { id: string; title: string; platform: string; scheduledAt: string; status: string; publishedUrl?: string | null };

export default function SchedulerPage() {
  const [clips, setClips] = useState<Clip[]>([]);
  const [posts, setPosts] = useState<Scheduled[]>([]);
  const [form, setForm] = useState({ clipId: '', platform: 'tiktok', title: '', description: '', tags: '', scheduledAt: '', timezone: 'UTC' });
  const load = () => { api<Clip[]>('/clips').then(setClips).catch(() => {}); api<Scheduled[]>('/scheduled-posts').then(setPosts).catch(() => {}); };
  useEffect(load, []);
  const submit = async (e: React.FormEvent) => {
    e.preventDefault();
    await api('/scheduled-posts', { method: 'POST', body: JSON.stringify({ ...form, tags: form.tags.split(',').map((t) => t.trim()).filter(Boolean), scheduledAt: new Date(form.scheduledAt).toISOString() }) });
    setForm({ ...form, title: '', description: '', tags: '', scheduledAt: '' });
    load();
  };
  return (
    <main className="mx-auto max-w-4xl p-8">
      <h1 className="mb-6 text-3xl font-bold">Scheduler</h1>
      <form onSubmit={submit} className="grid gap-3 rounded-2xl border border-zinc-800 bg-zinc-900 p-5 md:grid-cols-2">
        <select className="rounded-lg border border-zinc-700 bg-zinc-950 p-2" value={form.clipId} onChange={(e) => setForm({ ...form, clipId: e.target.value })} required><option value="">Клип…</option>{clips.map((c) => <option key={c.id} value={c.id}>{c.title ?? c.id}</option>)}</select>
        <select className="rounded-lg border border-zinc-700 bg-zinc-950 p-2" value={form.platform} onChange={(e) => setForm({ ...form, platform: e.target.value })}><option value="tiktok">TikTok</option><option value="youtube">YouTube Shorts</option></select>
        <input className="rounded-lg border border-zinc-700 bg-zinc-950 p-2" placeholder="Название" value={form.title} onChange={(e) => setForm({ ...form, title: e.target.value })} required />
        <input className="rounded-lg border border-zinc-700 bg-zinc-950 p-2" placeholder="Хештеги через запятую" value={form.tags} onChange={(e) => setForm({ ...form, tags: e.target.value })} />
        <textarea className="rounded-lg border border-zinc-700 bg-zinc-950 p-2 md:col-span-2" placeholder="Описание" value={form.description} onChange={(e) => setForm({ ...form, description: e.target.value })} />
        <input className="rounded-lg border border-zinc-700 bg-zinc-950 p-2" type="datetime-local" value={form.scheduledAt} onChange={(e) => setForm({ ...form, scheduledAt: e.target.value })} required />
        <input className="rounded-lg border border-zinc-700 bg-zinc-950 p-2" placeholder="Timezone" value={form.timezone} onChange={(e) => setForm({ ...form, timezone: e.target.value })} />
        <button className="rounded-lg bg-emerald-500 px-4 py-2 font-semibold text-zinc-950 md:col-span-2" type="submit">Запланировать</button>
      </form>
      <ul className="mt-6 space-y-2">
        {posts.map((p) => <li key={p.id} className="rounded-xl border border-zinc-800 p-3">{p.title} · {p.platform} · {new Date(p.scheduledAt).toLocaleString()} · <b>{p.status}</b>{p.publishedUrl ? ` · ${p.publishedUrl}` : ''}</li>)}
      </ul>
    </main>
  );
}
