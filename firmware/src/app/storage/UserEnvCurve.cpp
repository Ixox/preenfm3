/*
 * Copyright 2022
 *
 * Author: Patrice Vigouroux (Toltekradiation)
 * Author: Xavier Hosxe (xavier <dot> hosxe (at) g m a i l <dot> com)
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

#define LINE_BUFFER_SIZE 64
extern char lineBuffer[1024];

// User curves
extern float userEnvCurves[4][64];
extern char* envCurveNames[];

#include "UserEnvCurve.h"
#include "stm32h7xx_hal.h"

UserEnvCurve::UserEnvCurve() {
    for (int k = 0; k < 4; k++) {
        userEnvCurveNames_[k][4] = 0;
    }
}

UserEnvCurve::~UserEnvCurve() {
}

void UserEnvCurve::setUserEnvCurveSample(int index, int position, float value) {
    if (index < 0 || index >= 4 || position < 0 || position >= 64) {
        return;
    }
    if (value != value) {
        value = 0.0f;
    }
    if (value < 0.0f) {
        value = 0.0f;
    }
    if (value > 1.0f) {
        value = 1.0f;
    }
    userEnvCurves[index][position] = value;
}

void UserEnvCurve::finalizeUserEnvCurve(int index, const char name[4]) {
    if (index < 0 || index >= 4) {
        return;
    }
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    for (int i = 0; i < 4; ++i) {
        char c = (name != nullptr) ? name[i] : ' ';
        userEnvCurveNames_[index][i] = (c == 0) ? ' ' : c;
    }
    userEnvCurveNames_[index][4] = 0;
    envCurveNames[3 + index] = userEnvCurveNames_[index];
    __set_PRIMASK(primask);
}

bool UserEnvCurve::saveUserEnvCurve(int index) {
    if (index < 0 || index >= 4) {
        return false;
    }
    numberOfSample_ = 64;
    char fileName[30];
    fsu_->copy_string(fileName, USERCURVE_FILENAME_BIN);
    fileName[20] = (char)('1' + index);
    return saveUserEnvCurveToBin(index, fileName);
}

const char* UserEnvCurve::getFolderName() {
    return USERCURVE_DIR;
}

void UserEnvCurve::loadUserEnvCurves() {
    char fileName[30];

    for (int f = 0; f < 4; f++) {
        // Check if bin exists

        fsu_->copy_string(fileName, USERCURVE_FILENAME_BIN);
        fileName[20] = (char)('1' + f);

        int sizeBin = checkSize(fileName);

        if (sizeBin != -1) {
            loadUserEnvCurveFromBin(f, fileName, sizeBin);
        } else {
            fsu_->copy_string(fileName, USERCURVE_FILENAME_TXT);
            fileName[20] = (char)('1' + f);

            int sizeTxt = checkSize(fileName);
            if (sizeTxt == -1) {
                // Does not exist. Neither Bin nor txt => Linear env
                for (float s = 0; s < 64; s++) {
                    userEnvCurves[f][(int)s] = s / 64;
                }
            } else {
                numberOfSample_ = -1;
                userEnvCurveNames_[f][0] = 0;
                loadUserEnvCurveFromTxt(f, fileName, sizeTxt);

                if (numberOfSample_ > 0) {
                    if (numberOfSample_ > 3 && numberOfSample_ < 64) {
                        interpolate(userEnvCurves[f], numberOfSample_, 64);
                    }

                    normalize(userEnvCurves[f], numberOfSample_);

                    fsu_->copy_string(fileName, USERCURVE_FILENAME_BIN);
                    fileName[20] = (char)('1' + f);
                    saveUserEnvCurveToBin(f, fileName);
                    // Reload from Bin
                    loadUserEnvCurveFromBin(f, fileName, 6 + 64 * 4);
                }
            }
        }
    }
}

void UserEnvCurve::loadUserEnvCurveFromBin(int f, const char* fileName, int fileSize) {
    load(fileName, 0, userEnvCurveNames_[f], 4);
    envCurveNames[3 + f] = userEnvCurveNames_[f];

    load(fileName, 4, &numberOfSample_, 2);

    bool invalid = numberOfSample_ != 64 || fileSize < 6 + 64 * 4;
    if (!invalid) {
        invalid = load(fileName, 6, userEnvCurves[f], 64 * 4) != 64 * 4;
    }

    if (invalid) {
        for (int i = 0; i < 64; ++i) {
            userEnvCurves[f][i] = (float)i / 64.0f;
        }
        numberOfSample_ = 64;
        for (int i = 0; i < 4; ++i) {
            userEnvCurveNames_[f][i] = '#';
        }
        userEnvCurveNames_[f][4] = 0;
        envCurveNames[3 + f] = userEnvCurveNames_[f];
        return;
    }

    for (int i = 0; i < 64; ++i) {
        float value = userEnvCurves[f][i];
        if (value != value) {
            value = 0.0f;
        } else if (value < 0.0f) {
            value = 0.0f;
        } else if (value > 1.0f) {
            value = 1.0f;
        }
        userEnvCurves[f][i] = value;
    }
}

bool UserEnvCurve::saveUserEnvCurveToBin(int f, const char* fileName) {
    bool ok = save(fileName, 0, userEnvCurveNames_[f], 4) > 0;
    ok = save(fileName, 4, &numberOfSample_, 2) > 0 && ok;
    int sampleSize = numberOfSample_ * 4;
    ok = save(fileName, 6, userEnvCurves[f], sampleSize) > 0 && ok;
    return ok;
}

void UserEnvCurve::loadUserEnvCurveFromTxt(int f, const char* fileName, int size) {
    int readIndex = 0;
    floatRead_ = 0;

    while (floatRead_ != numberOfSample_) {
        int toRead = (size - readIndex > LINE_BUFFER_SIZE) ? LINE_BUFFER_SIZE : size - readIndex;
        load(fileName, readIndex, (void*)&lineBuffer, toRead);

        int used = fillUserEnvCurveFromTxt(f, lineBuffer, toRead, (readIndex + toRead) >= size);
        if (used < 0) {
            return;
        }
        readIndex += used;
    }
}

int UserEnvCurve::fillUserEnvCurveFromTxt(int f, char* buffer, int filled, bool last) {
    int index = 0;
    bool bStop = false;
    while (!bStop) {
        int floatSize = 0;

        // Init name
        if (userEnvCurveNames_[f][0] == 0) {

            while (fsu_->isSeparator(buffer[index])) {
                index++;
            }
            int b = 0;
            while (b < 4 && !fsu_->isSeparator(buffer[index])) {
                userEnvCurveNames_[f][b++] = buffer[index++];
            }
            // complete with space
            while (b < 4) {
                userEnvCurveNames_[f][b++] = ' ';
            }
        }
        // init number of sample
        if (numberOfSample_ <= 0) {
            while (fsu_->isSeparator(buffer[index])) {
                index++;
            }
            numberOfSample_ = (int)(fsu_->stof(&buffer[index], floatSize) + .5f);

            if (numberOfSample_ != 64) {
                return numberOfSampleError(f);
            }

            index += floatSize;
        }

        userEnvCurves[f][floatRead_++] = fsu_->stof(&buffer[index], floatSize);
        index += floatSize;

        // Stop if index > (filled - 30) Or if last && floatRead == 1024
        bStop = (!last && index > (filled - 40)) || floatRead_ == numberOfSample_;
    }
    return index;
}

void UserEnvCurve::normalize(float* buffer, int numberOfSamples) {
    float min = 0;
    float max = 0;
    for (int i = 0; i < numberOfSamples; i++) {
        if (buffer[i] < min) {
            min = buffer[i];
        }
        if (buffer[i] > max) {
            max = buffer[i];
        }
    }

    float m = (max - min) == 0 ? 1 / (max - min) : 1;

    for (int i = 0; i < numberOfSamples; i++) {
        buffer[i] -= min;
        buffer[i] *= m;
        if (buffer[i] > 1) {
            buffer[i] = 1;
        }
        if (buffer[i] < 0) {
            buffer[i] = 0;
        }
    }
}

int UserEnvCurve::numberOfSampleError(int f) {
    numberOfSample_ = 0;
    userEnvCurveNames_[f][0] = '#';
    return -1;
}

void UserEnvCurve::interpolate(float* buffer, int sourceNumberOfSamples, int targetNumberOfSamples) {
    for (int i = targetNumberOfSamples - 1; i >= 0; i--) {
        float pos = (float)i * (float)sourceNumberOfSamples / (float)targetNumberOfSamples;
        int iPos = pos;
        float decimal = pos - iPos;
        buffer[i] = buffer[iPos] * (1 - decimal) + buffer[iPos + 1] * decimal;
    }
    numberOfSample_ = targetNumberOfSamples;
}
