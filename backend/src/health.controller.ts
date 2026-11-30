import { Controller, Get } from '@nestjs/common';

@Controller('health')
export class HealthController {
  @Get() health(): { ok: true; service: string; time: string } {
    return { ok: true, service: 'tiktokcliper-backend', time: new Date().toISOString() };
  }
}
