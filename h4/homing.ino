// homing.ino - home switches, soft limits and driver alarm for the GCODE mode of the NanoEls H4 CNC fork.
// https://github.com/Marioskiv/nanoels-cnc
//
// Works like LinuxCNC with the same meanings: HOME_SEARCH_VEL (sign = towards the switch), HOME_LATCH_VEL
// (opposite sign: leave the switch slowly; same sign: back off, then approach slowly), HOME_FINAL_VEL,
// HOME_OFFSET (machine coordinate of the switch point), HOME (where to go after homing), MIN_LIMIT and
// MAX_LIMIT (soft limits in machine coordinates, active once homed). Home All: Z, then X (or X, then Z),
// then A1 (C) takes machine 0 where it stands (as HOME_SEARCH_VEL = 0 in LinuxCNC).
// One axis alone (firmware 1.74, as LinuxCNC's "Home Axis", Grbl's $HX and Haas's HOME G28 with an axis letter): the
// same search, latch and move to HOME for that axis only; the others do not move and stay homed (or not) as they were.
// Also in the lathe modes, which stay as they are, their zeros too. Programs still wait for every axis with a switch.
//
// Inputs on terminal A2: A21 home switch X, A22 home switch Z, A23 driver alarms and the E-stop contact (see CNC.md).
// loop() reads them on every pass (cncInputsLoop); the step interrupt reads them too (cncInputsTick, firmware 1.21)
// and stops the program's steps itself. Home All's moves are stepped by the step interrupt too (firmware 1.60), which
// stops them at the switch. A home switch that is hit outside homing, or a driver alarm, stops all motion at once
// (no deceleration, as a limit in LinuxCNC); the positions stay exact because every step given is counted.
//
// With all of it switched off (the defaults) nothing here acts and the H4 behaves as the original.
//
// Copyright (c) 2026 Marioskiv - SPDX-License-Identifier: GPL-3.0-or-later (this fork)

const unsigned long INPUT_DEBOUNCE_US = 500; // a level must stay this long to count
bool inStable[3] = {true, true, true};       // debounced levels (pull-ups: high when nothing is connected)
bool inLast[3] = {true, true, true};
unsigned long inChangedUs[3] = {0, 0, 0};
bool prevHomeX = false, prevHomeZ = false, prevAlarm = false;

bool homingConfigured() {
  return HOME_X_USE || HOME_Z_USE || ALARM_USE || LIMIT_X_USE || LIMIT_Z_USE;
}

float axisStepsPerMm(Axis* a) {
  return a->motorSteps / (a->screwPitch / 10000.0);
}

bool switchUsed(Axis* a) {
  return a == &x ? HOME_X_USE : (a == &z ? HOME_Z_USE : false);
}

bool switchActive(Axis* a) {
  return a == &x ? inHomeX : (a == &z ? inHomeZ : false);
}

// in the H4's own sense (GCODE_REV_*: the .ini's values count as GCODE does)
float homeSearchVel(Axis* a) {
  return gcSign(a) * (a == &x ? HOME_X_SEARCH_VEL : HOME_Z_SEARCH_VEL);
}

// Soft limits of an axis in its pos steps; false when they do not apply (not used or not homed).
bool softLimitSteps(Axis* a, long* lo, long* hi) {
  bool use = a == &x ? LIMIT_X_USE : (a == &z ? LIMIT_Z_USE : false);
  if (!use || !a->homed) return false;
  float spm = axisStepsPerMm(a);
  float mn = a == &x ? LIMIT_X_MIN : LIMIT_Z_MIN;
  float mx = a == &x ? LIMIT_X_MAX : LIMIT_Z_MAX;
  if (gcSign(a) < 0) {  // GCODE_REV_*: the limits are GCODE's machine coordinates; here the H4's own positions
    float t = mn;
    mn = -mx;
    mx = -t;
  }
  *lo = lround(mn * spm) - a->machineOffset;
  *hi = lround(mx * spm) - a->machineOffset;
  return true;
}

bool softLimitsActive() {
  long lo, hi;
  return softLimitSteps(&x, &lo, &hi) || softLimitSteps(&z, &lo, &hi);
}

// After a limit or an alarm stopped the machine: no new legacy moves until taskGcode has reset the planner.
bool motionBlocked() {
  return cncFaultStop || (ALARM_USE && inAlarm);
}

