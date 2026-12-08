# Common parameter model: engine-neutral Arp/Fx/preset-name blocks and the
# descriptor types shared by every engine. Compiled even when no engine is
# listed in EngineList.def.
file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

target_sources(preenfm3_firmware PRIVATE ${ENGINE_SOURCES})
target_include_directories(preenfm3_firmware PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})
