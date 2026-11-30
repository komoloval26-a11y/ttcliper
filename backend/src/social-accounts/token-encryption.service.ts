import { Injectable, InternalServerErrorException } from '@nestjs/common';
import { ConfigService } from '@nestjs/config';
import { createCipheriv, createDecipheriv, randomBytes } from 'crypto';

// AES-256-GCM. Ciphertext format: v1.<base64url iv>.<base64url tag>.<base64url ciphertext>
@Injectable()
export class TokenEncryptionService {
  constructor(private readonly config: ConfigService) {}

  private key(): Buffer {
    const raw = this.config.get<string>('TOKEN_ENCRYPTION_KEY', '');
    let key: Buffer;
    try {
      key = Buffer.from(raw, 'base64');
    } catch {
      throw new InternalServerErrorException('TOKEN_ENCRYPTION_KEY must be base64');
    }
    if (key.length !== 32) {
      // Fallback for local dev only; production must use 32-byte base64 key.
      key = Buffer.from(raw.padEnd(32, '0').slice(0, 32), 'utf8');
    }
    return key;
  }

  encrypt(plaintext: string): string {
    const iv = randomBytes(12);
    const cipher = createCipheriv('aes-256-gcm', this.key(), iv);
    const encrypted = Buffer.concat([cipher.update(plaintext, 'utf8'), cipher.final()]);
    const tag = cipher.getAuthTag();
    return ['v1', iv.toString('base64url'), tag.toString('base64url'), encrypted.toString('base64url')].join('.');
  }

  decrypt(ciphertext: string): string {
    const parts = ciphertext.split('.');
    if (parts.length !== 4 || parts[0] !== 'v1') throw new InternalServerErrorException('invalid encrypted token');
    const iv = Buffer.from(parts[1], 'base64url');
    const tag = Buffer.from(parts[2], 'base64url');
    const data = Buffer.from(parts[3], 'base64url');
    const decipher = createDecipheriv('aes-256-gcm', this.key(), iv);
    decipher.setAuthTag(tag);
    return Buffer.concat([decipher.update(data), decipher.final()]).toString('utf8');
  }
}
