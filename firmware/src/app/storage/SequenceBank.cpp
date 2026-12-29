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
 * SEQUENCE_BANK_VERSION1 : uin32_t on 4 bytes
 * Per Bank :
 * - State : 1024 bytes (contains its own version)
 * - Sequencer : 16384 + 12336 bytes
     - SeqMidiAction actions[2048]; (16384 bytes)
        uint16_t when;
        uint16_t nextIndex;
        uint8_t actionType;
        uint8_t param1;
        uint8_t param2;
        uint8_t unused;
     - StepSeqValue stepNotes[6][256 + 1]; (12336 bytes)
        uint8_t values[8];


 * SEQUENCE_BANK_VERSION2 : uin32_t on 4 bytes
 * Per Bank :
 * - State : 1024 bytes (contains its own version)
 * - Sequencer : 16384 + 24576 bytes
     - SeqMidiAction actions[2048]; (16384 bytes)
        uint16_t when;
        uint16_t nextIndex;
        uint8_t actionType;
        uint8_t param1;
        uint8_t param2;
        uint8_t unused;
     - StepSeqValue stepNotes[12][256]; (24576 bytes)
        uint8_t values[8];

 * SEQUENCE_BANK_VERSION4 : uin32_t on 4 bytes
 * Per Bank :
 * - State : 1024 bytes (contains its own version)
 * - Sequencer : 32768 bytes
     - StepSeqValue stepNotes[32][128]; (32768 bytes)
 * The live-take action pool of v1..v3 is gone.
 */

#include <cstring>
#include "FirmwareTftDisplay.h"
#include <SequenceBank.h>

extern FirmwareTftDisplay tft;

__attribute__((section(".ram_d2c"))) struct PFM3File preenFMSequenceAlloc[NUMBEROFPREENFMSEQUENCES];
__attribute__((section(".ram_d2c"))) static FIL sequenceFile;

extern StepSeqValue stepNotes[NUMBER_OF_STEP_SEQUENCES][MAX_STEPS];
static_assert(sizeof(stepNotes) % PROPERTY_FILE_SIZE == 0, "stepNotes is copied in blocks of storageBuffer");

// Current (v4) record layout: state + step grid, no live-take pool.
#define SEQ_STEPS_BYTES   (NUMBER_OF_STEP_SEQUENCES * MAX_STEPS * (int)sizeof(StepSeqValue))
#define SEQ_RECORD_STRIDE (1024 + SEQ_STEPS_BYTES)

// Legacy record layouts
#define SEQ_V1_ACTIONS_BYTES 16384
#define SEQ_V1_STEPS_BYTES   12336
#define SEQ_V2_ACTIONS_BYTES 16384
#define SEQ_V2_STEPS_BYTES   24576

SequenceBank::SequenceBank() {
    this->numberOfFilesMax_ = NUMBEROFPREENFMSEQUENCES;
    this->myFiles_ = preenFMSequenceAlloc;
}

const char* SequenceBank::getFolderName() {
    return PREENFM_DIR;
}

bool SequenceBank::isCorrectFile(char* name, int size) {
    int pointPos = -1;
    for (int k = 1; k < 9 && pointPos == -1; k++) {
        if (name[k] == '.') {
            pointPos = k;
        }
    }
    if (pointPos == -1)
        return false;
    if (name[pointPos + 1] != 's' && name[pointPos + 1] != 'S')
        return false;
    if (name[pointPos + 2] != 'e' && name[pointPos + 2] != 'E')
        return false;
    if (name[pointPos + 3] != 'q' && name[pointPos + 3] != 'Q')
        return false;

    return true;
}

void SequenceBank::setSequencer(Sequencer* sequencer) {
    this->sequencer_ = sequencer;
}

bool SequenceBank::isReadOnly(struct PFM3File* file) {
    const char* fullSeqBankName = getFullName(file->name);
    uint32_t bankVersion;
    UINT byteRead;
    this->sequencer_ = sequencer_;
    if (f_open(&sequenceFile, fullSeqBankName, FA_READ) == FR_OK) {
        f_read(&sequenceFile, (void*)&bankVersion, 4, &byteRead);
        f_close(&sequenceFile);
    }
    if (bankVersion == SEQUENCE_BANK_CURRENT_VERSION) {
        return false;
    } else {
        return true;
    }
}

