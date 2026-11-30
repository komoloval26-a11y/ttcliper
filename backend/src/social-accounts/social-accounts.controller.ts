import { BadRequestException, Controller, Get, Query, Req, Res, UnauthorizedException, UseGuards } from '@nestjs/common';
import { ConfigService } from '@nestjs/config';
import { Response } from 'express';
import { createHash, randomBytes } from 'crypto';
import { JwtAuthGuard } from '../auth/jwt-auth.guard';
import { RedisService } from '../redis/redis.service';
import { SocialAccountsService } from './social-accounts.service';
import { SocialPlatform } from './social-account.entity';

type AuthedReq = { user: { id: string } };

@Controller('social')
@UseGuards(JwtAuthGuard)
export class SocialAccountsController {
  constructor(
    private readonly accounts: SocialAccountsService,
    private readonly redis: RedisService,
    private readonly config: ConfigService,
  ) {}

  @Get('accounts')
  async accounts_(@Req() req: AuthedReq) { return this.accounts.list(req.user.id); }

  @Get('tiktok')
  async tiktokStart(@Req() req: AuthedReq, @Res() res: Response): Promise<void> {
    const state = randomBytes(32).toString('base64url');
    const verifier = randomBytes(32).toString('base64url');
    const challenge = createHash('sha256').update(verifier).digest('base64url');
    const redirectUri = this.config.getOrThrow<string>('TIKTOK_REDIRECT_URI');
    await this.redis.setex(`oauth-state:${state}`, 600, JSON.stringify({ userId: req.user.id, platform: 'tiktok', verifier, nonce: randomBytes(16).toString('base64url') }));
    const url = new URL('https://www.tiktok.com/v2/auth/authorize/');
    url.searchParams.set('client_key', this.config.getOrThrow<string>('TIKTOK_CLIENT_KEY'));
    url.searchParams.set('scope', 'user.info.basic,video.upload,video.publish');
    url.searchParams.set('response_type', 'code');
    url.searchParams.set('redirect_uri', redirectUri);
    url.searchParams.set('state', state);
    url.searchParams.set('code_challenge', challenge);
    url.searchParams.set('code_challenge_method', 'S256');
    res.redirect(url.toString());
  }

