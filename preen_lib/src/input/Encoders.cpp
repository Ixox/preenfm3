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

#include "Encoders.h"

#define likely(x)   __builtin_expect((x), 1)
#define unlikely(x) __builtin_expect((x), 0)

Encoders::Encoders() {
    // PreenFM Control board 1.2 (pushable encoder)
    uint8_t encoderPins[] = {17, 18, 15, 16, 9, 10, 20, 19, 14, 13, 12, 11};
    uint8_t buttonPins[] = {23, 21, 4, 24, 3, 2, 22, 5, 6, 7, 8, 1, 32, 31, 30, 28, 27, 29, 26};

    /*
     0: 0000 = 00
     1: 0001 = 00
     2: 0010 = 00
     3: 0011 = 00
     4: 0100 = 02
     5: 0101 = 00
     6: 0110 = 00
     7: 0111 = 01 // 1
     8: 1000 = 00
     9: 1001 = 00
     A: 1010 = 00
     B: 1011 = 02 // 2
     C: 1100 = 00
     D: 1101 = 00
     E: 1110 = 00
     F: 1111 = 00
     */
    uint8_t actionToCopy[2][16] = {
        {0, 0, 0, 0, 2, 0, 0, 1, 1, 0, 0, 2, 0, 0, 0, 0}, /* N12 */
        {0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, 0}  /* N24 */
    };

    for (int i = 0; i < 2; i++) {
        for (int j = 0; j < 16; j++) {
            action_[i][j] = actionToCopy[i][j];
        }
    }

    for (int k = 0; k < NUMBER_OF_ENCODERS; k++) {
        encoderBit1_[k] = 1 << (encoderPins[k * 2] - 1);
        encoderBit2_[k] = 1 << (encoderPins[k * 2 + 1] - 1);
    }

    for (int k = 0; k < NUMBER_OF_BUTTONS_MAX; k++) {
        buttonBit_[k] = 1 << (buttonPins[k] - 1);
    }

    buttonRegMaskMin_ = buttonRegMaskPush_ = buttonRegMaskBack_ = 0;
    for (int k = 0; k < NUMBER_OF_BUTTONS_MAX; k++) {
        if (k < NUMBER_OF_BUTTONS_MIN) {
            buttonRegMaskMin_ |= buttonBit_[k];
        } else if (k == BACK_BUTTON_INDEX) {
            buttonRegMaskBack_ |= buttonBit_[k];
        } else {
            buttonRegMaskPush_ |= buttonBit_[k];
        }
    }

    clearState();
}

Encoders::~Encoders() {
}

void Encoders::clearState() {
    firstListener_ = 0;

    for (int k = 0; k < NUMBER_OF_ENCODERS; k++) {
        lastMove_[k] = LAST_MOVE_NONE;
        tickSpeed_[k] = 1;
        encoderState_[k] = 0;
        timerAction_[k] = 0;
    }

    for (int k = 0; k < NUMBER_OF_BUTTONS_MAX; k++) {
        buttonPreviousState_[k] = false;
        // > 30
        buttonTimer_[k] = 31;
        buttonUsedFromSomethingElse_[k] = false;
    }

    encoderTimer_ = 0;
    firstButtonDown_ = -1;
    heldButton_ = -1;
    heldSent_ = false;
    heldShown_ = false;
    buttonsActive_ = false;
    actions_.clear();
}

uint32_t Encoders::getRegisterBits() {
    // Direct BSRR access: same bus sequence as HAL_GPIO_WritePin without the call overhead
    // Copy the values in the HC165 registers
    HC165_LOAD_GPIO_Port->BSRR = (uint32_t)HC165_LOAD_Pin << 16;
    HC165_LOAD_GPIO_Port->BSRR = HC165_LOAD_Pin;

    // Analyse the new value
    uint32_t registerBits = 0;
    for (int i = 0; i < 32; i++) {
        HC165_CLK_GPIO_Port->BSRR = (uint32_t)HC165_CLK_Pin << 16;
        registerBits |= ((HC165_DATA_GPIO_Port->IDR & HC165_DATA_Pin) ? 1u : 0u) << i;
        HC165_CLK_GPIO_Port->BSRR = HC165_CLK_Pin;
    }
    // No 4th register on this board: its bits read 0, report them as released
    if ((registerBits & 0xFF000000) == 0) {
        registerBits |= 0xFF000000;
    }
    return registerBits;
}

