import { Injectable, NotFoundException } from '@nestjs/common';
import { InjectRepository } from '@nestjs/typeorm';
import { Repository } from 'typeorm';
import { RenderQueueService } from '../jobs/render-queue.service';
import { Clip } from './clip.entity';
import { UpdateClipDto } from './update-clip.dto';

@Injectable()
export class ClipService {
  constructor(
    @InjectRepository(Clip) private readonly clips: Repository<Clip>,
    private readonly renderQueue: RenderQueueService,
  ) {}

  async list(userId: string): Promise<Clip[]> { return this.clips.find({ where: { userId }, order: { createdAt: 'DESC' } }); }
  async get(userId: string, id: string): Promise<Clip> {
    const clip = await this.clips.findOne({ where: { id, userId } });
    if (!clip) throw new NotFoundException('clip not found');
    return clip;
  }

  async update(userId: string, id: string, dto: UpdateClipDto): Promise<Clip> {
    const clip = await this.get(userId, id);
    const { rerender, webcamOffset, ...patch } = dto;
    Object.assign(clip, patch);
    if (typeof webcamOffset === 'number') clip.webcamOffsetSec = webcamOffset;
    const saved = await this.clips.save(clip);
    if (rerender) await this.rerender(userId, id);
    return saved;
  }

  async rerender(userId: string, id: string): Promise<{ ok: true; jobId: string }> {
    const clip = await this.get(userId, id);
    const outputPath = clip.filePath.replace(/\.mp4$/i, `.rerender-${Date.now()}.mp4`);
    const jobId = await this.renderQueue.publishRender({
      userId,
      clipId: clip.id,
      gameplayPath: clip.filePath, // backend must pass original source path in production; this renders from current artifact if source moved
      subtitlesPath: clip.editedVtt ?? clip.originalVtt ?? null,
      outputPath,
      startSec: clip.startSec,
      endSec: clip.endSec,
      durationSec: Math.max(0, clip.endSec - clip.startSec),
      layout: clip.layout || 'zalipalka',
      webcamPosition: clip.webcamPosition || 'top',
      subtitles: {
        enabled: true,
        fontName: clip.fontName,
        primaryColour: clip.primaryColour,
        outlineColour: clip.outlineColour,
        alignment: 5,
        marginV: 96,
        outline: 3,
      },
    });
    return { ok: true, jobId };
  }
}
