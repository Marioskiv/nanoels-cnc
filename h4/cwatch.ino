// cwatch.ino - does the chuck follow C? (firmware 1.71, work plan C8 step 1: shown and logged only, nothing stops)
// The chuck's encoder (the spindle encoder, on the chuck 1:1, 1200 counts per turn = 0.3 degrees) is compared with
// C's position from its steps, every millisecond, by cnc_encwatch.cpp (tested on a PC with a simulated encoder:
// test/encoder_test.cpp). A difference larger than the allowed one (resolution + C's and the encoder's backlash +
// a margin, more while C moves fast: belt stretch, reading skew) for 30 ms is an event: a belt tooth skipped, C
// stalled, a belt slipped. The closed-loop driver sees what the MOTOR loses; this sees what is lost after it.
// Only while C turns the chuck through its belts: GCODE mode and the A1 mode, C connected and on. Not in the other
// lathe modes (the spindle motor turns the chuck there, C stands) nor while C turns as the spindle (cspin.ino: its
// pulses do not count C's position).
// https://github.com/Marioskiv/nanoels-cnc
// Copyright (c) 2026 Marioskiv
// SPDX-License-Identifier: GPL-3.0-or-later

#include "cnc_encwatch.h"

#define C_WATCH_TOL_DEG 0.8f  // allowed difference at rest besides the backlash (resolution and margin), degrees
#define C_WATCH_LAG_S 0.002f  // the allowed difference grows by C's speed x this (degrees / s x s)
#define C_WATCH_HOLD_MS 30

cnc_encwatch_t cWatch;
cnc_encwatch_cfg_t cWatchCfg;
bool cWatchOn = false;          // watching now
bool cWatchResetAsk = false;    // the app's Reset: counts from zero
unsigned long cWatchLastMs = 0;
uint32_t cWatchLogged = 0;      // events already written to the lasting log

bool cWatchActive() {
  return a1.active && !a1.disabled && (mode == MODE_GCODE || mode == MODE_A1) && !cSpinActive() &&
      emergencyStop == ESTOP_NONE;
}

// C's position in steps as the chuck goes, without the backlash take-up (the chuck does not move then); + the encoder's
// way. Counted from the zero of the OTHER family of modes (zeros.ino), because a new C zero must not look like a turn:
// until 1.75 it was counted from the active zero, which G10 L20 (the app's ZERO) moves while C stands, and that was
// reported as "the chuck did not follow C". The zero in front (markOrigin) moves pos and both zeros together.
bool cWatchCncZero = false;     // which family's zero was active when the watch started

int64_t cWatchSteps() {
  int64_t s = (int64_t)a1.pos + (int64_t)a1.otherOriginPos;
  return C_SPIN_REVERSE ? -s : s;
}

void cWatchStart(unsigned long now, bool keepCounts) {
  cWatchCfg.countsPerDeg = ENCODER_STEPS_FLOAT / 360.0f;
  cWatchCfg.stepsPerDeg = axisStepsPerMm(&a1);
  float spd = cWatchCfg.stepsPerDeg > 0 ? cWatchCfg.stepsPerDeg : 1;
  cWatchCfg.tolDeg = C_WATCH_TOL_DEG + a1.backlashSteps / spd + ENCODER_BACKLASH / cWatchCfg.countsPerDeg;
  cWatchCfg.lagS = C_WATCH_LAG_S;
  cWatchCfg.holdMs = C_WATCH_HOLD_MS;
  cWatchCncZero = cncZeroActive;
  if (keepCounts) {
    cWatch.cfg = cWatchCfg;  // given as its own cfg, cnc_encwatch_reset keeps the counts (events, largest difference)
    cnc_encwatch_reset(&cWatch, &cWatch.cfg, spindleCountAll, cWatchSteps(), now);
  } else {
    memset(&cWatch, 0, sizeof(cWatch));
    cnc_encwatch_reset(&cWatch, &cWatchCfg, spindleCountAll, cWatchSteps(), now);
  }
}

// from loop(), with the motion mutex: one reading per millisecond while C turns the chuck
void cWatchService() {
  unsigned long now = millis();
  if (now == cWatchLastMs) return;
  cWatchLastMs = now;
  if (!cWatchActive()) {
    cWatchOn = false;  // starts again from here when it is active again
    return;
  }
  if (!cWatchOn || cWatchResetAsk || cWatchCncZero != cncZeroActive) {  // (the two zeros changed places: from here again)
    bool reset = cWatchResetAsk;
    cWatchStart(now, !reset);
    cWatchOn = true;
    cWatchResetAsk = false;
    if (reset) cWatchLogged = 0;
    return;
  }
  cnc_encwatch_sample(&cWatch, spindleCountAll, cWatchSteps(), now);
}

// the lasting log (from the web loop: eventLog writes to the flash): events 1, 2, 3, then 10, 100, 1000 ... so that a
// wrong setting (every C move an event) does not fill it
void cWatchLog() {
  uint32_t n = cWatch.events;
  if (n <= cWatchLogged) {
    if (n < cWatchLogged) cWatchLogged = n;  // reset
    return;
  }
  uint32_t p = 10;
  while (p <= n / 10) p *= 10;
  bool say = n <= 3 || cWatchLogged < 3 || (cWatchLogged < p && p <= n);
  cWatchLogged = n;
  if (!say) return;
  char text[100];
  snprintf(text, sizeof(text), "C: the chuck did not follow C by %.1f deg (%lu times): belt tooth, stall or slip?",
      cWatch.lastEventDeg, (unsigned long)cWatch.events);
  eventLog(text);
}

// /status "cw": on (watching now), d (difference now, deg), w (largest within the allowed), ev (events), last (deg of
// the last event), tol (allowed at rest, deg)
String cWatchJson() {
  return String("{\"on\":") + (cWatchOn ? 1 : 0) + ",\"d\":" + String(cWatch.diffDeg, 2) + ",\"w\":" +
      String(cWatch.worstDeg, 2) + ",\"ev\":" + String((unsigned long)cWatch.events) + ",\"last\":" +
      String(cWatch.lastEventDeg, 1) + ",\"tol\":" + String(cWatchCfg.tolDeg, 2) + "}";
}
