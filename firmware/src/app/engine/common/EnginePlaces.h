/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef ENGINE_PLACES_H_
#define ENGINE_PLACES_H_

/*
 * Big memory of an engine limited to PLACES instruments (maxInstances): which
 * instrument uses each place. An instrument that leaves the engine keeps its place
 * until another one needs it. Main loop only.
 *
 * Engine has two methods:
 *   bool isSelected() const   its instrument uses this engine in the mixer
 *   void placeLost()          its memory goes to another instrument: do not use it
 *                             anymore, the audio ISR can run just after
 */
template <class Engine, int PLACES> class EnginePlaces {
public:
    // The place of this engine, -1 when all are used. isNew: it was not its place before.
    int take(Engine* engine, bool& isNew) {
        isNew = false;
        int place = -1;
        for (int p = 0; p < PLACES; p++) {
            if (users_[p] == engine) {
                return p;
            }
            if (users_[p] == nullptr) {
                if (place < 0 || users_[place] != nullptr) {
                    place = p;
                }
            } else if (place < 0 && !users_[p]->isSelected()) {
                place = p;
            }
        }
        if (place < 0) {
            return -1;
        }
        if (users_[place] != nullptr) {
            users_[place]->placeLost();
        }
        users_[place] = engine;
        isNew = true;
        return place;
    }

    void release(Engine* engine) {
        for (int p = 0; p < PLACES; p++) {
            if (users_[p] == engine) {
                users_[p] = nullptr;
            }
        }
    }

private:
    Engine* users_[PLACES];
};

#endif
