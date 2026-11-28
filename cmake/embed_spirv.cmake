# Embeds a compiled SPIR-V module as a generated C++ header.
#
# Required variables:
#   INPUT   - path to the .spv file
#   OUTPUT  - path to the generated header
#   SYMBOL  - C++ identifier for the byte array; <SYMBOL>Size is also emitted

if(NOT DEFINED INPUT OR NOT DEFINED OUTPUT OR NOT DEFINED SYMBOL)
    message(FATAL_ERROR "embed_spirv.cmake requires INPUT, OUTPUT, and SYMBOL")
endif()

file(READ "${INPUT}" hex_content HEX)
string(LENGTH "${hex_content}" hex_length)
math(EXPR byte_count "${hex_length} / 2")
if(byte_count EQUAL 0)
    message(FATAL_ERROR "embed_spirv.cmake: '${INPUT}' is empty")
endif()

string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," byte_list "${hex_content}")
set(size_symbol "${SYMBOL}Size")

file(WRITE "${OUTPUT}"
"// Generated from ${INPUT}. Do not edit.\n"
"#pragma once\n\n"
"#include <cstddef>\n"
"#include <cstdint>\n\n"
"alignas(4) inline constexpr std::uint8_t ${SYMBOL}[] = {\n"
"    ${byte_list}\n"
"};\n\n"
"inline constexpr std::size_t ${size_symbol} = sizeof(${SYMBOL});\n")
