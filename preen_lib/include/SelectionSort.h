/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef SELECTION_SORT_H_
#define SELECTION_SORT_H_

#include <string.h>

// In-place selection sort. `less(a, b)` returns true when `a` must come before
// `b`. Small, allocation-free, stable enough for the short lists used here.
// Elements are swapped byte-wise so this also works for array element types
// such as `char[13]` (which cannot be assigned).
template <typename T, typename Less> void selectionSort(T* items, int count, Less less) {
    for (int i = 0; i < count - 1; i++) {
        int min = i;
        for (int j = i + 1; j < count; j++) {
            if (less(items[j], items[min])) {
                min = j;
            }
        }
        if (min != i) {
            char tmp[sizeof(T)];
            memcpy(tmp, &items[i], sizeof(T));
            memcpy(&items[i], &items[min], sizeof(T));
            memcpy(&items[min], tmp, sizeof(T));
        }
    }
}

#endif
