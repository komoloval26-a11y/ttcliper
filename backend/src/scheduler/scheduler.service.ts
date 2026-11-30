import { Injectable, Logger } from '@nestjs/common';
import { Cron, CronExpression } from '@nestjs/schedule';
import { InjectRepository } from '@nestjs/typeorm';
import { InjectDataSource } from '@nestjs/typeorm';
import { DataSource, Repository } from 'typeorm';
import { Clip } from '../clips/clip.entity';
import { ScheduledPost } from './scheduled-post.entity';
import { PublisherService } from './publisher.service';

@Injectable()
export class SchedulerService {
  private readonly logger = new Logger(SchedulerService.name);
  private running = false;

  constructor(
    @InjectRepository(ScheduledPost) private readonly posts: Repository<ScheduledPost>,
    @InjectRepository(Clip) private readonly clips: Repository<Clip>,
    @InjectDataSource() private readonly dataSource: DataSource,
    private readonly publisher: PublisherService,
  ) {}

  @Cron(CronExpression.EVERY_MINUTE)
  async processDue(): Promise<void> {
    if (this.running) return;
    if (process.env.SCHEDULER_ENABLED === 'false') return;
    this.running = true;
    try {
      await this.dataSource.transaction(async (manager) => {
        const due = await manager.query<ScheduledPost[]>(`
          SELECT * FROM scheduled_posts
          WHERE status = 'pending' AND scheduled_at <= NOW()
          ORDER BY scheduled_at ASC
          LIMIT 20
          FOR UPDATE SKIP LOCKED
        `);
        for (const post of due) {
          await manager.query(`UPDATE scheduled_posts SET status = 'processing', updated_at = NOW() WHERE id = $1`, [post.id]);
        }
        // Publish inside transaction is simple; `SKIP LOCKED` prevents duplicate workers.
        // Production can move publishing to an outbox table + retry worker.
        for (const post of due) {
          try {
            const clip = await manager.findOne(Clip, { where: { id: post.clipId } });
            if (!clip) throw new Error('clip not found');
            const result = await this.publisher.publish({ ...post, status: 'processing', clipPath: clip.filePath });
            await manager.query(`UPDATE scheduled_posts SET status = 'published', published_url = $2, error = NULL, updated_at = NOW() WHERE id = $1`, [post.id, result.publishedUrl ?? null]);
          } catch (err) {
            const message = err instanceof Error ? err.message : String(err);
            this.logger.error(`publish ${post.id} failed: ${message}`);
            await manager.query(`UPDATE scheduled_posts SET status = 'failed', error = $2, retry_count = retry_count + 1, updated_at = NOW() WHERE id = $1`, [post.id, message]);
          }
        }
      });
    } catch (err) {
      this.logger.error(err instanceof Error ? err.message : String(err));
    } finally {
      this.running = false;
    }
  }

  async create(userId: string, dto: { clipId: string; platform: 'tiktok' | 'youtube'; title: string; description?: string; tags?: string[]; scheduledAt: string; timezone?: string }): Promise<ScheduledPost> {
    const post = this.posts.create({
      userId,
      clipId: dto.clipId,
      platform: dto.platform,
      title: dto.title,
      description: dto.description ?? '',
      tags: dto.tags ?? [],
      scheduledAt: new Date(dto.scheduledAt),
      timezone: dto.timezone ?? 'UTC',
      status: 'pending',
    });
    return this.posts.save(post);
  }

  async list(userId: string): Promise<ScheduledPost[]> { return this.posts.find({ where: { userId }, order: { scheduledAt: 'ASC' } }); }
}