// Jog (keys, handwheels): not past the soft limits and not further into a pressed home switch.
int cncClampJog(Axis* a, long posCopy, int delta) {
  if (homingActive) return 0; // the homing task moves the axes now
  long lo, hi;
  if (softLimitSteps(a, &lo, &hi)) {
    // only a move further out is cut: an axis outside its limits (pushed by hand, limits changed) can come back
    if (delta > 0 && posCopy + delta > hi) delta = max(0L, hi - posCopy);
    if (delta < 0 && posCopy + delta < lo) delta = min(0L, lo - posCopy);
  }
  if (switchUsed(a) && switchActive(a) && !homingActive) {
    int towards = homeSearchVel(a) > 0 ? 1 : -1;
    if (delta * towards > 0) delta = 0;
  }
  return delta;
}

const char AXES_OFF_TEXT[] = "Axes are off: Axes ON in the app (beside STOP) or key A on the H4";

// An Indexing program of the app (its tab Indexing, 1.98): it starts with "(NanoEls H4 Indexing" and moves only
// relative to where the tool stands (G91), like the lathe work: it needs no Home All (Marios 2026-12-19). Not when
// it holds a machine position (G53, G28, G30): those mean something only after Home All. Soft limits still hold
// once homed (softLimitSteps).
bool cncProgramIsIndexing(const char* p, int n) {
  if (p == NULL || strncmp(p, "(NanoEls H4 Indexing", 20) != 0) return false;
  for (int i = 0; i < n && p[i]; i++) {
    char c = p[i] & ~0x20;  // upper case
    if (c == 'G' && p[i + 1] == '5' && p[i + 2] == '3') return false;
    if (c == 'G' && p[i + 1] == '2' && p[i + 2] == '8') return false;
    if (c == 'G' && p[i + 1] == '3' && p[i + 2] == '0') return false;
  }
  return true;
}

// Why a G-code program may not start now, or NULL. program: the program to start (NULL: a stream, Grbl or MDI).
const char* cncStartRefusalFor(const char* program, int size) {
  if (machineConfigProblem[0]) return machineConfigProblem;  // config.ino: the machine settings were not loaded
  if (ALARM_USE && inAlarm) return "Driver alarm or E-stop";
  if (HOME_X_USE && HOME_X_IS_LIMIT && inHomeX) return "X on its switch";
  if (HOME_Z_USE && HOME_Z_IS_LIMIT && inHomeZ) return "Z on its switch";
  if (homingActive) return "Homing";
  if (!axesAllOn()) return AXES_OFF_TEXT;
  const char* restart = safetyStartRefusal(); // restarted while moving (safety.ino)
  if (restart != NULL) return restart;
  if (HOME_REQUIRED && !cncHomeOverride && ((HOME_X_USE && !x.homed) || (HOME_Z_USE && !z.homed)) && !cncProgramIsIndexing(program, size))
    return "Home All first";
  return NULL;
}
const char* cncStartRefusal() { return cncStartRefusalFor(gcodeProgramData, gcodeProgramSize); }

// An axis still moved by moveAxis() (jog with the keys or a handwheel, a step move, braking after the key was let go):
// a program started now would be planned from a position the axis then leaves, and the end of that jog switches the
// axis's driver off while the program runs (h4.ino, the keypad task: stepperEnable(a, false) after the move). NULL when
// all axes stand still. Asked only when a GCODE program starts (setIsOnFromLoop, Grbl cycle start); the lathe modes and
// the web jog (which goes through the planner) are not affected.
const char* cncAxisMovingRefusal() {
  if (x.movingManually || x.pendingPos != 0) return "X is still moving: start again when it has stopped";
  if (z.movingManually || z.pendingPos != 0) return "Z is still moving: start again when it has stopped";
  if (a1.movingManually || a1.pendingPos != 0) return "C is still moving: start again when it has stopped";
  return NULL;
}

// Stops an axis driven by moveAxis() where it is (called from loop(), which also runs moveAxis()).
void stopAxisNow(Axis* a) {
  a->pendingPos = 0;
  a->continuous = false;
}

void cncFault(const char* text, bool unhome) {
  cncFaultText = text;
  cncFaultStop = true; // the step interrupt stops now
  cncFaultCount = cncFaultCount + 1;
  stopAxisNow(&x);
  stopAxisNow(&z);
  stopAxisNow(&a1);
  cncThreadState = CNC_THREAD_NONE;
  homingAbort = true;
  if (unhome) z.homed = x.homed = a1.homed = false;
  cncHomeOverride = false;  // 1.75: an unlock ($X) ends with a limit or an alarm, as in Grbl
  if (isOn) setIsOnFromLoop(false);
  cncStatusText = text;
  cncLog(text);
  beepFlag = true;
}

