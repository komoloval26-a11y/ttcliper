import { Module } from '@nestjs/common';
import { RedisModule } from '../redis/redis.module';
import { JobsController } from './jobs.controller';
import { RenderQueueService } from './render-queue.service';

@Module({ imports: [RedisModule], controllers: [JobsController], providers: [RenderQueueService], exports: [RenderQueueService] })
export class JobsModule {}
