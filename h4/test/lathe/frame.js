// App 1.81: the declared part after a restart / Home All of the H4, and the jog box's queue, in a real browser.
// - The part was kept in the H4's machine frame (st.lathe.zm), which a restart and Home All set anew: it was drawn
//   (and checked against the jaws) far from Z0 (Marios's H4, 2026-12-16: "This reaches the jaws (-117.1 mm left)").
//   Now it is put back with its face at Z0 when the boot number changes or Z is homed.
// - The jog box keeps at most 5 steps waiting (taps or wheel detents while the axis still moves).
// Usage: node frame.js <page.html>   (exit 1 on a failure)
// https://github.com/Marioskiv/nanoels-cnc
// Copyright (c) 2026 Marioskiv - SPDX-License-Identifier: GPL-3.0-or-later
const { chromium } = require('playwright');
let fails = 0, checks = 0;
const check = (ok, what) => { checks++; if (!ok) fails++; console.log((ok ? 'ok  : ' : 'FAIL: ') + what) };
(async () => {
  const b = await chromium.launch(); const p = await b.newPage({ viewport: { width: 1280, height: 800 } });
  const errs = []; p.on('pageerror', e => errs.push(e.message));
  await p.goto('file://' + require('path').resolve(process.argv[2]) + '?demo'); await p.waitForTimeout(700);
  // a part declared in an older session: its face 165 mm away from Z0 in today's machine frame, another boot number
  const r1 = await p.evaluate(() => {
    ltPart = { d: 40, len: 100, bore: 0, boot: st.boot - 1, z0: 165 - partOff(), ro: Array(1001).fill(20), ri: Array(1001).fill(0), thr: [], cut: 1 };
    partSave(); const before = partZ(0); show(); return { before, after: partZ(0), boot: ltPart.boot, stBoot: st.boot, jaw: partJaw() };
  });
  check(Math.abs(r1.before - 165) < 1e-6 && Math.abs(r1.after) < 1e-6 && r1.boot === r1.stBoot && Math.abs(r1.jaw - 100) < 1e-6,
    `after a restart the part's face is at Z0 again (${r1.before.toFixed(1)} -> ${r1.after.toFixed(3)}), the jaws ${r1.jaw.toFixed(1)} mm behind it`);
  // the same boot: a part moved by the operator's zeroing stays in the machine frame (as before)
  const r2 = await p.evaluate(() => { ltPart.z0 = 12 - partOff(); partSave(); show(); return partZ(0) });
  check(Math.abs(r2 - 12) < 1e-6, `same boot, not homed again: the part stays where it was (${r2.toFixed(3)})`);
  // Z homed (0 -> 1): put back at Z0
  const r3 = await p.evaluate(() => { st.homed = [0, 0, 0]; show(); st.homed = [0, 1, 0]; show(); const z = partZ(0); st.homed = [0, 0, 0]; return z });
  check(Math.abs(r3) < 1e-6, `after Home All of Z the part's face is at Z0 again (${r3.toFixed(3)})`);
  // the jog box: at most 5 steps wait
  const q = await p.evaluate(() => { unlocked = true; jogBusy = true; jogPending = 0; for (let i = 0; i < 20; i++) jogDetent(1); const a = jogPending;
    for (let i = 0; i < 40; i++) jogDetent(-1); const c = jogPending; jogPending = 0; jogBusy = false; return [a, c] });
  check(q[0] === 5 && q[1] === -5, `jog box: 20 detents while busy leave ${q[0]} waiting, 40 back leave ${q[1]} (at most 5)`);
  check(errs.length === 0, 'no page errors' + (errs.length ? ': ' + errs.join(' | ') : ''));
  await b.close(); console.log(`frame: ${checks} checks, ${fails} failures`); process.exit(fails ? 1 : 0);
})();
