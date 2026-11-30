import { Module } from '@nestjs/common';
import { ConfigModule, ConfigService } from '@nestjs/config';
import { ScheduleModule } from '@nestjs/schedule';
import { TypeOrmModule } from '@nestjs/typeorm';
import { AuthModule } from './auth/auth.module';
import { ClipsModule } from './clips/clips.module';
import { Clip } from './clips/clip.entity';
import { JobsModule } from './jobs/jobs.module';
import { RedisModule } from './redis/redis.module';
import { SchedulerModule } from './scheduler/scheduler.module';
import { ScheduledPost } from './scheduler/scheduled-post.entity';
import { SocialAccount } from './social-accounts/social-account.entity';
import { SocialAccountsModule } from './social-accounts/social-accounts.module';
import { User } from './users/user.entity';
import { UsersModule } from './users/users.module';
import { HealthController } from './health.controller';

@Module({
  controllers: [HealthController],
  imports: [
    ConfigModule.forRoot({ isGlobal: true, envFilePath: ['.env', '../.env', '../../.env'] }),
    ScheduleModule.forRoot(),
    TypeOrmModule.forRootAsync({
      imports: [ConfigModule],
      inject: [ConfigService],
      useFactory: (config: ConfigService) => ({
        type: 'postgres',
        url: config.getOrThrow<string>('DATABASE_URL'),
        autoLoadEntities: true,
        synchronize: config.get<string>('DB_SYNCHRONIZE', 'false') === 'true', // production: migrations
        logging: config.get<string>('DB_LOGGING', 'false') === 'true',
        ssl: config.get<string>('DB_SSL', 'false') === 'true' ? { rejectUnauthorized: false } : false,
        entities: [User, SocialAccount, Clip, ScheduledPost],
        migrations: ['dist/migrations/*.js'],
      }),
    }),
    RedisModule,
    UsersModule,
    AuthModule,
    SocialAccountsModule,
    JobsModule,
    ClipsModule,
    SchedulerModule,
  ],
})
export class AppModule {}
