// Copyright (c) 2026 Omnico Audio. All rights reserved.
// Renders the editor to a PNG without opening a window, after playing a few bars:
//   ms_editor_snapshot out.png [preset index] [bars] [tab]
#include "../Source/plugin/PluginEditor.h"
int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2) return 1;
    MobiusProcessor p;
    p.setPlayConfigDetails (0, 2, 48000, 512);
    p.prepareToPlay (48000, 512);
    if (argc > 2) p.loadPreset (juce::String (argv[2]).getIntValue());
    const double bars = argc > 3 ? juce::String (argv[3]).getDoubleValue() : 1.5;
    p.setParam ("follow", 0.f);
    p.setParam ("play", 1.f);
    const double bpm = p.apvts.getRawParameterValue ("bpm")->load();
    const int blocks = (int) (bars * 4 * 60.0 / bpm * 48000 / 512);
    juce::AudioBuffer<float> buf (2, 512); juce::MidiBuffer midi;
    float peak = 0; int notes = 0;
    for (int i = 0; i < blocks; ++i)
    {
        p.processBlock (buf, midi);
        peak = std::max (peak, buf.getMagnitude (0, 512));
        notes += midi.getNumEvents();
        if (i % 20 == 0) juce::MessageManager::getInstance()->runDispatchLoopUntil (1);
    }
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    ed->setSize (MobiusView::W, MobiusView::H);
    juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
    if (argc > 4) if (auto* v = dynamic_cast<MobiusView*> (ed->getChildComponent (0))) { v->showTab (juce::String (argv[4]).getIntValue()); juce::MessageManager::getInstance()->runDispatchLoopUntil (100); }
    auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
    juce::File out (juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]));
    out.deleteFile();
    juce::FileOutputStream os (out);
    juce::PNGImageFormat().writeImageToStream (img, os);
    std::cout << "preset " << p.pattern().name << ", peak " << peak << ", midi events " << notes << "\n";
    return 0;
}
