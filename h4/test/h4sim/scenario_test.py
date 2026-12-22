#!/usr/bin/env python3
"""scenario_test.py - the whole H4 firmware on a PC (test/h4sim), used through its web API as the app uses it.

Builds the firmware for the PC (build.py), starts it with empty settings (run.sh) and checks, in real time:
  - it starts: /status answers with the firmware's version, the LCD shows the H4's screen;
  - MDI moves: the motors, counted from the STEP / DIR pins, end exactly where the firmware says the tool is, with
    the steps per mm, direction and backlash of the firmware's own defaults (read from h4.ino);
  - a program uploaded as the app uploads it (/upload) runs to its end (/cmd?do=start) and the tool ends at its
    last point; Pause stops the motors on the path, Resume ends the program exactly;
  - the app's connection lost during a program pauses it (3 s), Resume goes on; lost while the spindle had already
    paused it: the message says so (it said "Spindle stopped" and starting the spindle did nothing - found here);
  - STOP in the middle of a move: the firmware's position is the motors' position.
Usage: python3 scenario_test.py [BUILD_DIR] [PORT]      (exit 1 on a failure)
Part of the NanoEls H4 CNC fork: https://github.com/Marioskiv/nanoels-cnc
Copyright (c) 2026 Marioskiv
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
H4INO = os.path.normpath(os.path.join(HERE, "..", "..", "h4.ino"))
BUILD = sys.argv[1] if len(sys.argv) > 1 else os.path.join(tempfile.gettempdir(), "h4sim-test")
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 18180
B = "http://127.0.0.1:%d" % PORT
C = "http://127.0.0.1:%d" % (PORT + 1)
checks = failures = 0


def check(ok, what):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
    print(("ok  : " if ok else "FAIL: ") + what, flush=True)


def http(url, method="GET", data=None, ctype=None, timeout=10):
    req = urllib.request.Request(url, data=data, method=method)
    if ctype:
        req.add_header("Content-Type", ctype)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, r.read().decode("utf-8", "replace")
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode("utf-8", "replace")


def status():
    return json.loads(http(B + "/status")[1])


def sim():
    return json.loads(http(C + "/state")[1])


def post(path, **args):
    return http(B + path + ("?" + urllib.parse.urlencode(args) if args else ""), "POST", b"")


def ctl(path, **args):
    return http(C + path + "?" + urllib.parse.urlencode(args), "POST", b"")


def mdi(line):
    return post("/mdi", line=line)


def wait_idle(timeout=30, poll=0.3):
    """As the app: asks for /status every 0.3 s until the machine is idle again (also keeps the link watch fed)."""
    end = time.time() + timeout
    time.sleep(0.5)
    quiet = 0
    while time.time() < end:
        s = status()
        # idle, not ON and nothing running (the firmware refuses uploads until then), twice in a row
        quiet = quiet + 1 if s["state"] == "Idle" and not s["on"] and not s.get("running") else 0
        if quiet >= 2:
            return s
        time.sleep(poll)
    return status()


def upload(name, text):
    boundary = "----h4simboundary"
    body = ("--%s\r\nContent-Disposition: form-data; name=\"file\"; filename=\"%s\"\r\nContent-Type: text/plain\r\n\r\n%s\r\n"
            "--%s--\r\n" % (boundary, name, text, boundary)).encode()
    end = time.time() + 2
    while True:  # just after a move the firmware still sees an axis settling for a few tens of ms: it refuses then
        code, text = http(B + "/upload", "POST", body, "multipart/form-data; boundary=" + boundary)
        if code == 200 or "ON or moving" not in text or time.time() > end:
            return code, text
        time.sleep(0.1)


def default(name):
    m = re.search(r"^\s*(?:long|int|bool|float)\s+%s\s*=\s*([^;]+);" % name, open(H4INO).read(), re.M)
    v = m.group(1).strip()
    return v == "true" if v in ("true", "false") else float(eval(v))


# the firmware's own defaults: steps per mm, direction, backlash (h4.ino)
SPM = {"X": default("MOTOR_STEPS_X") / (default("SCREW_X_DU") / 10000.0),
       "Z": default("MOTOR_STEPS_Z") / (default("SCREW_Z_DU") / 10000.0)}
SIGN = {"X": -1 if default("INVERT_X") else 1, "Z": -1 if default("INVERT_Z") else 1}
BACKLASH = {"X": round(default("BACKLASH_DU_X") / 10000.0 * SPM["X"]), "Z": round(default("BACKLASH_DU_Z") / 10000.0 * SPM["Z"])}


def motor_expected(axis, mm, last_negative):
    """The motor's step count with the tool at mm: after a move toward minus the backlash has been taken up."""
    return SIGN[axis] * (round(mm * SPM[axis]) - (BACKLASH[axis] if last_negative else 0))


