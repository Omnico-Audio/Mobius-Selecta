// Copyright (c) 2026 Omnico Audio. All rights reserved.
#pragma once
// The placeholder kit: six synthesised sounds per lane (ported from prototype/app.js), with
// Texture's first sound replaced by the recorded texture sample when one is supplied.
// Plain C++20, no JUCE. Built off the audio thread; the audio thread only reads it.

#include "MobiusEngine.h"
#include <array>
#include <vector>

namespace mobius
{
struct Sound
{
    std::vector<float> l, r;            // r empty = mono
    double sampleRate = 44100;
    bool recorded = false;
    double seconds() const { return l.size() / sampleRate; }
};
constexpr int kSoundsPerLane = 6;
using KitBank = std::array<std::array<Sound, kSoundsPerLane>, kLanes>;

/** All 42 synth sounds at this sample rate. */
KitBank makeSynthKit (double sampleRate);
/** Texture s1 becomes this recording (resampled to the kit's rate, peak at -12 dBFS, leading
    silence trimmed); the synth textures move to s2-s6. `r` may be null for mono. */
void setRecordedTexture (KitBank& kit, const float* l, const float* r, int numSamples, double sourceRate);
} // namespace mobius
