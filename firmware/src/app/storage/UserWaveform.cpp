/*
 * Copyright 2020 Xavier Hosxe
 *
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

/*

 #include "LiquidCrystal.h"
extern LiquidCrystal      lcd;
*/
// User waveforms
extern float userWaveform[6][1024];

extern char lineBuffer[1024];
#define LINE_BUFFER_SIZE 512

extern char* oscShapeNames[];
extern struct WaveTable waveTables[];

#include "UserWaveform.h"
#include "stm32h7xx_hal.h"

UserWaveform::UserWaveform() {
    for (int k = 0; k < 6; k++) {
        userWaveFormNames_[k][4] = 0;
    }
}

UserWaveform::~UserWaveform() {
}

void UserWaveform::setUserWaveformSample(int index, int position, float value) {
    if (index < 0 || index >= 6 || position < 0 || position >= 1024) {
        return;
    }
    if (value != value) {
        value = 0.0f;
    }
    if (value < -1.0f) {
        value = -1.0f;
    }
    if (value > 1.0f) {
        value = 1.0f;
    }
    userWaveform[index][position] = value;
}

void UserWaveform::finalizeUserWaveform(int index, const char name[4], int sampleCount) {
    if (index < 0 || index >= 6) {
        return;
    }
    if (sampleCount < 1) {
        sampleCount = 1;
    }
    if (sampleCount > 1024) {
        sampleCount = 1024;
    }
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    for (int i = 0; i < 4; ++i) {
        char c = (name != nullptr) ? name[i] : ' ';
        userWaveFormNames_[index][i] = (c == 0) ? ' ' : c;
    }
    userWaveFormNames_[index][4] = 0;
    oscShapeNames[8 + index] = userWaveFormNames_[index];
    waveTables[index + 8].max = sampleCount - 1;
    waveTables[index + 8].precomputedValue = (float)sampleCount * waveTables[index + 8].useFreq * PREENFM_FREQUENCY_INVERSED;
    __set_PRIMASK(primask);
}

bool UserWaveform::saveUserWaveform(int index) {
    if (index < 0 || index >= 6) {
        return false;
    }
    numberOfSample_ = waveTables[index + 8].max + 1;
    char fileName[30];
    fsu_->copy_string(fileName, USERWAVEFORM_FILENAME_BIN);
    fileName[20] = (char)('1' + index);
    return saveUserWaveformToBin(index, fileName);
}

const char* UserWaveform::getFolderName() {
    return USERWAVEFORM_DIR;
}

void UserWaveform::loadUserWaveforms() {
    char fileName[30];

    for (int f = 0; f < 6; f++) {
        // Check if bin exists

        fsu_->copy_string(fileName, USERWAVEFORM_FILENAME_BIN);
        fileName[20] = (char)('1' + f);

        int sizeBin = checkSize(fileName);

        if (sizeBin != -1) {
            loadUserWaveformFromBin(f, fileName, sizeBin);
        } else {
            fsu_->copy_string(fileName, USERWAVEFORM_FILENAME_TXT);
            fileName[20] = (char)('1' + f);

            int sizeTxt = checkSize(fileName);
            if (sizeTxt == -1) {
                // Does not exist. Neither Bin nor txt => Silence
                for (int s = 0; s < 1024; s++) {
                    userWaveform[f][s] = 0.0f;
                }
            } else {
                numberOfSample_ = -1;
                userWaveFormNames_[f][0] = 0;
                loadUserWaveformFromTxt(f, fileName, sizeTxt);

                if (numberOfSample_ > 0) {
                    if (numberOfSample_ > 512 && numberOfSample_ < 1024) {
                        interpolate(userWaveform[f], numberOfSample_, 1024);
                    } else if (numberOfSample_ > 256 && numberOfSample_ < 512) {
                        interpolate(userWaveform[f], numberOfSample_, 512);
                    } else if (numberOfSample_ > 128 && numberOfSample_ < 256) {
                        interpolate(userWaveform[f], numberOfSample_, 256);
                    } else if (numberOfSample_ > 64 && numberOfSample_ < 128) {
                        interpolate(userWaveform[f], numberOfSample_, 128);
                    } else if (numberOfSample_ > 32 && numberOfSample_ < 64) {
                        interpolate(userWaveform[f], numberOfSample_, 64);
                    }

                    normalize(userWaveform[f], numberOfSample_);

                    fsu_->copy_string(fileName, USERWAVEFORM_FILENAME_BIN);
                    fileName[20] = (char)('1' + f);
                    saveUserWaveformToBin(f, fileName);
                    // Reload from Bin
                    loadUserWaveformFromBin(f, fileName, 8 + numberOfSample_ * 4);
                }
            }
        }
    }
}

void UserWaveform::loadUserWaveformFromTxt(int f, const char* fileName, int size) {
    int readIndex = 0;
    floatRead_ = 0;

    while (floatRead_ != numberOfSample_) {
        int toRead = (size - readIndex > LINE_BUFFER_SIZE) ? LINE_BUFFER_SIZE : size - readIndex;
        load(fileName, readIndex, (void*)&lineBuffer, toRead);

        int used = fillUserWaveFormFromTxt(f, lineBuffer, toRead, (readIndex + toRead) >= size);
        if (used < 0) {
            return;
        }
        readIndex += used;
    }
}

