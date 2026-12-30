#pragma once
// A small seven-lane drum machine that uses every shared module. It is a wiring example, not a product:
// read processBlock() to see the order things happen in.
#include "selecta/FloorMeter.h"
#include "selecta/LiveState.h"
#include "selecta/PhraseLock.h"
#include "selecta_juce/Controls.h"
#include "selecta_juce/HostKit.h"

namespace demo
{
using namespace selecta;
constexpr int kLanes = 7, kPatterns = 4;
inline constexpr std::array<Role, kLanes> kRoles { Role::Kick, Role::Snare, Role::ClosedHat, Role::Rim, Role::Tom, Role::Shaker, Role::Texture };

/** What the editor changes. Published whole to the audio thread, so an edit never costs a hit. */
struct Model
{
    std::array<int64_t, kLanes> cycle {};                        // each lane's loop length in ticks
    std::array<std::vector<Hit>, kPatterns> patterns;            // hits inside one cycle of their lane
    struct Snapshot { bool filled = false; float morph = 0; uint32_t mutedLanes = 0; std::array<float, kLanes> level {}; };
    std::array<Snapshot, 8> snapshots {};
    // Worked out by prepare():
    std::array<MorphPlan, kPatterns> morphs;                     // pattern i against the next one
    void prepare();
};
Model factoryModel();

class Processor : public juce::AudioProcessor
{
public:
    Processor();
    const juce::String getName() const override { return "Selecta Core Demo"; }
    void prepareToPlay (double sampleRate, int maxBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override { return host::isLayoutOk (l); }
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    double getTailLengthSeconds() const override { return 0.5; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // Message thread
    void edit (const juce::String& what, const std::function<void (Model&)>&, const juce::String& gesture = {});
    void undo() { adopt (history.undo()); }
    void redo() { adopt (history.redo()); }
    const Model& model() const { return *history.now(); }
    UndoHistory<Model> history { factoryModel() };
    void storeSnapshot (int slot);
    /** The groove as it plays over one phrase, or the last bars that really played. */
    juce::File makeClip (bool asPlayed);
    std::vector<Hit> renderPhrase (int bars) const;

    /** Routing the editor may change while audio runs. */
    struct Routing { std::array<LaneRoute, kMaxLanes> routes {}; OutputMap outs; MuteGroups groups; };
    void setRouting (const Routing&);
    Routing routing;

    juce::AudioProcessorValueTreeState params;
    std::unique_ptr<host::LearnBridge> learn;
    MidiCapture capture;
    std::atomic<int> heardBar { -1 }, heardBars { 16 };          // for the editor's floor meter
    std::atomic<uint32_t> heardSerial { 0 };
    FloorReading lastReading() const { const juce::SpinLock::ScopedLockType l (readingLock); return reading; }

private:
    struct Voice { int lane = -1; int64_t age = 0; double phase = 0; float gain = 0, noiseState = 0; int delay = 0; };
    void adopt (std::shared_ptr<const Model>);
    void playRange (const Model&, int64_t t0, int64_t t1, double startTick, double samplesPerTick, int numSamples, double bpm);
    void renderVoices (juce::AudioBuffer<float>&, int numSamples, uint32_t outputs);
    void finishBar (int64_t nextTick);
    float raw (const char* id) const { return params.getRawParameterValue (id)->load(); }

    LiveState<Model> live;
    LiveState<Routing> liveRouting;
    // audio thread
    double sr = 44100, expectedTick = -1;
    bool wasPlaying = false;
    PhraseLock lock;
    SelectaOut midiOut;
    DuckSource duck;
    HoldControl holdCtl;
    KickGate kickGate;
    QueuedChange<int> patternChange, snapshotChange;
    int pattern = 0, askedPattern = 0, snapshot = 0, askedSnapshot = 0;
    OutputMap outs; MuteGroups groups; const Routing* seenRouting = nullptr;
    std::vector<LaneHit> hits;
    std::vector<Hit> barHits;
    std::array<Voice, 32> voices;
    int nextVoice = 0;
    uint32_t noise = 0x1234567;
    int64_t currentBar = 0;
    std::array<std::array<std::atomic<float>*, 4>, kLanes> lanePar {}; // tune, level, pan, mute
    std::vector<float> duckBuf;
    mutable juce::SpinLock readingLock;
    FloorReading reading;
};

class Editor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit Editor (Processor&);
    ~Editor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
private:
    void timerCallback() override;
    void laneAction (const std::string& id);
    juce::Rectangle<int> laneRow (int lane) const;
    Processor& proc;
    ui::Look look { themeFor ("Pullup") };
    juce::TooltipWindow tips { this, 500 };
    juce::TextButton undoB { "Undo" }, redoB { "Redo" };
    host::DragOutButton dragPhrase { "Drag MIDI: this phrase" }, dragPlayed { "Drag MIDI: last 8 bars played" };
    juce::ComboBox device, patternBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> patternA;
    ui::PerformRow perform;
    ui::ActionStrip lanes { laneActions() };
    ui::FloorView floor;
    juce::String status;
    int selected = 0;
    uint32_t seen = 0;
};
} // namespace demo
