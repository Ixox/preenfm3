// =============================================================================
// WavetableLib.cpp — STUB for the preenFM3 port (Phase 1).
// =============================================================================
// Upstream includes the AKWF catalogue here (~2.1 MB of generated headers) and
// the measured JP-8000 TRI SHAPE morph (~304 KB).  Both are far past the
// preenFM3 flash budget, so this port keeps the API and the bucketing laws and
// returns no tables: OscCore's Arb mode then falls back to its naive saw and
// JvTRI to its closed form, exactly as upstream does for a missing table.
//
// To bring the waves back later, copy upstream's data/akwf/ headers and the
// real implementation of this file.
//
// © 2026 Kris Bishop — MIT licensed (interface and laws); stub by preenFM3.
// =============================================================================

#include "core/WavetableLib.h"

namespace JT {
namespace WavetableLib {

const int16_t* akwfTable(int bank, int index, uint16_t& lenOut)
{
    (void)bank;
    (void)index;
    lenOut = 0;
    return nullptr;
}

uint16_t bankCount(int bank)
{
    (void)bank;
    return 0;
}

int bankFromNorm(float norm01)
{
    if (norm01 < 0.0f) norm01 = 0.0f;
    int bank = (int)(norm01 * (float)kNumBanks);
    if (bank >= kNumBanks) bank = kNumBanks - 1;
    return bank;
}

int indexFromNorm(float norm01, int bank)
{
    (void)bank;
    (void)norm01;
    return 0;
}

const WaveTableSet* jpMorphSet(Wave w)
{
    (void)w;
    return nullptr;
}

} // namespace WavetableLib
} // namespace JT
