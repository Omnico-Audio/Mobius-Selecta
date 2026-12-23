// SPDX-License-Identifier: AGPL-3.0-or-later
// Mobius Selecta — demonstration presets for the Phase 0 sketch.
// Each one shows a single Möbius idea. Research notes (popularisedBy, keyRecord)
// are left blank until the presets-and-research step of the development path.
(function (root) {
  'use strict';
  // Step strings: X = accent, x = normal (100), o = ghost (55), 1-9 = velocity 14*n, . = rest.
  function row(s, res) {
    const steps = {};
    [...s].forEach((c, i) => {
      if (c === 'X') steps[i] = { velocity: 110, accent: true };
      else if (c === 'x') steps[i] = { velocity: 100 };
      else if (c === 'o') steps[i] = { velocity: 55 };
      else if (c >= '1' && c <= '9') steps[i] = { velocity: 14 * +c };
    });
    return { res: res || '1/16', steps };
  }
  const R = (kick, snare, hat, rim, tom, shaker, tex) => [kick, snare, hat, rim, tom, shaker, tex].map(x => x ? (typeof x === 'string' ? row(x) : row(x[0], x[1])) : row(''));
  const lanes = o => Array.from({ length: 7 }, (_, i) => o[i] || {});

  const PRESETS = [
    {
      name: 'Velocity mirror', family: 'Demo · flip', bpm: 122, swing: 54,
      origin: 'Loud becomes soft on pass B, like an image inverted in a photo editor; the kick stays put.',
      rows: R('x...x...x...x...', '....x.......x...', 'X.o.x.o.X.oox.o.', '', '', '', ''),
      mobius: { cycle: 'mobius', lanes: lanes({}) },
    },
    {
      name: 'Upside-down kit', family: 'Demo · flip', bpm: 118, swing: 52,
      origin: 'Pass B swaps low and high sounds: kicks become hats and snares become rims.',
      rows: R('x.....x...x.....', '....x.......x...', 'x.x.x.x.x.x.x.x.', '', '', '', ''),
      mobius: { cycle: 'mobius', lanes: lanes({ 0: { anchor: false, lane: true, vel: 'off' }, 1: { lane: true, vel: 'off' }, 2: { lane: true, vel: 'off' } }) },
    },
    {
      name: 'Tresillo answer', family: 'Demo · gaps', bpm: 112, swing: 50,
      origin: 'The source video\u2019s example: a 3+3+2 tresillo answers with its gaps mirrored about the quarter note (dotted quarter, dotted quarter, half) over a steady four-on-the-floor.',
      rows: R('x...x...x...x...', '', '', 'x..x..x.x..x..x.', '', 'o.x.o.x.o.x.o.x.', ''),
      mobius: { cycle: 'mobius', gapAxis: 4, lanes: lanes({ 3: { gaps: true, vel: 'off', gapLen: 'bars' }, 5: { vel: 'off' } }) },
    },
    {
      name: 'Crab canon', family: 'Demo · back', bpm: 100, swing: 50,
      origin: 'Pass B plays the phrase backwards, as in Bach\u2019s Crab Canon (Musical Offering, 1747). The clave is rumba clave, which really does change when reversed.',
      rows: R('x......xx.x.....', '....x.......x...', 'x.x.x.x.x.x.x.x.', 'x..x...x..x.x...', '', '', ''),
      mobius: { cycle: 'backforth', lanes: lanes({ 0: { anchor: false } }) },
    },
    {
      name: 'Holes', family: 'Demo · rests', bpm: 126, swing: 56,
      origin: 'Pass B plays in the gaps, like the interlocking parts of Balinese kotekan: the hats move off the 8ths and fill the spaces between.',
      rows: R('x...x...x...x...', '....x.......x...', 'x.x.x.x.x.x.x.x.', '', '', 'x...x...x...x...', ''),
      mobius: { cycle: 'mobius', density: 60, lanes: lanes({ 2: { rests: true, vel: 'off' }, 5: { rests: true, vel: 'off' } }) },
    },
    {
      name: 'Call and answer', family: 'Demo · all four', bpm: 108, swing: 52,
      origin: 'Four passes: as written, backwards, flipped, then flipped and backwards (Vi Hart\u2019s \u201call four\u201d frieze pattern).',
      rows: R('x.......x.......', '....x.......x...', '', '', 'X..o.x....x.o...', 'oxoxoxoxoxoxoxox', ''),
      mobius: { cycle: 'all4', lanes: lanes({ 4: { vel: 'range' }, 5: { vel: 'rank' } }) },
    },
    {
      name: 'Upside-back break', family: 'Demo · upside-back', bpm: 136, swing: 50,
      origin: 'A break-style beat whose pass B is flipped and backwards at once (retrograde inversion).',
      rows: R('x.x.......xx....', '....X..o.o..X..o', 'x.x.x.x.x.x.x.x.', '', '', '', ''),
      mobius: { cycle: 'upsideback', lanes: lanes({ 0: { anchor: false }, 1: { vel: 'rank' } }) },
    },
    {
      name: 'M\u00f6bius accents', family: 'Demo · layer', bpm: 124, swing: 55,
      origin: 'The flipped pattern plays on top of the original, as the source video does over a four-on-the-floor, so accents land in new places.',
      rows: R('x...x...x...x...', '....x.......x...', 'X.o.o.X.o.o.X.o.', '', 'x..x..x.........', '', ''),
      mobius: { cycle: 'mobius', blend: 60, lanes: lanes({ 4: { rests: true, vel: 'off' } }) },
    },
  ];
  if (typeof module !== 'undefined' && module.exports) module.exports = PRESETS;
  else root.MOBIUS_PRESETS = PRESETS;
})(typeof globalThis !== 'undefined' ? globalThis : this);
