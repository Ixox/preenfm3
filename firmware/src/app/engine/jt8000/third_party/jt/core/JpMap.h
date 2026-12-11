// =============================================================================
// JpMap.h — JP-8000 / JP-8080 program -> JT-8000 parameter store
// =============================================================================
// Patch-store proposal rev 2, R2a (Kris 27 Nov 2026,
// juce-ui/patch-store-proposal-2026-11-27.md): the ONE copy of the JP -> JT
// mapping, used by the firmware (slot writes over SysEx, audition) and by the
// plugin's embedded engine.  It is a straight port of the plugin importer's
// loadPatch() / loadPerformance() (JT8000_Controller/Source/
// JP8000SyxImporter.cpp, every step signed off there: Delivery 2/2b, J3c, J3d,
// J6, gap audit 2026-10-17, scenes 18/19, ...) with the APVTS replaced by a
// ParameterStore.  Behaviour is meant to be IDENTICAL; where a step reads
// differently here it says why.
//
// A JP program here is M-vance's (M-vance/firmware/src/mv_prog.h): the UPPER
// patch and the LOWER patch (248 JP-8080 bytes each, bytes 0..15 the name)
// plus 16 performance bytes (mv_perf.h MV_PF_*).  That is exactly what one
// program slot carries on the wire (JtXfer.h), so the same struct is also the
// "JP shadow" a slot keeps after a JP write (rev 2 fix: the mapping is not
// invertible, so the original bytes are kept for an exact read-back).
//
// Both directions.  JP -> JT (applyPatch / applyProgram) is the importer.
// JT -> JP (exportPatch / exportProgram, Phase 1b) answers a JP read of a
// slot that has no JP shadow (stored from the panel): the NEAREST JP program,
// lossy by nature (the JT has far more than the JP can say).  The rules, and
// what each loses, are in JpMap.cpp's export section.
//
// Control plane only (loop context): it writes the store through the normal
// setters.  Heap-free, no Arduino, host-tested (test/test_jp_map.cpp).
//
// (c) 2026 Kris Bishop — MIT licensed.
// =============================================================================
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "core/ParameterStore.h"
#include "core/Performance.h"

