// Indexing screen of the app (app 1.97): the programs it makes, checked move by move without a browser.
// The program maker (between IX-BEGIN and IX-END in the page) is taken from the page itself and run in node; a small
// G-code reader follows each program and checks, for every kind of work, both GCODE directions and many divisions:
//   - the tool ends exactly where it started (X, Z and C), the C axis back at its start;
//   - C turns only with the tool clear of the part (in front of the face, or lifted by the lift / gap);
//   - no rapid move goes into material that was not cut before at that angle;
//   - the cuts are at the start angle + i x 360 / n, as many as asked; a slot wider than the tool also beside them;
//   - the depth reached is the depth asked (keyway, mark, hole, slot), the strokes as many as the depth needs;
//   - the marks are as long as asked (every 5th and 10th longer), each slot stroke as long as asked;
//   - the values that cannot make a program are refused, naming the value;
//   - only the G-codes the H4 runs (G0 G1 G8 G21 G90 G91 G94, M0 M2), in G91 from the start.
// Usage: node indexing.js <page.html> [--emit DIR]   (--emit also writes sample programs for h4sim and LinuxCNC)
// https://github.com/Marioskiv/nanoels-cnc
// Copyright (c) 2026 Marioskiv - SPDX-License-Identifier: GPL-3.0-or-later
const fs = require('fs'), path = require('path');
const page = fs.readFileSync(process.argv[2], 'utf8');
const m = page.match(/\/\/ IX-BEGIN[\s\S]*?\/\/ IX-END/);
if (!m) { console.log('FAIL: no IX-BEGIN ... IX-END in the page'); process.exit(1); }
const IX = new Function(m[0] + '\nreturn {ixSigns, ixProgram, ixCheck, ixOp, IX_DEF};')();
let n = 0; const fails = [];
const ok = (c, what) => { n++; if (!c && fails.length < 40) fails.push(what); else if (!c) fails.push(''); };
const near = (a, b, t = 1e-6) => Math.abs(a - b) <= t;

// Follows a program: every move with its axis values before and after (G91 from 0, X in radius as G8 says)
function follow(text) {
  let x = 0, z = 0, c = 0, rel = false, F = 0; const moves = [], bad = [];
  for (const raw of text.split('\n')) {
    const l = raw.replace(/\(.*?\)/g, '').trim(); if (!l) continue;
    const words = l.match(/[A-Z][-+]?[\d.]+/g) || [];
    if (words.join(' ') !== l.replace(/\s+/g, ' ')) bad.push(raw);
    let g = null; const v = {};
    for (const w of words) {
      const k = w[0], num = +w.slice(1);
      if (k === 'G') { if (num === 91) rel = true; else if (num === 90) rel = false; else if (num === 0 || num === 1) g = num; else if (![8, 21, 94].includes(num)) bad.push(raw); }
      else if (k === 'M') { if (![0, 2].includes(num)) bad.push(raw); }
      else if (k === 'F') { if (!(num > 0)) bad.push(raw); F = num; }
      else if ('XZC'.includes(k)) v[k] = num; else bad.push(raw);
    }
    if (v.X === undefined && v.Z === undefined && v.C === undefined) continue;
    if (!rel) bad.push('absolute move: ' + raw);
    if (g === null) bad.push('move without G0 / G1: ' + raw);
    if (g === 1 && !(F > 0)) bad.push('G1 without a feed: ' + raw);
    const a = { x, z, c };
    x += v.X || 0; z += v.Z || 0; c += v.C || 0;
    moves.push({ g, a, b: { x, z, c }, v, line: raw });
  }
  return { moves, end: { x, z, c }, bad };
}

