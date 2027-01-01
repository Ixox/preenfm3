# PreenWave, the wavetable engine, and the generator of its factory tables.
find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(PREENWAVE_GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated/preenwave)
set(PREENWAVE_TABLES  ${PREENWAVE_GEN_DIR}/preenwave_tables.h)
set(PREENWAVE_TOOL    ${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_wavetables.py)

option(PRE_ENFM3_PREENWAVE_LITE "PreenWave with 2 factory tables and one .wav file" OFF)

# The small and prod firmwares only have the first tables, Analog and Vowels,
# and room for one .wav file.
if(PRE_ENFM3_SMALL OR PRE_ENFM3_PREENWAVE_LITE)
    set(PREENWAVE_TABLE_COUNT 2)
    target_compile_definitions(preenfm3_firmware PRIVATE PREENWAVE_LITE)
else()
    set(PREENWAVE_TABLE_COUNT 8)
endif()

add_custom_command(
    OUTPUT ${PREENWAVE_TABLES}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${PREENWAVE_GEN_DIR}
    COMMAND ${Python3_EXECUTABLE} ${PREENWAVE_TOOL} ${PREENWAVE_TABLES} ${PREENWAVE_TABLE_COUNT}
    DEPENDS ${PREENWAVE_TOOL}
    COMMENT "Generating the PreenWave wavetables"
    VERBATIM
)
add_custom_target(preenwave_generated DEPENDS ${PREENWAVE_TABLES})

file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

target_sources(preenfm3_firmware PRIVATE ${ENGINE_SOURCES})
target_include_directories(preenfm3_firmware PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${PREENWAVE_GEN_DIR})
add_dependencies(preenfm3_firmware preenwave_generated)
