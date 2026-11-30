# Worker protocol (`TiktokCliperWorker`)

C++20 worker is **not** a web server. No PostgreSQL, no social tokens, no internet egress. Only:

- read `/srv/worker/input` (mounted `:ro`)
- write `/srv/worker/output`
- `/tmp` scratch
- `/models` Whisper model (mounted `:ro`)
- communicate with backend through an internal queue boundary (NestJS Redis Streams)

Current built C++ CLI:

```bash
TiktokCliperWorker render --job job.json --output result.json
TiktokCliperWorker consume                                  # Redis Streams production mode
TiktokCliperWorker render --input in.mp4 --output out.mp4 --webcam cam.mp4 --subtitles sub.ass
TiktokCliperWorker analyze --job job.json --output analysis.json
```

NestJS `RenderQueueService` publishes Redis Streams; C++ `consume` uses:

```text
XADD tiktokcliper:jobs:render MAXLEN ~ 10000 * payload <json>
queue group: tiktokcliper-workers
results: tiktokcliper:results
```

`consume` mode implements:

1. `XGROUP CREATE tiktokcliper:jobs:render tiktokcliper-workers 0 MKSTREAM`
2. `XREADGROUP GROUP tiktokcliper-workers <consumer> COUNT 1 BLOCK 1000 STREAMS tiktokcliper:jobs:render >`
3. parse `payload`, validate paths are under `/srv/worker/input`, reject `..`, reject symlinks escaping root
4. `render`
5. `XADD tiktokcliper:results * payload <result-json>`
6. `XACK tiktokcliper:jobs:render tiktokcliper-workers <id>`
7. on error retry with bounded attempts then `XADD tiktokcliper:deadletter`

## `render` payload

```json
{
  "id": "uuid",
  "tenantId": "user-uuid",
  "clipId": "clip-uuid",
  "gameplayPath": "/srv/worker/input/user/job/gameplay.mp4",
  "webcamPath": "/srv/worker/input/user/job/webcam.mp4",
  "subtitlesPath": "/srv/worker/input/user/job/subtitles.ass",
  "outputPath": "/srv/worker/output/user/clip/rendered.mp4",
  "coverPath": "/srv/worker/output/user/clip/cover.png",
  "startSec": 0,
  "endSec": 12.5,
  "durationSec": 12.5,
  "layout": "zalipalka",
  "webcamPosition": "top",
  "width": 1080,
  "height": 1920,
  "gameHeight": 1344,
  "camHeight": 576,
  "webcamHeight": 576,
  "fps": 30,
  "roundedCorners": true,
  "cornerRadius": 32,
  "webcamShadow": true,
  "subtitles": {
    "enabled": true,
    "fontName": "Montserrat",
    "fontSize": 28,
    "primaryColour": "&H00FFFFFF",
    "outlineColour": "&H00000000",
    "backColour": "&H80000000",
    "outline": 3,
    "alignment": 5,
    "marginV": 96
  }
}
```

## `zalipalka` composition

```text
[0:v]scale=1080:1344:force_original_aspect_ratio=increase,crop=1080:1344,setsar=1[game];
[1:v]scale=1080:576:force_original_aspect_ratio=increase,crop=1080:576,setsar=1,format=rgba,roundedcorners=radius=32[cam];
[cam][game]vstack=inputs=2[stack];
[stack]format=yuv420p[v];
```

- webcam TOP `[cam]` = **576** (~30%)
- gameplay BOTTOM `[game]` = **1344** (~70%)
- subtitles after composition, libass center `Alignment=5`, white text + black outline, `MarginV=96`
- `roundedcorners` optional; fallback plain RGBA / `webcamShadow`
- output `1080x1920`, `libx264`, `yuv420p`, `aac`, `+faststart`
