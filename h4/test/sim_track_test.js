// sim_track_test.js - the app's 3D simulator: following the H4 on the program's path (assets/h4/sim/track.js), with the
// air test program; and that the program itself stays inside what the app says of it.
// Usage: node sim_track_test.js        (exit 1 on a problem)
// Part of the NanoEls H4 CNC fork: https://github.com/Marioskiv/nanoels-cnc
// Copyright (c) 2026 Marioskiv
// SPDX-License-Identifier: GPL-3.0-or-later
const fs = require('fs'), path = require('path');
const DIR = path.resolve(__dirname, '../../android/app/src/main/assets/h4/sim');
const { createTracker, wrap180 } = require(path.join(DIR, 'track.js'));
const { parsePolarGCode } = require(path.join(DIR, 'polar-parser.js'));
const text = fs.readFileSync(path.join(DIR, 'air-test.ngc'), 'utf8');
let bad = 0, n = 0;
function ok(c, what) { n++; if (!c) bad++; console.log((c ? 'ok  : ' : 'FAIL: ') + what); }

const pts = parsePolarGCode(text, {});
const g = f => pts.reduce((a, p) => f(a, p), 0);
const xs = pts.map(p => p.r), zs = pts.map(p => p.z);
ok(Math.min(...xs) >= 0 && Math.max(...xs) <= 32.001 && Math.min(...zs) === -1 && Math.max(...zs) <= 5.001,
  'the air test stays in X 0..32, Z -1..5: X ' + Math.min(...xs) + '..' + Math.max(...xs) + ' Z ' + Math.min(...zs) + '..' + Math.max(...zs));
ok(!/\b(M3|M4|M6|G53|G28|G43|M7|M8)\b/.test(text.replace(/\(.*?\)/g, '')), 'it has no router start, tool change, coolant or machine move');

// a machine that runs the program exactly, seen every 100 ms (with the angle in other whole turns, as the H4 may show)
const last = pts[pts.length - 1].lineNum;
function run(change, every, lineOf, skip, attach, before = last - 1) {
  const t = createTracker(pts), cum = [0];
  // the H4 checks the program first: it stands somewhere else, with the last line of the run before
  if (!attach && !skip && !(lineOf && lineOf(1, 1) === undefined)) for (let k = 0; k < 15; k++) t.update({ r: 5, z: 0, c: 0 }, before, 0.1, true);
  for (let i = 1; i < pts.length; i++) cum.push(cum[i - 1] + pts[i].segDurNom);
  let i = 1, worst = 0, k = 0;
  for (let s = 0; s <= cum[cum.length - 1]; s += every) {
    while (i < pts.length - 1 && cum[i] < s) i++;
    const f = Math.min(1, (s - cum[i - 1]) / (cum[i] - cum[i - 1])), a = pts[i - 1], b = pts[i];
    if (skip && s < skip) continue;
    const p = { r: a.r + (b.r - a.r) * f, z: a.z + (b.z - a.z) * f, c: a.theta + (b.theta - a.theta) * f + 720 };
    const u = t.update(change ? change(p, k++, i) : p, lineOf ? lineOf(b.lineNum, s) : b.lineNum, every, true, attach);
    worst = Math.max(worst, Math.abs(cum[u.index] + u.frac * (cum[u.index + 1] - cum[u.index]) - s));
  }
  const e = pts[pts.length - 1];
  t.update({ r: e.r, z: e.z, c: e.theta }, lineOf && lineOf(1) === undefined ? undefined : last, every, false);
  return Object.assign({ worst }, t.result());
}
let r = run(null, 0.1);
ok(r.max < 0.002 && r.reached && r.samples > 300, 'an exact run: farthest ' + r.max.toFixed(4) + ' mm, end reached, ' + r.samples + ' positions');
ok(r.worst < 0.6, 'its place on the path is right to ' + r.worst.toFixed(2) + ' s');
r = run(null, 0.1, l => Math.min(last, l + 1));
ok(r.max < 0.002 && r.reached, 'the line number one ahead of the position: farthest ' + r.max.toFixed(4) + ' mm');
r = run(null, 0.1, null, 0, false, 0);
ok(r.max < 0.002 && r.reached, 'the first run after the H4 was switched on (line 0 while it checks): farthest ' + r.max.toFixed(4) + ' mm');
r = run(null, 2.0);
ok(r.max < 0.002 && r.reached, 'positions only every 2 s (WiFi): farthest ' + r.max.toFixed(4) + ' mm');
r = run((p, k) => k > 200 ? Object.assign(p, { r: p.r + 0.4 }) : p, 0.1);
ok(r.max > 0.35 && r.max < 0.45, 'X 0.4 mm off from the middle on: seen as ' + r.max.toFixed(3) + ' mm, line ' + r.line);
r = run((p, k) => k > 200 ? Object.assign(p, { z: p.z + 0.3 }) : p, 0.1);
ok(r.max > 0.25 && r.max < 0.35, 'Z 0.3 mm off: seen as ' + r.max.toFixed(3) + ' mm');
r = run((p, k) => k > 100 ? Object.assign(p, { c: p.c + 5 }) : p, 0.1);
ok(r.max > 0.8, 'C 5 degrees off: seen as ' + r.max.toFixed(3) + ' mm');
r = run((p) => Object.assign(p, { c: -p.c }), 0.1);
ok(r.max > 5, 'C the wrong way round: seen as ' + r.max.toFixed(1) + ' mm');
r = run(null, 0.1, (l, s) => s < 0.35 ? last - 1 : l);
ok(r.max < 0.002 && r.reached && r.samples > 300 && r.worst < 0.6, 'the first positions with the last line of the run before: no jump to the end (' + r.samples + ' positions, place right to ' + r.worst.toFixed(2) + ' s)');
r = run(null, 0.1, () => undefined);
ok(r.reached && r.worst < 1.5, 'no line numbers at all: place right to ' + r.worst.toFixed(2) + ' s');
r = run(null, 0.1, null, 30, true);
ok(r.max < 0.002 && r.reached && r.worst < 0.6, 'opened in the middle of a run: farthest ' + r.max.toFixed(4) + ' at line ' + r.line + ', end ' + r.reached + ', place right to ' + r.worst.toFixed(2) + ' s');
r = run(null, 0.1, null, 30);
ok(r.max < 0.05 && r.reached, 'started from a later line: found, farthest ' + r.max.toFixed(4) + ' mm');
for (const line of [1, 0]) {
  const t = createTracker(pts);
  for (const p of pts.slice(0, 60)) t.update({ r: p.r, z: p.z, c: p.theta }, line ? p.lineNum : undefined, 0.1, true);
  const p = pts[59]; t.update({ r: p.r, z: p.z, c: p.theta }, line ? 0 : undefined, 0.1, false);
  ok(!t.result().reached && t.result().index < 70, 'a run stopped on the way does not count as finished');
}
ok(wrap180(725) === 5 && wrap180(-190) === 170, 'whole turns do not count');
console.log('sim track: ' + n + ' checks, ' + bad + ' failures');
process.exit(bad ? 1 : 0);