def main():
    # build and start
    r = subprocess.run([sys.executable, os.path.join(HERE, "build.py"), BUILD], capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout + r.stderr)
        print("h4sim: build failed")
        return 1
    if os.path.isdir(os.path.join(BUILD, "data")):
        shutil.rmtree(os.path.join(BUILD, "data"))
    proc = subprocess.Popen(["sh", os.path.join(HERE, "run.sh"), BUILD, str(PORT)], start_new_session=True,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        for _ in range(100):
            try:
                status()
                break
            except Exception:
                time.sleep(0.1)
        run_checks()
    finally:
        os.killpg(proc.pid, signal.SIGTERM)
        proc.wait()
    print("h4sim scenario: %d checks, %d failures" % (checks, failures))
    return 1 if failures else 0


def run_checks():
    fw = re.search(r'#define FW_VERSION "([^"]+)"', open(H4INO).read()).group(1)
    s = status()
    check(s["fw"] == fw and s["state"] == "Idle", "starts: /status answers, firmware %s, Idle" % s["fw"])
    check(any(line.strip() for line in sim()["lcd"]), "the LCD shows the H4's screen: %s" % sim()["lcd"][0].strip())

    # a program runs on without the app (firmware 1.77); the tests below want the pause: 3 s, as until 1.76
    link = [i for i in json.loads(http(B + "/config")[1])["items"] if i["k"] == "cncLink"][0]["v"]
    code, text = post("/config", cncLink="3")
    st = wait_back()
    check(link == 0 and code == 200 and st is not None, "a lost connection does not pause a program unless set (cncLink %s); set to 3 s: %s" % (link, text.strip()[:60]))

    lathe_mode_checks()

    # MDI moves with the spindle turning (the default pauses G-code while it stands)
    ctl("/spindle", rpm=500)
    check(mdi("$X")[0] == 200, "MDI $X (moves before Home All)")
    mdi("G0 X10 Z-5")
    s = wait_idle()
    m = sim()["motors"]
    check(abs(s["x"] - 10) < 1e-3 and abs(s["z"] + 5) < 1e-3, "G0 X10 Z-5: the firmware reports X %.4f Z %.4f" % (s["x"], s["z"]))
    check(m["X"] == motor_expected("X", 10, False) and m["Z"] == motor_expected("Z", -5, True),
          "the motors (from the STEP/DIR pins): X %d Z %d steps, expected %d %d (Z took up its backlash)"
          % (m["X"], m["Z"], motor_expected("X", 10, False), motor_expected("Z", -5, True)))
    mdi("G0 X0 Z0")
    s = wait_idle()
    m = sim()["motors"]
    check(m["X"] == motor_expected("X", 0, True) and m["Z"] == motor_expected("Z", 0, False),
          "back to X0 Z0: motors X %d Z %d, expected %d %d (X took up its backlash)"
          % (m["X"], m["Z"], motor_expected("X", 0, True), motor_expected("Z", 0, False)))

    # a program uploaded and started as the app does
    prog = "G21 G90\nG0 X5 Z0\nG1 Z-2 F600\nG1 X0\nG1 Z0\nG0 X3\nM2\n"
    code, text = upload("square.ngc", prog)
    check(code == 200, "upload square.ngc (%d %s)" % (code, text.strip()[:60]))
    code, text = post("/cmd", **{"do": "start", "name": "square.ngc"})
    check(code == 200, "start square.ngc (%d %s)" % (code, text.strip()[:60]))
    s = wait_idle(60)
    m = sim()["motors"]
    check(abs(s["x"] - 3) < 1e-3 and abs(s["z"]) < 1e-3 and m["X"] == motor_expected("X", 3, False) and m["Z"] == motor_expected("Z", 0, False),
          "the program ran to its end: tool X %.4f Z %.4f, motors X %d Z %d" % (s["x"], s["z"], m["X"], m["Z"]))

    # Pause on the path, Resume to the exact end
    upload("slow.ngc", "G21 G90\nG1 X8 F120\nM2\n")
    post("/cmd", **{"do": "start", "name": "slow.ngc"})
    time.sleep(1.0)
    post("/cmd", **{"do": "pause"})
    time.sleep(0.8)
    a = sim()["motors"]["X"]
    st = status()
    time.sleep(1.0)
    b = sim()["motors"]["X"]
    check(st["state"] == "Hold" and a == b and a != motor_expected("X", 3, False),
          "Pause: state %s, X motor stands at %d (moved, then stood still for 1 s)" % (st["state"], a))
    post("/cmd", **{"do": "resume"})
    s = wait_idle(30)
    check(abs(s["x"] - 8) < 1e-3 and sim()["motors"]["X"] == motor_expected("X", 8, False),
          "Resume: the program ends exactly at X 8 (motor %d)" % sim()["motors"]["X"])

    # the app's connection lost during a program: pause after 3 s, Resume goes on
    upload("away.ngc", "G21 G90\nG1 X2 F60\nM2\n")
    post("/cmd", **{"do": "start", "name": "away.ngc"})
    time.sleep(0.5)
    status()
    time.sleep(4.5)     # the app does not ask for 4.5 s
    st = status()
    check(st["state"] == "Hold" and "connection was lost" in st["text"],
          "the app away for 4.5 s: paused, \"%s\"" % st["text"][:60])
    post("/cmd", **{"do": "resume"})
    s = wait_idle(30)
    check(abs(s["x"] - 2) < 1e-3, "Resume with the app back: the program ends at X %.4f" % s["x"])

    # lost while the spindle had already paused the program: the message says why it will not go on by itself
    ctl("/spindle", rpm=0)
    mdi("G0 X6")
    time.sleep(0.5)
    st = status()
    check(st["state"] == "Hold" and "Spindle stopped" in st["text"], "spindle stopped: the program waits (%s)" % st["text"])
    time.sleep(4.5)
    ctl("/spindle", rpm=500)
    time.sleep(1.5)
    st = status()
    check(st["state"] == "Hold" and "connection was lost" in st["text"],
          "then the app was away and the spindle started: still paused, and the message says why (\"%s\")" % st["text"][:60])
    post("/cmd", **{"do": "resume"})
    s = wait_idle(30)
    check(abs(s["x"] - 6) < 1e-3, "Resume: the move ends at X %.4f" % s["x"])

    # the other order: Resume while the spindle is still stopped - the message goes back to the spindle, and the
    # program goes on when the spindle turns
    ctl("/spindle", rpm=0)
    mdi("G0 X2")
    time.sleep(0.5)
    time.sleep(4.5)
    st = status()
    check(st["state"] == "Hold" and "connection was lost" in st["text"], "spindle stopped, then the app away: \"%s\"" % st["text"][:60])
    post("/cmd", **{"do": "resume"})
    time.sleep(1)
    st = status()
    check(st["state"] == "Hold" and st["text"] == "Spindle stopped",
          "Resume with the spindle still stopped: waits for the spindle, \"%s\"" % st["text"][:60])
    ctl("/spindle", rpm=500)
    s = wait_idle(30)
    check(abs(s["x"] - 2) < 1e-3, "the spindle turns: the move ends at X %.4f" % s["x"])
    mdi("G0 X6")        # back where the STOP check below starts (6 mm at 2 mm/s: 3 s, STOP comes after 1.2 s)
    wait_idle(30)

    # STOP in the middle of a move: the firmware's position is where the motors are
    mdi("G1 X0 F120")
    time.sleep(1.2)
    post("/cmd", **{"do": "stop"})
    s = wait_idle(10)
    m = sim()["motors"]
    expected = motor_expected("X", s["x"], True)
    check(0.1 < s["x"] < 5.9 and abs(m["X"] - expected) <= 1,
          "STOP during a move: the tool stopped at X %.4f, the motor at %d steps (expected %d)" % (s["x"], m["X"], expected))

    # the check before the start says where the program will wait and its first note (1.40): a tool change and a G43 H
    upload("tools.ngc", "G21 G90\nT1 M6\nG43 H1\nG1 X1 F600\nM2\n")
    post("/cmd", **{"do": "start", "name": "tools.ngc"})
    time.sleep(1)
    st = status()
    check("It will wait for you 1 time, first at line 2: tool change: put in tool T1" in st["bench"] and
          "Note, line 3: G43 H" in st["bench"], "START: the check says the wait and the note: \"%s\"" % st["bench"])
    check(st["state"] == "Paused" and "put in tool T1" in st["text"], "the program waits at the tool change (%s): \"%s\"" % (st["state"], st["text"]))
    post("/cmd", **{"do": "resume"})
    s = wait_idle(30)
    check(abs(s["x"] - 1) < 1e-3, "Resume: the program ends at X %.4f" % s["x"])

    axes_checks()
    held_key_checks()
    jog_reverse_checks()
    ws_checks()
    config_checks()
    lathe_jog_checks()
    lathe_zero_checks()
    connection_checks()
    homing_checks()


def homing_checks():
    # firmware 1.60: Home All's moves are planned by taskGcode and stepped by the step interrupt (as a program's), which
    # stops them at the switch; loop() no longer makes their steps. Switches on A21 / A22 (normally open: low when
    # pressed) 10 mm from where the axes stand, in the search direction; the author's speeds (X -6 / 0.5 / 10, Z 8 / -2.5)
    items = json.loads(http(B + "/config")[1])["items"]
    vals = {i["k"]: i["v"] for i in items}
    vals.update({"p2Use": False, "hxUse": True, "hxNc": False, "hxSearch": -6, "hxLatch": 0.5, "hxFinal": 10,
                 "hxOff": -17.322, "hxHome": 0, "lxUse": True, "lxMin": -15.322, "lxMax": 115.678,
                 "hzUse": True, "hzNc": False, "hzSearch": 8, "hzLatch": -2.5, "hzFinal": 10, "hzOff": 10, "hzHome": 0,
                 "lzUse": True, "lzMin": -590, "lzMax": 7, "alUse": False})
    q = "&".join("%s=%s" % (k, (1 if v else 0) if isinstance(v, bool) else v) for k, v in vals.items())
    code, text = http(B + "/config", "POST", q.encode(), "application/x-www-form-urlencoded")
    check(code == 200, "home switches set in the machine settings (%d %s)" % (code, text.strip()[:80]))
    st = wait_back()
    post("/cmd", **{"do": "gcode"})
    ctl("/spindle", rpm=500)  # (the restart stopped the simulated spindle; G-code waits for it)
    time.sleep(0.5)
    m = sim()["motors"]
    dx = int(SIGN["X"] * -10 * SPM["X"])
    dz = int(SIGN["Z"] * 10 * SPM["Z"])
    ctl("/switch", pin=12, motor="X", op="le" if dx < 0 else "ge", steps=m["X"] + dx, pressed=0)
    ctl("/switch", pin=13, motor="Z", op="le" if dz < 0 else "ge", steps=m["Z"] + dz, pressed=0)
    time.sleep(0.3)
    d0 = status().get("diag", {})
    code, text = post("/cmd", **{"do": "home"})
    end = time.time() + 60
    time.sleep(0.5)
    st = status()
    while time.time() < end and st.get("homing"):
        time.sleep(0.3)
        st = status()
    d1 = st.get("diag", {})
    ev = http(B + "/events")[1]
    check(code == 200 and st.get("homed", [0, 0])[:2] == [1, 1] and "Home All done" in ev,
          "Home All with the switches: X and Z homed (%d, homed %s, %s)" % (code, st.get("homed"), st.get("status", "")[:60]))
    check(abs(st.get("mx", 99)) < 0.002 and abs(st.get("mz", 99)) < 0.002,
          "and the axes stand at HOME (machine X %s Z %s)" % (st.get("mx"), st.get("mz")))
    check("Home X latch ok" in ev and "Home Z latch ok" in ev, "the latch log lines say ok (%s)" %
          " | ".join(l for l in ev.splitlines() if "latch" in l)[-160:])
    steps = d1.get("steps", 0) - d0.get("steps", 0)
    pulses = d1.get("movePulses", 0) - d0.get("movePulses", 0)
    check(steps > 10 * SPM["X"] and pulses == 0, "its steps came from the step interrupt (%d), none from loop() (%d)" % (steps, pulses))
    # where the switches were found, in machine coordinates: the switch point of X is HOME_OFFSET
    m2 = sim()["motors"]
    sx = (m["X"] + dx - m2["X"]) / (SIGN["X"] * SPM["X"])
    sz = (m["Z"] + dz - m2["Z"]) / (SIGN["Z"] * SPM["Z"])
    tx = BACKLASH["X"] / SPM["X"] + 0.01
    tz = BACKLASH["Z"] / SPM["Z"] + 0.01
    check(abs(sx - (-17.322)) <= tx and abs(sz - 10) <= tz,
          "the switch points: X %.4f (HOME_OFFSET -17.322 +- %.3f), Z %.4f (10 +- %.3f)" % (sx, tx, sz, tz))
    # a program may start now, and a G0 X5 goes there (the planner was given the axes' positions after homing); first,
    # as the app, until the H4 is idle: for 50 ms after its last step an axis counts as moving and MDI is refused
    wait_idle()
    code, text = mdi("G53 G0 X5")
    wait_idle()
    st = status()
    check(code == 200 and abs(st.get("mx", 99) - 5) < 0.002, "after Home All: G53 G0 X5 -> machine X %s (%d %s, %s)" % (st.get("mx"), code, text.strip()[:80], st.get("status", "")[:60]))
    home_one_checks()


def wait_homed(timeout=60):
    end = time.time() + timeout
    time.sleep(0.4)
    st = status()
    while time.time() < end and st.get("homing"):
        time.sleep(0.2)
        st = status()
    return st


def home_one_checks():
    # firmware 1.74: one axis homed alone, in GCODE and in the lathe modes (after homing_checks: X, Z, C homed, X at 5)
    mdi("G53 G0 Z-3")
    wait_idle()
    m0 = sim()["motors"]
    for _ in range(9):
        post("/cmd", **{"do": "ovr", "code": 146})  # feed override 10 %: homing keeps the speeds of the settings
    time.sleep(0.2)
    fo = status().get("fo")
    t0 = time.time()
    code, text = post("/cmd", **{"do": "home", "axis": "x"})
    st = wait_homed(90)
    took = time.time() - t0
    m1 = sim()["motors"]
    check(code == 200 and st["homed"][:2] == [1, 1] and abs(st.get("mx", 99)) < 0.002 and abs(st.get("mz", 99) + 3) < 0.004 and
          m1["Z"] == m0["Z"], "Home X alone: X at HOME (machine %s), Z not moved (%s), all still homed %s (%d %s)" %
          (st.get("mx"), st.get("mz"), st["homed"], code, text.strip()))
    # 22 mm to the switch at 6 mm/s and 17 mm back at 10: about 8 s with the pauses; at 10 % it would be over 60 s
    check(fo == 10 and took < 25, "with the feed override at %s %% homing keeps its speeds (%.1f s)" % (fo, took))
    post("/cmd", **{"do": "ovr", "code": 144})

    # a lathe mode: refused while the spindle turns; then X alone, the mode and the lathe zero stay; Home All refused
    wait_idle()
    code, text = http(B + "/lathe?mode=4", "POST", b"")
    time.sleep(0.4)
    check(code == 200 and status()["gcodeMode"] == 0, "to a lathe mode (%d %s)" % (code, text.strip()))
    code, text = post("/cmd", **{"do": "home", "axis": "x"})
    check(code == 409 and "spindle" in text, "lathe mode, spindle turning: Home X refused (%d %s)" % (code, text.strip()))
    ctl("/spindle", rpm=0)
    time.sleep(0.5)
    code, text = http(B + "/lathe?do=goto&axis=x&v=%.3f" % (status()["x"] - 4), "POST", b"")
    time.sleep(4)
    s0, m0 = status(), sim()["motors"]
    code2, text2 = post("/cmd", **{"do": "home"})
    check(code == 200 and code2 == 409, "lathe mode: X moved 4 mm (%d), Home All refused as before (%d)" % (code, code2))
    code, text = post("/cmd", **{"do": "home", "axis": "x"})
    time.sleep(0.3)
    # nothing may start or move the origins meanwhile
    c3, t3 = http(B + "/lathe?do=start", "POST", b"")
    c4, t4 = http(B + "/lathe?do=x0", "POST", b"")
    post("/key", code=23)   # a mode key: ignored while homing
    s1 = wait_homed()
    m1 = sim()["motors"]
    moved = (m1["X"] - m0["X"]) / (SIGN["X"] * SPM["X"])
    tol = BACKLASH["X"] / SPM["X"] + 0.003
    check(code == 200 and s1["homed"][0] == 1 and abs(s1.get("mx", 99)) < 0.002 and s1["gcodeMode"] == 0 and s1["mode"] == s0["mode"],
          "lathe mode, Home X: machine X %s, mode kept (%s, %d %s)" % (s1.get("mx"), s1["mode"], code, text.strip()))
    dx = s1["x"] - s0["x"]
    check(m1["Z"] == m0["Z"] and abs(abs(dx) - abs(moved)) <= tol,
          "and the lathe zero stayed on the part: shown X moved %.3f, the motor %.3f mm; Z stood" % (dx, moved))
    check(c3 == 409 and c4 == 409, "START and X0 refused while X is homed (%d %s, %d)" % (c3, t3.strip()[:50], c4))

    # STOP in the middle: it stops, X is not homed, Z still is; then again to the end
    time.sleep(0.5)  # (an axis counts as moving for 50 ms after its last step)
    code, text = post("/cmd", **{"do": "home", "axis": "x"})
    time.sleep(0.8)
    check(code == 200 and status().get("homing") == 1, "Home X again runs (%d %s)" % (code, text.strip()))
    post("/cmd", **{"do": "stop"})
    time.sleep(0.8)
    a = sim()["motors"]["X"]
    st = status()
    time.sleep(0.8)
    b = sim()["motors"]["X"]
    check(a == b and st["homed"][:2] == [0, 1] and not st.get("homing") and st["estop"] == 0,
          "STOP during Home X: stands (%d %d), homed %s" % (a, b, st["homed"]))
    code, text = post("/cmd", **{"do": "home", "axis": "x"})
    st = wait_homed()
    check(code == 200 and st["homed"][:2] == [1, 1] and abs(st.get("mx", 99)) < 0.002, "Home X again: machine X %s, homed %s" % (st.get("mx"), st["homed"]))
    code, text = post("/cmd", **{"do": "home", "axis": "q"})
    check(code == 400, "an unknown axis: refused (%d %s)" % (code, text.strip()))
    # back in GCODE mode the machine X is the same, and G53 X0 does not move it
    for _ in range(20):  # (refused while X still counts as moving, 50 ms after its last step)
        code, text = post("/cmd", **{"do": "gcode"})
        if code == 200:
            break
        time.sleep(0.2)
    check(code == 200, "back to GCODE mode (%d %s)" % (code, text.strip()))
    ctl("/spindle", rpm=500)
    time.sleep(0.6)
    wait_idle()
    m0 = sim()["motors"]
    code, text = mdi("$HZ")
    st = wait_homed()
    check(code == 200 and st["homed"][:2] == [1, 1] and abs(st.get("mz", 99)) < 0.004 and sim()["motors"]["X"] == m0["X"],
          "MDI $HZ: Z at HOME (%s), X not moved (%d %s)" % (st.get("mz"), code, text.strip()))
    zero_after_home_checks()
    comment_checks()
    progress_checks()


def zero_after_home_checks():
    # firmware 1.75: the program's X0 (G54) is put back by homing, as in LinuxCNC. X0 = machine 0 (the chuck centre);
    # then X "loses" 0.5 mm (its switch is found 0.5 mm elsewhere in motor steps), and is homed again
    wait_idle()
    mdi("G53 G0 X0")
    wait_idle()
    mdi("G10 L20 P1 X0")
    wait_idle()
    st = status()
    check(abs(st["x"]) < 0.002 and abs(st["mx"]) < 0.002, "X0 of the program set at machine 0 (X %s, machine %s)" % (st["x"], st["mx"]))
    lost = int(round(0.5 * SPM["X"]))
    m = sim()["motors"]
    toward = -1 if SIGN["X"] * -1 < 0 else 1  # motor direction of X minus, where the switch is
    ctl("/switch", pin=12, motor="X", op="le" if toward < 0 else "ge",
        steps=m["X"] + toward * int(round(17.322 * SPM["X"])) + lost, pressed=0)
    post("/cmd", **{"do": "home", "axis": "x"})
    st = wait_homed()
    ev = http(B + "/events")[1]
    said = [l for l in ev.splitlines() if "G-code zero was" in l]
    moved = abs(sim()["motors"]["X"] - m["X"])
    check(st["homed"][0] == 1 and abs(st["mx"]) < 0.002 and abs(st["x"]) < 0.003 and
          abs(moved - lost) <= BACKLASH["X"] + 60 and  # (the simulated latch sees the switch up to 0.03 mm late)
           bool(said),
          "0.5 mm lost, homed: the program's X %s = machine X %s (motor moved %d, lost %d; %s)" %
          (st["x"], st["mx"], moved, lost, said[-1][-60:] if said else "nothing said"))


def comment_checks():
    # firmware 1.75: a comment without its ')' stops the program with a message; before, its next lines were skipped
    wait_idle()
    upload("open.ngc", "G21 G90\nG0 X1\n(roughing\nG0 X4\n(end)\nM2\n")
    post("/cmd", **{"do": "start", "name": "open.ngc"})
    time.sleep(1.5)
    s = wait_idle()
    check("Not started" in s["bench"] and "line 3" in s["bench"] and "comment not closed" in s["bench"] and abs(s["x"]) < 0.01,
          "a program with an unclosed comment is not started: %s" % s["bench"][:110])
    upload("semi.ngc", "G21 G90 ; tool (6 mm\nG0 X2\nM2\n")
    post("/cmd", **{"do": "start", "name": "semi.ngc"})
    time.sleep(1)
    s = wait_idle()
    check(abs(s["x"] - 2) < 0.002, "a '(' in a ; comment is only text: the program runs to X %s" % s["x"])


def progress_checks():
    # firmware 1.77: the progress is the line that runs, not the line read (up to 64 moves ahead)
    wait_idle()
    n = 80
    text = "G21 G90\n" + "".join("G1 X%d F600\n" % (1 + i % 2) for i in range(n)) + "M2\n"
    upload("prog.ngc", text)
    seen, before = [], None
    for run in (1, 2):
        post("/cmd", **{"do": "start", "name": "prog.ngc"})
        t0, first, worst = time.time(), None, 0.0
        while time.time() - t0 < 6:
            s = status()
            if s["running"] and s["lineNo"] and s["state"] == "Run" and s["progress"] > 0:
                if first is None:
                    first = s["progress"]
                worst = max(worst, abs(s["progress"] - s["lineNo"] / (n + 2.0)))
                seen.append(s["progress"])
            time.sleep(0.1)
        s = status()
        check(s["running"] and first is not None and first < 0.15 and worst < 0.05 and first < s["progress"] < 0.8,
              "progress of run %d follows the motion: first %s, off by at most %.3f, after 6 s %s at line %s of %d" %
              (run, first, worst, s["progress"], s["lineNo"], n + 2))
        if run == 1:
            post("/cmd", **{"do": "stop"})
            s = wait_idle()
            check(0.02 < s["progress"] < 0.8, "stopped: the progress stays where it was (%s)" % s["progress"])
    s = wait_idle(180)
    check(s["progress"] == 1, "at the end of the program: %s" % s["progress"])


def lathe_mode_checks():
    # firmware 1.51: the H4 starts in a lathe mode; nothing of GCODE switches it to GCODE by itself any more, and the
    # app's jog moves it as its own arrow keys do (it stays in its mode)
    s = status()
    check(s.get("gcodeMode") == 0, "starts in a lathe mode (gcodeMode %s)" % s.get("gcodeMode"))
    upload("lm.ngc", "G0 X1\nM2\n")
    refused = []
    for what, (code, text) in [("MDI", http(B + "/mdi", "POST", b"line=G0%20X1", "application/x-www-form-urlencoded")),
                               ("start", post("/cmd", **{"do": "start", "name": "lm.ngc"})),
                               ("Home All", post("/cmd", **{"do": "home"})),
                               ("MDI $H", http(B + "/mdi", "POST", b"line=%24H", "application/x-www-form-urlencoded"))]:
        refused.append("%s %d" % (what, code))
        check(code == 409 and "lathe mode" in text, "in a lathe mode %s is refused, the mode kept: %d %s" % (what, code, text.strip()[:60]))
    check(status().get("gcodeMode") == 0, "still in the lathe mode after those")
    code, text = post("/cmd", **{"do": "gcode"})
    time.sleep(0.3)
    check(code == 200 and status().get("gcodeMode") == 1, "the GCODE button: GCODE mode (%d %s)" % (code, text.strip()))


def lathe_zero_checks():
    # firmware 1.54: the H4 keeps whether the lathe zeros were set (from the app or the keys alike)
    T0 = status()
    check(T0.get("lz") == [0, 0], "lathe zeros at the first start: to be set (lz %s, why %s)" % (T0.get("lz"), T0.get("lzw")))
    http(B + "/lathe", "POST", b"mode=0", "application/x-www-form-urlencoded")
    time.sleep(0.4)
    end = time.time() + 0.6
    while time.time() < end:  # Z away from 0 with the H4's own arrow key, so the zero is not at the start position
        http(B + "/key?code=57&hold=1", "POST", b"")
        time.sleep(0.1)
    http(B + "/key?code=57&hold=0", "POST", b"")
    time.sleep(1.0)
    post("/lathe", **{"do": "z0"})
    http(B + "/key?code=53", "POST", b"")  # the H4's X key: X zero here
    time.sleep(0.5)
    s = status()
    check(s.get("lz") == [1, 1], "Z0 from the app and X0 from the H4 key both count (lz %s)" % s.get("lz"))
    post("/lathe", **{"do": "zinv", "z": "1", "x": "1", "why": "tool"})
    s = status()
    check(s.get("lz") == [0, 0] and s.get("lzw") == 3, "a new tool: both to be set again (lz %s, why %s)" % (s.get("lz"), s.get("lzw")))
    post("/lathe", **{"do": "z0"})
    time.sleep(3.5)  # the H4 saves its zeros a few seconds after a change
    http(B + "/wifi", "POST", b"mode=direct&appw=12345678")  # (a setting that restarts the H4)
    s = wait_back()
    check(s is not None and s.get("lz", [0])[0] == 2 and s.get("lzw") == 1, "after a restart the Z zero kept from before is to be confirmed (lz %s, why %s)" % ((s or {}).get("lz"), (s or {}).get("lzw")))
    post("/lathe", **{"do": "zok"})
    s = status()
    check(s.get("lz", [0])[0] == 1, "confirmed: set (lz %s)" % s.get("lz"))
    post("/cmd", **{"do": "gcode"})
    time.sleep(0.3)


def lathe_jog_checks():
    # the app's jog in a lathe mode (firmware 1.51): the H4's own arrow keys, the mode kept
    wait_idle()
    code, text = http(B + "/lathe", "POST", b"mode=0", "application/x-www-form-urlencoded")
    time.sleep(0.5)
    check(status().get("gcodeMode") == 0, "back to a lathe mode from the Lathe screen (%d %s)" % (code, text.strip()[:40]))
    z0 = sim()["motors"]["Z"]
    end = time.time() + 1.2
    while time.time() < end:
        post("/jog", x="0", z="600", c="0")
        time.sleep(0.1)
    for _ in range(3):
        post("/jog", x="0", z="0", c="0")
        time.sleep(0.1)
    time.sleep(1.0)
    z1 = sim()["motors"]["Z"]
    time.sleep(0.6)
    z2 = sim()["motors"]["Z"]
    s = status()
    check(z1 != z0 and z1 == z2 and s.get("gcodeMode") == 0,
          "the app's jog in a lathe mode moves Z as the H4's arrow key (motor %d -> %d, then stands), the mode kept (gcodeMode %s)"
          % (z0, z1, s.get("gcodeMode")))
    code, text = post("/jog", x="0", z="0", c="600")
    post("/jog", x="0", z="0", c="0")
    # firmware 1.63: C moves in the lathe modes too, when it is connected (here it is not)
    check(code == 409 and "not connected" in text, "C in a lathe mode, C not connected: refused (%d %s)" % (code, text.strip()[:50]))
    post("/cmd", **{"do": "gcode"})
    time.sleep(0.3)


def jog_reverse_checks():
    # the app's jog (gamepad): X one way, then X back with Z together (backlash taken up first). Until firmware 1.46
    # this moved 0.2 mm and stood in "Stopping" for good: a step segment without a whole step waited up to 200 s.
    mdi("G90 G0 X5 Z-5")
    wait_idle()
    def jog(vx, vz, secs=1.8):  # (1.5 mm at 2 mm/s, with room for a start delayed by a busy PC)
        post("/jog", x="0", z="0", c="0")
        time.sleep(0.6)
        s0 = status()
        end = time.time() + secs
        while time.time() < end:
            post("/jog", x=str(vx), z=str(vz), c="0")
            status()
            time.sleep(0.1)
        post("/jog", x="0", z="0", c="0")
        s = wait_idle(10)
        return s["x"] - s0["x"], s["z"] - s0["z"], s["state"]
    for vx, vz in [(-120, 0), (120, 120), (-120, 0), (120, -120)]:
        mx, mz, state = jog(vx, vz)
        ok = state == "Idle" and (vx == 0 or abs(mx) > 1.5) and (vz == 0 or abs(mz) > 1.5)
        check(ok, "jog X %+d Z %+d mm/min after a reversal: moved X %.3f Z %.3f, %s" % (vx, vz, mx, mz, state))


class Ws:
    """A WebSocket client (RFC 6455), as the app's page and gamepad open one to the H4's port 81 (firmware 1.48)."""
    def __init__(self, port, key=b"dGhlIHNhbXBsZSBub25jZQ==", extra=b"", rcvbuf=0):
        import socket
        self.s = socket.socket()
        if rcvbuf:
            self.s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, rcvbuf)
        self.s.settimeout(5)
        self.s.connect(("127.0.0.1", port))
        self.s.sendall(b"GET / HTTP/1.1\r\nHost: h4\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n" +
                       (b"Sec-WebSocket-Key: " + key + b"\r\n" if key else b"") + extra + b"Sec-WebSocket-Version: 13\r\n\r\n")
        self.buf = b""
        self.eof = False
        while b"\r\n\r\n" not in self.buf:
            d = self.s.recv(4096)
            if not d:
                break
            self.buf += d
        head, _, self.buf = self.buf.partition(b"\r\n\r\n")
        self.head = head.decode("latin-1")

    def send(self, text, op=1):
        data = text.encode() if isinstance(text, str) else text
        mask = os.urandom(4)
        n = len(data)
        h = bytes([0x80 | op]) + (bytes([0x80 | n]) if n < 126 else bytes([0x80 | 126, n >> 8, n & 255]))
        self.s.sendall(h + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(data)))

    def recv(self, timeout=2.0):
        """One frame (opcode, payload) or None on timeout / close."""
        self.s.settimeout(timeout)
        def need(n):
            while len(self.buf) < n:
                d = self.s.recv(65536)
                if not d:
                    raise EOFError
                self.buf += d
        try:
            need(2)
            op, n = self.buf[0] & 15, self.buf[1] & 127
            at = 2
            if n == 126:
                need(4)
                n, at = (self.buf[2] << 8) | self.buf[3], 4
            elif n == 127:
                need(10)
                n, at = int.from_bytes(self.buf[2:10], "big"), 10
            need(at + n)
            payload, self.buf = self.buf[at:at + n], self.buf[at + n:]
            return op, payload
        except EOFError:
            self.eof = True
            return None
        except Exception:
            return None

    def close(self):
        self.s.close()


