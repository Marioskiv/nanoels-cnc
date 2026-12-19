/*
  cnc_parse_test.cpp - checks what the GCODE-mode reader of NanoEls H4 accepts and refuses
  Part of the NanoEls H4 CNC fork: https://github.com/Marioskiv/nanoels-cnc
  Copyright (c) 2026 Marioskiv
  SPDX-License-Identifier: GPL-3.0-or-later
*/
#include "../cnc_core.h"
#include "../cnc_gcode.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <initializer_list>

static int failures = 0, checks = 0;

static void setup(bool cActive, int32_t backlashX) {
  cnc_settings_t s;
  s.stepsPerUnit[0] = 1200; s.stepsPerUnit[1] = 400; s.stepsPerUnit[2] = 91.733333f;
  s.maxRate[0] = 720; s.maxRate[1] = 1500; s.maxRate[2] = 21600;
  s.acceleration[0] = 360000; s.acceleration[1] = 720000; s.acceleration[2] = 2592000;
  s.junctionDeviation = 0.01f; s.timerHz = 20000000;
  cnc_core_settings(&s);
  cnc_machine_t m;
  memset(&m, 0, sizeof(m));
  m.name[0] = 'X'; m.name[1] = 'Z'; m.name[2] = 'C';
  m.active[0] = m.active[1] = true; m.active[2] = cActive;
  m.rotary[2] = true;
  m.backlashSteps[0] = backlashX;
  m.defaultFeed = 120;
  cnc_gc_init(&m);
  cnc_plan_reset();
  cnc_st_reset();
  int32_t z[3] = {0, 0, 0};
  bool n[3] = {false, false, false};
  cnc_gc_sync(z, z, n);
}

static int run(const char* line, char* msg) {
  float dwell = 0;
  static uint32_t lineNo = 0;  // every call a new line (a cycle continues only on the same line)
  return cnc_gc_line(line, ++lineNo, msg, 320, &dwell);
}

static void expect(const char* line, int want, const char* msgPart = NULL) {
  char msg[320];
  int r = run(line, msg);
  checks++;
  if (r != want || (msgPart && !strstr(msg, msgPart))) {
    printf("FAIL \"%s\": got %d \"%s\", want %d%s%s\n", line, r, msg, want, msgPart ? " with " : "", msgPart ? msgPart : "");
    failures++;
  }
}

static int32_t toSteps100k() { return (int32_t)llround(100000 * 91.733333f); }

static void expectPos(int32_t x, int32_t z, int32_t c, const char* what) {
  const int32_t* p = cnc_plan_position();
  checks++;
  if (p[0] != x || p[1] != z || p[2] != c) {
    printf("FAIL %s: planner at %d %d %d, want %d %d %d\n", what, p[0], p[1], p[2], x, z, c);
    failures++;
  }
}

