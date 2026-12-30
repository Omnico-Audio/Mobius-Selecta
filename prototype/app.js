// Copyright (c) 2026 Omnico Audio. All rights reserved.
// Mobius Selecta — Phase 0 sketch interface and Web Audio playback.
// The interface only draws engine state and turns gestures into pattern edits;
// all musical decisions are in engine.js.
(function () {
  'use strict';
  const E = window.MobiusEngine, PRESETS = window.MOBIUS_PRESETS;
  const $ = id => document.getElementById(id);
  const ROLES = E.ROLES, NL = ROLES.length;
  const COLORS = ['#F09A86', '#EBB487', '#D9C27A', '#B7C784', '#93D8CA', '#93B6DD', '#AECDA4'];
  const KEY = 'mobius.sketch.v1';

  let pat = null, presetIdx = 0, cycles = null, msg = '';
  const sel = Array(NL).fill(0), mutes = new Set(), solos = new Set();
  let ctx = null, master = null, kit = null;
  let playing = false, timer = null, anchorTime = 0, anchorTick = 0, schedTick = 0;
  const lastHat = { v: null }, lastTex = { v: null };
  const HAS_REC = typeof window.MOBIUS_TEXTURE === 'string' && window.MOBIUS_TEXTURE.startsWith('data:audio');

  // ---------------------------------------------------------------- state
  const clone = o => JSON.parse(JSON.stringify(o));
  function rebuild() { cycles = ROLES.map((_, i) => E.laneCycle(pat, i)); }
  function save() { try { localStorage.setItem(KEY, JSON.stringify({ presetIdx, pat, sel })); } catch (e) { /* storage may be unavailable */ } }
  function restore() {
    try {
      const s = JSON.parse(localStorage.getItem(KEY) || 'null');
      if (s && s.pat) { presetIdx = s.presetIdx | 0; pat = E.normalise(s.pat); (s.sel || []).forEach((v, i) => { sel[i] = v | 0; }); return true; }
    } catch (e) { /* ignore */ }
    return false;
  }
  function loadPreset(i) {
    presetIdx = (i + PRESETS.length) % PRESETS.length;
    pat = E.normalise(clone(PRESETS[presetIdx]));
    say('Loaded ' + pat.name + '.');
    afterChange(true);
  }
  function afterChange(full) {
    rebuild(); save();
    if (full) { buildGrid(); syncTop(); }
    drawAll(); buildMobius(); buildMacros(); status();
  }
  function say(s) { msg = s; status(); }

  // ---------------------------------------------------------------- audio: synthesised kit
  function lcg(seed) { let s = seed >>> 0; return () => ((s = (Math.imul(s, 1664525) + 1013904223) >>> 0) / 4294967296) * 2 - 1; }
  function makeBuf(sr, secs, fn) { const n = Math.floor(sr * secs), b = ctx.createBuffer(1, n, sr); fn(b.getChannelData(0), sr, n); return b; }
  function normalize(buf, db) { const d = buf.getChannelData(0); let m = 1e-9; for (let i = 0; i < d.length; i++) m = Math.max(m, Math.abs(d[i])); const g = Math.pow(10, db / 20) / m; for (let i = 0; i < d.length; i++) d[i] *= g; return buf; }
  const ROLE_DB = [-2, -6, -11, -9, -9, -13, -15];
  const SYN_LEN = [0.5, 0.35, 0.18, 0.08, 0.9, 0.22, 0.7];
  // Texture voices: glass chime, kalimba, beating shimmer, pre-swell, low hum, bubble.
  // Each is a few sine partials with its own envelope, so nothing hisses.
  const partials = (d, sr, n, f, P, attack) => { for (let i = 0; i < n; i++) { const t = i / sr; let s = 0; for (const [m, a, dk] of P) s += a * Math.sin(6.2832 * f * m * t) * Math.exp(-t / dk); d[i] = s * Math.min(1, t / attack); } };
  const TEXTURE = [
    (d, sr, n) => partials(d, sr, n, 1046.5, [[1, 1, 0.45], [2.76, 0.35, 0.2], [5.4, 0.12, 0.09]], 0.004),
    (d, sr, n) => partials(d, sr, n, 523.25, [[1, 1, 0.35], [3.01, 0.3, 0.12], [5.97, 0.08, 0.05]], 0.002),
    (d, sr, n) => { for (let i = 0; i < n; i++) { const t = i / sr; d[i] = (Math.sin(6.2832 * 1318.5 * t) + Math.sin(6.2832 * 1324.5 * t) + 0.5 * Math.sin(6.2832 * 1977.8 * t)) * Math.min(1, t / 0.04) * Math.exp(-t / 0.35); } },
    (d, sr, n) => { const up = 0.32; for (let i = 0; i < n; i++) { const t = i / sr, env = t < up ? Math.pow(t / up, 2) : Math.exp(-(t - up) / 0.03); d[i] = (Math.sin(6.2832 * 659.3 * t) + 0.4 * Math.sin(6.2832 * 988 * t)) * env; } },
    (d, sr, n) => { let ph = 0; for (let i = 0; i < n; i++) { const t = i / sr, f = 110 * (1 + 0.004 * Math.sin(6.2832 * 5 * t)); ph += 6.2832 * f / sr; d[i] = (Math.sin(ph) + 0.45 * Math.sin(1.5 * ph) + 0.2 * Math.sin(2 * ph)) * Math.min(1, t / 0.06) * Math.exp(-t / 0.4); } },
    (d, sr, n) => { let ph = 0; for (let i = 0; i < n; i++) { const t = i / sr, f = 380 + 620 * (1 - Math.exp(-t / 0.035)); ph += 6.2832 * f / sr; d[i] = Math.sin(ph) * Math.min(1, t / 0.002) * Math.exp(-t / 0.09); } },
  ];
  const SYN_GEN = [
    (v, sr) => makeBuf(sr, 0.5, (d, sr, n) => { let ph = 0; const f0 = 44 + v * 5, f1 = 150 + v * 22, dk = 0.16 + v * 0.03; for (let i = 0; i < n; i++) { const t = i / sr, f = f0 + (f1 - f0) * Math.exp(-t / 0.03); ph += 6.2832 * f / sr; d[i] = Math.sin(ph) * Math.exp(-t / dk) + (t < 0.004 ? (1 - t / 0.004) * 0.4 : 0); } }),
    (v, sr) => makeBuf(sr, 0.35, (d, sr, n) => { const r = lcg(11 + v); let lp = 0, prev = 0; for (let i = 0; i < n; i++) { const t = i / sr, w = r(); lp += (w - lp) * (0.35 + v * 0.06); const hp = lp - prev; prev = lp; d[i] = hp * 1.6 * Math.exp(-t / (0.09 + v * 0.015)) + Math.sin(6.2832 * (178 + v * 14) * t) * 0.7 * Math.exp(-t / 0.05); } }),
    (v, sr) => makeBuf(sr, 0.18, (d, sr, n) => { const r = lcg(23 + v); let a = 0, b = 0; const dk = 0.022 + v * 0.011; for (let i = 0; i < n; i++) { const t = i / sr, w = r(); const h1 = w - a; a = w; const h2 = h1 - b; b = h1; const met = Math.sign(Math.sin(6.2832 * 3270 * t)) * Math.sign(Math.sin(6.2832 * (5120 + v * 300) * t)); d[i] = (h2 * 0.8 + met * 0.25) * Math.exp(-t / dk); } }),
    (v, sr) => makeBuf(sr, 0.08, (d, sr, n) => { const r = lcg(31 + v); for (let i = 0; i < n; i++) { const t = i / sr; d[i] = Math.sin(6.2832 * (1650 + v * 140) * t) * Math.exp(-t / 0.012) + Math.sin(6.2832 * (520 + v * 40) * t) * 0.5 * Math.exp(-t / 0.018) + r() * 0.5 * Math.exp(-t / 0.002); } }),
    (v, sr) => makeBuf(sr, 0.9, (d, sr, n) => { const f = 290 + v * 45, P = [[1, 1, 0.35], [2.76, 0.55, 0.18], [5.4, 0.3, 0.09], [8.93, 0.14, 0.05]]; for (let i = 0; i < n; i++) { const t = i / sr; let s = 0; for (const [m, a, dk] of P) s += a * Math.sin(6.2832 * f * m * t) * Math.exp(-t / dk); d[i] = s * Math.min(1, t / 0.0015); } }),
    (v, sr) => makeBuf(sr, 0.22, (d, sr, n) => { const r = lcg(41 + v); let a = 0; const at = 0.012 + v * 0.004, dk = 0.05 + v * 0.012; for (let i = 0; i < n; i++) { const t = i / sr, w = r(); const h = w - a; a = w * 0.6; d[i] = h * Math.min(1, t / at) * Math.exp(-Math.max(0, t - at) / dk) * (0.7 + 0.3 * Math.sin(6.2832 * 38 * t)); } }),
    // Texture: six short tonal colours, no broadband noise (placeholder until a recording is loaded).
    (v, sr) => makeBuf(sr, 1.0, (d, sr, n) => TEXTURE[v](d, sr, n)),
  ];
  function ensureAudio() {
    if (ctx) return;
    ctx = new (window.AudioContext || window.webkitAudioContext)();
    const comp = ctx.createDynamicsCompressor();
    comp.threshold.value = -10; comp.ratio.value = 3; comp.attack.value = 0.003; comp.release.value = 0.15;
    master = ctx.createGain(); master.gain.value = 0.9; master.connect(comp); comp.connect(ctx.destination);
    kit = SYN_GEN.map((g, li) => Array.from({ length: 6 }, (_, v) => normalize(g(v, ctx.sampleRate), ROLE_DB[li] - v * 0.6)));
    // Texture s1 is the recorded texture sample when the page carries one; the tonal
    // voices move to s2-s6. Until it decodes, s1 plays the first tonal voice.
    if (HAS_REC) {
      kit[6] = [kit[6][0], kit[6][0], kit[6][1], kit[6][2], kit[6][3], kit[6][4]];
      try {
        const bin = atob(window.MOBIUS_TEXTURE.split(',')[1]), bytes = new Uint8Array(bin.length);
        for (let i = 0; i < bin.length; i++) bytes[i] = bin.charCodeAt(i);
        ctx.decodeAudioData(bytes.buffer).then(buf => {
          // peak-normalise to -12 dBFS so it sits behind the drums like the other textures
          let m = 1e-9; for (let c = 0; c < buf.numberOfChannels; c++) { const d = buf.getChannelData(c); for (let i = 0; i < d.length; i++) m = Math.max(m, Math.abs(d[i])); }
          const g = Math.pow(10, -12 / 20) / m; for (let c = 0; c < buf.numberOfChannels; c++) { const d = buf.getChannelData(c); for (let i = 0; i < d.length; i++) d[i] *= g; }
          kit[6][0] = buf; drawAll();
        }).catch(() => say('The texture sample could not be decoded in this browser; s1 plays a synth texture instead.'));
      } catch (e) { /* keep the synth texture */ }
    }
  }
  const FADE = 0.008; // every hit ends with an 8 ms linear fade, wherever it stops
  function playBuf(buf, when, vel, gate) {
    const src = ctx.createBufferSource(), g = ctx.createGain();
    src.buffer = buf; src.connect(g); g.connect(master);
    const peak = Math.pow(vel / 127, 1.6) * 0.95, dur = Math.max(0.02, buf.duration * Math.min(1, gate / 100));
    g.gain.setValueAtTime(peak, when);
    g.gain.setValueAtTime(peak, Math.max(when, when + dur - FADE));
    g.gain.linearRampToValueAtTime(0, when + dur);
    src.start(when, 0, dur);
    return { g, end: when + dur };
  }
  function audible(lane) { return !mutes.has(lane) && (!solos.size || solos.has(lane)); }
  function playEvent(e, when) {
    if (!audible(e.lane)) return;
    const [k, n] = e.sub.split('/').map(Number);
    const t = when + (k / n) * e.span * tickSec();
    if (e.sound === 2 && lastHat.v && lastHat.v.end > t) { // closed hats cut each other, with the same fade
      try { lastHat.v.g.gain.cancelScheduledValues(t); lastHat.v.g.gain.setValueAtTime(lastHat.v.g.gain.value || 0.5, t); lastHat.v.g.gain.linearRampToValueAtTime(0, t + FADE); } catch (x) { /* already ended */ }
    }
    if (e.sound === 6 && lastTex.v && lastTex.v.end > t) { // a new texture hit fades out the last one
      try { lastTex.v.g.gain.cancelScheduledValues(t); lastTex.v.g.gain.setValueAtTime(lastTex.v.g.gain.value || 0.3, t); lastTex.v.g.gain.linearRampToValueAtTime(0, t + 0.06); } catch (x) { /* already ended */ }
    }
    const v = playBuf(kit[e.sound][sel[e.sound]], Math.max(ctx.currentTime + 0.002, t), e.vel, e.gate);
    if (e.sound === 2) lastHat.v = v;
    if (e.sound === 6) lastTex.v = v;
  }

  // ---------------------------------------------------------------- transport
  const tickSec = () => 60 / pat.bpm / E.TPB;
  const tickToTime = T => anchorTime + (T - anchorTick) * tickSec();
  function schedule() {
    const ahead = ctx.currentTime + 0.12, aheadTick = anchorTick + Math.floor((ahead - anchorTime) / tickSec());
    if (aheadTick <= schedTick) return;
    for (const e of E.render(pat, schedTick, aheadTick, cycles)) playEvent(e, tickToTime(e.t + e.off));
    schedTick = aheadTick;
  }
  function start() {
    ensureAudio(); ctx.resume();
    playing = true; anchorTime = ctx.currentTime + 0.08; anchorTick = 0; schedTick = 0;
    timer = setInterval(schedule, 25); schedule();
    $('play').textContent = '[ STOP ]'; $('play').classList.add('on'); $('play').setAttribute('aria-pressed', 'true');
    requestAnimationFrame(frame);
  }
  function stop() {
    playing = false; clearInterval(timer);
    $('play').textContent = '[ PLAY ]'; $('play').classList.remove('on'); $('play').setAttribute('aria-pressed', 'false');
    $('playhead').style.display = 'none'; setLamp('P'); posTick = 0; updateViews(0, true); status();
  }
  function setTempo(bpm) {
    bpm = Math.max(60, Math.min(200, bpm | 0 || 120));
    if (playing) { anchorTime = tickToTime(schedTick); anchorTick = schedTick; }
    pat.bpm = bpm; save();
  }
  function refLane() {
    let best = -1;
    pat.mobius.lanes.forEach((L, i) => { if (best < 0 && !L.anchor && Object.keys(pat.rows[i].steps).length) best = i; });
    return best < 0 ? 0 : best;
  }
  const KIND = { P: 'as written', I: 'flipped', R: 'backwards', RI: 'flipped + back', PI: 'both layered' };
  function setLamp(kind) {
    const b = kind !== 'P';
    $('lamp').textContent = b ? 'pass ▼ B · ' + KIND[kind] : 'pass ▲ A';
    $('lamp').classList.toggle('b', b);
  }
  let posTick = 0;
  function frame() {
    if (!playing) return;
    posTick = Math.max(0, anchorTick + (ctx.currentTime - (ctx.outputLatency || 0) - anchorTime) / tickSec());
    const li = refLane(), pa = E.passAt(pat, li, Math.floor(posTick), cycles), g = E.laneGeom(pat, li);
    setLamp(pa.kind);
    updateViews(Math.floor(posTick), false);
    const ph = $('playhead'), tr = document.querySelector('.track');
    if (tr) {
      const frac = (pa.offset % g.len) / g.len, lw = tr.getBoundingClientRect().left - $('grid').getBoundingClientRect().left;
      ph.style.display = 'block'; ph.style.left = (lw + frac * tr.clientWidth) + 'px';
    }
    status();
    requestAnimationFrame(frame);
  }

  // ---------------------------------------------------------------- grid
  const laneEls = [];
  function buildGrid() {
    const n = pat.length16;
    $('nums').innerHTML = Array.from({ length: n }, (_, i) => `<div class="${i % 4 === 0 ? 'b' : ''}" style="left:${(i + 0.5) / n * 100}%">${i + 1}</div>`).join('');
    $('lanes').innerHTML = ''; laneEls.length = 0;
    ROLES.forEach((role, li) => {
      const el = document.createElement('div');
      el.className = 'lane'; el.style.setProperty('--c', COLORS[li]);
      el.innerHTML = `<div class="lname"><span class="mk"></span><span class="nm">${role}</span><span class="rs"></span>
        <span class="lb"><button data-a="prev" title="Previous sound for this lane">‹</button><button data-a="next" title="Next sound for this lane">›</button><button data-a="L" title="Anchor: this lane never flips (L = lock against changes)">L</button><button data-a="M" title="Mute this lane">M</button><button data-a="S" title="Solo this lane">S</button></span></div>
        <div class="tracks"><div class="track" aria-label="${role} steps"></div><div class="ghost"><span class="glab"></span></div></div>`;
      $('lanes').appendChild(el);
      const tr = el.querySelector('.track');
      laneEls.push({ el, tr, gh: el.querySelector('.ghost'), rs: el.querySelector('.rs'), lb: el.querySelector('.lb') });
      el.querySelector('.lb').addEventListener('click', ev => { const b = ev.target.closest('button'); if (b) laneButton(li, b.dataset.a); });
      bindTrack(li, tr);
    });
  }
  function laneButton(li, a) {
    if (a === 'prev' || a === 'next') { sel[li] = (sel[li] + (a === 'next' ? 1 : 5)) % 6; save(); drawPools(); drawLane(li); if (ctx) audition(li); return; }
    if (a === 'L') { const L = pat.mobius.lanes[li]; L.anchor = !L.anchor; say(ROLES[li] + (L.anchor ? ' is anchored: it never flips.' : ' flips again.')); afterChange(); return; }
    const set = a === 'M' ? mutes : solos;
    set.has(li) ? set.delete(li) : set.add(li); drawLane(li);
  }
  function ringSteps(li, hit, hits, len) {
    const g = E.laneGeom(pat, li), stepSec = g.res * tickSec();
    const soundSec = kit && kit[hit.sound] ? kit[hit.sound][sel[hit.sound]].duration : (hit.sound === 6 && HAS_REC && sel[6] === 0 ? 6.4 : SYN_LEN[hit.sound]);
    const nat = soundSec * Math.min(1, hit.gate / 100) / stepSec;
    const later = hits.filter(h => h.t > hit.t && h.sound === hit.sound).map(h => h.t);
    const next = (later.length ? later[0] : len + (hits.find(h => h.sound === hit.sound) || hit).t) - hit.t;
    return Math.max(0, Math.min(nat, next / g.res));
  }
  // What each lane shows: pass A as written, or the pass it is playing right now.
  // While playing, a lane on a flipped pass draws that pass and marks what differs from A.
  const SHORT_ROLE = ['K', 'Sn', 'H', 'R', 'T', 'Sh', 'Tx'];
  const views = Array.from({ length: NL }, () => ({ kind: 'P', key: 'P' }));
  let showB = false;
  function viewFor(li, T) {
    const g = E.laneGeom(pat, li), L = pat.mobius.lanes[li];
    if (L.anchor || !Object.keys(pat.rows[li].steps).length) return { kind: 'P', key: 'P' };
    if (playing) {
      const pa = E.passAt(pat, li, T, cycles), barOff = Math.floor(pa.offset / g.len);
      const si = cycles[li].segs.indexOf(pa.seg);
      return { kind: pa.kind, seg: pa.seg, barOff, nBars: Math.max(1, Math.round(pa.seg.len / g.len)), key: pa.kind + ':' + si + ':' + barOff };
    }
    if (showB && !L.anchor) {
      const seg = cycles[li].segs.find(x => x.kind !== 'P');
      if (seg) return { kind: seg.kind, seg, barOff: 0, nBars: Math.max(1, Math.round(seg.len / g.len)), key: 'show:' + seg.kind };
    }
    return { kind: 'P', key: 'P' };
  }
  const diamond = (cls, color, x, sz, top, extra = '') => `<div class="${cls}" style="--c:${color};left:calc(${x}% - ${sz * 0.36}px);top:${top - sz * 0.36}px;width:${sz * 0.72}px;height:${sz * 0.72}px"${extra}></div>`;
  function drawLane(li) {
    const { tr, gh, rs, lb, el } = laneEls[li], g = E.laneGeom(pat, li), n = g.n, L = pat.mobius.lanes[li], v = views[li];
    const onB = v.kind !== 'P';
    el.classList.toggle('anch', L.anchor);
    el.classList.toggle('onB', onB);
    lb.querySelector('[data-a=L]').classList.toggle('on', L.anchor);
    lb.querySelector('[data-a=M]').classList.toggle('on', mutes.has(li));
    lb.querySelector('[data-a=S]').classList.toggle('on', solos.has(li));
    rs.textContent = onB ? 'B \u00b7 ' + KIND[v.kind] + (v.nBars > 1 ? ' \u00b7 bar ' + (v.barOff + 1) + '/' + v.nBars : '') : pat.rows[li].res + ' \u00b7 s' + (sel[li] + 1);
    const A = E.baseHits(pat, li);
    let html = '';
    for (let i = 0; i < n; i++) html += `<div class="st ${i % 4 === 0 ? 'b' : ''}" style="left:${(i + 0.5) / n * 100}%"></div>`;
    const xOf = t => (t / g.res + 0.5) / n * 100;
    if (!onB) {
      for (const h of A) {
        const sz = 7 + h.velocity / 127 * 9, ring = ringSteps(li, h, A, g.len);
        if (ring > 0.6) html += `<div class="tr" style="left:${xOf(h.t)}%;width:${ring / n * 100}%"></div>`;
        html += diamond('hit' + (h.accent ? ' acc' : ''), COLORS[li], xOf(h.t), sz, 20);
      }
    } else {
      // the bar of the flipped pass that is playing, compared hit by hit with pass A
      const off = v.barOff * g.len;
      const B = v.seg.hits.filter(h => h.t >= off && h.t < off + g.len).map(h => ({ ...h, t: h.t - off }));
      const aAt = new Map(A.map(h => [h.t, h])), bAt = new Set(B.map(h => h.t));
      v.changed = B.length !== A.length || B.some(h => { const a = aAt.get(h.t); return !a || h.layer || h.sound !== li || a.velocity !== h.velocity || a.accent !== h.accent || a.gate !== h.gate; });
      for (const h of B) {
        const a = aAt.get(h.t), eff = x => x.velocity + (x.accent ? 20 : 0), sz = 7 + Math.min(127, eff(h)) / 127 * 9;
        let cls = 'hit';
        if (!a || h.layer) cls += ' new';
        else if (h.sound !== li) cls += ' swap';
        if (a && Math.abs(eff(a) - eff(h)) >= 6) html += diamond('was', COLORS[li], xOf(h.t), 7 + Math.min(127, eff(a)) / 127 * 9, 20, ' title="was this loud on pass A"');
        const ring = ringSteps(li, h, B, g.len);
        if (ring > 0.6) html += `<div class="tr" style="--c:${COLORS[h.sound]};left:${xOf(h.t)}%;width:${ring / n * 100}%"></div>`;
        html += diamond(cls, COLORS[h.sound], xOf(h.t), sz, 20, h.sound !== li ? ` title="plays the ${ROLES[h.sound]} sound"` : '');
        if (h.sound !== li) html += `<div class="sw" style="--c:${COLORS[h.sound]};left:${xOf(h.t)}%">${SHORT_ROLE[h.sound]}</div>`;
      }
      for (const a of A) if (!bAt.has(a.t)) html += `<div class="gone" style="left:${xOf(a.t)}%" title="moved away on this pass">\u00d7</div>`;
    }
    if (onB && !v.changed) rs.textContent += ' \u00b7 same';
    tr.innerHTML = html;
    // ghost row: the other side of the strip (pass B while A plays, pass A while B plays)
    let gHtml = '', lab = '';
    const empty = !Object.keys(pat.rows[li].steps).length;
    if (onB) {
      for (const h of A) gHtml += diamond('gh', COLORS[li], xOf(h.t), 5 + h.velocity / 127 * 7, 8);
      lab = 'A as written';
    } else {
      const seg = cycles[li].segs.find(x => x.kind !== 'P');
      if (seg && !L.anchor && !empty) {
        for (const h of seg.hits) if (h.t < g.len) gHtml += diamond('gh', COLORS[h.sound], xOf(h.t), 5 + h.velocity / 127 * 7, 8, ` title="${ROLES[h.sound]}"`);
        lab = 'B ' + KIND[seg.kind] + (seg.len !== g.len ? ' \u00b7 ' + (+(seg.len / E.barTicks(pat)).toFixed(2)) + ' bars' : '');
      } else if (L.anchor && !empty) lab = 'anchored';
    }
    gh.innerHTML = `<span class="glab">${lab}</span>` + gHtml;
  }
  // Recomputes every lane's view; redraws only lanes whose view changed, and flashes a
  // lane at the moment it twists.
  function updateViews(T, force) {
    for (let li = 0; li < NL; li++) {
      const v = viewFor(li, T), old = views[li];
      if (!force && v.key === old.key) continue;
      const twisted = playing && old.kind !== v.kind && Object.keys(pat.rows[li].steps).length && !pat.mobius.lanes[li].anchor;
      views[li] = v; drawLane(li);
      if (twisted && (v.changed || old.changed)) { const el = laneEls[li].el; el.classList.remove('twist'); void el.offsetWidth; el.classList.add('twist'); }
    }
  }
  function drawAll() { updateViews(Math.floor(posTick), true); }

  // After an edit, say plainly if this lane still sounds the same on pass B, and why.
  function laneChanges(li) {
    const c = cycles[li], a = c.segs.find(x => x.kind === 'P'), key = h => [h.t, h.sound, h.velocity, h.accent, h.gate].join();
    return c.segs.some(x => x.kind !== 'P' && (x.len !== a.len || x.hits.map(key).join('|') !== a.hits.map(key).join('|')));
  }
  function explainLane(li) {
    if (!Object.keys(pat.rows[li].steps).length || pat.mobius.cycle === 'same' || laneChanges(li)) return '';
    const L = pat.mobius.lanes[li], hasR = (E.CYCLES[pat.mobius.cycle] || []).some(k => k.includes('R')), hasI = (E.CYCLES[pat.mobius.cycle] || []).some(k => k.includes('I'));
    if (L.anchor) return ` ${ROLES[li]} is anchored, so it never flips: press L on the lane to let it.`;
    if (hasR && L.back && E.backIsShift(pat, li) === 0) return ` Played backwards, ${ROLES[li]} comes out the same; move its mirror step (right-click BACK) or add an off-beat hit.`;
    const offI = L.vel === 'off' && !L.lane && !L.rests && !L.gaps && !L.rings;
    if (hasI && offI && (!hasR || !L.back)) return ` ${ROLES[li]} doesn\u2019t change on pass B: all its flips are off in the lane table below.`;
    if (hasR && !hasI && !L.back) return ` ${ROLES[li]} doesn\u2019t change on pass B: its BACK is off in the lane table below.`;
    return ` ${ROLES[li]} sounds the same on pass B with these settings; try another flip in the lane table below.`;
  }

  function bindTrack(li, tr) {
    let drag = null;
    const stepAt = ev => { const r = tr.getBoundingClientRect(), n = E.laneGeom(pat, li).n; return Math.max(0, Math.min(n - 1, Math.floor((ev.clientX - r.left) / r.width * n))); };
    tr.addEventListener('pointerdown', ev => {
      if (ev.button !== 0) return;
      const s = stepAt(ev), steps = pat.rows[li].steps;
      if (views[li].kind !== 'P') say(ROLES[li] + ' is showing pass B: edits change pass A, the written pattern, and pass B follows.');
      const existed = !!steps[s];
      if (!existed) steps[s] = E.makeStep(100);
      drag = { s, y: ev.clientY, v0: steps[s].velocity, moved: false, existed };
      tr.setPointerCapture(ev.pointerId);
      if (!existed) { rebuild(); drawAll(); }
    });
    tr.addEventListener('pointermove', ev => {
      if (!drag) return;
      const dy = drag.y - ev.clientY;
      if (Math.abs(dy) > 3) drag.moved = true;
      if (!drag.moved) return;
      const st = pat.rows[li].steps[drag.s];
      st.velocity = Math.max(1, Math.min(127, Math.round(drag.v0 + dy * (ev.shiftKey ? 0.25 : 1))));
      rebuild(); drawAll(); say(ROLES[li] + ' step ' + (drag.s + 1) + ': velocity ' + st.velocity + '.');
    });
    const end = () => {
      if (!drag) return;
      let m = '';
      if (!drag.moved && drag.existed) { delete pat.rows[li].steps[drag.s]; m = ROLES[li] + ' step ' + (drag.s + 1) + ' removed.'; }
      else if (!drag.moved) m = ROLES[li] + ' step ' + (drag.s + 1) + ' added.';
      else m = msg;
      drag = null; rebuild(); say(m + explainLane(li)); afterChange();
    };
    tr.addEventListener('pointerup', end); tr.addEventListener('pointercancel', end);
    tr.addEventListener('contextmenu', ev => {
      ev.preventDefault();
      const s = stepAt(ev), st = pat.rows[li].steps[s];
      if (!st) return;
      st.accent = !st.accent; rebuild(); say(ROLES[li] + ' step ' + (s + 1) + (st.accent ? ' accented.' : ': accent off.') + explainLane(li)); afterChange();
    });
  }

  // ---------------------------------------------------------------- Möbius section
  const CYCLE_TIPS = {
    same: 'The loop repeats as written: Möbius off',
    mobius: 'Pass A as written, pass B flipped: the Möbius loop',
    backforth: 'Pass A as written, pass B backwards (like Bach\u2019s Crab Canon)',
    upsideback: 'Pass A as written, pass B flipped and backwards',
    all4: 'Four passes: as written, backwards, flipped, then flipped and backwards',
    layer: 'Every pass plays the phrase and its flip together',
  };
  const VEL_MODES = ['range', 'axis', 'rank', 'off'];
  const VEL_TIPS = { range: 'Loud becomes soft within this lane\u2019s own range', axis: 'Mirror about the VEL AXIS macro', rank: 'Mirror the lane\u2019s own loudness levels: loudest becomes quietest', off: 'Velocity doesn\u2019t flip' };
  const GAP_MODES = ['off', 'bars', 'run', 'fit'];
  const GAP_TIPS = { off: 'Gaps between hits don\u2019t change', bars: 'Mirror the gaps on the note-value ladder; pass B is padded to whole bars', run: 'Mirror the gaps and let pass B run at its new length', fit: 'Mirror the gaps, then squeeze pass B back into the loop (the axis has little effect here)' };
  function chip(label, on, tip, fn) { const b = document.createElement('button'); b.textContent = '[' + label + ']'; if (on) b.classList.add('on'); b.title = tip; b.onclick = ev => fn(ev); return b; }
  function buildMobius() {
    const m = pat.mobius;
    const cyc = $('cycle'); cyc.innerHTML = '';
    for (const k of Object.keys(E.CYCLES)) cyc.appendChild(chip(E.CYCLE_NAMES[k], m.cycle === k, CYCLE_TIPS[k], () => { m.cycle = k; say('Cycle: ' + E.CYCLE_NAMES[k] + '.'); afterChange(); }));
    const ev = $('every'); ev.innerHTML = '';
    for (const k of [1, 2, 4]) ev.appendChild(chip(k === 1 ? '1 pass' : k + ' passes', m.every === k && !m.turn, 'Each pass of the cycle plays this many times (2 passes: A A B B)', () => { m.every = k; m.turn = false; afterChange(); }));
    for (const k of [4, 8]) ev.appendChild(chip('last of ' + k, m.every === k && !!m.turn, 'The flip plays only on the last pass of ' + k + ' (A A A B), like a turnaround bar', () => { m.every = k; m.turn = true; afterChange(); }));
    const tb = $('table'); tb.innerHTML = '';
    tb.appendChild(chip('kick↔hat', m.laneTable === 'register', 'Lane flip pairs: Kick\u2194Hat, Snare\u2194Rim, Tom/Bell\u2194Shaker', () => { m.laneTable = 'register'; afterChange(); }));
    tb.appendChild(chip('kick↔tom', m.laneTable === 'subtle', 'Lane flip pairs: Kick\u2194Tom/Bell, Snare\u2194Rim, Hat\u2194Shaker', () => { m.laneTable = 'subtle'; afterChange(); }));
    const mx = $('matrix'); mx.innerHTML = '';
    for (const h of ['LANE', 'ANCHOR', 'VELOCITY', 'LANE FLIP', 'RESTS', 'BACK', 'RINGS', 'GAPS']) { const d = document.createElement('div'); d.className = 'hd'; d.textContent = h; mx.appendChild(d); }
    m.lanes.forEach((L, li) => {
      const d = document.createElement('div'); d.className = 'ln'; d.innerHTML = `<span class="mk" style="--c:${COLORS[li]};background:${COLORS[li]}"></span>${ROLES[li]}`; mx.appendChild(d);
      const add = b => { mx.appendChild(b); if (L.anchor && b.dataset.k !== 'anchor') b.disabled = true; };
      const t = (k, label, tip) => { const b = chip(label, !!L[k], tip, () => { L[k] = !L[k]; afterChange(); }); b.dataset.k = k; return b; };
      add(t('anchor', L.anchor ? 'on' : 'off', 'An anchored lane never flips and keeps its lane partner in place'));
      add(chip(L.vel, L.vel !== 'off', VEL_TIPS[L.vel] + '. Click to change.', () => { L.vel = VEL_MODES[(VEL_MODES.indexOf(L.vel) + 1) % VEL_MODES.length]; afterChange(); }));
      const partner = E.LANE_TABLES[m.laneTable][li];
      add(t('lane', L.lane ? '→ ' + ROLES[partner].toLowerCase() : 'off', 'Pass B plays this lane on its partner\u2019s sound (' + ROLES[partner] + ')'));
      add(t('rests', L.rests ? 'on' : 'off', 'Pass B plays in this lane\u2019s gaps instead of its hits, never more hits than written'));
      const bk = chip(L.back ? 'on @' + ((L.backAt | 0) + 1) : 'off', L.back, 'Plays backwards in cycles that include back, mirrored about step ' + ((L.backAt | 0) + 1) + '. Click: on/off. Right-click or Shift-click: move the mirror step (step 1 keeps beats 1 and 3; on step 15, son clave 3-2 becomes 2-3).', ev => {
        if (ev && ev.shiftKey && L.back) { L.backAt = ((L.backAt | 0) + 1) % E.laneGeom(pat, li).n; afterChange(); return; }
        L.back = !L.back; afterChange();
      });
      bk.dataset.k = 'back';
      bk.addEventListener('contextmenu', ev => { ev.preventDefault(); if (!L.back) return; L.backAt = ((L.backAt | 0) + 1) % E.laneGeom(pat, li).n; say(ROLES[li] + ' plays backwards about step ' + (L.backAt + 1) + '.'); afterChange(); });
      add(bk);
      add(t('rings', L.rings ? 'on' : 'off', 'Long notes become short and short become long (uses each hit\u2019s gate)'));
      add(chip(L.gaps ? L.gapLen : 'off', L.gaps, GAP_TIPS[L.gaps ? L.gapLen : 'off'] + '. Click to change.', () => {
        const cur = L.gaps ? L.gapLen : 'off', nx = GAP_MODES[(GAP_MODES.indexOf(cur) + 1) % GAP_MODES.length];
        if (nx === 'off') L.gaps = false; else { L.gaps = true; L.gapLen = nx; }
        afterChange();
      }));
    });
    // warnings
    const w = [];
    const hasR = (E.CYCLES[m.cycle] || []).some(k => k.includes('R'));
    m.lanes.forEach((L, li) => {
      if (hasR && L.back && !L.anchor) { const k = E.backIsShift(pat, li); if (k === 0) w.push(`${ROLES[li]}: backwards is identical, so this lane won't change.`); else if (k !== null) w.push(`${ROLES[li]}: backwards is the same pattern shifted by ${k} step${k === 1 ? '' : 's'}` + (m.lanes.some(x => x.anchor) ? ', heard as a new grouping against the anchored lanes.' : '.')); }
      const ap = Math.max(...cycles[li].segs.map(s => s.approx || 0));
      if (ap) w.push(`${ROLES[li]}: ${ap} gap${ap > 1 ? 's' : ''} rounded to the nearest note value.`);
    });
    $('warn').textContent = w.join(' ');
  }

  // ---------------------------------------------------------------- macros
  const SHORT = ['16th', 'd.16th', '8th', 'd.8th', 'quarter', 'd.quarter', 'half', 'd.half', 'whole', 'd.whole', '2 bars'];
  const ladderLabel = a => a % 1 ? SHORT[Math.floor(a)] + '|' + SHORT[Math.ceil(a)] : SHORT[a];
  const MACROS = [
    { k: 'twist', n: 'TWIST', min: 0, max: 100, step: 1, def: 100, fmt: v => v + '%', tip: 'How many hits flip on pass B. The seed decides which, and the same hits flip every time.' },
    { k: 'blend', n: 'BLEND', min: 0, max: 100, step: 1, def: 0, fmt: v => v + '%', tip: 'Plays the flipped hits on top of pass A too, quieter: the source video\u2019s \u201cM\u00f6bius accents\u201d.' },
    { k: 'density', n: 'REST DENSITY', min: 0, max: 100, step: 1, def: 50, fmt: v => v + '%', tip: 'For lanes with RESTS on: how much of the gap space pass B fills, never more hits than written.' },
    { k: 'velAxis', n: 'VEL AXIS', min: 1, max: 127, step: 1, def: 64, fmt: v => String(v), tip: 'For lanes whose velocity mode is axis: the level that stays put. Further from the middle is more dramatic.' },
    { k: 'gapAxis', n: 'GAP AXIS', min: 0, max: 10, step: 0.5, def: 3.5, fmt: ladderLabel, tip: 'For lanes with GAPS on: the note value that stays put. Toward shorter notes, pass B gets shorter and busier.' },
  ];
  function buildMacros() {
    const root = $('macros'); root.innerHTML = '';
    for (const M of MACROS) {
      const v = pat.mobius[M.k], d = document.createElement('div');
      d.className = 'mac'; d.title = M.tip + ' Double-click to reset.';
      d.innerHTML = `<div class="hd"><span class="lab">${M.n}</span><span class="v">${M.fmt(v)}</span></div><input type="range" min="${M.min}" max="${M.max}" step="${M.step}" value="${v}" aria-label="${M.n}">`;
      const inp = d.querySelector('input'), out = d.querySelector('.v');
      const fill = () => inp.style.setProperty('--a', ((inp.value - M.min) / (M.max - M.min) * 100) + '%');
      fill();
      inp.oninput = () => { pat.mobius[M.k] = +inp.value; out.textContent = M.fmt(+inp.value); fill(); rebuild(); drawAll(); status(); save(); };
      inp.onchange = () => buildMobius();
      inp.ondblclick = () => { inp.value = M.def; inp.oninput(); buildMobius(); };
      root.appendChild(d);
    }
  }

  // ---------------------------------------------------------------- kit
  function audition(li) { ensureAudio(); ctx.resume(); playBuf(kit[li][sel[li]], ctx.currentTime + 0.01, 110, 100); }
  function drawPools() {
    const root = $('pools'); root.innerHTML = '';
    ROLES.forEach((role, li) => {
      const d = document.createElement('div'); d.className = 'pool';
      d.innerHTML = `<span class="mk" style="background:${COLORS[li]}"></span><span class="nm">${role}</span><div class="chips"></div>`;
      const ch = d.querySelector('.chips');
      for (let v = 0; v < 6; v++) {
        const rec = li === 6 && v === 0 && HAS_REC; const b = document.createElement('button'); b.textContent = rec ? 'rec' : 's' + (v + 1); b.title = rec ? 'Use the recorded texture sample (click to hear it)' : 'Use synth sound ' + (v + 1) + ' for ' + role + ' (click to hear it)';
        if (sel[li] === v) b.setAttribute('aria-current', 'true');
        b.onclick = () => { sel[li] = v; save(); drawPools(); drawLane(li); audition(li); };
        ch.appendChild(b);
      }
      root.appendChild(d);
    });
  }

  // ---------------------------------------------------------------- top rows and status
  function syncTop() {
    $('bpm').value = pat.bpm; $('swing').value = pat.swing; $('swingV').textContent = pat.swing; $('seed').value = pat.seed;
    $('preset').value = presetIdx;
    const sub = (pat.category || pat.family || '').split('›').pop().trim();
    $('family').textContent = [sub, pat.origin].filter(Boolean).join(' · ');
    $('family').title = [pat.category, pat.origin, pat.utility && ('Pass B: ' + pat.utility), pat.keyRecord && ('Key record: ' + pat.keyRecord)].filter(Boolean).join('\n');
  }
  function status() {
    const parts = [];
    if (playing) {
      const T = Math.floor(posTick), li = refLane(), pa = E.passAt(pat, li, T, cycles);
      const bar = E.barTicks(pat);
      parts.push(`BAR <b>${Math.floor(T / bar) + 1}</b>`, `STEP <b>${Math.floor((T % bar) / E.STEP16) + 1}</b>`, `PASS <b>${pa.kind === 'P' ? 'A' : 'B'}</b> ${KIND[pa.kind]}`);
    } else parts.push('Press [ PLAY ] or Space. Arrow keys change preset.');
    const onB = views.map((v, i) => v.kind !== 'P' && v.changed ? ROLES[i] : null).filter(Boolean);
    if (onB.length) parts.push(`ON B <b>${onB.join(', ')}</b>`);
    parts.push(`<span>${E.describe(pat)}</span>`);
    if (msg) parts.push(`<span id="msg">${msg}</span>`);
    $('status').innerHTML = parts.map(p => p.startsWith('<span') ? p : `<span>${p}</span>`).join('');
  }

  // ---------------------------------------------------------------- wiring
  function init() {
    // Presets are grouped by what pass B does; each option also names the style.
    // Within a group: the one-idea demos first, then the styles in library order.
    const esc = t => String(t).replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
    const groups = new Map(E.FUNCTIONS.map(f => [f, []]));
    PRESETS.forEach((p, i) => groups.get(E.presetFunction(E.normalise(p))).push(i));
    const style = p => (p.category || '').startsWith('Start here') ? 'demo' : (p.category || '').split('\u203a').pop().trim();
    $('preset').innerHTML = [...groups].filter(([, idx]) => idx.length).map(([fn, idx]) => `<optgroup label="${esc(fn)}">` + idx.map(i => `<option value="${i}">${esc(PRESETS[i].name)} \u00b7 ${esc(style(PRESETS[i]))}</option>`).join('') + '</optgroup>').join('');
    if (restore()) { afterChange(true); say('Restored your last session.'); } else loadPreset(+$('preset').options[0].value);
    drawPools();
    $('play').onclick = () => playing ? stop() : start();
    $('showB').onclick = () => { showB = !showB; $('showB').classList.toggle('on', showB); $('showB').setAttribute('aria-pressed', String(showB)); say(showB ? 'Showing pass B: rings mark new hits, \u00d7 marks hits that moved away, dashed outlines show the old loudness.' : 'Showing pass A.'); updateViews(0, true); status(); };
    const menuOrder = () => [...$('preset').options].map(o => +o.value);
    const step = d => { const o = menuOrder(), k = o.indexOf(presetIdx); loadPreset(o[(k + d + o.length) % o.length]); };
    $('prev').onclick = () => step(-1);
    $('next').onclick = () => step(1);
    $('preset').onchange = e => loadPreset(+e.target.value);
    $('reload').onclick = () => loadPreset(presetIdx);
    $('clear').onclick = () => { pat.rows.forEach(r => { r.steps = {}; }); say('Cleared every lane.'); afterChange(); };
    $('bpm').onchange = e => { setTempo(+e.target.value); $('bpm').value = pat.bpm; };
    $('swing').oninput = e => { pat.swing = +e.target.value; $('swingV').textContent = pat.swing; save(); };
    $('seed').onchange = e => { pat.seed = (+e.target.value) >>> 0; say('Seed ' + pat.seed + '.'); afterChange(); };
    $('random').onclick = () => { pat.seed = Math.floor(Math.random() * 1e6); $('seed').value = pat.seed; say('New seed ' + pat.seed + ': different hits flip and rests land elsewhere.'); afterChange(); };
    document.addEventListener('keydown', e => {
      if (e.target.closest && e.target.closest('input,select,textarea')) return;
      if (e.code === 'Space') { e.preventDefault(); playing ? stop() : start(); }
      else if (e.key === 'ArrowLeft') step(-1);
      else if (e.key === 'ArrowRight') step(1);
    });
  }
  init();
})();
