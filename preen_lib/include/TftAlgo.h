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

#ifndef HARDWARE_TFTALGO_H_
#define HARDWARE_TFTALGO_H_

#define PREENFM_FREQUENCY 47916.0f
#define ABS(X)            ((X) > 0 ? (X) : -(X))

// Algorithm operator positions are stored in fixed point (position * 2) so
// that half-cell positions can be represented in the uint8_t tables.
#define POS(x) ((uint8_t)((x) * 2))

#include "stm32h7xx_hal.h"
// #include "Common.h"

enum {
    OPERATOR = 1,
    IM,
    IMSYNC,
    MIX,
    OPERATORSYNC,
    FEEDBACK,
    END,
};

struct ModulationIndex {
    unsigned int source : 4;
    unsigned int destination : 4;
};

// A line between two operators: IM, IMSYNC or FEEDBACK
struct AlgoLink {
    uint8_t type;
    uint8_t source;
    uint8_t destination;
};

// Reads the table of an algorithm and places its operators in an area of
// WIDTH x HEIGHT. FirmwareTftDisplay draws it. Operators go from 1 to 6.
class TftAlgo {
public:
    static const int WIDTH = 66;
    static const int HEIGHT = 100;
    static const int OPERATOR_SIZE = 16;

    TftAlgo();
    virtual ~TftAlgo();

    void setTable(const uint8_t* algoInfo);
    bool hasOperator(int op) const {
        return operatorPosition_[op - 1] > 0.0f;
    }
    // Top left corner
    int getX(int op) const {
        return operatorX_[op - 1];
    }
    int getY(int op) const {
        return operatorY_[op - 1];
    }
    // OPERATOR, OPERATORSYNC, or MIX for a carrier
    int getType(int op) const {
        return operatorMix_[op - 1];
    }
    int getNumberOfLinks() const {
        return linkCount_;
    }
    const AlgoLink& getLink(int index) const {
        return links_[index];
    }

private:
    static const int MAX_LINKS = 10;

    void addLink(uint8_t type, const uint8_t* info);
    void computeLayout();

    float operatorPosition_[6];
    int16_t operatorX_[6];
    int16_t operatorY_[6];
    uint8_t operatorMix_[6];
    uint8_t operatorFeedback_[6];
    AlgoLink links_[MAX_LINKS];
    uint8_t linkCount_;
};

#endif /* HARDWARE_TFTALGO_H_ */