int main() {
  setup(true, 0);
  // accepted, nothing to do
  for (const char* l : {"G21", "G90", "G94", "G17", "G18", "G19", "G40", "G49", "G54", "G61", "G64", "G64 P0.025", "G80",
                        "G8", "G54 G40 G49 G80", "M3 S10000", "M5", "M8", "M9", "T2", "N10", "g21 g90", "S18000 M3"})
    expect(l, CNC_OK);
  expect("G43 H2", CNC_OK, "G43 H");
  expect("%", CNC_OK);    // program start / end mark (Fusion and other posts write it; from a Grbl sender it reaches here)
  expect(" % ", CNC_OK);
  expect("%G0 X1", CNC_ERROR, "unexpected character");
  expect("G18 G1 G49", CNC_OK);  // back to the start modes (the list above set G17 and G80)
  expect("M6 T2", CNC_PAUSE);
  expect("M0", CNC_PAUSE);
  expect("M1", CNC_PAUSE);
  expect("M2", CNC_END);
  expect("M30", CNC_END);
  expect("G4 P1.5", CNC_DWELL);
  // refused
  expect("G2 X1 Z1 I5 F100", CNC_ERROR, "radius to end of arc differs");
  expect("G17 G2 X1 Z1 I1", CNC_ERROR, "X-Z plane");
  expect("G2 X1 Z1 J1", CNC_ERROR, "J word");
  expect("G2 X1 Z1", CNC_ERROR, "without I/K or R");
  expect("G2 X1 Z1 R1 I1", CNC_ERROR, "both R and I/K");
  expect("G1 X1 I1", CNC_ERROR, "without an arc");
  expect("G0 G1 X1", CNC_ERROR, "same modal group");
  expect("G90 G91", CNC_ERROR, "same modal group");
  expect("M3 M5", CNC_ERROR, "same modal group");
  expect("G10 L1 P1 Z2", CNC_ERROR, "only L2 and L20");
  expect("G92", CNC_ERROR, "needs an axis");
  expect("G53 G2 X1 Z1 R1", CNC_ERROR, "G53 only with G0 or G1");
  expect("G80 X1", CNC_ERROR, "G80");
  expect("G76 P1 Z-10 I-1 J0.5 K0.4", CNC_ERROR, "K must be greater than J");
  expect("G1 X1 J1 F100", CNC_ERROR, "J word");
  expect("G71 X1", CNC_ERROR, "without cycles");
  expect("G84 X1 Z-1 R1", CNC_ERROR, "spindle the H4 controls");
  expect("G81 X1 Z-1 R1 F100", CNC_ERROR, "drill along Y");
  expect("G17 G81 X1 R1 F100", CNC_ERROR, "Z value missing");
  expect("G17 G83 X1 Z-1 R1 F100", CNC_ERROR, "Q missing");
  expect("G17 G81 X1 Z-1 R1 P1 F100", CNC_ERROR, "P word without");
  expect("G17 G81 X1 Z3 R1 F100", CNC_ERROR, "R is below");
  // refused as LinuxCNC refuses them (firmware 1.42; found comparing 5000 random programs with rs274)
  expect("G2", CNC_ERROR, "R, I and K all missing");
  expect("G3 F100", CNC_ERROR, "R, I and K all missing");
  expect("G17 G81 F100", CNC_ERROR, "all axes missing");
  expect("G19 G82 F100", CNC_ERROR, "all axes missing");
  expect("G18", CNC_OK);
  expect("G38.2 Z-1", CNC_ERROR, "probing");
  expect("G41 D1", CNC_ERROR, "in computer");
  expect("O100 sub", CNC_ERROR, "O-word");
  expect("G4 P1 X1", CNC_ERROR, "move on one line");
  expect("M6 T1 X1", CNC_ERROR, "move on one line");
  expect("G1 Y5 F100", CNC_ERROR, "no Y axis");
  expect("G1 A5 F100", CNC_ERROR, "no A axis");
  expect("M98 P100", CNC_ERROR, "not supported");
  expect("G4 X1", CNC_ERROR, "needs P");
  expect("G4", CNC_ERROR, "needs P");
  expect("G1 X5 P2", CNC_ERROR, "P word without");
  expect("G1 X#1", CNC_ERROR, "parameters");
  expect("G1 X1 @1", CNC_ERROR, "unexpected character");
  expect("G1 X1.2.3", CNC_ERROR, "bad number");
  expect("G1 X", CNC_ERROR, "without a number");
  expect("G1 X5 F-3", CNC_ERROR, "F must not be negative");
  expect("G1 X5 F0", CNC_ERROR, "F must be positive");
  expectPos(0, 0, 0, "nothing planned by refused lines");

  // moves: the program starts in G1 (old H4 / lathecode lines without G), feed default 120
  expect("X1", CNC_ERROR, "no feed rate");
  expect("F100", CNC_OK);
  expect("X1", CNC_OK);
  expectPos(1200, 0, 0, "X1 without G");
  expect("G0 X2 Z-1 C90", CNC_OK);
  expectPos(2400, -400, 8256, "G0 X2 Z-1 C90");
  expect("G91 X1 Z1", CNC_OK);
  expectPos(3600, 0, 8256, "G91 X1 Z1");
  expect("G90 G20 X1", CNC_OK);
  expectPos(30480, 0, 8256, "G20 X1 = 25.4 mm");
  expect("G20 C10", CNC_OK);
  expectPos(30480, 0, 917, "G20 does not scale C");
  expect("G21 G93 G1 X0 C0", CNC_ERROR, "own F");
  expect("G21 G93 G1 X0 C0 F2", CNC_OK);
  expectPos(0, 0, 0, "G93 move");
  expect("G1 X1", CNC_ERROR, "own F");
  expect("G94", CNC_OK);
  expect("G1 X1", CNC_ERROR, "no feed rate");
  expect("G1 X1 F200", CNC_OK);
  expect("X2", CNC_OK);
  expectPos(2400, 0, 0, "modal feed after F200");

  // C not connected
  setup(false, 0);
  expect("G1 C10 F100", CNC_ERROR, "not connected");

  // backlash: a reversal adds a take-up block, the planner position is the tool's
  setup(true, 100);
  expect("G1 X1 F100", CNC_OK);
  uint8_t used1 = cnc_plan_blocks_used();
  expect("G1 X0", CNC_OK);
  checks++;
  if (cnc_plan_blocks_used() != used1 + 2) { printf("FAIL backlash block not added (%d -> %d)\n", used1, cnc_plan_blocks_used()); failures++; }
  expectPos(0, 0, 0, "after reversal");

  // G32 / G33 threading: nothing planned, the target and lead are handed over, the feed rate stays
  setup(true, 0);
  expect("G1 X1 F150", CNC_OK);
  uint8_t usedT = cnc_plan_blocks_used();
  expect("G32 Z-10 F1.5", CNC_THREAD);
  {
    int32_t t[3]; float lead;
    cnc_gc_thread(t, &lead);
    checks++;
    if (t[0] != 1200 || t[1] != -4000 || t[2] != 0 || lead != 1.5f || cnc_plan_blocks_used() != usedT) {
      printf("FAIL G32 target %d %d %d lead %g\n", t[0], t[1], t[2], lead); failures++;
    }
  }
  expect("G33 X2 Z-12 K2", CNC_THREAD);
  {
    int32_t t[3]; float lead;
    cnc_gc_thread(t, &lead);
    checks++;
    if (t[0] != 2400 || t[1] != -4800 || lead != 2.0f) { printf("FAIL G33 target %d %d lead %g\n", t[0], t[1], lead); failures++; }
  }
  expect("G20 G33 Z-0.5 K0.1", CNC_THREAD);
  {
    int32_t t[3]; float lead;
    cnc_gc_thread(t, &lead);
    checks++;
    if (t[1] != -5080 || lead < 2.539f || lead > 2.541f) { printf("FAIL G33 inch %d lead %g\n", t[1], lead); failures++; }
  }
  expect("G21", CNC_OK);
  expect("G32 Z-10", CNC_ERROR, "needs F");
  expect("G33 Z-10 F1", CNC_ERROR, "needs K");
  expect("G32 Z-10 K1", CNC_ERROR, "K without");
  expect("G32 C10 Z-10 F1", CNC_ERROR, "X and Z only");
  expect("G32 F1", CNC_ERROR, "needs X or Z");
  expect("G32 G1 Z-10 F1", CNC_ERROR, "same modal group");
  // the next plain move still uses F150, not the lead
  cnc_plan_reset();
  {
    int32_t p0[3] = {2400, -5080, 0}, z0[3] = {0, 0, 0};
    bool n0[3] = {false, false, false};
    cnc_gc_sync(p0, z0, n0);
  }
  expect("X0", CNC_OK);
  checks++;
  if (cnc_plan_last_block_minutes() < 2.0f / 150 * 0.99f || cnc_plan_last_block_minutes() > 2.0f / 150 * 1.01f) {
    printf("FAIL feed after G32: %g min\n", cnc_plan_last_block_minutes()); failures++;
  }

  // U / W: incremental X / Z (Fanuc and the CAM lathe posts); in G7 U is a diameter
  setup(true, 0);
  expect("G0 X10 Z5", CNC_OK);
  expect("G1 U-2 W-5 F100", CNC_OK);
  expectPos(8 * 1200, 0, 0, "U-2 W-5");
  expect("G7 G1 U-4", CNC_OK);
  expectPos(6 * 1200, 0, 0, "G7 U-4 = radius -2");
  expect("G8", CNC_OK);
  expect("G1 X1 U1", CNC_ERROR, "X and U");
  expect("G28 U0", CNC_OK);
  expectPos(0, 0, 0, "G28 U0: X home (machine 0), Z stays");
  expect("G96 S200 M3", CNC_OK, "by hand");

  // M48 / M49 / M50: overrides on / off for the following moves, as LinuxCNC (feed AND rapid override);
  // M51 / M52 / M53 cannot be honoured on this machine and are refused
  setup(true, 0);
  auto overridesOn = []() { cnc_modes_t m; cnc_gc_get_modes(&m); return m.overridesEnabled; };
  auto expectOvr = [&](bool want, const char* what) {
    checks++;
    if (overridesOn() != want) { printf("FAIL %s: overrides %s, want %s\n", what, overridesOn() ? "on" : "off", want ? "on" : "off"); failures++; }
  };
  expectOvr(true, "start (M48)");
  expect("M49", CNC_OK); expectOvr(false, "M49");
  expect("M48", CNC_OK); expectOvr(true, "M48");
  expect("M50 P0", CNC_OK); expectOvr(false, "M50 P0");
  expect("M50 P1", CNC_OK); expectOvr(true, "M50 P1");
  expect("M50 P0", CNC_OK); expect("M50", CNC_OK); expectOvr(true, "M50 without P");
  expect("M49", CNC_OK); expect("M2", CNC_END); expectOvr(true, "M2 turns the overrides on again");
  expect("M51", CNC_ERROR, "spindle speed is set by hand");
  expect("M51 P0", CNC_ERROR, "M51");
  expect("M52 P1", CNC_ERROR, "adaptive feed");
  expect("M53", CNC_ERROR, "feed stop");
  expect("M48 M49", CNC_ERROR, "same modal group");
  // the effect on the planned speed: with overrides at 50 % feed and 25 % rapid, a move under M49 keeps its
  // programmed speed (time at the programmed speed is what cnc_plan_take_all() reports, override included)
  auto blockMinutes = [&](const char* setupLine, const char* moveLine) {
    setup(true, 0);
    cnc_set_overrides(50, 25);
    char msg[128];
    run(setupLine, msg);
    run(moveLine, msg);
    float minutes[4];
    int n = cnc_plan_take_all(minutes, 4);
    cnc_set_overrides(100, 100);
    return n > 0 ? minutes[n - 1] : -1.0f;
  };
  struct { const char *pre, *move; float want; const char* what; } ov[] = {
    {"M48", "G1 X10 F100", 0.2f, "feed 50 % under M48"},              // 10 mm at 50 mm/min
    {"M49", "G1 X10 F100", 0.1f, "feed under M49 = programmed"},       // 10 mm at 100 mm/min
    {"M50 P0", "G1 X10 F100", 0.1f, "feed under M50 P0 = programmed"},
    {"M49", "G0 X7.2", 0.01f, "rapid under M49 = full rapid"},          // 7.2 mm at 720 mm/min
    {"M48", "G0 X7.2", 0.04f, "rapid 25 % under M48"},
    {"M49", "G93 G1 X10 F20", 0.05f, "G93 under M49: 1/F"},
    {"M48", "G93 G1 X10 F20", 0.1f, "G93 with feed override 50 %: twice 1/F"},
  };
  for (auto& o : ov) {
    float m = blockMinutes(o.pre, o.move);
    checks++;
    if (fabsf(m - o.want) > 0.0005f) { printf("FAIL %s: %.4f min, want %.4f\n", o.what, m, o.want); failures++; }
  }
  // G94 with a rotary axis, as LinuxCNC: when X or Z moves, F is the speed along X and Z and C turns in the same
  // time; C alone: F in degrees per minute; never faster than an axis allows (C 21600 deg/min here)
  struct { const char* move; float want; const char* what; } rot[] = {
    {"G1 X10 C90 F100", 0.1f, "G94 X with C: time = X length / F"},
    {"G1 X10 Z10 C90 F100", 0.141421f, "G94 X Z with C: time = X-Z length / F"},
    {"G1 C90 F100", 0.9f, "G94 C alone: degrees per minute"},
    {"G1 X10 F100", 0.1f, "G94 X alone: unchanged"},
    {"G1 X1 C3600 F600", 3600.0f / 21600, "G94 X with a long C: limited by the C speed"},
    {"G1 X0.0004 C90 F100", 90.0f / 21600, "G94 X less than a step with C: the X time, limited by the C speed"},
  };
  for (auto& o : rot) {
    float m = blockMinutes("M49 G21 G90 G94", o.move);
    checks++;
    if (fabsf(m - o.want) > 0.0005f * o.want + 1e-6f) { printf("FAIL %s: %.6f min, want %.6f\n", o.what, m, o.want); failures++; }
  }
  {
    // an arc with C (helix about the X-Z plane): its time is the arc length / F, all pieces together
    setup(true, 0);
    char msg[128];
    run("M49 G21 G90 G94 G18", msg);
    float minutes[64], dwell = 0;
    int all = 0, r;
    double sum = 0;
    do {  // a long arc fills the planner: the same line again (CNC_WAIT), as the firmware does
      r = cnc_gc_line("G2 X10 Z0 I5 K0 C90 F100", 9000, msg, sizeof(msg), &dwell);
      int n = cnc_plan_take_all(minutes, 64);
      for (int i = 0; i < n && i < 64; i++) sum += minutes[i];
      all += n;
    } while (r == CNC_WAIT);
    checks++;
    double want = M_PI * 5 / 100;
    if (fabs(sum - want) > 0.002 * want) { printf("FAIL G94 arc with C: %d blocks, %.5f min, want %.5f\n", all, sum, want); failures++; }
  }
  // G93 inverse time (LinuxCNC): a move takes 1/F even when it is shorter than one motor step. Such a move makes no
  // block (the planner needs steps), so its time goes to the next G93 move that steps; a G0 / G94 move drops it.
  // A move slower than 1 unit/min keeps its time too (Grbl's minimum feed rate made it faster than 1/F).
  {
    setup(true, 0);
    char msg[128];
    run("G21 G90 M49", msg);
    run("G93 G1 X0.0004 F600", msg);   // 0.48 step: rounds to 0, no block, 0.1 s kept
    run("G93 G1 X0.0008 F600", msg);   // 0.96 step: 1 step, its block takes 0.1 + 0.1 s
    float minutes[4];
    int n = cnc_plan_take_all(minutes, 4);
    checks++;
    if (n != 1 || fabsf(minutes[0] - 2.0f / 600) > 1e-6f) { printf("FAIL G93 shorter than a step: %d blocks, %.6f min, want 1 block of %.6f\n", n, n ? minutes[0] : -1, 2.0f / 600); failures++; }
    run("G93 G1 X0.0010 F600", msg);   // 1.2 steps: still 1, no block, kept
    run("G0 X1", msg);                  // a rapid drops it
    run("G93 G1 X2 F600", msg);
    n = cnc_plan_take_all(minutes, 4);
    checks++;
    if (n != 2 || fabsf(minutes[1] - 1.0f / 600) > 1e-6f) { printf("FAIL G93 time dropped by G0: %d blocks, last %.6f min, want %.6f\n", n, n > 1 ? minutes[1] : -1, 1.0f / 600); failures++; }
    run("G93 G1 X2.001 F2", msg);       // 1.2 steps in 30 s: 0.002 mm/min, below Grbl's 1 unit/min
    n = cnc_plan_take_all(minutes, 4);
    checks++;
    if (n != 1 || fabsf(minutes[0] - 0.5f) > 1e-4f) { printf("FAIL slow G93: %.4f min, want 0.5\n", n ? minutes[0] : -1); failures++; }
    run("G93 G1 X2.001 F2", msg);       // the same point again: no motion, no time (as a zero-length move)
    run("G93 G1 X3 F600", msg);
    n = cnc_plan_take_all(minutes, 4);
    checks++;
    if (n != 1 || fabsf(minutes[0] - 1.0f / 600) > 1e-6f) { printf("FAIL G93 after a zero-length move: %.6f min, want %.6f\n", n ? minutes[0] : -1, 1.0f / 600); failures++; }
    run("M48 G94", msg);
  }

  // the override change on a line is applied before that line's move (LinuxCNC order): "M49 G1 ..." is not scaled
  {
    float m = blockMinutes("G21", "M49 G1 X10 F100");
    checks++;
    if (fabsf(m - 0.1f) > 0.0005f) { printf("FAIL M49 on the move's line: %.4f min, want 0.1\n", m); failures++; }
  }

  // spindle, coolant, tool: the state a normal controller keeps and reports; the H4 switches none of them, so the
  // first request in a program gets a note (never silently ignored); M2 stops spindle and coolant (as LinuxCNC)
  setup(true, 0);
  expect("M61 Q0 S0", CNC_OK);  // the tool in the spindle and S stay from before (as on a real machine): start from none
  auto modes = []() { cnc_modes_t m; cnc_gc_get_modes(&m); return m; };
  auto expectState = [&](int spin, double s, bool mist, bool flood, int tool, const char* what) {
    cnc_modes_t m = modes();
    checks++;
    if (m.spindle != spin || m.spindleSpeed != s || m.mist != mist || m.flood != flood || m.tool != tool) {
      printf("FAIL %s: M%d S%g mist %d flood %d T%d\n", what, m.spindle, m.spindleSpeed, m.mist, m.flood, m.tool); failures++;
    }
  };
  expectState(5, 0, false, false, 0, "start");
  expect("S12000 M3", CNC_OK, "does not switch the spindle");
  expectState(3, 12000, false, false, 0, "S12000 M3");
  expect("M4", CNC_OK);  // the second request of the program: no new note
  {
    char msg[128]; run("M3 S9000", msg); checks++;
    if (msg[0]) { printf("FAIL second spindle request noted again: %s\n", msg); failures++; }
  }
  expectState(3, 9000, false, false, 0, "M3 S9000");
  {
    // the check before the start (h4.ino cncBenchCheck) reads the program with the same interpreter and then puts the
    // modes back: the one-time notes must come back too, or the running program would no longer say them (1.40)
    cnc_modes_t before = modes();
    char msg[128];
    run("M8", msg);                       // the check gives the note ...
    cnc_gc_set_modes(&before);            // ... and restores
    run("M9", msg);
    run("M8", msg);                       // the program itself reaches M8: the note again
    checks++;
    if (!strstr(msg, "no coolant output")) { printf("FAIL the coolant note after a check before the start: \"%s\"\n", msg); failures++; }
    cnc_gc_set_modes(&before);
  }
  expect("M8", CNC_OK, "no coolant output");
  expect("M7", CNC_OK);
  expectState(3, 9000, true, true, 0, "M7 and M8");
  expect("M9", CNC_OK);
  expectState(3, 9000, false, false, 0, "M9");
  expect("M7 M8", CNC_OK);  // mist and flood on one line, as LinuxCNC allows
  expect("T3", CNC_OK);
  expect("M6", CNC_PAUSE, "put in tool T3");
  expectState(5, 9000, true, true, 3, "after M6 T3 (the spindle stops, as LinuxCNC)");
  expect("M3", CNC_OK);
  expect("M61 Q5", CNC_OK);
  expectState(3, 9000, true, true, 5, "M61 Q5");
  expect("M61", CNC_ERROR, "M61 needs Q");
  expect("T-1", CNC_ERROR, "tool number");
  expect("S-5", CNC_ERROR, "S must not be negative");
  expect("M2", CNC_END);
  expectState(5, 9000, false, false, 5, "M2: spindle and coolant off");
  expect("M0", CNC_PAUSE, "program stop");
  expect("M1", CNC_PAUSE, "optional stop (M1): ON");
  {  // the optional stop switch off: M1 goes on, with a note
    cnc_machine_t m;
    memset(&m, 0, sizeof(m));
    m.name[0] = 'X'; m.name[1] = 'Z'; m.name[2] = 'C';
    m.active[0] = m.active[1] = m.active[2] = true;
    m.rotary[2] = true;
    m.skipOptionalStop = true;
    cnc_gc_set_machine(&m);
    expect("M1", CNC_OK, "skipped");
  }
  {  // the pause for the spindle (firmware 1.24): M3 / M4 that start or reverse it pause, the same again does not;
     // M3 with a move on one line is refused (the move would come before the pause, the router still off)
    cnc_machine_t m;
    memset(&m, 0, sizeof(m));
    m.name[0] = 'X'; m.name[1] = 'Z'; m.name[2] = 'C';
    m.active[0] = m.active[1] = m.active[2] = true;
    m.rotary[2] = true;
    m.pauseOnSpindleStart = true;
    cnc_gc_set_machine(&m);
    expect("M5", CNC_OK);
    expect("S18000 M3", CNC_PAUSE, "switch the spindle / router on by hand (clockwise), then Resume");
    expect("M3", CNC_OK);                      // already on: no second pause
    expect("G0 X5 M3", CNC_OK);                // already on: a move with it is fine
    expect("M4", CNC_PAUSE, "counter-clockwise");  // reversed
    expect("M5", CNC_OK);
    expect("G0 X10 M3", CNC_ERROR, "put M3 / M4 on its own line");
    expect("M3", CNC_PAUSE, "then Resume");    // the refused line changed nothing: M3 still starts it
    expect("M5", CNC_OK);
    m.pauseOnSpindleStart = false;             // off (or the spindle encoder pause on): a note only, as before
    cnc_gc_set_machine(&m);
    expect("G0 X10 M3", CNC_OK);
    expect("M5", CNC_OK);
  }

  // soft limits (after Home All): a line that would leave them is refused before anything moves, the position stays
  {
    setup(true, 0);
    cnc_machine_t m;
    memset(&m, 0, sizeof(m));
    m.name[0] = 'X'; m.name[1] = 'Z'; m.name[2] = 'C';
    m.active[0] = m.active[1] = m.active[2] = true;
    m.rotary[2] = true;
    m.checkLimits = true;
    m.minSteps[0] = 0;           m.maxSteps[0] = 100 * 1200;  // X 0 ... 100 mm
    m.minSteps[1] = -50 * 400;   m.maxSteps[1] = 10 * 400;    // Z -50 ... 10 mm
    m.minSteps[2] = INT32_MIN;   m.maxSteps[2] = INT32_MAX;   // C unlimited
    m.arcTolerance = 0.002f;
    cnc_gc_set_machine(&m);
    expect("G21 G90 G18 G0 X50 Z0", CNC_OK);
    expectPos(50 * 1200, 0, 0, "inside the limits");
    expect("G0 X120", CNC_ERROR, "outside the limits");
    expect("G1 Z-60 F100", CNC_ERROR, "outside the limits");
    expect("G0 X-1", CNC_ERROR, "outside the limits");
    expectPos(50 * 1200, 0, 0, "refused moves did not move");
    expect("G2 X50 Z0 I0 K30 F100", CNC_ERROR, "arc goes outside");  // a full circle of radius 30 reaches X 80 and Z 30 > 10
    expectPos(50 * 1200, 0, 0, "refused arc did not move");
    expect("G0 C100000", CNC_OK);  // C has no limits here
    expect("G0 X100 Z10", CNC_OK);  // exactly on the limits
    expectPos(100 * 1200, 10 * 400, toSteps100k(), "on the limits");
  }

  {  // an operator message (MSG, ...) before a tool change or a stop is said there, once (firmware 1.69)
    setup(true, 0);
    cnc_gc_comment(" Wrap G-code - an ordinary comment ");
    expect("T4 M6", CNC_PAUSE, "put in tool T4, touch off Z, then ON / Resume");
    const char* wrapMsg = " MSG, T4 D6.000: touch off X on a measured diameter with the tool end: X = diameter/2. Touch "
                          "off Z on the stock end with the tool side: Z 64.000 = 61.000 + radius 3.000 ";
    cnc_gc_comment(wrapMsg);
    checks++;
    if (strncmp(cnc_gc_pending_msg(), "T4 D6.000:", 10) != 0) { printf("FAIL the message is kept: \"%s\"\n", cnc_gc_pending_msg()); failures++; }
    expect("M6 T4", CNC_PAUSE, "tool change: put in tool T4, then: T4 D6.000: touch off X on a measured diameter");
    cnc_gc_comment(wrapMsg);  // the whole message, to its end
    expect("M6 T4", CNC_PAUSE, "Z 64.000 = 61.000 + radius 3.000; ON / Resume");
    expect("M6 T5", CNC_PAUSE, "put in tool T5, touch off Z, then ON / Resume");  // said once only
    cnc_gc_comment("msg,check the clamp\r");
    expect("M0", CNC_PAUSE, "program stop (M0): check the clamp; ON / Resume goes on");
    expect("M0", CNC_PAUSE, "program stop (M0): ON / Resume goes on");
    cnc_gc_comment("MSG, left from a stopped program");
    cnc_gc_reset_modes();  // a new program starts
    expect("M6 T6", CNC_PAUSE, "put in tool T6, touch off Z, then ON / Resume");
    char longMsg[400];
    memset(longMsg, 'a', sizeof(longMsg));
    memcpy(longMsg, "MSG,", 4);
    longMsg[sizeof(longMsg) - 1] = '\0';
    cnc_gc_comment(longMsg);
    checks++;
    if (strlen(cnc_gc_pending_msg()) != CNC_GC_MSG_MAX - 1) { printf("FAIL a long message is cut\n"); failures++; }
    expect("M6 T7", CNC_PAUSE, "put in tool T7, then: aaaa");
  }

  printf("parse: %d checks, %d failures\n", checks, failures);
  return failures ? 1 : 0;
}
