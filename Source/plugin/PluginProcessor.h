// Copyright (c) 2026 Omnico Audio. All rights reserved.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "Performance.h"
#include "Kit.h"
#include "selecta/ClubPass.h"
#include "selecta/FirstSession.h"
#include "selecta/LiveState.h"
#include "selecta/MidiClip.h"
#include "selecta_juce/HostKit.h"
#include <array>
#include <atomic>
#include <memory>
#include <vector>

/** Möbius Selecta: a drum sequencer whose loop comes back flipped on every other pass.

    Threads. The message thread owns the editable Pattern. Every change builds an immutable Model
    (the pattern with its pass cycles worked out, the eight snapshots and the kit) and hands it to
    the audio thread through selecta::LiveState. The audio thread never allocates, waits or reads files.

    The shared modules (libs/selecta-core) sit around the Mobius engine, not inside it: see Performance.h.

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
    /** What is on show: the working pattern, or the snapshot that is playing. */
    const mobius::Prepared& shown() const;
    const mobius::Pattern& pattern() const { return shown().p; }
    const mobius::Cycles& cycles() const { return shown().cycles; }

    // edits from the editor; each publishes a new snapshot
    void setStep (int lane, int step, const mobius::Step& s);
    void clearStep (int lane, int step);
    void clearLane (int lane);
    void clearAll();
    void setLaneFlag (int lane, const char* what, bool on);    // rests, rings, gaps
    void setLaneGapLen (int lane, mobius::GapLen g);
    void setLaneBackAt (int lane, int step);
    void setSeed (uint32_t seed);
    void setParam (const juce::String& id, float plainValue); // a host parameter, as a user change
    /** The same, as an edit that Undo can take back. */
    void editParam (const juce::String& id, float plainValue, const juce::String& what);
    float param (const juce::String& id) const { return apvts.getRawParameterValue (id)->load(); }
    int sound (int lane) const { return shown().sel[(size_t) lane]; }
    void setSound (int lane, int v);
    bool hasRecordedTexture() const { return ! recL.empty(); }
    static juce::String mixKey (int lane, const char* what) { return "mix" + juce::String (lane + 1) + "_" + what; }
    bool muted (int lane) const { const int s = playingSnapshot(); return s >= 0 ? ((slots[(size_t) s]->mutes >> lane) & 1u) != 0 : param (mixKey (lane, "mute")) > 0.5f; }
    bool soloed (int lane) const { return (solos >> lane) & 1; }
    void toggleMute (int lane) { adoptPlaying(); setParam (mixKey (lane, "mute"), muted (lane) ? 0.f : 1.f); }
    void toggleSolo (int lane) { solos ^= 1u << lane; publish(); }
    void audition (int lane);

    // undo: every edit, preset load and stored snapshot
    bool canUndo() const { return history->canUndo(); }
    bool canRedo() const { return history->canRedo(); }
    juce::String undoText() const { return juce::String::fromUTF8 (history->undoText().c_str()); }
    juce::String redoText() const { return juce::String::fromUTF8 (history->redoText().c_str()); }
    void undo() { restore (*history->undo()); }
    void redo() { restore (*history->redo()); }
    void beginGesture() { gesture = "g" + juce::String (++gestureCount); }   // edits until endGesture() undo as one
    void endGesture() { gesture = {}; }

    // snapshots
    void storeSnapshot (int slot);
    bool snapshotFilled (int i) const { return slots[(size_t) i] != nullptr; }
    int playingSnapshot() const { const int s = uiSlot.load(); return s >= 0 && slots[(size_t) s] && param ("snapshot") > 0.5f ? s : -1; }

    // MIDI and outputs. Changes go through setRouting().
    struct Routing { std::array<selecta::LaneRoute, selecta::kMaxLanes> routes {}; selecta::OutputMap outs; selecta::DuckSettings::Signal duck = selecta::DuckSettings::Signal::Key; };
    static Routing defaultRouting();                       // the notes Mobius has always sent
    const Routing& routing() const { return route; }
    void setRouting (const Routing&);

    // Club Pass over the built-in kit, off unless asked for
    struct Club { bool on = false; float punch = 0.5f, sub = 0.f; int key = -1; bool operator== (const Club&) const = default; };
    const Club& club() const { return clubSet; }
    void setClub (const Club&);
    bool kitIsBuilding() const { return kitDirty || kitJobs.getNumJobs() > 0; }

    /** A MIDI file of one phrase as it plays now, or of the last 8 bars really played. */
    juce::File makeClip (bool asPlayed);
    std::unique_ptr<selecta::host::LearnBridge> learn;

    // what the audio thread last played, for display
    double displayTick() const { return uiTick.load(); }
    /** Where this lane is in its own cycle, with Phrase Lock applied. */
    int64_t displayLaneTick (int lane) const;
    float displayMorph() const { return uiMorph.load(); }
    int barInPhrase() const { return uiBar.load(); }
    int barsInPhrase() const { return uiBars.load(); }
    uint32_t floorSerial() const { return floorCount.load(); }
    selecta::GuardResult floorResult() const { const juce::SpinLock::ScopedLockType l (floorLock); return floorNow; }
    bool isRunning() const { return uiRunning.load(); }
    bool hostIsDriving() const { return uiHost.load(); }
    double displayBpm() const { return uiBpm.load(); }

