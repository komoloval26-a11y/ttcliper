# TiktokCliper

Локальное приложение на **C++20** для превращения Twitch/YouTube VOD в вертикальные
TikTok-клипы 1080×1920: скачивание, поиск ярких моментов, нарезка, субтитры, обложки
3:4 и веб-интерфейс.

```
ссылка → yt-dlp → анализ (аудио + движение + Whisper + LLM)
       → параллельная нарезка клипов → 9:16 → субтитры → обложка → output/
```

## Возможности

- Скачивание Twitch VOD, клипов Twitch, YouTube и youtu.be через внешний `yt-dlp`.
- Анализ всего VOD скользящим окном **30 с с шагом 5 с**:
  - аудио: RMS + zero-crossing rate (нативный FFmpeg C API);
  - движение: absdiff + дисперсия лапласиана (OpenCV, 320×180, 5 fps);
  - смысл: батчевая оценка расшифровки через Ollama или OpenAI-совместимый API;
  - итоговый балл: `0.25*audio + 0.25*motion + 0.5*llm` (веса настраиваются);
  - жадный отбор, удаление пересечений с IoU > 0.3, отступ 5 с, порог 7.0.
- Whisper.cpp **один раз на весь VOD** (внутренние чанки по 15 минут, кэш на диске),
  автоопределение RU/EN.
- Параллельная обработка клипов (`std::thread`, `N = hardware_concurrency`):
  нарезка → 9:16 → субтитры libass → обложка 3:4.
- Раскладки 9:16: `stack` (игра + вебка), `overlay` (вебка поверх игры), `crop`.
- Улучшение вебки: фильтры FFmpeg по умолчанию, опционально Real-ESRGAN.
- Обложки 1080×1440 с шаблоном, оценкой, заголовком и ником.
- Профиль стримера и последние 20 клипов в `output/profile.json`.
- REST API + тёмный русскоязычный веб-интерфейс.
- Graceful degradation: без Whisper/LLM/Real-ESRGAN приложение продолжает работать
  с предупреждениями.

## Требования

| Компонент | Версия / примечание |
|---|---|
| Компилятор | MSVC 2022 (19.3+) или GCC 11+/Clang 14+ |
| CMake | ≥ 3.25 |
| vcpkg | manifest-режим, triplet `x64-windows` (Windows) |
| FFmpeg | CLI `ffmpeg`/`ffprobe` в PATH **и** dev-библиотеки из vcpkg |
| yt-dlp | отдельный бинарник в PATH |
| Whisper | модель `models/ggml-large-v3.bin` (или другая GGML) |
| LLM | Ollama с `qwen2.5:7b` **или** OpenAI-совместимый endpoint |
| OpenCV | ставится через vcpkg |
| Real-ESRGAN | опционально, `real-esrgan-ncnn-vulkan` в PATH |

Python не требуется. Все зависимости C++ ставятся через vcpkg.

## Быстрый старт (Windows)

### 1. Инструменты

```powershell
winget install --id Git.Git -e
winget install --id Kitware.CMake -e
winget install --id Microsoft.VisualStudio.2022.BuildTools -e `
  --override "--quiet --wait --norestart --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
winget install --id Gyan.FFmpeg -e
winget install --id yt-dlp.yt-dlp -e
```

Установите vcpkg:

```powershell
git clone https://github.com/microsoft/vcpkg C:\vcpkg
C:\vcpkg\bootstrap-vcpkg.bat
setx VCPKG_ROOT C:\vcpkg
```

Перезапустите терминал, чтобы `VCPKG_ROOT` появился в окружении.

### 2. Модель Whisper

```powershell
cd tiktokcliper
.\scripts\fetch_model.ps1
# или smaller/faster:
.\scripts\fetch_model.ps1 -Model ggml-medium.bin
```

По умолчанию `config.json` ждёт `models/ggml-large-v3.bin`. Если скачали другую
модель, поправьте `whisper.model`.

### 3. LLM (опционально, но рекомендуется)

```powershell
winget install --id Ollama.Ollama -e
ollama pull qwen2.5:7b
ollama serve
```

Без LLM приложение работает, но смысловая оценка отключается: итоговый балл
пересчитывается только по аудио и движению.

### 4. Сборка

```powershell
cd tiktokcliper
cmake --preset windows-msvc
cmake --build --preset windows-msvc-release
```

Либо вручную:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake" `
  -DVCPKG_TARGET_TRIPLET=x64-windows
