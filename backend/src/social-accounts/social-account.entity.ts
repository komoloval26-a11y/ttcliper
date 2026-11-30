import { Column, CreateDateColumn, Entity, Index, PrimaryGeneratedColumn, Unique, UpdateDateColumn } from 'typeorm';

export type SocialPlatform = 'tiktok' | 'youtube';

@Entity({ name: 'social_accounts' })
@Unique(['userId', 'platform'])
export class SocialAccount {
  @PrimaryGeneratedColumn('uuid')
  id!: string;

  @Index()
  @Column({ type: 'uuid', name: 'user_id' })
  userId!: string;

  @Column({ type: 'varchar', length: 16 })
  platform!: SocialPlatform;

  @Column({ type: 'text', name: 'provider_account_id' })
  providerAccountId!: string;

  @Column({ type: 'text', name: 'access_token_enc' })
  accessTokenEnc!: string;

  @Column({ type: 'text', name: 'refresh_token_enc', nullable: true })
  refreshTokenEnc?: string | null;

  @Column({ type: 'timestamptz', nullable: true, name: 'expires_at' })
  expiresAt?: Date | null;

  @Column({ type: 'text', nullable: true })
  scope?: string | null;

  @Column({ type: 'text', name: 'token_type', nullable: true })
  tokenType?: string | null;

  @CreateDateColumn({ type: 'timestamptz' })
  createdAt!: Date;

  @UpdateDateColumn({ type: 'timestamptz' })
  updatedAt!: Date;
}