// ------------------------------------------------------------------ the same inputs in the step interrupt
// The step interrupt (h4.ino cncStepTick) reads the inputs on every tick, with the same 0.5 ms debounce, before it
// gives a step. A home switch used as a limit or the driver alarm that becomes active while it is giving steps stops
// the steps at once, independently of loop() (as FluidNC and grblHAL stop on their limit pins), and they stay
// stopped until loop() has handled it (cncFault: message, OFF, the log). If loop() were stuck, the machine stays
// stopped. Homing, keys and handwheels step from loop() (moveAxis) and are still watched by cncInputsLoop() below.
volatile uint8_t cncIsrFault = 0;          // 1 limit X, 2 limit Z, 3 alarm: stopped by the step interrupt
static bool isrInputsReady = false;
static bool isrRaw[3], isrStable[3];
static uint32_t isrRawSinceUs[3];
static bool isrReported[3];                // loop() gave the fault the step interrupt stopped for: not again while held

void cncInputsTickReset() {
  isrInputsReady = false;
  cncIsrFault = 0;
}

// true: an input has stopped the steps (until loop() has handled it). nowUs: microseconds; stepping: a step is due.
bool IRAM_ATTR cncInputsTick(uint32_t nowUs, bool stepping) {
  if (cncIsrFault) return true;
  if (!(HOME_X_USE || HOME_Z_USE || ALARM_USE) || PULSE_2_USE) return false;
  uint32_t levels = REG_READ(GPIO_IN_REG);
  bool act[3];
  act[0] = HOME_X_USE && (((levels >> IN_HOME_X) & 1) == (HOME_X_NC ? 1u : 0u));
  act[1] = HOME_Z_USE && (((levels >> IN_HOME_Z) & 1) == (HOME_Z_NC ? 1u : 0u));
  act[2] = ALARM_USE && (((levels >> IN_ALARM) & 1) == (ALARM_WHEN_LOW ? 0u : 1u));
  if (!isrInputsReady) {
    // the first tick: the inputs as they are (an axis resting on its switch, an alarm already on: no fault, as loop())
    for (int i = 0; i < 3; i++) {
      isrRaw[i] = isrStable[i] = act[i];
      isrRawSinceUs[i] = nowUs;
    }
    isrInputsReady = true;
    return false;
  }
  uint8_t fault = 0;
  for (int i = 0; i < 3; i++) {
    if (act[i] != isrRaw[i]) {
      isrRaw[i] = act[i];
      isrRawSinceUs[i] = nowUs;
    }
  }
  // Home All (firmware 1.60): the watched switch has reached the wanted state (pressed, or released on the latch move)
  // and stayed so for the debounce time: the steps stop now, and the position here is the switch point. Both edges
  // count only after the debounce, so contact bounce and noise shorter than it are not taken for the switch.
  Axis* w = homingWatchAxis;
  if (w != NULL && !homingHit) {
    int i = w == &x ? 0 : 1;
    if (act[i] == homingWantActive && nowUs - isrRawSinceUs[i] >= INPUT_DEBOUNCE_US) {
      homingHitPos = w->pos;
      homingHit = true;
      homingIsrStop = true;
    }
  }
  for (int i = 0; i < 3; i++) {
    if (!act[i]) {
      isrStable[i] = false;
    } else if (!isrStable[i] && nowUs - isrRawSinceUs[i] >= 500) {  // the debounce of loop(): INPUT_DEBOUNCE_US
      isrStable[i] = true;
      bool limit = i == 2 || (i == 0 ? HOME_X_IS_LIMIT && homingWatchAxis != &x : HOME_Z_IS_LIMIT && homingWatchAxis != &z);
      if (stepping && limit && !fault) fault = (uint8_t)(i + 1);
    }
  }
  if (fault) {
    cncIsrFault = fault;
    return true;
  }
  return homingIsrStop;
}

