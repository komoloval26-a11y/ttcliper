import { Body, Controller, Get, Param, Patch, Post, Req, UseGuards } from '@nestjs/common';
import { JwtAuthGuard } from '../auth/jwt-auth.guard';
import { Clip } from './clip.entity';
import { ClipService } from './clip.service';
import { UpdateClipDto } from './update-clip.dto';

@Controller('clips')
@UseGuards(JwtAuthGuard)
export class ClipController {
  constructor(private readonly clips: ClipService) {}

  @Get() list(@Req() req: { user: { id: string } }): Promise<Clip[]> { return this.clips.list(req.user.id); }
  @Get(':id') get(@Req() req: { user: { id: string } }, @Param('id') id: string): Promise<Clip> { return this.clips.get(req.user.id, id); }
  @Patch(':id') update(@Req() req: { user: { id: string } }, @Param('id') id: string, @Body() dto: UpdateClipDto): Promise<Clip> { return this.clips.update(req.user.id, id, dto); }
  @Post(':id/rerender') rerender(@Req() req: { user: { id: string } }, @Param('id') id: string): Promise<{ ok: true; jobId: string }> { return this.clips.rerender(req.user.id, id); }
}