namespace JT {
namespace JpMap {

// --- the JP-8080 program as M-vance stores and sends it ----------------------
inline constexpr size_t kPatchBytes  = 248;   // one part's patch (DT1 03 pp 40 / 42)
inline constexpr size_t kNameLen     = 16;    // patch bytes 0..15, ASCII 32..125
inline constexpr size_t kCommonBytes = 20;    // the common area (DT1 03 pp 00)
inline constexpr size_t kPerfBytes   = 16;    // M-vance's own area (DT1 03 pp 70)

// The performance bytes, in M-vance's order (mv_perf.h MV_PF_*).
enum PerfByte : uint8_t {
    kPfMode = 0,          // KEY MODE: KeyMode below
    kPfSplit,             // SPLIT POINT: notes below it LOWER (0..127)
    kPfBalance,           // BALANCE 0..127, 64 both at unity
    kPfVoiceSplit,        // VOICES 0..6 = 1+7 .. 7+1 (the JT's perf.voice_split order)
    kPfChLower,           // a part's MIDI channel: 0 = the global one, 1..16
    kPfChUpper,
    kPfArpPart,           // ARP PART (M-vance only; the JT has no equivalent yet)
    kPfLfo1SyncUpper,     // a part's LFO1 SYNC: 0 OFF, 1..22 note values
    kPfLfo1SyncLower,
    kPfDelaySyncUpper,    // DELAY SYNC  (kept for the round trip; not mapped)
    kPfDelaySyncLower,
    kPfChorusSyncUpper,   // CHORUS SYNC (kept for the round trip; not mapped)
    kPfChorusSyncLower,
};

enum KeyMode : uint8_t { kSingle = 0, kDual = 1, kSplit = 2 };

struct Program {
    uint8_t upper[kPatchBytes];
    uint8_t lower[kPatchBytes];
    uint8_t perf[kPerfBytes];
};

// The largest legal value of each performance byte (M-vance PF_MAX, its
// mv_prog_perf_ok ranges).  A byte above it takes kPerfDefault's value.
extern const uint8_t kPerfMax[kPerfBytes];
// A single's performance bytes (M-vance MV_PERF_DEF): SINGLE, split C4,
// balance 64, 4+4, the global channel for both parts, ARP AUTO.
extern const uint8_t kPerfDefault[kPerfBytes];
// M-vance's INIT PATCH (MV_PATCH_INIT): the JP bytes of an initial sound.
extern const uint8_t kInitPatch[kPatchBytes];

// Both parts INIT PATCH, the performance bytes a single's.
void initProgram(Program& p);

// Hold a program in the ranges M-vance stores (7-bit bytes, a printable name,
// performance bytes in range).  Patch parameter ranges are NOT clamped here
// (M-vance clamps them with its own table; the mapping below already clamps
// every value it reads).
void sanitise(Program& p);

// The program's name (the UPPER patch's bytes 0..15), trailing spaces cut,
// NUL-terminated.
void programName(const Program& p, char out[kNameLen + 1]);

// Reset the Patch-scope parameters of one layer to their table defaults.
void resetLayer(ParameterStore& store, uint8_t layer, Origin origin);
// Reset the PatchShared parameters (FX, reverb, sequencer) to defaults.
void resetShared(ParameterStore& store, Origin origin);

// One JP patch (kPatchBytes, bytes 0..15 the name) onto one layer: the
// importer's loadPatch().  Resets that layer's Patch scope first; does NOT
// reset PatchShared (the caller does, once per pass, as the importer).
void applyPatch(ParameterStore& store, const uint8_t* jp, uint8_t layer,
                Origin origin);

// A JP part's LFO1 SYNC (0..22) -> JT lfo1.sync option index (J6 table).
int lfo1SyncIndex(int jpValue);

// A whole program onto the store: the importer's loadPerformance().
//   SINGLE: UPPER -> layer A, LOWER -> layer B (silent until DUAL / SPLIT).
//   DUAL / SPLIT: LOWER -> layer A, UPPER -> layer B.
// LOWER first, UPPER last, PatchShared reset before each, so the FX are
// UPPER's.  Returns the setup to apply (perf.* is Scope::Performance: the
// caller owns it).  'channelA' is the user's layer-A channel, kept; a part
// channel byte of 0 means "the same as layer A" (importer 4a).
Performance::Setup applyProgram(ParameterStore& store, const Program& p,
                                uint8_t channelA, Origin origin);

// ---- JT -> JP (Phase 1b) -----------------------------------------------------

// One layer of a store as the nearest JP-8080 patch (kPatchBytes): starts
// from kInitPatch, so the bytes the JT has no value for stay INIT.  'name'
// fills bytes 0..15 (padded with spaces; nullptr: "INIT PATCH").
void exportPatch(const ParameterStore& store, uint8_t layer, const char* name,
                 uint8_t out[kPatchBytes]);

// A JT lfo1.sync option index -> the JP part LFO1 SYNC value (exact for the
// 13 shared values; 1/32 and 1/16T, which the JP lacks, give 1/16).
int lfo1SyncToJp(int jtIndex);

// A whole performance as the nearest JP program: the inverse of
// applyProgram's layer order (SINGLE: A -> UPPER, B -> LOWER; DUAL / SPLIT:
// A -> LOWER, B -> UPPER), the setup into the performance bytes.  Part
// channel bytes are 0 (both follow the global channel) when A and B share
// one, else the two channels.
void exportProgram(const ParameterStore& store, const Performance::Setup& setup,
                   const char* name, Program& out);

} // namespace JpMap
} // namespace JT
