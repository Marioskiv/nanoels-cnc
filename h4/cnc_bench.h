/*
  cnc_bench.h - self-test of the GCODE mode of NanoEls H4: can the controller read and plan a program fast enough?
  Part of the NanoEls H4 CNC fork: https://github.com/Marioskiv/nanoels-cnc
  Copyright (c) 2026 Marioskiv
  SPDX-License-Identifier: GPL-3.0-or-later (it is built together with cnc_core, derived from Grbl)

  The program goes through the interpreter and the planner exactly as when it runs, but every planned block is
  taken out at once instead of being executed (nothing moves). Two numbers come out:
    - how many blocks per second this controller plans (measured: CPU time of the interpreter and planner);
    - how many the program needs: the most blocks that fall in any stretch of CNC_BENCH_WINDOW blocks, at their
      programmed speeds (the planner holds 64 blocks, so a short burst of tiny blocks is absorbed, a long one not).
  If the program needs more than the controller gives, the machine slows down (the step buffer runs empty); the
  position stays exact. No Arduino dependency: the same test runs on a PC (test/cnc_bench_pc.cpp).
*/
#pragma once
#include "cnc_gcode.h"
#include <stddef.h>
#include <stdint.h>

#define CNC_BENCH_WINDOW 32

typedef struct {
  uint32_t lines;            // program lines read
  uint32_t blocks;           // planner blocks (an arc gives many)
  double programMinutes;     // sum of the block times at their programmed speeds (no acceleration)
  double minutes;            // the estimate (firmware 1.49): every block as the step generator runs it, with the
                             // acceleration and the look-ahead, plus the dwells (G4, cycles); pauses for the operator
                             // (M0 / M6 / M3) are not in it
  double dwellSeconds;       // of that, the dwells
  int32_t minSteps[3], maxSteps[3];  // where the tool goes: lowest / highest position of each axis (steps, as the
                             // planner counts them; the start position included)
  double busyUs;             // time spent in the interpreter and planner (yields not counted)
  double neededPerSecond;    // most blocks per second the program asks for (over CNC_BENCH_WINDOW blocks)
  uint32_t neededAtLine;     // where that is
  uint32_t stopLine;         // 0, or the line where the test stopped (error, threading)
  char stopReason[96];
  // what the operator should know before the start (the interpreter's notes, which it gives again when it gets there):
  uint32_t waits;            // times the program waits for the operator (M0 / M1 / M6, M3 switching the router on)
  uint32_t waitLine;         // the first one, and why
  char waitReason[CNC_GC_MSG_MAX + 64];
  uint32_t notes;            // lines with a note that do not wait (G43 H, G96, M7 / M8, the spindle not switched)
  uint32_t noteLine;         // the first one, a G43 H before any other (tool lengths are not stored: touch off Z)
  char note[CNC_GC_MSG_MAX + 64];
} cnc_bench_t;

// nowUs: a clock in microseconds; yield: called now and then (the firmware lets other tasks run), not timed.
// The interpreter's position, modes and offsets change: the caller restores them afterwards.
void cnc_bench_run(const char* text, size_t length, cnc_bench_t* result, uint64_t (*nowUs)(), void (*yield)());

// One line of a stored program from pos, as the firmware reads it: ( ) and ; comments removed, blanks around trimmed;
// returns the position after its '\n'. Lines are numbered by their '\n' (as Test and the running program count them).
// unclosed: the line has a "(" without its ")" (a program with one is refused, 1.75).
// Every comment of the line goes to cnc_gc_comment() (an operator message "(MSG, ...)" is said at the next pause).
size_t cnc_bench_line(const char* text, size_t length, size_t pos, char* out, size_t outSize, size_t* outLen,
                      bool* unclosed = 0);
