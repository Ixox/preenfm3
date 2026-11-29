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

#include <stdint.h>

#include "Storage.h"

__attribute__((section(".ram_d2c"))) char lineBuffer[1024];

void Storage::init(Timbre* timbre1, Timbre* timbre2, Timbre* timbre3, Timbre* timbre4, Timbre* timbre5, Timbre* timbre6) {
    mixerBank_.setFileSystemUtils(&fsu_);
    mixerBank_.init(timbre1, timbre2, timbre3, timbre4, timbre5, timbre6);
    scalaFile_.setFileSystemUtils(&fsu_);
    configurationFile_.setFileSystemUtils(&fsu_);
    patchBank_.setFileSystemUtils(&fsu_);
    patchBank_.setTimbre(timbre1);
    dx7SysexFile_.setFileSystemUtils(&fsu_);
    userWaveForm_.setFileSystemUtils(&fsu_);
    userEnvCurve_.setFileSystemUtils(&fsu_);
    f_mkdir(USERWAVEFORM_DIR);
    f_mkdir(USERCURVE_DIR);
}
