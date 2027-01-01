/*
 * Copyright 2020 Xavier Hosxe
 *
 * Author: Xavier Hosxe (xavier <dot> hosxe (at) g m a i l <dot> com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "TftAlgo.h"

#define ALGO_W      TftAlgo::WIDTH
#define ALGO_H      TftAlgo::HEIGHT
#define ALGO_CELL   TftAlgo::OPERATOR_SIZE
#define ALGO_MARGIN 3

// Round to nearest, ties to even (same as Python's round() used by the
// preview tool).
static int roundHalfEven(float value) {
    int integer = (int)value;
    float fraction = value - (float)integer;
    if (fraction > 0.5f) {
        return integer + 1;
    }
    if (fraction < 0.5f) {
        return integer;
    }
    return (integer & 1) ? integer + 1 : integer;
}

static int spreadHorizontal(int index, int count) {
    if (count <= 1) {
        return (ALGO_W - ALGO_CELL) / 2;
    }
    float available = (float)(ALGO_W - 2 * ALGO_MARGIN);
    float pitch = (available - ALGO_CELL) / (float)(count - 1);
    if (pitch > ALGO_CELL * 2.0f) {
        pitch = ALGO_CELL * 2.0f;
    }
    float span = (count - 1) * pitch + ALGO_CELL;
    float start = (ALGO_W - span) * 0.5f;
    return roundHalfEven(start + index * pitch);
}

static int spreadVertical(int index, int count, int topReserve, int bottomReserve) {
    float available = (float)(ALGO_H - topReserve - bottomReserve);
    if (count <= 1) {
        return roundHalfEven(topReserve + (available - ALGO_CELL) * 0.5f);
    }
    float pitch = (available - ALGO_CELL) / (float)(count - 1);
    if (pitch > ALGO_CELL * 2.0f) {
        pitch = ALGO_CELL * 2.0f;
    }
    float span = (count - 1) * pitch + ALGO_CELL;
    float start = topReserve + (available - span) * 0.5f;
    return roundHalfEven(start + index * pitch);
}

TftAlgo::TftAlgo() : linkCount_(0) {
    for (int i = 0; i < 6; i++) {
        operatorPosition_[i] = 0.0f;
        operatorX_[i] = 0;
        operatorY_[i] = 0;
        operatorMix_[i] = OPERATOR;
        operatorFeedback_[i] = 0;
    }
}

TftAlgo::~TftAlgo() {
}

void TftAlgo::addLink(uint8_t type, const uint8_t* info) {
    if (linkCount_ < MAX_LINKS) {
        links_[linkCount_].type = type;
        links_[linkCount_].source = info[1];
        links_[linkCount_].destination = info[2];
        linkCount_++;
    }
}

void TftAlgo::computeLayout() {
    bool usedColumn[3] = {false, false, false};
    bool usedRow[4] = {false, false, false, false};
    int columnOf[6];
    int rowOf[6];
    float fractionOf[6];

    for (int op = 0; op < 6; op++) {
        columnOf[op] = -1;
        rowOf[op] = -1;
        fractionOf[op] = 0.0f;
        float position = operatorPosition_[op];
        if (position <= 0.0f) {
            continue;
        }
        float grid = position - 1.0f;
        int integer = (int)grid;
        int column = integer % 3;
        int row = integer / 3;
        float fraction = grid - (float)integer;
        columnOf[op] = column;
        rowOf[op] = row;
        fractionOf[op] = fraction;
        usedColumn[column] = true;
        if (fraction > 0.0f && column + 1 < 3) {
            usedColumn[column + 1] = true;
        }
        if (row >= 0 && row < 4) {
            usedRow[row] = true;
        }
    }

    int usedColumns[3];
    int usedColumnCount = 0;
    for (int c = 0; c < 3; c++) {
        if (usedColumn[c]) {
            usedColumns[usedColumnCount++] = c;
        }
    }
    if (usedColumnCount == 0) {
        usedColumns[usedColumnCount++] = 0;
    }

    int usedRows[4];
    int usedRowCount = 0;
    for (int r = 0; r < 4; r++) {
        if (usedRow[r]) {
            usedRows[usedRowCount++] = r;
        }
    }
    if (usedRowCount == 0) {
        usedRows[usedRowCount++] = 0;
    }

    int topReserve = ALGO_MARGIN;
    int bottomReserve = ALGO_MARGIN;
    for (int op = 0; op < 6; op++) {
        if (operatorPosition_[op] <= 0.0f) {
            continue;
        }
        if (operatorFeedback_[op] && rowOf[op] == usedRows[0]) {
            topReserve = 7;
        }
        if (operatorMix_[op] == MIX && rowOf[op] == usedRows[usedRowCount - 1]) {
            bottomReserve = 7;
        }
    }

    int columnX[3];
    for (int i = 0; i < usedColumnCount; i++) {
        columnX[usedColumns[i]] = spreadHorizontal(i, usedColumnCount);
    }

    int rowY[4];
    for (int i = 0; i < usedRowCount; i++) {
        rowY[usedRows[i]] = spreadVertical(i, usedRowCount, topReserve, bottomReserve);
    }

    int baseX[6];
    for (int op = 0; op < 6; op++) {
        if (operatorPosition_[op] <= 0.0f) {
            continue;
        }
        int column = columnOf[op];
        int x = columnX[column];
        if (fractionOf[op] > 0.0f && column + 1 < 3 && usedColumn[column + 1]) {
            x = roundHalfEven((float)columnX[column] + fractionOf[op] * (columnX[column + 1] - columnX[column]));
        }
        baseX[op] = x;
    }

    bool hasOverride[6] = {false, false, false, false, false, false};
    int overrideX[6] = {0, 0, 0, 0, 0, 0};

    for (int source = 1; source <= 6; source++) {
        if (operatorPosition_[source - 1] <= 0.0f) {
            continue;
        }
        int destinations[6];
        int destinationCount = 0;
        for (int link = 0; link < linkCount_; link++) {
            if (links_[link].type != FEEDBACK && links_[link].source == source) {
                destinations[destinationCount++] = links_[link].destination;
            }
        }
        if (destinationCount < 2) {
            continue;
        }

        int row = rowOf[source - 1];
        bool sameRow = true;
        int sum = 0;
        for (int i = 0; i < destinationCount; i++) {
            int dest = destinations[i];
            if (operatorPosition_[dest - 1] <= 0.0f || rowOf[dest - 1] != row) {
                sameRow = false;
                break;
            }
            sum += columnX[columnOf[dest - 1]];
        }
        if (!sameRow) {
            continue;
        }

        int center = roundHalfEven((float)sum / (float)destinationCount);
        bool clash = false;
        for (int other = 1; other <= 6; other++) {
            if (other == source || operatorPosition_[other - 1] <= 0.0f || rowOf[other - 1] != row) {
                continue;
            }
            int delta = center - baseX[other - 1];
            if (delta < 0) {
                delta = -delta;
            }
            if (delta < ALGO_CELL + 2) {
                clash = true;
                break;
            }
        }
        if (!clash) {
            hasOverride[source - 1] = true;
            overrideX[source - 1] = center;
        }
    }

    for (int op = 0; op < 6; op++) {
        if (operatorPosition_[op] <= 0.0f) {
            continue;
        }
        operatorX_[op] = hasOverride[op] ? overrideX[op] : baseX[op];
        operatorY_[op] = rowY[rowOf[op]];
    }
}

void TftAlgo::setTable(const uint8_t* algoInfo) {
    for (int i = 0; i < 6; i++) {
        operatorPosition_[i] = 0.0f;
        operatorX_[i] = 0;
        operatorY_[i] = 0;
        operatorMix_[i] = OPERATOR;
        operatorFeedback_[i] = 0;
    }
    linkCount_ = 0;

    int idx = 0;
    while (algoInfo[idx] != END) {
        switch (algoInfo[idx++]) {
        case OPERATORSYNC:
            operatorMix_[algoInfo[idx] - 1] = OPERATORSYNC;
        case OPERATOR: {
            uint8_t op = algoInfo[idx];
            operatorPosition_[op - 1] = algoInfo[idx + 1] * 0.5f;
            idx += 2;
            break;
        }
        case IM:
        case IMSYNC:
            addLink(algoInfo[idx - 1], algoInfo + idx);
            idx += 3;
            break;
        case FEEDBACK:
            addLink(FEEDBACK, algoInfo + idx);
            operatorFeedback_[algoInfo[idx + 1] - 1] = 1;
            idx += 3;
            break;
        case MIX:
            operatorMix_[algoInfo[idx] - 1] = MIX;
            idx++;
            break;
        }
    }

    computeLayout();
}
