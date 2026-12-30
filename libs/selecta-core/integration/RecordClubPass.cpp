// Records what Pullup 1.16's own Fit to role does to the test sounds -> tests/reference/clubpass.txt
// Built against Pullup's plugin code; only needed again if Pullup changes the pass on purpose.
#include "PluginProcessor.h"
#include "../tests/Signals.h"
#include <cstdio>
int main()
{
    using T = chopper::SoundType;
    static const T types[] { T::LowHit, T::MidHit, T::HighHit, T::Click, T::TonalHit, T::Shaker, T::Tone, T::Texture };
    for (auto& c : signals::cases())
    {
        auto s = signals::make (c.kind, c.sr, c.channels);
        juce::AudioBuffer<float> b (c.channels, (int) s[0].size());
        for (int ch = 0; ch < c.channels; ++ch) b.copyFrom (ch, 0, s[(size_t) ch].data(), (int) s[0].size());
        PullupSelectaProcessor::fitToRole (b, c.sr, types[c.kind], c.span, c.punch, c.sub);
        std::printf ("%d %d", c.kind, b.getNumSamples());
        for (int ch = 0; ch < c.channels; ++ch) for (int i = 0; i < b.getNumSamples(); i += signals::kEvery) std::printf (" %.7g", b.getSample (ch, i));
        std::printf ("\n");
    }
}
