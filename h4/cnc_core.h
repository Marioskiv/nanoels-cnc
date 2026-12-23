/*
  cnc_core.h - motion planner and step generator for the GCODE mode of NanoEls H4
  Part of the NanoEls H4 CNC fork: https://github.com/Marioskiv/nanoels-cnc

  Ported from Grbl 1.1 (planner.c, stepper.c):
    Copyright (c) 2011-2016 Sungeun K. Jeon for Gnea Research LLC
    Copyright (c) 2009-2011 Simen Svale Skogsrud
    Copyright (c) 2011 Jens Geisler
  Adapted for the ESP32-S3 and for X / Z / C axes:
    Copyright (c) 2026 Marioskiv

  This program is free software: you can redistribute it and/or modify it under the terms of the
  GNU General Public License as published by the Free Software Foundation, either version 3 of the
  License, or (at your option) any later version. This program is distributed in the hope that it
  will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
  FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.
  SPDX-License-Identifier: GPL-3.0-or-later

  This file has no Arduino dependency so that it can be compiled and tested on a PC.
*/
#pragma once
#include <stdint.h>
#include <stdbool.h>

#ifndef CNC_ISR_ATTR
#define CNC_ISR_ATTR
#endif

// Axis indexes. Units: X and Z in mm, C in degrees (as in the H4 firmware: 1 mm = 1 degree).
#define CNC_N_AXIS 3
#define CNC_X 0
#define CNC_Z 1
#define CNC_C 2

#define CNC_BLOCK_BUFFER_SIZE 64     // planner blocks (look-ahead)
#define CNC_SEGMENT_BUFFER_SIZE 128  // step segments (a segment never spans two blocks: room for many short ones)
#define CNC_SEGMENT_AHEAD_S 0.1      // the step generator prepares this much motion ahead, whatever the block
                                     // length: covers pauses of the feeding task, and a hold or an override takes
                                     // effect after at most this time
#define CNC_ACCELERATION_TICKS_PER_SECOND 100
// Lowest planned speed, units/min. Grbl uses 1.0, but then a G93 move asked to take longer (a step every few tenths
// of a second, or the time of moves too short for a step added to the next one) runs faster than 1/F. At 0.001 a
// 1200 steps/mm axis makes a step every 50 s, within the step generator's period cap (200 s); only a move slower
// than that still runs faster than asked.
#define CNC_MINIMUM_FEED_RATE 0.001f
#define CNC_MINIMUM_JUNCTION_SPEED 0.0f
#define CNC_SOME_LARGE_VALUE 1.0E+38f
// largest speed jump of one axis at a corner, as its acceleration x this time (minutes): one step segment (10 ms)
#define CNC_JUNCTION_AXIS_JUMP_MIN (1.0f / (CNC_ACCELERATION_TICKS_PER_SECOND * 60.0f))

// Block conditions
#define CNC_COND_RAPID 0x01        // G0: moves at the rapid rate of the axes
#define CNC_COND_INVERSE_TIME 0x02 // G93: feed is 1/minutes for the whole block
#define CNC_COND_BACKLASH 0x04     // takes up backlash: the motor moves, the tool does not
#define CNC_COND_NO_OVERRIDE 0x08  // M49 / M50 P0: the feed and rapid overrides do not apply to this block
#define CNC_COND_EXACT_STOP 0x10   // G61.1: the motion stops completely at the end of this block

typedef struct {
  float stepsPerUnit[CNC_N_AXIS];  // steps per mm (X, Z) or per degree (C)
  float maxRate[CNC_N_AXIS];       // units/min
  float acceleration[CNC_N_AXIS];  // units/min^2
  float junctionDeviation;         // mm, as in Grbl ($11)
  uint32_t timerHz;                // step timer clock
} cnc_settings_t;

typedef struct {
  // Fields used by the step segment generator
  uint32_t steps[CNC_N_AXIS];
  uint32_t step_event_count;
  uint8_t direction_bits;          // bit i set = axis i moves negative
  uint8_t condition;

  // Fields used by the motion planner
  float entry_speed_sqr;
  float max_entry_speed_sqr;
  float acceleration;
  float millimeters;               // remaining length of the block (units)
  float max_junction_speed_sqr;
  float rapid_rate;
  float programmed_rate;
  uint32_t line;                   // source line, for reports
} cnc_block_t;

// What the step interrupt has to output on one tick.
typedef struct {
  uint8_t step;      // bit i = step axis i now
  uint8_t dirNeg;    // bit i = axis i direction negative (valid for the stepped axes)
  uint8_t motorOnly; // bit i set: the step of axis i takes up backlash (its motor position changes, its tool position
                     // does not)
  uint32_t period;   // timer ticks until the next call
} cnc_tick_t;

