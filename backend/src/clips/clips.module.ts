import { Module } from '@nestjs/common';
import { TypeOrmModule } from '@nestjs/typeorm';
import { JobsModule } from '../jobs/jobs.module';
import { Clip } from './clip.entity';
import { ClipController } from './clip.controller';
import { ClipService } from './clip.service';

@Module({ imports: [TypeOrmModule.forFeature([Clip]), JobsModule], controllers: [ClipController], providers: [ClipService], exports: [ClipService] })
export class ClipsModule {}
