// app_test.js - the app's real page (android/app/src/main/assets/h4/index.html) in a real browser, connected to the
// whole H4 firmware running on the PC (test/h4sim), used through its buttons as the operator uses it:
//   machine settings saved on the page (the H4 restarts and keeps them), Home All with simulated switches, MDI,
//   a program uploaded with the page's form and started with its Start button, Pause / Resume, the tablet's WiFi
//   lost during a program (the H4 pauses, Resume goes on), STOP.
// Every position is checked on the simulated motors (counted from the STEP / DIR pins), not only on the page.
// Usage: node app_test.js BUILD_DIR [PORT]     (BUILD_DIR made by build.py; needs node with playwright)
// https://github.com/Marioskiv/nanoels-cnc
// Copyright (c) 2026 Marioskiv - SPDX-License-Identifier: GPL-3.0-or-later
const { chromium } = require('playwright');
const { spawn } = require('child_process');
const fs = require('fs');
const path = require('path');

const BUILD = path.resolve(process.argv[2] || '/tmp/h4sim-test');
const PORT = +(process.argv[3] || 18380);
const B = `http://127.0.0.1:${PORT}`, C = `http://127.0.0.1:${PORT + 1}`;
const PAGE = path.resolve(__dirname, '../../../android/app/src/main/assets/h4/index.html');
const H4INO = fs.readFileSync(path.resolve(__dirname, '../../h4.ino'), 'utf8');
const def = n => { const m = H4INO.match(new RegExp('^\\s*(?:long|int|bool|float)\\s+' + n + '\\s*=\\s*([^;]+);', 'm')); return m[1].trim() === 'true' ? 1 : m[1].trim() === 'false' ? 0 : +eval(m[1]); };
const SPM = { X: def('MOTOR_STEPS_X') / (def('SCREW_X_DU') / 10000), Z: def('MOTOR_STEPS_Z') / (def('SCREW_Z_DU') / 10000) };
const SIGN = { X: def('INVERT_X') ? -1 : 1, Z: def('INVERT_Z') ? -1 : 1 };
// the X acceleration (steps/s^2; '10 * MOTOR_STEPS_X' in h4.ino) and how much motion the planner prepares ahead
const ACC_X = eval(H4INO.match(/^\s*long\s+ACCELERATION_X\s*=\s*([^;]+);/m)[1].replace(/MOTOR_STEPS_X/g, def('MOTOR_STEPS_X'))) / SPM.X;
const AHEAD_S = +fs.readFileSync(path.join(__dirname, '..', '..', 'cnc_core.h'), 'utf8').match(/#define CNC_SEGMENT_AHEAD_S\s+([\d.]+)/)[1];
const BL = { X: Math.round(def('BACKLASH_DU_X') / 10000 * SPM.X), Z: Math.round(def('BACKLASH_DU_Z') / 10000 * SPM.Z) };

let n = 0, fails = 0;
// the last answers of the H4 (time, state, on, running, X, Z, message): printed with a failure
const hist = [];
const ok = (c, w) => {
  n++; if (!c) fails++; console.log((c ? 'ok  : ' : 'FAIL: ') + w);
  if (!c) console.log('      the H4 answered before:\n' + hist.map(h => '        ' + h).join('\n'));
};
const sleep = ms => new Promise(r => setTimeout(r, ms));
const status = async () => {
  const s = await (await fetch(B + '/status')).json();
  hist.push(new Date().toISOString().slice(11, 23) + ' ' + s.state + ' on ' + s.on + ' running ' + s.running + ' X ' + s.x + ' Z ' + s.z + ' ' + JSON.stringify(s.text));
  if (hist.length > 25) hist.shift();
  return s;
};
const sim = async () => (await fetch(C + '/state')).json();
const ctl = (p, q) => fetch(C + p + '?' + new URLSearchParams(q), { method: 'POST' });

async function startSim(keepData) {
  if (!keepData) fs.rmSync(path.join(BUILD, 'data'), { recursive: true, force: true });
  const p = spawn('sh', [path.join(__dirname, 'run.sh'), BUILD, String(PORT)], { detached: true, stdio: 'ignore' });
  for (let i = 0; i < 100; i++) { try { await status(); break; } catch (e) { await sleep(100); } }
  return p;
}
// waits as the operator does: until the H4 shows Idle, not ON, nothing running, twice in a row
async function waitIdle(timeoutMs = 60000) {
  const end = Date.now() + timeoutMs; let quiet = 0, s;
  await sleep(500);
  while (Date.now() < end) {
    try { s = await status(); quiet = s.state == 'Idle' && !s.on && !s.running && !s.homing ? quiet + 1 : 0; } catch (e) { quiet = 0; }
    if (quiet >= 2) return s;
    await sleep(300);
  }
  return s;
}

(async () => {
  let proc = await startSim();
  // (Chromium's local network checks block a WebSocket from a page the test serves itself; the app's WebView loads
  // its page for the H4's address and talks to it directly)
  const browser = await chromium.launch({ args: ['--disable-features=LocalNetworkAccessChecks', '--enable-unsafe-swiftshader'] });
  try {
    const page = await browser.newPage({ viewport: { width: 1280, height: 800 } });
    const errs = [];
    page.on('pageerror', e => errs.push(String(e)));
    page.on('dialog', d => d.type() == 'prompt' ? d.accept(d.defaultValue()) : d.accept());  // the operator says yes
    // the page is the app's own, served for the H4's address as the app does; everything else goes to the H4
    await page.route(u => new URL(u).pathname == '/' || new URL(u).pathname == '/index.html',
      r => r.fulfill({ status: 200, contentType: 'text/html; charset=utf-8', body: fs.readFileSync(PAGE) }));
    // (the 3D simulator's files too, as MainActivity.appPage)
    await page.route(u => /^\/sim\/[A-Za-z0-9_-]+(\.[a-z]+)+$/.test(new URL(u).pathname), r => {
      const f = path.join(path.dirname(PAGE), new URL(r.request().url()).pathname);
      return r.fulfill({ status: 200, contentType: f.endsWith('.html') ? 'text/html' : f.endsWith('.js') ? 'application/javascript' : 'text/plain', body: fs.readFileSync(f) });
    });
    await page.goto(B + '/');
    await sleep(2500);
    ok(/Idle/i.test(await page.textContent('#cState')), 'the page connects to the H4 on the PC: "' + (await page.textContent('#cState')).trim() + '"');
    ok(!(await page.isVisible('#demoTag')), 'not the demo: the real firmware answers');
    // the path of a polar program turns with the chuck (app 1.68): parsed with the C moves in pieces, drawn turned by -C
    {
      const r = await page.evaluate(() => {
        drawn = parse('G21 G90\nG0 X10 C0\nG1 X30 F300\nG1 C90 F3000\nM2\n', 'L.ngc');
        const arcPts = drawn.pts.filter(p => Math.abs(p[0] - 30) < 1e-9).length;
        tab('program'); sub('program', 'path'); turnView(true);
        st.c = 90; cSeen = null; drawPath();
        const turned = $('pathinfo').textContent, btn = $('bTurn').textContent;
        turnView(false);
        const fixed = $('pathinfo').textContent;
        turnView(true);
        return { arcPts, turned, btn, fixed };
      });
      ok(r.arcPts >= 30 && /turns with the chuck \(C 90\.0°\)/.test(r.turned) && /turns with the chuck/.test(r.btn) && /X radius, C angle/.test(r.fixed),
        'a polar path turns with the chuck: the C move drawn in ' + r.arcPts + ' pieces (not a chord), "' + r.turned + '", the button switches to the fixed view');
    }
    // the lasting link (firmware 1.48): open, the state comes on it (no /status asked meanwhile), positions move on it
    {
      let statusAsked = 0;
      const count = r => { if (new URL(r.url()).pathname == '/status') statusAsked++; };
      page.on('request', count);
      await sleep(1500);
      const l = await page.evaluate(() => ({ open: wsOpen, polls }));
      await sleep(1000);
      const l2 = await page.evaluate(() => ({ open: wsOpen, polls }));
      page.off('request', count);
      ok(l.open && l2.open && l2.polls - l.polls >= 8 && statusAsked <= 1,
        'the page keeps one lasting link: the state ' + (l2.polls - l.polls) + ' times in 1 s on it, /status asked ' + statusAsked + ' times in 2.5 s');
      // the link lost and not opened again (an older firmware, a network that does not let it through): /status as before
      await page.evaluate(() => { wsRetry = Date.now() + 1e9; ws.close(); });
      await sleep(300);
      await page.evaluate(() => { wsRetry = Date.now() + 1e9; });  // (the close itself sets the next try)
      await sleep(500);
      statusAsked = 0;
      page.on('request', count);
      const p0 = await page.evaluate(() => polls);
      await sleep(2000);
      page.off('request', count);
      const p1 = await page.evaluate(() => ({ open: wsOpen, polls }));
      ok(!p1.open && p1.polls - p0 >= 4 && statusAsked >= 4 && /Idle/i.test(await page.textContent('#cState')),
        'without the lasting link the page goes on with /status (' + statusAsked + ' in 2 s), still connected');
      await page.evaluate(() => { wsRetry = 0; });
      // app 2.07: the link comes back by itself also when /status gets no answer
      await page.waitForFunction(() => wsOpen, null, { timeout: 15000 }).catch(() => {});
      const isStatus = u => new URL(u).pathname == '/status';
      await page.route(isStatus, () => {});  // never answered
      await page.evaluate(() => { wsTries = 0; ws.close(); });
      await sleep(300);
      const gone = await page.evaluate(() => wsOpen);
      await page.waitForFunction(() => wsOpen, null, { timeout: 12000 }).catch(() => {});
      ok(!gone && await page.evaluate(() => wsOpen), 'the lasting link opens again while /status gets no answer');
      await sleep(6000);  // the unanswered request gives up: that is not a lost link
      ok(await page.evaluate(() => wsOpen && !linkLost), 'and stays, the old request giving up does not count as a lost link');
      await page.unroute(isStatus);
      await sleep(500);
    }

    // 1. machine settings on the page: home switches X and Z, as the author's machine (switch X at -20 from the
    //    centre, mill-style Z with its switch at +10), no spindle pause (router). The H4 restarts with them.
    await page.evaluate(() => tab('settings'));
    await page.waitForFunction(() => cfg && document.getElementById('c_hxUse'), null, { timeout: 10000 });
    await page.evaluate(() => {
      const set = (k, v) => { const el = document.getElementById('c_' + k); if (el.type == 'checkbox') el.checked = !!v; else el.value = v; };
      set('hxUse', 1); set('hxOff', -20); set('hxHome', 0); set('hzUse', 1); set('hzOff', 10); set('hzHome', 0);
      set('hReq', 1); set('gcPause', 0); set('cncLink', 3);  // (0 since firmware 1.77; step 6 tests the pause)
    });
    const bootBefore = (await status()).boot;
    await page.evaluate(() => saveCfg());
    let s;
    for (let i = 0; i < 100; i++) { await sleep(200); try { s = await status(); if (s.boot != bootBefore || i > 30) break; } catch (e) {} }
    await sleep(1500);
    const cfgNow = await (await fetch(B + '/config')).json();
    const v = k => (cfgNow.items.find(i => i.k == k) || {}).v;
    ok(v('hxUse') == 1 && v('hzUse') == 1 && Math.abs(v('hxOff') + 20) < 1e-6 && Math.abs(v('hzOff') - 10) < 1e-6,
      'settings saved from the page, the H4 restarted with them (hxUse ' + v('hxUse') + ', hxOff ' + v('hxOff') + ', hzOff ' + v('hzOff') + ')');

    // 1a. app 1.70: the machine parameters have a screen of their own, a page per axis (drive, motion, home switch, limits)
    {
      const pr = await page.evaluate(() => { tab('params'); parShow('px');
        const pg = document.querySelector('#psets .spage[data-sp="px"]');
        return { pages: cfgPages.map(p => p[0]).join(' '), heads: pg ? [...pg.querySelectorAll('h3.cfgh')].map(h => h.textContent).join(' | ') : '', shown: pg && !pg.hidden,
          off: (document.querySelector('label[for="c_hxOff"]') || {}).textContent || '', help: ($('hxHelp') || {}).textContent || '',
          inSettings: !!document.querySelector('#slist button[data-k="go:params"]'), oldPages: document.querySelectorAll('#sets .spage[data-sp^="m"]').length };
      });
      ok(/^pz px pa g/.test(pr.pages) && pr.shown && /Motion.*Home switch.*Limits/.test(pr.heads), 'Machine parameters: pages ' + pr.pages + '; X page: ' + pr.heads);
      ok(/HOME_OFFSET/.test(pr.off) && /chuck centre/.test(pr.help) && pr.inSettings && pr.oldPages == 0,
        'X: "' + pr.off + '" with how to centre the router ("' + pr.help.slice(0, 60) + '..."); Settings only links to it');
    }

    // 1b. app 1.75: the screen is the H4's mode - Lathe puts the H4 in a lathe mode, CNC (Control) in GCODE mode
    await page.evaluate(() => tab('lathe'));
    await page.waitForFunction(() => st.gcodeMode === 0, null, { timeout: 10000 }).catch(() => {});
    const lm = await page.evaluate(() => ({ g: st.gcodeMode, menu: [...document.querySelectorAll('#tabs button')].map(b => b.dataset.t).join(' '), first: document.querySelector('#tabs button').dataset.t }));
    ok(lm.g === 0 && lm.first == 'lathe' && !/program/.test(lm.menu), 'Lathe screen: the H4 in a lathe mode; menu ' + lm.menu + ' (G-code inside CNC)');
    await page.evaluate(() => tab('control'));
    await page.waitForFunction(() => st.gcodeMode === 1, null, { timeout: 10000 }).catch(() => {});
    ok(await page.evaluate(() => st.gcodeMode === 1 && curTab == 'control'), 'CNC screen: the H4 in GCODE mode by itself');
    // app 1.76: stops left on the H4 are shown on the Lathe screen; Clear stops removes them
    await fetch(B + '/lathe?mode=0&zl=2&zr=-3&xl=&xr=', { method: 'POST' });
    await page.waitForFunction(() => curTab == 'lathe' && !$('ltStops').hidden, null, { timeout: 8000 }).catch(() => {});
    const stx = await page.evaluate(() => $('ltStops').hidden ? '' : $('ltStopsT').textContent);
    await page.evaluate(() => $('ltStopsB').click());
    await page.waitForFunction(() => st.lathe && st.lathe.zl == null && st.lathe.zr == null && $('ltStops').hidden, null, { timeout: 8000 }).catch(() => {});
    ok(/Z/.test(stx) && await page.evaluate(() => st.lathe.zl == null && $('ltStops').hidden), 'stops shown on the Lathe screen ("' + stx + '"), Clear stops removes them');
    // app 1.77: the same jog box on the Lathe screen (no C); a step moves Z there and the H4 stays in its lathe mode
    const hid = await page.evaluate(() => $('ltJog').hidden);
    await page.evaluate(() => $('ltJogT').click());   // app 1.79: hidden until Jog is pressed
    ok(hid && await page.evaluate(() => !$('ltJog').hidden), 'Lathe screen: the jog box hidden at first, shown by Jog');
    const jb = await page.evaluate(() => ({ inLathe: !!$('ltJog').querySelector('#pad'), c: getComputedStyle(document.querySelector('#pad .pb[data-a="C"]')).display }));
    const z0 = await page.evaluate(() => st.z);
    await page.evaluate(() => { unlocked = true; setStep(1); });
    const zb = await page.$('#pad .pb[data-a="Z"][data-d="-1"]');
    await zb.dispatchEvent('pointerdown', { pointerId: 1 }); await zb.dispatchEvent('pointerup', { pointerId: 1 });
    await page.waitForFunction(z => Math.abs(Math.abs(st.z - z) - 1) < 0.005 && st.state == 'Idle', z0, { timeout: 8000 }).catch(() => {});  // the whole step, at rest
    const jz = await page.evaluate(z => ({ dz: Math.abs(st.z - z), g: st.gcodeMode }), z0);
    ok(jb.inLathe && jb.c == 'none' && Math.abs(jz.dz - 1) < 0.01 && jz.g === 0,
      'the jog box on the Lathe screen (C hidden: ' + jb.c + '): step 1 mm moved Z ' + jz.dz.toFixed(3) + ' mm, H4 still in a lathe mode');
    await page.evaluate(() => tab('control'));
    await page.waitForFunction(() => st.gcodeMode === 1, null, { timeout: 10000 }).catch(() => {});
    // a mode changed on the H4 (its keys, here the lathe request) brings the app to that screen
    await fetch(B + '/lathe?mode=0', { method: 'POST' });
    await page.waitForFunction(() => curTab == 'lathe', null, { timeout: 8000 }).catch(() => {});
    const back = await page.evaluate(() => curTab);
    await page.evaluate(() => tab('control'));
    await page.waitForFunction(() => st.gcodeMode === 1, null, { timeout: 10000 }).catch(() => {});
    ok(back == 'lathe' && await page.evaluate(() => st.gcodeMode === 1), 'the H4 switched to a lathe mode: the app goes to Lathe (' + back + '); back to CNC');
    ok(await page.evaluate(() => !!$('ctl').querySelector('#pad') && !$('jogBox').classList.contains('lathe') &&
      (!st.cActive || getComputedStyle(document.querySelector('#pad .pb[data-a="C"]')).display != 'none')), 'back on CNC: the jog box is there again (with C when the H4 has C)');

    // 2. Home All from the page with the simulated switches: X switch 20 mm toward minus, Z switch 5 mm toward plus
    //    (motor steps: X runs inverted, so its switch is at +20 mm x steps/mm on the motor)
    const xSw = Math.round(20 * SPM.X), zSw = Math.round(5 * SPM.Z);
    await ctl('/switch', { pin: 12, motor: 'X', op: SIGN.X < 0 ? 'ge' : 'le', steps: SIGN.X < 0 ? xSw : -xSw, pressed: 0 });
    await ctl('/switch', { pin: 13, motor: 'Z', op: SIGN.Z > 0 ? 'ge' : 'le', steps: SIGN.Z > 0 ? zSw : -zSw, pressed: 0 });
    await page.evaluate(() => tab('control'));
    await page.evaluate(() => homeAll());
    s = await waitIdle(90000);
    const m = (await sim()).motors;
    // where the switch is (motor steps) + (HOME - HOME_OFFSET): X switch = machine -20, HOME 0: 20 mm toward plus;
    // Z switch = machine +10, HOME 0: 10 mm toward minus (each within its backlash)
    const xSwM = SIGN.X < 0 ? xSw : -xSw, zSwM = SIGN.Z > 0 ? zSw : -zSw;
    const xHome = xSwM + SIGN.X * 20 * SPM.X, zHome = zSwM + SIGN.Z * -10 * SPM.Z;
    ok(s && s.homed && s.homed[0] && s.homed[1], 'Home All from the page: X and Z homed (' + JSON.stringify(s && s.homed) + ')');
    ok(Math.abs(m.X - xHome) <= BL.X + 3 && Math.abs(m.Z - zHome) <= BL.Z + 3,
      'after Home All the motors are where the switches put them: X ' + m.X + ' (about ' + xHome + '), Z ' + m.Z + ' (about ' + zHome + ')');
    // 2b. app 2.05: the lathe screen's Home button is not under another one (2.03: "Simulate" covered it on the tablet)
    for (const [w, h] of [[1280, 800], [960, 600], [600, 960]]) {
      await page.setViewportSize({ width: w, height: h });
      await page.evaluate(() => { tab('lathe'); ltForm(); });
      await sleep(300);
      const hit = await page.evaluate(() => {
        const b = $('ltHome'); b.scrollIntoView({ block: 'center' });
        const r = b.getBoundingClientRect();
        return [0.1, 0.5, 0.9].map(k => { const e = document.elementFromPoint(r.left + r.width * k, r.top + r.height / 2); return !!e && (e === b || b.contains(e)); });
      });
      ok(hit.every(Boolean), 'the lathe screen\'s Home button can be pressed at ' + w + 'x' + h + ': ' + hit);
    }
    await page.setViewportSize({ width: 1280, height: 800 });
    await page.evaluate(() => { tab('control'); });
    await page.waitForFunction(() => st.gcodeMode === 1, null, { timeout: 10000 }).catch(() => {});
    // 2a. app 2.03 / firmware 1.74: one axis alone, from the Home button's window
    await page.evaluate(() => homeSheet());
    const homeBtns = await page.evaluate(() => [...document.querySelectorAll('#shBody button')].map(b => b.textContent));
    ok(homeBtns.some(t => /Home All/.test(t)) && homeBtns.some(t => /✓ Home X/.test(t)) && homeBtns.some(t => /✓ Home Z/.test(t)),
      'the Home window offers all and each axis, with what is homed: ' + JSON.stringify(homeBtns));
    await page.evaluate(() => [...document.querySelectorAll('#shBody button')].find(b => /Home X/.test(b.textContent)).click());
    await new Promise(r => setTimeout(r, 700));
    s = await waitIdle(90000);
    const mOne = (await sim()).motors;
    ok(s && s.homed[0] && s.homed[1] && mOne.Z === m.Z && Math.abs(mOne.X - xHome) <= BL.X + 3,
      'Home X from the window: X ' + mOne.X + ' (about ' + xHome + '), Z did not move (' + m.Z + ' -> ' + mOne.Z + ')');

    // 2c. app 2.08: what to zero for a polar and a wrap program, with the real zeros of the H4
    {
      const z0 = await status();
      await page.evaluate(() => mdiRun('G10 L20 P0 X-216.483'));
      await sleep(800);
      const put = (name, text) => { const fd = new FormData(); fd.append('file', new Blob([text]), name); return fetch(B + '/upload', { method: 'POST', body: fd }); };
      await put('pol.ngc', '( Polar G-code - G93 inverse time | radial X, rotary C, axial Z )\n( polar-cnc tool: T1 D=6.0000 - x )\nG21 G90\nG0 X9\nM2\n');
      await put('wra.ngc', '( Wrap G-code - G93 inverse time | router radial )\n( polar-cnc stock: D=50.0000 - twice the wrap radius )\n( polar-cnc tool: T1 D=4.0000 - x )\nG21 G90\nG0 X30\nM2\n');
      const open = n => page.evaluate(async n => { await zeroSheet(n); const s = zsState(); return { kind: zs.h.kind, x: s.x, off: s.off, dia: zs.dia, zv: zs.zv, homed: s.homed }; }, n);
      const now = () => page.evaluate(() => { const s = zsState(); return { x: s.x, off: s.off, X: st.x, Z: st.z }; });
      let a = await open('pol.ngc');
      ok(a.kind == 'polar' && a.homed && a.x == 'bad' && Math.abs(a.off) > 100, 'polar with an old zero: X is marked wrong: ' + JSON.stringify(a));
      const before = await sim();
      await page.evaluate(() => zsDo('x0'));
      a = await now();
      ok(a.x == 'ok' && Math.abs(a.off) < 0.01, 'one press: X0 is the centre of the chuck: ' + JSON.stringify(a));
      a = await open('wra.ngc');
      ok(a.kind == 'wrap' && a.x == 'bad' && a.dia === 50 && a.zv === 2, 'wrap after polar: X is marked wrong, the diameter comes from the program: ' + JSON.stringify(a));
      await page.evaluate(() => { zs.dia = '50,4'; return zsDo('touch'); });
      await page.evaluate(() => zsDo('z'));
      a = await now();
      ok(a.x == 'ok' && Math.abs(a.X - 25.2) < 0.004 && Math.abs(a.Z - 2) < 0.004, 'touched on 50.4: X shows the radius, Z half the tool: ' + JSON.stringify(a));
      const stop = await page.evaluate(() => { const b = document.querySelector('.hstop'), r = b.getBoundingClientRect(); return document.elementFromPoint(r.left + r.width / 2, r.top + r.height / 2) === b; });
      ok(stop, 'STOP stays in reach beside it');
      a = await open('pol.ngc');
      ok(a.x == 'bad', 'polar after wrap: X is marked wrong again');
      const after = await sim();
      ok(before.motors.X === after.motors.X && before.motors.Z === after.motors.Z, 'nothing moved with all this');
      await page.evaluate(() => sheetClose());
      await page.evaluate(p => mdiRun('G10 L20 P0 X' + p[0] + ' Z' + p[1]), [z0.x, z0.z]);
      await sleep(800);
    }

    // 3. MDI on the page (the Program screen)
    await page.evaluate(() => tab('program'));
    await sleep(300);
    const s0 = await status();
    await page.fill('#mdi', 'G0 X10 Z-8');
    await page.click('#bMdi');
    s = await waitIdle();
    const m1 = (await sim()).motors;
    ok(Math.abs(s.x - 10) < 1e-3 && Math.abs(s.z + 8) < 1e-3, 'MDI from the page: the H4 at X ' + s.x + ' Z ' + s.z);
    // the motors moved as far as the H4 says the tool did (the G-code zero is where the H4 started: Z work = machine - 5)
    ok(Math.abs((m1.X - m.X) - SIGN.X * (s.x - s0.x) * SPM.X) <= BL.X + 1 && Math.abs((m1.Z - m.Z) - SIGN.Z * (s.z - s0.z) * SPM.Z) <= BL.Z + 1,
      'and the motors moved as far as the H4 says (X ' + (m1.X - m.X) + ' steps for ' + (s.x - s0.x).toFixed(3) + ' mm, Z ' + (m1.Z - m.Z) + ' for ' + (s.z - s0.z).toFixed(3) + ' mm)');

    // 4. upload with the page's form, choose it, Start
    const prog = 'G21 G90\nG0 X5 Z0\nG1 Z-2 F600\nG1 X1\nG1 Z0\nG0 X3\nM2\n';
    await page.setInputFiles('#file', { name: 'square.ngc', mimeType: 'text/plain', buffer: Buffer.from(prog) });
    await page.evaluate(() => document.querySelector('#up input[type=submit]').click());
    await page.waitForFunction(() => [...document.querySelectorAll('#files input[name=sel]')].some(i => i.value == 'square.ngc'), null, { timeout: 10000 });
    await page.check('#files input[value="square.ngc"]');
    const asked = [];
    const keep = d => asked.push(d.message());
    page.on('dialog', keep);
    await page.click('#bStart');
    s = await waitIdle();
    page.off('dialog', keep);
    ok(Math.abs(s.x - 3) < 1e-3 && Math.abs(s.z) < 1e-3, 'upload + Start from the page: the program ended at X ' + s.x + ' Z ' + s.z);
    // the window before the start (firmware 1.49, app 1.67): the time with the acceleration and where each axis goes
    const q = asked.find(t => /Time: about/.test(t)) || '';
    const xr = /X\s+(-?[\d.]+) … (-?[\d.]+) mm/.exec(q), zr = /Z\s+(-?[\d.]+) … (-?[\d.]+) mm/.exec(q);
    ok(xr && zr && Math.abs(+xr[1] - 1) < 1e-3 && Math.abs(+xr[2] - 10) < 1e-3 && Math.abs(+zr[1] + 8) < 1e-3 && Math.abs(+zr[2]) < 1e-3 && /Start it on the machine/.test(q),
      'before the start the page shows the time and where the axes go (X 1 … 10, Z -8 … 0): ' + JSON.stringify(q.replace(/\n/g, ' | ')));
    await sleep(800);
    ok(await page.evaluate(() => resumeRec === null), 'the program ended normally: the tablet keeps no line (no false "cut" later)');

    // 4b. app 2.07: a program stored from a computer is in the list when Files is opened
    {
      const fd = new FormData(); fd.append('file', new Blob(['G21\nM2\n']), 'frompc.ngc');
      await fetch(B + '/upload', { method: 'POST', body: fd });
      await page.evaluate(() => { tab('control'); });
      await page.evaluate(() => { tab('program'); sub('program', 'files'); });
      await sleep(1500);
      ok(await page.evaluate(() => /frompc\.ngc/.test($('files').textContent)), 'Files opened: a program stored from a computer is listed');
    }

    // 5. Pause / Resume buttons
    await page.setInputFiles('#file', { name: 'slow.ngc', mimeType: 'text/plain', buffer: Buffer.from('G21 G90\nG1 X9 F120\nM2\n') });
    await page.evaluate(() => document.querySelector('#up input[type=submit]').click());
    await page.waitForFunction(() => [...document.querySelectorAll('#files input[name=sel]')].some(i => i.value == 'slow.ngc'), null, { timeout: 10000 });
    await page.check('#files input[value="slow.ngc"]');
    await page.click('#bStart');
    for (let i = 0; i < 100 && !(await status()).running; i++) await sleep(100);  // (checked first, then it starts)
    await sleep(1500);
    await page.click('button.pause');
    // the click reaches the H4 through the browser (a few tenths of a second, more on a busy PC): from the moment the
    // H4 says Hold (it slows down on the path then, as Grbl's Hold:1) the tool may only finish its deceleration -
    // at 2 mm/s a few hundredths of a mm; the simulated step timer may run late on a busy PC, so: wait until the motor
    // has stopped (at most 3 s), then it must stay still 1 s
    let hs, th = Date.now() + 5000;
    do { await sleep(50); hs = await status(); } while (hs.state != 'Hold' && Date.now() < th);
    const p0 = (await sim()).motors.X;
    let a = p0, b, tq = Date.now() + 3000;
    for (;;) { await sleep(200); b = (await sim()).motors.X; if (b == a || Date.now() > tq) break; a = b; }
    await sleep(1000);
    const c = (await sim()).motors.X;
    hs = await status();
    // the most it may go on: what the planner had prepared (AHEAD_S at 2 mm/s) + the deceleration v^2 / 2a, + 0.1 mm
    // for the PC (the status asked every 50 ms, a late step timer)
    const vp = 120 / 60, most = vp * AHEAD_S + vp * vp / (2 * ACC_X) + 0.1;
    ok(hs.state == 'Hold' && b == a && c == b && Math.abs(b - p0) / SPM.X <= most,
      'Pause on the page: the H4 holds, the X motor stopped within ' + (Math.abs(b - p0) / SPM.X).toFixed(3) + ' mm (at most ' + most.toFixed(2) + ': ' + (vp * AHEAD_S).toFixed(2) + ' prepared + ' + (vp * vp / (2 * ACC_X)).toFixed(2) + ' deceleration + 0.1) and stands still (state ' + hs.state + ', X motor ' + p0 + ' at Hold, ' + b + ' then ' + c + ', ' + JSON.stringify(hs.text) + ')');
    await page.click('button:text-is("Resume")');
    s = await waitIdle();
    ok(Math.abs(s.x - 9) < 1e-3, 'Resume on the page: the program ends at X ' + s.x);

    // 6. the tablet's WiFi lost during a program: the page cannot reach the H4 for 5 s
    await page.setInputFiles('#file', { name: 'away.ngc', mimeType: 'text/plain', buffer: Buffer.from('G21 G90\nG1 X5 F60\nM2\n') });
    await page.evaluate(() => document.querySelector('#up input[type=submit]').click());
    await page.waitForFunction(() => [...document.querySelectorAll('#files input[name=sel]')].some(i => i.value == 'away.ngc'), null, { timeout: 10000 });
    await page.check('#files input[value="away.ngc"]');
    await page.click('#bStart');
    // the H4 arms its watch only while the program runs and the page asks (cncLinkWatch): wait until it runs (the
    // check before the start can take more than 1.5 s on a slow CI machine; the WiFi was cut too early then)
    for (let i = 0; i < 100 && !(await status()).running; i++) await sleep(100);
    await sleep(1200);
    // the WiFi cut: /status fails and the lasting link is gone and does not open again
    await page.route('**/status', r => r.abort());
    await page.evaluate(() => { wsRetry = Date.now() + 1e9; if (ws) ws.close(); });
    await sleep(5000);
    ok(/NO CONNECTION/i.test(await page.textContent('#cState')), 'WiFi lost: the page shows "' + (await page.textContent('#cState')).trim() + '"');
    s = await status();
    ok(s.state == 'Hold' && /connection was lost/.test(s.text), 'the H4 paused by itself: "' + s.text.slice(0, 50) + '"');
    await page.unroute('**/status');
    await page.evaluate(() => { wsRetry = 0; });
    await page.waitForFunction(() => /Hold/i.test(document.querySelector('#cState').textContent), null, { timeout: 5000 }).catch(() => {});
    ok(/Hold/i.test(await page.textContent('#cState')), 'WiFi back: the page shows the pause again');
    await page.click('button:text-is("Resume")');
    s = await waitIdle();
    ok(Math.abs(s.x - 5) < 1e-3, 'Resume: the program ends at X ' + s.x);

    // 7. STOP from the page's header in the middle of a move
    await page.fill('#mdi', 'G1 X20 F120');
    await page.click('#bMdi');
    await sleep(2000);
    await page.click('button.hstop');
    s = await waitIdle();
    const m2 = (await sim()).motors;
    ok(s.x > 5.5 && s.x < 19.5 && Math.abs((m2.X - m1.X) - SIGN.X * (s.x - 10) * SPM.X) <= BL.X + 2,
      'STOP on the page: stopped at X ' + s.x.toFixed(4) + ', the X motor agrees');
    // 8. the Lathe screen's chuck tile: degrees from its 0 button (the spindle encoder), a tap shows the speed
    await page.evaluate(() => tab('lathe'));
    await ctl('/spindle', { rpm: 0 });
    await page.click('#ltChz');
    await sleep(1200);
    const ang0 = await page.textContent('#ltAng');
    ok(/^0\.0°$/.test(ang0.trim()), 'Lathe screen: the 0° button sets the chuck to "' + ang0.trim() + '"');
    const c0 = (await sim()).spindleCounts;
    await ctl('/spindle', { rpm: 10 }); await sleep(1500); await ctl('/spindle', { rpm: 0 });
    await sleep(1200);
    const turned = ((await sim()).spindleCounts - c0) * 360 / 1200, ang1 = parseFloat(await page.textContent('#ltAng'));
    ok(Math.abs(ang1 - turned % 360) <= 0.31, 'the chuck turned ' + turned.toFixed(1) + '° by the encoder: the tile shows ' + ang1.toFixed(1) + '°');
    await page.click('#ltChk');
    await ctl('/spindle', { rpm: 60 }); await sleep(2500);
    const sp = (await page.textContent('#ltAng')).trim();
    ok(/^(59|60|61)(rpm|σ\.α\.λ\.)$/.test(sp), 'a tap on the tile: it shows the speed "' + sp + '" (60 rpm)');
    await ctl('/spindle', { rpm: 0 });
    await page.click('#ltChk');

    // 9. a power cut in the middle of a program (the whole H4 killed at once, then on again with its flash as it was):
    //    the tablet kept the line that ran; the restart message says it, "From line..." offers it
    await page.evaluate(() => tab('program'));
    await page.setInputFiles('#file', { name: 'cut.ngc', mimeType: 'text/plain', buffer: Buffer.from('G21 G90\nG1 X1 F60\nG1 X2\nG1 X3\nG1 X4\nG1 X5\nG1 X6\nM2\n') });
    await page.evaluate(() => document.querySelector('#up input[type=submit]').click());
    await page.waitForFunction(() => [...document.querySelectorAll('#files input[name=sel]')].some(i => i.value == 'cut.ngc'), null, { timeout: 10000 });
    await page.check('#files input[value="cut.ngc"]');
    await page.click('#bStart');
    await sleep(3500);
    const live = await status(), rec = await page.evaluate(() => resumeRec);
    process.kill(-proc.pid, 'SIGKILL');
    await sleep(500);
    proc = await startSim(true);
    await sleep(3000);
    const after = await status(), body = (await page.textContent('#shBody')) || '';
    ok(rec && rec.program == 'cut.ngc' && rec.line >= 2 && rec.line <= live.lineNo && rec.boot != after.boot,
      'power cut: the tablet kept ' + JSON.stringify(rec) + ' (the H4 ran line ' + live.lineNo + ', boot now ' + after.boot + ')');
    ok(!!after.restart && /was cut|κόπηκε/.test(body) && body.includes(String(rec && rec.line)),
      'after the restart the page says where it was cut: "' + body.replace(/\s+/g, ' ').slice(0, 160) + '"');
    await page.evaluate(() => sheetClose());
    let offered = null;
    const grab = d => { if (d.type() == 'prompt') offered = d.defaultValue(); };
    page.on('dialog', grab);
    await page.check('#files input[value="cut.ngc"]');
    await page.click('button:text-is("From line…")');
    await sleep(1500);
    page.off('dialog', grab);
    ok(offered == String(rec && rec.line), '"From line..." offers line ' + offered + ' (kept ' + (rec && rec.line) + ')');
    // (the check before a start reads the whole file first: wait for its answer, up to 6 s on a slow machine)
    for (let i = 0; i < 60 && /Checking|Έλεγχος/i.test((await page.textContent('#msg')) || ''); i++) await sleep(100);
    const st9 = await status(), said = ((await page.textContent('#msg')) || '').trim();
    ok(!st9.running && !st9.on && /Home All|zeros|μηδέν/i.test(said),
      'nothing starts before Home All / the zeros were confirmed: "' + said.slice(0, 120) + '"');

    // 10. the connection (Settings, Connection; the "no connection" panel)
    await page.evaluate(() => sheetClose());
    await page.evaluate(() => cnGo());
    await sleep(1500);
    const now = ((await page.textContent('#cnNow')) || '').replace(/\s+/g, ' ');
    ok(/Direct|Απευθείας/.test(now) && now.includes('«H4»'), 'Settings, Connection shows the way it is connected: "' + now.slice(0, 120) + '"');
    await page.evaluate(() => cnScan());
    await sleep(1500);
    const nets = ((await page.textContent('#cnNets')) || '').trim();
    ok(/no network|κανένα δίκτυο/.test(nets), 'the H4\'s networks are listed in the app (none on the PC): "' + nets.slice(0, 80) + '"');
    ok(await page.evaluate(() => $('conn').hidden), 'no "no connection" panel while the H4 answers');
    // 11. one button for all axes, beside STOP (firmware 1.45)
    const axTxt = async () => ((await page.textContent('#hAxes')) || '').trim();
    ok(!(await page.evaluate(() => $('hAxes').hidden)) && /AXES ON|ΑΞΟΝΕΣ ON/.test(await axTxt()), 'the Axes button beside STOP shows ON: "' + (await axTxt()) + '"');
    await page.click('#hAxes');  // its question is answered yes (the page's dialog handler)
    await sleep(1200);
    const sOff = await status();
    ok(sOff.axesOn == 0 && /AXES OFF|ΑΞΟΝΕΣ OFF/.test(await axTxt()), 'pressed (confirmed): the axes are off, the button says "' + (await axTxt()) + '"');
    await page.click('#hAxes');
    await sleep(1200);
    ok((await status()).axesOn == 1 && /AXES ON|ΑΞΟΝΕΣ ON/.test(await axTxt()), 'pressed again: all axes on, "' + (await axTxt()) + '"');
    // 12. the drive calculated from the teeth, and the fine adjustment by measuring (Settings, Machine: X / C)
    const drv = await page.evaluate(() => {
      const set = (p, v) => { for (const k in v) $('d_' + p + '_' + k).value = v[k]; };
      set('x', {spr: 1600, ratio: '20:30', pitch: 2});
      drvCalc('x', 1);  // (as typing does: filled in at once)
      const x1 = [+$('c_xSteps').value, +$('c_xScrew').value, $('d_x_res').textContent];
      set('x', {ask: 20, got: 19.96});
      drvFine('x');
      const x2 = [+$('c_xSteps').value, +$('c_xScrew').value, $('d_x_res').textContent];
      set('a', {spr: 3200, ratio: '20:48 20:86', pitch: 360});
      drvCalc('a', 1);
      const a1 = [+$('c_aSteps').value, +$('c_aScrew').value];
      set('z', {spr: 800, ratio: '1:1', pitch: 2});
      drvCalc('z', 1);
      const z1 = [+$('c_zSteps').value, +$('c_zScrew').value];
      return {x1, x2, a1, z1};
    });
    ok(drv.x1[0] / drv.x1[1] == 1200 && /1200/.test(drv.x1[2]), 'X drive 1600 steps, 20T -> 30T, 2 mm: ' + drv.x1[0] + ' steps per ' + drv.x1[1] + ' mm = 1200 / mm ("' + drv.x1[2].slice(0, 60) + '")');
    ok(Math.abs(drv.x2[0] / drv.x2[1] - 1200 * 20 / 19.96) < 1e-6, 'fine adjustment, 20 asked and 19.96 measured: ' + drv.x2[0] + ' steps per ' + drv.x2[1] + ' mm (' + (drv.x2[0] / drv.x2[1]).toFixed(4) + ' / mm)');
    ok(Math.abs(drv.a1[0] / drv.a1[1] - 33024 / 360) < 1e-9, 'C drive 3200 steps, 20 -> 48, 20 -> 86, 360°: ' + drv.a1[0] + ' steps per ' + drv.a1[1] + ' (91.7333 per degree)');
    ok(drv.z1[0] / drv.z1[1] == 400, 'Z drive 800 steps, ratio 1:1, 2 mm: ' + drv.z1[0] + ' steps per ' + drv.z1[1] + ' mm = 400 / mm');
    await page.evaluate(() => loadCfg());  // nothing saved: the form back to the H4's values
    {
      // app 1.69: the chuck has no screw — its fields say so, 0 degrees calculates nothing, the page shows what it has now
      const c = await page.evaluate(async () => {
        await new Promise((r) => setTimeout(r, 300));
        const lab = (id) => (document.querySelector('label[for="' + id + '"]') || {}).textContent || '';
        const now = $('d_a_res').textContent, before = [$('c_aSteps').value, $('c_aScrew').value];
        $('d_a_spr').value = 3200; $('d_a_ratio').value = '20:48 20:86'; $('d_a_pitch').value = 0; drvCalc('a');
        return {steps: lab('c_aSteps'), screw: lab('c_aScrew'), pitch: lab('d_a_pitch'), now, before, after: [$('c_aSteps').value, $('c_aScrew').value], res: $('d_a_res').textContent};
      });
      const rot = /chuck/.test(c.pitch);
      ok(!rot || (/chuck turn/.test(c.steps) && /Degrees per chuck turn/.test(c.screw) && /360/.test(c.pitch)), 'C fields named for the chuck: "' + c.steps + '" / "' + c.screw + '" / "' + c.pitch + '"');
      ok(c.before.join() == c.after.join() && /pitch|βήμα/.test(c.res), 'C with 0 degrees per turn: nothing changed (' + c.res.slice(0, 50) + ')');
      ok(/^(Now|Τώρα): [0-9.]+ steps per (degree|mm)/.test(c.now), 'the page shows what the axis has now: "' + c.now + '"');
      await page.evaluate(() => loadCfg());
    }
    {
      // app 2.02: C's maximum speed also in chuck and motor turns per minute; typing either sets the degrees / s
      const c = await page.evaluate(async () => {
        await loadCfg();
        await new Promise((r) => setTimeout(r, 300));
        const got = () => [$('c_aSpeed').value, $('c_aSpeedRpm').value, $('c_aSpeedMot').value].join('|');
        const sp = $('d_a_spr'); sp.value = 3200; sp.dispatchEvent(new Event('input', {bubbles: true}));
        const r = [got(), $('c_aSpeedNote').textContent];
        $('c_aSpeedRpm').value = 30; $('c_aSpeedRpm').dispatchEvent(new Event('change'));
        r.push(got(), $('c_aSpeed').classList.contains('changed'));
        $('c_aSpeedMot').value = 1238.4; $('c_aSpeedMot').dispatchEvent(new Event('change'));
        r.push(got());
        const el = $('c_aSpeed'); el.value = 90; el.dispatchEvent(new Event('input', {bubbles: true}));
        r.push(got());
        await loadCfg();
        return r;
      });
      {
        // whatever the simulated H4 has: chuck rpm = deg/s / 6, motor rpm = deg/s x 91.7333 steps/deg / 3200 x 60
        const [ds, rpm, mot] = c[0].split('|').map(Number);
        ok(ds > 0 && Math.abs(rpm - ds / 6) < 0.006 && Math.abs(mot - ds * 33024 / 360 / 3200 * 60) < 0.06 && /3200 steps per motor turn/.test(c[1]),
          'C maximum ' + ds + '°/s = ' + rpm + ' chuck rpm = ' + mot + ' motor rpm (3200 steps per motor turn): "' + c[1] + '"');
      }
      ok(c[2] == '180|30|309.6' && c[3] === true, 'C 30 chuck rpm typed: maximum 180°/s, motor 309.6 rpm, marked changed: ' + c[2]);
      ok(c[4] == '720|120|1238.4', 'C 1238.4 motor rpm typed: maximum 720°/s, 120 chuck rpm: ' + c[4]);
      ok(c[5] == '90|15|154.8', 'C maximum 90°/s typed: 15 chuck rpm, 154.8 motor rpm: ' + c[5]);
    }
    {
      // app 2.11: the motor's speed can be had on the same page; and the keyboard does not hide the field being written
      const c = await page.evaluate(async () => {
        localStorage.removeItem('h4drv'); drvMem = {}; if ($('d_a_spr')) $('d_a_spr').value = '';
        await loadCfg(); tab('params'); parShow('pa');
        await new Promise((r) => setTimeout(r, 400));
        const s = $('c_aSpr'), was = $('c_aSpeedMot').value; if (!s) return null;
        s.value = 3200; s.dispatchEvent(new Event('input', {bubbles: true}));
        const mot = +$('c_aSpeedMot').value, ds = +$('c_aSpeed').value, keep = JSON.parse(localStorage.getItem('h4drv')).a.spr;
        const f = [...document.querySelectorAll('main input[type=number]')].filter(e => e.offsetParent && !e.disabled).pop();
        f.focus({preventScroll: true});
        const y0 = f.getBoundingClientRect().bottom / innerHeight;
        h4Keyboard(0.5);
        const r = f.getBoundingClientRect(), b = document.querySelector('.hstop'), q = b.getBoundingClientRect();
        const out = { was, mot, ds, k: spu('a'), keep, y0, y1: r.bottom / innerHeight, top: r.top, head: document.querySelector('header').getBoundingClientRect().bottom,
          stop: document.elementFromPoint(q.left + q.width / 2, q.top + q.height / 2) === b };
        h4Keyboard(0); out.back = !kbBox && !f.closest('main>*').style.transform; f.blur();
        await loadCfg();
        return out;
      });
      ok(c && c.was === '' && c.keep === 3200 && c.k > 0 && Math.abs(c.mot - c.ds * c.k / 3200 * 60) < 0.06, 'driver steps typed beside C\'s speed: the motor rpm: ' + JSON.stringify(c));
      ok(c && c.y0 > 0.5 && c.y1 <= 0.5 && c.top >= c.head && c.stop && c.back, 'keyboard open: the field above it, STOP in reach; closed: back');
    }
    // 12b. app 1.72: the stick's speed curve beyond the dead zone: a small push slow, full travel the same top speed
    {
      const c = await page.evaluate(() => { const d = 0.35, at = n => gpDz(d + n * (1 - d), d); return [at(0.1), at(0.5), at(1), gpDz(0.2, d), -at(1) == gpDz(-1, d)]; });
      ok(Math.abs(c[0] - 0.0307) < 1e-3 && Math.abs(c[1] - 0.2375) < 1e-3 && c[2] == 1 && c[3] == 0 && c[4],
        'gamepad fine control: 10 % of the travel = ' + (c[0] * 100).toFixed(1) + ' % speed, 50 % = ' + (c[1] * 100).toFixed(1) + ' %, full = 100 %, dead zone 0');
    }
    // 12c. app 2.06: the 3D simulator: the air test program stored from the page, run by the real firmware with the C
    //      axis, followed: the positions the H4 reports lie on the program's path to its end
    {
      const boot0 = (await status()).boot;
      await page.evaluate(() => tab('settings'));
      await page.waitForFunction(() => cfg && document.getElementById('c_aAct'), null, { timeout: 10000 });
      await page.evaluate(() => { document.getElementById('c_aAct').checked = true; document.getElementById('c_hReq').checked = false; return saveCfg(); });
      for (let i = 0; i < 60; i++) { await sleep(500); try { if ((await status()).boot > boot0) break; } catch (e) {} }
      await sleep(3000);
      await page.evaluate(() => tab('control'));
      await page.waitForFunction(() => st.gcodeMode === 1 && st.cActive === 1, null, { timeout: 15000 }).catch(() => {});
      // (check 11 leaves the axes off)
      await page.evaluate(() => cmd('axes', '&on=1'));
      await page.waitForFunction(() => st.axesOn === 1, null, { timeout: 10000 }).catch(() => {});
      await page.evaluate(() => airTest());
      const sim3 = () => page.evaluate(() => simF && simF.contentWindow.h4simState ? simF.contentWindow.h4simState() : null);
      let v = null;
      for (let i = 0; i < 120; i++) { v = await sim3(); if (v && v.parsed && v.full) break; await sleep(500); }
      ok(v && v.parsed && v.n > 200 && v.stats.rapidCutCells === 0 && v.stats.minZ === -1, 'the air test is stored and shown in 3D: ' + JSON.stringify(v));
      // app 2.10: seen as the operator stands: chuck left, X+ towards (down left), Z+ right, and C+ lifts the near side
      const seen45 = await page.evaluate(() => {
        const w = simF.contentWindow, V = w.THREE.Vector3, g = w.workpieceGroup, a = g.rotation.z;
        const on = (o, x, y, z) => { w.scene.updateMatrixWorld(true); w.camera.updateMatrixWorld(true); const v = o.localToWorld(new V(x, y, z)).project(w.camera); return [v.x, v.y]; };
        const r = { x: on(w.viewRoot, 20, 0, 0), z: on(w.viewRoot, 0, 0, 20), chuck: on(w.viewRoot, 0, 0, -20) };
        const near = () => on(g, 20 * Math.cos(-a), 20 * Math.sin(-a), 0);
        const c0 = near(); g.rotation.z = a - 0.2; r.c = near()[1] - c0[1]; g.rotation.z = a;
        return r;
      });
      ok(seen45.x[0] < 0 && seen45.x[1] < 0 && seen45.z[0] > 0 && seen45.chuck[0] < 0 && seen45.c > 0, 'the 3D view is the operator\'s: ' + JSON.stringify(seen45));
      const stop = await page.evaluate(() => {
        const b = document.querySelector('.hstop'), r = b.getBoundingClientRect();
        return document.elementFromPoint(r.left + r.width / 2, r.top + r.height / 2) === b;
      });
      ok(stop, 'STOP stays in reach over the 3D view');
      // what the page saw and said during the run, printed with the result
      await page.evaluate(() => { window.REC = []; let l = ''; const m0 = msg; msg = t => { REC.push('"' + t + '"'); m0(t); };
        setInterval(() => { const k = st.state + ' run ' + st.running + ' line ' + (st.running ? '+' : st.lineNo) + ' ' + st.text; if (k != l) { l = k; REC.push((performance.now() / 1000).toFixed(1) + ' ' + k + ' X ' + st.x + ' Z ' + st.z + ' C ' + st.c); } }, 50); });
      await page.evaluate(() => simF.contentWindow.document.getElementById('bStart').click());
      // app 2.08: first what to zero (not homed here: it says so and lets the operator go on)
      await page.waitForFunction(() => zs && $('zsB'), null, { timeout: 15000 }).catch(() => {});
      ok(await page.evaluate(() => !!zs && zs.h.kind == 'polar' && zs.h.toolD === 6 && /Home All/.test($('zsB').textContent)), 'START of a polar program shows what to zero first');
      await page.evaluate(() => zsDo('go'));
      let seen = null;
      for (let i = 0; i < 120; i++) { await sleep(500); const w = await sim3(); if (w && w.running && w.result && w.result.samples > 20) { seen = w; break; } }
      ok(!!seen, 'it follows the H4 while the program runs: ' + JSON.stringify(seen));
      // app 2.07: closed and opened again in the middle of the run, by a page whose list does not have the file yet
      await page.evaluate(() => { simClose(); files = []; return simOpen('air-test.ngc'); });
      seen = null;
      for (let i = 0; i < 60; i++) { await sleep(500); const w = await sim3(); if (w && w.running && w.result && w.result.samples > 20) { seen = w; break; } }
      ok(seen && seen.idx > 5 && seen.result.max < 0.05, 'opened while it runs: it follows from there: ' + JSON.stringify(seen));
      s = await waitIdle(240000);
      await sleep(1500);
      v = await sim3();
      ok(v && v.result && v.result.reached && v.result.samples > 100 && v.result.max < 0.05,
        'the whole run lies on the path: ' + JSON.stringify(v && v.result) + ' "' + (v && v.box) + '" ' + JSON.stringify(s.text));
      console.log('      ' + (await page.evaluate(() => REC.join('\n      '))) + '\n      log: ' + await (await fetch(B + '/log')).text());
      await page.evaluate(() => { simClose(); });
      ok(await page.evaluate(() => $('simov').hidden && !simF), 'closed');
      // app 2.09: the guide shows Home All as it goes, and that it did not finish
      await page.evaluate(() => zeroSheet('air-test.ngc'));
      await page.evaluate(() => zsDo('home'));
      const homeRow = re => page.waitForFunction(re => { const b = $('zsB'); return b && new RegExp(re).test(b.textContent) && b.textContent; }, re, { timeout: 8000, polling: 50 }).then(h => h.jsonValue()).catch(() => null);
      const goes = await homeRow('Home All runs now');
      await page.evaluate(() => cmd('stop'));
      const ended = await homeRow('Home All did not finish');
      ok(!!goes && !!ended, 'the guide shows Home All running and that STOP ended it: "' + String(goes).slice(60, 190) + '" / "' + String(ended).slice(60, 190) + '"');
      await page.evaluate(() => sheetClose());
      await waitIdle();
    }
    // 13. a gamepad refusal is explained on the screen (app 1.63)
    const gx = await page.evaluate(() => [gpExplain('Home All first'), gpExplain('hold the safety button (L1) to move'), gpExplain('Axes are off: Axes ON in the app (beside STOP) or key A on the H4')]);
    ok(/Home All/.test(gx[0]) && /PS/.test(gx[0]) && /L1/.test(gx[1]) && /Axes|ΑΞΟΝΕΣ|άξονες/.test(gx[2]), 'gamepad refusals explained: "' + gx.join('" | "') + '"');
    process.kill(-proc.pid, 'SIGKILL');
    await sleep(7000);
    const panel = await page.evaluate(() => !$('conn').hidden && $('conn').textContent);
    ok(!!panel && /No connection|Χωρίς σύνδεση/.test(panel), 'H4 away for 7 s: the panel says so: "' + String(panel).replace(/\s+/g, ' ').slice(0, 120) + '"');
    proc = await startSim(true);
    await sleep(3000);
    ok(await page.evaluate(() => $('conn').hidden), 'H4 back: the panel is gone');

    ok(errs.length == 0, 'no error in the page' + (errs.length ? ': ' + errs.slice(0, 3).join(' | ') : ''));
  } catch (e) {
    ok(false, 'exception: ' + e.stack);
  } finally {
    await browser.close();
    try { process.kill(-proc.pid, 'SIGTERM'); } catch (e) {}
  }
  console.log('h4sim app: ' + n + ' checks, ' + fails + ' failures');
  process.exit(fails ? 1 : 0);
})();
