/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "PresetNames.h"

#include <string.h>

// 6 letters at most.
static const char firstWords[64][7] = {
    "Dark", "Velvet", "Rusty", "Slow", "Glass", "Acid", "Blue", "Lost",
    "Warm", "Cold", "Golden", "Silver", "Hollow", "Broken", "Silent", "Lunar",
    "Solar", "Cosmic", "Foggy", "Frozen", "Liquid", "Neon", "Dusty", "Misty",
    "Tiny", "Giant", "Wild", "Lazy", "Happy", "Sad", "Crazy", "Magic",
    "Secret", "Hidden", "Faded", "Burnt", "Smoky", "Purple", "Red", "Green",
    "Amber", "Pale", "Bright", "Deep", "Soft", "Heavy", "Sharp", "Sweet",
    "Bitter", "Salty", "Stormy", "Rainy", "Sunny", "Windy", "Arctic", "Desert",
    "Urban", "Retro", "Noble", "Royal", "Paper", "Wooden", "Iron", "Copper",
};

// 5 letters at most.
static const char secondWords[64][6] = {
    "Comet", "Fog", "Bell", "Tide", "Moth", "Fern", "Radio", "Cloud",
    "River", "Ocean", "Moon", "Star", "Wave", "Wind", "Storm", "Rain",
    "Snow", "Fire", "Flame", "Ember", "Stone", "Sand", "Dune", "Cave",
    "Tree", "Leaf", "Rose", "Lotus", "Tiger", "Wolf", "Fox", "Owl",
    "Raven", "Whale", "Shark", "Robot", "Motor", "Laser", "Pulse", "Drone",
    "Choir", "Organ", "Harp", "Flute", "Drum", "Horn", "Echo", "Dream",
    "Night", "Dawn", "Dusk", "Angel", "Ghost", "Demon", "Witch", "Tower",
    "Road", "Train", "Boat", "Plane", "Orbit", "Venus", "Mars", "Honey",
};

void presetNameOf(uint32_t number, char name[13]) {
    // Odd: every name is reached.
    const uint32_t place = number * 2531u % PRESET_NAME_COUNT;
    strcpy(name, firstWords[place % 64]);
    strcat(name, " ");
    strcat(name, secondWords[place / 64]);
}
