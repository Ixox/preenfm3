cmake_minimum_required(VERSION 3.20)

project(preenfm3_tests LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ENABLE_SANITIZERS "Build host tests with AddressSanitizer/UBSan" OFF)

set(FW ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/src/app)
set(STORAGE_TESTS ${CMAKE_CURRENT_SOURCE_DIR}/pfm3_preset_storage)

add_executable(preenfm3_tests
    test_main.cpp
    pfm3_preset_storage/format_contract_test.cpp
    pfm3_preset_storage/roundtrip_test.cpp
    pfm3_preset_storage/version_migration_test.cpp
    pfm3_preset_storage/arp_persistence_test.cpp
    pfm3_preset_storage/legacy_compatibility_test.cpp
    ${FW}/storage/Pfm3FlashFormat.cpp
    ${FW}/engine/pfm3/Pfm3PresetIO.cpp
    ${FW}/engine/pfm3/Pfm3StorageBlob.cpp
)

target_include_directories(preenfm3_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/doctest
    ${STORAGE_TESTS}
    ${FW}
    ${FW}/synth
    ${FW}/engine/pfm3
    ${FW}/storage
)

target_compile_definitions(preenfm3_tests PRIVATE
    TEST_FIXTURE_DIR="${STORAGE_TESTS}/fixtures"
)

target_compile_options(preenfm3_tests PRIVATE
    -Wall
    -Wextra
    -fno-strict-aliasing
)

if(ENABLE_SANITIZERS)
    target_compile_options(preenfm3_tests PRIVATE
        -fsanitize=address,undefined
        -fno-omit-frame-pointer
    )
    target_link_options(preenfm3_tests PRIVATE -fsanitize=address,undefined)
endif()

enable_testing()
add_test(NAME preenfm3_tests COMMAND preenfm3_tests)

# ---------------------------------------------------------------------------
# The whole synth, built for the host against tests/fakes. The library has the
# name of the firmware target because the CMakeLists.txt of the engines attach
# their sources to it. See tests/README.md.
# ---------------------------------------------------------------------------

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(FAKES ${CMAKE_CURRENT_SOURCE_DIR}/fakes)

# 32-bit like the device: the firmware assumes the size of long and of the
# pointers. Needs the 32-bit libraries of the compiler (gcc-multilib on Debian,
# lib32-gcc-libs and lib32-glibc on Arch). char is unsigned on ARM.
add_compile_options(-m32 -msse2 -mfpmath=sse -funsigned-char)
add_link_options(-m32)

# Optimised, because the tests render minutes of audio. No -Ofast: it would
# make the isfinite() checks useless.
set(HOST_OPT_FLAGS -O2 -g CACHE STRING "Optimisation flags of the host synth")
set(PRE_ENFM3_OPT_FLAGS ${HOST_OPT_FLAGS} -fno-strict-aliasing)
if(ENABLE_SANITIZERS)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

# Directory-wide: some engines build their own libraries.
add_compile_definitions(
    PFM3_ENGINE_LIST_FILE="${CMAKE_CURRENT_SOURCE_DIR}/EngineList_host.def"
    PFM3_BOARD_V3=0
    PFM3_HAS_SDRAM=0
)

