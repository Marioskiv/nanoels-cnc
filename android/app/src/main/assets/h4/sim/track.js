// track.js - where on the program's path the machine is, from the position the H4 reports (10 times a second), and how
// far from the path that position is. Pure: no page, no globals (node: require('./track.js')).
// The position is the one the H4 commands to its motors: a motor that loses steps is not seen here.
// Part of the NanoEls H4 CNC fork: https://github.com/Marioskiv/nanoels-cnc
// Copyright (c) 2026 Marioskiv
// SPDX-License-Identifier: GPL-3.0-or-later
(function (root, factory) {
  if (typeof module === 'object' && module.exports) module.exports = factory();
  else root.H4Track = factory();
})(this, function () {
  'use strict';
  function wrap180(a) { return ((a + 180) % 360 + 360) % 360 - 180; }

  // points: the parser's { r, theta, z, type, lineNum, machineRef }
  function createTracker(points) {
    var idx = 0, frac = 0, max = 0, maxLine = 0, n = 0, dev = null;
    // the drawing knows the real place only from the first cut on: the start is a guess, and after a G53 / G28 move
    // (drawn in a symbolic place) again from the next cut on
    var sure = new Uint8Array(points.length), on = 0;
    for (var k = 1; k < points.length; k++) {
      if (points[k].machineRef) on = 0;
      sure[k] = on;
      if (points[k].type === 'G1' && !points[k].machineRef) on = 1;
    }

    // the last point that belongs to a line up to this one
    function lastOfLine(line) {
      var lo = 0, hi = points.length - 1, best = 0;
      while (lo <= hi) {
        var m = (lo + hi) >> 1;
        if (points[m].lineNum <= line) { best = m; lo = m + 1; } else hi = m - 1;
      }
      return best;
    }

    // the distance (mm) from a position to the piece between point i-1 and i, and where on it (0..1). The angle counts
    // as the way at that radius, whole turns do not count.
    function toPiece(i, p) {
      var a = points[i - 1], b = points[i], R = Math.max(Math.abs(p.r), 0) * Math.PI / 180;
      var vx = b.r - a.r, vz = b.z - a.z, vc = (b.theta - a.theta) * R;
      var turn = b.theta - a.theta, mid = a.theta + turn / 2;
      var c = mid + wrap180(p.c - mid);
      var wx = p.r - a.r, wz = p.z - a.z, wc = (c - a.theta) * R;
      var L = vx * vx + vz * vz + vc * vc, t = L > 1e-12 ? (wx * vx + wz * vz + wc * vc) / L : 1;
      t = Math.max(0, Math.min(1, t));
      var ex = wx - t * vx, ez = wz - t * vz, ec = wc - t * vc;
      return { d: Math.sqrt(ex * ex + ez * ez + ec * ec), t: t };
    }

    // the program's own time at every point (rapids: the parser's indicative time)
    var cum = new Float64Array(points.length);
    for (k = 1; k < points.length; k++) cum[k] = cum[k - 1] + (points[k].segDurNom || 0);

    // the nearest piece from..to; at the same distance the later one (a second pass over the same path), up to the line
    function nearest(from, to, p, line) {
      var best = null, bi = from;
      for (var i = from; i <= to; i++) {
        var q = toPiece(i, p);
        if (!best || q.d < best.d - 0.003 || (q.d <= best.d + 0.003 && (!line || points[i].lineNum <= line))) { best = q; bi = i; }
      }
      return { d: best.d, t: best.t, i: bi };
    }

    var firstCut = 0;
    for (k = 1; k < points.length && !firstCut; k++) if (points[k].type === 'G1' && !points[k].machineRef) firstCut = points[k].lineNum;

    // p: { r, z, c }. line: the line the H4 runs now (undefined: it gives none, only the time narrows the search).
    // dt: seconds since the last position. running: false for the last position, after the run.
    // At the start of a run the H4 checks the program first and still gives the line of the run BEFORE (or 0): nothing
    // is compared until the line changes. The H4 reads the position before the line, so the position is never ahead.
    var line0 = null, trusted = false, counting = true;
    function update(p, line, dt, running, attach) {
      if (points.length < 2) return null;
      var last = points.length - 1, from = Math.max(1, idx), to = from, until, b;
      if (line !== undefined && !trusted) {
        if (line0 === null && !attach) line0 = line;
        if (line > 0 && line !== line0) {
          trusted = true;
          counting = line <= firstCut;   // started from a later line: compared once it is on the path
        } else return { index: idx, frac: 0, dev: null };
      }
      if (line > 0) {
        to = Math.max(1, lastOfLine(line));
        from = Math.min(to, Math.max(from, lastOfLine(line - 60)));
      } else {
        until = cum[from] + (dt > 0 ? dt : 0.1) * 3 + 1;
        while (to < last && cum[to] < until) to++;
      }
      b = nearest(from, to, p, line);
      idx = b.i; frac = b.t;
      if (!counting && sure[idx] && b.d < 0.05) counting = true;
      var known = !!sure[idx] && counting;
      dev = known ? b.d : null;
      if (known) { n++; if (b.d > max) { max = b.d; maxLine = points[idx].lineNum; } }
      return { index: idx - 1, frac: frac, dev: dev };
    }

    return {
      update: update,
      result: function () { return { samples: n, max: max, line: maxLine, index: idx, reached: idx >= points.length - 1 }; }
    };
  }
  return { createTracker: createTracker, wrap180: wrap180 };
});