// Called on every pass of loop(), holding motionMutex.
void cncInputsLoop() {
  uint32_t levels = REG_READ(GPIO_IN_REG);
  unsigned long now = micros();
  const int pins[3] = {IN_HOME_X, IN_HOME_Z, IN_ALARM};
  uint8_t raw = 0;
  for (int i = 0; i < 3; i++) {
    bool level = (levels >> pins[i]) & 1;
    if (level != inLast[i]) {
      inLast[i] = level;
      inChangedUs[i] = now;
    } else if (level != inStable[i] && now - inChangedUs[i] >= INPUT_DEBOUNCE_US) {
      inStable[i] = level;
    }
    if (inStable[i]) raw |= 1 << i;
  }
  inRaw = raw;
  if (!homingConfigured() || PULSE_2_USE) return;
  // Normally open switch to GND: pressed = low. Normally closed: pressed (or a broken wire) = high.
  inHomeX = HOME_X_USE && (inStable[0] == HOME_X_NC);
  inHomeZ = HOME_Z_USE && (inStable[1] == HOME_Z_NC);
  inAlarm = ALARM_USE && (inStable[2] == !ALARM_WHEN_LOW);

  static unsigned long startUs = now;
  if (now - startUs < 100000) {
    // The first 0.1 s after start: take the levels as they are (an axis resting on its switch is no fault).
    prevAlarm = inAlarm;
    prevHomeX = inHomeX;
    prevHomeZ = inHomeZ;
    return;
  }
  // the step interrupt stopped the steps for an input: the fault as loop() would give it, once
  // The same input is not a second fault from loop() until it has been released (debounced) again.
  uint8_t isrFault = cncIsrFault;
  if (isrFault) {
    if (isrFault == 3) cncFault("Driver alarm or E-stop", true);
    else cncFault(isrFault == 1 ? "Limit X" : "Limit Z", LIMIT_UNHOMES);
    isrReported[isrFault - 1] = true;
    cncIsrFault = 0; // cncFaultStop (set by cncFault) keeps the steps stopped until taskGcode has reset the planner
  }
  bool recentX = isrReported[0], recentZ = isrReported[1], recentA = isrReported[2];
  // During Home All (firmware 1.60) the step interrupt makes the axes' steps and watches the switches itself (a limit
  // outside the watched move stops it: cncInputsTick). Here loop() sees a switch a little later than the interrupt
  // (its own debounce): it would take the switch the homing move has just stopped at for a limit.
  Axis* watch = homingWatchAxis;
  // (an input the step interrupt has just stopped for is not a second fault)
  if (inAlarm && !prevAlarm && !recentA) {
    cncFault("Driver alarm or E-stop", true); // a driver that stopped (or lost its power) has lost its position
  } else if (inHomeX && !prevHomeX && HOME_X_IS_LIMIT && watch != &x && !recentX && !homingActive) {
    cncFault("Limit X", LIMIT_UNHOMES);
  } else if (inHomeZ && !prevHomeZ && HOME_Z_IS_LIMIT && watch != &z && !recentZ && !homingActive) {
    cncFault("Limit Z", LIMIT_UNHOMES);
  }
  if (prevHomeX && !inHomeX) isrReported[0] = false;
  if (prevHomeZ && !inHomeZ) isrReported[1] = false;
  if (prevAlarm && !inAlarm) isrReported[2] = false;
  prevAlarm = inAlarm;
  prevHomeX = inHomeX;
  prevHomeZ = inHomeZ;
}

// ------------------------------------------------------------------ Home All (own task, started from the page)

// The moves of Home All (firmware 1.60): planned by taskGcode (h4.ino homingService) and stepped by the step
// interrupt with the axis's acceleration, as a program's moves and as grblHAL and FluidNC home. Until 1.59 loop()
// made these steps (moveAxis), and its pauses (tens of ms with WiFi) made the slow latch move uneven and weak.
#define HOMING_SETTLE_MS 250  // between the moves, as FluidNC's settle_ms: the carriage and the switch come to rest

static bool homingWaitCmd() {  // until taskGcode has taken the request
  while (homingCmd != 0) {
    if (emergencyStop != ESTOP_NONE) return false;
    vTaskDelay(1);
  }
  return true;
}

// Starts a move of axis a to target (its pos steps) at mmPerS. False when it may not move (fault, alarm).
static bool homingMoveStart(Axis* a, long target, float mmPerS) {
  if (motionBlocked()) return false;
  homingCmdAxis = a;
  homingCmdTarget = target;
  homingCmdMmS = mmPerS;
  homingCmd = 1;
  return homingWaitCmd();
}

static bool homingMoveBusy() {
  return homingCmd != 0 || (!homingIsrStop && cnc_st_busy());
}

// Stops a move still running where it is (at once, as a switch does) and drops the rest; the planner takes the
// positions from the axes.
static void homingMoveEnd() {
  homingCmd = 2;
  homingWaitCmd();
}

// A move without a switch to watch (to HOME, back to where a Home check started). False when stopped.
static bool homingMoveTo(Axis* a, long target, float mmPerS) {
  bool ok = homingMoveStart(a, target, mmPerS);
  while (ok && homingMoveBusy()) {
    if (homingAbort || emergencyStop != ESTOP_NONE) ok = false;
    else vTaskDelay(1);
  }
  homingMoveEnd();
  return ok && !homingAbort;
}

// What the last homingMoveUntil() did, for the latch log line: motor steps made and milliseconds taken (homingLogLatch).
static long homingMoveSteps = 0;
static unsigned long homingMoveMs = 0;

