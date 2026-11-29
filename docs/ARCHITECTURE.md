# Архитектура TiktokCliper

## Поток данных

```
HTTP POST /api/process
        │
        ▼
TaskManager (один worker-поток)
        │
        ▼
Pipeline::run
  1. Downloader ── yt-dlp ──► work/job_<id>/source/*.mp4 + *.info.json
  2. Analyzer
       ├─ Media (FFmpeg C API) ──► audio16k.wav, RMS/ZCR, motion/sharpness
       ├─ WhisperEngine ────────► transcript (один раз на VOD, кэш)
       ├─ LlmClient ────────────► semantic scores (батчи, кэш)
       └─ окна 30/5 с, веса, IoU-отбор ──► ClipCandidate[]
  3. ThreadPool(N = hardware_concurrency)
       └─ на каждый клип:
            Clipper (stream-copy → re-encode fallback)
            [WebcamEnhancer] (Real-ESRGAN → FFmpeg fallback)
            Compositor (stack | overlay | crop)
            Subtitler (SRT → libass burn-in)
            CoverGenerator (OpenCV + FreeType)
            move в output/
  4. ClipStore.add + Profile.add_clip (incremental)
```

## Потоки и синхронизация

- **HTTP-сервер** — cpp-httplib, пул из `server.http_threads` потоков.
- **TaskManager** — ровно один фоновый worker; `start()` возвращает `409`, если
  задача уже идёт. Состояние защищено `std::mutex`, снимок отдаётся через
  `status()`.
- **Analyzer** — два `std::async` (аудио и motion) параллельно; Whisper и LLM
  выполняются последовательно после них.
- **Клипы** — `ThreadPool` с числом потоков `hardware_concurrency()`. Каждый
  клип полностью независим: свой каталог `work/job_<id>/clips/NN/`, свои
  промежуточные файлы. Общие объекты (`ClipStore`, `Profile`, progress callback)
  потокобезопасны.
- **Отмена** — единый `std::atomic<bool>`; `ProcessRunner` опрашивает его каждые
  100 мс, убивает дерево процессов (Windows Job Object / POSIX process group),
  после чего worker завершает пайплайн со статусом `cancelled`.

## Ключевые решения

### Нативный FFmpeg vs CLI

Нативный C API используется для декодирования и анализа (аудио/видео), потому что
это даёт точные покадровые метрики без временных файлов. FFmpeg CLI применяется для
сложных фильтров (`vstack`, `overlay`, `subtitles`, `libx264`), где повторять
filter graph в C API нецелесообразно.

### Одно окно Whisper на VOD

`WhisperEngine::transcribe` загружает модель один раз и читает WAV чанками по
`chunk_sec` (по умолчанию 900 с) с перекрытием 5 с. Это ограничивает RAM и
позволяет обрабатывать многочасовые VOD. Результат кэшируется по SHA-256 от
пути/размера/времени источника, модели и параметров. Субтитры каждого клипа
вырезаются из общего транскрипта, а не распознаются заново.

### Оценка моментов

Для каждого окна:

```
audio  = clamp(5 + 1.6 * mean(top 25% z(log1p(rms*1000))), 0, 10)
motion = clamp(mean(normalized(absdiff + laplacian variance)) * 10, 0, 10)
llm    = JSON score 0..10 от LLM
score  = (0.25*audio + 0.25*motion + 0.5*llm) / sum(weights)
```

Если LLM недоступна, веса аудио/движения перенормируются, чтобы порог 7.0
оставался осмысленным. Кандидаты сортируются по баллу; пересечения с IoU > 0.3
отбрасываются; добавляется padding 5 с; клипы короче `min_clip_sec` отбрасываются.

### 9:16 композиция

- `stack`: игра `1080×1280` + вебка `1080×640` (сумма 1920).
- `overlay`: игра на весь кадр, вебка `540×540` в углу.
- `crop`: центральный кроп 9:16.

Если отдельной вебки нет, но задан `webcam_bbox`, исходный кадр делится через
`split` на игровую часть и кроп вебки. Иначе используется `crop`.

### Субтитры

`Subtitler::write_srt` берёт сегменты полного транскрипта, пересекающиеся с
клипом, переводит время в локальное, переносит строки по `max_chars` и пишет SRT.
`Subtitler::burn` запускает FFmpeg с cwd = каталог клипа, поэтому в фильтре
`subtitles=subtitles.srt:fontsdir=fonts` нет проблем с экранированием Windows
путей. Шрифт копируется в `clip_dir/fonts`.

### Обложки

`CoverGenerator` открывает клип через OpenCV, пробует 12 позиций, выбирает кадр с
максимальной дисперсией лапласиана, вписывает его в верхние 1080×1080 шаблона
1080×1440, затемняет низ градиентом, рисует бейдж оценки, заголовок и ник через
FreeType (UTF-8) с обводкой и тенью.

### Процессы

`process.cpp` — кроссплатформенный runner без shell:

- Windows: `CreateProcessW`, анонимные pipes, Job Object с
  `KILL_ON_JOB_CLOSE`, чтение stdout/stderr в отдельных потоках, UTF-8 ↔ UTF-16.
- POSIX: `fork`/`execv`, `setpgid`, `kill(-pid)`, `waitpid(WNOHANG)`.
- Таймаут и отмена опрашиваются в цикле; частичный вывод сохраняется и доступен
  через `ProcessResult::output_tail()`.

### Веб-интерфейс

`web/index.html` — самодостаточная страница (CSS/JS inline, без CDN). При сборке
`cmake/embed_web.cmake` генерирует `embedded_web.h` с raw string, поэтому
бинарник не зависит от внешних файлов UI. `web/` остаётся источником для
разработки.

### Хранилища

- `output/clips.json` — JSON-массив, новые сверху. `ClipStore` защищён мьютексом,
  атомарно пишет через `.tmp` + rename.
- `output/profile.json` — имя, ник, аватар, последние 20 клипов. `Profile`
  генерирует avatar.png 512×512 при отсутствии.
- `cache/transcripts/*.json`, `cache/llm/*.json` — кэши Whisper и LLM.

## Расширение

- Новый анализатор: добавьте поле в `Window`, посчитайте метрику в
  `Analyzer::analyze`, добавьте вес в `AnalyzerConfig` и `config.cpp`.
- Новый layout: добавьте ветку в `Compositor::compose` и значение в
  `AppConfig::validate`.
- Новый LLM-провайдер: расширьте `provider_url()` и `request()` в `llm.cpp`.
- Новый этап пайплайна: добавьте шаг в `process_clip()` и обновите прогресс
  (диапазоны 0–100 на клип).