const SG = [IX.ixSigns(false, false), IX.ixSigns(true, true), IX.ixSigns(true, false), IX.ixSigns(false, true)];
const r6 = x => Math.round(x * 1e6) / 1e6;
// "into": how far the tool is into the material along the axis it plunges with (X: towards the centre outside, away
// from it in a bore; Z on the face: towards the chuck)
function intoFns(v, sg) {
  const op = IX.ixOp(v), face = v.where === 'face', inner = op === 'slot' && v.side == 1;
  const xin = inner ? sg.out : -sg.out;
  return { op, face, inner, ix: p => p.x * xin, iz: p => p.z * sg.chuck, plunge: p => face ? p.z * sg.chuck : p.x * xin };
}

function checkProgram(v0, sg, tag) {
  const v = Object.assign({}, IX.IX_DEF, v0), p = IX.ixProgram(v, sg);
  if (p.err) { ok(false, tag + ': refused (' + p.err + ')'); return; }
  const F = follow(p.text), { op, face, plunge, ix, iz } = intoFns(v, sg);
  ok(F.bad.length === 0, tag + ': lines the H4 would not run as meant: ' + F.bad.slice(0, 2).join(' | '));
  ok(/^G21 G91 G94 G8$/m.test(p.text) && p.text.trimEnd().endsWith('G90\nM2'), tag + ': G21 G91 G94 G8 at the start, G90 M2 at the end');
  ok(near(F.end.x, 0) && near(F.end.z, 0) && near(F.end.c, 0), tag + ': ends where it started (X ' + r6(F.end.x) + ' Z ' + r6(F.end.z) + ' C ' + r6(F.end.c) + ')');
  ok((v.head === 'router') === /^M0\b/m.test(p.text), tag + ': M0 (router on) only for the router');
  const nn = +v.n, mm = v.m === '' || v.m == null ? nn : +v.m, pitch = 360 / nn, ret = +v.ret, gap = +v.gap;
  // C turns only with the tool clear
  for (const mv of F.moves) if (mv.v.C !== undefined) {
    const clear = op === 'slot' ? iz(mv.a) <= 1e-9 && iz(mv.b) <= 1e-9 && mv.v.X === undefined && mv.v.Z === undefined
      : op === 'marks' ? plunge(mv.a) <= -ret + 1e-9 && mv.v.X === undefined && mv.v.Z === undefined
        : plunge(mv.a) <= 1e-9 && iz(mv.a) <= 1e-9 && ix(mv.a) <= 1e-9 && mv.v.X === undefined && mv.v.Z === undefined;
    ok(clear, tag + ': C turns with the tool clear (' + mv.line + ' at X ' + r6(mv.a.x) + ' Z ' + r6(mv.a.z) + ')');
  }
  // no rapid into uncut material: per angle, the deepest point a feed move reached (the material starts at the gap)
  const deep = {}, key = c => r6(c).toFixed(4);
  const startIn = op === 'holes' || op === 'rslot' ? gap : 0;
  for (const mv of F.moves) {
    const k = key(mv.a.c), d = plunge(mv.b) - startIn;
    if (mv.g === 1) deep[k] = Math.max(deep[k] === undefined ? 0 : deep[k], d);
    else if (mv.v.C === undefined) ok(d <= (deep[k] === undefined ? 0 : deep[k]) + 1e-9, tag + ': rapid into uncut material: ' + mv.line + ' (' + r6(d) + ' mm in)');
  }
  // the cuts: at which angles, how deep, how many strokes
  const cutAt = [...new Set(F.moves.filter(mv => mv.g === 1 && plunge(mv.b) - startIn > 1e-9).map(mv => key(mv.a.c)))].map(Number);
  let want = [];
  const offs = [0];
  if (op === 'slot' && +v.wid > +v.tw && +v.tw > 0) { const span = (+v.wid - +v.tw) / (Math.PI * +v.dia) * 360, k = Math.ceil((+v.wid - +v.tw) / (0.8 * +v.tw)); offs.length = 0; for (let j = 0; j <= k; j++) offs.push(-span / 2 + span * j / k); }
  for (let i = 0; i < mm; i++) for (const o of offs) want.push(+key(+v.a0 + i * pitch + o));
  want = [...new Set(want)].sort((a, b) => a - b); const got = cutAt.sort((a, b) => a - b);
  ok(got.length === want.length && got.every((g, i) => Math.abs(g - want[i]) < 1e-3), tag + ': cuts at ' + got.slice(0, 6).join(', ') + (got.length > 6 ? ' …' : '') + ' (' + got.length + '), want ' + want.slice(0, 6).join(', ') + ' (' + want.length + ')');
  ok(p.cuts === mm, tag + ': ' + p.cuts + ' places, want ' + mm);
  const maxIn = Math.max(...Object.values(deep));
  const wantIn = op === 'slot' ? +v.dep : op === 'marks' ? +v.md : op === 'holes' ? +v.hd : +v.rdep;
  ok(near(maxIn, wantIn, 1e-6), tag + ': deepest ' + r6(maxIn) + ' mm into the material, want ' + wantIn);
  for (const k of Object.keys(deep)) ok(near(deep[k], wantIn, 1e-6), tag + ': at C ' + k + ' only ' + r6(deep[k]) + ' mm deep');
  if (op === 'slot') {
    const per = Math.ceil(+v.dep / +v.step - 1e-9);
    ok(p.strokes === mm * offs.length * per, tag + ': ' + p.strokes + ' strokes, want ' + mm * offs.length * per);
    // every cutting stroke: along Z towards the chuck by the stroke length, at its depth; back with the tool lifted
    for (const mv of F.moves) if (mv.v.Z !== undefined) {
      if (mv.g === 1) ok(near(mv.v.Z * sg.chuck, +v.len) && ix(mv.a) > 1e-9, tag + ': a cutting stroke goes ' + v.len + ' mm towards the chuck in the material: ' + mv.line);
      else ok(near(mv.v.Z * sg.chuck, -+v.len), tag + ': back by the stroke: ' + mv.line);
    }
    const perStroke = F.moves.filter(mv => mv.g === 1 && mv.v.X !== undefined).map(mv => Math.abs(mv.v.X));
    ok(perStroke.every(d => d <= +v.step + 1e-9), tag + ': no stroke deeper than the depth per stroke');
  }
  if (op === 'marks') {
    const along = F.moves.filter(mv => mv.g === 1 && (face ? mv.v.X !== undefined : mv.v.Z !== undefined)).map(mv => Math.abs(face ? mv.v.X : mv.v.Z));
    const wantL = []; for (let i = 0; i < mm; i++) wantL.push(i % 10 === 0 ? +v.l10 : i % 5 === 0 ? +v.l5 : +v.l1);
    ok(along.length === mm && along.every((l, i) => near(l, wantL[i])), tag + ': mark lengths ' + along.slice(0, 11).join(' ') + ', want ' + wantL.slice(0, 11).join(' '));
    // the face marks go towards the centre: X towards the centre is -out
    if (face) ok(F.moves.filter(mv => mv.g === 1 && mv.v.X !== undefined).every(mv => mv.v.X * sg.out < 0), tag + ': face marks go towards the centre');
  }
  if (op === 'holes') {
    const q = +v.peck, h = +v.hd, pecks = q > 0 && q < h ? Math.ceil(h / q - 1e-9) : 1;
    ok(p.strokes === mm * pecks, tag + ': ' + p.strokes + ' plunges, want ' + mm * pecks);
    ok(F.moves.filter(mv => mv.g === 1).every(mv => Math.abs((face ? mv.v.Z : mv.v.X) || 0) > 0 && (face ? mv.v.X === undefined : mv.v.Z === undefined)), tag + ': the router only plunges (no sideways feed)');
  }
  if (op === 'rslot') {
    const zl = F.moves.filter(mv => mv.g === 1 && mv.v.Z !== undefined).map(mv => Math.abs(mv.v.Z));
    ok(zl.every(l => near(l, +v.rlen)), tag + ': every slot pass ' + v.rlen + ' mm along Z');
    ok(F.moves.filter(mv => mv.g === 1 && mv.v.Z !== undefined).every(mv => ix(mv.a) > gap + 1e-9), tag + ': along Z only in the material');
  }
  return p;
}

