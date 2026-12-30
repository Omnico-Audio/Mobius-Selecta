# Changelog

## 0.4.0

The shared Selecta modules (selecta-core 0.1.0, in `libs/selecta-core`) are in. They sit around the Mobius engine, not inside it, and every one starts neutral: all 56 presets render the same audio as 0.3, sample for sample, until you switch something on. It installs as **Mobius Selecta 0.4**, next to 0.3.

**New, in Mobius's own terms**

- **Flip now.** Hold it and every lane that isn't anchored plays its flip straight away; let go and the loop returns on the next bar. "Keep it flipped" holds it.
- **Morph into the flip.** The shared A-to-B morph runs from the loop as written to its flip, hit by hit, quiet hits first. Anchored lanes never move. The grid draws what the morph is playing, with the same marks as pass B.
- **Snapshots.** Eight, each holding a pattern with its flips, sounds and mutes. They change on the next beat, bar or phrase, and a DAW can automate them.
- **Drag MIDI out,** with the flips written out: one phrase as it plays now, or the last 8 bars you heard.
- **Undo and redo** for every edit to the grid, flips, sounds, seed, presets and snapshots.
- **Eight outputs,** with level, pan, tune and mute per sound, and a kick key output for sidechains that works with the kick muted.
- **MIDI out** has a note, channel and on/off per sound, with profiles for General MIDI, TR-8S and Digitakt. The notes Mobius has always sent are the default. MIDI learn for the macros, morph, flip now and lane mutes.
- **Phrase Lock:** 8, 16 or 32 bars, after which every cycle starts again from pass A. Off by default.
- **Floor meter and guard.** The meter reads every bar. The guard, off by default, plays a flipped bar's kick, backbeat or hats as written when the beat gets lost.
- **Club Pass** over the built-in kit: punch, kick sub, tuning to a key. Off by default.
- **START HERE:** one preset for each thing a flip can do. Buttons for everything that was only on right-click, plus note length per step, which RINGS needed. Labels are easier to read.
- **AU build** for Logic and GarageBand on the Mac. The Mac download now runs on Intel Macs as well as Apple Silicon.

**Fixed**

- MIDI out follows the sound you hear. In 0.3 a kick that flipped onto the hat still went out as a kick, so "sounds swap" presets didn't flip over MIDI.
- Dragging a macro or the tempo moves from where it was. In 0.3 the value could jump, because the window redrew under the mouse.
- A project saved at the moment automation moves a flip setting no longer stores the old value beside the new one.

**Not used from the library:** mute groups (Mobius has one sound per role, so a group would be a mute), the built-in morph recorder (DAWs record the morph as automation) and the "Pattern" control (presets and snapshots cover it).

## 0.3.1

- Licence: © Omnico Audio, all rights reserved, the same as the other Selecta plugins. JUCE is used under its commercial licence (Starter tier) instead of the AGPLv3. Copies of 0.1 to 0.3 keep the AGPL they were marked with; from 0.3.1 it no longer applies. No change to the plugin itself, which still installs as Mobius Selecta 0.3.

## 0.3

The first build of the plugin: VST3 and CLAP for Windows (x64), macOS (Apple Silicon) and Linux (x64), plus a standalone app. It installs as **Mobius Selecta 0.3**, next to any later version.

- The engine is ported to C++ and checked against the sketch's golden events on every build: all 56 presets, 16 bars each, event for event.
- It plays the built-in kit (six sounds per lane, with the Texture recording as **rec**) and sends the same pattern out as MIDI on channel 10 with General MIDI drum notes.
- It follows the DAW's tempo and play/stop, and still reaches pass B when the DAW loops a single bar. With FOLLOW off it runs at its own tempo.
- The window has the sketch's grid, the pass-B view (ring, ×, dashed outline, lane letter), the ghost row, the CYCLE and TWIST EVERY settings, the lane table, the macros and the kit. It can be resized.
- Every stop fades over 8 ms. Saving a project keeps the pattern, preset, sounds, mutes and solos.


## 0.2.6

- The Texture recording is part of the standard release. The original file is in `assets/samples/texture.wav`, unchanged, for the plugin's built-in kit; the sketch plays a compressed copy, `prototype/samples/texture.mp3` (192 kbps, leading silence trimmed).

## 0.2.5

