# Generates a C++ header with the single-page UI embedded as adjacent raw
# string literals. MSVC limits a single string literal to 16380 bytes, so the
# HTML is split into chunks that are concatenated by the compiler.

if(NOT DEFINED INPUT OR NOT DEFINED OUTPUT)
    message(FATAL_ERROR "embed_web.cmake requires -DINPUT=<html> and -DOUTPUT=<header>")
endif()

if(NOT EXISTS "${INPUT}")
    message(FATAL_ERROR "Web UI source not found: ${INPUT}")
endif()

file(READ "${INPUT}" CONTENT)
get_filename_component(OUTPUT_DIR "${OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${OUTPUT_DIR}")

string(LENGTH "${CONTENT}" CONTENT_LENGTH)
set(CHUNK_SIZE 12000)
set(EMBEDDED "")
set(OFFSET 0)
while(OFFSET LESS CONTENT_LENGTH)
    string(SUBSTRING "${CONTENT}" ${OFFSET} ${CHUNK_SIZE} CHUNK)
    string(APPEND EMBEDDED "R\"TIKTOKCLIPER_WEB(${CHUNK})TIKTOKCLIPER_WEB\"\n")
    math(EXPR OFFSET "${OFFSET} + ${CHUNK_SIZE}")
endwhile()

file(WRITE "${OUTPUT}"
"// Generated automatically from web/index.html. Do not edit.\n"
"#pragma once\n"
"\n"
"static const char kEmbeddedWebIndex[] =\n"
"${EMBEDDED}"
";\n")