// Moves the axis in direction dir at vel mm/s until its switch is active (wantActive) or released,
// at most maxMm. True when the switch was reached; homingHitPos is the position there.
bool homingMoveUntil(Axis* a, int dir, float vel, bool wantActive, float maxMm) {
  float spm = axisStepsPerMm(a);
  homingHit = false;
  homingMoveSteps = 0;
  homingMoveMs = 0;
  if (switchActive(a) == wantActive) {
    homingHitPos = a->pos;
    return true;
  }
  const unsigned long moveStartMs = millis();
  const long moveStartMotorPos = a->motorPos;
  homingWantActive = wantActive;
  homingWatchAxis = a;  // the step interrupt stops the move there (cncInputsTick)
  bool started = homingMoveStart(a, a->pos + dir * lround(maxMm * spm), fabsf(vel));
  while (started && !homingHit && homingMoveBusy()) {
    if (homingAbort || emergencyStop != ESTOP_NONE) break;
    vTaskDelay(1);
  }
  homingWatchAxis = NULL;
  homingMoveEnd();  // the rest of the move (none after the switch, or a stop) dropped
  homingMoveMs = millis() - moveStartMs;
  homingMoveSteps = labs(a->motorPos - moveStartMotorPos);
  vTaskDelay(HOMING_SETTLE_MS / portTICK_PERIOD_MS);
  return homingHit && !homingAbort;
}

// Firmware 1.59: one line in the lasting log (/events) for the slow latch move of every Home All, to find out why the
// X latch (HOME_X_LATCH_VEL 0.5 mm/s) sometimes weakens or stops. It tells apart: the axis did not step at all (steps 0),
// stepped but slower than set (the loop() that makes the steps was late: "got" below "set", a large loop gap), or
// stepped at the set speed (the step signals were right: look at the driver, the motor or the switch).
// "loop gap" is the longest gap of loop() since the last program start, in ms (the same as /status diag.loopGapMs).
void homingLogLatch(Axis* a, float latch, bool ok) {
  float spm = axisStepsPerMm(a);
  float got = (homingMoveMs > 0 && spm > 0) ? homingMoveSteps / spm / (homingMoveMs / 1000.0f) : 0;
  char text[112];
  snprintf(text, sizeof(text), "Home %c latch %s: set %.2f got %.2f mm/s, %ld steps %lu ms, loop gap %lu ms",
      a->name, ok ? "ok" : (homingAbort ? "stopped" : "NOT found"), fabsf(latch), got, homingMoveSteps, homingMoveMs,
      (unsigned long)(loopGapMaxUs / 1000));
  cncLog(text);
}

const char* homingFailText = NULL;  // why homeAxis() failed, for the message

bool homeAxis(Axis* a, float search, float latch, float finalVel, float offset, float home, float maxTravelMm) {
  float spm = axisStepsPerMm(a);
  int dir = search > 0 ? 1 : -1;
  const float backOffMm = 20;
  bool ok = true;
  a->movingManually = true;
  stepperEnable(a, true);
  homingFailText = NULL;
  if (switchActive(a)) {
    ok = homingMoveUntil(a, -dir, search, false, backOffMm);
    if (!ok) homingFailText = "the switch stays pressed (stuck, or the wire of a normally closed switch is broken)";
  }
  if (ok) ok = homingMoveUntil(a, dir, search, true, maxTravelMm);
  // After the search the axis has stopped past the point where the switch closed, so a real switch is still pressed.
  // Released already: what stopped the search was electrical noise (longer than the debounce), not the switch; homing
  // on it would put machine zero where the noise happened (firmware 1.34; found by homing_test: 25 mm off). As
  // LinuxCNC ("home switch inactive before start of backoff move"): refused, nothing homed.
  if (ok && !switchActive(a)) {
    ok = false;
    homingFailText = "the switch was not pressed any more after the search (electrical noise on its input?): Home All again";
  }
  if (ok) {
    if (latch * search < 0) {
      ok = homingMoveUntil(a, -dir, latch, false, backOffMm);
      homingLogLatch(a, latch, ok);
    } else {
      ok = homingMoveUntil(a, -dir, search, false, backOffMm);
      if (ok) {
        ok = homingMoveUntil(a, dir, latch, true, backOffMm + 5);
        homingLogLatch(a, latch, ok);
      }
    }
  }
  if (ok) {
    a->machineOffset = lround(offset * spm) - homingHitPos;
    long zeroOff = gcZeroAfterHome(a);  // zeros.ino (1.75): the GCODE zero back to its machine position
    a->homed = true;
    if (labs(zeroOff) > spm / 100) {    // more than 0.01 mm: worth knowing (lost steps, moved by hand while off)
      char text[96];
      snprintf(text, sizeof(text), "Home %c: the G-code zero was %.3f mm off, put back", a->name, fabsf(zeroOff / spm));
      cncLog(text);
    }
    ok = homingMoveTo(a, lround(home * spm) - a->machineOffset, finalVel > 0 ? finalVel : a->speedManualMove / spm);
  }
  a->movingManually = false;
  stepperEnable(a, false);
  return ok;
}

