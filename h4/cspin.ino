// cspin.ino - C as the spindle in the lathe modes (NanoEls H4 CNC fork, firmware 1.63).
// https://github.com/Marioskiv/nanoels-cnc
// Copyright (c) 2026 Marioskiv - SPDX-License-Identifier: GPL-3.0-or-later
//
// On a machine whose chuck is turned by the C (A1) stepper through a belt (Marios's Holzmann: NEMA23 57-112 with its
// own closed-loop driver, 3200 steps per motor turn, about 10.32:1), the lathe modes can turn the chuck with C instead
// of the spindle motor, for small jobs at low speed, without taking the belt off. The spindle encoder (1:1 on the
// chuck) counts the turning as it counts the spindle motor's, so the gearbox, the feed per turn and the threads follow
// the chuck exactly as before: they are synchronised to the encoder, never to C's steps.
//
// The steps come from the ESP32's LED PWM hardware (LEDC), not from loop() or the step interrupt: an even pulse train
// with no CPU time, so C can turn faster than the step interrupt's 40000 steps / s (60 rpm of the chuck on Marios's
// machine), without changing the driver's microsteps or C's resolution in GCODE. Only this function goes faster; its
// highest speed is a setting (cSpMax, rpm of the chuck). The speed ramps with C's acceleration, every 5 ms.
//
// C's position is not counted while it turns as the spindle: afterwards C is marked not homed and its angle as not
// exact (/status "cs":{"lost":1}), until Home All or a new C zero.
//
// Stops: the app's C STOP or STOP, the H4's OFF key (lathe modes), a switch to GCODE mode (refused while it turns),
// Axes OFF (refused while it turns), and an emergency stop (at once, without the ramp).

#define CSPIN_LEDC_CHANNEL 6   // LEDC timer 3 on the ESP32-S3: not shared with the buzzer's tone() (channel 0 / timer 0)
#define CSPIN_LEDC_BITS 10
#define CSPIN_TICK_MS 5


volatile float cSpinWantRpm = 0;    // asked: > 0 forward, < 0 backward, 0 stop
float cSpinRate = 0;                // steps / s now (>= 0)
bool cSpinDirForward = true;        // the direction it turns now
bool cSpinAttached = false;         // the step pin is driven by the LEDC
bool cSpinLost = false;             // C turned as the spindle since its last Home / zero: its angle is not exact
unsigned long cSpinTickMs = 0;
unsigned long cSpinFullMs = 0;      // when it reached the asked speed (for the encoder direction check)
long cSpinEncAtFull = 0;
bool cSpinEncChecked = false;
char cSpinNote[96] = "";            // the last refusal or warning, for /status

float cSpinStepsPerTurn() {
  return float(MOTOR_STEPS_A1) * 3600000.0f / float(SCREW_A1_DU);
}

float cSpinMaxRate() {
  // the LEDC at 10 bits runs up to 80 MHz / 1024 = 78 kHz
  float r = C_SPIN_MAX_RPM * cSpinStepsPerTurn() / 60.0f;
  return min(r, 75000.0f);
}

bool cSpinActive() {
  return cSpinAttached || cSpinWantRpm != 0;
}

float cSpinRpmNow() {
  float r = cSpinRate * 60.0f / cSpinStepsPerTurn();
  return cSpinDirForward ? r : -r;
}

// the step pin back to a plain output, idle HIGH (as moveAxis() leaves it)
void cSpinDetach() {
  if (!cSpinAttached) return;
  ledcDetach(a1.step);
  pinMode(a1.step, OUTPUT);
  DHIGH(a1.step);
  cSpinAttached = false;
  cSpinRate = 0;
  a1.stepStartUs = micros();
  stepperEnable(&a1, false);
}

void cSpinSetRate(float rate) {
  cSpinRate = rate;
  uint32_t f = max(1L, lround(rate));
  // the pulse: LOW for at least CNC_STEP_PULSE_US (and 2 us), at the end of each period
  uint32_t lowTicks = (uint32_t)ceilf(max(2, CNC_STEP_PULSE_US) * 1e-6f * f * (1 << CSPIN_LEDC_BITS));
  lowTicks = constrain(lowTicks, 1u, (uint32_t)(1 << (CSPIN_LEDC_BITS - 1)));
  if (!cSpinAttached) {
    if (!ledcAttachChannel(a1.step, f, CSPIN_LEDC_BITS, CSPIN_LEDC_CHANNEL)) {
      snprintf(cSpinNote, sizeof(cSpinNote), "C spindle: the step pulse generator did not start");
      cSpinWantRpm = 0;
      cSpinRate = 0;
      return;
    }
    cSpinAttached = true;
  } else {
    ledcChangeFrequency(a1.step, f, CSPIN_LEDC_BITS);
  }
  ledcWrite(a1.step, (1 << CSPIN_LEDC_BITS) - lowTicks);
}