file(GLOB SYNTH_SOURCES CONFIGURE_DEPENDS
    ${FW}/synth/*.c
    ${FW}/synth/*.cpp
    ${FW}/synth/compressor/*.cpp
    ${FW}/midi/*.cpp
    ${FW}/storage/*.cpp
    ${FW}/ui/*.cpp
)
# Replaced by fakes: cycle counter and DMA2D drawing.
list(REMOVE_ITEM SYNTH_SOURCES ${FW}/synth/sd_profiler.c ${FW}/ui/FirmwareTftDisplay.cpp)

add_library(preenfm3_firmware STATIC
    ${SYNTH_SOURCES}
    ${ROOT}/third_party/mutable/midipal/event_scheduler.cpp
    ${ROOT}/third_party/mutable/midipal/note_stack.cpp
    ${ROOT}/third_party/fonts/font_large.c
    ${ROOT}/third_party/fonts/font_small.c
    fakes/fake_hal.cpp
)
set_target_properties(preenfm3_firmware PROPERTIES CXX_EXTENSIONS ON)
target_include_directories(preenfm3_firmware BEFORE PUBLIC ${FAKES})
target_include_directories(preenfm3_firmware PUBLIC
    ${ROOT}/firmware/include
    ${FW}
    ${FW}/midi
    ${FW}/storage
    ${FW}/synth
    ${FW}/synth/compressor
    ${FW}/engine/pfm3
    ${FW}/engine/common
    ${FW}/ui
    ${ROOT}/firmware/src/platform/usb
    ${ROOT}/preen_lib/include
    ${ROOT}/third_party/fatfs
    ${ROOT}/third_party/adafruit_sd
    ${ROOT}/third_party/fonts
    ${ROOT}/third_party/ili9341
    ${ROOT}/third_party/mutable/midipal
)
# The firmware is written for a 32-bit target: its warnings are the business of
# the firmware build.
target_compile_options(preenfm3_firmware PRIVATE ${PRE_ENFM3_OPT_FLAGS} -w)

# FatFs defines DWORD twice, as unsigned long and as uint32_t. They are the same
# type on the device only: skip integer.h and take the types of ff.h.
target_compile_definitions(preenfm3_firmware PUBLIC _FF_INTEGER)
target_compile_options(preenfm3_firmware PUBLIC -include ff.h)

file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/EngineList_host.def ENGINE_LINES REGEX "^X\\(")
foreach(line IN LISTS ENGINE_LINES)
    string(REGEX REPLACE "^X\\(.*,[ ]*([a-z0-9]+)\\).*$" "\\1" folder "${line}")
    add_subdirectory(${FW}/engine/${folder} engine/${folder})
    # Like firmware/CMakeLists.txt.
    string(REGEX REPLACE "^X\\(([^,]*),.*$" "\\1" engine_enum "${line}")
    string(STRIP "${engine_enum}" engine_enum)
    target_compile_definitions(preenfm3_firmware PRIVATE ENGINE_ENABLED_${engine_enum})
endforeach()
add_subdirectory(${FW}/engine/common engine/common)
if(ENABLE_SANITIZERS)
    # The parameter table of the JT-8000 does not link with the ASan checks of
    # the global variables (GCC: "defined in discarded section").
    file(GLOB JT8000_SOURCES ${FW}/engine/jt8000/*.cpp)
    set_source_files_properties(${JT8000_SOURCES} PROPERTIES COMPILE_OPTIONS --param=asan-globals=0)
    target_compile_options(jt8000_vendored PRIVATE --param=asan-globals=0)
endif()

# See simulator/README.md. Needs SDL3 in 32 bits, the tests do not.
option(BUILD_SIMULATOR "Build the preenFM3 simulator" OFF)
if(BUILD_SIMULATOR)
    add_subdirectory(${ROOT}/simulator simulator)
endif()

# The simulator has its own version of these fakes.
add_library(test_harness OBJECT
    fakes/fake_display.cpp
    fakes/fake_fatfs.cpp
    fakes/fake_leds.cpp
    fakes/fake_usb.cpp
    harness/SynthHarness.cpp
    harness/AudioAnalysis.cpp
)
set_target_properties(test_harness PROPERTIES CXX_EXTENSIONS ON)
target_include_directories(test_harness PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/harness)
target_compile_options(test_harness PRIVATE ${PRE_ENFM3_OPT_FLAGS} -w)
target_link_libraries(test_harness PUBLIC preenfm3_firmware)

# Each test case runs in its own process: the synth is made of global objects.
# The list is read from the program itself when ctest starts. A comma separates two
# names for doctest: it is escaped. A test that runs nothing fails.
function(add_synth_tests name)
    add_executable(${name} test_main.cpp ${ARGN})
    target_link_libraries(${name} PRIVATE test_harness)
    target_include_directories(${name} PRIVATE ${ROOT}/third_party/doctest)
    target_compile_definitions(${name} PRIVATE
        GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/sound/golden"
        OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}/out")
    target_include_directories(${name} PRIVATE ${FW}/engine/fmini ${FW}/engine/jt8000)
    target_compile_options(${name} PRIVATE -Wall)
    set(include_file ${CMAKE_CURRENT_BINARY_DIR}/${name}_cases.cmake)
    file(WRITE ${include_file} "
execute_process(COMMAND \"${CMAKE_CURRENT_BINARY_DIR}/${name}\" --list-test-cases --no-intro
    OUTPUT_VARIABLE output RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR \"${name} cannot list its tests\")
endif()
string(REPLACE \"\\n\" \";\" lines \"\${output}\")
foreach(line IN LISTS lines)
    if(NOT line STREQUAL \"\" AND NOT line MATCHES \"^(\\\\[doctest\\\\]|===)\")
        string(REPLACE \",\" \"\\\\,\" filter \"\${line}\")
        add_test(\"\${line}\" \"${CMAKE_CURRENT_BINARY_DIR}/${name}\" \"--test-case=\${filter}\" --no-intro)
        set_tests_properties(\"\${line}\" PROPERTIES FAIL_REGULAR_EXPRESSION \"test cases: +0 \")
    endif()
endforeach()
")
    set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES ${include_file})
endfunction()

file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/out)
add_synth_tests(behaviour_tests
    behaviour/engines_test.cpp
    behaviour/preenwave_test.cpp
    behaviour/voices_test.cpp
    behaviour/midi_test.cpp
    behaviour/menu_test.cpp
    behaviour/arp_test.cpp
    behaviour/sequencer_test.cpp
    behaviour/drum_sequencer_test.cpp
    behaviour/sequencer_actions_test.cpp
)
add_synth_tests(sound_tests sound/golden_test.cpp)