cmake --build build --config Release
```

Первый конфиг соберёт `ffmpeg`, `opencv4`, `curl`, `nlohmann-json`, `freetype`,
`cpp-httplib` и `whisper.cpp` (через FetchContent). Это долго — 15–40 минут.

Готовый бинарник:

```
build\windows-msvc\Release\TiktokCliper.exe
```

Рядом автоматически копируются `config.json` и `assets/`.

### 5. Запуск

```powershell
.\build\windows-msvc\Release\TiktokCliper.exe
```

Откройте <http://127.0.0.1:8080>. Для автоматического открытия браузера:

```powershell
.\TiktokCliper.exe --open-browser
```

Проверка зависимостей без запуска сервера:

```powershell
.\TiktokCliper.exe --check
```

## Быстрый старт (Linux / macOS)

```bash
# Debian/Ubuntu: компилятор, cmake, ffmpeg, curl, freetype
sudo apt install build-essential cmake pkg-config ffmpeg libcurl4-openssl-dev \
                 libfreetype6-dev libopencv-dev nlohmann-json3-dev

# yt-dlp
pipx install yt-dlp   # или скачайте бинарник с github.com/yt-dlp/yt-dlp

# vcpkg
git clone https://github.com/microsoft/vcpkg ~/vcpkg
~/vcpkg/bootstrap-vcpkg.sh
export VCPKG_ROOT=~/vcpkg

./scripts/fetch_model.sh
cmake --preset ninja-release
cmake --build --preset ninja-release
./build/ninja-release/TiktokCliper
```

Для macOS используйте `brew install cmake ffmpeg yt-dlp` и тот же CMake-пресет.

## Конфигурация

Все пути в `config.json` относительны каталога файла конфига. Основные секции:

| Секция | Ключи |
|---|---|
| `server` | `host`, `port`, `http_threads`, `open_browser` |
| `paths` | `output`, `work`, `cache`, `models`, `assets`, `fonts`, `log_file`, `profile_file`, `clips_file` |
| `binaries` | `yt_dlp`, `ffmpeg`, `ffprobe`, `real_esrgan` |
| `downloader` | `format`, `cookies_file`, `cookies_from_browser`, `proxy`, `retries`, `extra_args` |
| `analyzer` | `window_sec`, `step_sec`, `padding_sec`, `min_score`, `min_clip_sec`, `max_clips`, веса, `llm_max_windows` |
| `llm` | `enabled`, `provider` (`ollama`/`openai`), `base_url`, `model`, `api_key`, `batch_size` |
| `whisper` | `enabled`, `model`, `language` (`auto`/`ru`/`en`), `threads`, `use_gpu`, `chunk_sec` |
| `compositor` | `width`, `height`, `webcam_height`, `game_height`, `layout`, `webcam_position`, `webcam_bbox`, `webcam_path` |
| `subtitles` | `enabled`, `font_name`, `font_file`, `font_size`, `margin_v`, `max_chars`, цвета ASS |
| `cover` | `enabled`, `width`, `height`, `template_path`, `font_file` |
| `enhance` | `enabled`, `real_esrgan`, `filter_chain`, `upscale_factor` |

Высота панелей нормализуется: `webcam_height + game_height = height` (1920).
Если указать только одну высоту, вторая будет вычислена.

### Отдельная вебка

Если вебка записана отдельным файлом, положите её рядом с VOD с одним из суффиксов:

```
vod.mp4
vod.webcam.mp4
vod_webcam.mp4
vod [webcam].mp4
```

Либо задайте `compositor.webcam_path` в конфиге. Таймкоды вебки должны совпадать
с VOD. Без отдельной вебки используется `webcam_bbox` (доля кадра) или кроп 9:16.

## Выходные файлы

```
output/
  clips.json                  # массив клипов, новые сверху
  profile.json                # профиль + последние 20 клипов
  avatar.png                  # сгенерированный аватар 512×512
  clip_01_score_9.2_00-12-34.mp4
  clip_01_score_9.2_00-12-34_cover.png
  logs/tiktokcliper.log
```

Имя клипа: `clip_<номер>_score_<балл>_<начало>.mp4`. Обложка: `<stem>_cover.png`.
`clips.json` хранит относительные имена; API добавляет `video_url`, `cover_url`,
`download_url`.

## REST API

| Метод | Путь | Описание |
|---|---|---|
| GET | `/api/status` | активная задача, прогресс, история |
| POST | `/api/process` | `{"url":"..."}` → `202 {job_id}` |
| POST | `/api/cancel` | отмена активной задачи |
| GET | `/api/jobs` | история задач |
| GET | `/api/clips?limit=500` | список клипов |
| GET | `/api/clips/:id` | один клип |
| DELETE | `/api/clips/:id` | удалить клип и файлы |
| GET | `/api/clips/:id/download` | скачать MP4 |
| GET | `/api/profile` | профиль |
| PUT/POST | `/api/profile` | обновить `name`, `tiktok_nick` |
| GET | `/api/profile/avatar` | PNG-аватар |
| GET | `/api/health` | проверка yt-dlp/ffmpeg/whisper/LLM/output |
| GET | `/api/config` | безопасная копия конфига |
| GET | `/api/logs?lines=300` | хвост лога |
| GET | `/media/:file` | видео/обложка из `output/` |

## Архитектура

```
src/
  main.cpp              конфиг, CLI, жизненный цикл сервера
  config.*              загрузка/валидация config.json
  web_server.*          cpp-httplib, REST, раздача media
  task_manager.*        одна активная задача, прогресс, отмена, история
  pipeline.cpp          download → analyze → parallel clip workers
  downloader.*          yt-dlp, прогресс, метаданные
  analyzer.*            окна, веса, LLM-батчи, IoU-отбор
  media.*               нативный FFmpeg: аудио RMS/ZCR + WAV, motion
  whisper_engine.*      whisper.cpp, чанки, кэш, автоязык
  llm.*                 Ollama/OpenAI, кэш, retry/circuit breaker
  clipper.*             stream-copy + re-encode fallback
  compositor.*          stack/overlay/crop 9:16
  subtitler.*           SRT из полного транскрипта, libass burn-in
  cover_gen.*           выбор кадра, шаблон 3:4, текст
  text_render.*         FreeType UTF-8
  webcam_enhancer.*     Real-ESRGAN + FFmpeg fallback
  profile.*             профиль и последние 20 клипов
  clip_store.*          потокобезопасный clips.json
  process.*             дочерние процессы, Job Objects, отмена
  thread_pool.h         пул воркеров
  util.*, logger.h, sha256.h, types.h