// Why C cannot turn as the spindle now (NULL: it can). rpm: what is asked.
const char* cSpinRefusal(float rpm) {
  if (emergencyStop != ESTOP_NONE) return "Emergency stop: restart the controller.";
  if (!a1.active) return "C is not connected (Machine settings: A1 axis).";
  if (a1.disabled) return "C is switched off (Axes ON first).";
  if (mode == MODE_GCODE || mode == MODE_A1 || mode == MODE_ASYNC) return "C turns as the spindle only in the lathe modes.";
  if (homingActive || homingRequest || cncBusy()) return "The machine is busy: wait until it has stopped.";
  if (a1.movingManually || a1.pendingPos != 0) return "C is moving: wait until it has stopped.";
  if (!isfinite(rpm) || fabsf(rpm) > C_SPIN_MAX_RPM + 1e-3f) return "Too fast for C as the spindle (setting cSpMax).";
  return NULL;
}

// The app's C START / C STOP (wifi.ino /cspin). A change of direction goes through 0 (ramp down, then up).
const char* cSpinRequest(float rpm) {
  if (rpm == 0) {
    cSpinWantRpm = 0;
    return NULL;
  }
  const char* r = cSpinRefusal(rpm);
  if (r != NULL) return r;
  cSpinNote[0] = 0;
  cSpinWantRpm = rpm;
  return NULL;
}

void cSpinStop() {
  cSpinWantRpm = 0;
}

// An emergency stop: no more pulses at once.
void cSpinHalt() {
  cSpinWantRpm = 0;
  cSpinDetach();
}

// C's angle after it turned as the spindle: Home All or a new C zero makes it exact again (homing.ino, zeros.ino)
void cSpinAngleKnown() {
  cSpinLost = false;
}

// Every few ms from taskMoveA1: the ramp, the direction, the stops.
void cSpinService() {
  unsigned long now = millis();
  if (now - cSpinTickMs < CSPIN_TICK_MS) return;
  float dt = (now - cSpinTickMs) / 1000.0f;
  cSpinTickMs = now;
  if (dt > 0.05f) dt = 0.05f;
  float want = cSpinWantRpm;
  // stop (with the ramp) when it may not turn any more: a mode change by the H4's keys, C switched off
  if (want != 0 && (!a1.active || a1.disabled || mode == MODE_GCODE || mode == MODE_A1 || mode == MODE_ASYNC)) {
    want = 0;
    cSpinWantRpm = 0;
  }
  if (want == 0 && !cSpinAttached) return;
  bool wantForward = want > 0;
  float target = fabsf(want) * cSpinStepsPerTurn() / 60.0f;
  target = min(target, cSpinMaxRate());
  if (cSpinAttached && wantForward != cSpinDirForward) target = 0;  // the other way: down to 0 first
  if (!cSpinAttached) {
    if (target <= 0) return;
    // start: driver on, direction (forward = C+ unless cSpRev), then the start speed
    stepperEnable(&a1, true);
    cSpinDirForward = wantForward;
    a1.directionInitialized = false;
    setDir(&a1, wantForward != C_SPIN_REVERSE);
    cSpinLost = true;
    a1.homed = false;
    cSpinFullMs = 0;
    cSpinEncChecked = false;
    cSpinSetRate(min(target, float(max(1L, a1.speedStart))));
    char text[80];
    snprintf(text, sizeof(text), "C spindle start: %.1f rpm %s", fabsf(want), wantForward ? "forward" : "backward");
    cncLog(text);
    return;
  }
  float acc = max(1L, a1.acceleration);
  float rate = cSpinRate;
  if (rate < target) rate = min(target, rate + acc * dt);
  else if (rate > target) rate = max(target, rate - acc * dt);
  if (rate < max(1L, a1.speedStart) && target < rate) {
    // below the start speed on the way down: stop here
    cSpinDetach();
    cncLog("C spindle stopped");
    return;
  }
  if (rate != cSpinRate) cSpinSetRate(rate);
  // the encoder's direction, once at full speed: forward must count up (as the spindle motor's forward)
  if (rate == target && target > 0 && !cSpinEncChecked) {
    if (cSpinFullMs == 0) {
      cSpinFullMs = now;
      cSpinEncAtFull = spindleCountAll;  // firmware 1.67: spindlePosGlobal wraps every turn (a false "other way")
    } else if (now - cSpinFullMs > 1000) {
      cSpinEncChecked = true;
      long d = spindleCountAll - cSpinEncAtFull;
      long expect = lround(fabsf(cSpinRpmNow()) / 60.0f * ENCODER_STEPS_FLOAT);  // counts in 1 s
      if (labs(d) < expect / 4) {
        snprintf(cSpinNote, sizeof(cSpinNote), "C spindle: the encoder hardly counts (%ld of about %ld)", labs(d), expect);
        cncLog(cSpinNote);
      } else if ((d > 0) != cSpinDirForward) {
        snprintf(cSpinNote, sizeof(cSpinNote), "C spindle: the chuck turns the other way to the encoder (setting cSpRev)");
        cncLog(cSpinNote);
      }
    }
  }
}

// /status: "cs":{"on":turning,"want":asked rpm,"rpm":rpm now,"max":cSpMax,"lost":C's angle not exact,"note":...}
String cSpinJson() {
  String note = cSpinNote;
  note.replace("\"", "'");
  return String("{\"on\":") + (cSpinAttached ? 1 : 0) + ",\"want\":" + String(cSpinWantRpm, 1) + ",\"rpm\":" +
      String(cSpinRpmNow(), 1) + ",\"max\":" + String(C_SPIN_MAX_RPM, 0) + ",\"lost\":" + (cSpinLost ? 1 : 0) +
      ",\"note\":\"" + note + "\"}";
}
