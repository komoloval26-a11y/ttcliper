#!/usr/bin/env bash
# Runs the newest built TiktokCliper executable from the project root.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
EXE="$(find "$ROOT/build" -type f -name TiktokCliper -perm -u+x 2>/dev/null | head -n 1 || true)"
if [[ -z "$EXE" ]]; then
    echo "TiktokCliper binary not found. Build the project first (see README.md)." >&2
    exit 1
fi
echo "Running $EXE"
exec "$EXE" "$@"
