# Tapered threads (firmware 1.65): runs the H4's modeTurn (extracted unchanged) in lathe_sim for a thread with a taper
# and checks that during every cut X follows Z by taper / 2 per mm, that the retract clears the larger end before Z
# goes back, and that a straight thread is unchanged. Usage: python3 taper.py <lathe_sim>
# https://github.com/Marioskiv/nanoels-cnc
# Copyright (c) 2026 Marioskiv - SPDX-License-Identifier: GPL-3.0-or-later
import subprocess, sys, json
sim = sys.argv[1]; fails = 0; checks = 0
def ok(c, what):
    global fails, checks
    checks += 1
    if not c: fails += 1; print('FAIL', what)
def run(pitch, passes, xs, xe, tt, td, length=13.5):
    # thread `length` mm (z 0 -> length), the cross slide from xs to xe (H4 frame, mm), flank off
    a = [sim, '7', str(pitch), '1', str(passes), '0', '1', str(length), '0', str(max(xs, xe)), str(min(xs, xe)), '0', str(xs),
         '0', '29.5', str(tt), str(td)]
    r = subprocess.run(a, capture_output=True, text=True)
    return json.loads(r.stdout)
SAFE = 0.5
for pitch, xs, xe, tt, td in [(1.814, -10.0, -9.0, 1 / 16, 1), (1.814, -10.0, -11.0, 1 / 16, 1), (-1.337, -10.0, -9.2, 1 / 16, -1),
                              (2.309, -15.0, -13.5, 0.1, 1)]:
    p = run(pitch, 5, xs, xe, tt, td); straight = run(pitch, 5, xs, xe, 0, 1)
    ok(len(p) > 100, f'path {pitch} {tt}')
    passes = sorted({op for z, x, op, sub in p if sub == 2})
    ok(len(passes) == 5, f'5 passes cut {passes}')
    out = None
    for op in passes:
        cut = [(z, x) for z, x, o, sub in p if o == op and sub == 2]
        z0, x0 = cut[0]
        # the direction out of the material: where the tool goes when it retracts (sub 3)
        ret = [x for z, x, o, sub in p if o == op and sub == 3]
        worst = 0
        for z, x in cut:
            want = abs(z - z0) * tt / 2
            got = abs(x - x0)
            worst = max(worst, abs(got - want))
        ok(worst < 0.004, f'pass {op} pitch {pitch}: X follows Z by taper/2 (worst {worst:.4f} mm)')
        zl, xl = cut[-1]  # the last step of the cut is logged with the retract (sub 3): up to one sample short
        ok(abs(abs(zl - z0) - 13.5) < 0.03, f'pass {op}: full length {abs(zl - z0):.3f}')
        if ret:
            xr = ret[-1]
            o = 1 if xr > xl else -1                       # out of the material
            if out is None: out = o
            ok(o == out, f'pass {op}: same out direction')
            # td = +1: along the cut the tool moved out of the material; -1: into it
            ok((xl - x0) * o * td > 0, f'pass {op}: taper direction td {td}')
            back = [x for z, x, o2, sub in p if o2 == op and sub == 4]
            if back:
                hi = max((x0 - xr) * o, (xl - xr) * o)      # both ends of this pass's cut, measured out from the retract
                ok(-hi >= SAFE - 0.002, f'pass {op}: Z returns {-hi:.3f} mm clear of both ends (>= {SAFE})')
    # a straight thread does not move X while cutting
    for op in sorted({op for z, x, op, sub in straight if sub == 2}):
        xs_ = {round(x, 4) for z, x, o, sub in straight if o == op and sub == 2}
        ok(len(xs_) == 1, f'straight pass {op}: X fixed')
print(f'taper: {checks} checks, {fails} failures'); sys.exit(1 if fails else 0)
