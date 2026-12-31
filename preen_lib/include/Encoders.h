/*
 * Copyright 2020 Xavier Hosxe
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

#ifndef ENCODERS_H_
#define ENCODERS_H_

#include "stm32h7xx_hal.h"

#include "EncodersListener.h"
#include "RingBuffer.h"
#include "preenfm3_pins.h"

#define NUMBER_OF_ENCODERS    6
#define NUMBER_OF_BUTTONS_MIN 12
#define NUMBER_OF_BUTTONS_MAX 19
// 13th button, control board v3.5 only
#define BACK_BUTTON_INDEX     18
// Longer than a press, shorter than a long press
#define BUTTON_HELD_MS        200

enum LastEncoderMove { LAST_MOVE_NONE = 0, LAST_MOVE_INC, LAST_MOVE_DEC };

enum EncoderActionType {
    ENCODER_TURNED = 0,
    ENCODER_TURNED_WHILE_BUTTON_PRESSED,
    ENCODER_BUTTON_CLICKED,
    ENCODER_TWO_BUTTON_PRESSED,
    ENCODER_LONG_BUTTON_PRESSED,
};

struct EncoderAction {
    uint8_t actionType;
    uint8_t encoder;
    int8_t ticks;
    uint8_t button1;
    uint8_t button2;
};

struct EncoderStatus {
    char value;
    bool b1;
};

class Encoders {
public:
    Encoders();
    ~Encoders();
    /**
     * checkStatus Stacks the following actions :
     *  ENCODER_TURNED
     *  ENCODER_TURNED_WHILE_BUTTON_PRESSED
     *  ENCODER_BUTTON_CLICKED
     *  ENCODER_TWO_BUTTON_PRESSED
     *  ENCODER_LONG_BUTTON_PRESSED
     */
    void checkStatus(uint8_t encoderType, uint8_t encoderPush, uint8_t backButton);
    // Buttons only, no long press. The Back button only if backButton is true.
    void checkSimpleStatus(bool backButton = false);
    uint32_t getRegisterBits();
    void processActions();

    void insertListener(EncodersListener* listener) {
        if (firstListener_ != 0) {
            listener->nextListener_ = firstListener_;
        }
        firstListener_ = listener;
    }

    void clearState();

    void encoderTurned(int encoder, int ticks) {
        for (EncodersListener* listener = firstListener_; listener != 0; listener = listener->nextListener_) {
            listener->encoderTurned(encoder, ticks);
        }
    }

    void encoderTurnedWhileButtonPressed(int encoder, int ticks, int button) {
        for (EncodersListener* listener = firstListener_; listener != 0; listener = listener->nextListener_) {
            listener->encoderTurnedWhileButtonPressed(encoder, ticks, button);
        }
    }

    void buttonPressed(int button) {
        for (EncodersListener* listener = firstListener_; listener != 0; listener = listener->nextListener_) {
            listener->buttonPressed(button);
        }
    }

    void buttonLongPressed(int button) {
        for (EncodersListener* listener = firstListener_; listener != 0; listener = listener->nextListener_) {
            listener->buttonLongPressed(button);
        }
    }

    void twoButtonsPressed(int button1, int button2) {
        for (EncodersListener* listener = firstListener_; listener != 0; listener = listener->nextListener_) {
            listener->twoButtonsPressed(button1, button2);
        }
    }

    bool buttonHeld(int button) {
        bool shown = false;
        for (EncodersListener* listener = firstListener_; listener != 0; listener = listener->nextListener_) {
            shown |= listener->buttonHeld(button);
        }
        return shown;
    }

    void buttonReleased(int button) {
        for (EncodersListener* listener = firstListener_; listener != 0; listener = listener->nextListener_) {
            listener->buttonReleased(button);
        }
    }

private:
    uint8_t action_[2][16];
    uint32_t encoderBit1_[NUMBER_OF_ENCODERS];
    uint32_t encoderBit2_[NUMBER_OF_ENCODERS];
    uint32_t encoderState_[NUMBER_OF_ENCODERS];
    uint32_t timerAction_[NUMBER_OF_ENCODERS];

    LastEncoderMove lastMove_[NUMBER_OF_ENCODERS];
    int8_t tickSpeed_[NUMBER_OF_ENCODERS];

    uint32_t buttonBit_[NUMBER_OF_BUTTONS_MAX];
    uint32_t buttonTimer_[NUMBER_OF_BUTTONS_MAX];
    bool buttonUsedFromSomethingElse_[NUMBER_OF_BUTTONS_MAX];
    bool buttonPreviousState_[NUMBER_OF_BUTTONS_MAX];
    uint32_t buttonRegMaskMin_;
    uint32_t buttonRegMaskPush_;
    uint32_t buttonRegMaskBack_;
    bool buttonsActive_;
    int8_t firstButtonDown_;

    // Main loop only
    void setHeldButton(int button);
    int8_t heldButton_; // -1 = none
    bool heldSent_;
    bool heldShown_;

    uint32_t encoderTimer_;
    // execute action can be async
    RingBuffer<EncoderAction, 16> actions_;

    EncodersListener* firstListener_;
};

#endif /* ENCODERS_H_ */
