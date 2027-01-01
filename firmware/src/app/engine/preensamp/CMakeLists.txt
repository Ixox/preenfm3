# PreenSamp sample-playback engine.
option(PRE_ENFM3_PREENSAMP_LITE "Write LITE over the PreenSamp logo" OFF)

if(PRE_ENFM3_PREENSAMP_LITE)
    target_compile_definitions(preenfm3_firmware PRIVATE PREENSAMP_LITE)
endif()

file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

target_sources(preenfm3_firmware PRIVATE ${ENGINE_SOURCES})
target_include_directories(preenfm3_firmware PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})
