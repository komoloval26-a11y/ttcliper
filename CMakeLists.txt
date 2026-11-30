cmake_minimum_required(VERSION 3.25)

project(TiktokCliper VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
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
find_package(OpenCV CONFIG REQUIRED)
find_package(CURL CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(Freetype REQUIRED)

# ---------------------------------------------------------------------------
# cpp-httplib (vcpkg exports httplib::httplib; fall back to a plain header).
# ---------------------------------------------------------------------------
find_package(httplib CONFIG QUIET)
if(TARGET httplib::httplib)
    set(HTTPLIB_TARGET httplib::httplib)
elseif(TARGET httplib::cpp-httplib)
    set(HTTPLIB_TARGET httplib::cpp-httplib)
else()
    find_path(HTTPLIB_INCLUDE_DIR httplib.h)
    if(NOT HTTPLIB_INCLUDE_DIR)
        message(FATAL_ERROR "httplib.h not found. Install cpp-httplib with vcpkg.")
    endif()
    add_library(tiktokcliper_httplib INTERFACE)
    target_include_directories(tiktokcliper_httplib INTERFACE "${HTTPLIB_INCLUDE_DIR}")
    set(HTTPLIB_TARGET tiktokcliper_httplib)
endif()

# ---------------------------------------------------------------------------
# FFmpeg has no official CMake config in vcpkg; locate headers and import libs.
# ---------------------------------------------------------------------------
find_path(FFMPEG_INCLUDE_DIR libavformat/avformat.h)
find_library(AVFORMAT_LIBRARY NAMES avformat)
find_library(AVCODEC_LIBRARY NAMES avcodec)
find_library(AVUTIL_LIBRARY NAMES avutil)
find_library(SWSCALE_LIBRARY NAMES swscale)
find_library(SWRESAMPLE_LIBRARY NAMES swresample)

if(NOT FFMPEG_INCLUDE_DIR OR NOT AVFORMAT_LIBRARY OR NOT AVCODEC_LIBRARY
   OR NOT AVUTIL_LIBRARY OR NOT SWSCALE_LIBRARY OR NOT SWRESAMPLE_LIBRARY)
    message(FATAL_ERROR
        "FFmpeg development files not found.\n"
        "Install the vcpkg 'ffmpeg' port and make sure CMAKE_TOOLCHAIN_FILE points "
        "to vcpkg.cmake, or install FFmpeg development packages system-wide.")
endif()

add_library(tiktokcliper_ffmpeg INTERFACE)
target_include_directories(tiktokcliper_ffmpeg INTERFACE "${FFMPEG_INCLUDE_DIR}")
target_link_libraries(tiktokcliper_ffmpeg INTERFACE
    "${AVFORMAT_LIBRARY}"
    "${AVCODEC_LIBRARY}"
    "${AVUTIL_LIBRARY}"
    "${SWSCALE_LIBRARY}"
    "${SWRESAMPLE_LIBRARY}")

# ---------------------------------------------------------------------------
# whisper.cpp (pinned). One model is loaded once per VOD by whisper_engine.cpp.
# ---------------------------------------------------------------------------
if(TIKTOKCLIPER_WITH_WHISPER)
    include(FetchContent)
    set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)
    set(WHISPER_SUPPORT_SDL2 OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        whisper_cpp
        GIT_REPOSITORY https://github.com/ggerganov/whisper.cpp.git
        GIT_TAG v1.7.4
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(whisper_cpp)
    if(TARGET whisper)
        set(WHISPER_TARGET whisper)
    elseif(TARGET whisper::whisper)
        set(WHISPER_TARGET whisper::whisper)
    else()
        message(FATAL_ERROR "whisper.cpp was fetched but no 'whisper' target was found")
    endif()
endif()

# ---------------------------------------------------------------------------
# Embedded single-page web UI.
# ---------------------------------------------------------------------------
set(WEB_INDEX "${CMAKE_CURRENT_SOURCE_DIR}/web/index.html")
set(EMBEDDED_WEB_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/embedded_web.h")
add_custom_command(
    OUTPUT "${EMBEDDED_WEB_HEADER}"
    COMMAND ${CMAKE_COMMAND}
            -DINPUT=${WEB_INDEX}
            -DOUTPUT=${EMBEDDED_WEB_HEADER}
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_web.cmake"
    DEPENDS "${WEB_INDEX}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_web.cmake"
    COMMENT "Embedding web/index.html into the executable"
    VERBATIM)

set(TIKTOKCLIPER_SOURCES
    src/main.cpp
    src/analyzer.cpp
    src/clipper.cpp
    src/clip_store.cpp
    src/compositor.cpp
    src/config.cpp
    src/cover_gen.cpp
    src/downloader.cpp
    src/ffmpeg_util.cpp
    src/llm.cpp
    src/media.cpp
    src/pipeline.cpp
    src/process_runner.cpp
    src/profile.cpp
    src/subtitler.cpp
    src/task_manager.cpp
    src/text_render.cpp
    src/util.cpp
    src/webcam_enhancer.cpp
    src/web_server.cpp
    src/whisper_engine.cpp
    "${EMBEDDED_WEB_HEADER}")

add_executable(TiktokCliper ${TIKTOKCLIPER_SOURCES})

target_include_directories(TiktokCliper PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_BINARY_DIR}/generated")

target_compile_definitions(TiktokCliper PRIVATE
    TIKTOKCLIPER_VERSION="${PROJECT_VERSION}")

target_link_libraries(TiktokCliper PRIVATE
    Threads::Threads
    opencv_core
    opencv_imgproc
    opencv_imgcodecs
    opencv_videoio
    CURL::libcurl
    nlohmann_json::nlohmann_json
    Freetype::Freetype
    ${HTTPLIB_TARGET}
    tiktokcliper_ffmpeg)

if(TIKTOKCLIPER_WITH_WHISPER)
    target_link_libraries(TiktokCliper PRIVATE ${WHISPER_TARGET})
    # whisper.cpp builds shared ggml/whisper DLLs into its own output dir.
    # Copy them next to the app so a plain double-click works.
    add_custom_command(TARGET TiktokCliper POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE_DIR:whisper>/whisper.dll"
                "$<TARGET_FILE_DIR:whisper>/ggml.dll"
                "$<TARGET_FILE_DIR:whisper>/ggml-base.dll"
                "$<TARGET_FILE_DIR:whisper>/ggml-cpu.dll"
                "$<TARGET_FILE_DIR:TiktokCliper>"
        COMMAND ${CMAKE_COMMAND} -E echo "Copied whisper runtime DLLs"
        VERBATIM)
else()
    target_compile_definitions(TiktokCliper PRIVATE TIKTOKCLIPER_NO_WHISPER)
endif()

if(WIN32)
    target_link_libraries(TiktokCliper PRIVATE ws2_32 shell32)
endif()

if(APPLE)
    target_link_libraries(TiktokCliper PRIVATE "-framework CoreFoundation" "-framework Security")
endif()

# Keep config.json and assets next to the binary for a no-argument run from the
# build directory. The executable also searches ../config.json for IDE layouts.
add_custom_command(TARGET TiktokCliper POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/config.json"
            "$<TARGET_FILE_DIR:TiktokCliper>/config.json"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/assets"
            "$<TARGET_FILE_DIR:TiktokCliper>/assets"
    COMMENT "Copying config.json and assets next to the executable"
    VERBATIM)

include(GNUInstallDirs)
install(TARGETS TiktokCliper RUNTIME DESTINATION .)
install(FILES config.json DESTINATION .)
install(DIRECTORY assets DESTINATION .)
