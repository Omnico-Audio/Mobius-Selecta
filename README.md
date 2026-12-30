# Mobius Selecta

Shown in its interface as **MÖBIUS_SELECTA**. File names, plugin IDs and the repository use the plain spelling "Mobius", because some hosts and file systems mishandle non-ASCII characters.

A drum sequencer whose loop comes back changed. On pass A you hear what you wrote. On pass B the same phrase returns flipped, the way a line drawn along a Möbius strip comes back upside down. Part of the Omnico Audio Selecta family, alongside Pullup Selecta and Nodal Selecta. Accent colour: orchid `#C79BE8`.

## Status

**Phase 1 plugin (0.4).** VST3 and CLAP for Windows, macOS and Linux, AU for macOS, plus a standalone app, built with JUCE. It plays the 56 presets on a built-in kit, follows your DAW's tempo and transport, sends the pattern out as MIDI, and has the sketch's grid, pass-B view and Möbius lane table. Loading your own recordings comes later.

Downloads: every push to `main` builds all three platforms and replaces the **preview** release on the [Releases page](https://github.com/Omnico-Audio/Mobius-Selecta/releases). `docs/INSTALL.md` (also in each zip) says where the files go.

The Phase 0 browser sketch is still the reference: the C++ engine (`Source/engine/`) must match `prototype/engine.js` event for event, which `tests/EngineGolden.cpp` checks on every build.

## Try the sketch

Download `prototype/index.html` and open it in a browser, then press **[ PLAY ]** or Space. Arrow keys change preset. The 56 presets are grouped into nine families, from breaks and trap to amapiano, dembow and 7/8 rachenitsa; hover the preset line for its notes.

- Click a step to add or remove a hit; drag up or down to set its velocity (Shift for fine); right-click to accent it.
- The hollow row under each lane shows pass B.
- **CYCLE** picks how passes follow each other: same, Möbius (written, then flipped), back-and-forth, upside-back, all four, layer.
- The lane table sets what flips in each lane: velocity, lane (kick becomes hat), rests (hits move into the gaps), back (time mirror), rings (note length) and gaps (the space between hits, mirrored on a ladder of note values).
- **L** anchors a lane so it never flips. The kick is anchored by default.

Edits are kept in your browser between visits.

## Sounds

The sketch plays a synthesised kit, except Texture's first sound (**rec**), which is a recording supplied by Omnico Audio for this project. The original is `assets/samples/texture.wav` (6.4 s, 48 kHz stereo); the sketch uses a compressed copy in `prototype/samples/texture.mp3`. The plugin will fill every lane from your own recordings through the shared recording analyser.

## Development

```
node tests/engine_check.mjs            # sketch engine checks and golden events
node tests/engine_check.mjs --update   # rewrite the golden events after an intended change
node tools/build_prototype.mjs         # rebuild prototype/index.html from its parts
node tools/export_presets.mjs          # rewrite presets/presets.json, which the plugin embeds

cmake -B build -DCMAKE_BUILD_TYPE=Release   # downloads JUCE 9.0.7 and clap-juce-extensions
cmake --build build -j 4
ctest --test-dir build                      # C++ engine against the sketch's golden events
```

Use `-DMS_JUCE_DIR=… -DMS_CLAP_DIR=…` to build against local checkouts, and `-DMS_BUILD_PLUGIN=OFF` to build only the engine and its test. `prototype/index.html` is generated: edit `index.src.html`, `engine.js`, `presets.js`, `app.js` and the genre library in `prototype/library/*.json`, then rebuild.

### Shared modules, and what they must not change

`libs/selecta-core` is an unmodified copy of selecta-core 0.1.0, the library all Selecta plugins share. Don't edit it here. `Source/engine/Performance.*` connects it to the Mobius engine, and `tests/PerformanceTests.cpp` holds the line on every preset:

- With the morph at 0, Phrase Lock off and the guard off, the events are exactly the Mobius engine's.
- Side B of the shared morph is the flip. An anchored lane plays the same whatever the morph does.
- The grid draws what plays, morph included.
- The guard only puts written hits back; it never invents one.

`tests/PluginTests.cpp` drives the whole plugin the way a DAW does.

### Engine rules (shared with the Selecta family)

- Time is whole ticks at 840 per quarter note. Ratchet sub-hits are stored as the parent tick plus an exact fraction of the step; swing is a separate offset.
- Every decision is a pure function of the pattern, settings, seed and position. Chance rolls are keyed by seed, lane, pass and step, so any bar plays the same however playback reaches it.
- Every default flip undoes itself when applied twice.

## Licensing

Mobius Selecta is built on **JUCE**, used under the commercial JUCE licence ([JUCE 9 EULA](https://juce.com/legal/juce-9-licence/)) rather than the AGPLv3, as with the other Selecta plugins. The free Starter tier covers annual revenue or funding up to $20,000; above that, the EULA requires a paid tier (Indie up to $300,000, Pro beyond). The CLAP wrapper (clap-juce-extensions) and the VST3 SDK are MIT-licensed, which allows this.

The source is published on GitHub so CI builds are free, but it is not released under an open-source licence: © Omnico Audio, all rights reserved. The Texture recording in `assets/samples/` is © Omnico Audio too. Copies of 0.1 to 0.3, which were marked AGPL-3.0-or-later, stay under that licence for anyone who already has them; from 0.3.1 the AGPL no longer applies.
