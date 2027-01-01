/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include <new>

// Classes with a virtual destructor reference operator delete, and the library
// one brings free() in. Nothing is allocated, so there is nothing to free.
void operator delete(void*) noexcept {
}
