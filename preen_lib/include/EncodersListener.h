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

#ifndef ENCODERSLISTENER_H_
#define ENCODERSLISTENER_H_

class EncodersListener {
public:
    virtual ~EncodersListener() {
    }
    virtual void encoderTurned(int encoder, int ticks) = 0;
    virtual void encoderTurnedWhileButtonPressed(int encoder, int ticks, int button) = 0;
    virtual void buttonPressed(int button) = 0;
    virtual void buttonLongPressed(int button) = 0;
    virtual void twoButtonsPressed(int button1, int button2) = 0;
    // The button is down for BUTTON_HELD_MS. Returns true if the page shows what
    // it does with the encoders: its release is then not a click.
    virtual bool buttonHeld(int button) {
        return false;
    }
    // After buttonHeld(), an encoder turned with the button, or a short press.
    virtual void buttonReleased(int button) {
    }
    EncodersListener* nextListener_;
};

#endif /* ENCODERSLISTENER_H_ */
