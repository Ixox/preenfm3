# FMini / Felucca-Engines ANALOG engine (MIT DSP, GPL firmware).
#
# The vendored engines are plain C99 meant to be included as a single
# translation unit, so engines/ is excluded from the glob and pulled in by
# FminiDsp.c. The tables are generated for preenFM3's sample rate.

set(FMINI_DIR      ${CMAKE_CURRENT_SOURCE_DIR})
set(FMINI_GEN_DIR  ${CMAKE_CURRENT_BINARY_DIR}/generated/fmini)
set(FMINI_TABLES   ${FMINI_GEN_DIR}/fe_tables.h)

find_package(Python3 COMPONENTS Interpreter REQUIRED)

add_custom_command(
    OUTPUT ${FMINI_TABLES}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${FMINI_GEN_DIR}
    COMMAND ${Python3_EXECUTABLE} ${FMINI_DIR}/tools/gen_engine_tables.py
            --fs 47916 ${FMINI_TABLES}
    DEPENDS ${FMINI_DIR}/tools/gen_engine_tables.py
    COMMENT "Generating FMini engine tables (47916 Hz)"
    VERBATIM)
add_custom_target(fmini_generated DEPENDS ${FMINI_TABLES})

file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

# engines/ is included by FminiDsp.c, never compiled on its own.
list(FILTER ENGINE_SOURCES EXCLUDE REGEX "/engines/")
# tools/ holds host programs (the bank generator), not firmware sources.
list(FILTER ENGINE_SOURCES EXCLUDE REGEX "/tools/")

target_sources(preenfm3_firmware PRIVATE ${ENGINE_SOURCES})
target_include_directories(preenfm3_firmware PRIVATE
    ${FMINI_DIR}
    ${FMINI_DIR}/engines
    ${FMINI_GEN_DIR})
add_dependencies(preenfm3_firmware fmini_generated)

# FMINI.BNK (SD-card artifact, not part of the firmware): build with
#   cmake --build build --target fmini_bank
# and copy /tmp/FMINI.BNK to 0:/pfm3/ on the SD card.
set(FMINI_BANK /tmp/FMINI.BNK)
add_custom_target(fmini_bank
    COMMAND ${CMAKE_COMMAND} -E make_directory ${FMINI_GEN_DIR}
    COMMAND c++ -std=c++11 -O2
            -I${FMINI_DIR} -I${FMINI_DIR}/../.. -I${FMINI_DIR}/../../synth
            -I${FMINI_DIR}/../pfm3 -I${FMINI_DIR}/../../../../preen_lib/include
            ${FMINI_DIR}/tools/gen_fmini_bank.cpp
            -o ${FMINI_GEN_DIR}/gen_fmini_bank
    COMMAND ${FMINI_GEN_DIR}/gen_fmini_bank ${FMINI_BANK}
    DEPENDS ${FMINI_DIR}/tools/gen_fmini_bank.cpp
            ${FMINI_DIR}/FminiStorage.h
            ${FMINI_DIR}/FminiParams.h
    COMMENT "Generating FMINI.BNK"
    VERBATIM)
