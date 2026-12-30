#pragma once
// Club Pass: makes a sound cut from a recording hold up next to commercial drums. Extracted from Pullup 1.15's
// "Fit to role" and checked against it sample by sample (tests/reference/clubpass.txt), so moving Pullup onto this
// does not change how its kits sound. Runs once per sound on a background thread; it allocates.
#include "Core.h"
#include <string>

namespace selecta
{
struct Audio
{
    std::vector<std::vector<float>> ch;   // 1 or 2 channels, same length
    double sampleRate = 44100;
    int channels() const { return (int) ch.size(); }
    int frames() const { return ch.empty() ? 0 : (int) ch[0].size(); }
};

/** The analyser's eight sound types. */
enum class SoundKind : int { Kick, Snare, Hat, Rim, Tom, Shaker, Tone, Texture };
SoundKind soundKind (Role r);

struct ClubSettings
{
    bool filter = true;      // the role's filters. Off when the product already has its own strip (Nodal's RoleChain)
    float punch = 0.5f;      // transient shaping, 0..1
    float sub = 0.4f;        // sine under kicks, 0..1. 0 = off
    int key = -1;            // -1 off, 0-11 = C..B minor, 12-23 = C..B major
    bool level = true;       // level by the loudest 30 ms
    float spanDb = 24;       // how far the quiet roles sit under the kick
    bool glue = true;        // 3:1 compression from 8 dB under the peak, then a -1 dBFS ceiling
};

struct ClubReport
{
    double pitchHz = 0, shiftSemitones = 0, subHz = 0, targetDb = 0, peakDb = -100;
    std::string text;        // plain words for the status line
};

/** The whole pass, in Pullup's order: key, filter, sub, punch, level, glue. */
ClubReport clubPass (Audio& a, SoundKind kind, const ClubSettings& s);

/** The layer slot: puts `layer` under `a`, onsets lined up, `gainDb` below it. Do this before clubPass(). */
void addLayer (Audio& a, const Audio& layer, float gainDb = -4.f);

// The stages, for products that need only some of them
int findOnset (const Audio& a);
double detectPitch (const Audio& a, double loHz, double hiHz, double& confidence);
double semitonesToKey (double hz, int key);
std::string keyName (int key);
double loudestWindowDb (const Audio& a, double seconds = 0.030, bool weighted = true);
double levelTargetDb (SoundKind k, double spanDb);
void shapeTransient (Audio& a, SoundKind k, float amount);
} // namespace selecta
