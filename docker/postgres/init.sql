CREATE EXTENSION IF NOT EXISTS pgcrypto;

CREATE SCHEMA IF NOT EXISTS tiktokcliper AUTHORIZATION CURRENT_USER;

CREATE TABLE IF NOT EXISTS scheduled_posts (
  id uuid PRIMARY KEY DEFAULT gen_random_uuid(),
  user_id uuid NOT NULL,
  clip_id uuid NOT NULL,
  platform varchar(16) NOT NULL CHECK (platform IN ('tiktok','youtube')),
  title varchar(255) NOT NULL,
  description text NOT NULL DEFAULT '',
  tags text NOT NULL DEFAULT '',
  scheduled_at timestamptz NOT NULL,
  timezone varchar(64) NOT NULL DEFAULT 'UTC',
  status varchar(16) NOT NULL DEFAULT 'pending' CHECK (status IN ('pending','processing','published','failed')),
  published_url text,
  error text,
  retry_count integer NOT NULL DEFAULT 0,
  created_at timestamptz NOT NULL DEFAULT NOW(),
  updated_at timestamptz NOT NULL DEFAULT NOW()
);

CREATE INDEX IF NOT EXISTS scheduled_posts_due_idx ON scheduled_posts(status, scheduled_at);
CREATE INDEX IF NOT EXISTS scheduled_posts_user_idx ON scheduled_posts(user_id);