bool homingOne(Axis* a, const char* searching) {
  if (!switchUsed(a)) return true;
  cncStatusText = searching;
  bool isX = a == &x;
  // How far to search for the switch. With soft limits (the machine's travel, as MIN_LIMIT / MAX_LIMIT in LinuxCNC)
  // their span + 10 mm: an axis anywhere in its travel reaches its switch within that, and a switch that never answers
  // (an NO switch with a broken wire) does not keep the axis pushing against the end for long (firmware 1.23; before:
  // 1.2 x the longest manual move + 20 mm, e.g. 47 mm past the end of X). Without soft limits as before.
  bool useLimits = isX ? LIMIT_X_USE : LIMIT_Z_USE;
  float span = isX ? LIMIT_X_MAX - LIMIT_X_MIN : LIMIT_Z_MAX - LIMIT_Z_MIN;
  float travel = useLimits && span > 0 ? span + 10 : (isX ? MAX_TRAVEL_MM_X : MAX_TRAVEL_MM_Z) * 1.2 + 20;
  // GCODE_REV_*: the .ini's directions and coordinates count as GCODE does; homeAxis works in the H4's own sense
  int sg = gcSign(a);
  bool ok = homeAxis(a, sg * (isX ? HOME_X_SEARCH_VEL : HOME_Z_SEARCH_VEL), sg * (isX ? HOME_X_LATCH_VEL : HOME_Z_LATCH_VEL),
      isX ? HOME_X_FINAL_VEL : HOME_Z_FINAL_VEL, sg * (isX ? HOME_X_OFFSET : HOME_Z_OFFSET), sg * (isX ? HOME_X_HOME : HOME_Z_HOME), travel);
  if (!ok && !homingAbort) {
    static char text[120];
    snprintf(text, sizeof(text), "Homing %c: %s", isX ? 'X' : 'Z', homingFailText ? homingFailText : "switch not found");
    cncLog(text);
    cncStatusText = text;
  }
  return ok;
}

// Asks for homing (from any task): HOME_ALL, or HOME_X / HOME_Z / HOME_C alone.
void homingAsk(uint8_t axes) {
  homingAxes = axes;
  homingRequest = true;
}

// "$H" -> HOME_ALL, "$HX" / "$HZ" / "$HC" (as grblHAL and FluidNC) -> that axis, anything else -> 0. In capitals.
uint8_t homingAxesOf(const char* command) {
  if (!strcmp(command, "$H")) return HOME_ALL;
  if (!strcmp(command, "$HX")) return HOME_X;
  if (!strcmp(command, "$HZ")) return HOME_Z;
  if (!strcmp(command, "$HC")) return HOME_C;
  return 0;
}

// Why these axes cannot be homed now, or NULL: what the web server and the homing task both ask.
const char* homingRefusal(uint8_t axes) {
  if (emergencyStop != ESTOP_NONE) return "Homing: emergency stop";
  if (machineConfigProblem[0]) return machineConfigProblem;  // config.ino: the machine settings were not loaded
  if (ALARM_USE && inAlarm) return "Homing: driver alarm or E-stop";
  if (isOn || cncBusy() || cncStopRequest) return "Homing: stop the program first";
  if (axes == HOME_ALL) return NULL;
  if (axes == HOME_X && !HOME_X_USE) return "Homing: X has no home switch (Machine settings)";
  if (axes == HOME_Z && !HOME_Z_USE) return "Homing: Z has no home switch (Machine settings)";
  if (axes == HOME_C && !a1.active) return "Homing: C is not connected (Machine settings)";
  if (cSpinActive()) return "C turns as the spindle: C STOP first.";
  // X passes the chuck centre on its way: never over a turning part
  if (mode != MODE_GCODE && axes != HOME_C && getApproxRpm() != 0) return "Homing: stop the spindle first";
  return cncAxisMovingRefusal();  // a jog still moving or braking
}

// Every axis that is homed here is homed: the positions are known again after a restart while moving (safety.ino).
bool homingComplete() {
  return (!HOME_X_USE || x.homed) && (!HOME_Z_USE || z.homed) && (!a1.active || a1.homed);
}

// C has no switch: machine 0 where it stands.
void homeC() {
  a1.machineOffset = -a1.pos;
  a1.homed = true;
  cSpinAngleKnown();  // after C turned as the spindle (cspin.ino)
}

