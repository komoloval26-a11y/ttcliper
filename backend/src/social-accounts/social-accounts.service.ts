import { Injectable, UnauthorizedException } from '@nestjs/common';
import { ConfigService } from '@nestjs/config';
import { InjectRepository } from '@nestjs/typeorm';
import { Repository } from 'typeorm';
import { SocialAccount, SocialPlatform } from './social-account.entity';
import { TokenEncryptionService } from './token-encryption.service';

@Injectable()
export class SocialAccountsService {
  constructor(
    @InjectRepository(SocialAccount) private readonly accounts: Repository<SocialAccount>,
    private readonly encryption: TokenEncryptionService,
    private readonly config: ConfigService,
  ) {}

  async connect(input: {
    userId: string;
    platform: SocialPlatform;
    providerAccountId: string;
    accessToken: string;
    refreshToken?: string | null;
    expiresAt?: Date | null;
    scope?: string | null;
    tokenType?: string | null;
  }): Promise<SocialAccount> {
    let account = await this.accounts.findOne({ where: { userId: input.userId, platform: input.platform } });
    account ??= this.accounts.create({ userId: input.userId, platform: input.platform });
    account.providerAccountId = input.providerAccountId;
    account.accessTokenEnc = this.encryption.encrypt(input.accessToken);
    account.refreshTokenEnc = input.refreshToken ? this.encryption.encrypt(input.refreshToken) : account.refreshTokenEnc ?? null;
    account.expiresAt = input.expiresAt ?? null;
    account.scope = input.scope ?? null;
    account.tokenType = input.tokenType ?? null;
    return this.accounts.save(account);
  }

  async list(userId: string): Promise<Array<Omit<SocialAccount, 'accessTokenEnc' | 'refreshTokenEnc'>>> {
    const rows = await this.accounts.find({ where: { userId } });
    return rows.map(({ accessTokenEnc, refreshTokenEnc, ...safe }) => safe);
  }

  async get(userId: string, platform: SocialPlatform): Promise<SocialAccount | null> {
    return this.accounts.findOne({ where: { userId, platform } });
  }

  async getValidAccessToken(userId: string, platform: SocialPlatform): Promise<string> {
    const account = await this.get(userId, platform);
    if (!account) throw new UnauthorizedException(`${platform} account is not connected`);
    const expiresAt = account.expiresAt ? new Date(account.expiresAt).getTime() : 0;
    if (expiresAt && expiresAt - Date.now() < 60_000) {
      const refreshed = await this.refresh(account);
      return this.encryption.decrypt(refreshed.accessTokenEnc);
    }
    return this.encryption.decrypt(account.accessTokenEnc);
  }

  async refresh(account: SocialAccount): Promise<SocialAccount> {
    if (!account.refreshTokenEnc) throw new UnauthorizedException(`${account.platform} refresh token missing; reconnect account`);
    const refreshToken = this.encryption.decrypt(account.refreshTokenEnc);
    if (this.config.get<string>('MOCK_' + account.platform.toUpperCase(), 'false') === 'true') {
      return this.accounts.save({ ...account, accessTokenEnc: this.encryption.encrypt('mock-access-token'), expiresAt: new Date(Date.now() + 3600_000) });
    }

    if (account.platform === 'tiktok') {
      const body = new URLSearchParams({
        grant_type: 'refresh_token',
        client_key: this.config.getOrThrow<string>('TIKTOK_CLIENT_KEY'),
        client_secret: this.config.getOrThrow<string>('TIKTOK_CLIENT_SECRET'),
        refresh_token: refreshToken,
      });
      const res = await fetch('https://open.tiktokapis.com/v2/oauth/token/', { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body });
      const json = (await res.json()) as { access_token?: string; refresh_token?: string; expires_in?: number; scope?: string; token_type?: string; error?: string };
      if (!res.ok || !json.access_token) throw new UnauthorizedException(json.error ?? 'TikTok token refresh failed');
      return this.accounts.save({
        ...account,
        accessTokenEnc: this.encryption.encrypt(json.access_token),
        refreshTokenEnc: json.refresh_token ? this.encryption.encrypt(json.refresh_token) : account.refreshTokenEnc,
        expiresAt: json.expires_in ? new Date(Date.now() + json.expires_in * 1000) : null,
        scope: json.scope ?? account.scope,
        tokenType: json.token_type ?? account.tokenType,
      });
    }

    const body = new URLSearchParams({
      grant_type: 'refresh_token',
      client_id: this.config.getOrThrow<string>('YOUTUBE_CLIENT_ID'),
      client_secret: this.config.getOrThrow<string>('YOUTUBE_CLIENT_SECRET'),
      refresh_token: refreshToken,
    });
    const res = await fetch('https://oauth2.googleapis.com/token', { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body });
    const json = (await res.json()) as { access_token?: string; expires_in?: number; scope?: string; token_type?: string; error?: string };
    if (!res.ok || !json.access_token) throw new UnauthorizedException(json.error ?? 'YouTube token refresh failed');
    return this.accounts.save({
      ...account,
      accessTokenEnc: this.encryption.encrypt(json.access_token),
      expiresAt: json.expires_in ? new Date(Date.now() + json.expires_in * 1000) : null,
      scope: json.scope ?? account.scope,
      tokenType: json.token_type ?? account.tokenType,
    });
  }
}
