cmake_minimum_required(VERSION 3.25)
project(TiktokCliperWorker VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(TIKTOKCLIPER_WITH_WHISPER "Build whisper.cpp from source with FetchContent" ON)
option(TIKTOKCLIPER_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

if(MSVC)
    add_compile_options(/utf-8 /W4 /permissive- /Zc:__cplusplus)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
    if(TIKTOKCLIPER_WARNINGS_AS_ERRORS)
        add_compile_options(/WX)
    endif()
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
    if(TIKTOKCLIPER_WARNINGS_AS_ERRORS)
        add_compile_options(-Werror)
    endif()
endif()

find_package(Threads REQUIRED)
find_package(CURL REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(OpenCV CONFIG REQUIRED)
find_package(Freetype REQUIRED)
find_package(hiredis CONFIG REQUIRED)

# FFmpeg discovery for vcpkg and system FFmpeg.
find_path(FFMPEG_INCLUDE_DIR libavformat/avformat.h)
find_library(AVFORMAT_LIBRARY avformat)
find_library(AVCODEC_LIBRARY avcodec)
find_library(AVUTIL_LIBRARY avutil)
find_library(SWSCALE_LIBRARY swscale)
find_library(SWRESAMPLE_LIBRARY swresample)
if(NOT FFMPEG_INCLUDE_DIR OR NOT AVFORMAT_LIBRARY OR NOT AVCODEC_LIBRARY OR NOT AVUTIL_LIBRARY)
    message(FATAL_ERROR "FFmpeg development files not found")
endif()

add_library(tiktokcliper_ffmpeg INTERFACE)
target_include_directories(tiktokcliper_ffmpeg INTERFACE "${FFMPEG_INCLUDE_DIR}")
target_link_libraries(tiktokcliper_ffmpeg INTERFACE
    "${AVFORMAT_LIBRARY}"
    "${AVCODEC_LIBRARY}"
    "${AVUTIL_LIBRARY}"
    "${SWSCALE_LIBRARY}"
    "${SWRESAMPLE_LIBRARY}")

# whisper.cpp pinned. No HTTP, no DB, no internet inside the worker.
if(TIKTOKCLIPER_WITH_WHISPER)
    include(FetchContent)
    set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(whisper_cpp
        GIT_REPOSITORY https://github.com/ggerganov/whisper.cpp.git
        GIT_TAG v1.7.4
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(whisper_cpp)
endif()

set(TIKTOKCLIPER_SOURCES
    src/worker_main.cpp
    src/analyzer.cpp
    src/clipper.cpp
    src/compositor.cpp
    src/config.cpp
    src/cover_gen.cpp
    src/ffmpeg_util.cpp
    src/llm.cpp
    src/media.cpp
    src/process_runner.cpp
    src/redis_streams.cpp
    src/subtitler.cpp
    src/text_render.cpp
    src/util.cpp
    src/whisper_engine.cpp)

add_executable(TiktokCliperWorker ${TIKTOKCLIPER_SOURCES})
target_include_directories(TiktokCliperWorker PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(TiktokCliperWorker PRIVATE TIKTOKCLIPER_VERSION="${PROJECT_VERSION}")
target_link_libraries(TiktokCliperWorker PRIVATE
    Threads::Threads
    opencv_core
    opencv_imgproc
    opencv_imgcodecs
    opencv_videoio
    CURL::libcurl
    nlohmann_json::nlohmann_json
    Freetype::Freetype
    hiredis::hiredis
    tiktokcliper_ffmpeg)

if(TIKTOKCLIPER_WITH_WHISPER)
    target_include_directories(TiktokCliperWorker PRIVATE
        "${whisper_cpp_SOURCE_DIR}/include"
        "${whisper_cpp_SOURCE_DIR}/ggml/include")
    target_link_libraries(TiktokCliperWorker PRIVATE whisper)
    target_compile_definitions(TiktokCliperWorker PRIVATE TIKTOKCLIPER_WITH_WHISPER=1)
    add_custom_command(TARGET TiktokCliperWorker POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:whisper> $<TARGET_FILE_DIR:TiktokCliperWorker>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:ggml> $<TARGET_FILE_DIR:TiktokCliperWorker>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:ggml-base> $<TARGET_FILE_DIR:TiktokCliperWorker>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:ggml-cpu> $<TARGET_FILE_DIR:TiktokCliperWorker>)
endif()