void SequenceBank::loadSequence(const struct PFM3File* bank, int patchNumber) {
    if (!isInitialized_) {
        initFiles();
    }

    const char* fullSeqBankName = getFullName(bank->name);
    uint32_t bankVersion;
    UINT byteRead;
    if (f_open(&sequenceFile, fullSeqBankName, FA_READ) == FR_OK) {
        f_read(&sequenceFile, (void*)&bankVersion, 4, &byteRead);

        switch (bankVersion) {
        case SEQUENCE_BANK_VERSION1:
            loadSequenceDataVersion1(&sequenceFile, patchNumber);
            break;
        case SEQUENCE_BANK_VERSION2:
            loadSequenceDataVersion2(&sequenceFile, patchNumber);
            break;
        case SEQUENCE_BANK_VERSION4:
            loadSequenceDataVersion4(&sequenceFile, patchNumber);
            break;
        }
        f_close(&sequenceFile);
    }
}

void SequenceBank::loadSequenceDataVersion1(FIL* sequenceFile, int patchNumber) {
    const int V1_STEPS_PER_SEQ = 257;
    const int V1_NUMBER_OF_SEQ = 6;
    const int OLD_SEQ_BYTES = V1_STEPS_PER_SEQ * (int)sizeof(StepSeqValue); // 2056
    UINT byteRead;

    f_lseek(sequenceFile, 4 + ((1024 + SEQ_V1_ACTIONS_BYTES + SEQ_V1_STEPS_BYTES) * patchNumber));

    for (int i = 0; i < 1024; i++) {
        storageBuffer[i] = 0;
    }

    // We load 1024 bytes for sequencer fullstate
    f_read(sequenceFile, storageBuffer, 1024, &byteRead);
    sequencer_->setFullState((uint8_t*)storageBuffer);

    // The live-take pool of v1 is dropped.
    f_lseek(sequenceFile, f_tell(sequenceFile) + SEQ_V1_ACTIONS_BYTES);

    // Old step blob: 6 sequences x 256(+1) steps at 64/bar. Compact to 128
    // steps (new[n] = old[2n]) keeping the musical duration.
    for (int s = 0; s < V1_NUMBER_OF_SEQ; s++) {
        f_read(sequenceFile, storageBuffer, OLD_SEQ_BYTES, &byteRead);
        StepSeqValue* oldSteps = (StepSeqValue*)storageBuffer;
        for (int n = 0; n < MAX_STEPS; n++) {
            stepNotes[s][n] = oldSteps[2 * n];
            stepNotes[s][n].values[6] = 0;
            stepNotes[s][n].values[7] = 0;
        }
    }
    for (int s = V1_NUMBER_OF_SEQ; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        for (int n = 0; n < MAX_STEPS; n++) {
            stepNotes[s][n].full = 0;
        }
    }

    sequencer_->recomputeInstrumentTimers();
}

void SequenceBank::loadSequenceDataVersion2(FIL* sequenceFile, int patchNumber) {
    const int V2_STEPS_PER_SEQ = 256;
    const int V2_NUMBER_OF_SEQ = 12;
    const int OLD_SEQ_BYTES = V2_STEPS_PER_SEQ * (int)sizeof(StepSeqValue); // 2048
    UINT byteRead;

    f_lseek(sequenceFile, 4 + ((1024 + SEQ_V2_ACTIONS_BYTES + SEQ_V2_STEPS_BYTES) * patchNumber));

    for (int i = 0; i < 1024; i++) {
        storageBuffer[i] = 0;
    }

    // We load 1024 bytes for sequencer fullstate (migrates bars/resolution)
    f_read(sequenceFile, storageBuffer, 1024, &byteRead);
    sequencer_->setFullState((uint8_t*)storageBuffer);

    // The live-take pool of v2 is dropped.
    f_lseek(sequenceFile, f_tell(sequenceFile) + SEQ_V2_ACTIONS_BYTES);

    // Old step blob: 12 sequences x 256 steps at 64/bar. Compact to 128 steps
    // (new[n] = old[2n]) keeping the musical duration, one sequence at a time.
    // Destination is always at a lower address than the source, so reading a
    // single sequence into storageBuffer and writing it back is safe.
    for (int s = 0; s < V2_NUMBER_OF_SEQ; s++) {
        f_read(sequenceFile, storageBuffer, OLD_SEQ_BYTES, &byteRead);
        StepSeqValue* oldSteps = (StepSeqValue*)storageBuffer;
        for (int n = 0; n < MAX_STEPS; n++) {
            stepNotes[s][n] = oldSteps[2 * n];
            // bytes 6/7 held old notes 4-5, freed for micro-timing/ratchet
            stepNotes[s][n].values[6] = 0;
            stepNotes[s][n].values[7] = 0;
        }
    }
    for (int s = V2_NUMBER_OF_SEQ; s < NUMBER_OF_STEP_SEQUENCES; s++) {
        for (int n = 0; n < MAX_STEPS; n++) {
            stepNotes[s][n].full = 0;
        }
    }

    sequencer_->recomputeInstrumentTimers();
}

