# Generates a C++ header with the single-page UI embedded as a raw string.
# Invoked by CMake at build time; no Python or external tools required.

if(NOT DEFINED INPUT OR NOT DEFINED OUTPUT)
    message(FATAL_ERROR "embed_web.cmake requires -DINPUT=<html> and -DOUTPUT=<header>")
endif()

if(NOT EXISTS "${INPUT}")
    message(FATAL_ERROR "Web UI source not found: ${INPUT}")
endif()

file(READ "${INPUT}" CONTENT)
get_filename_component(OUTPUT_DIR "${OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${OUTPUT_DIR}")

file(WRITE "${OUTPUT}"
"// Generated automatically from web/index.html. Do not edit.\n"
"#pragma once\n"
"\n"
"static const char kEmbeddedWebIndex[] = R\"TIKTOKCLIPER_WEB(\n"
"${CONTENT}\n"
")TIKTOKCLIPER_WEB\";\n")