// every kind of work, both directions, divisions and counts
const kinds = [];
for (const where of ['per', 'face']) for (const head of ['tool', 'router']) for (const kind of ['slot', 'marks']) for (const side of [0, 1]) {
  const op = IX.ixOp({ where, head, kind });
  if (side === 1 && op !== 'slot') continue;
  kinds.push({ where, head, kind, side });
}
const kset = new Set(kinds.map(k => IX.ixOp(k)));
ok(['slot', 'marks', 'holes', 'rslot'].every(o => kset.has(o)), 'every kind of work reached: ' + [...kset].join(' '));
ok(IX.ixOp({ where: 'face', head: 'tool', kind: 'slot' }) === 'marks' && IX.ixOp({ where: 'face', head: 'router', kind: 'slot' }) === 'holes', 'face: marks with the tool, holes / marks with the router');
const sizes = [{ dep: 0.2, step: 0.05 }, { dep: 0.13, step: 0.05, ret: 0 }, { dep: 1, step: 1 }];
let progs = 0;
for (const k of kinds) for (const sg of SG) for (const nn of [1, 3, 4, 7, 60]) for (const mm of ['', 1, 2]) for (const a0 of [0, 15, -7.5]) {
  if (mm !== '' && mm > nn) continue;
  const extra = IX.ixOp(k) === 'slot' ? sizes[(nn + progs) % 3] : IX.ixOp(k) === 'holes' ? [{ peck: 1, hd: 3 }, { peck: 0, hd: 2 }, { peck: 0.7, hd: 2, gap: 0 }][nn % 3] : {};
  checkProgram(Object.assign({ n: nn, m: mm, a0, len: 5, rlen: 6, rdep: 0.5, rstep: 0.2 }, k, extra), sg, JSON.stringify(Object.assign({}, k, { n: nn, m: mm, a0 }, extra)) + ' ' + JSON.stringify(sg));
  progs++;
}
// a slot wider than the tool: cuts beside each other, inside and outside
for (const side of [0, 1]) for (const sg of SG.slice(0, 2)) checkProgram({ where: 'per', head: 'tool', kind: 'slot', side, n: 4, dep: 0.1, step: 0.05, len: 4, wid: 8, tw: 3, dia: 30 }, sg, 'wide slot side ' + side);
// the two directions are mirror images: the same program with X / Z the other way
{ const v = { where: 'per', head: 'tool', kind: 'slot', n: 3, dep: 0.1, step: 0.05 };
  const a = IX.ixProgram(v, IX.ixSigns(false, false)).text, b = IX.ixProgram(v, IX.ixSigns(true, true)).text;
  const flip = t => t.replace(/([XZ])(-?)([\d.]+)/g, (s, ax, mi, num) => ax + (mi ? '' : '-') + num);
  ok(flip(a) === b, 'xGcRev / zGcRev on: the same program with X and Z the other way'); }