def ws_checks():
    # the app's lasting link (wslink.ino, firmware 1.48): the handshake, the state pushed 10 times a second, the gamepad's
    # jog on it with its answer, a refusal, ping, closing a silent connection, a bad opening request refused
    port = status().get("ws")
    check(port == PORT + 2, "the state names the lasting link's port (%s)" % port)
    w = Ws(PORT + 2)
    check(w.head.startswith("HTTP/1.1 101") and "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=" in w.head, "handshake: 101 with the RFC 6455 accept key")
    w.send('{"t":"sub"}')
    t0 = time.time()
    states = []
    while time.time() - t0 < 1.0:
        f = w.recv(0.5)
        if f and f[0] == 1:
            states.append(json.loads(f[1]))
        w.send('{"t":"alive"}') if len(states) % 3 == 0 else None
    check(8 <= len(states) <= 12 and all("x" in st and "state" in st for st in states),
          "the state pushed by itself: %d times in 1 s (10 wanted), the same JSON as /status" % len(states))
    w.send(b"hi", op=9)
    got = None
    for _ in range(30):
        f = w.recv(0.5)
        if f and f[0] == 10:
            got = f[1]
            break
    check(got == b"hi", "ping answered with pong")
    # a device that takes nothing (a tablet at the edge of the WiFi) does not hold up the others (firmware 1.77)
    stuck = Ws(PORT + 2, rcvbuf=2048)
    stuck.send('{"t":"sub"}')
    t0 = last = time.time()
    gap, n, slowest = 0.0, 0, 0.0
    while time.time() - t0 < 12:
        f = w.recv(3)
        now = time.time()
        if f and f[0] == 1:
            gap, last, n = max(gap, now - last), now, n + 1
        w.send('{"t":"alive"}')
        try:
            stuck.send('{"t":"alive"}')
        except OSError:
            pass
        if n % 20 == 0:
            a = time.time()
            status()
            slowest = max(slowest, time.time() - a)
    check(n > 90 and gap < 0.6 and slowest < 0.6, "one device takes nothing for 12 s: the other gets %d states, longest gap %.2f s, /status at most %.2f s" % (n, gap, slowest))
    stuck.close()
    # the gamepad's jog on the link: X 120 mm/min for 1.2 s
    mdi("G90 G0 X5 Z-5")
    wait_idle()
    j = Ws(PORT + 2)
    x0 = status()["x"]
    answers = []
    end = time.time() + 1.2
    while time.time() < end:
        j.send('{"t":"jog","x":120,"z":0,"c":0}')
        f = j.recv(0.5)
        if f:
            answers.append(json.loads(f[1]))
        w.send('{"t":"alive"}')
        time.sleep(0.1)
    j.send('{"t":"jog","x":0,"z":0,"c":0}')
    j.recv(0.5)
    s = wait_idle(10)
    moved = s["x"] - x0
    check(answers and all(a.get("t") == "jog" and a.get("ok") == 1 for a in answers) and 1.5 < moved < 3.5 and s["state"] == "Idle",
          "jog on the lasting link: %d answers ok, X moved %.3f mm (about 2.4), stopped" % (len(answers), moved))
    # a refusal comes back with its reason: the axes off
    wait_idle()
    post("/cmd", **{"do": "axes", "on": "0"})
    j.send('{"t":"jog","x":0,"z":0,"c":0}')
    j.recv(0.5)
    j.send('{"t":"jog","x":120,"z":0,"c":0}')
    a = None
    for _ in range(10):
        f = j.recv(0.5)
        if f:
            a = json.loads(f[1])
            if a.get("ok") == 0:
                break
        j.send('{"t":"jog","x":120,"z":0,"c":0}')
        time.sleep(0.1)
    check(a is not None and a.get("ok") == 0 and "Axes are off" in a.get("e", ""), "a refused jog answers with the reason: %s" % (a and a.get("e")))
    j.send('{"t":"jog","x":0,"z":0,"c":0}')
    post("/cmd", **{"do": "axes", "on": "1"})
    # a connection that sends nothing is closed after 3 s; the page's (alive) stays
    t0 = time.time()
    closed = False
    while time.time() - t0 < 6:
        f = j.recv(0.3)
        if j.eof or (f and f[0] == 8):
            closed = True
            break
        w.send('{"t":"alive"}')
    check(closed and 2.5 < time.time() - t0 < 4.5, "a silent connection is closed after %.1f s (3 s)" % (time.time() - t0))
    w.send('{"t":"alive"}')
    f = w.recv(1.0)
    check(f is not None and f[0] == 1, "the connection that keeps talking stays open")
    w.close()
    j.close()
    bad = Ws(PORT + 2, key=None)
    check(bad.head.startswith("HTTP/1.1 400"), "an opening request without a key is refused (400)")
    bad.close()


