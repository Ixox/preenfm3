/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef PFM3_USER_TABLES_H_
#define PFM3_USER_TABLES_H_

class Storage;
class UserEnvCurve;
class UserWaveform;

/*
 * PFM3 user waveforms and user envelope curves. They belong to the engine, not
 * to Storage: with PFM3 out of the build neither the classes nor their RAM are
 * linked.
 */
UserWaveform* pfm3UserWaveform();
UserEnvCurve* pfm3UserEnvCurve();

// Create the SD folders and load the six waveforms and four curves.
void pfm3LoadUserTables(Storage* storage);

#endif /* PFM3_USER_TABLES_H_ */
