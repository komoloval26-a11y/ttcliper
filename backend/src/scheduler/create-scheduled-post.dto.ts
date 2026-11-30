import { IsArray, IsDateString, IsIn, IsOptional, IsString, IsUUID, MaxLength } from 'class-validator';

export class CreateScheduledPostDto {
  @IsUUID() clipId!: string;
  @IsIn(['tiktok', 'youtube']) platform!: 'tiktok' | 'youtube';
  @IsString() @MaxLength(255) title!: string;
  @IsOptional() @IsString() @MaxLength(4000) description?: string;
  @IsOptional() @IsArray() @IsString({ each: true }) tags?: string[];
  @IsDateString() scheduledAt!: string;
  @IsOptional() @IsString() timezone?: string;
}
