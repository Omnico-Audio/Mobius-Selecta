// Copyright (c) 2026 Omnico Audio. All rights reserved.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include <functional>

namespace MCol
{
const juce::Colour bg { 0xff070807 }, ink { 0xffe8e6da }, ink2 { 0xffbdbbaf }, mute { 0xff6a6b60 }, faint { 0xff1a1b17 },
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

/** The whole interface at its design size (1100 x 760); the editor scales it to the window. */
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
    static constexpr int W = 1100, H = 760;

private:
    juce::RangedAudioParameter* gestureParam = nullptr;   // macro being dragged
    MobiusProcessor& proc;
    MobiusLookAndFeel lnf;
    juce::ComboBox presetBox;
    juce::String msg;
    int tab = 0;            // 0 Möbius, 1 macros, 2 kit
    bool showB = false;

    struct Hot
    {
        juce::Rectangle<float> r;
        std::function<void (const juce::MouseEvent&)> click, drag, dbl;
        juce::String tip;
    };
    std::vector<Hot> hots;
    const Hot* active = nullptr;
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
    struct View { mobius::Kind kind = mobius::Kind::P; int seg = -1; int64_t barOff = 0; int nBars = 1; bool changed = false; };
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
