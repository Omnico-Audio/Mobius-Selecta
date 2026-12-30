# selecta-core

The engines the Selecta plugins share, built once. `Source/selecta` is plain C++20 with no JUCE. `juce/selecta_juce` is the thin JUCE half (buses, parameters, MIDI learn, drag-out, controls). `example` is a small plugin that uses everything.

| Module | Files | What it does |
|---|---|---|
| Phrase Lock | `PhraseLock.h` | One 8/16/32-bar phrase that every lane, cycle and flip returns to. Drift is opt-in per lane. Also "change at the next bar or phrase" and the realignment countdown. |
| Host Kit | `HostKit`, `MidiClip`, `selecta_juce/HostKit` | 8 stereo outputs, kick/duck output, MIDI drag-out, print the last bars played, automatable controls, CLAP and AU build helpers |
| Selecta Out | `SelectaOut` | Note, channel and velocity per lane; General MIDI, TR-8S and Digitakt profiles; internal sounds on or off |
| Perform layer | `Perform` | 8 snapshots, A/B morph, hold-to-change and keep, mute groups, recordable control, MIDI learn |
| First ten minutes | `FirstSession`, `selecta_juce/Controls` | Undo, visible buttons for right-click actions, plain labels, readable colours, "Start here" |
| Club Pass | `ClubPass` | Key tuning, role filters, sub, punch, loudness levelling, glue, layer slot |
| Floor Meter | `FloorMeter` | Syncopation, beat clarity and hat density per bar, and an optional guard |
| Live state | `LiveState.h` | Hands edits to the audio thread without a lock |

## Build

```
cmake -S . -B build && cmake --build build && ctest --test-dir build          # engines and their tests
cmake -S . -B build -DSELECTA_BUILD_DEMO=ON                                   # plus the demo plugin (downloads JUCE 9.0.7)
cmake -S . -B build -DSELECTA_FAMILY_DIR=<folder with the product repos>      # plus the tests on the real product engines
```

## Use it in a plugin

```cmake
add_subdirectory(selecta-core)            # a submodule or FetchContent, pinned to a tag
selecta_formats(formats)                  # VST3, Standalone, and AU on macOS
juce_add_plugin(NodalSelecta ... FORMATS ${formats})
selecta_add_juce_layer(NodalSelecta)
selecta_add_clap(NodalSelecta "com.omnicoaudio.nodalselecta.v1-0")
```

`demo::Processor::processBlock` in `example/Demo.cpp` shows the order. `integration/Adapters.h` has the conversion from each product's events to `selecta::Hit`, written against the real engines.

### Phrase Lock in one step

An engine keeps rendering ranges as it does now; Phrase Lock says which range.

```cpp
lock.segments<int64_t> (blockStart, blockEnd, laneCycleTicks, laneMayDrift, [&] (const auto& s)
{
    // render the lane from s.localStart to s.localEnd, and place each hit at s.songStart + (t - s.localStart)
});
```

- **Polly:** Cut is its `truncate`, Cadence is its `cadence`. Use the `double` version for tempo-ratio lanes. One difference: when a loop is longer than the phrase, Cadence behaves like Cut, because otherwise the start of the loop would never be heard.
- **Mobius:** the cycle is `LaneCycle::period`. With Cut, all lanes can share one `renderInto` call; with Cadence, call it per lane (see `FamilyTests.cpp`).
- **Nodal:** use `QueuedChange` for "mutate at the next phrase". Its bars don't loop, so there is nothing to realign.
- A locked lane whose chance rolls depend on position repeats the same rolls every phrase. `phraseSeed()` gives each phrase its own if you want variety.

## Before each product adopts it

- **Pullup** already has its own outputs, pad automation, MIDI drag-out and Fit to role. Club Pass gives the same audio, and the pad parameter IDs are the same. What it gains is Live state (its README lists the dropped-hit problem), undo, Perform, the duck output and Phrase Lock. Song mode moves the pattern start, so set `PhraseLock::origin` to it.
- **Nodal and Mobius** send different notes today: tom 47 and 45, shaker 82 and 70, texture 49 and 75. `applyDevice(GeneralMidi)` would change what existing projects send. Set the routes to the current notes for old projects and offer the profiles as a choice.
- **Polly** needs its C++ engine first.

## What the Floor Meter's limits mean

They are set so that all 87 bars of Pullup's 83 presets pass. A first, theory-led guess flagged UK drill, dembow, footwork and UK funky, so the limits come from the presets. "Off the floor" means "unlike all of those", not "bad". It is loose on purpose: with hits scattered at random over the 16ths it flags about half the bars.

"Start here" is a rule of thumb over the same readings. Check its picks by ear, and pass your own list to `StartHereList::set` if you prefer.

## Threads

Audio thread: `PhraseLock`, `QueuedChange`, `SelectaOut::process`, `DuckSource`, `MorphPlan::plays`, `KickGate`, `HoldControl`, `MuteGroups`, `ControlLane`, `MidiLearn::handle`, `measureFloor`, `guardFloor` (with room reserved), `MidiCapture::push`, `LiveState::acquire`. Everything else belongs on the message thread or a background thread. Learned controllers reach the DAW's parameter within about 16 ms.

## Licence

None chosen yet. Pullup is under the JUCE commercial licence with all rights reserved and Mobius is AGPL-3.0, so decide what this code carries before publishing it or adding it to Mobius.

## Re-recording the references

- `tests/reference/clubpass.txt`: Pullup 1.16's own Fit to role on the sounds in `Signals.h`, from `integration/RecordClubPass.cpp`.
- `tests/reference/polly_resets.txt`: `node integration/record_polly_resets.cjs <polly>/prototype/src/engine.js`.