// One axis alone (firmware 1.74), in the mode the H4 is in.
void homingRunOne(uint8_t axis) {
  homingAbort = false;
  const char* refusal = homingRefusal(axis);
  if (refusal != NULL) {
    homingActive = false;
    cncStatusText = refusal;
    cncLog(refusal);
    return;
  }
  char name = axis == HOME_X ? 'X' : (axis == HOME_Z ? 'Z' : 'C');
  homingActive = true;
  bool ok = true;
  if (axis == HOME_C) {
    homeC();
  } else {
    Axis* a = axis == HOME_X ? &x : &z;
    a->homed = false;
    ok = homingOne(a, axis == HOME_X ? "Homing X" : "Homing Z");
  }
  homingActive = false;
  static char text[40];
  if (ok) {
    snprintf(text, sizeof(text), "Home %c done", name);
    cncStatusText = text;
    cncLog(text);
    if (homingComplete()) {
      cncHomeOverride = false;
      safetyConfirmRestart("every axis homed after the restart");
    }
  } else if (homingAbort && !cncFaultStop && strcmp(cncStatusText, cncFaultText) != 0) {
    cncStatusText = "Homing stopped";
    cncLog("Homing stopped");
  }
}

void homingRun() {
  homingAbort = false;
  if (mode != MODE_GCODE) {
    setModeFromTask(MODE_GCODE);
    unsigned long t0 = millis();
    while (mode != MODE_GCODE && millis() - t0 < 500) vTaskDelay(5);
  }
  const char* refusal = NULL;
  if (mode != MODE_GCODE) refusal = "Homing: not in GCODE mode";
  else if (isOn || cncBusy() || cncStopRequest) refusal = "Homing: stop the program first";
  else if (ALARM_USE && inAlarm) refusal = "Homing: driver alarm or E-stop";
  else if (emergencyStop != ESTOP_NONE) refusal = "Homing: emergency stop";
  else if (machineConfigProblem[0]) refusal = machineConfigProblem;  // config.ino: the machine settings were not loaded
  if (refusal != NULL) {
    cncStatusText = refusal;
    cncLog(refusal);
    return;
  }
  homingActive = true;
  x.homed = z.homed = a1.homed = false;
  bool ok = HOME_Z_FIRST ? (homingOne(&z, "Homing Z") && homingOne(&x, "Homing X"))
                         : (homingOne(&x, "Homing X") && homingOne(&z, "Homing Z"));
  if (ok && a1.active) homeC();
  homingActive = false;
  if (ok) {
    cncHomeOverride = false;  // 1.75: homed: an earlier unlock ($X) is over
    cncStatusText = "Homed";
    cncLog("Home All done");
    safetyConfirmRestart("Home All done after the restart");
  } else if (homingAbort && !cncFaultStop && strcmp(cncStatusText, cncFaultText) != 0) {
    cncStatusText = "Homing stopped";
    cncLog("Homing stopped");
  }
}

// ------------------------------------------------------------------ Home check (firmware 1.29)
// Has an axis moved from where Home All put it (lost steps, a skipped belt)? Its switch is found again the way Home
// All found it: at the search speed to 2 mm before the point where Home All saw the switch, then the same last
// approach (latch speed), the position there compared with that point, and back to where the axis was. Nothing is
// corrected: within HOME_CHECK_TOL_MM it is OK; further off the axis counts as not homed (Home All again).

const char* homeCheckFailText = NULL;

// True when measured; *deltaMm = where the switch was found now minus where Home All found it.
bool homeCheckAxis(Axis* a, float* deltaMm) {
  bool isX = a == &x;
  float spm = axisStepsPerMm(a);
  int sg = gcSign(a);  // GCODE_REV_*: in the H4's own sense, as Home All
  float search = sg * (isX ? HOME_X_SEARCH_VEL : HOME_Z_SEARCH_VEL);
  float latch = sg * (isX ? HOME_X_LATCH_VEL : HOME_Z_LATCH_VEL);
  float offset = sg * (isX ? HOME_X_OFFSET : HOME_Z_OFFSET);
  int dir = search > 0 ? 1 : -1;
  const float nearMm = 2;
  long start = a->pos;
  long expected = lround(offset * spm) - a->machineOffset;  // the switch point of Home All, in positions
  long before = expected - dir * lround(nearMm * spm);
  homeCheckFailText = NULL;
  if (switchActive(a)) {
    homeCheckFailText = "the axis is on its switch: jog it off first";
    return false;
  }
  a->movingManually = true;
  stepperEnable(a, true);
  bool ok = true;
  float toBefore = (before - a->pos) * dir / spm;  // > 0: towards the switch
  if (toBefore > 0) {
    // towards the switch, watching it: found before the 2 mm mark = moved more than 2 mm
    if (homingMoveUntil(a, dir, search, true, toBefore)) {
      homeCheckFailText = "the switch was found more than 2 mm early: the axis has moved, Home All again";
      ok = false;
    } else if (homingAbort) {
      ok = false;
    }
  } else {
    ok = homingMoveTo(a, before, fabsf(search));
  }
  if (ok) {
    if (latch * search < 0) {
      ok = homingMoveUntil(a, dir, search, true, nearMm * 3) && homingMoveUntil(a, -dir, latch, false, 20);
    } else {
      ok = homingMoveUntil(a, dir, latch, true, nearMm * 3);
    }
    if (ok) *deltaMm = sg * (homingHitPos - expected) / spm;
    else if (!homingAbort && !homeCheckFailText) homeCheckFailText = "the switch was not found within 4 mm after its point: Home All again";
  }
  if (!homingAbort) {  // back to where the axis was
    if (!homingMoveTo(a, start, fabsf(search)) && ok) ok = false;
  }
  a->movingManually = false;
  stepperEnable(a, false);
  return ok;
}

