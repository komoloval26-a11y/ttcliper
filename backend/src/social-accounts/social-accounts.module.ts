import { Module } from '@nestjs/common';
import { TypeOrmModule } from '@nestjs/typeorm';
import { AuthModule } from '../auth/auth.module';
import { RedisModule } from '../redis/redis.module';
import { SocialAccount } from './social-account.entity';
import { SocialAccountsController } from './social-accounts.controller';
import { SocialAccountsService } from './social-accounts.service';
import { TokenEncryptionService } from './token-encryption.service';

@Module({
  imports: [TypeOrmModule.forFeature([SocialAccount]), AuthModule, RedisModule],
  controllers: [SocialAccountsController],
  providers: [SocialAccountsService, TokenEncryptionService],
  exports: [SocialAccountsService, TokenEncryptionService],
})
export class SocialAccountsModule {}
