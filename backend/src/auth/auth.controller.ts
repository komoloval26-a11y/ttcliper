import { Controller, Get, Post, Req, Res, UseGuards } from '@nestjs/common';
import { ConfigService } from '@nestjs/config';
import { Response } from 'express';
import { AuthService } from './auth.service';
import { GoogleOAuthGuard } from './google-oauth.guard';
import { JwtAuthGuard } from './jwt-auth.guard';

@Controller('auth')
export class AuthController {
  constructor(private readonly auth: AuthService, private readonly config: ConfigService) {}

  @Get('csrf')
  csrf(): { ok: true } { return { ok: true }; }

  @Get('google')
  @UseGuards(GoogleOAuthGuard)
  google(): void {}

  @Get('google/callback')
  @UseGuards(GoogleOAuthGuard)
  async googleCallback(@Req() req: { user: { googleSub: string; email: string; name: string; avatarUrl?: string | null } }, @Res() res: Response): Promise<void> {
    const session = await this.auth.loginWithGoogle(req.user);
    const secure = this.config.get<string>('NODE_ENV') === 'production';
    const opts = { httpOnly: true, secure, sameSite: 'lax' as const, path: '/' };
    res.cookie('__Host-tiktokcliper_access', session.accessToken, { ...opts, maxAge: 15 * 60 * 1000 });
    res.cookie('__Host-tiktokcliper_refresh', session.refreshToken, { ...opts, maxAge: 30 * 24 * 60 * 60 * 1000 });
    const frontend = this.config.get<string>('FRONTEND_ORIGIN', 'http://localhost');
    res.redirect(`${frontend}/dashboard`);
  }

  @Post('logout')
  @UseGuards(JwtAuthGuard)
  logout(@Res() res: Response): void {
    res.clearCookie('__Host-tiktokcliper_access', { path: '/' });
    res.clearCookie('__Host-tiktokcliper_refresh', { path: '/' });
    res.json({ ok: true });
  }

  @Get('me')
  @UseGuards(JwtAuthGuard)
  me(@Req() req: { user: unknown }): unknown { return req.user; }
}
