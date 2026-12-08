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

#include "Env.h"

// ITCM: hot envelope table, filled by initTab.
float Pfm3Env::incTab[1601] __attribute__((section(".instruction_ram")));

int Pfm3Env::initTab = 0;

void Pfm3Env::init(struct EnvelopeTimeMemory* envParamTime, struct EnvelopeLevelMemory* envParamLevel, uint8_t envNumber, float* algoNumber,
               struct EnvelopeCurveParams* envCurve) {
    this->envTime_ = envParamTime;
    this->envLevel_ = envParamLevel;
    this->envNumber_ = envNumber;
    this->algoNumber_ = algoNumber;
    this->isLoop_ = checkIsLoop();
    this->envCurve_ = envCurve;

    if (initTab == 0) {
        initTab = 1;
        for (float k = 1.0f; k < 1601; k += 1.0f) {
            incTab[(int)(k + .005f)] = BLOCK_SIZE / PREENFM_FREQUENCY / (k / 100.0f);
        }
        // 1.0 to recognize it...
        incTab[0] = 1.0f;
    }

    // Init All ADSR
    for (int k = 0; k < 4; k++) {
        reloadADSR(k);
    }

    applyCurves();
}