def held_key_checks():
    # GCODE mode, the H4's arrow keys at 0.01 mm (firmware 1.45): a tap moves one step, a held key runs smoothly
    if not status().get("gcodeMode"):
        return
    cfg = {i["k"]: i["v"] for i in json.loads(http(B + "/config")[1])["items"]}
    max_mm_s = cfg["xSpeed"] / (cfg["xSteps"] / (cfg["xScrew"] / 10000.0))
    ctl("/key", code=24)
    ctl("/key", code=24)  # STEP twice: 1 mm -> 0.1 -> 0.01
    time.sleep(0.3)
    x0 = status()["x"]
    # a tap of X up, held 0.1 s as a finger does (press and release in the same instant could be missed by the
    # task that polls the key: one run in ~5 failed so)
    ctl("/key", code=47, down=1)
    time.sleep(0.1)
    ctl("/key", code=47, down=0)
    time.sleep(1.5)
    x1 = status()["x"]
    check(abs(abs(x1 - x0) - 0.01) < 0.002, "a tap at 0.01 moves one step: X %.4f -> %.4f" % (x0, x1))
    ctl("/key", code=47, down=1)
    time.sleep(3)
    ctl("/key", code=47, down=0)
    time.sleep(1.5)
    x2 = status()["x"]
    expected = 0.05 * max_mm_s * 2.3  # 5 %% of the maximum, after the first step (about 0.6 s)
    check(0.4 * expected < abs(x2 - x1) < 1.6 * expected + 0.05,
          "held 3 s at 0.01: X ran %.3f mm smoothly (5 %% of %.1f mm/s, expected about %.3f; step-pause-step gave about 0.05)"
          % (abs(x2 - x1), max_mm_s, expected))
    ctl("/key", code=24)  # back to 1 mm
    mdi("G0 X2")
    wait_idle()


