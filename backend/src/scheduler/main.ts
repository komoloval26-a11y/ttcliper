import 'reflect-metadata';
import { NestFactory } from '@nestjs/core';
import { AppModule } from '../app.module';

async function bootstrap() {
  const app = await NestFactory.createApplicationContext(AppModule);
  app.enableShutdownHooks();
  await app.init();
  process.env.SCHEDULER_ONLY = 'true';
  // Keep process alive; @Cron runs every minute. `SCHEDULER_ENABLED=false` disables publishing.
  await new Promise<void>(() => undefined);
}
void bootstrap();