// refused values, naming the value
const refuse = (v, k) => { const e = IX.ixCheck(Object.assign({}, IX.IX_DEF, v)); ok(e === k, 'refused ' + JSON.stringify(v) + ': ' + JSON.stringify(e) + ', want ' + k); };
refuse({ n: 0 }, 'n'); refuse({ n: 2.5 }, 'n'); refuse({ n: 361 }, 'n'); refuse({ n: 4, m: 5 }, 'm'); refuse({ n: 4, m: 0 }, 'm'); refuse({ a0: 400 }, 'a0');
refuse({ dep: 0 }, 'dep'); refuse({ step: 0 }, 'step'); refuse({ dep: 0.1, step: 0.2 }, 'step'); refuse({ len: 0 }, 'len'); refuse({ feed: 0 }, 'feed'); refuse({ ret: -1 }, 'ret');
refuse({ wid: 5, tw: 0 }, 'tw'); refuse({ wid: 5, tw: 3, dia: 0 }, 'dia'); refuse({ n: 12, wid: 10, tw: 3, dia: 30 }, 'wid');
refuse({ kind: 'marks', l5: 1, l1: 2 }, 'l5'); refuse({ kind: 'marks', l10: 2, l5: 3 }, 'l10'); refuse({ kind: 'marks', ret: 0 }, 'ret'); refuse({ where: 'face', md: 0 }, 'md');
refuse({ head: 'router', kind: 'marks', hd: 0 }, 'hd'); refuse({ head: 'router', where: 'face', gap: -1 }, 'gap'); refuse({ head: 'router', where: 'face', hfeed: 0 }, 'hfeed'); refuse({ head: 'router', kind: 'marks', peck: -1 }, 'peck');
refuse({ head: 'router', kind: 'slot', rstep: 2, rdep: 1 }, 'rstep'); refuse({ head: 'router', kind: 'slot', rlen: 0 }, 'rlen');
ok(IX.ixCheck(Object.assign({}, IX.IX_DEF)) === '', 'the defaults make a program');