def axes_checks():
    # all axes on / off together (firmware 1.45): the app's button beside STOP, keys A / B on the H4 in the GCODE mode
    s = status()
    check(s.get("axesOn") == 1 and s.get("axesOff") == "", "/status: all axes on (%s, \"%s\")" % (s.get("axesOn"), s.get("axesOff")))
    code, text = post("/cmd", **{"do": "axes", "on": "0"})
    s = status()
    check(code == 200 and s["axesOn"] == 0 and "Z" in s["axesOff"] and "X" in s["axesOff"],
          "Axes OFF from the app: %d %s, off: %s" % (code, text.strip(), s["axesOff"]))
    upload("axes.ngc", "G21 G90\nG1 X1 F300\nM2\n")
    code, text = post("/cmd", **{"do": "start", "name": "axes.ngc"})
    time.sleep(1.5)
    s = status()
    check(not s["running"] and "Axes are off" in (s["bench"] + text + s["text"]),
          "a program does not start with the axes off: \"%s\"" % (s["bench"] or text).strip()[:120])
    for _ in range(5):  # the refusal comes with the next request (the jog is planned by taskGcode)
        code, text = post("/jog", x="300", z="0", c="0")
        if code == 409:
            break
        time.sleep(0.15)
    post("/jog", x="0", z="0", c="0")
    check(code == 409 and "Axes are off" in text, "a jog is refused with the axes off: %d %s" % (code, text.strip()))
    code, text = post("/cmd", **{"do": "home"})
    check(code == 409 and "Axes are off" in text, "Home All is refused with the axes off: %d %s" % (code, text.strip()))
    code, text = mdi("$H")
    check(code == 409 and "Axes are off" in text, "MDI $H is refused with the axes off: %d %s" % (code, text.strip()))
    if s.get("gcodeMode"):
        ctl("/key", code=4)  # key A on the H4: all axes on again (GCODE mode)
        time.sleep(0.5)
        s = status()
        check(s["axesOn"] == 1, "key A on the H4 (GCODE mode) switches all axes on: %s" % s["axesOn"])
    else:
        post("/cmd", **{"do": "axes", "on": "1"})
    code, text = post("/cmd", **{"do": "axes", "on": "1"})
    s = status()
    check(code == 200 and s["axesOn"] == 1, "Axes ON from the app: %d %s" % (code, text.strip()))
    mdi("G0 X2")
    s = wait_idle()
    check(abs(s["x"] - 2) < 1e-3, "with the axes on a move runs again: X %.4f" % s["x"])


