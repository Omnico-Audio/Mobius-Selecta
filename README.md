# Mobius Selecta

Shown in its interface as **MÖBIUS_SELECTA**. File names, plugin IDs and the repository use the plain spelling "Mobius", because some hosts and file systems mishandle non-ASCII characters.

A drum sequencer whose loop comes back changed. On pass A you hear what you wrote. On pass B the same phrase returns flipped, the way a line drawn along a Möbius strip comes back upside down. Part of the Omnico Audio Selecta family, alongside Pullup Selecta and Nodal Selecta. Accent colour: orchid `#C79BE8`.

## Status

**Phase 0 sketch (0.2).** A single-page browser prototype to hear the idea before the C++ plugin is built. Its engine (`prototype/engine.js`) and tests (`tests/engine_check.mjs`, `tests/reference/events.json`) are the reference the Phase 1 C++ engine must match, event for event.

The plugin itself (VST3 and CLAP for Windows, macOS and Linux, built with JUCE) starts in Phase 1.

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
node tests/engine_check.mjs            # engine checks and golden events
node tests/engine_check.mjs --update   # rewrite the golden events after an intended change
node tools/build_prototype.mjs         # rebuild prototype/index.html from its parts
```

`prototype/index.html` is generated: edit `index.src.html`, `engine.js`, `presets.js`, `app.js` and the genre library in `prototype/library/*.json`, then rebuild.

### Engine rules (shared with the Selecta family)

- Time is whole ticks at 840 per quarter note. Ratchet sub-hits are stored as the parent tick plus an exact fraction of the step; swing is a separate offset.
- Every decision is a pure function of the pattern, settings, seed and position. Chance rolls are keyed by seed, lane, pass and step, so any bar plays the same however playback reaches it.
- Every default flip undoes itself when applied twice.

## Licence

AGPL-3.0-or-later. Every source file carries the SPDX identifier; the full licence text goes in `LICENSE`.
