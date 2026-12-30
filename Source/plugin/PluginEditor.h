// Copyright (c) 2026 Omnico Audio. All rights reserved.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "selecta_juce/Controls.h"
#include <optional>
#include <functional>

namespace MCol
{
const juce::Colour bg { 0xff070807 }, ink { 0xffe8e6da }, ink2 { 0xffbdbbaf }, mute { 0xff8c8d80 }, faint { 0xff1a1b17 },
                   beat { 0xff34362e }, track { 0xff171814 }, acc { 0xffc79be8 };   // orchid: Mobius Selecta's accent
inline juce::Colour lane (int i)
{
    static const juce::Colour c[] { juce::Colour (0xfff09a86), juce::Colour (0xffebb487), juce::Colour (0xffd9c27a), juce::Colour (0xffb7c784),
                                    juce::Colour (0xff93d8ca), juce::Colour (0xff93b6dd), juce::Colour (0xffaecda4) };
    return c[juce::jlimit (0, 6, i)];
}
inline juce::Font font (float size, bool bold = false) { return juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), size, bold ? juce::Font::bold : juce::Font::plain)); }
}

class MobiusLookAndFeel : public juce::LookAndFeel_V4
{
public:
    MobiusLookAndFeel();
    void drawComboBox (juce::Graphics&, int w, int h, bool, int, int, int, int, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override { return MCol::font (13.f); }
    juce::Font getPopupMenuFont() override { return MCol::font (13.f); }
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
};

/** The whole interface at its design size (1100 x 820); the editor scales it to the window. */
class MobiusView : public juce::Component, private juce::Timer
{
public:
    explicit MobiusView (MobiusProcessor&);
    ~MobiusView() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void showTab (int t);
    static constexpr int W = 1100, H = 820;

private:
    MobiusProcessor& proc;
    MobiusLookAndFeel lnf;
    juce::ComboBox presetBox;
    juce::String msg;
    enum Tab { tMobius, tPerform, tMacros, tKit, tOutput, tStart, tCount };
    int tab = tMobius;
    bool showB = false;

    struct Hot
    {
        juce::Rectangle<float> r;
        std::function<void (const juce::MouseEvent&)> click, drag, dbl;
        juce::String tip;
    };
    std::vector<Hot> hots;
    std::optional<Hot> active;              // a copy: painting rebuilds `hots` while the mouse is down
    juce::String hoverTip;
    void hot (juce::Rectangle<float> r, juce::String tip, std::function<void (const juce::MouseEvent&)> click,
              std::function<void (const juce::MouseEvent&)> drag = {}, std::function<void (const juce::MouseEvent&)> dbl = {});
    const Hot* hotAt (juce::Point<float> p) const;

    // grid geometry and editing
    juce::Rectangle<float> gridArea, nameArea;
    static constexpr float laneH = 34, ghostH = 16;
    struct Drag { int lane = -1, step = -1; float y0 = 0; double v0 = 100; bool moved = false, existed = false; } drag;
    int laneAt (float y) const;
    int stepAt (int lane, float x) const;

    // what each lane shows: pass A, or the pass it is playing
    struct View { mobius::Kind kind = mobius::Kind::P; int seg = -1; int64_t barOff = 0; int nBars = 1; bool changed = false, guarded = false; float morph = 0; };
    std::array<View, mobius::kLanes> views {};
    std::array<double, mobius::kLanes> flashAt {};
    View viewFor (int lane, int64_t T) const;
    void updateViews();

    void paintTop (juce::Graphics&);
    void paintGrid (juce::Graphics&);
    void paintLane (juce::Graphics&, int lane, juce::Rectangle<float> track, juce::Rectangle<float> ghost);
    void paintMobiusTab (juce::Graphics&, juce::Rectangle<float>);
    void paintMacrosTab (juce::Graphics&, juce::Rectangle<float>);
    void paintKitTab (juce::Graphics&, juce::Rectangle<float>);
    void paintOutputTab (juce::Graphics&, juce::Rectangle<float>);
    /** Text you drag up or down. `set` gets the new plain value; one drag is one undo. */
    void number (juce::Graphics&, juce::Rectangle<float>, const juce::String& text, const juce::String& tip, double value, double lo, double hi, double perPixel, std::function<void (double)> set, double reset);
    void paramNumber (juce::Graphics&, juce::Rectangle<float>, const juce::String& id, const juce::String& text, const juce::String& tip, double perPixel);

    // shared parts (libs/selecta-core)
    selecta::ui::Look look { selecta::themeFor ("Mobius") };
    juce::TextButton undoB { "Undo" }, redoB { "Redo" };
    selecta::host::DragOutButton dragPhrase { "Drag MIDI: phrase" }, dragPlayed { "Drag MIDI: last 8 bars" };
    std::unique_ptr<selecta::ui::ActionStrip> stepStrip, laneStrip;
    selecta::ui::PerformRow perform;
    selecta::ui::FloorView floor;
    selecta::ui::StartHereList startList;
    int selLane = 0, selStep = -1;
    uint32_t floorSeen = 0;
    void select (int lane, int step);
    void stepAction (const std::string& id);
    void laneAction (const std::string& id);
    void refreshShared();
    float chip (juce::Graphics&, float x, float y, const juce::String& label, bool on, const juce::String& tip, std::function<void()> fn, bool enabled = true);
    void rebuildPresetBox();
    void say (const juce::String& s) { msg = s; repaint(); }
    juce::String explainLane (int lane) const;
    void timerCallback() override;
};

class MobiusEditor : public juce::AudioProcessorEditor
{
public:
    explicit MobiusEditor (MobiusProcessor&);
    void resized() override;
    void paint (juce::Graphics& g) override { g.fillAll (MCol::bg); }
private:
    MobiusView view;
    juce::ComponentBoundsConstrainer constrainer;
};
