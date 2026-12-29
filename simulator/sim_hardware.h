#ifndef SIM_HARDWARE_H_
#define SIM_HARDWARE_H_

#include <cstdint>
#include <vector>

#include "Encoders.h"

static const int kLedCount = 6;

/*
 * The chips around the synth: screen, shift register of the buttons and
 * encoders, LEDs, DAC. The firmware code drives them as on the device.
 */
void simHardwareInit();

// Runs the synth for one audio block (32 samples, 0.67 ms) and everything that
// happens in the meantime: 1 ms timer, main loop. Appends the stereo sum of the
// three outputs to audio.
void simRunBlock(std::vector<float>& audio);

// What the panel shows: 240 x 320 pixels, RGB565.
const uint16_t* simScreen();
// 0xRRGGBB, each channel from 0 to 32.
uint32_t simLedColor(int led);

void simSetButton(int button, bool down);
// Turns an encoder. The contacts move in the next milliseconds.
void simTurnEncoder(int encoder, int notches);
bool simEncodersMoving();

void simMidiIn(const uint8_t* bytes, int count);
// Bytes sent to the DIN output since the last call.
std::vector<uint8_t> simMidiOut();

// Folder used as the SD card.
void simSetSdFolder(const char* path);

#endif
