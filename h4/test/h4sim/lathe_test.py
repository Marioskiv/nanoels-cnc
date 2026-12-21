#!/usr/bin/env python3
"""lathe_test.py - the H4's lathe modes (electronic lead screw) of the whole firmware on a PC (test/h4sim), set and
started through the web API as the app's Lathe screen does (/lathe), with a simulated spindle turning the encoder.
The machine is recorded every millisecond (spindle encoder counts and the motors' steps from the STEP / DIR pins):
  - gearbox (feed / thread by hand): Z follows the spindle at exactly the pitch, also when the spindle turns back;
  - thread, 1 start: every pass cuts in the same groove (Z against the spindle angle, to the step), the depth grows
    to the end, the H4 switches itself off at the end;
  - thread, 2 starts: the two starts half a turn apart, each start's passes in its own groove;
  - turning: the tool never leaves the stops, the last pass is at the final diameter;
  - constant feed after a jog with the H4 OFF: the motor goes where the H4 counts (firmware 1.66);
  - firmware 1.67: feed % while turning (and the feed back after), continue from a pass, the spindle count in /status,
    catching a thread (the passes cut where the tool was put into the groove).
Usage: python3 lathe_test.py [BUILD_DIR] [PORT]      (exit 1 on a failure)
Part of the NanoEls H4 CNC fork: https://github.com/Marioskiv/nanoels-cnc
Copyright (c) 2026 Marioskiv
SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import scenario_test as T  # noqa: E402  (HTTP helpers, the firmware's defaults)

BUILD = sys.argv[1] if len(sys.argv) > 1 else os.path.join(tempfile.gettempdir(), "h4sim-test")
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 18680
T.PORT, T.B, T.C = PORT, "http://127.0.0.1:%d" % PORT, "http://127.0.0.1:%d" % (PORT + 1)
COUNTS = 1200  # encoder counts per spindle turn in the simulation (600 PPR, both edges of A, as the H4's PCNT)
checks = failures = 0


def check(ok, what):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
    print(("ok  : " if ok else "FAIL: ") + what, flush=True)


def lathe(**args):
    import urllib.parse
    return T.http(T.B + "/lathe?" + urllib.parse.urlencode(args), "POST", b"")


def setup(**args):
    """Sets a lathe operation as the app does, once the H4 is OFF again (a STOP takes a moment); the values must be
    taken (200), or the next start would run the previous operation."""
    end = time.time() + 5
    while T.status()["on"] and time.time() < end:
        time.sleep(0.1)
    code, text = lathe(**args)
    if code != 200:
        check(False, "the H4 takes the operation's values (%d %s)" % (code, text))
    return code


def trace(since):
    return [list(map(int, line.split())) for line in T.http(T.C + "/trace?from=%d" % since)[1].splitlines()]


def run_until_off(timeout):
    """Polls as the app does while a lathe operation runs; returns when the H4 has switched itself off."""
    end = time.time() + timeout
    time.sleep(1)
    while time.time() < end:
        s = T.status()
        if not s["on"]:
            return s
        time.sleep(0.35)
    return T.status()


def synced_segments(rows, a, axis=2, min_ms=100):
    """Parts of the record where the axis moves at a steps per encoder count (cutting a thread, or the gearbox).
    Each: (direction, rows). Windows of 100 ms, within 5 % + 3 steps (on the PC the firmware follows the spindle a
    few ms late, varying with the PC's load; at a slow spindle one stroke can come out as a few pieces, which
    join_strokes() puts back together)."""
    w, segs, cur = 100, [], None
    for i in range(w, len(rows)):
        ds = rows[i][1] - rows[i - w][1]
        dz = rows[i][axis] - rows[i - w][axis]
        if ds != 0 and dz != 0 and abs(abs(dz) - a * abs(ds)) <= 0.05 * a * abs(ds) + 3:
            sgn = 1 if dz * ds > 0 else -1
            if cur is None or cur[0] != sgn:
                cur = (sgn, [])
                segs.append(cur)
            cur[1].append(rows[i])
        else:
            cur = None
    return [s for s in segs if len(s[1]) >= min_ms]


def join_strokes(segs, a, gap_ms=600, same=6):
    """Pieces of one stroke: same direction, less than gap_ms apart and on the same line (offset within 'same'
    steps) -> one stroke."""
    out = []
    for seg in segs:
        if out and out[-1][0] == seg[0] and seg[1][0][0] - out[-1][1][-1][0] < gap_ms \
                and abs(offset(out[-1], a)[0] - offset(seg, a)[0]) <= same:
            out[-1] = (seg[0], out[-1][1] + seg[1])
        else:
            out.append(seg)
    return out


def offset(seg, a):
    """The line z = sgn * a * spindle + b of one segment: its b (median) and how far the samples are from it (5 ...
    95 %: on the PC a single delay of the loop() thread by a few ms puts a few samples off the line)."""
    sgn, rows = seg
    b = sorted(r[2] - sgn * a * r[1] for r in rows)
    n = len(b)
    return b[n // 2], b[(n * 95) // 100] - b[(n * 5) // 100]


def main():
    r = subprocess.run([sys.executable, os.path.join(HERE, "build.py"), BUILD], capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout + r.stderr)
        return 1
    if os.path.isdir(os.path.join(BUILD, "data")):
        shutil.rmtree(os.path.join(BUILD, "data"))
    proc = subprocess.Popen(["sh", os.path.join(HERE, "run.sh"), BUILD, str(PORT)], start_new_session=True,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        for _ in range(100):
            try:
                T.status()
                break
            except Exception:
                time.sleep(0.1)
        run_checks()
    finally:
        os.killpg(proc.pid, signal.SIGTERM)
        proc.wait()
    print("h4sim lathe: %d checks, %d failures" % (checks, failures))
    return 1 if failures else 0


def run_checks():
    spm_z = T.SPM["Z"]
    chuck_checks()
    bad_value_checks()
    # 1. gearbox: pitch 1.5 mm, 10 turns forward, then 4 turns back
    pitch = 1.5
    a = pitch * spm_z / COUNTS
    setup(mode=0, pitch=pitch)
    T.ctl("/spindle", rpm=0)
    since = T.sim()["ms"]
    # measured with the spindle standing (on the PC the firmware follows it a few ms late, by how busy the PC is)
    lathe(do="start")
    time.sleep(0.8)
    t1 = T.sim()["ms"]           # standing, the H4 ON
    T.ctl("/spindle", rpm=120)
    time.sleep(5)                # 10 turns
    T.ctl("/spindle", rpm=0)
    time.sleep(0.8)
    t2 = T.sim()["ms"]
    T.ctl("/spindle", rpm=-120)
    time.sleep(2)                # 4 turns back
    T.ctl("/spindle", rpm=0)
    time.sleep(0.8)
    t3 = T.sim()["ms"]
    rows = trace(since)
    T.post("/cmd", **{"do": "stop"})
    nearest = lambda t: max((r for r in rows if r[0] <= t), key=lambda r: r[0], default=None)
    r1, r2, r3 = nearest(t1), nearest(t2), nearest(t3)
    if r1 and r2 and r3:
        mm_per_turn = (r2[2] - r1[2]) / spm_z / ((r2[1] - r1[1]) / COUNTS)
        check(abs(abs(mm_per_turn) - pitch) < 0.0005, "gearbox 1.5 mm, 10 turns: Z moved %.4f mm per turn" % mm_per_turn)
        # the line Z = k * spindle + b: the same b after 4 turns back (the motor also takes up its backlash)
        k = (r2[2] - r1[2]) / (r2[1] - r1[1])
        b2, b3 = r2[2] - k * r2[1], r3[2] - k * r3[1]
        check(abs(abs(b3 - b2) - T.BACKLASH["Z"]) <= 3 or abs(b3 - b2) <= 3,
              "the spindle turned back 4 turns: Z went back on the same line (%.1f steps apart, backlash %d)" % (b3 - b2, T.BACKLASH["Z"]))
    else:
        check(False, "gearbox: no record at the times asked")

    # 2. thread, 1 start: 1.5 mm, 6 mm long, 1 mm deep, 3 passes
    thread_case(pitch=1.5, starts=1, passes=3)
    # 3. thread, 2 starts, 2 mm pitch (4 mm lead), at 40 rpm: Z then runs below its start speed. Faster, the loop()
    #    thread is interrupted for milliseconds by the PC and the following looks irregular here; the firmware itself
    #    follows within 2 steps at any of these speeds (follow_test.cpp, exact time)
    thread_case(pitch=2.0, starts=2, passes=2, rpm=40)

    # 4. turning: Z from 0 to -8, X from 0 to -1 (radius), 3 passes, feed 0.2 mm per turn
    setup(mode=4, pitch=0.2, passes=3, starts=1, zl=0, zr=-8, xl=0, xr=-1)
    T.ctl("/spindle", rpm=300)
    time.sleep(0.5)
    st0, m0 = T.status(), T.sim()["motors"]   # where Z is (work mm) and its motor: the stops on the motor
    since = T.sim()["ms"]
    lathe(do="start")
    s = run_until_off(120)
    rows = trace(since)
    T.ctl("/spindle", rpm=0)
    zs = [r[2] for r in rows]
    st = s["lathe"]
    check(not s["on"] and st["done"], "turning: 3 passes done, the H4 switched itself off")
    sz = T.SIGN["Z"]
    to_mm = lambda m: st0["z"] + sz * (m - m0["Z"]) / spm_z   # motor steps -> the H4's Z (backlash not counted)
    zmin, zmax = min(to_mm(z) for z in zs), max(to_mm(z) for z in zs)
    bl = T.BACKLASH["Z"] / spm_z
    check(zmin >= -8 - bl - 0.01 and zmax <= 0 + bl + 0.01,
          "turning: Z stayed between the stops 0 and -8 (%.3f .. %.3f mm, backlash %.2f)" % (zmin, zmax, bl))
    lathe_jog_checks()  # last: its moves leave Z's backlash taken the other way
    lathe_speed_jog_checks()
    outside_stops_checks()
    jog_queue_checks()
    async_dir_checks()
    feed_pct_checks()
    from_pass_checks()
    spindle_dir_checks()
    catch_thread_checks()
    encoder_reverse_checks()  # restarts the H4 twice
    stops_after_restart_checks()  # restarts the H4
    c_spindle_checks()  # restarts the H4 (C connected)
    lathe_jog_like_gcode_checks()
    lathe_jog_stops_checks()


def c_spindle_checks():
    """Firmware 1.63 (Marios: in the lathe modes C turns the chuck as the spindle, through its belt, and C jogs): the
    chuck is driven by the A1 motor here (/spindle?cfollow), the encoder follows it. C turns at the asked rpm from the
    LEDC pulse generator, the gearbox follows the encoder (Z = turns x pitch), GCODE mode and C jog are refused while it
    turns, STOP brings it down to a stop, afterwards C's angle is marked as not exact; C's jog step in a lathe mode."""
    code = set_config(aAct=1, cSpMax=60)
    cfg = {i["k"]: i["v"] for i in __import__("json").loads(T.http(T.B + "/config")[1])["items"]}
    spt = float(cfg["aSteps"]) * 3600000.0 / float(cfg["aScrew"])   # C steps per chuck turn
    check(code == 200 and T.status()["cs"]["on"] == 0, "C connected, C as the spindle off (C steps per turn %.0f)" % spt)
    T.ctl("/spindle", cfollow=spt)
    # C jog step in a lathe mode: 10 degrees
    lathe(mode=0, pitch=0, zl="", zr="", xl="", xr="")
    a0 = T.sim()["motors"]["A1"]
    c1, t1 = T.post("/jogstep", axis="c", d=10, f=3000)
    end = time.time() + 5
    time.sleep(0.3)
    while T.status().get("jog") and time.time() < end:
        time.sleep(0.1)
    da = T.sim()["motors"]["A1"] - a0
    check(c1 == 200 and abs(abs(da) - spt / 36) <= 2, "C jog step 10 deg in a lathe mode: %d steps (%.0f) %s" % (da, spt / 36, t1))
    # the gearbox at 1 mm per turn, ON, with C turning the chuck at 20 rpm for 6 s
    setup(mode=0, pitch=1.0)
    lathe(do="start")
    time.sleep(0.5)
    snap0 = T.sim(); m0 = snap0["motors"]  # one snapshot: spindleCounts and Z read at the same instant
    code_s, text_s = T.post("/cspin", rpm=20)
    time.sleep(2.0)
    st = T.status()
    g_code, g_text = T.post("/cmd", **{"do": "gcode"})
    j_code, _ = T.post("/jogstep", axis="c", d=1, f=100)
    check(code_s == 200 and st["cs"]["on"] == 1 and abs(st["cs"]["rpm"] - 20) < 0.5 and g_code == 409 and j_code == 409,
          "C as the spindle: %s, at %.1f rpm (20), GCODE mode refused (%s), C jog refused" % (text_s, st["cs"]["rpm"], g_text))
    m1, t1ms = T.sim()["motors"], T.sim()["ms"]
    time.sleep(3.0)
    m2, t2ms = T.sim()["motors"], T.sim()["ms"]
    rpm = (m2["A1"] - m1["A1"]) / spt / ((t2ms - t1ms) / 60000.0)
    check(abs(rpm - 20) < 0.6, "C turned the chuck at %.2f rpm (20) - measured from its step pin" % rpm)
    T.post("/cspin", rpm=0)
    end = time.time() + 6
    while T.status()["cs"]["on"] and time.time() < end:
        time.sleep(0.1)
    # wait until the chuck has truly stopped (spindleCounts stable), not just until cs.on flips: at a 6 s timeout the
    # chuck may still be decelerating, and then turns and Z were read while moving (flaky, GitHub 2026-12-19)
    prev = None
    end = time.time() + 6
    while time.time() < end:
        time.sleep(0.2)
        c = T.sim()["spindleCounts"]
        if prev is not None and c == prev:
            break
        prev = c
    snap3 = T.sim(); m3 = snap3["motors"]  # one snapshot, chuck at rest: spindleCounts and Z at the same instant
    turns = (snap3["spindleCounts"] - snap0["spindleCounts"]) / COUNTS
    dz = abs(m3["Z"] - m0["Z"]) / T.SPM["Z"]
    st = T.status()
    # Z is read from its motor's steps: when Z had last moved the other way (one step back at the start is enough, as
    # the PC's timing has it), the motor also takes up Z's backlash first - right, and the H4 counts Z without it (as
    # the gearbox check 1 above allows). Seen on GitHub 2026-12-20: 1.698 turns, Z 2.348 mm = 1.698 + 0.650 backlash.
    bl = T.BACKLASH["Z"] / T.SPM["Z"]
    tol = 0.02 * turns + 0.02
    check(turns > 1.0 and (abs(dz - turns * 1.0) < tol or abs(dz - bl - turns * 1.0) < tol),
          "the gearbox followed the chuck turned by C: %.3f turns, Z %.3f mm (1 mm per turn, + %.2f backlash if taken up)" % (turns, dz, bl))
    check(st["cs"]["on"] == 0 and st["cs"]["lost"] == 1 and T.sim()["ledcHz"] == 0 and "other way" not in st["cs"]["note"],
          "C STOP: down to a stop, no more pulses, C's angle marked not exact (lost %s), note '%s'" % (st["cs"]["lost"], st["cs"]["note"]))
    # STOP of the app stops C too; the H4 at OFF after it
    T.post("/cspin", rpm=-15)
    time.sleep(1.5)
    on1 = T.status()["cs"]["on"]
    T.post("/cmd", **{"do": "stop"})
    end = time.time() + 6
    while T.status()["cs"]["on"] and time.time() < end:
        time.sleep(0.1)
    st = T.status()
    check(on1 == 1 and st["cs"]["on"] == 0 and not st["on"], "STOP stops C turning backward as the spindle too (on %d -> %d)" % (on1, st["cs"]["on"]))
    check(T.post("/cspin", rpm=61)[0] == 409, "C as the spindle: faster than cSpMax (60) refused")
    T.ctl("/spindle", cfollow=0)


def outside_stops_checks():
    """Firmware 1.61 (Marios's H4, 2026-12-16): an axis outside its lathe stops (moved there by Home All or a program).
    The original H4 sent it straight to the stop at the first key press - one move of the whole distance, at Marios's
    H4 250 mm, more than the travel: emergency stop "Requested position outside machine" after every start. Now a key
    or a jog step moves it by its own step towards the stops, and not at all further out; no emergency stop."""
    lathe(mode=0, pitch=0, zl="", zr="", xl="", xr="")
    time.sleep(0.3)
    z0 = T.status()["z"]
    lathe(zl=z0 + 20, zr=z0 + 10)          # both stops on the left of Z: Z stands outside them on the right
    for _ in range(20):
        if T.status()["lathe"]["zr"] is not None:
            break
        time.sleep(0.05)
    _, z1, _, _ = hold_key(37, 0.6)        # RIGHT: further out - nothing
    check(abs(z1 - z0) < 0.005 and T.status()["estop"] == 0,
          "outside the stops: the arrow further out does not move Z (%.3f -> %.3f), no emergency stop" % (z0, z1))
    # LEFT, one press with step 1 mm: towards the stops, by its step only. The reply is checked: a press the H4 could
    # not take (503 Busy, its key slot still full) was read as "did not move" on GitHub, 2026-12-19
    code = T.post("/key", code=57)[0]
    end = time.time() + 3
    while time.time() < end and abs(T.status()["z"] - z1) < 0.999:
        time.sleep(0.1)
    time.sleep(0.3)
    z2 = T.status()["z"]
    check(code == 200 and abs((z2 - z1) - 1.0) < 0.02 and T.status()["estop"] == 0,
          "outside the stops: one press towards them moves Z by its step (reply %s, %.3f -> %.3f, the stop is at %.3f), "
          "not straight to the stop" % (code, z1, z2, z0 + 10))
    before = T.status()["z"]
    T.post("/jogstep", axis="z", d=1, f=600)
    time.sleep(0.8)
    T.post("/jogstep", axis="z", d=-1, f=600)
    time.sleep(0.8)
    moved = abs(T.status()["z"] - before)
    check(abs(moved - 1.0) < 0.02 and T.status()["estop"] == 0,
          "outside the stops: of the jog box steps +1 and -1 only the one towards the stops moves Z (%.3f mm)" % moved)
    lathe(zl="", zr="", xl="", xr="")


def stroke_count(rows, a, min_mm=2):
    """Cutting strokes of a turning record: Z in sync with the spindle at a steps per count, at least min_mm long."""
    spm = T.SPM["Z"]
    segs = synced_segments(rows, a, min_ms=100)
    if not segs:
        return []
    dirs = {d: sum(len(x[1]) for x in segs if x[0] == d) for d in (1, -1)}
    cut_dir = max(dirs, key=dirs.get)
    pieces = join_strokes([x for x in segs if x[0] == cut_dir], a)
    return [x for x in pieces if abs(x[1][-1][2] - x[1][0][2]) >= min_mm * spm]


def feed_pct_checks():
    """Firmware 1.67: the feed % while turning runs (/lathe do=feed pct=): Z follows the spindle at that share of the
    feed from then on, and the operation's own feed (lathe.pitch) is back after a STOP. Refused while OFF, in the thread
    mode and out of 10 ... 200."""
    spm = T.SPM["Z"]
    a = 0.2 * spm / COUNTS
    c1, _ = lathe(do="feed", pct=50)
    check(c1 == 409, "feed %% while the H4 is OFF: refused (%d)" % c1)
    setup(mode=4, pitch=0.2, passes=1, starts=1, zl=0, zr=-12, xl=0, xr=-0.5)
    T.ctl("/spindle", rpm=300)                      # 1 mm/s along Z
    time.sleep(0.5)
    since = T.sim()["ms"]
    lathe(do="start")
    end = time.time() + 20                          # first it goes to the start: wait for the first pass
    while T.status()["lathe"]["op"] < 1 and time.time() < end:
        time.sleep(0.1)
    time.sleep(3.5)
    c2, t2 = lathe(do="feed", pct=300)
    c3, t3 = lathe(do="feed", pct=50)
    fp = T.status()["lathe"].get("fp")
    time.sleep(3.5)
    T.post("/cmd", **{"do": "stop"})
    end = time.time() + 5
    while T.status()["on"] and time.time() < end:
        time.sleep(0.1)
    time.sleep(0.5)
    rows = trace(since)
    T.ctl("/spindle", rpm=0)
    full = sum(len(x[1]) for x in synced_segments(rows, a, min_ms=300))
    half = sum(len(x[1]) for x in synced_segments(rows, a / 2, min_ms=300))
    st = T.status()["lathe"]
    check(c2 == 400 and c3 == 200 and fp == 50, "feed %%: 300 refused (%d %s), 50 taken (%d %s), /status fp %s" % (c2, t2, c3, t3, fp))
    check(full >= 1000 and half >= 1000, "feed %%: Z followed the spindle at 0.2 mm/turn for %d ms, then at 0.1 for %d ms" % (full, half))
    check(abs(st["pitch"] - 0.2) < 1e-6 and st.get("fp") == 100,
          "feed %%: after STOP the operation's feed is back (pitch %.4f, fp %s)" % (st["pitch"], st.get("fp")))
    setup(mode=7, pitch=1.5, passes=2, starts=1, zl=0, zr=-6, xl=0, xr=-1)
    c4, _ = lathe(do="feed", pct=50)
    check(c4 == 409, "feed %% in the thread mode (OFF): refused (%d)" % c4)


def from_pass_checks():
    """Firmware 1.67: /lathe from=n - the next START first moves to the start, then cuts from pass n (here the last of
    3): one cutting stroke, at the depth of the last pass of a whole run."""
    spm = T.SPM["Z"]
    a = 0.2 * spm / COUNTS
    xs = {}
    for frm in (1, 3):
        setup(mode=4, pitch=0.2, passes=3, starts=1, zl=0, zr=-4, xl=0, xr=-1, **({"from": frm}))
        T.ctl("/spindle", rpm=300)
        time.sleep(0.5)
        since = T.sim()["ms"]
        lathe(do="start")
        s = run_until_off(120)
        rows = trace(since)
        T.ctl("/spindle", rpm=0)
        cuts = stroke_count(rows, a)
        xs[frm] = [x[1][len(x[1]) // 2][3] for x in cuts]
        print("      (from pass %d: X steps over the record %d ... %d, strokes at X %s)" % (frm, min(r[3] for r in rows), max(r[3] for r in rows), xs[frm]))
        check(not s["on"] and s["lathe"]["done"] and len(cuts) == (3 if frm == 1 else 1),
              "turning 3 passes from pass %d: %d cutting strokes, done" % (frm, len(cuts)))
        check(s["lathe"].get("from") == 1, "from pass %d: the next start begins at pass 1 again (from %s)" % (frm, s["lathe"].get("from")))
    check(len(xs.get(1, [])) == 3 and len(set(xs[1])) == 3, "turning 3 passes: each pass deeper (X %s steps)" % xs.get(1))
    if xs.get(1) and xs.get(3):
        check(abs(xs[3][0] - xs[1][-1]) <= 2, "from pass 3: cut at the last pass's depth (X %d, a whole run's last %d steps)" % (xs[3][0], xs[1][-1]))


def spindle_dir_checks():
    """Firmware 1.67: /status lathe.sg (the spindle's count, never wrapped: ~600 counts in 0.5 s at 120 rpm) goes up with the spindle forward and down backwards - the
    app tells from it that the spindle turns the wrong way. With the spindle backwards turning waits: Z does not cut."""
    T.ctl("/spindle", rpm=120)
    time.sleep(0.3)
    g1 = T.status()["lathe"].get("sg")
    time.sleep(0.5)
    g2 = T.status()["lathe"].get("sg")
    T.ctl("/spindle", rpm=-120)
    time.sleep(0.3)
    g3 = T.status()["lathe"].get("sg")
    time.sleep(0.5)
    g4 = T.status()["lathe"].get("sg")
    T.ctl("/spindle", rpm=0)
    check(None not in (g1, g2, g3, g4) and g2 - g1 > 300 and g3 - g4 > 300, "/status lathe.sg: forward %s -> %s, backwards %s -> %s" % (g1, g2, g3, g4))
    spm = T.SPM["Z"]
    setup(mode=4, pitch=0.2, passes=1, starts=1, zl=0, zr=-4, xl=0, xr=-0.5)
    T.ctl("/spindle", rpm=-120)
    time.sleep(0.3)
    lathe(do="start")
    time.sleep(2.5)
    z1 = T.status()["z"]
    time.sleep(2)
    s = T.status()
    T.post("/cmd", **{"do": "stop"})
    T.ctl("/spindle", rpm=0)
    check(s["on"] and abs(s["z"] - z1) < 0.01, "turning with the spindle backwards: ON but Z waits (%.3f -> %.3f)" % (z1, s["z"]))
    end = time.time() + 5
    while T.status()["on"] and time.time() < end:
        time.sleep(0.1)


def thread_phase(pitch, passes=2, rpm=100):
    """Runs a thread (1 start, the values set before) and returns its strokes: (direction, Z offset b of the line
    motor = direction * a * spindle + b, in Z motor steps), a = Z motor steps per encoder count."""
    spm = T.SPM["Z"]
    a = pitch * spm / COUNTS
    T.ctl("/spindle", rpm=rpm)
    time.sleep(0.5)
    since = T.sim()["ms"]
    lathe(do="start")
    run_until_off(180)
    rows = trace(since)
    T.ctl("/spindle", rpm=0)
    time.sleep(0.5)
    segs = synced_segments(rows, a, min_ms=100)
    if not segs:
        return []
    dirs = {d: sum(len(x[1]) for x in segs if x[0] == d) for d in (1, -1)}
    cut_dir = max(dirs, key=dirs.get)
    cuts = [x for x in join_strokes([x for x in segs if x[0] == cut_dir], a) if abs(x[1][-1][2] - x[1][0][2]) >= 2 * spm]
    return [(x[0], offset(x, a)[0]) for x in cuts]


def catch_thread_checks():
    """Firmware 1.67: catching a thread (/lathe do=catch, H4 OFF in the thread mode, spindle standing): the H4 keeps
    the phase P = spindle count - Z place in counts (/status lathe.cat, -1: none) and the next passes start on that
    groove. Checked: (1) P follows the chuck - turned by n counts with Z standing, P is n more; (2) a thread with P
    lies a * P motor steps (mod one turn of the thread) from the same thread without a catch; (3) cleared: back on it.
    Refused with the spindle turning."""
    spm = T.SPM["Z"]
    pitch = 1.5
    a = pitch * spm / COUNTS
    turn = a * COUNTS
    miss = lambda p, q: min((p - q) % turn, (q - p) % turn)
    setup(mode=7, pitch=pitch, passes=2, starts=1, zl=0, zr=-6, xl=0, xr=-1)
    lathe(do="catch", clear=1)
    pa = thread_phase(pitch)
    T.ctl("/spindle", rpm=60)
    time.sleep(0.3)
    c1, _ = lathe(do="catch")
    T.ctl("/spindle", rpm=0)
    time.sleep(0.6)
    c2, t2 = lathe(do="catch")
    p1, n1 = T.status()["lathe"].get("cat"), T.sim()["spindleCounts"]
    T.ctl("/spindle", rpm=20)                       # a part of a turn by hand, Z standing
    time.sleep(0.7)
    T.ctl("/spindle", rpm=0)
    time.sleep(0.6)
    lathe(do="catch")
    p2, n2 = T.status()["lathe"].get("cat"), T.sim()["spindleCounts"]
    check(c1 == 409 and c2 == 200 and p1 is not None and p1 >= 0,
          "catch: refused with the spindle turning (%d), taken standing (%d %s), /status cat %s" % (c1, c2, t2, p1))
    turned = (n2 - n1) % COUNTS
    check(p2 is not None and p1 is not None and turned > 20 and ((p2 - p1) - (n2 - n1)) % COUNTS == 0,
          "catch: the chuck turned %d counts with Z standing, the phase %s -> %s" % (n2 - n1, p1, p2))
    pb = thread_phase(pitch)
    lathe(do="catch", clear=1)
    cat0 = T.status()["lathe"].get("cat")
    pc = thread_phase(pitch)
    if pa and pb and pc and p2 is not None:
        sgn = pa[0][0]
        want = pa[0][1] - sgn * a * p2
        worst_b = max(miss(b, want) for _, b in pb)
        worst_c = max(miss(b, pa[0][1]) for _, b in pc)
        check(worst_b <= 6, "caught thread: every stroke %.1f motor steps (largest) from the uncaught thread's line - a x P "
              "(one turn %.0f steps)" % (worst_b, turn))
        check(cat0 == -1 and worst_c <= 6, "catch cleared (cat %s): back on the uncaught thread's groove (largest miss %.1f steps)"
              % (cat0, worst_c))
    else:
        check(False, "catch: strokes found %d %d %d" % (len(pa), len(pb), len(pc)))


def async_dir_checks():
    """Firmware 1.66 (as the original H5, 36a5933, found 2026-12-18): Constant feed after a jog with the H4 OFF. The
    jog leaves the direction pin of Z as it set it and the feed's step timer only counts by the feed's sign: before
    1.66 a jog the other way and then ON drove the motor the wrong way while the H4 counted the right way. Measured
    from the pins: the motor must go where the H4 says Z went, after a jog either way."""
    spm, sz, bl = T.SPM["Z"], T.SIGN["Z"], T.BACKLASH["Z"] / T.SPM["Z"]
    for d in (2, -2):
        setup(mode=2, pitch=1, zl="", zr="", xl="", xr="")   # 1 mm/s, no stops
        T.post("/jogstep", axis="z", d=d, f=600)
        end = time.time() + 5
        while T.status().get("jog") and time.time() < end:
            time.sleep(0.1)
        time.sleep(0.3)
        z0, m0 = T.status()["z"], T.sim()["motors"]["Z"]
        lathe(do="start")
        time.sleep(2)
        T.post("/cmd", **{"do": "stop"})
        end = time.time() + 5
        while T.status()["on"] and time.time() < end:
            time.sleep(0.1)
        time.sleep(0.3)
        z1, m1 = T.status()["z"], T.sim()["motors"]["Z"]
        dz, dm = z1 - z0, sz * (m1 - m0) / spm
        check(abs(dz) > 1.0 and dz * dm > 0 and abs(dm - dz) <= bl + 0.05,
              "constant feed after a jog of %+d mm with the H4 OFF: the motor went %.3f mm where the H4 counts %.3f mm"
              % (d, dm, dz))
    lathe(mode=0, pitch=0)


def jog_queue_checks():
    """Firmware 1.62 (Marios's H4, 2026-12-16: "Z goes on slowly by itself and does not answer"): a jog box step asked
    while the last one still runs is refused ("Busy") instead of being added to it, and /status says a jog runs."""
    lathe(mode=0, pitch=0, zl="", zr="", xl="", xr="")
    time.sleep(0.3)
    z0 = T.status()["z"]
    c1, _ = T.post("/jogstep", axis="z", d=5, f=300)      # 5 mm at 5 mm/s: about a second
    c2, t2 = T.post("/jogstep", axis="z", d=5, f=300)     # at once again: refused, not queued
    busy = T.status().get("jog")
    end = time.time() + 5
    while T.status().get("jog") and time.time() < end:
        time.sleep(0.1)
    time.sleep(0.3)
    moved = abs(T.status()["z"] - z0)
    check(c1 == 200 and c2 == 409 and "Busy" in t2 and busy == 1 and abs(moved - 5.0) < 0.02,
          "jog box: a second step while the first runs is refused (%d %s), /status jog %s, Z moved %.3f mm (5, not 10)"
          % (c2, t2, busy, moved))
    check(T.status().get("jog") == 0, "jog box: /status jog 0 again when the step has ended")


def stops_after_restart_checks():
    """Firmware 1.61 (Marios: no parameters at a start until Home): lathe stops are gone after a restart."""
    lathe(zl=5, zr=-5, xl=2, xr=-2)
    time.sleep(1.5)                        # the stops saved (saveIfChanged), as before 1.61 they came back
    code = set_config()
    l = T.status()["lathe"]
    check(code == 200 and l["zl"] is None and l["zr"] is None and l["xl"] is None and l["xr"] is None,
          "after a restart no lathe stops are left (%s %s %s %s)" % (l["zl"], l["zr"], l["xl"], l["xr"]))


def hold_key(code, secs):
    """An arrow key held as the app does (hold=1 every 150 ms), then let go; Z and X (work mm) before and after."""
    s0 = T.status()
    end = time.time() + secs
    while time.time() < end:
        T.post("/key", code=code, hold=1)
        time.sleep(0.15)
    T.post("/key", code=code, hold=0)
    time.sleep(0.8)
    s1 = T.status()
    return s0["z"], s1["z"], s0["x"], s1["x"]


def lcd_step():
    """The H4's step size as its screen shows it ("step 0.1"), or None (waits up to 3 s for the screen)."""
    import re
    end = time.time() + 3
    while True:
        m = re.search(r"(?:step )?([0-9]*\.?[0-9]+)#", T.sim()["lcd"][0])  # "step 0.1#", or "SYN 1#" when SYN is shown
        if m or time.time() > end:
            return float(m.group(1)) if m else None
        time.sleep(0.2)


def lathe_jog_checks():
    """Firmware 1.55: an arrow held in a lathe mode (H4 OFF) runs smoothly as in GCODE - 60 / 20 / 5 % of the axis's
    manual speed for the steps 1 / 0.1 / 0.01 mm (before: step, 80 ms pause, step: 0.1 and 0.01 mm crawled at 0.6
    and 0.1 mm/s). Stops left by an operation stop the arrows; cleared (as the app's Clear stops) they do not."""
    lathe(mode=0, pitch=0, zl="", zr="", xl="", xr="")
    # an operation before may have left Z on a stop: clearing it there leaves Z waiting for the spindle (SYN, the
    # original H4) - a turn of the chuck ends it
    T.ctl("/spindle", rpm=60)
    time.sleep(1.3)
    T.ctl("/spindle", rpm=0)
    time.sleep(0.5)
    v = {}
    for _ in range(3):
        st = lcd_step()
        z0, z1, _, _ = hold_key(57, 2.0)
        v[st] = abs(z1 - z0) / 2.0
        T.post("/key", code=24)  # STEP: the next step size
        time.sleep(0.4)
    ok = 1.0 in v and 0.1 in v and 0.01 in v
    if ok:
        full = v[1.0] / 0.6
        ok = abs(v[0.1] - 0.2 * full) <= 0.25 * 0.2 * full and abs(v[0.01] - 0.05 * full) <= 0.3 * 0.05 * full
    keys = sorted((k for k in v if k is not None), reverse=True)
    check(ok, "a held arrow in a lathe mode runs smoothly: %s mm/s for the steps %s (60 / 20 / 5 %%)%s"
          % (" / ".join("%.2f" % v[k] for k in keys), " / ".join(str(k) for k in keys),
             "" if ok else " - the H4 screen: %s" % T.sim()["lcd"]))
    for _ in range(6):
        if lcd_step() == 1.0:
            break
        T.post("/key", code=24)
        time.sleep(0.3)
    # stops left by a turning set up as the app does (Z 0 ... -8, X 0 ... -1 from here)
    z_here, x_here = T.status()["z"], T.status()["x"]
    setup(mode=4, pitch=0.2, passes=1, starts=1, zl=z_here, zr=z_here - 8, xl=x_here, xr=x_here - 1)
    setup(mode=0)
    l = T.status()["lathe"]
    _, z1, _, _ = hold_key(37, 1.5)
    stopped = abs(z1 - (z_here - 8)) < 0.01
    check(l["zr"] is not None and l["xr"] is not None and stopped,
          "stops of an operation stay after it (zr %s xr %s): the arrow stops at Z %.3f" % (l["zr"], l["xr"], z1))
    # firmware 1.56: the app's jog box in a lathe mode - a step (G-code's direction and speed) and a held jog
    code, _ = T.post("/lathe", zl="", zr="", xl="", xr="")
    l = T.status()["lathe"]
    # firmware 1.57: a stop cleared under Z in the gearbox mode (pitch set) no longer holds Z for the spindle (SYN)
    syn = T.status().get("syn")
    check(syn == 0, "stop cleared under Z with a pitch set: no SYN (%s), Z free at once" % syn)
    _, z2, _, _ = hold_key(37, 1.0)
    check(code == 200 and l["zr"] is None and l["xl"] is None and abs(z2 - z1) > 5,
          "Clear stops: none left, the arrow goes on past them (Z %.3f -> %.3f)" % (z1, z2))
    m0 = T.sim()["motors"]["Z"]
    code_s, _ = T.post("/jogstep", axis="z", d=-1, f=400)
    time.sleep(1.2)
    moved = T.sim()["motors"]["Z"] - m0
    check(code_s == 200 and abs(abs(moved) - T.SPM["Z"]) <= 1, "jog box step Z-1 in a lathe mode: the Z motor moved %d steps (%d per mm)"
          % (moved, T.SPM["Z"]))
    code_c, text_c = T.post("/jogstep", axis="c", d=1, f=400)
    check(code_c == 409 and "not connected" in text_c, "jog box step on C in a lathe mode, C not connected: refused (%s)" % text_c)
    z0 = T.status()["z"]
    end = time.time() + 2.0
    while time.time() < end:                  # held as the app's Cont button / the gamepad: 300 mm/min
        T.post("/jog", x=0, z=300, c=0)
        time.sleep(0.1)
    T.post("/jog", x=0, z=0, c=0)
    time.sleep(0.6)
    st = T.status()
    v = abs(st["z"] - z0) / 2.0
    check(abs(v - 5.0) <= 0.8 and st["mode"] == 0, "jog box held at 300 mm/min in a lathe mode: %.2f mm/s (5), still mode %d" % (v, st["mode"]))
    # firmware 1.58: Z and X at once (the gamepad's two sticks), as in GCODE mode - before, only the larger one moved
    s0 = T.status()
    end = time.time() + 1.5
    while time.time() < end:
        T.post("/jog", x=-200, z=300, c=0)
        time.sleep(0.1)
    T.post("/jog", x=0, z=0, c=0)
    time.sleep(0.6)
    s1 = T.status()
    dz, dx = abs(s1["z"] - s0["z"]), abs(s1["x"] - s0["x"])
    check(dz > 5 and dx > 3, "jog Z and X together in a lathe mode: Z %.2f mm and X %.2f mm in 1.5 s (both move)" % (dz, dx))


def jog_hold(z, secs, x=0):
    """The app's held jog (Cont, the gamepad) as the app sends it: the same speeds every 100 ms."""
    end = time.time() + secs
    while time.time() < end:
        T.post("/jog", x=x, z=z, c=0)
        time.sleep(0.1)


def z_motor_mm():
    return T.sim()["motors"]["Z"] / T.SPM["Z"]


def jog_run(z, c, secs):
    """The gamepad held at Z mm/min and C deg/min for secs (a request every 100 ms, as the app), then let go (0 three
    times, as the app). Returns the per-ms record from just before the first request, and the ms of the first 0."""
    T.post("/jog", x=0, z=0, c=0)
    time.sleep(1.0)
    since = T.sim()["ms"]
    end = time.time() + secs
    replies = []
    while time.time() < end:
        code, text = T.post("/jog", x=0, z=z, c=c)
        if code != 200 and len(replies) < 2:
            replies.append("%d %s" % (code, text.strip()[:60]))
        st = T.status()  # as the app: /status all the time (GCODE mode's link watch pauses without it)
        if not hasattr(jog_run, "seen") or len(jog_run.seen) < 3:
            jog_run.seen = getattr(jog_run, "seen", []) + ["%s on%s jog%s '%s'" % (st.get("state"), st.get("on"), st.get("jog"), st.get("text", "")[:40])]
        time.sleep(0.1)
    let_go = T.sim()["ms"]
    jog_run.replies = replies
    for _ in range(3):
        T.post("/jog", x=0, z=0, c=0)
        time.sleep(0.1)
    time.sleep(1.5)
    return trace(since), let_go


def jog_profile(rows, let_go, col):
    """From a jog_run record and a motor column (2 Z, 4 A1): ms to the first step, steps up to the let go, steps after
    it, and the number of 50 ms windows without a step while held at full speed (between 0.5 s and the let go)."""
    m0 = rows[0][col]
    first = next((r[0] - rows[0][0] for r in rows if r[col] != m0), None)
    at = next((r[col] for r in rows if r[0] >= let_go), rows[-1][col])
    held = [r for r in rows if rows[0][0] + 500 <= r[0] < let_go]
    gaps = 0
    for k in range(0, len(held) - 50, 50):
        if held[k][col] == held[k + 50][col]:
            gaps += 1
    return first, at - m0, rows[-1][col] - at, gaps


def lathe_jog_stops_checks():
    """Firmware 1.73 (Marios's H4, 2026-12-21: with 1.72 the lathe jog ran on at full speed after the let go, and
    neither speeds 0 nor STOP stopped it). The cause was a race on the real H4: when the braking ended between the jog
    and cncService, cncService resumed the jog's hold as a paused program's, back to the old speeds. /gap widens that
    window in the sim, so it happens nearly every time. With the window wide: every let go stops Z and C, and STOP
    stops a jog whose stick is still held (and the held stick does not start it again)."""
    T.ctl("/spindle", rpm=0)
    lathe(mode=0, pitch=0, zl="", zr="", xl="", xr="")
    T.ctl("/gap", us=3000)
    try:
        for k, sign in enumerate((1, -1, 1)):
            rows, go = jog_run(600 * sign, 3600 * sign, 1.0)
            tail = [r for r in rows if r[0] >= rows[-1][0] - 800]  # the last 0.8 s (from 0.7 s after the let go)
            zrun = tail[-1][2] - tail[0][2] if tail else None
            crun = tail[-1][4] - tail[0][4] if tail else None
            st = T.status()
            check(zrun == 0 and crun == 0 and st["jog"] == 0,
                  "lathe jog stops after the let go, braking ends in the gap (run %d): Z %s, C %s steps in the last 0.8 s, jog %s"
                  % (k + 1, zrun, crun, st["jog"]))
        # STOP with the stick still held
        T.post("/jog", x=0, z=0, c=0)
        time.sleep(1.0)
        since = T.sim()["ms"]
        end = time.time() + 2.5
        stopped_at = None
        refused = []
        while time.time() < end:
            code, text = T.post("/jog", x=0, z=-600, c=-3600)
            if code != 200 and len(refused) < 1:
                refused.append("%d %s" % (code, text.strip()[:50]))
            if stopped_at is None and time.time() > end - 2.0:
                T.post("/cmd", **{"do": "stop"})
                stopped_at = T.sim()["ms"]
            T.status()
            time.sleep(0.1)
        rows = trace(since)
        tail = [r for r in rows if r[0] >= stopped_at + 1000]
        zrun = tail[-1][2] - tail[0][2] if tail else None
        crun = tail[-1][4] - tail[0][4] if tail else None
        check(zrun == 0 and crun == 0,
              "STOP stops the lathe jog with the stick held: Z %s, C %s steps from 1 s after STOP" % (zrun, crun))
        check(len(refused) == 1, "the held stick is refused after STOP (%s)" % refused)
        for _ in range(3):
            T.post("/jog", x=0, z=0, c=0)
            time.sleep(0.1)
        time.sleep(0.5)
        st = T.status()
        check(st["jog"] == 0 and not st["on"] and st["mode"] == 0,
              "after STOP: no jog (%s), H4 OFF, still mode %s" % (st["jog"], st["mode"]))
        code, _ = T.post("/jog", x=0, z=300, c=0)
        T.post("/jog", x=0, z=0, c=0)
        check(code == 200, "after the stick is let go the jog is taken again (%d)" % code)
        time.sleep(1.5)
    finally:
        T.ctl("/gap", us=0)


def lathe_jog_like_gcode_checks():
    """Firmware 1.72 (Marios's H4, 2026-12-20: the gamepad's jog in a lathe mode "must behave exactly as the GCODE
    jog"): with the H4 OFF in a lathe mode the app's jog is GCODE mode's jog (the step generator's jog per axis). The
    same gamepad (Z 600 mm/min and C 60 deg/s together for 1.5 s, then let go) in a lathe mode and in GCODE mode: C moves
    on without pauses (1.70: pieces of 150 ms with a stop between them), Z and C start as soon, go as far and brake in
    the same distance in both modes, and the lathe mode stays as it was."""
    cfg = {i["k"]: i["v"] for i in __import__("json").loads(T.http(T.B + "/config")[1])["items"]}
    spd = float(cfg["aSteps"]) * 10000.0 / float(cfg["aScrew"])   # C steps per degree
    T.ctl("/spindle", rpm=0)
    T.ctl("/spindle", cfollow=0)
    lathe(mode=0, pitch=0, zl="", zr="", xl="", xr="")
    time.sleep(0.5)
    rows_l, go_l = jog_run(600, 3600, 1.5)
    st = T.status()
    zl, cl = jog_profile(rows_l, go_l, 2), jog_profile(rows_l, go_l, 4)
    check(not st["on"] and st["mode"] == 0 and st["jog"] == 0 and not st.get("gcodeMode"),
          "lathe jog like GCODE: afterwards H4 OFF, still mode %s, no jog running (%s)" % (st["mode"], st["jog"]))
    check(cl[3] == 0 and zl[3] == 0, "lathe jog: Z and C move without pauses while held (50 ms windows without a step: Z %d, C %d)" % (zl[3], cl[3]))
    # the same in GCODE mode
    T.post("/cmd", **{"do": "gcode"})
    end = time.time() + 3
    while not T.status().get("gcodeMode") and time.time() < end:
        time.sleep(0.1)
    T.mdi("$X")
    # the firmware's default pauses GCODE mode while the spindle stands (gcPause): the spindle turns for this run
    T.ctl("/spindle", rpm=200)
    time.sleep(0.5)
    jog_run.seen = []
    rows_g, go_g = jog_run(600, 3600, 1.5)
    refused = jog_run.replies
    print("GCODE jog, the H4 while held: %s; last events: %s" % (jog_run.seen, T.http(T.B + "/events")[1].strip().splitlines()[-4:]))
    T.wait_idle(10)
    T.ctl("/spindle", rpm=0)
    check(not refused, "GCODE mode's jog taken (refusals: %s)" % refused)
    zg, cg = jog_profile(rows_g, go_g, 2), jog_profile(rows_g, go_g, 4)
    held_l, held_g = go_l - rows_l[0][0], go_g - rows_g[0][0]
    for name, l, g, spu in (("Z", zl, zg, T.SPM["Z"]), ("C", cl, cg, spd)):
        unit = "mm" if name == "Z" else "deg"
        # the run lengths differ a little (the PC's timing): compare the travel per second held
        rl, rg = abs(l[1]) / spu / (held_l / 1000.0), abs(g[1]) / spu / (held_g / 1000.0)
        check(l[0] is not None and g[0] is not None and l[0] <= g[0] + 60,
              "%s starts as soon in a lathe mode as in GCODE mode: %s ms / %s ms after the first request" % (name, l[0], g[0]))
        check(abs(rl - rg) <= 0.1 * rg and (l[1] > 0) == (g[1] > 0),
              "%s goes as far in a lathe mode as in GCODE mode: %.2f / %.2f %s per second held, the same way" % (name, rl, rg, unit))
        bl, bg = abs(l[2]) / spu, abs(g[2]) / spu
        check(abs(bl - bg) <= max(0.15 * bg, 0.1 if name == "Z" else 1.0),
              "%s brakes the same after the let go: %.3f %s in a lathe mode, %.3f %s in GCODE mode" % (name, bl, unit, bg, unit))
    code, text = T.http(T.B + "/lathe", "POST", b"mode=0", "application/x-www-form-urlencoded")
    time.sleep(0.5)
    check(T.status().get("gcodeMode") == 0, "back to a lathe mode (%d)" % code)
    # ON refused while the lathe jog runs, the jog stops when the H4 turns ON elsewhere: not tested (the keypad)


def lathe_speed_jog_checks():
    """Firmware 1.70 (Marios's H4, 2026-12-20: "in the lathe the gamepad is bad, the axes do not answer right, and when
    I let go of the buttons and L1 it goes on moving"): with the H4 OFF the app's held jog in a lathe mode is a speed
    per axis, as in GCODE mode, no longer an arrow key held for the app. It follows the speed, stops within 50 ms of
    motion when the app sends 0 (before: one more piece of the H4's step, 1 mm, at 60 % of the maximum speed), stops by
    itself 0.3 s after the last request, and turns back at once."""
    T.post("/jog", x=0, z=0, c=0)
    time.sleep(0.5)
    # follows the speed: 120 mm/min, then 600 mm/min (measured after 0.4 s, once it has accelerated)
    for f, want in ((120, 2.0), (-600, 10.0)):
        jog_hold(f, 0.4)
        m0, t0 = z_motor_mm(), time.time()
        jog_hold(f, 1.0)
        v = abs(z_motor_mm() - m0) / (time.time() - t0)
        T.post("/jog", x=0, z=0, c=0)
        time.sleep(0.5)
        check(abs(v - want) <= 0.15 * want, "lathe held jog at %d mm/min: %.2f mm/s (%.1f)" % (f, v, want))
    # let go at 600 mm/min (10 mm/s): no more than the 50 ms queued, braked
    jog_hold(600, 1.0)
    T.post("/jog", x=0, z=0, c=0)
    m1 = z_motor_mm()
    time.sleep(0.6)
    m2 = z_motor_mm()
    time.sleep(0.4)
    m3 = z_motor_mm()
    # 1.72: GCODE mode's jog brakes from what it has prepared ahead; lathe_jog_like_gcode_checks compares it with GCODE mode
    check(abs(m2 - m1) <= 2.0 and m3 == m2,
          "lathe held jog at 10 mm/s let go: Z went on %.3f mm after the stop (at most 2.0), then stood (%.3f)" % (abs(m2 - m1), m3 - m2))
    # the app falls silent while moving (WiFi lost): stops by itself 0.3 s after the last request
    m0 = z_motor_mm()
    T.post("/jog", x=0, z=300, c=0)
    time.sleep(1.0)
    m1 = z_motor_mm()
    time.sleep(0.5)
    m2 = z_motor_mm()
    check(0 < abs(m1 - m0) <= 2.5 and m2 == m1,
          "lathe held jog, one request at 5 mm/s and then nothing: Z moved %.2f mm (at most 2.5) and stood (%.3f)"
          % (abs(m1 - m0), m2 - m1))
    # turned back at once: 0.6 s each way, about back where it started
    m0 = z_motor_mm()
    jog_hold(300, 0.8)
    mid = z_motor_mm()
    jog_hold(-300, 0.8)
    T.post("/jog", x=0, z=0, c=0)
    time.sleep(0.5)
    m2 = z_motor_mm()
    check(abs(mid - m0) > 2 and abs(m2 - m0) < 1.0,
          "lathe held jog turned back: out %.2f mm, back to %.2f mm from the start" % (mid - m0, m2 - m0))
    st = T.status()
    check(not st["on"] and st["mode"] == 0 and st["jog"] == 0,
          "after the lathe held jogs: H4 OFF, still mode %s, no jog running (%s)" % (st["mode"], st["jog"]))


def set_config(**vals):
    """Saves the machine settings as the app does (all of them, some changed); the H4 restarts."""
    import json, urllib.parse
    items = json.loads(T.http(T.B + "/config")[1])["items"]
    q = "&".join("%s=%s" % (i["k"], urllib.parse.quote(str(vals.get(i["k"], i["v"])))) for i in items)
    code, _ = T.http(T.B + "/config", "POST", q.encode(), "application/x-www-form-urlencoded")
    T.wait_back()
    return code


def chuck_turned(rpm, secs):
    """The chuck angle the app reads after "0 here" and turning the spindle forward (the simulated encoder)."""
    T.ctl("/spindle", rpm=0)
    time.sleep(0.3)
    T.post("/cmd", **{"do": "chuckzero"})
    T.ctl("/spindle", rpm=rpm)
    time.sleep(secs)
    T.ctl("/spindle", rpm=0)
    time.sleep(0.4)
    return T.status()["chuck"]


def encoder_reverse_checks():
    """Firmware 1.58 (Marios: his encoder counts the other way - a quarter turn forward read 270 deg): the setting
    "Encoder counts the other way" makes the H4 count as if its A and B wires were swapped, for everything."""
    a_fwd = chuck_turned(10, 1.5)
    code = set_config(encRev=1)
    a_rev = chuck_turned(10, 1.5)
    check(code == 200 and 60 < a_fwd < 120 and 240 < a_rev < 300,
          "encoder reversed by the setting: the same quarter turn reads %.1f deg (before %.1f deg)" % (a_rev, a_fwd))
    code = set_config(encRev=0)
    a_back = chuck_turned(10, 1.5)
    check(code == 200 and 60 < a_back < 120, "setting off again: %.1f deg" % a_back)


def bad_value_checks():
    """The Lathe screen's numbers are checked whole (1.42): "abc", "nan", "inf", "1e40" are refused with 400 and change
    nothing (before, "abc" set a stop at 0 and "nan" / "1e40" an absurd pitch that passed the range check)."""
    lathe(mode=0, pitch=1.25, zl="", zr="", xl="", xr="")
    before = T.status()["lathe"]
    refused = []
    for args in ({"pitch": "nan"}, {"pitch": "inf"}, {"pitch": "1e40"}, {"pitch": "abc"}, {"zl": "abc"}, {"zr": "1e30"},
                 {"xl": "nan"}, {"cone": "inf"}, {"pitch": "1.5", "xr": "x"}):
        code, text = lathe(**args)
        refused.append(code == 400)
    code_goto, _ = T.post("/lathe", **{"do": "goto", "axis": "z", "v": "abc"})
    code_dia, _ = T.post("/lathe", **{"do": "dia", "d": "nan"})
    after = T.status()["lathe"]
    same = all(after[k] == before[k] for k in ("pitch", "zl", "zr", "xl", "xr", "cone"))
    check(all(refused) and code_goto == 400 and code_dia == 400 and same,
          "bad numbers refused (%s, goto %d, dia %d), nothing changed (pitch %s, stops %s %s %s %s)"
          % (refused, code_goto, code_dia, after["pitch"], after["zl"], after["zr"], after["xl"], after["xr"]))
    code, _ = lathe(pitch="1.5", zl="0", zr="-6.5")
    for _ in range(20):                    # the H4's loop() applies new stops a moment later (as from its keys)
        after = T.status()["lathe"]
        if after["zl"] is not None and after["zr"] is not None:
            break
        time.sleep(0.05)
    check(code == 200 and abs(after["pitch"] - 1.5) < 1e-6 and after["zl"] == 0 and abs(after["zr"] + 6.5) < 1e-3,
          "good numbers still taken: pitch %s, zl %s, zr %s" % (after["pitch"], after["zl"], after["zr"]))
    lathe(zl="", zr="", xl="", xr="")   # the checks below set their own stops
    for _ in range(20):
        l = T.status()["lathe"]
        if l["zl"] is None and l["zr"] is None:
            break
        time.sleep(0.05)


def chuck_checks():
    """The app's chuck tile: the speed while the app watches (also with the H4's own tacho display off), and the angle
    from the 0 its button sets, measured against the encoder counts the simulation turned."""
    T.ctl("/spindle", rpm=120)
    rpm = 0
    for _ in range(12):                    # polled as the app does
        time.sleep(0.35)
        rpm = T.status()["rpm"]
    check(abs(rpm - 120) <= 3, "the chuck at 120 rpm: the app reads %d rpm (H4 OFF, in a lathe mode)" % rpm)
    T.ctl("/spindle", rpm=0)
    time.sleep(0.3)
    code, text = T.post("/cmd", **{"do": "chuckzero"})
    a0 = T.status()["chuck"]
    check(code == 200 and (a0 < 0.31 or a0 > 359.69), "0 button: the chuck angle reads %.1f deg" % a0)
    c0 = T.sim()["spindleCounts"]
    T.ctl("/spindle", rpm=10)              # about a quarter turn
    time.sleep(1.5)
    T.ctl("/spindle", rpm=0)
    time.sleep(0.3)
    turned = (T.sim()["spindleCounts"] - c0) * 360.0 / COUNTS
    a1 = T.status()["chuck"]
    check(abs(a1 - turned % 360) <= 0.31, "the chuck turned %.1f deg by the encoder: the app reads %.1f deg" % (turned, a1))


def thread_case(pitch, starts, passes, rpm=100):
    spm_z = T.SPM["Z"]
    lead_steps_per_count = pitch * starts * spm_z / COUNTS  # the lead: the tool advances pitch x starts per turn
    setup(mode=7, pitch=pitch, passes=passes, starts=starts, zl=0, zr=-6, xl=0, xr=-1)
    T.ctl("/spindle", rpm=rpm)
    time.sleep(0.5)
    since = T.sim()["ms"]
    lathe(do="start")
    s = run_until_off(180)
    rows = trace(since)
    T.ctl("/spindle", rpm=0)
    name = "thread %.1f mm, %d start%s, %d passes" % (pitch, starts, "s" if starts > 1 else "", passes)
    check(not s["on"] and s["lathe"]["done"], name + ": done, the H4 switched itself off")
    segs = synced_segments(rows, lead_steps_per_count, min_ms=100)
    # the cutting direction: the one with the most time in sync (moves to the start and returns can pass through the
    # cutting speed for a moment, in either direction)
    dirs = {d: sum(len(x[1]) for x in segs if x[0] == d) for d in (1, -1)}
    cut_dir = max(dirs, key=dirs.get)
    pieces = join_strokes([x for x in segs if x[0] == cut_dir], lead_steps_per_count)
    # a cutting stroke runs at least 2 mm along Z in sync (here ~6 mm); a move to the start that passes through the
    # cutting speed for a moment does not (reported, not hidden)
    long_enough = lambda x: abs(x[1][-1][2] - x[1][0][2]) >= 2 * spm_z
    cuts = [x for x in pieces if long_enough(x)]
    short = [round(abs(x[1][-1][2] - x[1][0][2]) / spm_z, 2) for x in pieces if not long_enough(x)]
    if short:
        print("      (%s: left out, shorter than 2 mm in sync: %s mm)" % (name, short))
    turn = lead_steps_per_count * COUNTS                  # Z steps of one spindle turn along the thread
    offs = [offset(x, lead_steps_per_count) for x in cuts]
    phases = [o[0] % turn for o in offs]
    check(len(cuts) >= passes * starts,
          name + ": %d cutting strokes found in sync with the spindle (at least %d)" % (len(cuts), passes * starts))
    if not offs:
        return
    # (the record is taken every ms: at 100 rpm the spindle turns ~2 counts between two samples, about one Z step)
    check(max(o[1] for o in offs) <= 12, name + ": each stroke on one line to %.1f steps (5 ... 95 %%)" % max(o[1] for o in offs))
    # each start's grooves: the phases (Z offset modulo one turn) fall on 'starts' places 1/starts of a turn apart
    step = turn / starts
    base = phases[0]
    dev = [min(abs(((p - base) % step)), step - abs(((p - base) % step))) for p in phases]
    groups = sorted(set(round(((p - base) % turn) / step) % starts for p in phases))
    check(max(dev) <= 6, name + ": every stroke in a groove: phases %s (one turn %d steps), largest miss %.1f steps"
          % ([round(p, 1) for p in phases], turn, max(dev)))
    check(len(groups) == starts, name + ": %d start%s cut (groups %s)" % (starts, "s" if starts > 1 else "", groups))
    xs = [x[1][len(x[1]) // 2][3] for x in cuts]
    check(len(xs) >= 2 and abs(xs[-1] - xs[0]) > 0, name + ": the depth changes between the passes (X %s steps)" % xs)


if __name__ == "__main__":
    sys.exit(main())
