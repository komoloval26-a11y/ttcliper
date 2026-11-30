import { Injectable } from '@nestjs/common';
import { randomUUID } from 'crypto';
import { RedisService } from '../redis/redis.service';

export interface RenderJobPayload {
  userId: string;
  clipId?: string | null;
  tenantId?: string | null;
  gameplayPath: string;
  webcamPath?: string | null;
  subtitlesPath?: string | null;
  outputPath: string;
  coverPath?: string | null;
  startSec?: number;
  endSec?: number;
  durationSec?: number;
  layout?: string;
  webcamPosition?: string;
  width?: number;
  height?: number;
  gameHeight?: number;
  camHeight?: number;
  webcamHeight?: number;
  fps?: number;
  roundedCorners?: boolean;
  cornerRadius?: number;
  webcamShadow?: boolean;
  subtitles?: Record<string, unknown>;
}

@Injectable()
export class RenderQueueService {
  readonly queue = process.env.WORKER_QUEUE ?? 'tiktokcliper:jobs:render';
  readonly resultQueue = process.env.WORKER_RESULT_QUEUE ?? 'tiktokcliper:results';

  constructor(private readonly redis: RedisService) {}

  async publishRender(job: RenderJobPayload): Promise<string> {
    const id = randomUUID();
    const payload = {
      id,
      attempt: 1,
      tenantId: job.tenantId ?? job.userId,
      clipId: job.clipId ?? null,
      gameplayPath: job.gameplayPath,
      webcamPath: job.webcamPath ?? null,
      subtitlesPath: job.subtitlesPath ?? null,
      outputPath: job.outputPath,
      coverPath: job.coverPath ?? null,
      startSec: job.startSec ?? 0,
      endSec: job.endSec ?? 0,
      durationSec: job.durationSec ?? 0,
      layout: job.layout ?? 'zalipalka',
      webcamPosition: job.webcamPosition ?? 'top',
      width: job.width ?? 1080,
      height: job.height ?? 1920,
      gameHeight: job.gameHeight ?? 1344,
      camHeight: job.camHeight ?? job.webcamHeight ?? 576,
      webcamHeight: job.webcamHeight ?? job.camHeight ?? 576,
      fps: job.fps ?? 30,
      roundedCorners: job.roundedCorners ?? true,
      cornerRadius: job.cornerRadius ?? 32,
      webcamShadow: job.webcamShadow ?? true,
      subtitles: job.subtitles ?? { enabled: true, alignment: 5, marginV: 96, outline: 3, primaryColour: '&H00FFFFFF', outlineColour: '&H00000000' },
    };
    // Redis Streams. Worker C++ consumer uses XREADGROUP/XACK/dead-letter.
    await this.redis.client.xadd(this.queue, 'MAXLEN', '~', '10000', '*', 'payload', JSON.stringify(payload));
    return id;
  }

  async listenResults(onResult: (result: unknown) => Promise<void> | void): Promise<void> {
    // Reference consumer shape for backend result worker.
    // XREADGROUP GROUP backend results COUNT 10 BLOCK 1000 STREAMS tiktokcliper:results >
    const group = 'backend';
    try { await this.redis.client.xgroup('CREATE', this.resultQueue, group, '0', 'MKSTREAM'); } catch { /* exists */ }
    for (;;) {
      const res = await this.redis.client.xreadgroup('GROUP', group, 'backend', 'COUNT', '10', 'BLOCK', '1000', 'STREAMS', this.resultQueue, '>');
      if (!res) continue;
      const streams = res as [string, [string, string[]][]][];
      for (const [, entries] of streams) {
        for (const [id, fields] of entries) {
          const payloadIndex = fields.indexOf('payload');
          if (payloadIndex >= 0) await onResult(JSON.parse(fields[payloadIndex + 1]));
          await this.redis.client.xack(this.resultQueue, group, id);
        }
      }
    }
  }
}
