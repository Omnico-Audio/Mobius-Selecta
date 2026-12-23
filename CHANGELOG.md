# Changelog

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
