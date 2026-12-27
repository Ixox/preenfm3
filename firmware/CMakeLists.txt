# preenFM3 firmware.

set(FIRMWARE_DIR ${CMAKE_CURRENT_SOURCE_DIR})

file(GLOB_RECURSE FIRMWARE_SOURCES CONFIGURE_DEPENDS
    ${FIRMWARE_DIR}/src/app/*.c
    ${FIRMWARE_DIR}/src/app/*.cpp
    ${FIRMWARE_DIR}/src/platform/*.c
    ${FIRMWARE_DIR}/src/platform/*.cpp
)

# Engines own their folders and CMakeLists.txt. Only the engines listed in
# EngineList.def are added to the build.
list(FILTER FIRMWARE_SOURCES EXCLUDE REGEX "/src/app/engine/")

option(PRE_ENFM3_FLASH_1MB "Build for 1 MB flash boards (896 KB app, own engine list, no logos)" OFF)

# Used by the prod target: another engine list and a suffix for the .bin name.
set(PRE_ENFM3_ENGINE_LIST "" CACHE STRING "Engine list file in src/app/engine to use instead of EngineList.def")
set(PRE_ENFM3_BIN_SUFFIX "" CACHE STRING "Suffix of the p3_<version>_<suffix>.bin artifact")

if(PRE_ENFM3_FLASH_1MB)
    set(ENGINE_DEF ${FIRMWARE_DIR}/src/app/engine/EngineList_1MB.def)
elseif(PRE_ENFM3_ENGINE_LIST)
    set(ENGINE_DEF ${FIRMWARE_DIR}/src/app/engine/${PRE_ENFM3_ENGINE_LIST})
    # Engine subdirectories build as libraries: set the define directory-wide.
    add_compile_definitions(PFM3_ENGINE_LIST_FILE="engine/${PRE_ENFM3_ENGINE_LIST}")
else()
    set(ENGINE_DEF ${FIRMWARE_DIR}/src/app/engine/EngineList.def)
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ENGINE_DEF})

file(STRINGS ${ENGINE_DEF} ENGINE_LINES REGEX "^X\\(")
set(ENGINE_FOLDERS "")
foreach(line IN LISTS ENGINE_LINES)
    string(REGEX REPLACE "^[^(]*\\(([^)]*)\\).*$" "\\1" fields "${line}")
    string(REPLACE "," ";" fields "${fields}")
    list(GET fields 4 folder)
    string(STRIP "${folder}" folder)
    list(APPEND ENGINE_FOLDERS "${folder}")
endforeach()

add_executable(preenfm3_firmware
    ${FIRMWARE_SOURCES}
    ${FIRMWARE_DIR}/src/platform/startup/startup_stm32h753vitx.s
    ${PROJECT_SOURCE_DIR}/preen_lib/src/display/TftAlgo.cpp
)

set(PRE_ENFM3_FW_OPTIMIZATION "" CACHE STRING
    "Override firmware optimization flags (semicolon-separated, e.g. -O2;-fno-strict-aliasing)")

option(PRE_ENFM3_SMALL "Build a size-optimised firmware without logos" OFF)

# The optimization flags live in a variable so engine subdirectories can apply
# them to their own libraries: target_compile_options() only reaches the
# sources of the target it is called on, and an engine built as a static
# library would otherwise be compiled at -O0.
if(PRE_ENFM3_SMALL)
    # Size-optimised build: no logos, no loop unrolling. -g is kept because it
    # does not change the generated .bin.
    set(PRE_ENFM3_OPT_FLAGS
        -Os
        -g
        -fno-strict-aliasing
        -fno-tree-vectorize
        -fno-unroll-loops
    )
elseif(PRE_ENFM3_FW_OPTIMIZATION)
    set(PRE_ENFM3_OPT_FLAGS ${PRE_ENFM3_FW_OPTIMIZATION})
elseif(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(PRE_ENFM3_OPT_FLAGS -Og -g3)
else()
    # GCC 16's auto-vectorizer miscompiles this firmware (it hangs during
    # init). -Ofast without vectorization, plus loop unrolling, is the
    # fastest verified configuration (6.4% CPU load vs 6.7% for the old
    # GCC 7.3 CubeIDE build).
    # -g keeps source line info for the debugger; it does not change the
    # generated .bin or runtime behaviour.
    set(PRE_ENFM3_OPT_FLAGS
        -Ofast
        -g
        -fno-strict-aliasing
        -fno-tree-vectorize
        -funroll-loops
    )
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT PRE_ENFM3_SMALL)
    target_compile_definitions(preenfm3_firmware PRIVATE DEBUG)
endif()

target_compile_options(preenfm3_firmware PRIVATE ${PRE_ENFM3_OPT_FLAGS})

if(PRE_ENFM3_FLASH_1MB)
    # Engine subdirectories build as libraries: set the defines directory-wide.
    add_compile_definitions(
        PFM3_ENGINE_LIST_FILE="engine/EngineList_1MB.def"
        PFM3_NO_IMAGES
        DRUM909_NO_RIDE_NO_CRASH)
    set(DRUM909_NO_RIDE_NO_CRASH ON)
endif()

foreach(folder IN LISTS ENGINE_FOLDERS)
    add_subdirectory("${FIRMWARE_DIR}/src/app/engine/${folder}")
endforeach()

# Code that must know whether an engine is in the build tests ENGINE_ENABLED_<ENUM>,
# e.g. #if ENGINE_ENABLED_PFM3 in firmware/src/platform/usb/usb_console_pfm3.cpp.
foreach(line IN LISTS ENGINE_LINES)
    string(REGEX REPLACE "^X\\(([^,]*),.*$" "\\1" engine_enum "${line}")
    string(STRIP "${engine_enum}" engine_enum)
    target_compile_definitions(preenfm3_firmware PRIVATE ENGINE_ENABLED_${engine_enum})
endforeach()

# Engine-neutral parameter model (Arp/Fx/preset name). Always built: it does
# not depend on any engine being listed in EngineList.def.
add_subdirectory("${FIRMWARE_DIR}/src/app/engine/common")

# Own include directories must come before the linked INTERFACE directories so
# that firmware/src/platform/cubemx/stm32h7xx_hal_conf.h wins over preen_lib's.
target_include_directories(preenfm3_firmware PRIVATE
    ${FIRMWARE_DIR}/include
    ${FIRMWARE_DIR}/src/app
    ${FIRMWARE_DIR}/src/app/midi
    ${FIRMWARE_DIR}/src/app/storage
    ${FIRMWARE_DIR}/src/app/synth
    ${FIRMWARE_DIR}/src/app/synth/compressor
    ${FIRMWARE_DIR}/src/app/engine/pfm3
    ${FIRMWARE_DIR}/src/app/ui
    ${FIRMWARE_DIR}/src/platform/clock
    ${FIRMWARE_DIR}/src/platform/cubemx
    ${FIRMWARE_DIR}/src/platform/usb
)

target_compile_definitions(preenfm3_firmware PRIVATE
    USE_HAL_DRIVER
    STM32H753xx
)

target_compile_options(preenfm3_firmware PRIVATE
    -Wall
    -fdata-sections
    -ffunction-sections
)

# Optional suffix for experiment artifacts, e.g. -DPRE_ENFM3_FW_VARIANT=O2
# produces p3_O2.bin. When unset, the artifact is named after the firmware
# version from firmware/include/version.h (e.g. p3_1_04.bin).
set(PRE_ENFM3_FW_VARIANT "" CACHE STRING
    "Optional suffix for the p3_<variant>.bin artifact instead of the version name")

target_link_libraries(preenfm3_firmware PRIVATE
    preen_lib
    tinyusb
    mutable_midipal
    fonts
    m
)

set(FIRMWARE_LD ${FIRMWARE_DIR}/preenfm3_2MB.ld)
if(PRE_ENFM3_FLASH_1MB)
    # Same script, app region cut to 896 KB (1 MB flash minus the 128 KB bootloader).
    file(READ ${FIRMWARE_LD} LD_TEXT)
    string(REPLACE "LENGTH = 1920K" "LENGTH = 896K" LD_TEXT "${LD_TEXT}")
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/preenfm3_1MB.ld "${LD_TEXT}")
    set(FIRMWARE_LD ${CMAKE_CURRENT_BINARY_DIR}/preenfm3_1MB.ld)
endif()

target_link_options(preenfm3_firmware PRIVATE
    -T${FIRMWARE_LD}
    -Wl,--gc-sections
    -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/preenfm3_firmware.map
    -Wl,--print-memory-usage
)

set_target_properties(preenfm3_firmware PROPERTIES
    SUFFIX ".elf"
    OUTPUT_NAME "preenfm3_firmware"
)

# Release version, e.g. "v1.03" -> p3_1_03.bin (same naming as scripts/create_object*.sh)
file(READ ${FIRMWARE_DIR}/include/version.h FIRMWARE_VERSION_HEADER)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${FIRMWARE_DIR}/include/version.h)
string(REGEX MATCH "PFM3_FIRMWARE_VERSION[ \t]+\"v?([0-9.]+[a-z]?)\"" _match "${FIRMWARE_VERSION_HEADER}")
if(_match)
    set(FIRMWARE_VERSION "${CMAKE_MATCH_1}")
else()
    set(FIRMWARE_VERSION "unknown")
endif()
string(REPLACE "." "_" FIRMWARE_VERSION_FILE "${FIRMWARE_VERSION}")
set(FIRMWARE_VERSION_FILE "${FIRMWARE_VERSION_FILE}" PARENT_SCOPE)
message(STATUS "preenFM3 firmware version: ${FIRMWARE_VERSION}")

if(PFM3_BOARD_V3)
    # Prefix, not suffix: the bootloader only handles 8.3 file names.
    set(FIRMWARE_BIN_NAME "v3_${FIRMWARE_VERSION_FILE}.bin")
elseif(PRE_ENFM3_FLASH_1MB)
    set(FIRMWARE_BIN_NAME "p3_${FIRMWARE_VERSION_FILE}_1mb.bin")
elseif(PRE_ENFM3_SMALL)
    set(FIRMWARE_BIN_NAME "p3_${FIRMWARE_VERSION_FILE}_small.bin")
elseif(PRE_ENFM3_BIN_SUFFIX)
    set(FIRMWARE_BIN_NAME "p3_${FIRMWARE_VERSION_FILE}_${PRE_ENFM3_BIN_SUFFIX}.bin")
elseif(PRE_ENFM3_FW_VARIANT)
    set(FIRMWARE_BIN_NAME "p3_${PRE_ENFM3_FW_VARIANT}.bin")
else()
    set(FIRMWARE_BIN_NAME "p3_${FIRMWARE_VERSION_FILE}.bin")
endif()
message(STATUS "preenFM3 firmware artifact: ${FIRMWARE_BIN_NAME}")

# The firmware is flashed at 0x08020000 (after the 128 KB bootloader).
# Exclude the RAM/ITCM sections from the binary, as scripts/create_object*.sh do.
set(FIRMWARE_OBJCOPY_REMOVE
    -R .ram_d2b
    -R .ram_d2c
    -R .ram_d2
    -R .ram_d1
    -R .ram_d3
    -R .instruction_ram
)

add_custom_command(TARGET preenfm3_firmware POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} ${FIRMWARE_OBJCOPY_REMOVE} -O binary
        $<TARGET_FILE:preenfm3_firmware>
        ${CMAKE_CURRENT_BINARY_DIR}/preenfm3_firmware.bin
    COMMAND ${CMAKE_OBJCOPY} ${FIRMWARE_OBJCOPY_REMOVE} -O binary
        $<TARGET_FILE:preenfm3_firmware>
        ${CMAKE_CURRENT_BINARY_DIR}/${FIRMWARE_BIN_NAME}
    COMMAND ${CMAKE_OBJCOPY} ${FIRMWARE_OBJCOPY_REMOVE} -O ihex
        $<TARGET_FILE:preenfm3_firmware>
        ${CMAKE_CURRENT_BINARY_DIR}/preenfm3_firmware.hex
    COMMENT "Generating firmware .bin/.hex (version ${FIRMWARE_VERSION}, variant ${PRE_ENFM3_FW_VARIANT})"
)

# Fail the build if a RAM region exceeds its budget (see doc/memory_map.md).
# Lower PRE_ENFM3_MEMORY_THRESHOLD for a stricter check; 100 disables the
# failure (the linker still refuses a real overflow).
if(NOT DEFINED PRE_ENFM3_MEMORY_THRESHOLD)
    set(PRE_ENFM3_MEMORY_THRESHOLD 95)
endif()
add_custom_command(TARGET preenfm3_firmware POST_BUILD
    COMMAND ${CMAKE_COMMAND}
        -DSIZE_TOOL=${CMAKE_SIZE}
        -DPRE_ENFM3_MEMORY_THRESHOLD=${PRE_ENFM3_MEMORY_THRESHOLD}
        -DELF=$<TARGET_FILE:preenfm3_firmware>
        -P ${CMAKE_SOURCE_DIR}/cmake/check_firmware_memory.cmake
    COMMENT "Checking firmware memory budget (threshold ${PRE_ENFM3_MEMORY_THRESHOLD}%)"
)
