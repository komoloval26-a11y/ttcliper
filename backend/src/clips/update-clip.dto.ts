import { IsBoolean, IsIn, IsNumber, IsOptional, IsString, Max, Min } from 'class-validator';

export class UpdateClipDto {
  @IsOptional() @IsNumber() @Min(0) startSec?: number;
  @IsOptional() @IsNumber() @Min(0) endSec?: number;
  @IsOptional() @IsString() originalVtt?: string;
  @IsOptional() @IsString() editedVtt?: string;
  @IsOptional() @IsString() fontName?: string;
  @IsOptional() @IsString() primaryColour?: string;
  @IsOptional() @IsString() outlineColour?: string;
  @IsOptional() @IsIn(['top', 'bottom']) webcamPosition?: string;
  @IsOptional() @IsNumber() webcamOffsetSec?: number;
  @IsOptional() @IsIn(['zalipalka', 'stack', 'crop', 'overlay']) layout?: string;
  @IsOptional() @IsString() title?: string;
  @IsOptional() @IsBoolean() rerender?: boolean;
  @IsOptional() @IsNumber() @Min(0) @Max(1) webcamOffset?: number;
}