void Encoders::checkSimpleStatus(bool backButton) {
    uint32_t registerBits = getRegisterBits();

    for (int k = 0; k < NUMBER_OF_BUTTONS_MAX; k++) {
        if (k >= NUMBER_OF_BUTTONS_MIN && !(backButton && k == BACK_BUTTON_INDEX)) {
            continue;
        }
        // button is pressed ?
        bool b1 = ((registerBits & buttonBit_[k]) == 0);
        // button is pressed
        if (b1) {
            if (buttonTimer_[k] > 30) {
                buttonPressed(k);
            }
            buttonTimer_[k] = 0;
        }
        buttonTimer_[k]++;
    }
}

void Encoders::checkStatus(uint8_t encoderType, uint8_t encoderPush, uint8_t backButton) {
    uint32_t registerBits = getRegisterBits();

    // target the right action row.
    // encoderType : First bit for type, second bit for inversed
    uint8_t* actionEnc = action_[encoderType & 0x1];
    int8_t inversedEnc = (encoderType & 0x2) == 0 ? 1 : -1;

    for (uint8_t k = 0; k < NUMBER_OF_ENCODERS; k++) {
        bool b1 = ((registerBits & encoderBit1_[k]) == 0);
        bool b2 = ((registerBits & encoderBit2_[k]) == 0);

        encoderState_[k] <<= 2;
        encoderState_[k] &= 0xf;
        if (unlikely(b1)) {
            encoderState_[k] |= 1;
        }
        if (unlikely(b2)) {
            encoderState_[k] |= 2;
        }

        if (unlikely(actionEnc[encoderState_[k]] == 1 && lastMove_[k] != LAST_MOVE_DEC)) {
            if (firstButtonDown_ == -1) {
                actions_.insert((EncoderAction){ENCODER_TURNED, k, (int8_t)(tickSpeed_[k] * inversedEnc), 0, 0});
            } else {
                actions_.insert((EncoderAction){ENCODER_TURNED_WHILE_BUTTON_PRESSED, k, (int8_t)(tickSpeed_[k] * inversedEnc), (uint8_t)firstButtonDown_, 0});
                buttonUsedFromSomethingElse_[firstButtonDown_] = true;
            }

            tickSpeed_[k] += 3;
            lastMove_[k] = LAST_MOVE_INC;
            timerAction_[k] = 60;
        } else if (unlikely(actionEnc[encoderState_[k]] == 2 && lastMove_[k] != LAST_MOVE_INC)) {
            if (firstButtonDown_ == -1) {
                actions_.insert((EncoderAction){ENCODER_TURNED, k, (int8_t)(-tickSpeed_[k] * inversedEnc), 0, 0});
            } else {
                actions_.insert((EncoderAction){ENCODER_TURNED_WHILE_BUTTON_PRESSED, k, (int8_t)(-tickSpeed_[k] * inversedEnc), (uint8_t)firstButtonDown_, 0});
                buttonUsedFromSomethingElse_[firstButtonDown_] = true;
            }
            tickSpeed_[k] += 3;
            lastMove_[k] = LAST_MOVE_DEC;
            timerAction_[k] = 60;
        } else {
            if (timerAction_[k] > 1) {
                timerAction_[k]--;
            } else if (timerAction_[k] == 1) {
                timerAction_[k]--;
                lastMove_[k] = LAST_MOVE_NONE;
            }
            if (tickSpeed_[k] > 1 && ((encoderTimer_ & 0x3) == 0)) {
                tickSpeed_[k]--;
            }
        }
        if (unlikely(tickSpeed_[k] > 12)) {
            tickSpeed_[k] = 12;
        }
    }

    // Nothing pressed now and on the previous tick: nothing to do for buttons
    uint32_t enabledMask = buttonRegMaskMin_ | (encoderPush != 0 ? buttonRegMaskPush_ : 0) | (backButton != 0 ? buttonRegMaskBack_ : 0);
    if (unlikely(buttonsActive_ || (~registerBits & enabledMask) != 0)) {
        bool anyPressed = false;
        for (uint8_t k = 0; k < NUMBER_OF_BUTTONS_MAX; k++) {
            // A disabled button reads as released, so that it cannot stay stuck
            bool enabled = k < NUMBER_OF_BUTTONS_MIN || (k == BACK_BUTTON_INDEX ? backButton != 0 : encoderPush != 0);
            bool b1 = enabled && ((registerBits & buttonBit_[k]) == 0);

            // button is pressed
            if (unlikely(b1)) {
                buttonTimer_[k]++;
                // just pressed ?
                if (!buttonPreviousState_[k]) {
                    buttonTimer_[k] = 1;
                    if (firstButtonDown_ == -1) {
                        firstButtonDown_ = k;
                        buttonUsedFromSomethingElse_[k] = false;
                    } else {
                        actions_.insert((EncoderAction){ENCODER_TWO_BUTTON_PRESSED, 0, 0, (uint8_t)firstButtonDown_, k});
                        buttonUsedFromSomethingElse_[firstButtonDown_] = true;
                        buttonUsedFromSomethingElse_[k] = true;
                    }
                } else {
                    if (buttonTimer_[k] > 350 && !buttonUsedFromSomethingElse_[k]) {
                        actions_.insert((EncoderAction){ENCODER_LONG_BUTTON_PRESSED, 0, 0, k, 0});
                        buttonUsedFromSomethingElse_[k] = true;
                    }
                }
            } else {
                // Just unpressed ?
                if (unlikely(buttonPreviousState_[k])) {
                    if (firstButtonDown_ == k) {
                        firstButtonDown_ = -1;
                    }
                    if (buttonPreviousState_[k] && !buttonUsedFromSomethingElse_[k]) {
                        // Just released
                        if (buttonTimer_[k] > 15) {
                            actions_.insert((EncoderAction){ENCODER_BUTTON_CLICKED, 0, 0, k, 0});
                        }
                    }
                    buttonTimer_[k] = 0;
                }
            }

            buttonPreviousState_[k] = b1;
            anyPressed |= b1;
        }
        buttonsActive_ = anyPressed;
    }
    encoderTimer_++;
}

