/*
 * Copyright 2013 Xavier Hosxe
 *
 * Author: Xavier Hosxe (xavier . hosxe (at) gmail . com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef COMMON_H_
#define COMMON_H_

#include <stdint.h>
#include <string.h>

// Logo images. Comment out to compile the logo out and use a text/placeholder.
// -DPFM3_NO_IMAGES compiles all logos out (used by the small firmware build).
#ifndef PFM3_NO_IMAGES
#define IMAGE_PFM3
#define IMAGE_909
#define IMAGE_DX7
#define IMAGE_303
#define IMAGE_JT8000
#define IMAGE_PREENSAMP
#define IMAGE_PREENWAVE
#endif

// Engine list used by the build (the 1 MB flash build defines its own).
#ifndef PFM3_ENGINE_LIST_FILE
#define PFM3_ENGINE_LIST_FILE "engine/EngineList.def"
#endif

// #define DEBUG 1

#define likely(x)     __builtin_expect((x), 1)
#define unlikely(x)   __builtin_expect((x), 0)
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))

#define BLOCK_SIZE 32

#define PFM3_PARAMS_PER_ROW 4
#define NUMBER_OF_ENCODERS  6

#define MAX_NUMBER_OF_VOICES 20

// Sample voices are a pool shared by every PreenSamp timbre (see
// doc/sampler_multi_timbre.md). Defined here so the mixer can clamp without
// pulling in the engine.
#define PREENSAMP_MAX_VOICES 4

#define NUMBER_OF_TIMBRES   6
#define NUMBER_OF_OPERATORS 6

// Reverb bus. Comment this out to build without the reverb: all its DSP, its
// ~157 KB of delay memory and its mixer / global pages disappear.
#define REVERB_ENABLED

// FX2 (paraphonic effects). Comment this out to build without them: their
// 49 KB delay buffer disappears and every FX2 type becomes a no-op.
#define FX2_ENABLED

#define PREENFM_FREQUENCY 47916.0f

#define PREENFM_FREQUENCY_INVERSED     1.0f / PREENFM_FREQUENCY
#define PREENFM_FREQUENCY_INVERSED_LFO PREENFM_FREQUENCY_INVERSED * 32.0f

// Stereo DACs: the V3 mainboard has no outputs 5-6
#ifndef NUMBER_OF_STEREO_OUTPUTS
#if PFM3_BOARD_V3
#define NUMBER_OF_STEREO_OUTPUTS 2
#else
#define NUMBER_OF_STEREO_OUTPUTS 3
#endif
#endif

#define BUTTON_SWITCH_MIXER     9
#define BUTTON_SWITCH_EDIT      10
#define BUTTON_SWITCH_SEQUENCER 11

// switch 1
#define BUTTON_SWITCH_1 0
#define BUTTON_SWITCH_2 1
#define BUTTON_SWITCH_3 2
#define BUTTON_SWITCH_4 3
#define BUTTON_SWITCH_5 4
#define BUTTON_SWITCH_6 5

#define BUTTON_SWITCH_MENU 6

#define BUTTON_SYNTH  0
#define BUTTON_OSC    1
#define BUTTON_ENV    2
#define BUTTON_MATRIX 3
#define BUTTON_LFO    4

#define BUTTON_PREVIOUS_INSTRUMENT 7
#define BUTTON_NEXT_INSTRUMENT     8

#define BUTTON_MENUSELECT 22
#define BUTTON_ENCODER    23

#define BUTTON_DUMP 0

#define BUTTON_ENCODER_1 12
#define BUTTON_ENCODER_2 13
#define BUTTON_ENCODER_3 14
#define BUTTON_ENCODER_4 15
#define BUTTON_ENCODER_5 16
#define BUTTON_ENCODER_6 17

// 13th button, control board v3.5 only (Back button setting)
#define BUTTON_BACK 18

typedef enum { FILE_OK = 0, FILE_READ_ONLY, FILE_EMPTY } FileType;

struct WaveTable {
    const float* table;
    int max;
    float useFreq;
    float floatToAdd;
    float precomputedValue;
    float phaseMul;
};

// A waveform table and its last index (1 for a two-point curve).
struct table {
    float* table;
    uint8_t size;
};

struct AlgoInformation {
    unsigned char osc;
    unsigned char im;
    unsigned char mix;
};

// Button Ids
// All screens share this flat namespace: fullState.buttonState[NUMBER_OF_BUTTONIDS].
enum {
    // PFM3 editor
    BUTTONID_ONLY_ONE_STATE = 0,
    // Mixer screen
    BUTTONID_MIXER_FIRST_BUTTON = 1,
    BUTTONID_MIXER_ALL = 1,
    BUTTONID_MIXER_INST,
    BUTTONID_MIXER_MIX,
    BUTTONID_MIXER_MIDI,
    BUTTONID_MIXER_SCALA,
    BUTTONID_MIXER_GLOBAL,
    // PFM3 editor
    BUTTONID_EDIT_ENGINE,
    BUTTONID_EDIT_IM,
    BUTTONID_EDIT_MIX,
    BUTTONID_EDIT_FILTER,
    // Operator pages, shared by engine editors
    BUTTONID_OPERATOR_1_2,
    // PFM3 editor
    BUTTONID_OPERATOR_3_4,
    BUTTONID_OPERATOR_5_6,
    BUTTONID_MATRIX_1_2,
    BUTTONID_MATRIX_3_4,
    BUTTONID_MATRIX_5_6,
    BUTTONID_MATRIX_7_8,
    BUTTONID_MATRIX_9_10,
    BUTTONID_MATRIX_11_12,
    BUTTONID_EDIT_ARPEGIATOR,
    BUTTONID_EDIT_LFOS,
    BUTTONID_EDIT_ENVS,
    BUTTONID_EDIT_STEPS,
    BUTTONID_EDIT_NOTES,
    // Menu / performance
    BUTTONID_MENU_LOAD,
    BUTTONID_MENU_SAVE,
    BUTTONID_MENU_RANDOM,
    BUTTONID_MENU_SCALA,
    BUTTONID_MENU_SETTINGS,
    BUTTONID_PERFORMANCE,
    // PFM3 editor
    BUTTONID_ENV_1,
    // Engine editor pages
    BUTTONID_ENGINE_PAGE_1,
    BUTTONID_ENGINE_PAGE_2,
    BUTTONID_ENGINE_PAGE_3,
    BUTTONID_ENGINE_PAGE_4,
    BUTTONID_ENGINE_PAGE_5,
    BUTTONID_ENGINE_PAGE_6,
    BUTTONID_ENGINE_PAGE_7,
    BUTTONID_ENGINE_PAGE_8,
    BUTTONID_ENGINE_PAGE_9,
    BUTTONID_ENGINE_PAGE_10,
    BUTTONID_ENGINE_PAGE_11,
    BUTTONID_ENGINE_PAGE_12,
    BUTTONID_ENGINE_PAGE_13,
    BUTTONID_ENGINE_PAGE_14,
    BUTTONID_ENGINE_PAGE_15,
    BUTTONID_ENGINE_PAGE_16,
    NUMBER_OF_BUTTONIDS
};

enum {
    LFO_SEQ_MIDICLOCK_DIV_4 = 241,
    LFO_SEQ_MIDICLOCK_DIV_2,
    LFO_SEQ_MIDICLOCK,
    LFO_SEQ_MIDICLOCK_TIME_2,
    LFO_SEQ_MIDICLOCK_TIME_4,
};

#define LFO_FREQ_MAX          99.9f
#define LFO_FREQ_MAX_TIMES_10 (int)(LFO_FREQ_MAX * 10.0f)

#define INV127 .00787401574803149606f
#define INV16  .0625

enum LfoMidiClockMc {
    LFO_BEFORE_MIDI_CLOCK = LFO_FREQ_MAX_TIMES_10,
    LFO_MIDICLOCK_MC_DIV_16, // 1000
    LFO_MIDICLOCK_MC_DIV_8,
    LFO_MIDICLOCK_MC_DIV_4,
    LFO_MIDICLOCK_MC_DIV_2,
    LFO_MIDICLOCK_MC,
    LFO_MIDICLOCK_MC_TIME_2,
    LFO_MIDICLOCK_MC_TIME_3,
    LFO_MIDICLOCK_MC_TIME_4,
    LFO_MIDICLOCK_MC_TIME_8
};

enum {
    ARPEGGIATOR_PRESET_PATTERN_COUNT = 22,
    ARPEGGIATOR_USER_PATTERN_COUNT = 4,
    ARPEGGIATOR_PATTERN_COUNT = ARPEGGIATOR_PRESET_PATTERN_COUNT + ARPEGGIATOR_USER_PATTERN_COUNT
};

extern struct AlgoInformation algoInformation[];

extern float diatonicScaleFrequency[];

#define OPERATOR_CARRIER   1
#define OPERATOR_MODULATOR 2
extern int algoOpInformation[][NUMBER_OF_OPERATORS];

extern uint8_t sysexTmpMem[];

enum { PLAY_MODE_MONO = 0, PLAY_MODE_POLY, PLAY_MODE_UNISON };

#define MAX_UNISON_VOICES 7

enum SourceEnum {
    MATRIX_SOURCE_NONE = 0,
    MATRIX_SOURCE_LFO1,
    MATRIX_SOURCE_LFO2,
    MATRIX_SOURCE_LFO3,
    MATRIX_SOURCE_LFOENV1,
    MATRIX_SOURCE_LFOENV2,
    MATRIX_SOURCE_LFOSEQ1,
    MATRIX_SOURCE_LFOSEQ2,
    MATRIX_SOURCE_MODWHEEL,
    MATRIX_SOURCE_PITCHBEND,
    MATRIX_SOURCE_AFTERTOUCH,
    MATRIX_SOURCE_VELOCITY,
    MATRIX_SOURCE_NOTE1,
    MATRIX_SOURCE_CC1,
    MATRIX_SOURCE_CC2,
    MATRIX_SOURCE_CC3,
    MATRIX_SOURCE_CC4,
    MATRIX_SOURCE_NOTE2,
    MATRIX_SOURCE_BREATH,
    MATRIX_SOURCE_MPESLIDE,
    MATRIX_SOURCE_RANDOM,
    MATRIX_SOURCE_POLYPHONIC_AFTERTOUCH,
    MATRIX_SOURCE_USER_CC1,
    MATRIX_SOURCE_USER_CC2,
    MATRIX_SOURCE_USER_CC3,
    MATRIX_SOURCE_USER_CC4,
    MATRIX_SOURCE_PITCHBEND_MPE,
    MATRIX_SOURCE_AFTERTOUCH_MPE,
    MATRIX_SOURCE_MAX
};

enum DestinationEnum {
    DESTINATION_NONE = 0,
    MAIN_GATE,
    INDEX_MODULATION1,
    INDEX_MODULATION2,
    INDEX_MODULATION3,
    INDEX_MODULATION4,
    INDEX_ALL_MODULATION,
    MIX_OSC1,
    PAN_OSC1,
    MIX_OSC2,
    PAN_OSC2,
    MIX_OSC3,
    PAN_OSC3,
    MIX_OSC4,
    PAN_OSC4,
    ALL_MIX,
    ALL_PAN,
    OSC1_FREQ,
    OSC2_FREQ,
    OSC3_FREQ,
    OSC4_FREQ,
    OSC5_FREQ,
    OSC6_FREQ,
    ALL_OSC_FREQ,
    ENV1_ATTACK,
    ENV2_ATTACK,
    ENV3_ATTACK,
    ENV4_ATTACK,
    ENV5_ATTACK,
    ENV6_ATTACK,
    ALL_ENV_ATTACK,
    ALL_ENV_RELEASE,
    MTX1_MUL,
    MTX2_MUL,
    MTX3_MUL,
    MTX4_MUL,
    LFO1_FREQ,
    LFO2_FREQ,
    LFO3_FREQ,
    LFOENV2_SILENCE,
    LFOSEQ1_GATE,
    LFOSEQ2_GATE,
    FILTER1_PARAM1,
    ALL_OSC_FREQ_HARM,
    ALL_ENV_DECAY,
    ALL_ENV_ATTACK_MODULATOR,
    ALL_ENV_DECAY_MODULATOR,
    ALL_ENV_RELEASE_MODULATOR,
    MTX_DEST_FEEDBACK,
    FILTER1_PARAM2,
    FILTER1_AMP,
    FILTER2_PARAM1,
    FILTER2_PARAM2,
    FILTER2_AMP,
    MTX_DEST_ARP_NOTE,
    MTX_DEST_ARP_VEL,
    MTX_DEST_ARP_GATE,
    MTX_DEST_ARP_DIV,
    MTX_DEST_ARP_RATCHET,
    DESTINATION_MAX
};

enum { SCALA_MAPPING_KEYB = 0, SCALA_MAPPING_CONT, SCALA_MAPPING_NUMBER_OF_OPTIONS };

enum SynthEngineType {
#define X(ENUM, prefix, ClassName, id, folder) SYNTH_ENGINE_##ENUM = id,
#include PFM3_ENGINE_LIST_FILE
#undef X
    SYNTH_ENGINE_INVALID = 0xFF
};

enum SaturationType {
    SATURATION_OFF = 0,
    SATURATION_PUNCH,
    SATURATION_TUBE,
    SATURATION_WARM,
    SATURATION_DRIVE,
    SATURATION_FUZZ,
    SATURATION_OVERDRIVE,
    SATURATION_LAST
};

enum MixerValueType {
    MIXER_VALUE_OUT = 0,
    MIXER_VALUE_COMPRESSOR,
    MIXER_VALUE_PAN,
    MIXER_VALUE_SEND,
    MIXER_VALUE_VOLUME,
    MIXER_VALUE_NUMBER_OF_VOICES,
    MIXER_VALUE_MIDI_CHANNEL,
    MIXER_VALUE_MIDI_FIRST_NOTE,
    MIXER_VALUE_MIDI_LAST_NOTE,
    MIXER_VALUE_MIDI_SHIFT_NOTE,
    MIXER_VALUE_SCALA_ENABLE,
    MIXER_VALUE_SCALA_MAPPING,
    MIXER_VALUE_SCALA_SCALE,
    MIXER_VALUE_GLOBAL_SETTINGS_1,
    MIXER_VALUE_GLOBAL_SETTINGS_2,
    MIXER_VALUE_GLOBAL_SETTINGS_3,
    MIXER_VALUE_GLOBAL_SETTINGS_4,
    MIXER_VALUE_GLOBAL_SETTINGS_5,
    MIXER_VALUE_ENGINE,
    MIXER_VALUE_THRESHOLD,
    MIXER_VALUE_INSTRUMENT_COLOR
};

enum SeqValueType { SEQ_VALUE_PLAY_ALL = 0, SEQ_VALUE_PLAY_INST, SEQ_VALUE_RECORD_INST, SEQ_VALUE_SEQUENCE_NUMBER, SEQ_VALUE_TRANSPOSE };

enum Algorithm {
    ALGO1 = 0,
    ALGO2,
    ALGO3,
    ALGO4,
    ALGO5,
    ALGO6,
    ALGO7,
    ALGO8,
    ALGO9,
    ALG10,
    ALG11,
    ALG12,
    ALG13,
    ALG14,
    ALG15,
    ALG16,
    ALG17,
    ALG18,
    ALG19,
    ALG20,
    ALG21,
    ALG22,
    ALG23,
    ALG24,
    ALG25,
    ALG26,
    ALG27,
    ALG28,
    ALG29,
    ALG30,
    ALG31,
    ALG32,
    ALGO_END
};

#endif /* COMMON_H_ */
