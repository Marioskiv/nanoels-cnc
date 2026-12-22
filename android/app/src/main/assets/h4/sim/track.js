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

    // p: { r, z, c }, line: the line the H4 runs (0 = not known). Only forwards, up to the line that runs.
    function update(p, line) {
      if (points.length < 2) return null;
      var to = line > 0 ? lastOfLine(line + 1) : Math.min(points.length - 1, idx + 400);
      var from = Math.max(1, idx);
      if (line > 0) from = Math.max(from, lastOfLine(line - 60));
      to = Math.max(to, from);
      var best = null, bi = from;
      for (var i = from; i <= to; i++) {
        var q = toPiece(i, p);
        // at the same distance: the later one (a second pass over the same path)
        if (!best || q.d < best.d - 0.003 || (q.d <= best.d + 0.003 && points[i].lineNum <= line)) { best = q; bi = i; }
      }
      idx = bi; frac = best.t;
      var known = !!sure[bi];
      dev = known ? best.d : null;
      if (known) { n++; if (best.d > max) { max = best.d; maxLine = points[bi].lineNum; } }
      return { index: bi - 1, frac: frac, dev: dev };
    }

    return {
      update: update,
      result: function () { return { samples: n, max: max, line: maxLine, index: idx, reached: idx >= points.length - 1 }; }
    };
  }
  return { createTracker: createTracker, wrap180: wrap180 };
});