web/index.html          UI, встраивается в бинарник
cmake/embed_web.cmake   генерация embedded_web.h
```

Подробнее: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## CLI

```
TiktokCliper [опции]
  --config <path>    путь к config.json
  --host <addr>      адрес HTTP-сервера
  --port <port>      порт
  --open-browser     открыть UI после старта
  --no-browser       не открывать браузер
  --check            проверить зависимости и выйти
  --log-level <lvl>  trace|debug|info|warn|error
  --version          версия
  -h, --help         справка
```

## Устранение неполадок

**`yt-dlp не найден`** — установите бинарник и проверьте `where yt-dlp` (Windows)
или `which yt-dlp`. Можно указать абсолютный путь в `binaries.yt_dlp`.

**`ffmpeg не найден`** — нужен и CLI, и dev-пакет. В vcpkg `ffmpeg` даёт библиотеки,
но не всегда кладёт `ffmpeg.exe` в PATH; поставьте `Gyan.FFmpeg` отдельно.

**Whisper-модель не найдена** — запустите `scripts/fetch_model.ps1` (Windows) или
`scripts/fetch_model.sh` (Linux/macOS). Без модели клипы создаются без субтитров,
LLM-слой пропускается.

**Ollama недоступна** — проверьте `ollama serve` и `curl http://127.0.0.1:11434/api/tags`.
После двух ошибок LLM-клиент отключается до конца задачи, чтобы не ждать таймауты.

**Порт занят** — `--port 8090` или измените `server.port`.

**Субтитры не вжигаются** — FFmpeg должен быть собран с `libass` (vcpkg-порт ffmpeg
включает его). Проверьте `ffmpeg -filters | findstr subtitles`.

**Real-ESRGAN** — опционален. Если бинарник не найден, используется фильтр-цепочка
`hqdn3d,unsharp,eq`. Для GPU-версии Real-ESRGAN положите `real-esrgan-ncnn-vulkan.exe`
в PATH или укажите путь в `binaries.real_esrgan`.

**Кириллица в путях** — все строки внутри приложения UTF-8; на Windows пути
конвертируются в wide-строки для CreateProcess и FFmpeg.

## Ограничения

- Одна активная задача за раз (тяжёлые FFmpeg/Whisper процессы не конкурируют).
- Субтитры вжигаются через FFmpeg CLI/libass; word-level karaoke — post-MVP.
- Real-ESRGAN обрабатывает кадры по одному и требует много диска/времени.
- LLM-оценка зависит от качества расшифровки; без Whisper остаются эвристики.
- Twitch может требовать cookies для VOD с ограничениями: `downloader.cookies_file`
  или `downloader.cookies_from_browser`.
- vcpkg-сборка FFmpeg не содержит программного AV1-декодера (`libdav1d`/`libaom`).
  Поэтому `downloader.format` по умолчанию предпочитает H.264 (`avc1`), затем
  VP9, и только потом любой поток. Если скачать AV1-видео всё же нужно, движение
  будет оценено как нулевое; аудио и LLM продолжат работать. Для полноценного AV1
  пересоберите FFmpeg с `libdav1d`.
- Модель Whisper по умолчанию — `ggml-base.bin` (быстро, ~141 МБ). Для лучшего
  качества укажите `ggml-large-v3.bin` в `whisper.model`.

## Лицензии

- Код проекта — MIT (добавьте LICENSE при публикации).
- Montserrat — SIL Open Font License, см. `assets/fonts/OFL.txt`.
- whisper.cpp — MIT.
- FFmpeg, OpenCV, libcurl, nlohmann/json, cpp-httplib, FreeType — собственные лицензии.
