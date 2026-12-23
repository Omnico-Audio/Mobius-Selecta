// SPDX-License-Identifier: AGPL-3.0-or-later
// Assembles prototype/index.html from index.src.html, engine.js, presets.js and app.js.
// Run: node tools/build_prototype.mjs
import { readFileSync, writeFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
const d = join(dirname(fileURLToPath(import.meta.url)), '..', 'prototype');
let s = readFileSync(join(d, 'index.src.html'), 'utf8');
const lib = ['breaks', 'afro_latin', 'hiphop_club', 'odd_poly'].flatMap(f => JSON.parse(readFileSync(join(d, 'library', f + '.json'), 'utf8')));
s = s.replace('/*LIBRARY*/', () => 'window.MOBIUS_LIBRARY = ' + JSON.stringify(lib) + ';');
for (const [tag, f] of [['/*ENGINE*/', 'engine.js'], ['/*PRESETS*/', 'presets.js'], ['/*APP*/', 'app.js']]) s = s.replace(tag, () => readFileSync(join(d, f), 'utf8'));
writeFileSync(join(d, 'index.html'), s);
console.log('index.html', s.length, 'bytes');
