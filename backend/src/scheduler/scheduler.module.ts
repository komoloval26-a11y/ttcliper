import { Module } from '@nestjs/common';
import { TypeOrmModule } from '@nestjs/typeorm';
import { Clip } from '../clips/clip.entity';
import { SocialAccountsModule } from '../social-accounts/social-accounts.module';
import { ScheduledPost } from './scheduled-post.entity';
import { ScheduledPostsController } from './scheduled-posts.controller';
import { SchedulerService } from './scheduler.service';
import { PublisherService } from './publisher.service';

@Module({
  imports: [TypeOrmModule.forFeature([ScheduledPost, Clip]), SocialAccountsModule],
  controllers: [ScheduledPostsController],
  providers: [SchedulerService, PublisherService],
  exports: [SchedulerService],
})
export class SchedulerModule {}