// sample programs for the whole firmware on the PC (h4sim) and LinuxCNC's interpreter
const SAMPLES = {
  slot_out: { where: 'per', head: 'tool', kind: 'slot', side: 0, n: 3, dep: 0.15, step: 0.05, len: 5, ret: 0.3, feed: 1500 },
  slot_bore_wide: { where: 'per', head: 'tool', kind: 'slot', side: 1, n: 2, dep: 0.1, step: 0.05, len: 4, ret: 0.2, feed: 1500, wid: 6, tw: 3, dia: 30 },
  marks_per: { where: 'per', head: 'tool', kind: 'marks', n: 12, m: 11, l1: 1, l5: 2, l10: 3, md: 0.1, ret: 0.3, mfeed: 600 },
  marks_face: { where: 'face', head: 'tool', n: 8, l1: 1, l5: 2, l10: 3, md: 0.1, ret: 0.3, mfeed: 600, a0: 10 },
  holes_face: { where: 'face', head: 'router', n: 4, gap: 1, hd: 2, peck: 1, hfeed: 300 },
  holes_per: { where: 'per', head: 'router', kind: 'marks', n: 6, m: 3, a0: 15, gap: 0.5, hd: 1, peck: 0, hfeed: 300 },
  rslot: { where: 'per', head: 'router', kind: 'slot', n: 2, rlen: 5, rdep: 0.4, rstep: 0.2, rfeed: 600, gap: 0.5 }
};
for (const [name, v] of Object.entries(SAMPLES)) for (const sg of SG.slice(0, 2)) checkProgram(v, sg, 'sample ' + name);
const ei = process.argv.indexOf('--emit');
if (ei > 0) {
  const dir = process.argv[ei + 1]; fs.mkdirSync(dir, { recursive: true }); const man = {};
  for (const [name, v] of Object.entries(SAMPLES)) for (const [pre, sg] of [['', SG[0]], ['rev_', SG[1]]]) {
    const vv = Object.assign({}, IX.IX_DEF, v), p = IX.ixProgram(vv, sg);
    fs.writeFileSync(path.join(dir, pre + name + '.ngc'), p.text);
    man[pre + name] = { v: vv, op: p.op, sg, cuts: p.cuts, strokes: p.strokes };
  }
  fs.writeFileSync(path.join(dir, 'samples.json'), JSON.stringify(man, null, 1));
}
const real = fails.filter(f => f);
for (const f of real) console.log('FAIL: ' + f);
if (fails.length > real.length) console.log('… and ' + (fails.length - real.length) + ' more');
console.log('indexing programs: ' + progs + ' programs, ' + n + ' checks, ' + fails.length + ' failures');
process.exit(fails.length ? 1 : 0);
