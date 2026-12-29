# The preenFM3 on the PC, see README.md. Added by tests/CMakeLists.txt, which
# builds the synth in 32 bits.

find_path(SDL3_INCLUDE_DIR SDL3/SDL.h)
find_library(SDL3_LIBRARY SDL3 PATHS /usr/lib32 /usr/lib/i386-linux-gnu NO_DEFAULT_PATH)
find_library(ALSA_LIBRARY asound PATHS /usr/lib32 /usr/lib/i386-linux-gnu NO_DEFAULT_PATH)
if(NOT SDL3_INCLUDE_DIR OR NOT SDL3_LIBRARY OR NOT ALSA_LIBRARY)
    message(FATAL_ERROR "The simulator needs SDL3 and ALSA in 32 bits, see simulator/README.md")
endif()

set(FIRMWARE_SOURCES
    ${FW}/preenfm3.cpp
    ${FW}/ui/FirmwareTftDisplay.cpp
    ${ROOT}/preen_lib/src/display/TftAlgo.cpp
    ${ROOT}/preen_lib/src/display/TftDisplay.cpp
    ${ROOT}/preen_lib/src/input/Encoders.cpp
    ${ROOT}/preen_lib/src/leds/leds.cpp
)
set_source_files_properties(${FIRMWARE_SOURCES} PROPERTIES COMPILE_OPTIONS "-w")

# TftDisplay.cpp includes this header: its content is in the fake HAL.
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/include/stm32h7xx_hal_rng.h "")

add_executable(preenfm3_simulator
    main.cpp
    AlsaMidi.cpp
    FrontPanel.cpp
    sim_fatfs.cpp
    sim_hardware.cpp
    ${FIRMWARE_SOURCES}
)
set_target_properties(preenfm3_simulator PROPERTIES CXX_STANDARD 17 CXX_EXTENSIONS ON)
target_include_directories(preenfm3_simulator PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}/include
    ${SDL3_INCLUDE_DIR}
    ${ROOT}/preen_lib/src/leds
)
target_compile_options(preenfm3_simulator PRIVATE ${PRE_ENFM3_OPT_FLAGS} -Wall)
target_compile_definitions(preenfm3_simulator PRIVATE
    DEFAULT_SD_FOLDER="${CMAKE_CURRENT_SOURCE_DIR}/sdcard"
    PANEL_FOLDER="${CMAKE_CURRENT_SOURCE_DIR}"
)
target_link_libraries(preenfm3_simulator PRIVATE preenfm3_firmware ${SDL3_LIBRARY} ${ALSA_LIBRARY})
