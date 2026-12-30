// Copyright (c) 2026 Omnico Audio. All rights reserved.
// Writes presets/presets.json: every preset fully filled in (engine.normalise), plus its
// function group, in menu order. The C++ engine tests and the plugin's preset menu read it.
// Run: node tools/export_presets.mjs   (tests/engine_check.mjs fails if it is out of date)
import { createRequire } from 'node:module';
import { writeFileSync, mkdirSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
const require = createRequire(import.meta.url);
const root = join(dirname(fileURLToPath(import.meta.url)), '..');
const E = require(join(root, 'prototype', 'engine.js'));
const P = require(join(root, 'prototype', 'presets.js'));
export function exportText() {
  const out = P.map(p => { const n = E.normalise(JSON.parse(JSON.stringify(p))); return { ...n, fn: E.presetFunction(n) }; });
  return JSON.stringify({ format: 1, presets: out }, null, 1) + '\n';
}
if (process.argv[1] && process.argv[1].endsWith('export_presets.mjs')) {
  mkdirSync(join(root, 'presets'), { recursive: true });
  writeFileSync(join(root, 'presets', 'presets.json'), exportText());
  console.log('presets/presets.json written,', P.length, 'presets');
}