private:
    using Kit = std::shared_ptr<const mobius::KitBank>;
    using Slot = std::shared_ptr<const mobius::Prepared>;
    using Slots = std::array<Slot, 8>;
    struct Model { Slot work; Slots slots; uint32_t solos = 0; Kit kit; uint64_t kitGen = 0, serial = 0; };
    struct EditState { mobius::Pattern p; std::array<int, mobius::kLanes> sel {}; uint32_t solos = 0; int preset = 0; float bpm = 120; Slots slots; };

    std::vector<mobius::Pattern> presetList;
    mobius::Pattern pat;
    int currentPreset = 0;
    std::array<int, mobius::kLanes> sel {};
    uint32_t solos = 0;
    Slot work; Slots slots;                                // message thread's own hold on what audio plays
    selecta::LiveState<Model> live;
    std::unique_ptr<selecta::UndoHistory<EditState>> history;
    juce::String gesture; int gestureCount = 0;
    EditState editState() const;
    void commit (const juce::String& what);
    void restore (const EditState&);
    void pushMobiusParams (const mobius::MobiusSet&);
    void adoptPlaying();                                   // an edit while a snapshot plays works on a copy of it
    void publish();                                        // rebuild the working pattern and hand it over
    void hand();                                           // hand over without rebuilding
    bool applyParams (mobius::Pattern& p) const;             // copies host parameters into p; true if anything changed
    void timerCallback() override;

    // kit: built in prepareToPlay, and on a background thread when Club Pass changes. Voices point into it,
    // so an old kit is kept until the audio thread says nothing older is sounding.
    Kit kit; uint64_t kitGen = 0;
    std::vector<std::pair<uint64_t, Kit>> oldKits;
    std::atomic<uint64_t> oldestKit { 0 };
    Club clubSet; bool kitDirty = false; int kitWait = 0;
    juce::SpinLock kitLock; Kit builtKit; double builtRate = 0; Club builtFor;
    Kit buildKit (double rate, const Club&) const;
    void installKit (Kit);
    std::vector<float> recL, recR; double recRate = 48000;
    double sampleRate = 44100;
    std::atomic<int> auditionLane { -1 };

    // sampler
    struct Voice
    {
        bool on = false; const mobius::Sound* snd = nullptr; int sound = 0;
        double step = 1; uint64_t kitGen = 0;                    // source samples per output sample
        int64_t pos = 0, dur = 0, chokeAt = -1; int delay = 0, fade = 0, chokeLen = 0; float gain = 0; uint64_t age = 0;
    };
    static constexpr int kVoices = 64, kSpare = 8;
    std::array<Voice, kVoices + kSpare> voices {};
    uint64_t voiceAge = 0;
    void startVoice (int sound, int lane, int sel, int vel, double gate, int delay, const Model& m);
    void renderVoices (juce::AudioBuffer<float>& out, int n, float master);
    struct MixPar { std::atomic<float>* tune; std::atomic<float>* level; std::atomic<float>* pan; std::atomic<float>* mute; };
    std::array<MixPar, mobius::kLanes> mix {};
    std::array<std::array<float, 2>, mobius::kLanes> lastGain {}; bool gainsSet = false;
    std::array<float, 2> gainOf (int sound) const;

    // transport
    bool wasHost = false, wasInternal = false;
    double hostExpected = 0, unroll = 0, internalTick = 0;
    int64_t nextTick = 0;
    std::array<mobius::Event, 4096> events {}, barEvents {};
    int64_t clock = 0;
    struct Waiting { int64_t at; int sound; float vel; double seconds; };   // MIDI due in a later block (swing and repeats land late)
    std::array<Waiting, 512> waiting {}; int numWaiting = 0;
    std::array<int64_t, 128> kickWaiting {}; std::array<float, 128> kickVel {}; int numKicks = 0;

    // shared engines, audio thread
    selecta::PhraseLock lock;
    selecta::SelectaOut midiOut;
    selecta::DuckSource duck;
    selecta::HoldControl hold;
    selecta::KickGate kickGate;
    selecta::QueuedChange<int> slotChange;
    int slot = 0, askedSlot = 0;                            // 0 = the working pattern, 1-8 = snapshots
    selecta::MidiCapture capture;
    selecta::OutputMap outs;
    std::vector<selecta::LaneHit> due;
    std::vector<selecta::Hit> barHits, writtenHits;
    int64_t judgedBar = INT64_MIN; const mobius::Prepared* judged = nullptr; uint64_t judgedSerial = 0, nextSerial = 1; float judgedMorph = -1; uint8_t putBack = 0;
    void judgeBar (const mobius::Prepared&, int64_t bar, const mobius::PlaySettings&, uint32_t audible);
    void playRange (const Model&, const mobius::Prepared&, int64_t t0, int64_t t1, double startTick, double ticksPerSample, uint32_t audible);
    uint32_t audibleLanes (const Model&, const mobius::Prepared&) const;
    static int phraseBars (int choice) { constexpr int b[] { 0, 8, 16, 32 }; return b[juce::jlimit (0, 3, choice)]; }
    selecta::PhraseLock lockFor (int64_t barTicks) const;

    Routing route; selecta::LiveState<Routing> liveRoute;
    std::atomic<int> uiSlot { -1 }, uiBar { 0 }, uiBars { 16 };
    std::atomic<int64_t> uiBarTicks { 0 };                  // the host's bar while it drives, 0 = the pattern's own
    std::atomic<float> uiMorph { 0 };
    std::atomic<uint32_t> floorCount { 0 };
    mutable juce::SpinLock floorLock; selecta::GuardResult floorNow;
    std::array<std::atomic<float>*, 10> perf {};
    enum { kMorph, kHold, kLatch, kSnap, kChangeAt, kLength, kLanding, kMidi, kInternal, kGuard };
    float raw (int i) const { return perf[(size_t) i]->load(); }
    std::atomic<double> uiTick { 0 }, uiBpm { 120 };
    std::atomic<bool> uiRunning { false }, uiHost { false };

    std::atomic<float>* pFollow = nullptr; std::atomic<float>* pPlay = nullptr; std::atomic<float>* pBpm = nullptr; std::atomic<float>* pLevel = nullptr;

    juce::ThreadPool kitJobs { 1 };                          // last, so it stops before anything it uses goes

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MobiusProcessor)
};
