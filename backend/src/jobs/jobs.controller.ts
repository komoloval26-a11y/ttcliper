import { Body, Controller, Post, Req, UseGuards } from '@nestjs/common';
import { JwtAuthGuard } from '../auth/jwt-auth.guard';
import { RenderJobPayload, RenderQueueService } from './render-queue.service';

@Controller('jobs')
@UseGuards(JwtAuthGuard)
export class JobsController {
  constructor(private readonly renderQueue: RenderQueueService) {}

  @Post('render')
  async render(@Req() req: { user: { id: string } }, @Body() body: Omit<RenderJobPayload, 'userId'>): Promise<{ ok: true; jobId: string }> {
    const jobId = await this.renderQueue.publishRender({ ...body, userId: req.user.id, tenantId: req.user.id });
    return { ok: true, jobId };
  }
}
