import { Injectable, UnauthorizedException } from '@nestjs/common';
import { PassportStrategy } from '@nestjs/passport';
import { Strategy, VerifyCallback } from 'passport-google-oauth20';
import { ConfigService } from '@nestjs/config';
import { AuthService } from './auth.service';

@Injectable()
export class GoogleStrategy extends PassportStrategy(Strategy, 'google') {
  constructor(config: ConfigService, private readonly auth: AuthService) {
    super({
      clientID: config.getOrThrow<string>('GOOGLE_CLIENT_ID'),
      clientSecret: config.getOrThrow<string>('GOOGLE_CLIENT_SECRET'),
      callbackURL: config.getOrThrow<string>('GOOGLE_CALLBACK_URL'),
      scope: ['openid', 'email', 'profile'],
      state: true,
      passReqToCallback: false,
    });
  }

  async validate(_accessToken: string, _refreshToken: string, profile: { id: string; emails?: { value: string }[]; displayName?: string; photos?: { value: string }[] }, done: VerifyCallback): Promise<void> {
    const email = profile.emails?.[0]?.value;
    if (!email) return done(new UnauthorizedException('Google email required'), false);
    try {
      // `PassportStrategy` callback style. We validate Google profile here; token issuing is in controller.
      done(null, { googleSub: profile.id, email, name: profile.displayName ?? email, avatarUrl: profile.photos?.[0]?.value ?? null });
    } catch (err) {
      done(err as Error, false);
    }
  }
}
