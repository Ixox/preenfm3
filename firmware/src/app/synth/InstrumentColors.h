#pragma once

#include <stdint.h>

// The colors an instrument can have. The index is saved in the mixer: only
// append or edit entries, do not reorder them.
#define NUMBER_OF_INSTRUMENT_COLORS 16

struct InstrumentColor {
    uint32_t screen;  // 0xRRGGBB
    uint32_t led;     // LED levels, 0 to 32 per channel
    uint32_t ledMute; // LED of a muted instrument
};

// clang-format off
static const InstrumentColor instrumentColors[NUMBER_OF_INSTRUMENT_COLORS] = {
    {0xc4453f, 0x120101, 0x050000}, // Red
    {0x8c5a34, 0x0d0501, 0x030100}, // Brown
    {0xc9761f, 0x100500, 0x040100}, // Amber
    {0xe8d8b0, 0x080704, 0x020201}, // Cream
    {0xf0e020, 0x090800, 0x020200}, // Yellow
    {0x808818, 0x080900, 0x020200}, // Olive
    {0xa0e828, 0x050b00, 0x010300}, // Lime
    {0x3f8f3a, 0x020e01, 0x010400}, // Green
    {0x90ecb8, 0x030a06, 0x010202}, // Mint
    {0x108878, 0x000b08, 0x000302}, // Teal
    {0x30c8c8, 0x000a0a, 0x000303}, // Cyan
    {0x78b8ff, 0x03070e, 0x010204}, // Sky
    {0x4858e8, 0x010218, 0x000106}, // Blue
    {0x8748b0, 0x090212, 0x020105}, // Violet
    {0xe030c8, 0x0d000a, 0x030002}, // Magenta
    {0xf8a0b8, 0x0b0406, 0x030102}, // Pink
};

// 7 characters at most: the width of a Mixer value box.
static const char* const instrumentColorNames[NUMBER_OF_INSTRUMENT_COLORS] = {
    "Red", "Brown", "Amber", "Cream", "Yellow", "Olive", "Lime", "Green", "Mint", "Teal", "Cyan", "Sky", "Blue", "Violet", "Magenta", "Pink"
};

// Blue, cyan, green, amber, red, magenta
static const uint8_t defaultInstrumentColor[6] = {12, 10, 7, 2, 0, 14};
// clang-format on
