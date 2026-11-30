import { Injectable, OnModuleDestroy } from '@nestjs/common';
import { ConfigService } from '@nestjs/config';
import Redis from 'ioredis';

@Injectable()
export class RedisService implements OnModuleDestroy {
  readonly client: Redis;

  constructor(config: ConfigService) {
    this.client = new Redis(config.get<string>('REDIS_URL', 'redis://localhost:6379/0'), { maxRetriesPerRequest: 3 });
  }

  async get(key: string): Promise<string | null> { return this.client.get(key); }
  async set(key: string, value: string): Promise<'OK' | null> { return this.client.set(key, value); }
  async setex(key: string, seconds: number, value: string): Promise<'OK'> { return this.client.setex(key, seconds, value); }
  async del(key: string): Promise<number> { return this.client.del(key); }

  async onModuleDestroy(): Promise<void> { await this.client.quit(); }
}
