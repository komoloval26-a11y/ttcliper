import { Column, CreateDateColumn, Entity, Index, PrimaryGeneratedColumn, UpdateDateColumn } from 'typeorm';

export type ScheduledPostStatus = 'pending' | 'processing' | 'published' | 'failed';
export type PublishPlatform = 'tiktok' | 'youtube';

@Entity({ name: 'scheduled_posts' })
export class ScheduledPost {
  @PrimaryGeneratedColumn('uuid')
  id!: string;

  @Index()
  @Column({ type: 'uuid', name: 'user_id' })
  userId!: string;

  @Column({ type: 'uuid', name: 'clip_id' })
  clipId!: string;

  @Column({ type: 'varchar', length: 16 })
  platform!: PublishPlatform;

  @Column({ type: 'varchar', length: 255 })
  title!: string;

  @Column({ type: 'text', default: '' })
  description!: string;

  @Column({ type: 'simple-array', default: '' })
  tags!: string[];

  @Index()
  @Column({ type: 'timestamptz', name: 'scheduled_at' })
  scheduledAt!: Date;

  @Column({ type: 'varchar', length: 64, default: 'UTC' })
  timezone!: string;

  @Column({ type: 'varchar', length: 16, default: 'pending' })
  status!: ScheduledPostStatus;

  @Column({ type: 'text', nullable: true, name: 'published_url' })
  publishedUrl?: string | null;

  @Column({ type: 'text', nullable: true })
  error?: string | null;

  @Column({ type: 'int', default: 0, name: 'retry_count' })
  retryCount!: number;

  @CreateDateColumn({ type: 'timestamptz' })
  createdAt!: Date;

  @UpdateDateColumn({ type: 'timestamptz' })
  updatedAt!: Date;
}
