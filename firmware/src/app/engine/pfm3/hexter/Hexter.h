/*
 * hexter DSSI software synthesizer
 *
 * Copyright (C) 2004, 2009, 2012 Sean Bolton and others.
 * Adapted for the PreenFM : Xavier Hosxe (xavier . hosxe (at) gmail . com)
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 2 of
 * the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be
 * useful, but WITHOUT ANY WARRANTY; without even the implied
 * warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR
 * PURPOSE.  See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public
 * License along with this program; if not, write to the Free
 * Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301 USA.
 */


#ifndef HEXTER_H_
#define HEXTER_H_

#include <stdint.h>
#include "Common.h"
#include "Pfm3Preset.h"

#define DX7_VOICE_SIZE_PACKED         128
#define DX7_VOICE_SIZE_UNPACKED       155
#define FRIENDLY_PATCH_COUNT  71

struct _dx7_patch_t
{
    uint8_t data[128];  /* dx7_patch_t is packed patch data */
};
typedef struct _dx7_patch_t dx7_patch_t;

extern const dx7_patch_t friendly_patches[FRIENDLY_PATCH_COUNT];



class Hexter {
public:
	Hexter();
	virtual ~Hexter() {}
	void loadHexterPatch(uint8_t* packedPatch, Pfm3Preset *params);
	static void patchUnpack(uint8_t *packed_patch, uint8_t *unpacked_patch);

protected:
	int limit(int x, int min, int max);
	void voiceSetData(Pfm3Preset *params, uint8_t *voice);
	int  bulkDumpChecksum(uint8_t *data, int length);
	void voiceCopyName(char *name, uint8_t *patch);

	// Level and rates of a DX7 operator, played at velocity 100.
	struct Dx7Envelope {
		int targets[4];  // 1/256 octave, DX7_LEVEL_MAX = 1.0
		float rates[4];  // 1/256 octave per second
		float holds[4];  // seconds in a stage that starts at its target
		int peak;
	};
	struct Segment {
		float time;
		float curve;
		int to;
	};
	void readEnvelope(const uint8_t *op, int note, Dx7Envelope *env);
	void setEnvelope(const Dx7Envelope *env, bool carrier, struct EnvelopeTimeMemory *time, struct EnvelopeLevelMemory *level, struct EnvelopeCurveParams *curve);
	Segment getSegment(int from, int to, float rate, float hold);
	void setIM(Pfm3Preset *params, int im, const uint8_t *op, const Dx7Envelope *env);
	void setFrequency(struct OscillatorParams *osc, const uint8_t *op, int transpose);
	void setVibrato(Pfm3Preset *params, const uint8_t *patch);

	char patchName[11];
    uint8_t unpackedData[DX7_VOICE_SIZE_UNPACKED];
};


#endif
