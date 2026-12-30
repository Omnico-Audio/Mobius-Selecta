// Copyright (c) 2026 Omnico Audio. All rights reserved.
// Engine checks for the Phase 0 sketch. Run: node tests/engine_check.mjs
// Add --update to rewrite tests/reference/events.json after an intended change.
import { createRequire } from 'node:module';
import { readFileSync, writeFileSync, mkdirSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const require = createRequire(import.meta.url);
const here = dirname(fileURLToPath(import.meta.url));
const E = require('../prototype/engine.js');
const PRESETS = require('../prototype/presets.js');

let checks = 0, fails = 0;
function ok(cond, msg) { checks++; if (!cond) { fails++; console.error('FAIL ' + msg); } }
const eq = (a, b) => JSON.stringify(a) === JSON.stringify(b);

// A small deterministic generator for random test patterns (test-only).
function gen(seed) { let s = seed >>> 0 || 1; return () => { s ^= s << 13; s >>>= 0; s ^= s >>> 17; s ^= s << 5; s >>>= 0; return s / 4294967296; }; }
function randomPattern(seed) {
  const r = gen(seed), p = E.emptyPattern();
  p.seed = seed;
  p.rows.forEach(row => { for (let i = 0; i < 16; i++) if (r() < 0.35) row.steps[i] = E.makeStep(1 + Math.floor(r() * 127), { gate: 10 + Math.floor(r() * 91) }); });
  return p;
}

// ---- seeded hash: deterministic, in range, pinned values
{
  const a = E.hashRandom(0), b = E.hashRandom(12345);
  ok(a >= 0 && a < 1 && b >= 0 && b < 1, 'hashRandom in [0,1)');
  ok(E.hashRandom(12345) === b, 'hashRandom deterministic');
  ok(E.hashKey(1, 2, 3) === E.hashKey(1, 2, 3) && E.hashKey(1, 2, 3) !== E.hashKey(3, 2, 1), 'hashKey order-sensitive and stable');
}

// ---- flips that must undo themselves
for (let s = 1; s <= 200; s++) {
  const p = randomPattern(s);
  for (let li = 0; li < 7; li++) {
    const hits = E.baseHits(p, li);
    for (const mode of ['range', 'rank']) {
      const twice = E.flipVelocity(p, li, E.flipVelocity(p, li, hits, mode), mode);
      ok(eq(twice.map(h => h.velocity), hits.map(h => h.velocity)), `velocity ${mode} twice = original (pattern ${s}, lane ${li})`);
    }
    const rings = E.flipRings(p, li, E.flipRings(p, li, hits));
    ok(eq(rings.map(h => h.gate), hits.map(h => h.gate)), `rings twice = original (pattern ${s}, lane ${li})`);
    const len = E.laneGeom(p, li).len;
    ok(eq(E.flipBack(E.flipBack(hits, len), len).map(h => h.t), hits.map(h => h.t)), `back twice = original (pattern ${s}, lane ${li})`);
  }
}
for (const name of Object.keys(E.LANE_TABLES)) {
  const t = E.LANE_TABLES[name];
  ok(t.every((j, i) => t[j] === i), `lane table ${name} is its own inverse`);
}
for (const axis of [3, 3.5, 4, 4.5, 5]) for (const g of E.LADDER) {
  const once = E.mirrorGap(g, axis).g, twice = E.mirrorGap(once, axis).g;
  const lo = E.LADDER.indexOf(once);
  if (2 * axis - E.ladderPos(g) >= 0 && 2 * axis - E.ladderPos(g) <= E.LADDER.length - 1 && lo >= 0) ok(twice === g, `ladder mirror twice = original (gap ${g}, axis ${axis})`);
}

// ---- hits you place yourself flip too: a lane at one level mirrors about VEL AXIS
{
  const p = E.emptyPattern();
  for (const i of [2, 6, 11]) p.rows[3].steps[i] = E.makeStep(100);
  const b = E.flipVelocity(p, 3, E.baseHits(p, 3), 'range').map(h => h.velocity);
  ok(eq(b, [28, 28, 28]), `fresh hits at 100 flip to 28 about axis 64 (got ${b})`);
  ok(eq(E.flipVelocity(p, 3, E.flipVelocity(p, 3, E.baseHits(p, 3), 'range'), 'range').map(h => h.velocity), [100, 100, 100]), 'single-level flip undoes itself');
  // every empty lane of every preset: three new hits at 100 sound different on pass B unless anchored
  let same = 0, tested = 0;
  for (const pr of PRESETS) {
    const q = E.normalise(pr);
    q.rows.forEach((row, li) => {
      if (Object.keys(row.steps).length || q.mobius.lanes[li].anchor || q.mobius.cycle === 'same') return;
      for (const st of [2, 6, 11]) row.steps[st] = E.makeStep(100);
      const c = E.laneCycle(q, li), A = c.segs.find(x => x.kind === 'P'), key = h => [h.t, h.sound, h.velocity, h.gate].join();
      tested++; if (!c.segs.some(x => x.kind !== 'P' && x.hits.map(key).join('|') !== A.hits.map(key).join('|'))) same++;
      row.steps = {};
    });
  }
  ok(same === 0, `new hits in empty lanes change on pass B (${tested - same} of ${tested})`);
}

// ---- the source video's duration examples
{
  const m = (g, a) => E.mirrorGap(g, a).g;
  ok(m(420, 4) === 1680, 'axis on quarter: 8th -> half');
  ok(m(630, 4) === 1260, 'axis on quarter: dotted 8th -> dotted quarter');
  ok(m(840, 3.5) === 630 && m(630, 3.5) === 840, 'axis quarter|dotted 8th: quarter <-> dotted 8th');
  ok(m(420, 3.5) === 1260, 'axis quarter|dotted 8th: 8th -> dotted quarter');
  ok(m(315, 3.5) === 1680, 'axis quarter|dotted 8th: dotted 16th -> half');
  const tres = E.emptyPattern(); tres.length16 = 8;
  for (const i of [0, 3, 6]) tres.rows[3].steps[i] = E.makeStep(100);
  for (const [axis, want] of [[4, 4200], [3.5, 2940]]) {
    tres.mobius.gapAxis = axis;
    const g = E.flipGaps(tres, 3, E.baseHits(tres, 3), 1680, 'run');
    ok(g.len === want, `tresillo 1680 -> ${want} ticks at axis ${axis} (got ${g.len})`);
  }
}

// ---- cycles come home
{
  const p = E.normalise(PRESETS[0]);
  const want = { same: ['P'], mobius: ['P', 'I'], backforth: ['P', 'R'], upsideback: ['P', 'RI'], all4: ['P', 'R', 'I', 'RI'], layer: ['PI'] };
  for (const [c, kinds] of Object.entries(want)) {
    p.mobius.cycle = c;
    ok(eq(E.laneCycle(p, 2).segs.map(s => s.kind), kinds), `cycle ${c} passes ${kinds.join(' ')}`);
  }
  p.mobius.cycle = 'mobius'; p.mobius.every = 2;
  ok(eq(E.laneCycle(p, 2).segs.map(s => s.kind), ['P', 'P', 'I', 'I']), 'twist every 2 passes');
  p.mobius.every = 4; p.mobius.turn = true;
  ok(eq(E.laneCycle(p, 2).segs.map(s => s.kind), ['P', 'P', 'P', 'I']), 'turnaround: flip only on the last pass of 4');
  p.mobius.cycle = 'all4';
  ok(eq(E.laneCycle(p, 2).segs.map(s => s.kind), ['P', 'P', 'P', 'R', 'P', 'P', 'P', 'I', 'P', 'P', 'P', 'RI']), 'turnaround with all four: each variant gets its own last pass');
  p.mobius.turn = false; p.mobius.every = 1;
}

// ---- rendering doesn't depend on how the range is split, and chance depends on position only
for (const pr of PRESETS) {
  const p = E.normalise(pr), N = E.BAR * 12, whole = E.render(p, 0, N);
  const r = gen(7); let t = 0, parts = [];
  while (t < N) { const step = 1 + Math.floor(r() * 3000); parts = parts.concat(E.render(p, t, Math.min(N, t + step))); t += step; }
  ok(eq(parts, whole), `${pr.name}: chunked render equals whole render`);
  const late = E.render(p, E.BAR * 8, N);
  ok(eq(late, whole.filter(e => e.t >= E.BAR * 8)), `${pr.name}: rendering bars 9-12 directly equals the same bars of a full render`);
}
{
  const p = E.normalise(PRESETS[0]);
  p.rows[2].steps[1] = E.makeStep(90, { probability: 50 });
  const a = E.render(p, 0, E.BAR * 64), b = E.render(p, 0, E.BAR * 64);
  ok(eq(a, b), 'probability is deterministic');
  const hits = a.filter(e => e.lane === 2 && e.t % E.BAR === 210).length;
  ok(hits > 16 && hits < 48, `probability 50% plays about half the time (${hits} of 64)`);
}

// ---- "back = shift" warning
{
  const p = E.emptyPattern();
  const set = (li, s) => { p.rows[li].steps = {}; [...s].forEach((c, i) => { if (c === 'x') p.rows[li].steps[i] = E.makeStep(100); }); };
  set(0, 'x..x..x.x..x..x.'); ok(E.backIsShift(p, 0) !== null, 'double tresillo reverses into a shift');
  set(0, 'x..x..x...x.x...'); ok(E.backIsShift(p, 0) !== null, 'son clave reverses into a shift');
  set(0, 'x...x...x...x...'); ok(E.backIsShift(p, 0) !== null, 'four-on-the-floor reverses into a shift');
  set(0, 'x..x...x..x.x...'); ok(E.backIsShift(p, 0) === null, 'rumba clave really changes when reversed');
}

// ---- movable back axis: son clave 3-2 mirrored about step 15 is exactly 2-3
{
  const p = E.emptyPattern();
  for (const i of [0, 3, 6, 10, 12]) p.rows[3].steps[i] = E.makeStep(100);
  p.mobius.cycle = 'backforth'; p.mobius.lanes[3].backAt = 14;
  const B = E.laneVariant(p, 3, 'R').hits.map(h => h.t / 210);
  ok(eq(B, [2, 4, 8, 11, 14]), `son 3-2 about step 15 = son 2-3 (got ${B})`);
  for (let a = 0; a < 16; a++) { p.mobius.lanes[3].backAt = a; const h = E.baseHits(p, 3), len = E.laneGeom(p, 3).len; ok(eq(E.flipBack(E.flipBack(h, len, a * 210), len, a * 210).map(x => x.t), h.map(x => x.t)), `back about step ${a + 1} twice = original`); }
  p.rows[3].steps = {}; for (const i of [0, 3, 6, 8, 11, 14]) p.rows[3].steps[i] = E.makeStep(100);
  p.mobius.lanes[3].backAt = 0;
}

// ---- gap padding follows the pattern's meter (7/8 = 14 16ths)
{
  const p = E.emptyPattern(); p.length16 = 14;
  for (const i of [0, 4, 8]) p.rows[3].steps[i] = E.makeStep(100);
  p.mobius.lanes[3].gaps = true; p.mobius.gapAxis = 4;
  const g = E.flipGaps(p, 3, E.baseHits(p, 3), E.laneGeom(p, 3).len, 'bars');
  ok(g.len % (14 * 210) === 0, `7/8 gap padding lands on whole 7/8 bars (got ${g.len / 210} 16ths)`);
}

// ---- anchors and lane partners
{
  const p = E.normalise(PRESETS[1]);
  ok(E.lanePartner(p, 0) === 2 && E.lanePartner(p, 2) === 0, 'register table pairs Kick and Hat');
  p.mobius.lanes[0].anchor = true;
  ok(E.lanePartner(p, 2) === 2, 'an anchored kick keeps the hat in place too');
}

// ---- library quality: every preset loads, pass B changes something, the kick keeps beat 1
for (const pr of PRESETS) {
  const p = E.normalise(pr), cyc = E.ROLES.map((_, i) => E.laneCycle(p, i));
  ok(!!pr.category && pr.category.includes('\u203a'), `${pr.name}: has a Family \u203a Sub-category`);
  ok(E.FUNCTIONS.includes(E.presetFunction(p)), `${pr.name}: belongs to a function group`);
  const changed = cyc.some(c => { const a = c.segs.find(s => s.kind === 'P'), b = c.segs.find(s => s.kind !== 'P'); return a && b && JSON.stringify(a.hits.map(h => [h.t, h.sound, h.velocity, h.gate])) !== JSON.stringify(b.hits.map(h => [h.t, h.sound, h.velocity, h.gate])); });
  ok(p.mobius.cycle === 'same' || changed, `${pr.name}: pass B differs from pass A`);
  if (p.rows[0].steps[0]) {
    const bar = E.barTicks(p), ev = E.render(p, 0, bar * 8, cyc);
    for (let b = 0; b < 8; b++) ok(ev.some(e => e.t === b * bar && e.sound === 0), `${pr.name}: kick on beat 1 of bar ${b + 1}`);
  }
}

// ---- golden events: the referee for the C++ port
{
  const file = join(here, 'reference', 'events.json');
  const bars = 16, got = {};
  for (const pr of PRESETS) got[pr.name] = E.render(E.normalise(pr), 0, E.BAR * bars).map(e => ({ t: e.t, sub: e.sub, lane: e.lane, sound: e.sound, vel: e.vel, gate: e.gate, kind: e.kind, off: e.off }));
  if (process.argv.includes('--update')) {
    mkdirSync(dirname(file), { recursive: true });
    writeFileSync(file, JSON.stringify({ format: 1, ticksPerQuarter: E.TPB, bars, presets: got }, null, 0) + '\n');
    console.log('wrote', file);
  } else {
    const ref = JSON.parse(readFileSync(file, 'utf8'));
    for (const name of Object.keys(got)) ok(eq(got[name], ref.presets[name]), `golden events: ${name}`);
    ok(Object.keys(ref.presets).length === Object.keys(got).length, 'golden file covers every preset');
  }
}

// ---- the exported preset file the C++ engine and plugin read is up to date
{
  const { exportText } = await import('../tools/export_presets.mjs');
  const onDisk = readFileSync(join(here, '..', 'presets', 'presets.json'), 'utf8');
  ok(onDisk === exportText(), 'presets/presets.json is up to date (run node tools/export_presets.mjs)');
}

console.log(`${checks - fails}/${checks} checks passed`);
process.exit(fails ? 1 : 0);
