FROM debian:bookworm-slim AS build
ENV DEBIAN_FRONTEND=noninteractive VCPKG_ROOT=/opt/vcpkg
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential cmake ninja-build git curl ca-certificates pkg-config \
    libavformat-dev libavcodec-dev libavutil-dev libswscale-dev libswresample-dev \
    libopencv-dev libcurl4-openssl-dev zlib1g-dev libssl-dev libpng-dev libjpeg-dev libfreetype-dev \
    && rm -rf /var/lib/apt/lists/*
RUN git clone --depth 1 https://github.com/microsoft/vcpkg /opt/vcpkg && /opt/vcpkg/bootstrap-vcpkg.sh -disableMetrics
WORKDIR /src
COPY worker-cpp ./
RUN cmake -S . -B build -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE=/opt/vcpkg/scripts/buildsystems/vcpkg.cmake \
      -DVCPKG_TARGET_TRIPLET=x64-linux \
      -DVCPKG_INSTALLED_DIR=/opt/vcpkg-installed \
    && cmake --build build -j

FROM debian:bookworm-slim
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
    ffmpeg libopencv-core4.6 libopencv-imgproc4.6 libopencv-imgcodecs4.6 libopencv-videoio4.6 \
    libcurl4 zlib1g libpng16-16 libjpeg62-turbo libfreetype6 ca-certificates \
    && rm -rf /var/lib/apt/lists/* \
    && useradd -r -u 10001 -m app
WORKDIR /worker
COPY --from=build --chown=10001:10001 /src/build/TiktokCliperWorker /worker/TiktokCliperWorker
COPY --from=build --chown=10001:10001 /src/build /worker/build
COPY worker-cpp/assets /worker/assets
RUN mkdir -p /srv/worker/input /srv/worker/output /models /tmp/tiktokcliper-worker \
    && chown -R 10001:10001 /srv/worker/output /tmp/tiktokcliper-worker
USER 10001
ENV WORKER_INPUT_DIR=/srv/worker/input WORKER_OUTPUT_DIR=/srv/worker/output \
    WORKER_MODEL_PATH=/models/ggml-base.bin WORKER_FONTS_DIR=/worker/assets/fonts \
    FFMPEG_BIN=/usr/bin/ffmpeg FFPROBE_BIN=/usr/bin/ffprobe \
    LD_LIBRARY_PATH=/worker/build
# No DB secrets, social tokens, Google keys, or internet-egress requirements inside worker.
ENTRYPOINT ["/worker/TiktokCliperWorker"]
