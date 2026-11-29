#!/usr/bin/env bash
# Downloads a whisper.cpp GGML model into models/.
# Usage: ./scripts/fetch_model.sh [ggml-large-v3.bin] [--force]
set -euo pipefail

MODEL="${1:-ggml-large-v3.bin}"
FORCE="${2:-}"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="$ROOT/models"
TARGET="$OUT_DIR/$MODEL"
URL="https://huggingface.co/ggerganov/whisper.cpp/resolve/main/$MODEL"

mkdir -p "$OUT_DIR"

if [[ -f "$TARGET" && "$FORCE" != "--force" ]]; then
    SIZE="$(wc -c < "$TARGET" | tr -d ' ')"
    if [[ "$SIZE" -gt 52428800 ]]; then
        echo "Model already exists: $TARGET ($((SIZE / 1024 / 1024)) MB)"
        exit 0
    fi
fi

echo "Downloading $MODEL ..."
echo "  $URL"
TMP="$TARGET.part"
if command -v curl >/dev/null 2>&1; then
    curl -L --fail --retry 5 --retry-delay 3 -o "$TMP" "$URL"
elif command -v wget >/dev/null 2>&1; then
    wget -O "$TMP" "$URL"
else
    echo "curl or wget is required" >&2
    exit 1
fi

SIZE="$(wc -c < "$TMP" | tr -d ' ')"
if [[ "$SIZE" -lt 10485760 ]]; then
    echo "Downloaded file is too small; check the network and the model name." >&2
    exit 1
fi
mv -f "$TMP" "$TARGET"
echo "Saved $TARGET ($((SIZE / 1024 / 1024)) MB)"
echo
echo "The default config.json expects models/ggml-large-v3.bin."
echo "If you downloaded another model, update whisper.model in config.json."
