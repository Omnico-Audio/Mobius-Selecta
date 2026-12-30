#pragma once
// Shared editor parts in the Matrix Pastel look: bracketed buttons that are readable without hovering, action buttons
// that share one list with the right-click menu, the Perform row, the Floor Meter and "Start here".
#include "HostKit.h"
#include "selecta/FirstSession.h"
#include "selecta/FloorMeter.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace selecta::ui
{
inline juce::Colour colour (uint32_t rgb) { return juce::Colour (0xff000000u | rgb); }
juce::Font mono (float height, bool bold = false);

/** Sets every shared component's colours from a Theme. Use one per editor and call setLookAndFeel (nullptr) on close. */
class Look : public juce::LookAndFeel_V4
{
public:
    explicit Look (const Theme&);
    const Theme theme;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool, bool) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool, bool) override;
    void drawLinearSlider (juce::Graphics&, int, int, int, int, float, float, float, juce::Slider::SliderStyle, juce::Slider&) override;
    void drawComboBox (juce::Graphics&, int, int, bool, int, int, int, int, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override { return mono (13); }
    juce::Font getPopupMenuFont() override { return mono (13); }
};

/** Lays children out left to right, wrapping, so labels can be whole words at any window size. */
int flow (std::span<juce::Component* const> items, juce::Rectangle<int> area, int rowHeight = 24, int gap = 6);

/** A visible button for every action in a list. showMenu() offers the same list on right-click. */
class ActionStrip : public juce::Component
{
public:
    explicit ActionStrip (const std::vector<Action>&);
    std::function<void (const std::string& id)> onAction;
    std::function<bool (const std::string& id)> isOn;      // for toggles such as Mute
    void refresh();
    void showMenu (juce::Component& target);
    int heightFor (int width) const;
    void resized() override;
private:
    const std::vector<Action> actions;
    juce::OwnedArray<juce::TextButton> buttons;
};

/** Snapshots, morph, hold, keep, phrase length and when changes land, wired to performanceControls() parameters. */
class PerformRow : public juce::Component, private juce::Timer
{
public:
    PerformRow (juce::AudioProcessorValueTreeState&, host::LearnBridge*);
    ~PerformRow() override;
    std::function<void (int slot)> onStore;                // Store was on and snapshot `slot` (0-7) was clicked
    std::function<bool (int slot)> isFilled;
    void resized() override;
    void paint (juce::Graphics&) override;
    static constexpr int kHeight = 124;
private:
    void timerCallback() override;
    void addLearn (juce::Component&, const juce::String& id, MidiLearn::Mode);
    juce::AudioProcessorValueTreeState& state;
    host::LearnBridge* learn;
    juce::OwnedArray<juce::TextButton> snaps;
    juce::TextButton store { "Store" }, hold { "Hold to change" }, keep { "Keep the change" }, learnB { "MIDI learn" };
    juce::Slider morph;
    juce::ComboBox length, landing, when;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> morphA;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> lengthA, landingA, whenA;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> keepA;
    struct LearnClick;
    juce::OwnedArray<LearnClick> clicks;
    juce::Rectangle<int> captions[4];
};

/** One column per bar of the phrase, the current bar's three readings, and a sentence when something is off. */
class FloorView : public juce::Component
{
public:
    void setBar (int barInPhrase, int barsInPhrase, const FloorReading&);
    void clear() { scores.clear(); repaint(); }
    void paint (juce::Graphics&) override;
private:
    std::vector<int> scores;       // -1 = not heard yet, -2 = beatless
    FloorReading now;
    int bar = 0;
    juce::String advice;
};

/** The "Start here" tab: a few presets in plain view, each one click away. */
class StartHereList : public juce::Component
{
public:
    void set (std::span<const PresetFacts> all, const std::vector<int>& indices);
    std::function<void (int presetIndex)> onPick;
    void resized() override;
private:
    juce::OwnedArray<juce::TextButton> buttons;
};
} // namespace selecta::ui
