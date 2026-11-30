import { useEffect, useState } from 'react';
import { useParams } from 'react-router-dom';
import { api } from '../api/client';

type Clip = {
  id: string;
  startSec: number; endSec: number; originalVtt?: string | null; editedVtt?: string | null;
  fontName: string; primaryColour: string; outlineColour: string; webcamPosition: string; webcamOffsetSec: number; layout: string; title?: string | null;
};

export default function EditorPage() {
  const { id } = useParams();
  const [clip, setClip] = useState<Clip | null>(null);
  const [editedVtt, setEditedVtt] = useState('');
  const [status, setStatus] = useState('');
  useEffect(() => {
    if (!id) return;
    api<Clip>(`/clips/${id}`).then((c) => { setClip(c); setEditedVtt(c.editedVtt ?? c.originalVtt ?? ''); }).catch((e) => setStatus(String(e)));
  }, [id]);
  if (!clip) return <main className="p-8">Загрузка… {status}</main>;
  const patch = async (extra: Record<string, unknown> = {}) => {
    setStatus('saving…');
    const body = {
      startSec: clip.startSec,
      endSec: clip.endSec,
      originalVtt: clip.originalVtt ?? '',
      editedVtt,
      fontName: clip.fontName,
      primaryColour: clip.primaryColour,
      outlineColour: clip.outlineColour,
      webcamPosition: clip.webcamPosition,
      webcamOffsetSec: clip.webcamOffsetSec,
      layout: clip.layout || 'zalipalka',
      title: clip.title ?? '',
      ...extra,
    };
    const saved = await api<Clip>(`/clips/${clip.id}`, { method: 'PATCH', body: JSON.stringify(body) });
    setClip(saved); setStatus('saved');
  };
  return (
    <main className="mx-auto max-w-5xl p-8">
      <h1 className="mb-4 text-3xl font-bold">Editor</h1>
      <video className="mx-auto mb-6 max-h-[50vh] rounded-2xl border border-zinc-800 bg-black" controls src={`/api/media/${clip.id}`} />
      <div className="grid gap-4 md:grid-cols-2">
        <label className="block text-sm">Начало (sec)<input className="mt-1 w-full rounded-lg border border-zinc-700 bg-zinc-900 p-2" type="number" step="0.01" value={clip.startSec} onChange={(e) => setClip({ ...clip, startSec: Number(e.target.value) })} /></label>
        <label className="block text-sm">Конец (sec)<input className="mt-1 w-full rounded-lg border border-zinc-700 bg-zinc-900 p-2" type="number" step="0.01" value={clip.endSec} onChange={(e) => setClip({ ...clip, endSec: Number(e.target.value) })} /></label>
        <label className="block text-sm">Шрифт<input className="mt-1 w-full rounded-lg border border-zinc-700 bg-zinc-900 p-2" value={clip.fontName} onChange={(e) => setClip({ ...clip, fontName: e.target.value })} /></label>
        <label className="block text-sm">Цвет текста<input className="mt-1 w-full rounded-lg border border-zinc-700 bg-zinc-900 p-2" value={clip.primaryColour} onChange={(e) => setClip({ ...clip, primaryColour: e.target.value })} /></label>
        <label className="block text-sm">Цвет обводки<input className="mt-1 w-full rounded-lg border border-zinc-700 bg-zinc-900 p-2" value={clip.outlineColour} onChange={(e) => setClip({ ...clip, outlineColour: e.target.value })} /></label>
        <label className="block text-sm">Вебка<select className="mt-1 w-full rounded-lg border border-zinc-700 bg-zinc-900 p-2" value={clip.webcamPosition} onChange={(e) => setClip({ ...clip, webcamPosition: e.target.value })}><option value="top">Сверху 30%</option><option value="bottom">Снизу</option></select></label>
        <label className="block text-sm md:col-span-2">Сдвиг вебки sec<input className="mt-1 w-full rounded-lg border border-zinc-700 bg-zinc-900 p-2" type="number" step="0.01" value={clip.webcamOffsetSec} onChange={(e) => setClip({ ...clip, webcamOffsetSec: Number(e.target.value) })} /></label>
      </div>
      <label className="mt-6 block text-sm">WebVTT субтитры<textarea className="mt-1 h-72 w-full rounded-xl border border-zinc-700 bg-zinc-900 p-3 font-mono" value={editedVtt} onChange={(e) => setEditedVtt(e.target.value)} /></label>
      <div className="mt-4 flex gap-3">
        <button className="rounded-lg bg-emerald-500 px-4 py-2 font-semibold text-zinc-950" onClick={() => patch()}>Сохранить</button>
        <button className="rounded-lg border border-emerald-500 px-4 py-2" onClick={() => patch({ rerender: true })}>Сохранить + перерендер</button>
      </div>
      <p className="mt-3 text-sm text-zinc-400">{status}</p>
    </main>
  );
}
