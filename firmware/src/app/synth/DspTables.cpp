/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

/*
 * Shared random source. Synth refills it once per block and the FX, the
 * timbres and every engine read it, so it is not owned by an engine.
 */

#include "Common.h"

float noise[32];
