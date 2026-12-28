cmake_minimum_required(VERSION 3.20)

project(preenfm3 LANGUAGES C CXX ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Firmware for the V3 mainboard, see the v3 target below. Both defines are
# always 0 or 1, for all the code including the engine libraries.
option(PFM3_BOARD_V3 "Build the firmware for the V3 mainboard" OFF)
if(PFM3_BOARD_V3)
    add_compile_definitions(PFM3_BOARD_V3=1 PFM3_HAS_SDRAM=1)
else()
    add_compile_definitions(PFM3_BOARD_V3=0 PFM3_HAS_SDRAM=0)
endif()

add_subdirectory(third_party)
add_subdirectory(preen_lib)
add_subdirectory(bootloader)
add_subdirectory(firmware)

# ---------------------------------------------------------------------------
# Host tests. The firmware build is cross-compiled, so the tests configure a
# separate native build tree with the default (host) compiler.
# From the build directory: make test / make test-asan
# ---------------------------------------------------------------------------

find_program(CTEST_EXECUTABLE ctest REQUIRED)
set(HOST_TESTS_DIR "${CMAKE_BINARY_DIR}/host-tests")
set(HOST_TESTS_ASAN_DIR "${CMAKE_BINARY_DIR}/host-tests-asan")

# Shared with the prod target.
set(RUN_HOST_TESTS
    COMMAND ${CMAKE_COMMAND}
        -S "${CMAKE_SOURCE_DIR}/tests"
        -B "${HOST_TESTS_DIR}"
        -DCMAKE_BUILD_TYPE=Debug
    COMMAND ${CMAKE_COMMAND} --build "${HOST_TESTS_DIR}" --parallel
    COMMAND "${CTEST_EXECUTABLE}" --test-dir "${HOST_TESTS_DIR}" --output-on-failure --parallel 8
)

add_custom_target(test
    ${RUN_HOST_TESTS}
    COMMENT "Building and running host tests"
    USES_TERMINAL
)

# The synth in a window of the PC, see simulator/README.md.
add_custom_target(simulator
    COMMAND ${CMAKE_COMMAND}
        -S "${CMAKE_SOURCE_DIR}/tests"
        -B "${CMAKE_BINARY_DIR}/host-simulator"
        -DCMAKE_BUILD_TYPE=Debug
        -DBUILD_SIMULATOR=ON
    COMMAND ${CMAKE_COMMAND} --build "${CMAKE_BINARY_DIR}/host-simulator" --parallel --target preenfm3_simulator
    COMMAND "${CMAKE_BINARY_DIR}/host-simulator/simulator/preenfm3_simulator"
    COMMENT "Building and starting the simulator"
    USES_TERMINAL
)

# Rewrites tests/sound/golden with the sound of the current code.
add_custom_target(test-update-golden
    COMMAND ${CMAKE_COMMAND}
        -S "${CMAKE_SOURCE_DIR}/tests"
        -B "${HOST_TESTS_DIR}"
        -DCMAKE_BUILD_TYPE=Debug
    COMMAND ${CMAKE_COMMAND} --build "${HOST_TESTS_DIR}" --parallel
    COMMAND ${CMAKE_COMMAND} -E env PFM3_UPDATE_GOLDEN=1
        "${CTEST_EXECUTABLE}" --test-dir "${HOST_TESTS_DIR}" --output-on-failure -R "^sound "
    COMMENT "Rewriting the sound references"
    USES_TERMINAL
)

add_custom_target(test-asan
    COMMAND ${CMAKE_COMMAND}
        -S "${CMAKE_SOURCE_DIR}/tests"
        -B "${HOST_TESTS_ASAN_DIR}"
        -DCMAKE_BUILD_TYPE=Debug
        -DENABLE_SANITIZERS=ON
    COMMAND ${CMAKE_COMMAND} --build "${HOST_TESTS_ASAN_DIR}" --parallel
    COMMAND "${CTEST_EXECUTABLE}" --test-dir "${HOST_TESTS_ASAN_DIR}" --output-on-failure --parallel 8
    COMMENT "Building and running host tests with ASan/UBSan"
    USES_TERMINAL
)

# ---------------------------------------------------------------------------
# Versioned release folder: build/pfm3_firmware_<version>/ + .zip
# ---------------------------------------------------------------------------

find_program(ZIP_EXECUTABLE zip)

if(NOT PRE_ENFM3_SMALL AND NOT PFM3_BOARD_V3)

set(RELEASE_DIR "${CMAKE_BINARY_DIR}/pfm3_firmware_${FIRMWARE_VERSION_FILE}")
set(RELEASE_ZIP "${CMAKE_BINARY_DIR}/pfm3_firmware_${FIRMWARE_VERSION_FILE}.zip")
set(FW_BIN "p3_${FIRMWARE_VERSION_FILE}.bin")
set(BL_BIN "p3_boot_${BOOTLOADER_VERSION_FILE}.bin")
set(RELEASE_SCRIPT_DIR "${CMAKE_BINARY_DIR}/pfm3_release_scripts")
file(MAKE_DIRECTORY "${RELEASE_SCRIPT_DIR}")

configure_file("${CMAKE_SOURCE_DIR}/scripts/flash_firmware_dfu.cmd.in"
    "${RELEASE_SCRIPT_DIR}/flash_firmware_dfu.cmd" @ONLY NEWLINE_STYLE LF)
configure_file("${CMAKE_SOURCE_DIR}/scripts/flash_bootloader_dfu.cmd.in"
    "${RELEASE_SCRIPT_DIR}/flash_bootloader_dfu.cmd" @ONLY NEWLINE_STYLE LF)
configure_file("${CMAKE_SOURCE_DIR}/scripts/flash_firmware_stlink.cmd.in"
    "${RELEASE_SCRIPT_DIR}/flash_firmware_stlink.cmd" @ONLY NEWLINE_STYLE LF)
configure_file("${CMAKE_SOURCE_DIR}/scripts/flash_bootloader_stlink.cmd.in"
    "${RELEASE_SCRIPT_DIR}/flash_bootloader_stlink.cmd" @ONLY NEWLINE_STYLE LF)

set(RELEASE_ZIP_COMMANDS)
if(ZIP_EXECUTABLE)
    set(RELEASE_ZIP_COMMANDS
        COMMAND ${CMAKE_COMMAND} -E rm -f "${RELEASE_ZIP}"
        COMMAND ${CMAKE_COMMAND} -E chdir "${RELEASE_DIR}"
            "${ZIP_EXECUTABLE}" -r "${RELEASE_ZIP}"
            "${FW_BIN}" "${BL_BIN}"
            flash_firmware_dfu.cmd flash_bootloader_dfu.cmd
            flash_firmware_stlink.cmd flash_bootloader_stlink.cmd)
else()
    message(WARNING "zip not found: ${RELEASE_ZIP} will not be created")
endif()

add_custom_target(pfm3_release ALL
    COMMAND ${CMAKE_COMMAND} -E remove_directory "${RELEASE_DIR}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${RELEASE_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE_DIR:preenfm3_firmware>/${FW_BIN}"
        "${RELEASE_DIR}/${FW_BIN}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE_DIR:preenfm3_bootloader>/${BL_BIN}"
        "${RELEASE_DIR}/${BL_BIN}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${RELEASE_SCRIPT_DIR}/flash_firmware_dfu.cmd"
        "${RELEASE_DIR}/flash_firmware_dfu.cmd"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${RELEASE_SCRIPT_DIR}/flash_bootloader_dfu.cmd"
        "${RELEASE_DIR}/flash_bootloader_dfu.cmd"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${RELEASE_SCRIPT_DIR}/flash_firmware_stlink.cmd"
        "${RELEASE_DIR}/flash_firmware_stlink.cmd"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${RELEASE_SCRIPT_DIR}/flash_bootloader_stlink.cmd"
        "${RELEASE_DIR}/flash_bootloader_stlink.cmd"
    ${RELEASE_ZIP_COMMANDS}
    DEPENDS preenfm3_firmware preenfm3_bootloader
    COMMENT "Creating ${RELEASE_DIR}"
)

endif() # NOT PRE_ENFM3_SMALL AND NOT PFM3_BOARD_V3

# ---------------------------------------------------------------------------
# Small firmware: no logos, -Os, no loop unrolling. Configures a separate build
# tree so the engine CMakeLists (which attach sources directly to
# preenfm3_firmware) do not need to change.
#   cmake --build build --target small
#   -> build/small/firmware/p3_<version>_small.bin
# ---------------------------------------------------------------------------

add_custom_target(small
    COMMAND ${CMAKE_COMMAND}
        -S "${CMAKE_SOURCE_DIR}"
        -B "${CMAKE_BINARY_DIR}/small"
        -DCMAKE_TOOLCHAIN_FILE="${CMAKE_SOURCE_DIR}/cmake/arm-none-eabi.cmake"
        -DPRE_ENFM3_SMALL=ON
    COMMAND ${CMAKE_COMMAND} --build "${CMAKE_BINARY_DIR}/small"
        --target preenfm3_firmware --parallel
    COMMENT "Building small firmware (no logos, -Os)"
    USES_TERMINAL
)

# ---------------------------------------------------------------------------
# Firmware for 1 MB flash boards: PFM3, PreenSamp, DX7 and a 909 without
# ride/crash, no logos, -Os, app limited to 896 KB (EngineList_1MB.def).
#   cmake --build build --target flash1mb
#   -> build/flash1mb/firmware/p3_<version>_1mb.bin
# ---------------------------------------------------------------------------

add_custom_target(flash1mb
    COMMAND ${CMAKE_COMMAND}
        -S "${CMAKE_SOURCE_DIR}"
        -B "${CMAKE_BINARY_DIR}/flash1mb"
        -DCMAKE_TOOLCHAIN_FILE="${CMAKE_SOURCE_DIR}/cmake/arm-none-eabi.cmake"
        -DPRE_ENFM3_SMALL=ON
        -DPRE_ENFM3_FLASH_1MB=ON
    COMMAND ${CMAKE_COMMAND} --build "${CMAKE_BINARY_DIR}/flash1mb"
        --target preenfm3_firmware --parallel
    COMMENT "Building 1 MB flash firmware"
    USES_TERMINAL
)

# ---------------------------------------------------------------------------
# Firmware for the V3 mainboard, in its own build tree like the small one. The
# bootloader is the same for all boards: it comes from the normal build.
#   cmake --build build --target v3
#   -> build/v3/firmware/v3_<version>.bin
# ---------------------------------------------------------------------------

add_custom_target(v3
    COMMAND ${CMAKE_COMMAND}
        -S "${CMAKE_SOURCE_DIR}"
        -B "${CMAKE_BINARY_DIR}/v3"
        -DCMAKE_TOOLCHAIN_FILE="${CMAKE_SOURCE_DIR}/cmake/arm-none-eabi.cmake"
        -DPFM3_BOARD_V3=ON
    COMMAND ${CMAKE_COMMAND} --build "${CMAKE_BINARY_DIR}/v3"
        --target preenfm3_firmware --parallel
    COMMENT "Building V3 mainboard firmware"
    USES_TERMINAL
)

# ---------------------------------------------------------------------------
# Production files, each firmware in its own build tree with a fixed engine
# list, so EngineList.def is not used. The host tests run first: if one fails,
# nothing is built and no .bin of this version is left in build/prod.
#   cmake --build build --target prod
#   -> build/prod/p3_<version>.bin, _small.bin, _jt8000.bin, p3_boot_<version>.bin
# ---------------------------------------------------------------------------

if(NOT PRE_ENFM3_SMALL AND NOT PFM3_BOARD_V3)

set(PROD_DIR "${CMAKE_BINARY_DIR}/prod")
set(PROD_CONFIGURE ${CMAKE_COMMAND}
    -S "${CMAKE_SOURCE_DIR}"
    -DCMAKE_TOOLCHAIN_FILE="${CMAKE_SOURCE_DIR}/cmake/arm-none-eabi.cmake")
set(PROD_BUILD --target preenfm3_firmware --parallel)
set(PROD_FW "p3_${FIRMWARE_VERSION_FILE}")
set(PROD_BL "p3_boot_${BOOTLOADER_VERSION_FILE}.bin")

add_custom_target(prod
    COMMAND ${CMAKE_COMMAND} -E rm -f
        "${PROD_DIR}/${PROD_FW}.bin"
        "${PROD_DIR}/${PROD_FW}_small.bin"
        "${PROD_DIR}/${PROD_FW}_jt8000.bin"
        "${PROD_DIR}/${PROD_BL}"
    ${RUN_HOST_TESTS}
    COMMAND ${PROD_CONFIGURE} -B "${PROD_DIR}/full"
        -DPRE_ENFM3_ENGINE_LIST=EngineList_prod.def
    COMMAND ${CMAKE_COMMAND} --build "${PROD_DIR}/full" ${PROD_BUILD}
    COMMAND ${PROD_CONFIGURE} -B "${PROD_DIR}/small"
        -DPRE_ENFM3_SMALL=ON -DPRE_ENFM3_ENGINE_LIST=EngineList_small.def
    COMMAND ${CMAKE_COMMAND} --build "${PROD_DIR}/small" ${PROD_BUILD}
    # The JT-8000 delay fills RAM_D2 above the default 95% budget.
    COMMAND ${PROD_CONFIGURE} -B "${PROD_DIR}/jt8000"
        -DPRE_ENFM3_ENGINE_LIST=EngineList_jt8000.def -DPRE_ENFM3_BIN_SUFFIX=jt8000
        -DPRE_ENFM3_MEMORY_THRESHOLD=100
    COMMAND ${CMAKE_COMMAND} --build "${PROD_DIR}/jt8000" ${PROD_BUILD}
    COMMAND ${CMAKE_COMMAND} -E copy
        "${PROD_DIR}/full/firmware/${PROD_FW}.bin"
        "${PROD_DIR}/small/firmware/${PROD_FW}_small.bin"
        "${PROD_DIR}/jt8000/firmware/${PROD_FW}_jt8000.bin"
        "$<TARGET_FILE_DIR:preenfm3_bootloader>/${PROD_BL}"
        "${PROD_DIR}"
    COMMENT "Building the production files in ${PROD_DIR}"
    USES_TERMINAL
)
add_dependencies(prod preenfm3_bootloader)

endif()
