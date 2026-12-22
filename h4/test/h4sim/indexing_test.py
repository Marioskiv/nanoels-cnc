#!/usr/bin/env python3
"""indexing_test.py - the Indexing screen's programs (app 1.97) on the whole firmware on a PC (test/h4sim).
The programs are made by the app's own page (lathe/indexing.js --emit), uploaded and started as the app does, with
the chuck standing. The motors are recorded every millisecond from the STEP / DIR pins:
  - with "pause the program when the spindle stops" on (the firmware's default) the program waits and nothing moves:
    the reason the app refuses to start then;
  - with it off: each program runs to its end and the tool and C end exactly where they started;
  - the cuts are at the angles asked (C counted in motor steps), C turns only with the tool clear of the part;
  - the depth reached is the depth asked, the keyway strokes as many as asked;
  - the router programs stop at their M0 (nothing moves) until Resume.
Usage: python3 indexing_test.py [BUILD_DIR] [PORT]      (exit 1 on a failure; needs node)
Part of the NanoEls H4 CNC fork: https://github.com/Marioskiv/nanoels-cnc
Copyright (c) 2026 Marioskiv
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
import math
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

BUILD = sys.argv[1] if len(sys.argv) > 1 else os.path.join(tempfile.gettempdir(), "h4sim-ix")
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 18980
T.PORT, T.B, T.C = PORT, "http://127.0.0.1:%d" % PORT, "http://127.0.0.1:%d" % (PORT + 1)
PAGE = os.path.normpath(os.path.join(HERE, "..", "..", "..", "android", "app", "src", "main", "assets", "h4", "index.html"))
checks = failures = 0


def check(ok, what):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
    print(("ok  : " if ok else "FAIL: ") + what, flush=True)


def trace(since):
    return [list(map(int, line.split())) for line in T.http(T.C + "/trace?from=%d" % since)[1].splitlines()]


def config():
    return {i["k"]: i["v"] for i in json.loads(T.http(T.B + "/config")[1])["items"]}


def set_config(**vals):
    """Saves the machine settings as the app does (all of them, some changed); the H4 restarts."""
    import urllib.parse
    items = json.loads(T.http(T.B + "/config")[1])["items"]
    q = "&".join("%s=%s" % (i["k"], urllib.parse.quote(str(vals.get(i["k"], i["v"])))) for i in items)
    code, _ = T.http(T.B + "/config", "POST", q.encode(), "application/x-www-form-urlencoded")
    T.wait_back()
    return code


def to_gcode():
    T.post("/cmd", **{"do": "gcode"})
    end = time.time() + 3
    while not T.status().get("gcodeMode") and time.time() < end:
        time.sleep(0.1)


def mdi_wait(line):
    T.mdi(line)
    return T.wait_idle(30)


def calibrate():
    """Motor steps per G-code unit and their sign, for X, Z (mm) and C (degrees): two equal moves the same way (the
    second one has no backlash to take up)."""
    k = {}
    for ax, col, d in (("X", "X", 1.0), ("Z", "Z", 1.0), ("C", "A1", 10.0)):
        mdi_wait("G8 G91 G0 %s%g" % (ax, d))
        a = T.sim()["motors"][col]
        mdi_wait("G8 G91 G0 %s%g" % (ax, d))
        b = T.sim()["motors"][col]
        k[ax] = (b - a) / d
        mdi_wait("G8 G91 G0 %s%g" % (ax, -2 * d))
    mdi_wait("G90")
    return k


def run_program(name, text, m0):
    """Uploads and starts as the app does; Resume at the M0 (after checking that nothing moves there). Returns the
    record, the motors at the start and the status at the start and the end."""
    s0 = T.status()
    m_start = T.sim()["motors"]
    since = T.sim()["ms"]
    code, msg = T.upload(name, text)
    check(code == 200, "%s: uploaded (%d %s)" % (name, code, msg.strip()[:60]))
    code, msg = T.post("/cmd", **{"do": "start", "name": name})
    check(code == 200, "%s: started (%d %s)" % (name, code, msg.strip()[:60]))
    end = time.time() + 240
    held = False
    time.sleep(0.5)
    while time.time() < end:
        s = T.status()
        if s["state"] == "Paused" and m0 and not held:  # M0 / M1 / M6 wait (wifi.ino)
            a = T.sim()["motors"]
            time.sleep(0.4)
            T.status()  # as the app: the link watch stays fed
            time.sleep(0.4)
            b = T.sim()["motors"]
            check(a == b, "%s: at the M0 (turn the router on) nothing moves: %s / %s" % (name, a, b))
            held = True
            T.post("/cmd", **{"do": "resume"})
        elif s["state"] == "Idle" and not s.get("running"):
            break
        time.sleep(0.25)
    s1 = T.wait_idle(10)
    if m0:
        check(held, "%s: the program stopped at its M0 (router on) and went on after Resume" % name)
    return trace(since), m_start, s0, s1


def analyse(name, info, rows, m0, s0, s1, k, bl):
    v, op, sg = info["v"], info["op"], info["sg"]
    face, inner = v["where"] == "face", op == "slot" and int(v["side"]) == 1
    xin = sg["out"] if inner else -sg["out"]
    x0, z0, c0 = m0["X"], m0["Z"], m0["A1"]
    # G-code units from the motor steps (backlash makes them up to bl off)
    pts = [((r[3] - x0) / k["X"], (r[2] - z0) / k["Z"], (r[4] - c0) / k["C"]) for r in rows]
    tolx, tolz, tolc = bl["X"] + 1.5 / abs(k["X"]), bl["Z"] + 1.5 / abs(k["Z"]), 1.5 / abs(k["C"])
    plunge = (lambda p: p[1] * sg["chuck"]) if face else (lambda p: p[0] * xin)
    iz = lambda p: p[1] * sg["chuck"]
    tolp = tolz if face else tolx
    check(all(abs(s1[a] - s0[a]) < 1e-4 for a in ("x", "z", "c")),
          "%s: ends where it started: X %.4f / %.4f, Z %.4f / %.4f, C %.4f / %.4f" % (name, s0["x"], s1["x"], s0["z"], s1["z"], s0["c"], s1["c"]))
    start_in = float(v["gap"]) if op in ("holes", "rslot") else 0.0
    want_d = {"slot": float(v["dep"]), "marks": float(v["md"]), "holes": float(v["hd"]), "rslot": float(v["rdep"])}[op]
    deepest = max(plunge(p) for p in pts) - start_in
    check(abs(deepest - want_d) <= tolp, "%s: %.4f mm into the material (motors), asked %.4f" % (name, deepest, want_d))
    # C turns only with the tool clear: in front of the face (keyway), lifted (marks) or at its start (router)
    clear_lim = {"slot": None, "marks": -float(v["ret"]), "holes": 0.0, "rslot": 0.0}[op]
    worst = -1e9
    for a, b in zip(pts, pts[1:]):
        if abs(b[2] - a[2]) > 1e-9:
            worst = max(worst, iz(a) if op == "slot" else plunge(a) - (clear_lim or 0.0))
    check(worst <= (tolz if op == "slot" else tolp), "%s: C turns only with the tool clear (worst %.4f mm past it)" % (name, worst))
    # the angles of the cuts: C where the tool is more than half the depth in
    angles = []
    for p in pts:
        if plunge(p) - start_in > want_d / 2:
            a = round(p[2], 2)
            if not angles or abs(angles[-1] - a) > 0.05:
                angles.append(a)
    angles = sorted(set(round(a, 1) for a in angles))
    n, pitch = int(v["n"]), 360.0 / int(v["n"])
    mm = n if v["m"] in ("", None) else int(v["m"])
    offs = [0.0]
    if op == "slot" and float(v["wid"]) > float(v["tw"]) > 0:
        span = (float(v["wid"]) - float(v["tw"])) / (math.pi * float(v["dia"])) * 360
        kk = math.ceil((float(v["wid"]) - float(v["tw"])) / (0.8 * float(v["tw"])))
        offs = [-span / 2 + span * j / kk for j in range(kk + 1)]
    want = sorted(set(round(float(v["a0"]) + i * pitch + o, 1) for i in range(mm) for o in offs))
    check(len(angles) == len(want) and all(abs(a - b) <= 0.1 + tolc for a, b in zip(angles, want)),
          "%s: cuts at C %s, asked %s" % (name, angles, want))
    if op == "slot":
        # strokes: Z goes past half the stroke towards the chuck and back (one there and back = one stroke)
        strokes, out = 0, True
        for p in pts:
            if out and iz(p) > float(v["len"]) / 2:
                strokes, out = strokes + 1, False
            elif iz(p) < float(v["len"]) / 4:
                out = True
        check(strokes == info["strokes"], "%s: %d strokes counted from the motors, the program has %d" % (name, strokes, info["strokes"]))


def main():
    r = subprocess.run([sys.executable, os.path.join(HERE, "build.py"), BUILD], capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout + r.stderr)
        print("h4sim: build failed")
        return 1
    ixdir = os.path.join(BUILD, "ix")
    shutil.rmtree(ixdir, ignore_errors=True)
    r = subprocess.run(["node", os.path.join(HERE, "..", "lathe", "indexing.js"), PAGE, "--emit", ixdir], capture_output=True, text=True)
    print(r.stdout.strip().splitlines()[-1] if r.stdout.strip() else r.stderr)
    if r.returncode != 0:
        print("the page's indexing programs fail their own checks")
        return 1
    samples = json.load(open(os.path.join(ixdir, "samples.json")))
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
        run_checks(ixdir, samples)
    finally:
        os.killpg(proc.pid, signal.SIGTERM)
        proc.wait()
    print("h4sim indexing: %d checks, %d failures" % (checks, failures))
    return 1 if failures else 0


def run_checks(ixdir, samples):
    cfg = config()
    T.ctl("/spindle", rpm=0)
    # C on; no backlash here, so that the motors are the tool's positions (run_tests.sh runs these programs with
    # backlash in cnc_sim)
    if not (int(cfg["aAct"]) and int(cfg["aRot"])) or int(cfg["xBl"]) or int(cfg["zBl"]):
        set_config(aAct=1, aRot=1, xBl=0, zBl=0)
        cfg = config()
    T.BACKLASH = {"X": 0, "Z": 0}
    check(T.status().get("cActive") == 1, "C (A1, rotary) on")
    pre = "rev_" if int(cfg["xGcRev"]) else ""
    to_gcode()
    T.mdi("$X")
    # the firmware's default: a standing spindle pauses the program - nothing moves (why the app refuses to start)
    if int(cfg["gcPause"]):
        mdi_wait("G90 G0 X10 Z-10 C0")
        m_a = T.sim()["motors"]
        T.upload("ix_wait.ngc", open(os.path.join(ixdir, pre + "slot_out.ngc")).read())
        T.post("/cmd", **{"do": "start", "name": "ix_wait.ngc"})
        for _ in range(8):  # as the app: /status every 0.25 s (the link watch stays fed)
            time.sleep(0.25)
            s = T.status()
        m_b = T.sim()["motors"]
        check(m_a == m_b and s["state"] == "Hold" and "connection" not in s.get("text", ""), "pause on spindle stop on: the program waits (%s, '%s'), the motors stand: %s / %s"
              % (s["state"], s.get("text", ""), m_a, m_b))
        T.post("/cmd", **{"do": "stop"})
        T.wait_idle(10)
        set_config(gcPause=0)
        cfg = config()
        to_gcode()
        T.mdi("$X")
    check(int(cfg["gcPause"]) == 0, "pause on spindle stop off (as the app asks for indexing)")
    k = calibrate()
    check(abs(k["X"]) > 0 and abs(k["Z"]) > 0 and abs(k["C"]) > 0, "steps per unit: X %.1f / mm, Z %.1f / mm, C %.2f / degree" % (k["X"], k["Z"], k["C"]))
    bl = {"X": T.BACKLASH["X"] / abs(k["X"]), "Z": T.BACKLASH["Z"] / abs(k["Z"])}
    for name in ("slot_out", "slot_bore_wide", "marks_per", "marks_face", "holes_face", "holes_per", "rslot"):
        info = samples[pre + name]
        mdi_wait("G90 G0 X10 Z-10 C0")
        text = open(os.path.join(ixdir, pre + name + ".ngc")).read()
        router = info["v"]["head"] == "router"
        rows, m0, s0, s1 = run_program("ix_" + name + ".ngc", text, router)
        check(len(rows) > 100, "%s: %d ms recorded" % (name, len(rows)))
        analyse(name, info, rows, m0, s0, s1, k, bl)
    chuck_follow_checks(k)


def chuck_follow_checks(k):
    """Firmware 1.71 (cwatch.ino, work plan C8 step 1): the chuck's encoder against C's steps, shown in /status "cw".
    The chuck turned by C through its belt (/spindle?cfollow): C's moves are followed, no event. The chuck stands while
    C moves (a stall, a belt off): an event, written to the lasting log. Reset counts from zero."""
    spt = round(abs(k["C"]) * 360)
    T.ctl("/spindle", rpm=0)
    T.ctl("/spindle", cfollow=spt)
    mdi_wait("G90 G0 C0")
    T.post("/cmd", **{"do": "cwreset"})
    time.sleep(0.3)
    for line in ("G91 G0 C360", "G0 C-90", "G1 C45 F3600", "G0 C-315", "G90"):
        mdi_wait(line)
    time.sleep(0.3)
    cw = T.status().get("cw", {})
    check(cw.get("on") == 1 and cw.get("ev") == 0 and abs(cw.get("d", 99)) <= cw.get("tol", 0) and cw.get("w", 99) < cw.get("tol", 0),
          "chuck follows C (belt): C 360 / -90 / 45 / -315 deg, no event, difference %s (largest %s, allowed %s)"
          % (cw.get("d"), cw.get("w"), cw.get("tol")))
    # a new C zero is not a turn (firmware 1.76; on the owner's H4 the app's ZERO gave "did not follow C by 7190.2 deg"),
    # and C is still followed after it
    mdi_wait("G0 C100")
    mdi_wait("G10 L20 P0 C0")
    time.sleep(0.5)
    s = T.status()
    cw = s.get("cw", {})
    check(cw.get("ev") == 0 and abs(s.get("c", 99)) < 0.02, "C zeroed at 100 deg: C shows %s, %s events (last %s deg)" % (s.get("c"), cw.get("ev"), cw.get("last")))
    mdi_wait("G0 C-60")
    mdi_wait("G10 L2 P1 C25")
    mdi_wait("G0 C0")
    time.sleep(0.5)
    cw = T.status().get("cw", {})
    check(cw.get("ev") == 0 and abs(cw.get("d", 99)) <= cw.get("tol", 0), "C still followed after new zeros: %s events, difference %s" % (cw.get("ev"), cw.get("d")))
    # the chuck stands while C moves: an event, in the lasting log
    T.ctl("/spindle", cfollow=0)
    T.ctl("/spindle", rpm=0)
    mdi_wait("G91 G0 C30")
    mdi_wait("G90")
    time.sleep(1.5)
    cw = T.status().get("cw", {})
    ev = T.http(T.B + "/events")[1]
    check(cw.get("ev", 0) >= 1 and "did not follow C" in ev,
          "chuck stands while C turns 30 deg: %s event(s), last %s deg, in the lasting log %s" % (cw.get("ev"), cw.get("last"), "did not follow C" in ev))
    T.post("/cmd", **{"do": "cwreset"})
    time.sleep(0.3)
    cw = T.status().get("cw", {})
    check(cw.get("ev") == 0 and cw.get("w") == 0, "chuck watch reset: %s events, largest %s" % (cw.get("ev"), cw.get("w")))
    # not watched in a lathe mode (the spindle motor turns the chuck there, C stands)
    T.http(T.B + "/lathe?mode=0", "POST", b"")
    time.sleep(0.5)
    s = T.status()
    check(s.get("cw", {}).get("on") == 0 and not s.get("gcodeMode"),
          "chuck watch off in a lathe mode (%s, gcodeMode %s)" % (s.get("cw"), s.get("gcodeMode")))


if __name__ == "__main__":
    sys.exit(main())
