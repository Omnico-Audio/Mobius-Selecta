// Copyright (c) 2026 Omnico Audio. All rights reserved.
// Mobius Selecta — Phase 0 sketch engine.
//
// Pure functions of (pattern, settings, seed, position). No DOM, no audio, no clock,
// no Math.random. The C++ engine (Phase 1) must reproduce these events exactly;
// tests/engine_check.mjs and tests/reference/events.json are the referee.
//
// Time is whole ticks at 840 per quarter note. A ratchet sub-hit is stored as the
// parent tick plus an exact fraction k/n of the step; swing is a separate offset in
// ticks. Both become sample times only when a sound is scheduled.
(function (root) {
  'use strict';

  const TPB = 840, BAR = 3360, STEP16 = 210;
  const ROLES = ['Kick', 'Snare', 'Hat', 'Rim', 'Tom/Bell', 'Shaker', 'Texture'];
  const RES = { '1/4': 840, '1/8': 420, '1/8T': 280, '1/16': 210, '1/16Q': 168, '1/16T': 140, '1/16S': 120, '1/32': 105 };

  // Lane mirror tables. Each is its own inverse, so flipping twice gives the original.
  const LANE_TABLES = {
    register: [2, 3, 0, 1, 5, 4, 6], // Kick<->Hat, Snare<->Rim, Tom/Bell<->Shaker, Texture stays
    subtle: [4, 3, 5, 1, 0, 2, 6],   // Kick<->Tom/Bell, Snare<->Rim, Hat<->Shaker
  };

  // Note-value ladder for gap inversion: plain and dotted values alternate.
  // Mirroring a gap's position on this ladder about the axis reproduces the
  // examples in the source video (axis on the quarter: 8th -> half, dotted 8th -> dotted quarter).
  const LADDER = [210, 315, 420, 630, 840, 1260, 1680, 2520, 3360, 5040, 6720];
  const LADDER_NAMES = ['16th', 'dotted 16th', '8th', 'dotted 8th', 'quarter', 'dotted quarter', 'half', 'dotted half', 'whole', 'dotted whole', '2 bars'];

  // Pass cycles, after Vi Hart's frieze patterns (Bridges 2009).
  // P = as written, I = flipped, R = back (time mirror), RI = both, PI = written and flipped together.
  const CYCLES = {
    same: ['P'],
    mobius: ['P', 'I'],
    backforth: ['P', 'R'],
    upsideback: ['P', 'RI'],
    all4: ['P', 'R', 'I', 'RI'],
    layer: ['PI'],
  };
  const CYCLE_NAMES = { same: 'same', mobius: 'Möbius', backforth: 'back-and-forth', upsideback: 'upside-back', all4: 'all four', layer: 'layer' };

  // Seed purposes, so different decisions never share a random number.
  const PURPOSE = { TWIST: 1, PROB: 2, REST: 3, BLEND: 4 };

  // ---------------------------------------------------------------- seeded randomness
  // hashRandom is the family's per-hit hash (Selecta brief), in unsigned 32-bit arithmetic.
  function hashRandom(seed) {
    let t = (seed + 0x6D2B79F5) >>> 0;
    t = Math.imul(t ^ (t >>> 15), t | 1) >>> 0;
    t = (t ^ ((t + Math.imul(t ^ (t >>> 7), t | 61)) >>> 0)) >>> 0;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  }
  // Folds several integers into one hash key (FNV-1a style, 32-bit).
  function hashKey(...xs) {
    let h = 0x811C9DC5;
    for (const x of xs) { h = Math.imul((h ^ (x >>> 0)) >>> 0, 0x01000193) >>> 0; h = (h ^ (h >>> 13)) >>> 0; }
    return h >>> 0;
  }
  const rnd = (...xs) => hashRandom(hashKey(...xs));

  const clamp = (x, a, b) => Math.max(a, Math.min(b, x));
  const mod = (a, n) => ((a % n) + n) % n;

  // ---------------------------------------------------------------- data model
  function makeStep(velocity = 100, extra = {}) {
    return { velocity, accent: false, probability: 100, ratchet: 1, gate: 100, ...extra };
  }
  function defaultLane(role) {
    return { anchor: role === 'Kick', vel: 'range', lane: false, rests: false, back: true, backAt: 0, rings: false, gaps: false, gapLen: 'bars' };
  }
  function defaultMobius() {
    return { cycle: 'mobius', every: 1, turn: false, twist: 100, blend: 0, density: 50, velAxis: 64, gapAxis: 3.5, laneTable: 'register', lanes: ROLES.map(defaultLane) };
  }
  function emptyPattern() {
    return {
      name: 'Empty', family: '', origin: '', popularisedBy: '', keyRecord: '',
      bpm: 120, swing: 50, length16: 16, seed: 1234,
      rows: ROLES.map(role => ({ role, res: '1/16', loopLength: 0, steps: {} })),
      mobius: defaultMobius(),
    };
  }
  // Fills in anything a preset leaves out, so older or shorter data always loads.
  function normalise(p) {
    const base = emptyPattern(), out = { ...base, ...p };
    out.rows = ROLES.map((role, i) => {
      const r = (p.rows && p.rows[i]) || {};
      const steps = {};
      for (const [k, s] of Object.entries(r.steps || {})) steps[k] = makeStep(s.velocity, s);
      return { role, res: r.res || '1/16', loopLength: r.loopLength || 0, steps };
    });
    const m = { ...base.mobius, ...(p.mobius || {}) };
    m.lanes = ROLES.map((role, i) => ({ ...defaultLane(role), ...((p.mobius && p.mobius.lanes && p.mobius.lanes[i]) || {}) }));
    out.mobius = m;
    return out;
  }

  // One bar of the pattern in ticks. A pattern of 32 or 64 16ths is several 4/4 bars;
  // any other length (14 = 7/8, 18 = 9/8, 12 = 3/4) is one bar of that meter.
  // A preset can set bar16 to say otherwise.
  function barTicks(pat) {
    const n = pat.bar16 || (pat.length16 % 16 === 0 ? 16 : pat.length16);
    return n * STEP16;
  }

  // Steps in a lane's loop and the loop length in ticks.
  function laneGeom(pat, li) {
    const row = pat.rows[li], res = RES[row.res] || 210;
    const loopTicks = row.loopLength > 0 ? row.loopLength * res : pat.length16 * STEP16;
    const n = Math.max(1, Math.floor(loopTicks / res));
    return { res, n, len: n * res };
  }

  // A hit inside one pass of a lane: t is the tick within the pass.
  function baseHits(pat, li) {
    const { res, n } = laneGeom(pat, li), out = [];
    for (const [k, s] of Object.entries(pat.rows[li].steps)) {
      const step = +k;
      if (step < 0 || step >= n) continue;
      out.push({ src: step, t: step * res, sound: li, velocity: s.velocity, accent: s.accent, probability: s.probability, ratchet: s.ratchet, gate: s.gate });
    }
    return out.sort((a, b) => a.t - b.t);
  }

  // ---------------------------------------------------------------- flips
  const twisted = (pat, li, h) => rnd(pat.seed, li, h.src, PURPOSE.TWIST) < pat.mobius.twist / 100;

  // Velocity. Accents are folded into the level first (+20), so a flipped accent becomes a soft hit.
  function flipVelocity(pat, li, hits, mode) {
    if (mode === 'off' || !hits.length) return hits;
    const eff = h => clamp(h.velocity + (h.accent ? 20 : 0), 1, 127);
    const vs = hits.map(eff);
    let out;
    if (mode === 'range') {
      const lo = Math.min(...vs), hi = Math.max(...vs);
      // With a single level (for example freshly placed hits, all at 100) the lane's range
      // has no width and the mirror would change nothing, so it mirrors about VEL AXIS instead.
      const a = pat.mobius.velAxis;
      out = lo === hi ? vs.map(v => clamp(2 * a - v, 1, 127)) : vs.map(v => lo + hi - v);
    } else if (mode === 'axis') {
      const a = pat.mobius.velAxis;
      out = vs.map(v => clamp(2 * a - v, 1, 127));
    } else { // rank ("keep levels"): the lane's distinct levels are mirrored, loudest <-> quietest.
      // Only levels already in the lane are used, and flipping twice always gives the original.
      const levels = [...new Set(vs)].sort((a, b) => a - b), idx = new Map(levels.map((v, i) => [v, i]));
      out = vs.map(v => levels[levels.length - 1 - idx.get(v)]);
    }
    return hits.map((h, i) => twisted(pat, li, h) ? { ...h, velocity: out[i], accent: false } : h);
  }

  function flipRings(pat, li, hits) {
    if (!hits.length) return hits;
    const gs = hits.map(h => h.gate), lo = Math.min(...gs), hi = Math.max(...gs);
    return hits.map(h => twisted(pat, li, h) ? { ...h, gate: lo + hi - h.gate } : h);
  }

  function lanePartner(pat, li) {
    const table = LANE_TABLES[pat.mobius.laneTable] || LANE_TABLES.register, j = table[li], L = pat.mobius.lanes;
    return (L[li].anchor || L[j].anchor) ? li : j;
  }
  function flipLane(pat, li, hits) {
    const j = lanePartner(pat, li);
    if (j === li) return hits;
    return hits.map(h => twisted(pat, li, h) ? { ...h, sound: j } : h);
  }

  // Rests, kotekan style: the flipped pass plays in the lane's gaps, inside a density
  // mask, never more hits than the original and never on the first step.
  function flipRests(pat, li, hits) {
    if (!hits.length) return hits;
    const { res, n } = laneGeom(pat, li), taken = new Set(hits.map(h => h.src));
    const cands = [];
    for (let s = 1; s < n; s++) if (!taken.has(s)) cands.push(s);
    cands.sort((a, b) => rnd(pat.seed, li, a, PURPOSE.REST) - rnd(pat.seed, li, b, PURPOSE.REST) || a - b);
    const k = Math.min(hits.length, Math.round(pat.mobius.density / 100 * cands.length));
    const vel = Math.round(hits.reduce((s, h) => s + h.velocity, 0) / hits.length);
    return cands.slice(0, k).sort((a, b) => a - b).map(s => ({ src: s, t: s * res, sound: li, velocity: vel, accent: false, probability: 100, ratchet: 1, gate: 100 }));
  }

  // Position of a gap on the ladder: whole numbers on a rung, fractions between (log scale).
  function ladderPos(g) {
    if (g <= LADDER[0]) return Math.log2(g / LADDER[0]) / Math.log2(LADDER[1] / LADDER[0]);
    for (let i = 0; i < LADDER.length - 1; i++) {
      if (g === LADDER[i]) return i;
      if (g < LADDER[i + 1]) return i + Math.log2(g / LADDER[i]) / Math.log2(LADDER[i + 1] / LADDER[i]);
    }
    const last = LADDER.length - 1;
    return g === LADDER[last] ? last : last + Math.log2(g / LADDER[last]) / Math.log2(LADDER[last] / LADDER[last - 1]);
  }
  // Mirrors one gap about the axis. Returns the new gap and whether it had to be snapped.
  function mirrorGap(g, axis) {
    const p = ladderPos(g), q = 2 * axis - p, idx = clamp(Math.round(q), 0, LADDER.length - 1);
    return { g: LADDER[idx], approx: Math.abs(q - idx) > 1e-9 };
  }
  // Gap inversion: hits move, and the pass length can change.
  function flipGaps(pat, li, hits, len, policy) {
    if (!hits.length) return { hits, len, approx: 0 };
    const { res } = laneGeom(pat, li), axis = pat.mobius.gapAxis;
    const ts = hits.map(h => h.t), gaps = ts.map((t, i) => (i + 1 < ts.length ? ts[i + 1] : ts[0] + len) - t);
    let approx = 0;
    const ng = gaps.map(g => { const m = mirrorGap(g, axis); if (m.approx) approx++; return m.g; });
    const total = ng.reduce((a, b) => a + b, 0);
    const pos = []; let acc = ts[0];
    for (let i = 0; i < ng.length; i++) { pos.push(acc); acc += ng[i]; }
    let outLen, outT;
    if (policy === 'fit') {
      outLen = len;
      outT = pos.map(t => mod(Math.round(((t - ts[0]) / total) * len / res) * res + ts[0], len));
    } else if (policy === 'run') {
      outLen = total; outT = pos.map(t => mod(t, total));
    } else { // bars: pad to whole bars of the pattern's meter so every seam lands on a bar line
      const bar = barTicks(pat);
      outLen = Math.max(bar, Math.ceil(total / bar) * bar); outT = pos.map(t => mod(t, outLen));
    }
    const seen = new Set(), out = [];
    hits.forEach((h, i) => { const t = outT[i]; if (!seen.has(t)) { seen.add(t); out.push({ ...h, t, src: h.src }); } });
    out.sort((a, b) => a.t - b.t);
    return { hits: out, len: outLen, approx };
  }

  // Back: mirror about a step of the pass, t' = (axis - t) mod len. The default axis is
  // beat 1, which keeps beats 1 and 3 and swaps 2 and 4. Moving it changes what lands where:
  // on step 15 (axis tick 14 x 210) son clave 3-2 becomes exactly 2-3.
  function flipBack(hits, len, axisTick = 0) {
    return hits.map(h => ({ ...h, t: mod(axisTick - h.t, len) })).sort((a, b) => a.t - b.t);
  }

  // ---------------------------------------------------------------- variants and cycles
  // One pass of lane li in variant 'P', 'I', 'R' or 'RI'.
  function laneVariant(pat, li, kind) {
    const L = pat.mobius.lanes[li];
    let hits = baseHits(pat, li), len = laneGeom(pat, li).len, approx = 0;
    if (L.anchor || kind === 'P') return { hits, len, approx };
    if (kind.includes('I')) {
      if (L.rests) hits = flipRests(pat, li, hits);
      if (L.gaps) { const g = flipGaps(pat, li, hits, len, L.gapLen); hits = g.hits; len = g.len; approx = g.approx; }
      hits = flipVelocity(pat, li, hits, L.vel);
      if (L.rings) hits = flipRings(pat, li, hits);
      if (L.lane) hits = flipLane(pat, li, hits);
    }
    if (kind.includes('R') && L.back) hits = flipBack(hits, len, (L.backAt | 0) * laneGeom(pat, li).res);
    return { hits, len, approx };
  }

  // Layers flipped hits over a pass. Where a flipped hit lands on an existing hit of the
  // same sound, the louder one wins, so flipped accents lift soft hits instead of doubling them.
  function layerHits(base, extra, len, scale) {
    const out = base.map(h => ({ ...h })), at = new Map(out.map((h, i) => [h.t + ':' + h.sound, i]));
    for (const h of extra) {
      if (h.t >= len) continue;
      const v = Math.max(1, Math.round(h.velocity * scale)), k = h.t + ':' + h.sound;
      if (at.has(k)) { const o = out[at.get(k)]; if (v > o.velocity + (o.accent ? 20 : 0)) { o.velocity = v; o.accent = false; o.layer = true; } }
      else { at.set(k, out.length); out.push({ ...h, velocity: v, layer: true }); }
    }
    return out;
  }

  // The lane's repeating cycle of passes, with BLEND layering the flipped pass over P passes.
  function laneCycle(pat, li) {
    const m = pat.mobius, shape = CYCLES[m.cycle] || CYCLES.mobius, every = Math.max(1, m.every | 0);
    const P = laneVariant(pat, li, 'P'), I = laneVariant(pat, li, 'I');
    // Order of passes. "every N" holds each variant for N passes (P P I I for N = 2).
    // With turn on, the flip lands only on the last pass of N, the way dance phrases
    // change on the last bar of 4 or 8: P P P I (and P P P R P P P I ... for longer cycles).
    let order = [];
    if (m.turn && every > 1 && shape.length > 1) {
      for (let i = 1; i < shape.length; i++) { for (let e = 0; e < every - 1; e++) order.push(shape[0]); order.push(shape[i]); }
    } else for (const kind of shape) for (let e = 0; e < every; e++) order.push(kind);
    const segs = []; let start = 0;
    for (const kind of order) {
      let v;
      if (kind === 'PI') v = { len: P.len, approx: I.approx, hits: layerHits(P.hits, I.hits, P.len, 1) };
      else v = laneVariant(pat, li, kind);
      let hits = v.hits;
      if (kind === 'P' && m.blend > 0 && !m.lanes[li].anchor) {
        hits = layerHits(hits, I.hits.filter(h => rnd(pat.seed, li, h.src, PURPOSE.BLEND) < m.blend / 100), v.len, 0.75);
      }
      hits = hits.slice().sort((a, b) => a.t - b.t || a.sound - b.sound);
      segs.push({ kind, start, len: v.len, hits, approx: v.approx });
      start += v.len;
    }
    return { segs, period: start };
  }

  // ---------------------------------------------------------------- render
  function swingOffset(t, swing) {
    const s = clamp(swing, 50, 75) / 100, f = mod(t, 420) / 420;
    const w = f < 0.5 ? f / 0.5 * s : s + (f - 0.5) / 0.5 * (1 - s);
    return Math.round((w - f) * 420 * 1000) / 1000;
  }

  // Every event in [t0, t1) of virtual ticks. Pass numbers and chance rolls depend only
  // on position, so any range renders the same however playback reached it.
  function render(pat, t0, t1, cycles) {
    const out = [];
    for (let li = 0; li < ROLES.length; li++) {
      const cyc = cycles ? cycles[li] : laneCycle(pat, li);
      if (!cyc.period) continue;
      const { res } = laneGeom(pat, li), nSeg = cyc.segs.length;
      const c0 = Math.floor(t0 / cyc.period), c1 = Math.floor((t1 - 1) / cyc.period);
      for (let c = c0; c <= c1; c++) {
        const base = c * cyc.period;
        cyc.segs.forEach((seg, si) => {
          const segStart = base + seg.start;
          if (segStart >= t1 || segStart + seg.len <= t0) return;
          const pass = c * nSeg + si;
          for (const h of seg.hits) {
            const T = segStart + h.t;
            if (T < t0 || T >= t1) continue;
            if (h.probability < 100 && rnd(pat.seed, li, pass, h.src, PURPOSE.PROB) * 100 >= h.probability) continue;
            const n = Math.max(1, h.ratchet | 0);
            for (let k = 0; k < n; k++) {
              out.push({
                t: T, sub: k + '/' + n, span: res, lane: li, sound: h.sound,
                vel: clamp(Math.round((h.velocity + (h.accent ? 20 : 0)) * (1 - 0.08 * k)), 1, 127),
                gate: h.gate, pass, kind: seg.kind, layer: !!h.layer, off: swingOffset(T, pat.swing),
              });
            }
          }
        });
      }
    }
    return out.sort((a, b) => a.t - b.t || a.lane - b.lane || subVal(a.sub) - subVal(b.sub) || a.sound - b.sound);
  }
  const subVal = s => { const [k, n] = s.split('/'); return k / n; };

  // Which variant lane li is playing at virtual tick T.
  function passAt(pat, li, T, cycles) {
    const cyc = cycles ? cycles[li] : laneCycle(pat, li);
    const c = Math.floor(T / cyc.period), r = T - c * cyc.period;
    for (let si = 0; si < cyc.segs.length; si++) {
      const s = cyc.segs[si];
      if (r < s.start + s.len) return { kind: s.kind, pass: c * cyc.segs.length + si, offset: r - s.start, seg: s };
    }
    const s = cyc.segs[cyc.segs.length - 1];
    return { kind: s.kind, pass: c * cyc.segs.length + cyc.segs.length - 1, offset: r - s.start, seg: s };
  }

  // ---------------------------------------------------------------- plain-language description
  function describe(pat) {
    const m = pat.mobius, parts = [];
    const on = k => m.lanes.some((L, i) => !L.anchor && L[k] && Object.keys(pat.rows[i].steps).length);
    const velOn = m.lanes.some((L, i) => !L.anchor && L.vel !== 'off' && Object.keys(pat.rows[i].steps).length);
    if (on('lane')) {
      const t = LANE_TABLES[m.laneTable] || LANE_TABLES.register, said = new Set(), pairs = [];
      m.lanes.forEach((L, i) => { const j = lanePartner(pat, i); if (L.lane && j !== i && !said.has(i) && Object.keys(pat.rows[i].steps).length) { said.add(i); said.add(j); pairs.push(ROLES[i].toLowerCase() + 's become ' + ROLES[t[i]].toLowerCase() + 's'); } });
      parts.push(...pairs.slice(0, 2));
    }
    if (velOn) parts.push('loud becomes soft');
    if (on('rests')) parts.push('hits move into the gaps');
    if (on('gaps')) parts.push('gaps mirror on the ' + LADDER_NAMES[Math.floor(m.gapAxis)] + (m.gapAxis % 1 ? '|' + LADDER_NAMES[Math.ceil(m.gapAxis)] : '') + ' axis');
    if (on('rings')) parts.push('long notes become short');
    const shape = CYCLES[m.cycle] || CYCLES.mobius;
    const flip = parts.length ? parts.join(', ') : 'nothing flips yet';
    const back = m.lanes.some((L, i) => !L.anchor && L.back && Object.keys(pat.rows[i].steps).length) ? 'plays backwards' : 'nothing plays backwards';
    const when = m.turn && m.every > 1 ? ' (last pass of ' + m.every + ')' : m.every > 1 ? ' (every ' + m.every + ' passes)' : '';
    switch (m.cycle) {
      case 'same': return 'Same every pass: the M\u00f6bius loop is off.';
      case 'backforth': return 'Pass B' + when + ': the phrase ' + back + '.';
      case 'upsideback': return 'Pass B' + when + ': ' + flip + ', and it ' + back + '.';
      case 'all4': return 'Four passes: as written, backwards, flipped (' + flip + '), then both.';
      case 'layer': return 'Every pass plays the phrase and its flip together: ' + flip + '.';
      default: return 'Pass B' + when + ': ' + flip + '.';
    }
  }

  // Warn when "back" changes nothing new: the lane reverses into a plain shift of itself
  // (0 means it comes out identical).
  function backIsShift(pat, li) {
    const { n } = laneGeom(pat, li), s = Object.keys(pat.rows[li].steps).map(Number).filter(x => x < n);
    if (s.length < 2) return null;
    const a = (pat.mobius && pat.mobius.lanes[li] && pat.mobius.lanes[li].backAt) | 0;
    const set = new Set(s), rev = s.map(x => mod(a - x, n));
    for (let k = 0; k < n; k++) if (rev.every(x => set.has(mod(x + k, n)))) return k;
    return null;
  }

  // What pass B does, for grouping presets by function. Worked out from the settings,
  // so a preset always sits where it sounds; a preset can name its group in fn when it
  // uses several flips and one is the point.
  const FUNCTIONS = ['Flipped · loud and soft', 'Flipped · sounds swap', 'Flipped · into the gaps', 'Flipped · gaps mirrored', 'Flipped · long and short', 'Backwards', 'Flipped and backwards', 'All four ways', 'Layered'];
  function presetFunction(pat) {
    if (pat.fn && FUNCTIONS.includes(pat.fn)) return pat.fn;
    const m = pat.mobius;
    if (m.cycle === 'backforth') return 'Backwards';
    if (m.cycle === 'upsideback') return 'Flipped and backwards';
    if (m.cycle === 'all4') return 'All four ways';
    if (m.cycle === 'layer' || m.blend > 0) return 'Layered';
    const ch = { vel: 0, lane: 0, rests: 0, gaps: 0, rings: 0 };
    m.lanes.forEach((L, i) => {
      if (L.anchor || !Object.keys(pat.rows[i].steps).length) return;
      const a = laneVariant(pat, i, 'P').hits, b = laneVariant(pat, i, 'I').hits;
      if (L.rests) ch.rests++;
      if (L.gaps) ch.gaps++;
      if (L.lane && b.some(h => h.sound !== i)) ch.lane++;
      if (L.rings && a.some((h, k) => b[k] && b[k].gate !== h.gate)) ch.rings++;
      if (L.vel !== 'off' && !L.rests && !L.gaps && a.some((h, k) => b[k] && b[k].velocity !== h.velocity)) ch.vel++;
    });
    if (ch.rests) return 'Flipped · into the gaps';
    if (ch.gaps) return 'Flipped · gaps mirrored';
    if (ch.lane) return 'Flipped · sounds swap';
    if (ch.rings) return 'Flipped · long and short';
    if (ch.vel) return 'Flipped · loud and soft';
    return m.cycle === 'same' ? 'Layered' : 'Flipped · loud and soft';
  }

  const api = {
    TPB, BAR, STEP16, ROLES, RES, LANE_TABLES, LADDER, LADDER_NAMES, CYCLES, CYCLE_NAMES, PURPOSE,
    hashRandom, hashKey, barTicks, makeStep, defaultLane, defaultMobius, emptyPattern, normalise, laneGeom, baseHits,
    flipVelocity, flipRings, flipLane, lanePartner, flipRests, ladderPos, mirrorGap, flipGaps, flipBack,
    laneVariant, laneCycle, render, passAt, swingOffset, describe, backIsShift, FUNCTIONS, presetFunction,
  };
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  else root.MobiusEngine = api;
})(typeof globalThis !== 'undefined' ? globalThis : this);
