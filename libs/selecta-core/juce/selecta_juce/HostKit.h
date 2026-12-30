#pragma once
// The JUCE half of Host Kit: buses, automatable parameters, MIDI out, MIDI learn, MIDI drag-out and saved state.
#include "selecta/HostKit.h"
#include "selecta/MidiClip.h"
#include "selecta/Perform.h"
#include "selecta/SelectaOut.h"
#include <juce_audio_processors/juce_audio_processors.h>

namespace selecta::host
{
// ---- Outputs ---------------------------------------------------------------------------------------------------
/** Main plus stereo outputs 2..8, which start off, so nothing changes until the DAW turns them on. */
template <typename Props> Props makeBuses (Props b, int outputs = kOutputs)   // call as host::makeBuses (BusesProperties())
{
    b = b.withOutput ("Main", juce::AudioChannelSet::stereo(), true);
    for (int o = 2; o <= outputs; ++o) b = b.withOutput ("Out " + juce::String (o), juce::AudioChannelSet::stereo(), false);
    return b;
}
bool isLayoutOk (const juce::AudioProcessor::BusesLayout&);
/** Bit n = output n is on. For OutputMap::outputFor. */
uint32_t enabledOutputs (const juce::AudioProcessor&);

// ---- Automation ------------------------------------------------------------------------------------------------
/** Adds controls to a parameter layout. IDs come from the spec, so keep them the same between versions. */
void addControls (juce::AudioProcessorValueTreeState::ParameterLayout&, const std::vector<ControlSpec>&, int versionHint = 1);

// ---- MIDI out --------------------------------------------------------------------------------------------------
/** Runs SelectaOut into a MidiBuffer. Audio thread. */
void writeMidi (SelectaOut&, std::span<const LaneHit>, int numSamples, juce::MidiBuffer&);
void releaseMidi (SelectaOut&, int offset, juce::MidiBuffer&);

// ---- MIDI learn ------------------------------------------------------------------------------------------------
/** Connects MidiLearn to parameters. Controllers are read on the audio thread; the DAW is told on the message thread
    (within about 16 ms), because telling a host about a change is not safe from the audio thread. */
class LearnBridge : private juce::Timer
{
public:
    LearnBridge (juce::AudioProcessorValueTreeState&, const juce::StringArray& parameterIDs);
    ~LearnBridge() override { stopTimer(); }
    /** Audio thread. Removes the messages it used, so a learned pad doesn't also play a sound. */
    void process (juce::MidiBuffer&);
    /** Message thread. The next knob, fader or pad moved is bound to this control. */
    void learn (const juce::String& parameterID, MidiLearn::Mode);
    void forget (const juce::String& parameterID);
    void cancel();
    /** The control waiting for a controller, or empty. */
    juce::String learning() const;
    juce::ValueTree toState() const;
    void fromState (const juce::ValueTree&);
    std::function<void()> onChange; // message thread: a binding was made or removed
private:
    void timerCallback() override;
    int indexOf (const juce::String& id) const { return ids.indexOf (id); }
    juce::StringArray ids;
    std::vector<juce::RangedAudioParameter*> params;
    std::vector<std::atomic<float>> waiting;       // value on its way to the host, NaN = none
    MidiLearn map;
    mutable juce::SpinLock lock;                   // held for a few instructions; the audio thread only tries it
    juce::MidiBuffer kept;
    int lastCount = 0; bool lastLearning = false;
};

// ---- MIDI drag-out ---------------------------------------------------------------------------------------------
/** Writes a clip to a temporary .mid file and returns it (an invalid File if the disk refused). */
juce::File writeClipFile (const std::vector<uint8_t>& midi, const juce::String& name, const juce::String& folder);

/** Drag it onto a DAW track to drop a file; click it to do something else, such as save. */
class DragOutButton : public juce::TextButton
{
public:
    using juce::TextButton::TextButton;
    std::function<juce::File()> makeFile;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
private:
    bool dragging = false;
};

// ---- Saved with the project ------------------------------------------------------------------------------------
juce::ValueTree toState (const SelectaOut&, const OutputMap&, const MuteGroups&, int lanes);
void fromState (const juce::ValueTree&, SelectaOut&, OutputMap&, MuteGroups&, int lanes);
juce::ValueTree toState (const ControlLane&);
void fromState (const juce::ValueTree&, ControlLane&);
} // namespace selecta::host
