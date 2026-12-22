// h4sim.js - the page round the converter's simulator (sim.html). Two ways: PLAY the program, or FOLLOW the H4: the
// place on the path comes from the position the H4 reports, and the distance between the two is shown.
// The app's STOP lives in the same browser thread: everything long here is done in pieces of a few milliseconds.
// Part of the NanoEls H4 CNC fork: https://github.com/Marioskiv/nanoels-cnc
// Copyright (c) 2026 Marioskiv
// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';
(function () {
  var $ = function (id) { return document.getElementById(id); };
  var PIECE_MS = 10, DEV_OK = 0.1, DEV_BAD = 0.5;
  var el = false, name = '', parsed = false, live = true, speeds = [1, 3, 10, 30, 100], speed = 1;
  var track = null, last = null, wasRunning = false, liveT = 0, startedAt = 0, endText = null, dirty = true;
  var full = null, fullPos = 0, refreshMs = 0, slow = 0, mark = null, markAt = null;
  function t(en, gr) { return el ? gr : en; }
  function say(o) { parent.postMessage(Object.assign({ h4sim: 1 }, o), '*'); }

  // ---- the converter's material maps, coarser (tablet) and advanced in pieces ----
  function inPieces(make, cells) {
    return function (cfg) {
      cells(cfg);
      var m = make(cfg), pos = 0;
      var p = Object.assign({}, m);   // the arrays stay the same objects
      p.pending = false;
      p.advanceTo = function (pts, idx) {
        idx = Math.min(idx, pts.length - 1);
        if (idx < pos) { m.reset(); pos = 0; }
        var t0 = performance.now(), ch = pos === 0;
        while (pos < idx) {
          pos = Math.min(idx, pos + 4);
          if (m.advanceTo(pts, pos)) ch = true;
          if (performance.now() - t0 > PIECE_MS) break;
        }
        p.pending = pos < idx;
        p.at = pos;
        return ch;
      };
      return p;
    };
  }
  PolarCNC.material.createMaterial = inPieces(PolarCNC.material.createMaterial, function (c) { c.maxCells = 220; });
  PolarCNC.materialWrap.createWrapMaterial = inPieces(PolarCNC.materialWrap.createWrapMaterial, function (c) { c.maxAngles = 300; c.maxZ = 220; });
  // drawing the machined surface again takes the longest: at most a fifth of the time goes to it
  function timed(f) { return function (m) { var a = performance.now(); f(m); refreshMs = performance.now() - a; }; }
  refreshMaterialMesh = timed(refreshMaterialMesh);
  refreshWrapMesh = timed(refreshWrapMesh);

  // ---- the view: as the operator stands at the lathe ----
  // Chuck on the left, Z+ to the right, X+ (the cutter's side) towards the operator, seen 45 degrees between the two,
  // from a little above: the face and both moves are visible. The program's Y points down there, so everything is drawn
  // half a turn round the chuck's axis (a turn, not a mirror: C still turns the way the program says).
  function operatorView(dist, z) {
    camera.up.set(0, 1, 0);
    camera.position.set(-dist * 0.62, dist * 0.48, z + dist * 0.62);
    controls.target.set(0, 0, z);
    camera.near = dist * 0.001; camera.far = dist * 45; camera.updateProjectionMatrix();
  }
  faceCamera = operatorView;
  wrapCamera = function () { operatorView(wrapView.dist, wrapView.zMid); controls.update(); };

  // ---- the program ----
  function busy(s) { $('busy').textContent = s || ''; $('busy').classList.toggle('hid', !s); }
  function result(cls, big, small) {
    var r = $('res'); r.className = cls; r.textContent = '';
    if (!big) return;
    var b = document.createElement('b'); b.textContent = big; r.appendChild(b);
    (small || []).forEach(function (s) { var d = document.createElement('div'); d.textContent = s; r.appendChild(d); });
  }
  function profileOf(text) {
    var h = text.slice(0, 4000), m = h.match(/\( Output profile: rotary (\w)( inverted)?, X (radius|diameter)( inverted)?/i) || [];
    return { rotaryAxis: 'C', invertC: !!m[2], xDiameter: /diameter/i.test(m[3] || ''), invertX: !!m[4] };
  }
  function load(o) {
    name = o.name; parsed = false; $('name').textContent = name; result('', '');
    busy(t('Preparing the 3D view…', 'Ετοιμάζεται η 3D εικόνα…'));
    ['bPlay', 'bSpeed', 'tl'].forEach(function (i) { $(i).disabled = true; });
    setTimeout(function () { try { build(o.text, o.toolD); } catch (e) { busy(t('Cannot show this program: ', 'Δεν δείχνεται αυτό το πρόγραμμα: ') + e.message); say({ log: 'sim: ' + e.message }); } }, 60);
  }
  function build(text, toolD) {
    var t0 = performance.now(), P = profileOf(text);
    if (!/^[^(;]*C\s*[-+]?[\d.]/im.test(text)) throw new Error(t('it has no C moves. Only polar and wrap programs are shown in 3D (use Path).', 'δεν έχει κινήσεις C. Σε 3D δείχνονται μόνο πολικά και wrap (δες τη Διαδρομή).'));
    var pts = PolarCNC.parser.parsePolarGCode(text, P);
    if (pts.length < 2) throw new Error(t('fewer than two moves', 'λιγότερες από δύο κινήσεις'));
    var rCut = 0, zLo = Infinity, zHi = -Infinity, dMax = 0;
    pts.forEach(function (p) {
      if (p.toolD > dMax) dMax = p.toolD;
      if (p.type !== 'G1') return;
      rCut = Math.max(rCut, Math.abs(p.r)); zLo = Math.min(zLo, p.z); zHi = Math.max(zHi, p.z);
    });
    if (zLo > zHi) throw new Error(t('it has no cuts (G1)', 'δεν έχει κοπές (G1)'));
    var wrap = /\( Wrap G-code/i.test(text.slice(0, 2000));
    var m = text.slice(0, 2000).match(/CAM Z -> X = ([\d.]+) \+ Z/i);
    window._wrapR = wrap ? (m ? parseFloat(m[1]) : rCut) : null;
    window._gcodeStockR = Math.ceil(rCut + (dMax || 0) / 2 + 1);
    window._gcodeStockH = Math.max(zHi - zLo, Math.abs(zHi), 0) + window._gcodeStockR * 0.35;
    simToolDia = toolD > 0 ? toolD : null;
    toolpath = pts;
    matSim = null;
    buildScene(toolpath);
    myView();
    mark = new THREE.Mesh(new THREE.SphereGeometry(Math.max(rCut * 0.03, 0.8), 16, 12), new THREE.MeshBasicMaterial({ color: 0xff2030 }));
    mark.visible = false; workpieceGroup.add(mark); markAt = null;
    // the whole program's result (rapids through material) is worked out in the background
    full = window._wrapR
      ? PolarCNC.materialWrap.createWrapMaterial({ stockR: window._wrapR, zMin: matSim.zMin, zMax: matSim.zMin + (matSim.nz - 1) * matSim.cellZ, toolDia: simToolDia })
      : PolarCNC.material.createMaterial({ stockR: window._gcodeStockR, surfaceZ: matSim.surfaceZ, toolDia: simToolDia });
    fullPos = 0;
    if (!window._wrapR) full.program = { minZ: zLo };
    if (materialStats) materialStats = window._wrapR ? { minR: Math.max(0.01, pts.reduce(function (a, p) { return p.type === 'G1' ? Math.min(a, Math.abs(p.r)) : a; }, Infinity)) } : { minZ: zLo };
    parsed = true; seek(0);
    $('tl').max = String(toolpath.length - 1);
    ['bPlay', 'bSpeed', 'tl'].forEach(function (i) { $(i).disabled = false; });
    track = null; wasRunning = false; sawIdle = false; endText = null;
    busy(''); buttons(); check();
    say({ ready: 1, log: 'sim: ' + name + ', ' + toolpath.length + ' points, ready in ' + Math.round(performance.now() - t0) + ' ms, ' + gpu() });
    if (!dMax && !simToolDia) say({ askTool: 1 });
  }
  function gpu() {
    try {
      var g = renderer.getContext(), x = g.getExtension('WEBGL_debug_renderer_info');
      return x ? g.getParameter(x.UNMASKED_RENDERER_WEBGL) : g.getParameter(g.VERSION);
    } catch (e) { return '?'; }
  }
  // the program by itself (no H4): what the whole run does
  function check() {
    if (!parsed || (live && (wasRunning || endText))) return;
    var min = segTimeCum[segTimeCum.length - 1], lines = [t('Time without the machine\'s acceleration: ', 'Χρόνος χωρίς τις επιταχύνσεις: ') + clock(min)];
    if (full) return result('', t('Checking the material…', 'Έλεγχος υλικού…'), lines);
    var s = fullStats;
    if (s && s.rapidCutCells > 0) return result('bad', t('A rapid cuts material!', 'Γρήγορη κίνηση κόβει υλικό!'),
      [t('Lines ', 'Γραμμές ') + s.rapidLines.slice(0, 6).join(', ') + t(' (red)', ' (κόκκινο)')].concat(lines));
    if (s && s.unknownToolSegs > 0) lines.push(t('Cutter size unknown: only the centre\'s path is cut', 'Άγνωστο κοπτικό: φαίνεται μόνο η διαδρομή του κέντρου'));
    result('ok', t('No rapid cuts material', 'Καμία γρήγορη δεν κόβει υλικό'), lines);
  }
  var fullStats = null;
  function clock(s) { s = Math.round(s); return Math.floor(s / 60) + ':' + ('0' + s % 60).slice(-2); }

  // ---- play ----
  function seek(i) { currentIdx = i; currentFrac = 0; simTime = segTimeCum[i]; dirty = true; }
  function atTime(s) {
    var lo = 0, hi = toolpath.length - 1;
    if (s >= segTimeCum[hi]) { currentIdx = hi; currentFrac = 0; return true; }
    while (hi - lo > 1) { var m = (lo + hi) >> 1; if (segTimeCum[m] <= s) lo = m; else hi = m; }
    currentIdx = lo;
    var span = segTimeCum[lo + 1] - segTimeCum[lo];
    currentFrac = span > 1e-9 ? Math.max(0, Math.min(1, (s - segTimeCum[lo]) / span)) : 0;
    return false;
  }

  // ---- follow the H4 ----
  function status(s) {
    last = s;
    if (!parsed) return;
    var running = !!s.running && s.program === name, now = Date.now(), dt = (now - statusAt) / 1000;
    statusAt = now;
    if (live && running && !wasRunning) {   // a new run
      track = H4Track.createTracker(toolpath); attach = !sawIdle; isPlaying = false; startedAt = Date.now(); endText = null; seek(0); liveT = 0;
    }
    if (live && track && (running || wasRunning)) {
      var p = { r: s.x, z: s.z, c: s.c };
      var prof = profile; if (prof) { p.r = (prof.invertX ? -p.r : p.r) / (prof.xDiameter ? 2 : 1); p.c = prof.invertC ? -p.c : p.c; }
      var u = track.update(p, s.lineNo, dt, running, attach);
      if (u) {
        liveT = segTimeCum[u.index] + u.frac * (segTimeCum[u.index + 1] - segTimeCum[u.index]);
        markAt = u.dev !== null && u.dev > DEV_OK ? p : null;
        report(running, u.dev);
      }
    }
    if (wasRunning && !running) { buttons(); say({ log: 'sim: run ended, ' + JSON.stringify(track ? track.result() : null) }); }
    if (!running) sawIdle = true;
    if (running !== wasRunning) { wasRunning = running; buttons(); }
    if (running) dirty = true;
  }
  var profile = null, statusAt = Date.now(), sawIdle = false, attach = false;
  function report(running, dev) {
    var r = track.result(), cls = r.max > DEV_BAD ? 'bad' : r.max > DEV_OK ? 'warn' : 'ok';
    var far = t('Farthest from the program: ', 'Μέγιστη απόκλιση από το πρόγραμμα: ') + r.max.toFixed(3) + ' mm' + (r.max > DEV_OK ? t(', line ', ', γραμμή ') + r.line : '');
    var time = (attach ? t('Watched for ', 'Παρακολούθηση ') : t('Time ', 'Χρόνος ')) + clock((Date.now() - startedAt) / 1000);
    if (running) result(cls, t('Following the H4', 'Ακολουθεί το H4') + (dev === null ? '' : ' · ' + dev.toFixed(3) + ' mm'), [far, time]);
    else {
      endText = 1;
      result(r.reached ? cls : 'warn', r.reached ? t('The run reached the end', 'Έφτασε στο τέλος') : t('Stopped before the end', 'Σταμάτησε πριν από το τέλος'),
        [far, time, t('(the position the H4 gives to the motors: lost steps are not seen here)', '(η θέση που δίνει το H4 στα μοτέρ: χαμένα βήματα δεν φαίνονται εδώ)')]);
    }
  }

  // ---- the loop (instead of the converter's) ----
  animLoop = function (ts) {
    requestAnimationFrame(animLoop);
    var dt = lastTs > 0 ? Math.min((ts - lastTs) / 1000, 0.15) : 0, raw = lastTs > 0 ? ts - lastTs : 0;
    lastTs = ts;
    if (controls.update()) dirty = true;
    if (parsed) {
      if (full) {
        full.advanceTo(toolpath, toolpath.length - 1);
        if (!full.pending) { fullStats = full.stats(); full = null; check(); }
      }
      if (live && wasRunning || live && endText) {
        // glide to where the H4 was seen last
        if (Math.abs(liveT - simTime) > 1e-4) {
          simTime = liveT < simTime || liveT - simTime > 20 ? liveT : simTime + (liveT - simTime) * Math.min(1, dt * 9);
          atTime(simTime); dirty = true;
        }
      } else if (isPlaying) {
        simTime += dt * speed;
        if (atTime(simTime)) { isPlaying = false; simTime = segTimeCum[toolpath.length - 1]; buttons(); }
        dirty = true;
      }
      if (matSim && (matSim.pending || matDirty)) dirty = true;
    }
    if (!dirty) return;
    dirty = false;
    var was = isPlaying;
    isPlaying = true;                 // simulator.js: draw the surface again only now and then
    var before = matLastRefresh;
    updateScene();
    viewRoot.rotation.z = Math.PI;    // operatorView
    if (matLastRefresh !== before) matLastRefresh += Math.min(refreshMs * 4, 1500);
    isPlaying = was;
    if (mark) {
      mark.visible = !!markAt;
      if (markAt) { var a = markAt.c * Math.PI / 180; mark.position.set(markAt.r * Math.cos(a), markAt.r * Math.sin(a), markAt.z); }
    }
    if (parsed) text();
    renderer.render(scene, camera);
    // a slow graphics chip: fewer pixels
    slow = raw > 70 ? slow + 1 : Math.max(0, slow - 1);
    if (slow > 25 && renderer.getPixelRatio() > 1) { renderer.setPixelRatio(1); size(); slow = 0; say({ log: 'sim: slow drawing, fewer pixels' }); }
  };
  function text() {
    var followed = live && last && wasRunning, x = followed ? last.x : parseFloat(tX.textContent), z = followed ? last.z : parseFloat(tZ.textContent),
      c = followed ? last.c : parseFloat(tC.textContent);
    $('pos').textContent = 'X ' + x.toFixed(3) + '  Z ' + z.toFixed(3) + '  C ' + c.toFixed(2) + '°';
    $('ln').textContent = t('line ', 'γραμμή ') + tLine.textContent + '  ' + tMode.textContent + (followed ? '  · H4' : '');
    if (document.activeElement !== $('tl') || followed) $('tl').value = String(currentIdx);
  }
  function myView() { if (simWrap) wrapCamera(); else { faceCamera(Math.max(window._gcodeStockR * 4.7, 60), sceneFaceZ); controls.update(); } }
  function size() {
    var c = renderer.domElement, w = $('view').clientWidth, h = $('view').clientHeight || 1;
    if (!w) return;
    renderer.setSize(w, h, false); camera.aspect = w / h; camera.updateProjectionMatrix(); dirty = true;
  }
  onResize = size;

  // ---- buttons ----
  function buttons() {
    $('bPlay').textContent = isPlaying ? '⏸ ' + t('Pause', 'Παύση') : '▶ ' + t('Play', 'Προβολή');
    $('bStart').textContent = t('START', 'ΕΚΚΙΝΗΣΗ'); $('bStart').disabled = !parsed || wasRunning;
    $('bSpeed').textContent = speed + '×';
    $('bLive').textContent = t('Live', 'Ζωντανά'); $('bLive').classList.toggle('on', live);
    $('bView').textContent = viewMode === 'rotary' ? t('Part turns', 'Γυρίζει') : t('Part fixed', 'Σταθερό');
    $('bPaths').textContent = t('Paths', 'Διαδρομές'); $('bPaths').classList.toggle('on', showPaths);
    $('bClose').textContent = '✕';
    $('side').textContent = t('Seen from your place: chuck left, X+ towards you, Z+ right', 'Όπως το βλέπεις εσύ: τσοκ αριστερά, X+ προς εσένα, Z+ δεξιά');
    var busyLive = live && wasRunning;
    $('bPlay').disabled = $('tl').disabled = !parsed || busyLive;
    dirty = true;
  }
  $('bPlay').onclick = function () {
    if (!parsed) return;
    endText = null; markAt = null;
    if (!isPlaying && currentIdx >= toolpath.length - 1) seek(0);
    isPlaying = !isPlaying; buttons(); check();
  };
  // the app checks the program and asks before anything moves (startSel)
  $('bStart').onclick = function () { live = true; isPlaying = false; buttons(); say({ start: 1 }); };
  $('bSpeed').onclick = function () { speed = speeds[(speeds.indexOf(speed) + 1) % speeds.length]; buttons(); };
  $('bLive').onclick = function () { live = !live; markAt = null; if (!live) { endText = null; simTime = segTimeCum ? segTimeCum[currentIdx] : 0; check(); } else if (wasRunning && !track) wasRunning = false; buttons(); };
  $('bView').onclick = function () {
    viewMode = viewMode === 'rotary' ? 'static' : 'rotary';
    if (parsed) myView();
    buttons();
  };
  $('bPaths').onclick = function () { setShowPaths(!showPaths); buttons(); };
  $('bClose').onclick = function () { say({ close: 1 }); };
  $('tl').oninput = function () { isPlaying = false; endText = null; markAt = null; seek(parseInt($('tl').value, 10)); buttons(); };

  addEventListener('message', function (e) {
    if (e.source !== parent || !e.data || !e.data.h4app) return;
    var d = e.data;
    if (d.lang !== undefined) { el = d.lang === 'el'; buttons(); }
    if (d.text !== undefined) { profile = profileOf(d.text); load(d); }
    if (d.st) status(d.st);
  });
  // for the tests
  window.h4simState = function () {
    return { parsed: parsed, live: live, running: wasRunning, idx: currentIdx, n: toolpath.length, wrap: simWrap, full: !full, stats: fullStats,
      result: track ? track.result() : null, box: $('res').textContent, cls: $('res').className, at: matSim ? matSim.at : -1 };
  };

  try {
    initThree(); renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 1.5)); size(); buttons(); say({ up: 1 });
  } catch (e) {
    busy(t('This device cannot show 3D (WebGL): ', 'Η συσκευή δεν δείχνει 3D (WebGL): ') + e.message); say({ up: 1, log: 'sim: no WebGL: ' + e.message });
  }
})();