void SequenceBank::loadSequenceDataVersion4(FIL* sequenceFile, int patchNumber) {
    UINT byteRead;
    f_lseek(sequenceFile, 4 + (SEQ_RECORD_STRIDE * patchNumber));

    for (int i = 0; i < 1024; i++) {
        storageBuffer[i] = 0;
    }

    // We load 1024 bytes for sequencer fullstate
    f_read(sequenceFile, storageBuffer, 1024, &byteRead);
    sequencer_->setFullState((uint8_t*)storageBuffer);

    // stepNotes is cached: the SD DMA must not access it directly.
    for (int offset = 0; offset < SEQ_STEPS_BYTES; offset += PROPERTY_FILE_SIZE) {
        f_read(sequenceFile, storageBuffer, PROPERTY_FILE_SIZE, &byteRead);
        memcpy((uint8_t*)stepNotes + offset, storageBuffer, byteRead);
    }
    sequencer_->recomputeInstrumentTimers();
}

const char* SequenceBank::loadSequenceName(const struct PFM3File* bank, int patchNumber) {
    if (!isInitialized_) {
        initFiles();
    }

    const char* fullSeqBankName = getFullName(bank->name);
    uint32_t bankVersion;
    UINT byteRead;

    if (f_open(&sequenceFile, fullSeqBankName, FA_READ) == FR_OK) {
        f_read(&sequenceFile, (void*)&bankVersion, 4, &byteRead);

        switch (bankVersion) {
        case SEQUENCE_BANK_VERSION1: {
            f_lseek(&sequenceFile, 4 + (1024 + SEQ_V1_ACTIONS_BYTES + SEQ_V1_STEPS_BYTES) * patchNumber);
            f_read(&sequenceFile, storageBuffer, 20, &byteRead);
            const char* sequenceNameInBuffer = sequencer_->getSequenceNameInBuffer(storageBuffer);
            for (int s = 0; s < 12; s++) {
                sequenceName_[s] = sequenceNameInBuffer[s];
            }
            sequenceName_[12] = 0;
            f_close(&sequenceFile);
            return sequenceName_;
            break;
        }
        case SEQUENCE_BANK_VERSION2: {
            f_lseek(&sequenceFile, 4 + (1024 + SEQ_V2_ACTIONS_BYTES + SEQ_V2_STEPS_BYTES) * patchNumber);
            f_read(&sequenceFile, storageBuffer, 20, &byteRead);
            const char* sequenceNameInBuffer = sequencer_->getSequenceNameInBuffer(storageBuffer);
            for (int s = 0; s < 12; s++) {
                sequenceName_[s] = sequenceNameInBuffer[s];
            }
            sequenceName_[12] = 0;
            f_close(&sequenceFile);
            return sequenceName_;
            break;
        }
        case SEQUENCE_BANK_VERSION4: {
            f_lseek(&sequenceFile, 4 + SEQ_RECORD_STRIDE * patchNumber);
            f_read(&sequenceFile, storageBuffer, 20, &byteRead);
            const char* sequenceNameInBuffer = sequencer_->getSequenceNameInBuffer(storageBuffer);
            for (int s = 0; s < 12; s++) {
                sequenceName_[s] = sequenceNameInBuffer[s];
            }
            sequenceName_[12] = 0;
            f_close(&sequenceFile);
            return sequenceName_;
            break;
        }
        }
    }

    return "##";
}

