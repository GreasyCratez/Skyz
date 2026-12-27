// skyz_params.h - Skyz's parameter list, the way from parameter values to the engine's settings, and the programs.
// Shared by the plugin (Skyz.cpp) and the tests.
//
// SPDX-License-Identifier: MIT
//
// PARAMETER ORDER IS FROZEN once released (saved projects, the skin and Q-Links depend on it). Only ever append.
#pragma once

#include "sky_engine.h"

namespace skp {

enum P
{
    kLevel,                                                                     // 0: output boost / cut in dB, harmless
    kDecay, kPreDelay, kLow, kHigh, kShimmer, kMix, kVerb, kMod, kFav, kEngage,  // the pedal's face
    kVoice, kHold, kSwell, kDuck, kSync, kLowKeep, kWidth, kTrails, kSave,       // ours
    kBGravity, kBWeather, kBLeak, kBIce, kBRust, kBSwarm, kBClock, kBend,        // BENT
    kNumParams
};

constexpr int kNumSync = 13;
constexpr const char* kSyncName[kNumSync] = { "Off", "1/64", "1/32T", "1/32", "1/16T", "1/32D", "1/16", "1/8T", "1/16D", "1/8", "1/4T", "1/8D", "1/4" };
constexpr double kSyncQuarters[kNumSync] = { 0.0, 0.0625, 1.0 / 12.0, 0.125, 1.0 / 6.0, 0.1875, 0.25, 1.0 / 3.0, 0.375, 0.5, 2.0 / 3.0, 0.75, 1.0 };

struct Range { float lo, hi, def; };
constexpr Range kRange[kNumParams] = {
    { -12, 12, 0 },
    { 0, 100, 45 }, { 0, 100, 10 }, { 0, 100, 70 }, { 0, 100, 65 }, { 0, 100, 0 }, { 0, 100, 45 }, { 0, 2, 0 }, { 0, 2, 1 }, { 0, 1, 0 }, { 0, 1, 1 },
    { 0, 4, 0 }, { 0, 1, 0 }, { 0, 100, 0 }, { 0, 100, 0 }, { 0, 12, 0 }, { 0, 100, 0 }, { 0, 150, 100 }, { 0, 1, 1 }, { 0, 1, 0 },
    { 0, 100, 0 }, { 0, 100, 0 }, { 0, 100, 0 }, { 0, 100, 0 }, { 0, 100, 0 }, { 0, 100, 0 }, { 0, 2, 0 }, { 0, 1, 0 } };

// What FAV remembers: the eight controls on the face, and those of ours that shape the sound.
constexpr int kFavParams[] = { kDecay, kPreDelay, kLow, kHigh, kShimmer, kMix, kVerb, kMod, kVoice, kSwell, kDuck, kSync, kLowKeep, kWidth };
constexpr int kNumFav = (int)(sizeof kFavParams / sizeof kFavParams[0]);
// The favourite it ships with: a huge shimmer
constexpr float kFavFactory[kNumFav] = { 90, 30, 60, 60, 62, 68, sky::kPlate, 2, sky::kAuto, 25, 0, 0, 25, 120 };

inline float keepHz(float v) { return v < 0.5f ? 0.0f : 40.0f * std::pow(10.0f, v * 0.01f); }
inline float syncMs(int sync, double bpm)
{
    double ms = kSyncQuarters[sync] * 60000.0 / (bpm > 20.0 ? bpm : 120.0);
    while (ms > 1000.0) ms *= 0.5;
    return (float)ms;
}

inline sky::Settings settingsOf(const float* v, double bpm)
{
    auto pick = [&](int p) { return (int)(v[p] + 0.5f); };
    auto part = [&](int p) { return v[p] * 0.01f; };
    sky::Settings s;
    s.level = sky::dbGain(v[kLevel]);
    s.rt = sky::decaySec(part(kDecay));
    const int sync = std::min(kNumSync - 1, std::max(0, pick(kSync)));
    s.preMs = sync > 0 ? syncMs(sync, bpm) : sky::preDelayMs(part(kPreDelay));
    s.low = part(kLow); s.high = part(kHigh); s.shimmer = part(kShimmer); s.mix = part(kMix);
    s.verb = pick(kVerb); s.mod = pick(kMod); s.voice = pick(kVoice);
    s.engage = v[kEngage] > 0.5f; s.hold = v[kHold] > 0.5f; s.trails = v[kTrails] > 0.5f;
    s.swell = part(kSwell); s.duck = part(kDuck); s.keepHz = keepHz(v[kLowKeep]); s.width = part(kWidth);
    s.bend = v[kBend] > 0.5f;
    s.gravity = part(kBGravity); s.weather = part(kBWeather); s.leak = part(kBLeak);
    s.ice = part(kBIce); s.rust = part(kBRust); s.swarm = part(kBSwarm); s.clock = pick(kBClock);
    return s;
}

struct KV { int p; float v; };
struct Program { const char* name; KV kv[14]; };            // unused places stay { 0, 0 } = Level 0 dB
constexpr Program kPrograms[] = {
    { "Init", {} },
    { "Climbing Light", { { kVerb, 1 }, { kDecay, 88 }, { kMix, 60 }, { kPreDelay, 40 }, { kLow, 40 }, { kHigh, 50 }, { kShimmer, 58 }, { kMod, 0 } } },
    { "Choir In The Plate", { { kVerb, 0 }, { kDecay, 85 }, { kMix, 55 }, { kPreDelay, 36 }, { kLow, 55 }, { kHigh, 22 }, { kShimmer, 52 }, { kMod, 2 } } },
    { "Under The Pier", { { kVerb, 2 }, { kDecay, 72 }, { kMix, 60 }, { kPreDelay, 30 }, { kLow, 60 }, { kHigh, 78 }, { kShimmer, 55 }, { kMod, 1 } } },
    { "Tailgate Spring", { { kVerb, 2 }, { kDecay, 34 }, { kMix, 55 }, { kPreDelay, 46 }, { kLow, 55 }, { kHigh, 80 }, { kMod, 1 } } },
    { "Pad Cathedral", { { kVerb, 0 }, { kDecay, 93 }, { kMix, 72 }, { kPreDelay, 45 }, { kLow, 55 }, { kHigh, 72 }, { kMod, 1 }, { kSwell, 30 }, { kWidth, 120 } } },
    { "Seasick Attic", { { kVerb, 1 }, { kDecay, 62 }, { kMix, 66 }, { kPreDelay, 25 }, { kLow, 55 }, { kHigh, 75 }, { kMod, 2 } } },
    { "Kitchen Table", { { kVerb, 1 }, { kDecay, 26 }, { kMix, 34 }, { kPreDelay, 5 }, { kLow, 60 }, { kHigh, 60 }, { kMod, 0 } } },
    { "Balcony Seats", { { kVerb, 1 }, { kDecay, 70 }, { kMix, 42 }, { kPreDelay, 22 }, { kLow, 38 }, { kHigh, 62 }, { kMod, 0 } } },
    { "Drum Room", { { kVerb, 1 }, { kDecay, 20 }, { kMix, 38 }, { kPreDelay, 0 }, { kLow, 45 }, { kHigh, 75 }, { kMod, 0 }, { kLowKeep, 40 } } },
    { "Snare Plate", { { kVerb, 0 }, { kDecay, 40 }, { kMix, 42 }, { kPreDelay, 14 }, { kLow, 25 }, { kHigh, 85 }, { kMod, 0 }, { kLowKeep, 65 } } },
    { "808 Safe Space", { { kVerb, 1 }, { kDecay, 58 }, { kMix, 50 }, { kPreDelay, 10 }, { kLow, 50 }, { kHigh, 55 }, { kMod, 1 }, { kLowKeep, 78 }, { kDuck, 40 } } },
    { "Vocal Plate", { { kVerb, 0 }, { kDecay, 52 }, { kMix, 38 }, { kPreDelay, 38 }, { kLow, 35 }, { kHigh, 70 }, { kMod, 1 }, { kLowKeep, 45 }, { kDuck, 30 } } },
    { "Dub Spring", { { kVerb, 2 }, { kDecay, 60 }, { kMix, 58 }, { kSync, 11 }, { kLow, 40 }, { kHigh, 55 }, { kMod, 1 }, { kLowKeep, 50 } } },
    { "Lo-Fi Sky", { { kVerb, 2 }, { kDecay, 66 }, { kMix, 55 }, { kPreDelay, 20 }, { kLow, 25 }, { kHigh, 15 }, { kShimmer, 35 }, { kVoice, 1 }, { kMod, 2 } } },
    { "Slow Sunrise", { { kVerb, 0 }, { kDecay, 86 }, { kMix, 74 }, { kPreDelay, 10 }, { kLow, 50 }, { kHigh, 62 }, { kShimmer, 40 }, { kMod, 1 }, { kSwell, 72 }, { kWidth, 130 } } },
    { "Porch Weather", { { kVerb, 1 }, { kDecay, 46 }, { kMix, 40 }, { kPreDelay, 18 }, { kLow, 48 }, { kHigh, 58 }, { kMod, 1 } } },
    { "Bent: Falling Swallow", { { kBend, 1 }, { kVerb, 0 }, { kDecay, 82 }, { kMix, 62 }, { kBGravity, 70 }, { kMod, 1 } } },
    { "Bent: Storm Front", { { kBend, 1 }, { kVerb, 1 }, { kDecay, 76 }, { kMix, 60 }, { kBWeather, 85 }, { kBSwarm, 30 }, { kBLeak, 25 } } },
    { "Bent: Frost On Rust", { { kBend, 1 }, { kVerb, 2 }, { kDecay, 52 }, { kMix, 52 }, { kBIce, 60 }, { kBRust, 45 } } },
    { "Bent: Night Swarm", { { kBend, 1 }, { kVerb, 0 }, { kDecay, 74 }, { kMix, 60 }, { kBSwarm, 70 }, { kBClock, 2 }, { kBLeak, 30 } } },
};
constexpr int kNumPrograms = (int)(sizeof kPrograms / sizeof kPrograms[0]);

inline void programValues(int i, float* v)
{
    for (int p = 0; p < kNumParams; ++p) v[p] = kRange[p].def;
    for (const KV& x : kPrograms[i].kv) if (x.p != 0 || x.v != 0.0f) v[x.p] = x.v;
}

}  // namespace skp
