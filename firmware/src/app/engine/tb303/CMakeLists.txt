# TB-303 engine (Open303 + Devilfish + drive).
#
# The band-limited wavetables are generated on the host and stored as shared
# `const float` arrays in flash; the firmware defines TB303_STATIC_TABLES and
# never runs the FFT/mipmap code.

set(TB303_DIR      ${CMAKE_CURRENT_SOURCE_DIR})
set(TB303_GEN_DIR  ${CMAKE_CURRENT_BINARY_DIR}/generated/tb303)
set(TB303_WAVETABLES ${TB303_GEN_DIR}/tb303_wavetables.h)
set(TB303_GENERATOR  ${TB303_GEN_DIR}/gen_wavetables)

# Host compiler: the generator cannot use the ARM cross-compiler.
find_program(TB303_HOST_CXX NAMES c++ g++ clang++)
if(NOT TB303_HOST_CXX)
    message(FATAL_ERROR "tb303: a host C++ compiler (c++/g++/clang++) is required to generate wavetables")
endif()

add_custom_command(
    OUTPUT ${TB303_WAVETABLES}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${TB303_GEN_DIR}
    COMMAND ${TB303_HOST_CXX} -std=c++11 -O2 -I${TB303_DIR}/open303
            ${TB303_DIR}/tools/gen_wavetables.cpp
            ${TB303_DIR}/open303/rosic_MipMappedWaveTable.cpp
            ${TB303_DIR}/open303/rosic_FourierTransformerRadix2.cpp
            ${TB303_DIR}/open303/rosic_Complex.cpp
            ${TB303_DIR}/open303/rosic_RealFunctions.cpp
            ${TB303_DIR}/open303/rosic_NumberManipulations.cpp
            ${TB303_DIR}/open303/rosic_FunctionTemplates.cpp
            ${TB303_DIR}/open303/GlobalFunctions.cpp
            -o ${TB303_GENERATOR}
    COMMAND ${TB303_GENERATOR} ${TB303_WAVETABLES}
    DEPENDS
        ${TB303_DIR}/tools/gen_wavetables.cpp
        ${TB303_DIR}/open303/rosic_MipMappedWaveTable.cpp
        ${TB303_DIR}/open303/rosic_MipMappedWaveTable.h
        ${TB303_DIR}/open303/rosic_FourierTransformerRadix2.cpp
    COMMENT "Generating TB-303 wavetables"
    VERBATIM)
add_custom_target(tb303_generated DEPENDS ${TB303_WAVETABLES})

file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

# Exclude the host generator and the generator-only DSP (FFT/mipmap). The
# firmware only needs the static-table reader.
list(FILTER ENGINE_SOURCES EXCLUDE REGEX "/tools/")
list(FILTER ENGINE_SOURCES EXCLUDE REGEX "rosic_FourierTransformerRadix2\\.cpp$")
list(FILTER ENGINE_SOURCES EXCLUDE REGEX "rosic_MipMappedWaveTable\\.cpp$")
list(FILTER ENGINE_SOURCES EXCLUDE REGEX "rosic_Complex\\.cpp$")
list(FILTER ENGINE_SOURCES EXCLUDE REGEX "fft4g\\.c$")

target_sources(preenfm3_firmware PRIVATE ${ENGINE_SOURCES})
target_include_directories(preenfm3_firmware PRIVATE
    ${TB303_DIR}
    ${TB303_DIR}/open303
    ${TB303_GEN_DIR})
target_compile_definitions(preenfm3_firmware PRIVATE TB303_STATIC_TABLES)
add_dependencies(preenfm3_firmware tb303_generated)
