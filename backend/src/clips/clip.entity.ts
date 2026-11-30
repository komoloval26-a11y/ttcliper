import { Column, CreateDateColumn, Entity, Index, PrimaryGeneratedColumn, UpdateDateColumn } from 'typeorm';

@Entity({ name: 'clips' })
export class Clip {
  @PrimaryGeneratedColumn('uuid')
  id!: string;

  @Index()
  @Column({ type: 'uuid', name: 'user_id' })
  userId!: string;

  @Column({ type: 'text' })
  filePath!: string;

  @Column({ type: 'text', nullable: true })
  coverPath?: string | null;

  @Column({ type: 'text', nullable: true })
  originalVtt?: string | null;

  @Column({ type: 'text', nullable: true })
  editedVtt?: string | null;

  @Column({ type: 'double precision', default: 0, name: 'start_sec' })
  startSec!: number;

  @Column({ type: 'double precision', default: 0, name: 'end_sec' })
  endSec!: number;

  @Column({ type: 'varchar', length: 255, default: 'Montserrat' })
  fontName!: string;

  @Column({ type: 'varchar', length: 32, default: '&H00FFFFFF' })
  primaryColour!: string;

  @Column({ type: 'varchar', length: 32, default: '&H00000000' })
  outlineColour!: string;

  @Column({ type: 'varchar', length: 16, default: 'top', name: 'webcam_position' })
  webcamPosition!: string; // top | bottom

  @Column({ type: 'double precision', default: 0, name: 'webcam_offset_sec' })
  webcamOffsetSec!: number;

  @Column({ type: 'varchar', length: 255, default: 'zalipalka' })
  layout!: string;

  @Column({ type: 'text', nullable: true })
  title?: string | null;

  @CreateDateColumn({ type: 'timestamptz' })
  createdAt!: Date;

  @UpdateDateColumn({ type: 'timestamptz' })
  updatedAt!: Date;
}
