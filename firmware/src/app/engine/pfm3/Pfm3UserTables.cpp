/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "Pfm3UserTables.h"
#include "PreenFMFileType.h"
#include "Storage.h"
#include "UserEnvCurve.h"
#include "UserWaveform.h"
#include "fatfs.h"

static UserWaveform userWaveform;
static UserEnvCurve userEnvCurve;

UserWaveform* pfm3UserWaveform() {
    return &userWaveform;
}

UserEnvCurve* pfm3UserEnvCurve() {
    return &userEnvCurve;
}

void pfm3LoadUserTables(Storage* storage) {
    FileSystemUtils* fsu = storage->getFileSystemUtils();
    userWaveform.setFileSystemUtils(fsu);
    userEnvCurve.setFileSystemUtils(fsu);

    f_mkdir(USERWAVEFORM_DIR);
    f_mkdir(USERCURVE_DIR);

    userWaveform.loadUserWaveforms();
    userEnvCurve.loadUserEnvCurves();
}
