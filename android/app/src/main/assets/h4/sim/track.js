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

    // p: { r, z, c }. line: the line the H4 says it runs (0 = not known). dt: seconds since the last position.
    // The line only narrows the search: at the start of a run the H4 still gives the line of the run BEFORE, so the
    // place moves on no further than the time allows (feed override up to 200 %, and some room).
    var ahead = 0, aheadAt = 0, first = true;
    function update(p, line, dt, attach) {
      if (points.length < 2) return null;
      var last = points.length - 1, from = Math.max(1, idx), to = from, until, b;
      if (attach && first && line > 0) {   // opened in the middle of a run: anywhere on that line
        from = Math.max(1, lastOfLine(line - 1));
        to = Math.max(from, lastOfLine(line + 1));
      }
      first = false;
      until = cum[from] + (dt > 0 ? dt : 0.1) * 3 + 1;
      while (to < last && cum[to] < until) to++;
      if (line > 0) to = Math.max(from, Math.min(to, lastOfLine(line + 1)));
      b = nearest(from, to, p, line);
      // not here, but exactly at the line the H4 gives, three times in a row: started from a later line
      if (line > 0 && b.d > 0.5) {
        var a0 = Math.max(1, lastOfLine(line - 2)), a = nearest(a0, Math.max(a0, lastOfLine(line + 1)), p, line);
        // (moving, and away from the centre, where every angle fits)
        ahead = a.i > Math.max(to, aheadAt) && a.d < 0.05 && Math.abs(p.r) > 1 ? ahead + 1 : 0;
        aheadAt = ahead ? a.i : 0;
        if (ahead >= 3) { b = a; max = 0; maxLine = 0; n = 0; ahead = 0; }
      } else ahead = 0;
      idx = b.i; frac = b.t;
      var known = !!sure[idx];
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
