/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef DSP_TABLES_H_
#define DSP_TABLES_H_

/*
 * DSP data shared by the framework and every engine. Synth refills it once per
 * block; the FX, the timbres and the engines read it. Engine-owned tables live
 * in the engine folder (see engine/pfm3/Pfm3DspTables.h).
 */
extern float noise[32];

#endif /* DSP_TABLES_H_ */
