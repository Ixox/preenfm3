# TR-909 drum engine and its vendored 9W9 DSP, samples and generator.
find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(DRUM909_DIR         ${CMAKE_CURRENT_SOURCE_DIR}/9W9)
set(DRUM909_GEN_DIR     ${CMAKE_CURRENT_BINARY_DIR}/generated/drum909)
set(DRUM909_GEN_SAMPLES ${DRUM909_GEN_DIR}/x0x_drum_samples.h)
set(DRUM909_GEN_TABLES  ${DRUM909_GEN_DIR}/x0x_drum_tables.h)

set(DRUM909_GEN_OPTS "")
if(DRUM909_NO_RIDE_NO_CRASH)
    set(DRUM909_GEN_OPTS --no-ride-crash)
endif()

add_custom_command(
    OUTPUT ${DRUM909_GEN_SAMPLES} ${DRUM909_GEN_TABLES}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${DRUM909_GEN_DIR}
    COMMAND ${Python3_EXECUTABLE} ${DRUM909_DIR}/tools/gen_drum_samples.py ${DRUM909_GEN_SAMPLES} ${DRUM909_GEN_OPTS}
    DEPENDS
        ${DRUM909_DIR}/tools/gen_drum_samples.py
        ${DRUM909_DIR}/assets/909/hh.wav
        ${DRUM909_DIR}/assets/909/ride.wav
        ${DRUM909_DIR}/assets/909/crash.wav
    COMMENT "Generating 9W9 drum sample and lookup tables"
    VERBATIM
)
add_custom_target(drum909_generated DEPENDS ${DRUM909_GEN_SAMPLES} ${DRUM909_GEN_TABLES})

file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

target_sources(preenfm3_firmware PRIVATE ${ENGINE_SOURCES})
target_include_directories(preenfm3_firmware PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${DRUM909_DIR}
    ${DRUM909_GEN_DIR})
add_dependencies(preenfm3_firmware drum909_generated)