- Texture can play a recorded sample: when `prototype/samples/texture.mp3` is present, the build inlines it and it becomes Texture's **rec** sound (s1), with the tonal voices on s2 to s6. It is peak-normalised to sit behind the drums, and a new texture hit fades out the previous one so long tails don't pile up.
- Ring trails follow each sound's real length.
- Samples are kept out of the repository (`prototype/samples/` is ignored) until their owner decides to add them.

## 0.2.4

- The placeholder Texture sounds are tonal instead of filtered noise: glass chime, kalimba, beating shimmer, pre-swell, low hum and bubble. They measure as pure tones (spectral flatness about 0), where the old texture hissed.
- The recording drop box says what the plugin will do: analyse a recording of up to 30 minutes and pick out sounds for each lane, Texture included.

## 0.2.3

Hits you place yourself now go through the Möbius treatment with everything else.

- New hits all start at the same level, and the default flip mirrors loud and soft within a lane's own range, so a lane at one level used to come out unchanged. A lane at one level now mirrors about VEL AXIS instead (100 becomes 28), so your hits flip straight away.
- After each edit, if a lane would still sound the same on pass B, the status line says why: it's anchored (press L), its flips are off in the lane table, or played backwards it comes out the same.
- Every preset sounds exactly as before: where a preset relied on a steady lane staying steady (a backbeat snare, for example), that lane's velocity flip is now set to off explicitly.

## 0.2.2

You can now see what changed on every flipped pass.

- While playing, each lane draws the pass it is playing. On pass B it marks what differs from pass A: a ring around a new hit, × where a hit moved away, a dashed outline showing the old loudness, and a letter above a hit that plays another lane's sound (in that lane's colour). The ghost row then shows pass A.
- A lane flashes when it twists, and its label says which pass it is on, for example "B · backwards · bar 2/3". A lane whose pass B sounds the same says "same".
- The status line lists the lanes that are changed right now.
- [show B] previews pass B in the grid while stopped.
- Editing a lane while it shows pass B changes pass A, the written pattern, and says so.

## 0.2.1

- The wordmark reads MÖBIUS_SELECTA, with the umlaut.
- The preset menu is grouped by what pass B does instead of by genre: flipped (loud and soft, sounds swap, into the gaps, gaps mirrored, long and short), backwards, flipped and backwards, all four ways, and layered. Each preset's style is shown beside its name, and the arrow keys follow the menu order.

## 0.2

A preset library that goes well beyond four-on-the-floor: 56 presets in nine families, each chosen for what its flipped pass does on a dance floor.

- 48 new presets with sub-categories: Breaks & UK bass, Hip-hop, R&B & trap, Electro & club, Afro & Caribbean, Latin & Brazil, Four-floor with the kick not the story, World meters & cycles (7/8, 9/8, 11/8, maqsum, gnawa, tihai, kotekan), and Minimalism, polymeter & Euclid. Only 5 use a plain four-on-the-floor kick.
- Each preset carries notes: what the rhythm is and where it's from, who popularised it and a key record where a source confirms it, and what pass B does musically. Hover the preset line to read them.
- The preset menu is grouped by family.
- [last of 4] and [last of 8]: the flip lands only on the last pass, like a turnaround bar (A A A B).
- BACK can mirror about any step, not just beat 1. Right-click or Shift-click it to move the mirror. On step 15, son clave 3-2 becomes 2-3.
- Gap flips pad to whole bars of the pattern's own meter, so they work in 7/8 and 9/8. The bar counter follows the meter too.
- A warning when backwards would sound identical.

## 0.1

The first sketch of Mobius Selecta, a playable browser page to hear the idea before the plugin is built.

- A 7-lane step grid (Kick, Snare, Hat, Rim, Tom/Bell, Shaker, Texture) playing a synthesised kit, with 6 sounds per lane.
- The Möbius loop: pass B returns flipped. A hollow ghost row under each lane shows pass B, and the pass lamp shows which pass is playing.
- Six pass cycles: same, Möbius, back-and-forth, upside-back, all four and layer.
- Per-lane flips: velocity (within the lane's range, about an axis, or by level), lane (kick becomes hat, snare becomes rim), rests (hits move into the gaps), back, ring length and gaps on a ladder of note values.
- Anchor any lane so it never flips; the kick is anchored by default.
- Macros: TWIST (how many hits flip), BLEND (flipped hits layered over pass A), REST DENSITY, VEL AXIS and GAP AXIS.
- Plain-language status line describing pass B, and warnings when "back" would sound the same or a gap had to be rounded.
- Eight demonstration presets, one idea each.
- Engine checks and a golden file of expected events for the C++ port.