void SequenceBank::createSequenceFile(const char* name) {
    if (!isInitialized_) {
        initFiles();
    }

    const struct PFM3File* newBank = addEmptyFile(name);
    const char* fullBankName = getFullName(name);
    UINT byteWritten;
    uint32_t seqStatesize;

    if (newBank == 0) {
        return;
    }

    FRESULT fatFSResult = f_open(&sequenceFile, fullBankName, FA_OPEN_ALWAYS | FA_WRITE);
    if (fatFSResult != FR_OK) {
        return;
    }

    uint32_t bankVersion = (uint32_t)SEQUENCE_BANK_CURRENT_VERSION;
    f_write(&sequenceFile, (void*)&bankVersion, 4, &byteWritten);

    for (int i = 0; i < PROPERTY_FILE_SIZE; i++) {
        storageBuffer[i] = 0;
    }

    for (int s = 0; s < NUMBER_OF_SEQUENCES_PER_BANK; s++) {

        tft.setCharColor(COLOR_GRAY);
        tft.setCursor(15, 12);
        tft.print(s + 1);
        tft.print("/");
        tft.print(NUMBER_OF_SEQUENCES_PER_BANK);

        sequencer_->getFullDefaultState((uint8_t*)storageBuffer, &seqStatesize, s + 1);
        // We save 1024 bytes for sequencer fullstate
        f_write(&sequenceFile, storageBuffer, 1024, &byteWritten);

        // we save the sizes of the current version
        int numberOfZeros = sizeof(stepNotes);
        while (numberOfZeros > 0) {
            UINT toWrite = numberOfZeros > 1024 ? 1024 : numberOfZeros;
            f_write(&sequenceFile, storageBuffer + 1024, toWrite, &byteWritten);
            numberOfZeros -= byteWritten;
            HAL_Delay(1);
        }
    }
    f_close(&sequenceFile);
}

/*
 * This save the sequence with the current version
 */
void SequenceBank::saveSequence(const struct PFM3File* sequencePFMFile, int sequenceNumber, char* sequenceName) {
    if (!isInitialized_) {
        initFiles();
    }

    const char* fullSeqBankName = getFullName(sequencePFMFile->name);

    sequencer_->setSequenceName(sequenceName);

    if (f_open(&sequenceFile, fullSeqBankName, FA_WRITE) == FR_OK) {
        f_lseek(&sequenceFile, 4 + (SEQ_RECORD_STRIDE * sequenceNumber));

        saveSequencerData(&sequenceFile);
        f_close(&sequenceFile);
    }
}

bool SequenceBank::saveDefaultSequence() {
    bool savedOK = true;
    UINT byteWritten;

    FRESULT fatFSResult = f_open(&sequenceFile, getFileName(DEFAULT_SEQUENCE), FA_OPEN_ALWAYS | FA_WRITE);
    if (fatFSResult == FR_OK) {
        uint32_t bankVersion = (uint32_t)SEQUENCE_BANK_CURRENT_VERSION;
        f_write(&sequenceFile, (void*)&bankVersion, 4, &byteWritten);

        savedOK = saveSequencerData(&sequenceFile);

        f_close(&sequenceFile);
    } else {
        savedOK = false;
    }

    return savedOK;
}

bool SequenceBank::loadDefaultSequence() {
    uint32_t bankVersion;
    UINT byteRead;

    if (f_open(&sequenceFile, getFileName(DEFAULT_SEQUENCE), FA_READ) == FR_OK) {
        f_read(&sequenceFile, (void*)&bankVersion, 4, &byteRead);

        switch (bankVersion) {
        case SEQUENCE_BANK_VERSION1:
            loadSequenceDataVersion1(&sequenceFile, 0);
            break;
        case SEQUENCE_BANK_VERSION2:
            loadSequenceDataVersion2(&sequenceFile, 0);
            break;
        case SEQUENCE_BANK_VERSION4:
            loadSequenceDataVersion4(&sequenceFile, 0);
            break;
        }
        f_close(&sequenceFile);
    }

    return true;
}

void SequenceBank::removeDefaultSequence() {
    remove(DEFAULT_SEQUENCE);
}

bool SequenceBank::saveSequencerData(FIL* file) {
    uint32_t seqStateSize;
    UINT byteWritten;

    for (int i = 0; i < 1024; i++) {
        storageBuffer[i] = 0;
    }

    // We copy the state to property files
    sequencer_->getFullState((uint8_t*)storageBuffer, &seqStateSize);

    // and save 1024 chars
    f_write(&sequenceFile, storageBuffer, 1024, &byteWritten);

    // stepNotes is cached: the SD DMA must not access it directly.
    for (int offset = 0; offset < SEQ_STEPS_BYTES; offset += PROPERTY_FILE_SIZE) {
        memcpy(storageBuffer, (uint8_t*)stepNotes + offset, PROPERTY_FILE_SIZE);
        f_write(&sequenceFile, storageBuffer, PROPERTY_FILE_SIZE, &byteWritten);
    }

    return true;
}