void Encoders::setHeldButton(int button) {
    if (button == heldButton_) {
        return;
    }
    if (heldButton_ != -1) {
        buttonReleased(heldButton_);
    }
    heldButton_ = button;
    heldSent_ = false;
    heldShown_ = false;
}

void Encoders::processActions() {
    // Read first: the click of a button released now is already in the queue.
    const int down = firstButtonDown_;

    while (actions_.getCount() > 0) {
        EncoderAction ea = actions_.remove();
        switch (ea.actionType) {
        case ENCODER_TURNED:
            encoderTurned(ea.encoder, ea.ticks);
            break;
        case ENCODER_TURNED_WHILE_BUTTON_PRESSED:
            // Even if it is already released: buttonReleased() must follow.
            setHeldButton(ea.button1);
            encoderTurnedWhileButtonPressed(ea.encoder, ea.ticks, ea.button1);
            break;
        case ENCODER_BUTTON_CLICKED:
            if (!heldShown_ || ea.button1 != heldButton_) {
                buttonPressed(ea.button1);
            }
            break;
        case ENCODER_TWO_BUTTON_PRESSED:
            twoButtonsPressed(ea.button1, ea.button2);
            break;
        case ENCODER_LONG_BUTTON_PRESSED:
            buttonLongPressed(ea.button1);
            break;
        }
    }

    // Not in the queue: a release cannot be lost when it is full.
    setHeldButton(down);
    // checkStatus() is called every 2 ms.
    if (unlikely(down != -1 && !heldSent_ && buttonTimer_[down] >= BUTTON_HELD_MS / 2)) {
        heldSent_ = true;
        heldShown_ = buttonHeld(down);
    }
}