void homeCheckRun() {
  homingAbort = false;
  const char* refusal = NULL;
  if (mode != MODE_GCODE) refusal = "Home check: GCODE mode only";
  else if (isOn || cncBusy() || cncStopRequest) refusal = "Home check: stop the program first";
  else if (ALARM_USE && inAlarm) refusal = "Home check: driver alarm or E-stop";
  else if (emergencyStop != ESTOP_NONE) refusal = "Home check: emergency stop";
  else if ((switchUsed(&x) && !x.homed) || (switchUsed(&z) && !z.homed) || (!switchUsed(&x) && !switchUsed(&z)))
    refusal = "Home check: Home All first";
  if (refusal != NULL) {
    cncStatusText = refusal;
    cncLog(refusal);
    return;
  }
  homingActive = true;
  static char text[160];
  int n = snprintf(text, sizeof(text), "Home check:");
  bool allOk = true, stopped = false;
  Axis* axes[2] = {HOME_Z_FIRST ? &z : &x, HOME_Z_FIRST ? &x : &z};
  for (int i = 0; i < 2 && !stopped; i++) {
    Axis* a = axes[i];
    if (!switchUsed(a)) continue;
    cncStatusText = a == &x ? "Home check X" : "Home check Z";
    float d = 0;
    if (homeCheckAxis(a, &d)) {
      bool inTol = fabsf(d) <= HOME_CHECK_TOL_MM;
      if (!inTol) a->homed = false;
      allOk = allOk && inTol;
      n += snprintf(text + n, sizeof(text) - n, " %c %+.3f mm%s", a->name, d, inTol ? " OK" : " MOVED");
    } else if (homingAbort) {
      stopped = true;
    } else {
      a->homed = false;
      allOk = false;
      n += snprintf(text + n, sizeof(text) - n, " %c: %s", a->name, homeCheckFailText ? homeCheckFailText : "failed");
    }
    if (n >= (int)sizeof(text)) n = sizeof(text) - 1;
  }
  homingActive = false;
  if (stopped) {
    if (!cncFaultStop) cncStatusText = "Home check stopped";
    cncLog("Home check stopped");
    return;
  }
  if (!allOk) snprintf(text + n, sizeof(text) - n, ". Home All again");
  cncStatusText = text;
  cncLog(text);
}

void taskHoming(void* param) {
  while (emergencyStop == ESTOP_NONE) {
    if ((homingRequest || homeCheckRequest) && !axesAllOn()) { // every way in: app, MDI $H, Grbl $H, keys
      homingRequest = homeCheckRequest = false;
      static char refused[140];
      snprintf(refused, sizeof(refused), "Home All refused: %s", AXES_OFF_TEXT);
      cncStatusText = refused;
      cncLog(refused);
    }
    if (homingRequest) {
      uint8_t axes = homingAxes;
      // homingActive first: between the two flags nobody may see "no homing" (an operation would start)
      if (axes != HOME_ALL) homingActive = homingRefusal(axes) == NULL;
      homingRequest = false;
      if (axes == HOME_ALL) homingRun();
      else homingRunOne(axes);
    }
    if (homeCheckRequest) {
      homeCheckRequest = false;
      homeCheckRun();
    }
    vTaskDelay(10);
  }
  vTaskDelete(NULL);
}

// Machine coordinate of an axis in mm (or degrees), for the page.
float machinePosMm(Axis* a) {
  return gcSign(a) * (a->pos + a->machineOffset) / axisStepsPerMm(a);  // as GCODE counts it (GCODE_REV_*)
}
