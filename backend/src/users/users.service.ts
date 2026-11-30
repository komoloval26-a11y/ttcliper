import { Injectable } from '@nestjs/common';
import { InjectRepository } from '@nestjs/typeorm';
import { Repository } from 'typeorm';
import { User } from './user.entity';

@Injectable()
export class UsersService {
  constructor(@InjectRepository(User) private readonly users: Repository<User>) {}

  async findOrCreateGoogleUser(input: { googleSub: string; email: string; name: string; avatarUrl?: string | null }): Promise<User> {
    const existing = await this.users.findOne({ where: { googleSub: input.googleSub } });
    if (existing) {
      existing.email = input.email;
      existing.name = input.name;
      existing.avatarUrl = input.avatarUrl ?? null;
      return this.users.save(existing);
    }
    return this.users.save(this.users.create(input));
  }

  async findById(id: string): Promise<User | null> {
    return this.users.findOne({ where: { id } });
  }
}
