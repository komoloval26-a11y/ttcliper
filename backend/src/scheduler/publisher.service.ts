import { Injectable, UnauthorizedException } from '@nestjs/common';
import { ConfigService } from '@nestjs/config';
import { readFile, stat } from 'fs/promises';
import { SocialAccountsService } from '../social-accounts/social-accounts.service';
import { SocialPlatform } from '../social-accounts/social-account.entity';
import { ScheduledPost } from './scheduled-post.entity';

@Injectable()
export class PublisherService {
  constructor(private readonly accounts: SocialAccountsService, private readonly config: ConfigService) {}

  async publish(post: ScheduledPost & { clipPath: string }): Promise<{ publishedUrl: string | null; mock: boolean }> {
    const platform = post.platform as SocialPlatform;
    const mock = this.config.get<string>('PUBLISH_MODE', 'mock') === 'mock' ||
      this.config.get<string>('MOCK_' + platform.toUpperCase(), 'false') === 'true';
    if (mock) {
      return { publishedUrl: `mock://${platform}/${post.id}`, mock: true };
    }

    const accessToken = await this.accounts.getValidAccessToken(post.userId, platform);
    if (!accessToken) throw new UnauthorizedException(`${platform} not connected`);

    if (platform === 'tiktok') return this.publishTikTok(post, accessToken);
    return this.publishYouTube(post, accessToken);
  }

  private async publishTikTok(post: ScheduledPost & { clipPath: string }, accessToken: string): Promise<{ publishedUrl: string | null; mock: boolean }> {
    const info = await stat(post.clipPath);
    const size = info.size;
    const chunkSize = Math.min(size, 64 * 1024 * 1024);
    const totalChunks = Math.max(1, Math.ceil(size / chunkSize));
    const initRes = await fetch('https://open.tiktokapis.com/v2/post/publish/video/init/', {
      method: 'POST',
      headers: { Authorization: `Bearer ${accessToken}`, 'Content-Type': 'application/json; charset=UTF-8' },
      body: JSON.stringify({
        post_info: { title: post.title, privacy_level: 'PUBLIC_TO_EVERYONE', disable_duet: false, disable_comment: false, disable_stitch: false, video_cover_timestamp_ms: 1000 },
        source_info: { source: 'FILE_UPLOAD', video_size: size, chunk_size: chunkSize, total_chunk_count: totalChunks },
      }),
    });
    const init = (await initRes.json()) as { data?: { upload_url?: string; publish_id?: string }; error?: { message?: string } };
    if (!initRes.ok || !init.data?.upload_url) throw new Error(init.error?.message ?? 'TikTok upload init failed');
    const bytes = await readFile(post.clipPath);
    const upload = await fetch(init.data.upload_url, { method: 'PUT', headers: { 'Content-Type': 'video/mp4', 'Content-Length': String(bytes.length) }, body: bytes });
    if (!upload.ok) throw new Error(`TikTok upload failed ${upload.status}`);
    return { publishedUrl: init.data.publish_id ? `tiktok://publish/${init.data.publish_id}` : null, mock: false };
  }

  private async publishYouTube(post: ScheduledPost & { clipPath: string }, accessToken: string): Promise<{ publishedUrl: string | null; mock: boolean }> {
    const bytes = await readFile(post.clipPath);
    const title = post.title.slice(0, 100);
    const description = `${post.description}\n\n${post.tags.map((t) => `#${t.replace(/^#/, '')}`).join(' ')}\n#Shorts`.trim();
    const initRes = await fetch('https://www.googleapis.com/upload/youtube/v3/videos?uploadType=resumable&part=snippet,status', {
      method: 'POST',
      headers: { Authorization: `Bearer ${accessToken}`, 'Content-Type': 'application/json; charset=UTF-8', 'X-Upload-Content-Type': 'video/mp4', 'X-Upload-Content-Length': String(bytes.length) },
      body: JSON.stringify({ snippet: { title, description, tags: post.tags, categoryId: '22' }, status: { privacyStatus: 'public', selfDeclaredMadeForKids: false } }),
    });
    const uploadUrl = initRes.headers.get('location');
    if (!initRes.ok || !uploadUrl) throw new Error(`YouTube upload init failed ${initRes.status}`);
    const upload = await fetch(uploadUrl, { method: 'PUT', headers: { Authorization: `Bearer ${accessToken}`, 'Content-Type': 'video/mp4', 'Content-Length': String(bytes.length) }, body: bytes });
    const json = (await upload.json().catch(() => ({}))) as { id?: string; error?: { message?: string } };
    if (!upload.ok) throw new Error(json.error?.message ?? `YouTube upload failed ${upload.status}`);
    return { publishedUrl: json.id ? `https://www.youtube.com/shorts/${json.id}` : null, mock: false };
  }
}
