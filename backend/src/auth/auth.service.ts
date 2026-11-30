import { Injectable, UnauthorizedException } from '@nestjs/common';
import { ConfigService } from '@nestjs/config';
import { JwtService } from '@nestjs/jwt';
import { UsersService } from '../users/users.service';
import { User } from '../users/user.entity';

@Injectable()
export class AuthService {
  constructor(private readonly users: UsersService, private readonly jwt: JwtService, private readonly config: ConfigService) {}

  async loginWithGoogle(profile: { googleSub: string; email: string; name: string; avatarUrl?: string | null }) {
    if (!profile.email) throw new UnauthorizedException('Google profile has no email');
    const user = await this.users.findOrCreateGoogleUser(profile);
    return this.issue(user);
  }

  issue(user: User) {
    const payload = { sub: user.id, email: user.email, name: user.name };
    return {
      accessToken: this.jwt.sign(payload, { secret: this.config.getOrThrow<string>('JWT_ACCESS_SECRET'), expiresIn: '15m' }),
      refreshToken: this.jwt.sign(payload, { secret: this.config.getOrThrow<string>('JWT_REFRESH_SECRET'), expiresIn: '30d' }),
      user,
    };
  }
}
