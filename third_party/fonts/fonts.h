/* vim: set ai et ts=4 sw=4: */
#ifndef __FONTS_H__
#define __FONTS_H__

#include <stdint.h>

typedef struct {
    uint8_t width;
    uint8_t height;
    uint8_t stepX;
    uint8_t stepY;
    uint8_t numberOfChars;
    const void* data;
} FontDef;

extern const uint8_t segmentFont[];
extern FontDef Font_Large;
extern FontDef Font_Small;
extern FontDef Font_digit;

#endif // __FONTS_H__
