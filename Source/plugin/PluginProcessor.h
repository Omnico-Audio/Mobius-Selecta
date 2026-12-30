// Copyright (c) 2026 Omnico Audio. All rights reserved.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "MobiusEngine.h"
#include "Kit.h"
#include <array>
#include <atomic>
#include <memory>
#include <vector>

/** Möbius Selecta: a drum sequencer whose loop comes back flipped on every other pass.

    Threads. The message thread owns the editable Pattern. Every change builds an immutable
    Snapshot (pattern + its pass cycles + sound choices) and hands it to the audio thread through
    an atomic pointer; old snapshots are freed on the message thread once the audio thread has
    moved past them. The audio thread never allocates, locks or reads files.

    Time. Pass A/B comes from song position. While the host loops, a backward jump adds the
    distance jumped to an offset, so a looped region plays on as if written out (A B A B ...)
    and a 1-pass loop still reaches pass B. */
class MobiusProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    MobiusProcessor();
    ~MobiusProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }    // some hosts only list instruments with a MIDI input
    bool producesMidi() const override { return true; }   // every hit also goes out as a note (GM drum map)
    double getTailLengthSeconds() const override { return 2.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // ---- shared with the editor (message thread only) ----
    juce::AudioProcessorValueTreeState apvts;
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    static juce::String laneKey (int lane);
    static int midiNoteFor (int lane);

    const std::vector<mobius::Pattern>& presets() const { return presetList; }
    int presetIndex() const { return currentPreset; }
    void loadPreset (int index);
    const mobius::Pattern& pattern() const { return pat; }
    /** The cycles of the pattern now playing (message thread). */
    const mobius::Cycles& cycles() const { return current()->cycles; }

    // edits from the editor; each publishes a new snapshot
    void setStep (int lane, int step, const mobius::Step& s);
    void clearStep (int lane, int step);
    void clearAll();
    void setLaneFlag (int lane, const char* what, bool on);    // rests, rings, gaps
    void setLaneGapLen (int lane, mobius::GapLen g);
    void setLaneBackAt (int lane, int step);
    void setSeed (uint32_t seed);
    void setParam (const juce::String& id, float plainValue); // a host parameter, as a user change
    int sound (int lane) const { return sel[(size_t) lane]; }
    void setSound (int lane, int v);
    bool hasRecordedTexture() const { return ! recL.empty(); }
    bool muted (int lane) const { return (mutes >> lane) & 1; }
    bool soloed (int lane) const { return (solos >> lane) & 1; }
    void toggleMute (int lane) { mutes ^= 1u << lane; publish(); }
    void toggleSolo (int lane) { solos ^= 1u << lane; publish(); }
    void audition (int lane);

    // what the audio thread last played, for display
    double displayTick() const { return uiTick.load(); }
    bool isRunning() const { return uiRunning.load(); }
    bool hostIsDriving() const { return uiHost.load(); }
    double displayBpm() const { return uiBpm.load(); }

private:
    struct Snapshot
    {
        mobius::Pattern p;
        mobius::Cycles cycles;
        std::array<int, mobius::kLanes> sel {};
        std::array<bool, mobius::kLanes> audible {};
        uint64_t gen = 0;
    };
    std::vector<mobius::Pattern> presetList;
    mobius::Pattern pat;
    int currentPreset = 0;
    std::array<int, mobius::kLanes> sel {};
    uint32_t mutes = 0, solos = 0;

    std::atomic<Snapshot*> live { nullptr };
    std::vector<std::unique_ptr<Snapshot>> keep;           // message thread: every snapshot that may still be in use
    std::atomic<uint64_t> audioGen { 0 };
    uint64_t nextGen = 1;
    std::atomic<int64_t> blocks { 0 }; int64_t lastBlocks = -1; int idleTicks = 0;
    const Snapshot* current() const { return keep.back().get(); }
    void publish();
    bool applyParams (mobius::Pattern& p) const;             // copies host parameters into p; true if anything changed
    void timerCallback() override;

    // kit (built in prepareToPlay; the audio thread only reads it)
    std::unique_ptr<mobius::KitBank> kit;
    std::vector<float> recL, recR; double recRate = 48000;
    double sampleRate = 44100;
    std::atomic<int> auditionLane { -1 };

    // sampler
    struct Voice
    {
        bool on = false; const mobius::Sound* snd = nullptr; int sound = 0;
        int64_t pos = 0, dur = 0, chokeAt = -1; int delay = 0, fade = 0, chokeLen = 0; float gain = 0; uint64_t age = 0;
    };
    static constexpr int kVoices = 64, kSpare = 8;
    std::array<Voice, kVoices + kSpare> voices {};
    uint64_t voiceAge = 0;
    void startVoice (int sound, int lane, int sel, int vel, double gate, int delay, const Snapshot& s);
    void renderVoices (juce::AudioBuffer<float>& out, int n);

    // transport
    bool wasHost = false, wasInternal = false;
    double hostExpected = 0, unroll = 0, internalTick = 0;
    int64_t nextTick = 0;
    std::array<mobius::Event, 4096> events {};
    struct MidiPending { int64_t at; int note, vel; bool on; };
    std::array<MidiPending, 256> midiQ {}; int midiN = 0; int64_t clock = 0;
    void queueMidi (int64_t at, int note, int vel, bool on);
    std::atomic<double> uiTick { 0 }, uiBpm { 120 };
    std::atomic<bool> uiRunning { false }, uiHost { false };

    std::atomic<float>* pFollow = nullptr; std::atomic<float>* pPlay = nullptr; std::atomic<float>* pBpm = nullptr; std::atomic<float>* pLevel = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MobiusProcessor)
};
