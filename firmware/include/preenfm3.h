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

#ifdef __cplusplus
extern "C" {
#endif

void preenfm3Loop();
void preenfm3Init();

/* Audio ISR health: times the SAI callback arrived later than its block period
   (i.e. a block was starved). Non-zero means the audio path is being delayed by
   a higher-priority interrupt or DMA. */
unsigned int preenfm3AudioIsrLate(void);
void preenfm3ClearAudioIsrLate(void);
unsigned int preenfm3AudioIsrMaxGapMs(void);
unsigned int preenfm3AudioIsrCalls(void);
unsigned int preenfm3AudioIsrPerMsMax(void);

void preenfm3TftTic();
void preenfm3_USART();
void preenfm3_usbDataReceive(uint8_t* buffer);
void preenfm3StartSai();

float getCompInstrumentVolume(int t);
float getCompInstrumentGainReduction(int t);
float getCompInstrumentThreshold(int t);
int compNeedsUiRedraw(int t);
void clearCompUiRedraw(int t);
void forceCompRedraw(int t);

#ifdef __cplusplus
}
#endif
