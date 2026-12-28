# JT-8000 engine (JP-8000 virtual analog, ported from bk40-home/Jteensy8000).
#
# The engine and the vendored JT sources both need C++17 (inline constexpr
# variables, generic lambdas, constexpr function bodies) while the firmware
# builds with -std=gnu++11: each source file gets the newer standard on its own
# compile line, and the vendored tree is additionally built as its own library.

file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
list(FILTER ENGINE_SOURCES EXCLUDE REGEX "/third_party/")

target_sources(preenfm3_firmware PRIVATE ${ENGINE_SOURCES})
target_include_directories(preenfm3_firmware PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/jt)

file(GLOB_RECURSE JT_VENDORED_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/jt/*.cpp)

add_library(jt8000_vendored STATIC ${JT_VENDORED_SOURCES})
set_target_properties(jt8000_vendored PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON)
target_include_directories(jt8000_vendored PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/jt)

# The firmware's optimization flags, from firmware/CMakeLists.txt: a library
# built here would otherwise be compiled at -O0, which costs 3.5x on this DSP.
#
# -Ofast is swapped for -O3: -Ofast implies -ffast-math, which changes float
# semantics in the filter and oscillator feedback paths. -O3 keeps the
# semantics identical and still inlines the per-sample helpers that -O2 leaves
# as calls (OBXaCore::process4Pole, OscCore::step, polyBlep, reflectFold).
#
# JT8000_UNROLL controls -funroll-loops. It doubles the hot code: with it on,
# OscSection::render is 12.4 KB and OscCore::render 23.7 KB against the M7's
# 16 KB I-cache; off, they are 4.9 KB and 11.4 KB, and .text is 78 KB smaller.
# Default OFF: the whole per-block hot path (26 KB) is closer to fitting the
# cache than 46 KB. Measure both on the device with `stats` before changing it:
#   cmake -B build -DJT8000_UNROLL=ON && cmake --build build
option(JT8000_UNROLL "Unroll the vendored JT-8000 DSP loops" OFF)

set(JT_VENDORED_OPT_FLAGS ${PRE_ENFM3_OPT_FLAGS})
if(JT_VENDORED_OPT_FLAGS MATCHES "-Ofast")
    list(REMOVE_ITEM JT_VENDORED_OPT_FLAGS -Ofast)
    list(APPEND JT_VENDORED_OPT_FLAGS -O3)
endif()
if(NOT JT8000_UNROLL)
    list(REMOVE_ITEM JT_VENDORED_OPT_FLAGS -funroll-loops)
endif()
# -ffunction-sections/-fdata-sections, like the firmware's own sources: without
# them the whole library is one .text and --gc-sections cannot drop what nothing
# calls. That matters now that Jp8000Engine references JpMap::applyPatch — the
# linker can then keep the importer and discard exportPatch/exportProgram.
target_compile_options(jt8000_vendored PRIVATE ${JT_VENDORED_OPT_FLAGS}
    -ffunction-sections -fdata-sections)
target_link_libraries(preenfm3_firmware PRIVATE jt8000_vendored)

# Source properties are directory scoped, and these sources belong to a target
# declared elsewhere, so the property is set in that directory.
get_target_property(PRE_ENFM3_FW_DIR preenfm3_firmware SOURCE_DIR)
set_source_files_properties(${ENGINE_SOURCES}
    DIRECTORY ${PRE_ENFM3_FW_DIR}
    PROPERTIES COMPILE_FLAGS "-std=gnu++17")
