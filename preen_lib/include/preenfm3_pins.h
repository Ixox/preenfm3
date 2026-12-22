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

#pragma once

enum Pfm3BoardType { PFM3_LQFP176, PFM3_LQFP144, PFM3_LQFP100, PFM3_LQFP176_V3, PFM3_LQFP_UNKNOWN };

extern enum Pfm3BoardType pfm3BoardType;

#define PFM3_LQFP176_ID 0b0001
#define PFM3_LQFP144_ID 0b0010
#define PFM3_LQFP100_ID 0b0011

// PI9-PI11 on V3 and later boards
#define PFM3_V3_REVISION_ID 0b111

extern int HC165_DATA_Pin;
extern GPIO_TypeDef* HC165_DATA_GPIO_Port;
extern int HC165_LOAD_Pin;
extern GPIO_TypeDef* HC165_LOAD_GPIO_Port;
extern int HC165_CLK_Pin;
extern GPIO_TypeDef* HC165_CLK_GPIO_Port;
extern int SD_CS_Pin;
extern GPIO_TypeDef* SD_CS_GPIO_Port;
extern int TFT_DC_Pin;
extern GPIO_TypeDef* TFT_DC_GPIO_Port;
extern int TFT_RESET_Pin;
extern GPIO_TypeDef* TFT_RESET_GPIO_Port;
extern int TFT_CS_Pin;
extern GPIO_TypeDef* TFT_CS_GPIO_Port;
extern int TFT_BACKLIGHT_Pin;
extern GPIO_TypeDef* TFT_BACKLIGHT_GPIO_Port;
extern int LED_TEST_Pin;
extern GPIO_TypeDef* LED_TEST_GPIO_Port;

#define PFM_SET_PIN(x, y)   x->BSRR = y
#define PFM_CLEAR_PIN(x, y) x->BSRR = (uint32_t)y << 16

// Same pin on all boards
#define LED_CONTROL_Pin       GPIO_PIN_1
#define LED_CONTROL_GPIO_Port GPIOB