def discover():
    """The app's search (H4Link.find): "H4CNC?" by UDP to the H4's port 4210 (H4SIM_PORT on the PC)."""
    import socket
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(2)
    try:
        s.sendto(b"H4CNC?", ("127.0.0.1", PORT))
        data, addr = s.recvfrom(2000)
        return data.decode("utf-8", "replace"), addr
    except OSError:
        return "", None
    finally:
        s.close()


def wait_back(timeout=20):
    end = time.time() + timeout
    time.sleep(2.5)  # the H4 restarts 1.5 s after the answer
    while time.time() < end:
        try:
            return status()
        except Exception:
            time.sleep(0.2)
    return None


def config_checks():
    # firmware 1.50: saved machine settings that do not pass the checks are never replaced by the defaults silently
    st = status()
    check(st.get("cfgErr") == "" and st.get("cfgDef") in (0, 1), "the machine settings are loaded (cfgErr empty, cfgDef %s)" % st.get("cfgDef"))
    items = json.loads(http(B + "/config")[1])["items"]
    vals = {i["k"]: i["v"] for i in items}
    # a stored set that fails the checks (Z start speed above its maximum), as a lost or damaged set would be
    path = os.path.join(BUILD, "data", "prefs", "h4cfg.txt")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write("v=1\n")
        for k, v in vals.items():
            if isinstance(v, bool):
                v = 1 if v else 0
            if isinstance(v, (int, float)):
                f.write("%s=%.17g\n" % (k, v))
        f.write("zStart=%d\nzSpeed=%d\n" % (vals["zSpeed"] + 100, vals["zSpeed"]))
    http(B + "/wifi", "POST", b"mode=direct&appw=12345678")  # (a setting that restarts the H4, the machine set untouched)
    st = wait_back()
    post("/cmd", **{"do": "gcode"})  # (the H4 may start in a lathe mode)
    time.sleep(0.3)
    err = (st or {}).get("cfgErr", "")
    check("NOT loaded" in err and "Start speed" in err, "a damaged saved set is not used silently: \"%s\"" % err[:110])
    code, text = post("/cmd", **{"do": "home"})
    code2, text2 = post("/jog", x="60", z="0", c="0")
    time.sleep(0.4)
    post("/jog", x="0", z="0", c="0")
    upload("cfg.ngc", "G0 X1\nM2\n")
    code3, text3 = post("/cmd", **{"do": "start", "name": "cfg.ngc"})
    end = time.time() + 10
    st = status()
    while time.time() < end and "NOT loaded" not in st.get("bench", "") + text3:
        time.sleep(0.3)
        st = status()
    check(code == 409 and "NOT loaded" in text and code2 == 409 and "NOT loaded" in text2 and not st.get("homing") and not st.get("on"),
          "Home All and a jog are refused with that reason (%d %s | %d %s)" % (code, text[:30], code2, text2[:30]))
    check("Not started: The saved machine settings were NOT loaded" in st.get("bench", "") and not st.get("on"), "a program is refused with that reason (%s)" % st.get("bench", "")[:80])
    # saved again from the app (the values as they are): loaded, no message
    q = "&".join("%s=%s" % (i["k"], (1 if i["v"] else 0) if isinstance(i["v"], bool) else i["v"]) for i in items)
    code, text = http(B + "/config", "POST", q.encode(), "application/x-www-form-urlencoded")
    st = wait_back()
    check(code == 200 and st is not None and st.get("cfgErr") == "" and st.get("cfgDef") == 0,
          "saved from the app: loaded again, no message (%d %s, cfgDef %s)" % (code, text.strip()[:50], (st or {}).get("cfgDef")))


