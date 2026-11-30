import { Body, Controller, Get, Post, Req, UseGuards } from '@nestjs/common';
import { JwtAuthGuard } from '../auth/jwt-auth.guard';
import { CreateScheduledPostDto } from './create-scheduled-post.dto';
import { ScheduledPost } from './scheduled-post.entity';
import { SchedulerService } from './scheduler.service';

@Controller('scheduled-posts')
@UseGuards(JwtAuthGuard)
export class ScheduledPostsController {
  constructor(private readonly scheduler: SchedulerService) {}

  @Get() list(@Req() req: { user: { id: string } }): Promise<ScheduledPost[]> { return this.scheduler.list(req.user.id); }

  @Post() create(@Req() req: { user: { id: string } }, @Body() dto: CreateScheduledPostDto): Promise<ScheduledPost> {
    return this.scheduler.create(req.user.id, { ...dto, scheduledAt: new Date(dto.scheduledAt).toISOString() });
  }
}