int UserWaveform::fillUserWaveFormFromTxt(int f, char* buffer, int filled, bool last) {
    int index = 0;
    bool bStop = false;
    while (!bStop) {
        int floatSize = 0;

        // Init name
        if (userWaveFormNames_[f][0] == 0) {

            while (fsu_->isSeparator(buffer[index])) {
                index++;
            }
            int b = 0;
            while (b < 4 && !fsu_->isSeparator(buffer[index])) {
                userWaveFormNames_[f][b++] = buffer[index++];
            }
            // complete with space
            while (b < 4) {
                userWaveFormNames_[f][b++] = ' ';
            }
        }
        // init number of sample
        if (numberOfSample_ <= 0) {
            while (fsu_->isSeparator(buffer[index])) {
                index++;
            }
            numberOfSample_ = (int)(fsu_->stof(&buffer[index], floatSize) + .5f);

            if (numberOfSample_ < 32 || numberOfSample_ > 1024) {
                return numberOfSampleError(f);
            }
            waveTables[f + 8].max = (numberOfSample_ - 1);
            index += floatSize;
        }

        userWaveform[f][floatRead_++] = fsu_->stof(&buffer[index], floatSize);
        index += floatSize;

        // Stop if index > (filled - 30) Or if last && floatRead == 1024
        bStop = (!last && index > (filled - 40)) || floatRead_ == numberOfSample_;
    }
    return index;
}

int UserWaveform::numberOfSampleError(int f) {
    numberOfSample_ = 0;
    userWaveFormNames_[f][0] = '#';
    oscShapeNames[8 + f] = userWaveFormNames_[f];
    return -1;
}

void UserWaveform::loadUserWaveformFromBin(int f, const char* fileName, int fileSize) {
    load(fileName, 0, userWaveFormNames_[f], 4);
    oscShapeNames[8 + f] = userWaveFormNames_[f];

    load(fileName, 4, &numberOfSample_, 4);

    bool invalid = numberOfSample_ < 1 || numberOfSample_ > 1024;
    if (!invalid && fileSize < 8 + numberOfSample_ * 4) {
        invalid = true;
    }

    if (!invalid) {
        int sampleSize = numberOfSample_ * 4;
        if (sampleSize <= 512) {
            invalid = load(fileName, 8, userWaveform[f], sampleSize) != sampleSize;
        } else {
            int loadIndex = 0;
            char* readBuffer = (char*)userWaveform[f];
            while (loadIndex < sampleSize) {
                int toLoad = sampleSize - loadIndex;
                if (toLoad > 512) {
                    toLoad = 512;
                }
                if (load(fileName, 8 + loadIndex, readBuffer + loadIndex, toLoad) != toLoad) {
                    invalid = true;
                    break;
                }
                loadIndex += toLoad;
            }
        }
    }

    if (invalid) {
        for (int i = 0; i < 1024; ++i) {
            userWaveform[f][i] = 0.0f;
        }
        numberOfSample_ = 1024;
        for (int i = 0; i < 4; ++i) {
            userWaveFormNames_[f][i] = '#';
        }
        userWaveFormNames_[f][4] = 0;
        oscShapeNames[8 + f] = userWaveFormNames_[f];
    } else {
        for (int i = 0; i < numberOfSample_; ++i) {
            float value = userWaveform[f][i];
            if (value != value) {
                value = 0.0f;
            } else if (value < -1.0f) {
                value = -1.0f;
            } else if (value > 1.0f) {
                value = 1.0f;
            }
            userWaveform[f][i] = value;
        }
    }

    waveTables[f + 8].max = numberOfSample_ - 1;
    waveTables[f + 8].precomputedValue = (waveTables[f + 8].max + 1) * waveTables[f + 8].useFreq * PREENFM_FREQUENCY_INVERSED;
}

bool UserWaveform::saveUserWaveformToBin(int f, const char* fileName) {
    bool ok = save(fileName, 0, userWaveFormNames_[f], 4) > 0;
    ok = save(fileName, 4, &numberOfSample_, 4) > 0 && ok;
    int sampleSize = numberOfSample_ * 4;
    if (sampleSize <= 512) {
        ok = save(fileName, 8, userWaveform[f], sampleSize) > 0 && ok;
    } else {
        int saveIndex = 0;
        char* readBuffer = (char*)userWaveform[f];
        while (saveIndex < sampleSize) {
            ok = save(fileName, 8 + saveIndex, readBuffer + saveIndex, 512) > 0 && ok;
            saveIndex += 512;
        }
    }
    return ok;
}

void UserWaveform::normalize(float* buffer, int numberOfSamples) {
    float min = 0;
    float max = 0;
    float average = 0;
    for (int i = 0; i < numberOfSamples; i++) {
        average += buffer[i];
        if (buffer[i] < min) {
            min = buffer[i];
        }
        if (buffer[i] > max) {
            max = buffer[i];
        }
    }
    average /= numberOfSamples;
    min -= average;
    max -= average;
    float m1 = min != 0 ? -1 / min : 1;
    float m2 = max != 0 ? 1 / max : 1;
    float m = m1 > m2 ? m2 : m1;

    for (int i = 0; i < numberOfSamples; i++) {
        buffer[i] -= average;
        buffer[i] *= m;
    }
}

void UserWaveform::interpolate(float* buffer, int sourceNumberOfSamples, int targetNumberOfSamples) {
    for (int i = targetNumberOfSamples - 1; i >= 0; i--) {
        float pos = (float)i * (float)sourceNumberOfSamples / (float)targetNumberOfSamples;
        int iPos = pos;
        float decimal = pos - iPos;
        buffer[i] = buffer[iPos] * (1 - decimal) + buffer[iPos + 1] * decimal;
    }
    numberOfSample_ = targetNumberOfSamples;
}