def connection_checks():
    # the connection set up from the app (Settings, Connection): direct = the H4's own network "H4", or the router
    text, addr = discover()
    info = json.loads(text[6:]) if text.startswith("H4CNC ") else {}
    check(info.get("apName") == "H4" and info.get("apPassword") == "12345678" and info.get("mode") == "direct" and addr is not None,
          "the app finds the H4 by UDP: %s from %s" % (text[:90], addr))
    code, text = http(B + "/wifi")
    w = json.loads(text) if code == 200 else {}
    check(w.get("setupAp") == 1 and w.get("ip") == "192.168.4.1", "/wifi: its own network at 192.168.4.1 (%s)" % text[:90])
    code, text = http(B + "/wifi/scan")
    check(code == 200 and text.startswith("["), "/wifi/scan answers a list (%d %s)" % (code, text[:40]))
    bad = [("mode=router", "router's network"), ("mode=router&ssid=Home&password=short", "8-63"),
           ("mode=direct&appw=1234567", "8-63"), ("mode=other", "direct or router")]
    for body, why in bad:
        code, text = http(B + "/wifi", "POST", body.encode())
        check(code == 400 and why in text, "refused, nothing saved: %s -> %d %s" % (body, code, text.strip()))
    code, text = http(B + "/wifi", "POST", b"mode=direct&appw=abcd1234")
    check(code == 200 and "abcd1234" in text, "direct with a new password for the H4 network: %s" % text.strip())
    st = wait_back()
    text, addr = discover()
    info = json.loads(text[6:]) if text.startswith("H4CNC ") else {}
    check(st is not None and info.get("apPassword") == "abcd1234", "after its restart the H4 network has the new password (%s)" % text[:90])
    code, text = http(B + "/wifi", "POST", b"mode=router&ssid=Home%20WiFi&password=homepass1")
    check(code == 200 and "Home WiFi" in text, "through the router: %s" % text.strip())
    st = wait_back()
    code, text = http(B + "/wifi")
    w = json.loads(text) if code == 200 else {}
    check(st is not None and w.get("mode") == "router" and w.get("ssid") == "Home WiFi" and w.get("passwordSet") == 1,
          "after its restart the H4 is on the router (%s)" % text[:100])
    text, addr = discover()
    check(text.startswith("H4CNC ") and '"mode":"router"' in text, "and the app still finds it: %s" % text[:80])
    # back to direct for the next tests (the router's name stays stored)
    http(B + "/wifi", "POST", b"mode=direct")
    wait_back()


if __name__ == "__main__":
    sys.exit(main())