  @Get('tiktok/callback')
  async tiktokCallback(@Req() req: AuthedReq, @Query('code') code: string, @Query('state') state: string): Promise<{ ok: true }> {
    if (!code || !state) throw new BadRequestException('code/state required');
    const stored = await this.consumeState(state, 'tiktok', req.user.id);
    const redirectUri = this.config.getOrThrow<string>('TIKTOK_REDIRECT_URI');
    if (this.config.get<string>('MOCK_TIKTOK', 'false') === 'true') {
      await this.accounts.connect({ userId: req.user.id, platform: 'tiktok', providerAccountId: 'mock-tiktok', accessToken: 'mock-access-token', refreshToken: 'mock-refresh-token', expiresAt: new Date(Date.now() + 3600_000), scope: 'user.info.basic,video.upload,video.publish', tokenType: 'Bearer' });
      return { ok: true };
    }
    const body = new URLSearchParams({
      grant_type: 'authorization_code',
      client_key: this.config.getOrThrow<string>('TIKTOK_CLIENT_KEY'),
      client_secret: this.config.getOrThrow<string>('TIKTOK_CLIENT_SECRET'),
      redirect_uri: redirectUri,
      code,
      code_verifier: stored.verifier,
    });
    const tokenRes = await fetch('https://open.tiktokapis.com/v2/oauth/token/', { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded', 'Accept-Encoding': 'identity' }, body });
    const tokenJson = (await tokenRes.json()) as { access_token?: string; refresh_token?: string; expires_in?: number; scope?: string; token_type?: string; open_id?: string; error?: string };
    if (!tokenRes.ok || !tokenJson.access_token) throw new UnauthorizedException(tokenJson.error ?? 'TikTok token exchange failed');
    let providerAccountId = tokenJson.open_id ?? 'tiktok-user';
    try {
      const infoRes = await fetch('https://open.tiktokapis.com/v2/user/info/?fields=open_id,union_id,avatar_url,display_name', { headers: { Authorization: `Bearer ${tokenJson.access_token}` } });
      const info = (await infoRes.json()) as { data?: { open_id?: string } };
      providerAccountId = info.data?.open_id ?? providerAccountId;
    } catch { /* token itself is sufficient */ }
    await this.accounts.connect({ userId: req.user.id, platform: 'tiktok', providerAccountId, accessToken: tokenJson.access_token, refreshToken: tokenJson.refresh_token ?? null, expiresAt: tokenJson.expires_in ? new Date(Date.now() + tokenJson.expires_in * 1000) : null, scope: tokenJson.scope ?? null, tokenType: tokenJson.token_type ?? 'Bearer' });
    return { ok: true };
  }

  @Get('youtube')
  async youtubeStart(@Req() req: AuthedReq, @Res() res: Response): Promise<void> {
    const state = randomBytes(32).toString('base64url');
    const redirectUri = this.config.getOrThrow<string>('YOUTUBE_REDIRECT_URI');
    await this.redis.setex(`oauth-state:${state}`, 600, JSON.stringify({ userId: req.user.id, platform: 'youtube', verifier: '', nonce: randomBytes(16).toString('base64url') }));
    const url = new URL('https://accounts.google.com/o/oauth2/v2/auth');
    url.searchParams.set('client_id', this.config.getOrThrow<string>('YOUTUBE_CLIENT_ID'));
    url.searchParams.set('redirect_uri', redirectUri);
    url.searchParams.set('response_type', 'code');
    url.searchParams.set('scope', 'https://www.googleapis.com/auth/youtube.upload https://www.googleapis.com/auth/youtube.readonly');
    url.searchParams.set('state', state);
    url.searchParams.set('access_type', 'offline');
    url.searchParams.set('prompt', 'consent');
    url.searchParams.set('include_granted_scopes', 'true');
    res.redirect(url.toString());
  }

  @Get('youtube/callback')
  async youtubeCallback(@Req() req: AuthedReq, @Query('code') code: string, @Query('state') state: string): Promise<{ ok: true }> {
    if (!code || !state) throw new BadRequestException('code/state required');
    await this.consumeState(state, 'youtube', req.user.id);
    const redirectUri = this.config.getOrThrow<string>('YOUTUBE_REDIRECT_URI');
    if (this.config.get<string>('MOCK_YOUTUBE', 'false') === 'true') {
      await this.accounts.connect({ userId: req.user.id, platform: 'youtube', providerAccountId: 'mock-youtube', accessToken: 'mock-access-token', refreshToken: 'mock-refresh-token', expiresAt: new Date(Date.now() + 3600_000), scope: 'youtube.upload youtube.readonly', tokenType: 'Bearer' });
      return { ok: true };
    }
    const body = new URLSearchParams({
      grant_type: 'authorization_code',
      client_id: this.config.getOrThrow<string>('YOUTUBE_CLIENT_ID'),
      client_secret: this.config.getOrThrow<string>('YOUTUBE_CLIENT_SECRET'),
      redirect_uri: redirectUri,
      code,
    });
    const tokenRes = await fetch('https://oauth2.googleapis.com/token', { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body });
    const tokenJson = (await tokenRes.json()) as { access_token?: string; refresh_token?: string; expires_in?: number; scope?: string; token_type?: string; error?: string };
    if (!tokenRes.ok || !tokenJson.access_token) throw new UnauthorizedException(tokenJson.error ?? 'YouTube token exchange failed');
    let providerAccountId = 'youtube-channel';
    try {
      const chRes = await fetch('https://www.googleapis.com/youtube/v3/channels?part=snippet&mine=true', { headers: { Authorization: `Bearer ${tokenJson.access_token}` } });
      const ch = (await chRes.json()) as { items?: Array<{ id?: string }> };
      providerAccountId = ch.items?.[0]?.id ?? providerAccountId;
    } catch { /* ignore */ }
    await this.accounts.connect({ userId: req.user.id, platform: 'youtube', providerAccountId, accessToken: tokenJson.access_token, refreshToken: tokenJson.refresh_token ?? null, expiresAt: tokenJson.expires_in ? new Date(Date.now() + tokenJson.expires_in * 1000) : null, scope: tokenJson.scope ?? null, tokenType: tokenJson.token_type ?? 'Bearer' });
    return { ok: true };
  }

  private async consumeState(state: string, platform: SocialPlatform, userId: string): Promise<{ userId: string; platform: SocialPlatform; verifier: string; nonce: string }> {
    const key = `oauth-state:${state}`;
    const raw = await this.redis.get(key);
    if (!raw) throw new UnauthorizedException('invalid or expired OAuth state');
    await this.redis.del(key);
    const parsed = JSON.parse(raw) as { userId: string; platform: SocialPlatform; verifier: string; nonce: string };
    if (parsed.userId !== userId || parsed.platform !== platform) throw new UnauthorizedException('OAuth state mismatch');
    return parsed;
  }
}