// ---- settings
void cnc_core_settings(const cnc_settings_t* s);
const cnc_settings_t* cnc_core_get_settings();

// ---- planner
void cnc_plan_reset();                                  // empties everything and sets the position
void cnc_plan_sync_position(const int32_t steps[CNC_N_AXIS]);
bool cnc_plan_buffer_line(const int32_t target[CNC_N_AXIS], float feed, uint8_t condition, uint32_t line);
extern void (*cnc_plan_trace)(const int32_t target[CNC_N_AXIS], uint32_t line);  // tests: every line target
// tests: the step generator starts (start = true) or finishes a block, at this speed (units/min)
extern void (*cnc_st_block_event)(uint32_t line, uint8_t condition, bool start, float speed);
bool cnc_plan_buffer_backlash(int axis, int32_t steps, bool negative, uint32_t line);
uint8_t cnc_plan_blocks_free();
uint8_t cnc_plan_blocks_used();
const int32_t* cnc_plan_position();
float cnc_plan_last_block_minutes();
// Self-test: takes out every planned block as if executed at once; minutes[] = time of each at its programmed speed
int cnc_plan_take_all(float* minutes, int max);  // time of the last block at its programmed speed (for reports)
// The time estimate before a start (firmware 1.49): takes the oldest planned blocks out as if executed, leaving `keep`
// in the planner for its look-ahead (0 = all: the motion stops after the last). Each with its time as the step
// generator runs it: from its planned entry speed, with its acceleration, up to its speed, down to the next block's
// entry speed (0 after the last) - the same trapezoid; and what it moves, so that the caller can follow the position.
typedef struct {
  float nominalMinutes;            // at its programmed speed (no acceleration)
  float minutes;                   // with the acceleration
  int32_t delta[CNC_N_AXIS];       // steps it moves (a backlash take-up block moves the motor only: condition)
  uint8_t condition;
  uint32_t line;
} cnc_taken_t;
int cnc_plan_take_timed(cnc_taken_t* out, int max, int keep);

// ---- step segment generator (call often from a task)
void cnc_st_reset();
void cnc_st_prep_buffer();
bool cnc_st_busy();               // steps are queued or being executed
float cnc_st_realtime_rate();     // units/min of the segment being prepared
uint32_t cnc_st_current_line();
uint32_t cnc_st_underruns();      // times the step buffer ran empty while motion was queued (should stay 0)

// ---- overrides (Grbl 1.1): feed 10-200 %, rapids 100 / 50 / 25 %. Call from the planner's task.
#define CNC_FEED_OVERRIDE_MIN 10
#define CNC_FEED_OVERRIDE_MAX 200
void cnc_set_overrides(uint8_t feed, uint8_t rapid);
uint8_t cnc_feed_override();
uint8_t cnc_rapid_override();
// ---- feed hold
void cnc_hold_start();            // decelerate to a stop inside the planned path
bool cnc_hold_complete();         // the hold has stopped all motion
void cnc_hold_resume();           // continue the program after a completed hold
bool cnc_hold_active();

// ---- jog: every axis on its own, as LinuxCNC's jog (each axis its own planner, simple_tp): its speed goes to the
// wanted one with its own acceleration, whatever the other axes do; it brakes in time for its soft limits and takes up
// its backlash when it reverses, quickly whatever the wanted speed; the tool then starts at the wanted one (1.78)
// (firmware 1.47; before, the app's jog was one straight move through the planner, as
// Grbl's $J=, and the axes slowed or sped up together when one of them changed). Steps come from the same step
// interrupt as a program's. Start only when nothing is queued (cnc_st_busy() false); cnc_hold_start() brakes every axis
// to a stop (cnc_hold_complete() then true) and cnc_st_reset() / cnc_plan_reset() end it.
typedef struct {
  int32_t pos[CNC_N_AXIS];       // tool position, steps
  int32_t slack[CNC_N_AXIS];     // backlash not taken up: tool - motor position, 0 (last moved up) ... backlash
  int32_t backlash[CNC_N_AXIS];  // steps, 0 = none
  int32_t lo[CNC_N_AXIS];        // soft limits of the tool position, steps (INT32_MIN / INT32_MAX = none)
  int32_t hi[CNC_N_AXIS];
} cnc_jog_axes_t;
void cnc_jog_start(const cnc_jog_axes_t* axes);
void cnc_jog_target(const float speed[CNC_N_AXIS]);  // wanted speeds, units/min, signed (limited to each axis's rate)
bool cnc_jog_on();
void cnc_jog_speeds(float speed[CNC_N_AXIS]);        // the speeds now (of the motion being prepared), units/min

// ---- step interrupt: called by the timer, fills out and returns true if a tick was executed
bool cnc_isr(cnc_tick_t* out);
