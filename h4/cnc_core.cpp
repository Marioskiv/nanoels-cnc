/*
  cnc_core.cpp - motion planner and step generator for the GCODE mode of NanoEls H4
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

  Differences from Grbl: three axes (X, Z, C) instead of X, Y, Z; a 32-bit step timer, so no
  prescaler and no 16-bit limit; backlash take-up blocks; no spindle, laser, parking, homing or
  probing; feed / rapid overrides as Grbl 1.1, switched off per block by M49 / M50 P0 (as LinuxCNC);
  G61.1 exact stop per block. The planner and the segment generator run in one task; the interrupt only
  reads the segment buffer, exactly as in Grbl. On the dual-core ESP32 the hand-over of a segment
  is fenced with a memory barrier.
*/
#ifdef ARDUINO
#include <Arduino.h>
#define CNC_ISR_ATTR IRAM_ATTR
#endif
#include "cnc_core.h"
#include <math.h>
#include <string.h>

#define CNC_BARRIER() __sync_synchronize()

static cnc_settings_t settings;

// ============================================================================ planner

static cnc_block_t block_buffer[CNC_BLOCK_BUFFER_SIZE];
static uint8_t block_buffer_tail;     // block executed now
static uint8_t block_buffer_head;     // next block to be written
static uint8_t next_buffer_head;
static uint8_t block_buffer_planned;  // first block after the optimally planned ones

typedef struct {
  int32_t position[CNC_N_AXIS];       // planner position of the tool, steps
  float previous_unit_vec[CNC_N_AXIS];
  float previous_nominal_speed;
  bool previous_was_backlash;
  bool previous_exact_stop;           // G61.1: the previous block ends at rest
} planner_t;
static planner_t pl;
static float last_block_minutes;  // length / nominal speed of the last planned block (no acceleration)

static void st_update_plan_block_parameters();

static uint8_t plan_next_block_index(uint8_t i) { i++; return i == CNC_BLOCK_BUFFER_SIZE ? 0 : i; }
static uint8_t plan_prev_block_index(uint8_t i) { if (i == 0) i = CNC_BLOCK_BUFFER_SIZE; return i - 1; }

static float convert_delta_vector_to_unit_vector(float* vector) {
  float magnitude = 0.0f;
  for (int i = 0; i < CNC_N_AXIS; i++) magnitude += vector[i] * vector[i];
  magnitude = sqrtf(magnitude);
  float inv = 1.0f / magnitude;
  for (int i = 0; i < CNC_N_AXIS; i++) vector[i] *= inv;
  return magnitude;
}

// Largest value along the unit vector that keeps every axis within its own limit.
static float limit_value_by_axis_maximum(const float* max_value, const float* unit_vec) {
  float limit = CNC_SOME_LARGE_VALUE;
  for (int i = 0; i < CNC_N_AXIS; i++) {
    if (unit_vec[i] != 0.0f) {
      float v = fabsf(max_value[i] / unit_vec[i]);
      if (v < limit) limit = v;
    }
  }
  return limit;
}

void cnc_core_settings(const cnc_settings_t* s) { settings = *s; }
const cnc_settings_t* cnc_core_get_settings() { return &settings; }

// See Grbl planner.c for the full description of the two-pass plan.
static void planner_recalculate() {
  uint8_t block_index = plan_prev_block_index(block_buffer_head);
  if (block_index == block_buffer_planned) return;

  float entry_speed_sqr;
  cnc_block_t* next;
  cnc_block_t* current = &block_buffer[block_index];

  // The last block always ends at rest.
  current->entry_speed_sqr = fminf(current->max_entry_speed_sqr, 2 * current->acceleration * current->millimeters);

  block_index = plan_prev_block_index(block_index);
  if (block_index == block_buffer_planned) {
    if (block_index == block_buffer_tail) st_update_plan_block_parameters();
  } else {
    while (block_index != block_buffer_planned) {
      next = current;
      current = &block_buffer[block_index];
      block_index = plan_prev_block_index(block_index);
      if (block_index == block_buffer_tail) st_update_plan_block_parameters();
      if (current->entry_speed_sqr != current->max_entry_speed_sqr) {
        entry_speed_sqr = next->entry_speed_sqr + 2 * current->acceleration * current->millimeters;
        current->entry_speed_sqr = entry_speed_sqr < current->max_entry_speed_sqr ? entry_speed_sqr : current->max_entry_speed_sqr;
      }
    }
  }

  next = &block_buffer[block_buffer_planned];
  block_index = plan_next_block_index(block_buffer_planned);
  while (block_index != block_buffer_head) {
    current = next;
    next = &block_buffer[block_index];
    if (current->entry_speed_sqr < next->entry_speed_sqr) {
      entry_speed_sqr = current->entry_speed_sqr + 2 * current->acceleration * current->millimeters;
      if (entry_speed_sqr < next->entry_speed_sqr) {
        next->entry_speed_sqr = entry_speed_sqr;
        block_buffer_planned = block_index;
      }
    }
    if (next->entry_speed_sqr == next->max_entry_speed_sqr) block_buffer_planned = block_index;
    block_index = plan_next_block_index(block_index);
  }
}

static void plan_reset_buffer() {
  block_buffer_tail = 0;
  block_buffer_head = 0;
  next_buffer_head = 1;
  block_buffer_planned = 0;
}

void cnc_plan_reset() {
  memset(&pl, 0, sizeof(pl));
  plan_reset_buffer();
}

void cnc_plan_sync_position(const int32_t steps[CNC_N_AXIS]) {
  for (int i = 0; i < CNC_N_AXIS; i++) pl.position[i] = steps[i];
}

const int32_t* cnc_plan_position() { return pl.position; }
float cnc_plan_last_block_minutes() { return last_block_minutes; }

static void plan_discard_current_block() {
  if (block_buffer_head != block_buffer_tail) {
    uint8_t block_index = plan_next_block_index(block_buffer_tail);
    if (block_buffer_tail == block_buffer_planned) block_buffer_planned = block_index;
    block_buffer_tail = block_index;
  }
}


static cnc_block_t* plan_get_current_block() {
  if (block_buffer_head == block_buffer_tail) return NULL;
  return &block_buffer[block_buffer_tail];
}

static float plan_get_exec_block_exit_speed_sqr() {
  uint8_t block_index = plan_next_block_index(block_buffer_tail);
  if (block_index == block_buffer_head) return 0.0f;
  return block_buffer[block_index].entry_speed_sqr;
}

uint8_t cnc_plan_blocks_free() {
  if (block_buffer_head >= block_buffer_tail) return (CNC_BLOCK_BUFFER_SIZE - 1) - (block_buffer_head - block_buffer_tail);
  return block_buffer_tail - block_buffer_head - 1;
}

uint8_t cnc_plan_blocks_used() {
  if (block_buffer_head >= block_buffer_tail) return block_buffer_head - block_buffer_tail;
  return CNC_BLOCK_BUFFER_SIZE - (block_buffer_tail - block_buffer_head);
}

// Overrides in percent, as Grbl 1.1: the feed of every feed move (G1-G3, G93, G95) and the speed of rapids.
static uint8_t feed_override = 100;
static uint8_t rapid_override = 100;

static float plan_compute_profile_nominal_speed(const cnc_block_t* block) {
  float nominal_speed = block->programmed_rate;
  if (block->condition & CNC_COND_NO_OVERRIDE) {  // M49 / M50 P0, as LinuxCNC: neither feed nor rapid override
    if (!(block->condition & CNC_COND_RAPID) && nominal_speed > block->rapid_rate) nominal_speed = block->rapid_rate;
  } else if (block->condition & CNC_COND_RAPID) {
    nominal_speed *= 0.01f * rapid_override;
  } else {
    if (!(block->condition & CNC_COND_BACKLASH)) nominal_speed *= 0.01f * feed_override;
    if (nominal_speed > block->rapid_rate) nominal_speed = block->rapid_rate;
  }
  return nominal_speed > CNC_MINIMUM_FEED_RATE ? nominal_speed : CNC_MINIMUM_FEED_RATE;
}

static void plan_compute_profile_parameters(cnc_block_t* block, float nominal_speed, float prev_nominal_speed) {
  block->max_entry_speed_sqr = nominal_speed > prev_nominal_speed ? prev_nominal_speed * prev_nominal_speed : nominal_speed * nominal_speed;
  if (block->max_entry_speed_sqr > block->max_junction_speed_sqr) block->max_entry_speed_sqr = block->max_junction_speed_sqr;
}

// The self-test (and the PC tests): every planned block leaves the planner as if it had been executed at once.
// Gives the time of each one at its programmed speed, in minutes. Only when no motion is being executed.
int cnc_plan_take_all(float* minutes, int max) {
  int n = 0;
  while (block_buffer_head != block_buffer_tail) {
    cnc_block_t* block = &block_buffer[block_buffer_tail];
    if (n < max) minutes[n] = block->millimeters / plan_compute_profile_nominal_speed(block);
    n++;
    plan_discard_current_block();
  }
  return n;
}

// Time of one block in minutes with the acceleration: entry speed v0 (planned), up to its nominal speed, down to v1.
static float plan_block_minutes(const cnc_block_t* b, float exit_speed_sqr) {
  float L = b->millimeters, a = b->acceleration;
  if (L <= 0.0f) return 0.0f;
  float vn = plan_compute_profile_nominal_speed(b);
  float v0 = sqrtf(b->entry_speed_sqr), v1 = sqrtf(exit_speed_sqr);
  if (v0 > vn) v0 = vn;
  if (v1 > vn) v1 = vn;
  if (a <= 0.0f || vn <= 0.0f) return vn > 0.0f ? L / vn : 0.0f;
  float da = (vn * vn - v0 * v0) / (2.0f * a), dd = (vn * vn - v1 * v1) / (2.0f * a);
  if (da + dd <= L) return (vn - v0) / a + (vn - v1) / a + (L - da - dd) / vn;  // trapezoid
  float vp = sqrtf(a * L + 0.5f * (v0 * v0 + v1 * v1));                         // triangle: no cruise
  if (vp < v0 || vp < v1) return 2.0f * L / (v0 + v1 > 0.0f ? v0 + v1 : vn);
  return (vp - v0) / a + (vp - v1) / a;
}

int cnc_plan_take_timed(cnc_taken_t* out, int max, int keep) {
  int n = 0;
  while (n < max && cnc_plan_blocks_used() > (uint8_t)keep) {
    cnc_block_t* block = &block_buffer[block_buffer_tail];
    uint8_t next = plan_next_block_index(block_buffer_tail);
    float exit_sqr = next != block_buffer_head ? block_buffer[next].entry_speed_sqr : 0.0f;
    cnc_taken_t* t = &out[n];
    t->nominalMinutes = block->millimeters / plan_compute_profile_nominal_speed(block);
    t->minutes = plan_block_minutes(block, exit_sqr);
    for (int i = 0; i < CNC_N_AXIS; i++) t->delta[i] = (block->direction_bits & (1 << i)) ? -(int32_t)block->steps[i] : (int32_t)block->steps[i];
    t->condition = block->condition;
    t->line = block->line;
    n++;
    plan_discard_current_block();
  }
  return n;
}

// Adds a block that moves from the planner position by delta_steps. The caller checks that a block is free.
static bool plan_buffer_steps(const int32_t delta_steps[CNC_N_AXIS], float feed, uint8_t condition, uint32_t line) {
  cnc_block_t* block = &block_buffer[block_buffer_head];
  memset(block, 0, sizeof(cnc_block_t));
  block->condition = condition;
  block->line = line;

  float unit_vec[CNC_N_AXIS];
  for (int idx = 0; idx < CNC_N_AXIS; idx++) {
    int32_t d = delta_steps[idx];
    block->steps[idx] = d < 0 ? (uint32_t)(-d) : (uint32_t)d;
    if (block->steps[idx] > block->step_event_count) block->step_event_count = block->steps[idx];
    unit_vec[idx] = d / settings.stepsPerUnit[idx];
    if (d < 0) block->direction_bits |= (1 << idx);
  }
  if (block->step_event_count == 0) return false;

  block->millimeters = convert_delta_vector_to_unit_vector(unit_vec);
  block->acceleration = limit_value_by_axis_maximum(settings.acceleration, unit_vec);
  block->rapid_rate = limit_value_by_axis_maximum(settings.maxRate, unit_vec);

  if (condition & (CNC_COND_RAPID | CNC_COND_BACKLASH)) {
    block->programmed_rate = block->rapid_rate;
  } else {
    block->programmed_rate = feed;
    if (condition & CNC_COND_INVERSE_TIME) block->programmed_rate *= block->millimeters;
  }

  if (block_buffer_head == block_buffer_tail || pl.previous_was_backlash || pl.previous_exact_stop) {
    // Starts from rest. Also after a backlash take-up: the motor stops when the slack is taken up, so
    // the carriage is not hit at speed, then the move accelerates normally. And after a G61.1 block (exact
    // stop, as LinuxCNC: every move of that mode ends at rest).
    block->entry_speed_sqr = 0.0f;
    block->max_junction_speed_sqr = 0.0f;
  } else {
    // Junction speed by the centripetal acceleration of a circle "junction deviation" away from the corner.
    float junction_unit_vec[CNC_N_AXIS];
    float junction_cos_theta = 0.0f;
    for (int idx = 0; idx < CNC_N_AXIS; idx++) {
      junction_cos_theta -= pl.previous_unit_vec[idx] * unit_vec[idx];
      junction_unit_vec[idx] = unit_vec[idx] - pl.previous_unit_vec[idx];
    }
    if (junction_cos_theta > 0.999999f) {
      block->max_junction_speed_sqr = CNC_MINIMUM_JUNCTION_SPEED * CNC_MINIMUM_JUNCTION_SPEED;
    } else if (junction_cos_theta < -0.999999f) {
      block->max_junction_speed_sqr = CNC_SOME_LARGE_VALUE;
    } else {
      convert_delta_vector_to_unit_vector(junction_unit_vec);
      float junction_acceleration = limit_value_by_axis_maximum(settings.acceleration, junction_unit_vec);
      float sin_theta_d2 = sqrtf(0.5f * (1.0f - junction_cos_theta));
      float v = (junction_acceleration * settings.junctionDeviation * sin_theta_d2) / (1.0f - sin_theta_d2);
      block->max_junction_speed_sqr = v > CNC_MINIMUM_JUNCTION_SPEED * CNC_MINIMUM_JUNCTION_SPEED ? v : CNC_MINIMUM_JUNCTION_SPEED * CNC_MINIMUM_JUNCTION_SPEED;
    }
    // At the corner every axis changes its speed at once by v * |change of its share of the direction|. Grbl's
    // junction deviation works on the direction of all axes together, where C degrees count as mm: a fast C hides a
    // reversal of X or Z, which then jumped by ~2 mm/s (twice the acceleration over 20 ms). Each axis may jump by at
    // most what the step generator itself changes in one segment while accelerating (its acceleration x 10 ms).
    for (int idx = 0; idx < CNC_N_AXIS; idx++) {
      float du = fabsf(unit_vec[idx] - pl.previous_unit_vec[idx]);
      if (du <= 0.0f) continue;
      float vmax = settings.acceleration[idx] * CNC_JUNCTION_AXIS_JUMP_MIN / du;
      if (vmax * vmax < block->max_junction_speed_sqr) block->max_junction_speed_sqr = vmax * vmax;
    }
  }

  float nominal_speed = plan_compute_profile_nominal_speed(block);
  last_block_minutes = block->millimeters / nominal_speed;
  plan_compute_profile_parameters(block, nominal_speed, pl.previous_nominal_speed);
  pl.previous_nominal_speed = nominal_speed;
  memcpy(pl.previous_unit_vec, unit_vec, sizeof(unit_vec));
  pl.previous_was_backlash = (condition & CNC_COND_BACKLASH) != 0;
  pl.previous_exact_stop = (condition & CNC_COND_EXACT_STOP) != 0;

  block_buffer_head = next_buffer_head;
  next_buffer_head = plan_next_block_index(block_buffer_head);
  planner_recalculate();
  return true;
}

void (*cnc_plan_trace)(const int32_t target[CNC_N_AXIS], uint32_t line) = 0;
void (*cnc_st_block_event)(uint32_t line, uint8_t condition, bool start, float speed) = 0;

bool cnc_plan_buffer_line(const int32_t target[CNC_N_AXIS], float feed, uint8_t condition, uint32_t line) {
  if (cnc_plan_trace) cnc_plan_trace(target, line);
  int32_t delta[CNC_N_AXIS];
  for (int i = 0; i < CNC_N_AXIS; i++) delta[i] = target[i] - pl.position[i];
  if (!plan_buffer_steps(delta, feed, condition & ~CNC_COND_BACKLASH, line)) return false;
  for (int i = 0; i < CNC_N_AXIS; i++) pl.position[i] = target[i];
  return true;
}

bool cnc_plan_buffer_backlash(int axis, int32_t steps, bool negative, uint32_t line) {
  int32_t delta[CNC_N_AXIS] = {0, 0, 0};
  delta[axis] = negative ? -steps : steps;
  return plan_buffer_steps(delta, 0.0f, CNC_COND_BACKLASH, line);  // the planner position does not change
}

// Re-plans the buffer from the block being executed (after a feed hold, or when an override changed).
static void plan_cycle_reinitialize() {
  st_update_plan_block_parameters();
  block_buffer_planned = block_buffer_tail;
  planner_recalculate();
}

// The nominal speeds changed (override): new speed limits for every planned block, as Grbl's
// plan_update_velocity_profile_parameters().
static void plan_update_velocity_profile_parameters() {
  uint8_t block_index = block_buffer_tail;
  float prev_nominal_speed = CNC_SOME_LARGE_VALUE;
  while (block_index != block_buffer_head) {
    cnc_block_t* block = &block_buffer[block_index];
    float nominal_speed = plan_compute_profile_nominal_speed(block);
    plan_compute_profile_parameters(block, nominal_speed, prev_nominal_speed);
    prev_nominal_speed = nominal_speed;
    block_index = plan_next_block_index(block_index);
  }
  pl.previous_nominal_speed = prev_nominal_speed;
}



// ============================================================================ step segments

#define DT_SEGMENT (1.0f / (CNC_ACCELERATION_TICKS_PER_SECOND * 60.0f))  // min/segment
#define REQ_MM_INCREMENT_SCALAR 1.25f
#define RAMP_ACCEL 0
#define RAMP_CRUISE 1
#define RAMP_DECEL 2
#define RAMP_DECEL_OVERRIDE 3

#define PREP_FLAG_RECALCULATE 0x01
#define PREP_FLAG_DECEL_OVERRIDE 0x08

#define STEP_CONTROL_NORMAL_OP 0x00
#define STEP_CONTROL_END_MOTION 0x01
#define STEP_CONTROL_EXECUTE_HOLD 0x02

// Adaptive Multi-Axis Step Smoothing, as in Grbl: below these step rates the interrupt runs 2, 4 or 8
// times per step of the main axis so that the other axes step evenly.
#define MAX_AMASS_LEVEL 3

typedef struct {
  uint32_t steps[CNC_N_AXIS];
  uint32_t step_event_count;
  uint8_t direction_bits;
  uint8_t condition;
  uint32_t line;
  uint32_t takeup[CNC_N_AXIS];  // jog: the first steps of each axis that take up its backlash
} st_block_t;
static st_block_t st_block_buffer[CNC_SEGMENT_BUFFER_SIZE - 1];

typedef struct {
  uint32_t n_step;
  uint32_t cycles_per_tick;
  uint8_t st_block_index;
  uint8_t amass_level;
} segment_t;
// Timer ticks of motion in a segment (n_step and cycles_per_tick are scaled the opposite way by AMASS).
static inline uint64_t segment_ticks(const segment_t* s) { return (uint64_t)(s->n_step ? s->n_step : 1) * s->cycles_per_tick; }
static segment_t segment_buffer[CNC_SEGMENT_BUFFER_SIZE];

typedef struct {
  uint32_t counter[CNC_N_AXIS];
  uint32_t takeup[CNC_N_AXIS];
  uint32_t steps[CNC_N_AXIS];
  uint32_t step_count;
  uint8_t exec_block_index;
  st_block_t* exec_block;
  segment_t* exec_segment;
} stepper_t;
static stepper_t st;

static volatile uint8_t segment_buffer_tail;
static volatile uint8_t segment_buffer_head;
static uint8_t segment_next_head;

static volatile uint8_t step_control;
static volatile bool exec_active;     // the interrupt is executing a segment
static volatile uint32_t exec_line;
static volatile uint32_t underruns;   // ticks without a segment while blocks were still waiting (stutter)

static cnc_block_t* pl_block;
static st_block_t* st_prep_block;

typedef struct {
  uint8_t st_block_index;
  uint8_t recalculate_flag;
  float dt_remainder;
  float steps_remaining;
  float step_per_mm;
  float req_mm_increment;
  uint8_t ramp_type;
  float mm_complete;
  float current_speed;
  float maximum_speed;
  float exit_speed;
  float accelerate_until;
  float decelerate_after;
} st_prep_t;
static st_prep_t prep;

// ---- jog (see cnc_core.h)
#define JOG_DT_S 0.005f      // one segment: each axis's speed changes by at most its acceleration x this
#define JOG_AHEAD_S 0.06f    // prepared ahead (a new wanted speed or a hold takes effect after at most this)
typedef struct {
  bool on;
  float target[CNC_N_AXIS];  // units/min
  float speed[CNC_N_AXIS];   // units/min at the end of the last prepared segment
  double motor[CNC_N_AXIS];  // motor position the speeds give, steps (fractional), relative to the start
  int32_t motorSteps[CNC_N_AXIS];  // whole steps prepared, relative to the start
  cnc_jog_axes_t ax;         // pos and slack follow the prepared steps
} jog_t;
static jog_t jog;

void cnc_st_reset() {
  jog.on = false;
  memset(&prep, 0, sizeof(prep));
  memset(&st, 0, sizeof(st));
  st.exec_segment = NULL;
  pl_block = NULL;
  segment_buffer_tail = 0;
  segment_buffer_head = 0;
  segment_next_head = 1;
  step_control = STEP_CONTROL_NORMAL_OP;
  exec_active = false;
  exec_line = 0;  // nothing of the dropped blocks is running any more
}

static void st_update_plan_block_parameters() {
  if (pl_block != NULL) {
    prep.recalculate_flag |= PREP_FLAG_RECALCULATE;
    pl_block->entry_speed_sqr = prep.current_speed * prep.current_speed;
    pl_block = NULL;
  }
}

static uint8_t st_next_block_index(uint8_t i) { i++; return i == (CNC_SEGMENT_BUFFER_SIZE - 1) ? 0 : i; }

// Segment timing as for the planner's segments: n_step steps of the busiest axis in dt seconds, with AMASS.
static void st_segment_timing(segment_t* seg, float dt_s) {
  float cycles_f = seg->n_step == 0 ? ceilf((float)settings.timerHz * dt_s) : (float)settings.timerHz * dt_s / seg->n_step;
  uint32_t cycles = cycles_f > 4.0e9f ? 4000000000UL : (uint32_t)(cycles_f + 0.5f);
  if (cycles < 1) cycles = 1;
  uint32_t level1 = settings.timerHz / 8000, level2 = settings.timerHz / 4000, level3 = settings.timerHz / 2000;
  if (seg->n_step == 0 || cycles < level1) {
    seg->amass_level = 0;
  } else {
    if (cycles < level2) seg->amass_level = 1;
    else if (cycles < level3) seg->amass_level = 2;
    else seg->amass_level = 3;
    cycles >>= seg->amass_level;
    seg->n_step <<= seg->amass_level;
  }
  seg->cycles_per_tick = cycles;
}

void cnc_jog_start(const cnc_jog_axes_t* axes) {
  memset(&jog, 0, sizeof(jog));
  jog.ax = *axes;
  for (int i = 0; i < CNC_N_AXIS; i++) {
    if (jog.ax.backlash[i] < 0) jog.ax.backlash[i] = 0;
    if (jog.ax.slack[i] < 0) jog.ax.slack[i] = 0;
    if (jog.ax.slack[i] > jog.ax.backlash[i]) jog.ax.slack[i] = jog.ax.backlash[i];
  }
  jog.on = true;
}

void cnc_jog_target(const float speed[CNC_N_AXIS]) {
  for (int i = 0; i < CNC_N_AXIS; i++) {
    float v = speed[i];
    if (!(v == v)) v = 0;  // NaN
    if (v > settings.maxRate[i]) v = settings.maxRate[i];
    if (v < -settings.maxRate[i]) v = -settings.maxRate[i];
    jog.target[i] = v;
  }
}

bool cnc_jog_on() { return jog.on; }

void cnc_jog_speeds(float speed[CNC_N_AXIS]) {
  for (int i = 0; i < CNC_N_AXIS; i++) speed[i] = jog.on ? jog.speed[i] : 0.0f;
}

// Jog segments of JOG_DT_S, each axis by itself (LinuxCNC simple_tp: the speed moves toward the wanted one by at most
// the axis's acceleration x dt; toward a soft limit never faster than it can stop there: v^2 = 2 a d).
static void jog_prep(uint64_t ahead) {
  const uint64_t aheadWanted = (uint64_t)(JOG_AHEAD_S * settings.timerHz);
  const float dt_min = JOG_DT_S / 60.0f;
  bool hold = (step_control & STEP_CONTROL_EXECUTE_HOLD) != 0;
  while (segment_buffer_tail != segment_next_head && ahead < aheadWanted) {
    int32_t m[CNC_N_AXIS], take[CNC_N_AXIS];
    bool moving = false;
    for (int i = 0; i < CNC_N_AXIS; i++) {
      float a = settings.acceleration[i];
      float v = jog.speed[i];
      float t = hold ? 0.0f : jog.target[i];
      float spu = settings.stepsPerUnit[i];
      // Backlash still to take up in the wanted direction (firmware 1.78, Marios: "it should take up the backlash by
      // itself, so that I know when the move starts"): as a program's take-up, the motor goes through it as fast as its
      // acceleration allows, whatever the wanted speed, and is back at the wanted speed where the tool begins to move:
      // vn^2 <= t^2 + 2 a (what is left), in whole segments as for the soft limit below. Not while it still brakes from
      // the other direction. Until 1.77 it went through at the wanted speed: 1 mm at a slow 0.2 mm/s took 5 s.
      int32_t gap = t > 0 ? jog.ax.slack[i] : (t < 0 ? jog.ax.backlash[i] - jog.ax.slack[i] : 0);
      if (gap > 0 && v * t >= 0) {
        float r = (float)gap / spu - fabsf(v) * dt_min * 0.5f + t * t / (2.0f * a);
        float fast = r > 0.0f ? a * (-dt_min + sqrtf(dt_min * dt_min + 2.0f * r / a)) : 0.0f;
        if (fast > settings.maxRate[i]) fast = settings.maxRate[i];
        if (fast > fabsf(t)) t = t > 0 ? fast : -fast;
      }
      // Room to the soft limit in the direction of the wanted speed (backlash still to take up is extra room). The speed
      // at the end of this segment may be at most what can still stop there in whole segments: after moving
      // (v + vn) / 2 * dt the room left must hold vn^2 / 2a + vn * dt / 2, so vn <= a (-dt + sqrt(dt^2 + 2 (room - v dt / 2) / a)).
      float room = -1.0f;
      if (t > 0 && jog.ax.hi[i] != INT32_MAX) room = (float)((double)jog.ax.hi[i] - jog.ax.pos[i]) / spu;
      else if (t < 0 && jog.ax.lo[i] != INT32_MIN) room = (float)((double)jog.ax.pos[i] - jog.ax.lo[i]) / spu;
      if (room >= 0.0f) {
        float r = room - fabsf(v) * dt_min * 0.5f;
        float vmax = r > 0.0f ? a * (-dt_min + sqrtf(dt_min * dt_min + 2.0f * r / a)) : 0.0f;
        if (t > vmax) t = vmax;
        if (t < -vmax) t = -vmax;
      }
      float dv = a * dt_min;
      float vn = t > v + dv ? v + dv : (t < v - dv ? v - dv : t);
      if ((v > 0 && vn < 0) || (v < 0 && vn > 0)) vn = 0;  // through zero: stop for this segment, reverse in the next
      jog.motor[i] += 0.5 * ((double)v + vn) * dt_min * spu;
      int32_t whole = (int32_t)llround(jog.motor[i]);
      m[i] = whole - jog.motorSteps[i];
      // backlash: on reversal the motor first closes the gap, the tool stands
      if (m[i] > 0) {
        take[i] = m[i] < jog.ax.slack[i] ? m[i] : jog.ax.slack[i];
      } else if (m[i] < 0) {
        int32_t open = jog.ax.backlash[i] - jog.ax.slack[i];
        take[i] = -m[i] < open ? -m[i] : open;
      } else {
        take[i] = 0;
      }
      // never past a soft limit: what is left of this segment stops there
      int32_t toolMove = m[i] > 0 ? m[i] - take[i] : (m[i] < 0 ? m[i] + take[i] : 0);
      int64_t to = (int64_t)jog.ax.pos[i] + toolMove;
      if (to > jog.ax.hi[i] && toolMove > 0) {
        int32_t cut = (int32_t)(to - jog.ax.hi[i]);
        m[i] -= cut;
        vn = 0;
      } else if (to < jog.ax.lo[i] && toolMove < 0) {
        int32_t cut = (int32_t)(jog.ax.lo[i] - to);
        m[i] += cut;
        vn = 0;
      }
      if (vn == 0 && (t == 0 || m[i] != whole - jog.motorSteps[i])) jog.motor[i] = jog.motorSteps[i] + m[i];  // standing: no fraction left
      jog.motorSteps[i] += m[i];
      if (m[i] > 0) { jog.ax.slack[i] -= take[i]; jog.ax.pos[i] += m[i] - take[i]; }
      if (m[i] < 0) { jog.ax.slack[i] += take[i]; jog.ax.pos[i] += m[i] + take[i]; }
      jog.speed[i] = vn;
      if (v != 0 || vn != 0 || m[i] != 0) moving = true;
    }
    if (!moving) {
      // every axis stands: a hold is complete; otherwise nothing to do until a speed is wanted
      if (hold) step_control |= STEP_CONTROL_END_MOTION;
      prep.current_speed = 0.0f;
      return;
    }
    prep.st_block_index = st_next_block_index(prep.st_block_index);
    st_block_t* b = &st_block_buffer[prep.st_block_index];
    uint32_t most = 0;
    b->direction_bits = 0;
    for (int i = 0; i < CNC_N_AXIS; i++) {
      uint32_t n = (uint32_t)(m[i] < 0 ? -m[i] : m[i]);
      if (m[i] < 0) b->direction_bits |= (uint8_t)(1 << i);
      b->steps[i] = n << MAX_AMASS_LEVEL;
      b->takeup[i] = (uint32_t)take[i];
      if (n > most) most = n;
    }
    b->step_event_count = most << MAX_AMASS_LEVEL;
    b->condition = 0;
    b->line = 0;
    segment_t* seg = &segment_buffer[segment_buffer_head];
    seg->st_block_index = prep.st_block_index;
    seg->n_step = most;
    st_segment_timing(seg, JOG_DT_S);
    ahead += segment_ticks(seg);
    float lin = sqrtf(jog.speed[CNC_X] * jog.speed[CNC_X] + jog.speed[CNC_Z] * jog.speed[CNC_Z]);
    prep.current_speed = lin > 0 ? lin : fabsf(jog.speed[CNC_C]);
    CNC_BARRIER();
    segment_buffer_head = segment_next_head;
    if (++segment_next_head == CNC_SEGMENT_BUFFER_SIZE) segment_next_head = 0;
  }
}

void cnc_st_prep_buffer() {
  if (step_control & STEP_CONTROL_END_MOTION) return;

  // Motion already prepared, in timer ticks. The segment at the tail is left out: the interrupt may be running it
  // and nearly done (a slow segment can last longer than the whole look-ahead), so the next one is always ready.
  uint64_t ahead = 0;
  if (segment_buffer_tail != segment_buffer_head) {
    for (uint8_t i = (segment_buffer_tail + 1 == CNC_SEGMENT_BUFFER_SIZE) ? 0 : segment_buffer_tail + 1; i != segment_buffer_head;
         i = (i + 1 == CNC_SEGMENT_BUFFER_SIZE) ? 0 : i + 1) {
      ahead += segment_ticks(&segment_buffer[i]);
    }
  }
  if (jog.on) {
    jog_prep(ahead);
    return;
  }
  const uint64_t aheadWanted = (uint64_t)(CNC_SEGMENT_AHEAD_S * settings.timerHz);

  while (segment_buffer_tail != segment_next_head && ahead < aheadWanted) {
    if (pl_block == NULL) {
      pl_block = plan_get_current_block();
      if (pl_block == NULL) return;

      if (prep.recalculate_flag & PREP_FLAG_RECALCULATE) {
        prep.recalculate_flag = 0;
      } else {
        prep.st_block_index = st_next_block_index(prep.st_block_index);
        st_prep_block = &st_block_buffer[prep.st_block_index];
        st_prep_block->direction_bits = pl_block->direction_bits;
        st_prep_block->condition = pl_block->condition;
        st_prep_block->line = pl_block->line;
        for (int idx = 0; idx < CNC_N_AXIS; idx++) st_prep_block->steps[idx] = pl_block->steps[idx] << MAX_AMASS_LEVEL;
        st_prep_block->step_event_count = pl_block->step_event_count << MAX_AMASS_LEVEL;
        for (int idx = 0; idx < CNC_N_AXIS; idx++) st_prep_block->takeup[idx] = 0;

        prep.steps_remaining = (float)pl_block->step_event_count;
        prep.step_per_mm = prep.steps_remaining / pl_block->millimeters;
        prep.req_mm_increment = REQ_MM_INCREMENT_SCALAR / prep.step_per_mm;
        prep.dt_remainder = 0.0f;

        if ((step_control & STEP_CONTROL_EXECUTE_HOLD) || (prep.recalculate_flag & PREP_FLAG_DECEL_OVERRIDE)) {
          prep.current_speed = prep.exit_speed;
          pl_block->entry_speed_sqr = prep.exit_speed * prep.exit_speed;
          prep.recalculate_flag &= ~PREP_FLAG_DECEL_OVERRIDE;
        } else {
          prep.current_speed = sqrtf(pl_block->entry_speed_sqr);
        }
        if (cnc_st_block_event) cnc_st_block_event(pl_block->line, pl_block->condition, true, prep.current_speed);
      }

      // Velocity profile of the block (see the drawing in Grbl stepper.c).
      prep.mm_complete = 0.0f;
      float inv_2_accel = 0.5f / pl_block->acceleration;
      if (step_control & STEP_CONTROL_EXECUTE_HOLD) {
        prep.ramp_type = RAMP_DECEL;
        if (pl_block->entry_speed_sqr <= 0.0f) {
          // A hold while the tool stands at the start of this block (e.g. Pause right after Resume): it is complete
          // at once, as in Grbl and LinuxCNC; the whole block stays for the resume. (Before: the rounding left one
          // step whose time was distance / (0 + 0), about 20 s of creeping.)
          prep.mm_complete = pl_block->millimeters;
          prep.exit_speed = 0.0f;
          step_control |= STEP_CONTROL_END_MOTION;
          return;
        }
        float decel_dist = pl_block->millimeters - inv_2_accel * pl_block->entry_speed_sqr;
        if (decel_dist < 0.0f) {
          prep.exit_speed = sqrtf(pl_block->entry_speed_sqr - 2 * pl_block->acceleration * pl_block->millimeters);
        } else {
          prep.mm_complete = decel_dist;
          prep.exit_speed = 0.0f;
        }
      } else {
        prep.ramp_type = RAMP_ACCEL;
        prep.accelerate_until = pl_block->millimeters;
        float exit_speed_sqr = plan_get_exec_block_exit_speed_sqr();
        prep.exit_speed = sqrtf(exit_speed_sqr);
        float nominal_speed = plan_compute_profile_nominal_speed(pl_block);
        float nominal_speed_sqr = nominal_speed * nominal_speed;
        float intersect_distance = 0.5f * (pl_block->millimeters + inv_2_accel * (pl_block->entry_speed_sqr - exit_speed_sqr));

        if (pl_block->entry_speed_sqr > nominal_speed_sqr) {
          prep.accelerate_until = pl_block->millimeters - inv_2_accel * (pl_block->entry_speed_sqr - nominal_speed_sqr);
          if (prep.accelerate_until <= 0.0f) {
            prep.ramp_type = RAMP_DECEL;
            prep.exit_speed = sqrtf(pl_block->entry_speed_sqr - 2 * pl_block->acceleration * pl_block->millimeters);
            prep.recalculate_flag |= PREP_FLAG_DECEL_OVERRIDE;
          } else {
            prep.decelerate_after = inv_2_accel * (nominal_speed_sqr - exit_speed_sqr);
            prep.maximum_speed = nominal_speed;
            prep.ramp_type = RAMP_DECEL_OVERRIDE;
          }
        } else if (intersect_distance > 0.0f) {
          if (intersect_distance < pl_block->millimeters) {
            prep.decelerate_after = inv_2_accel * (nominal_speed_sqr - exit_speed_sqr);
            if (prep.decelerate_after < intersect_distance) {
              prep.maximum_speed = nominal_speed;
              if (pl_block->entry_speed_sqr == nominal_speed_sqr) {
                prep.ramp_type = RAMP_CRUISE;
              } else {
                prep.accelerate_until -= inv_2_accel * (nominal_speed_sqr - pl_block->entry_speed_sqr);
              }
            } else {
              prep.accelerate_until = intersect_distance;
              prep.decelerate_after = intersect_distance;
              prep.maximum_speed = sqrtf(2.0f * pl_block->acceleration * intersect_distance + exit_speed_sqr);
            }
          } else {
            prep.ramp_type = RAMP_DECEL;
          }
        } else {
          prep.accelerate_until = 0.0f;
          prep.maximum_speed = prep.exit_speed;
        }
      }
    }

    segment_t* prep_segment = &segment_buffer[segment_buffer_head];
    prep_segment->st_block_index = prep.st_block_index;

    float dt_max = DT_SEGMENT;
    float dt = 0.0f;
    float time_var = dt_max;
    float mm_var;
    float speed_var;
    float mm_remaining = pl_block->millimeters;
    float minimum_mm = mm_remaining - prep.req_mm_increment;
    if (minimum_mm < 0.0f) minimum_mm = 0.0f;

    do {
      switch (prep.ramp_type) {
        case RAMP_DECEL_OVERRIDE:
          speed_var = pl_block->acceleration * time_var;
          if (prep.current_speed - prep.maximum_speed <= speed_var) {
            mm_remaining = prep.accelerate_until;
            time_var = 2.0f * (pl_block->millimeters - mm_remaining) / (prep.current_speed + prep.maximum_speed);
            prep.ramp_type = RAMP_CRUISE;
            prep.current_speed = prep.maximum_speed;
          } else {
            mm_remaining -= time_var * (prep.current_speed - 0.5f * speed_var);
            prep.current_speed -= speed_var;
          }
          break;
        case RAMP_ACCEL:
          speed_var = pl_block->acceleration * time_var;
          mm_remaining -= time_var * (prep.current_speed + 0.5f * speed_var);
          if (mm_remaining < prep.accelerate_until) {
            mm_remaining = prep.accelerate_until;
            time_var = 2.0f * (pl_block->millimeters - mm_remaining) / (prep.current_speed + prep.maximum_speed);
            if (mm_remaining == prep.decelerate_after) prep.ramp_type = RAMP_DECEL;
            else prep.ramp_type = RAMP_CRUISE;
            prep.current_speed = prep.maximum_speed;
          } else {
            prep.current_speed += speed_var;
          }
          break;
        case RAMP_CRUISE:
          mm_var = mm_remaining - prep.maximum_speed * time_var;
          if (mm_var < prep.decelerate_after) {
            time_var = (mm_remaining - prep.decelerate_after) / prep.maximum_speed;
            mm_remaining = prep.decelerate_after;
            prep.ramp_type = RAMP_DECEL;
          } else {
            mm_remaining = mm_var;
          }
          break;
        default:  // RAMP_DECEL
          speed_var = pl_block->acceleration * time_var;
          if (prep.current_speed > speed_var) {
            mm_var = mm_remaining - time_var * (prep.current_speed - 0.5f * speed_var);
            if (mm_var > prep.mm_complete) {
              mm_remaining = mm_var;
              prep.current_speed -= speed_var;
              break;
            }
          }
          {
            // The rest of the deceleration. When the speed has come down to (nearly) zero with a little distance still
            // left (rounding: the stopping distance of a slow start is below the float resolution of the block's
            // length), distance / speed would be a step lasting seconds (a Pause right after a Resume crept for ~20 s).
            // At most the time to cover that rest from standing within the acceleration (accelerate, decelerate):
            // 2 * sqrt(rest / a); otherwise unchanged (that bound is longer than distance / speed for a normal end).
            float rest = mm_remaining - prep.mm_complete;
            float v = prep.current_speed + prep.exit_speed;
            float bound = 2.0f * sqrtf(rest / pl_block->acceleration);
            time_var = v > 0.0f ? 2.0f * rest / v : bound;
            if (time_var > bound) time_var = bound;
          }
          mm_remaining = prep.mm_complete;
          prep.current_speed = prep.exit_speed;
      }
      dt += time_var;
      if (dt < dt_max) {
        time_var = dt_max - dt;
      } else {
        if (mm_remaining > minimum_mm) {
          dt_max += DT_SEGMENT;
          time_var = dt_max - dt;
        } else {
          break;
        }
      }
    } while (mm_remaining > prep.mm_complete);

    // never more steps left than before (float rounding of step_per_mm * mm can give one more, e.g. a hold that
    // ends where a block starts: the segment would get -1 steps and a period of 0)
    float step_dist_remaining = fminf(prep.step_per_mm * mm_remaining, prep.steps_remaining);
    float n_steps_remaining = ceilf(step_dist_remaining);
    float last_n_steps_remaining = ceilf(prep.steps_remaining);
    prep_segment->n_step = (uint32_t)(last_n_steps_remaining - n_steps_remaining);

    if (prep_segment->n_step == 0) {
      if (step_control & STEP_CONTROL_EXECUTE_HOLD) {
        // Less than one step left to decelerate: the hold ends here.
        step_control |= STEP_CONTROL_END_MOTION;
        return;
      }
    }

    dt += prep.dt_remainder;
    float inv_rate, cycles_f;
    if (prep_segment->n_step == 0) {
      // No whole step in this segment (very slow motion, e.g. accelerating from rest after a backlash take-up): it lasts
      // its own time and nothing is carried to the next one. Until firmware 1.46 its one "tick" was the time of a whole
      // step at the segment's rate, dt / (a fraction of a step that can be tiny): up to 4e9 timer ticks (200 s), and
      // the step interrupt waited that long: the axes stood still and a stop never ended ("Stopping"; found on the
      // simulated H4 with X reversed and then X and Z jogged together, 2026-11-20).
      inv_rate = 0.0f;
      cycles_f = ceilf((float)settings.timerHz * 60.0f * dt);
    } else {
      inv_rate = dt / (last_n_steps_remaining - step_dist_remaining);  // min/step
      cycles_f = ceilf((float)settings.timerHz * 60.0f * inv_rate);
    }
    uint32_t cycles = cycles_f > 4.0e9f ? 4000000000UL : (uint32_t)cycles_f;
    uint32_t level1 = settings.timerHz / 8000, level2 = settings.timerHz / 4000, level3 = settings.timerHz / 2000;
    if (prep_segment->n_step == 0 || cycles < level1) {  // (a segment without steps is one tick of its whole time)
      prep_segment->amass_level = 0;
    } else {
      if (cycles < level2) prep_segment->amass_level = 1;
      else if (cycles < level3) prep_segment->amass_level = 2;
      else prep_segment->amass_level = 3;
      cycles >>= prep_segment->amass_level;
      prep_segment->n_step <<= prep_segment->amass_level;
    }
    prep_segment->cycles_per_tick = cycles;
    ahead += segment_ticks(prep_segment);

    // Hand the segment to the interrupt: everything it reads is written before the head moves.
    CNC_BARRIER();
    segment_buffer_head = segment_next_head;
    if (++segment_next_head == CNC_SEGMENT_BUFFER_SIZE) segment_next_head = 0;

    pl_block->millimeters = mm_remaining;
    prep.steps_remaining = n_steps_remaining;
    prep.dt_remainder = prep_segment->n_step == 0 ? 0.0f : (n_steps_remaining - step_dist_remaining) * inv_rate;

    if (mm_remaining == prep.mm_complete) {
      if (mm_remaining > 0.0f) {
        // End of a hold inside the block: keep the rest of it for the resume.
        step_control |= STEP_CONTROL_END_MOTION;
        return;
      }
      if (cnc_st_block_event) cnc_st_block_event(pl_block->line, pl_block->condition, false, prep.current_speed);
      pl_block = NULL;
      plan_discard_current_block();
    }
  }
}

bool cnc_st_busy() {
  return jog.on || segment_buffer_head != segment_buffer_tail || exec_active || block_buffer_head != block_buffer_tail;
}

float cnc_st_realtime_rate() { return cnc_st_busy() ? prep.current_speed : 0.0f; }
uint32_t cnc_st_current_line() { return exec_line; }
uint32_t cnc_st_underruns() { return underruns; }

// ============================================================================ overrides

void cnc_set_overrides(uint8_t feed, uint8_t rapid) {
  if (feed < CNC_FEED_OVERRIDE_MIN) feed = CNC_FEED_OVERRIDE_MIN;
  if (feed > CNC_FEED_OVERRIDE_MAX) feed = CNC_FEED_OVERRIDE_MAX;
  if (rapid != 100 && rapid != 50 && rapid != 25) rapid = 100;
  if (feed == feed_override && rapid == rapid_override) return;
  feed_override = feed;
  rapid_override = rapid;
  plan_update_velocity_profile_parameters();
  // In a hold the rest is re-planned on resume; otherwise at once, from the block being executed.
  if (!(step_control & STEP_CONTROL_EXECUTE_HOLD)) plan_cycle_reinitialize();
}

uint8_t cnc_feed_override() { return feed_override; }
uint8_t cnc_rapid_override() { return rapid_override; }

// ============================================================================ feed hold

void cnc_hold_start() {
  if (step_control & STEP_CONTROL_EXECUTE_HOLD) return;
  step_control |= STEP_CONTROL_EXECUTE_HOLD;
  st_update_plan_block_parameters();  // re-profile the executing block with a deceleration to zero
}

bool cnc_hold_active() { return (step_control & STEP_CONTROL_EXECUTE_HOLD) != 0; }

bool cnc_hold_complete() {
  if (!(step_control & STEP_CONTROL_EXECUTE_HOLD)) return false;
  // Stopped when the interrupt has nothing left: either the hold ended (END_MOTION) or the program ran out.
  bool drained = segment_buffer_head == segment_buffer_tail && !exec_active;
  return drained && ((step_control & STEP_CONTROL_END_MOTION) || block_buffer_head == block_buffer_tail);
}

void cnc_hold_resume() {
  if (!cnc_hold_complete()) return;
  // As Grbl does on cycle stop + cycle start: re-plan the rest from zero speed and continue.
  plan_cycle_reinitialize();
  step_control = STEP_CONTROL_NORMAL_OP;
}

// ============================================================================ interrupt

CNC_ISR_ATTR bool cnc_isr(cnc_tick_t* out) {
  if (st.exec_segment == NULL) {
    if (segment_buffer_head != segment_buffer_tail) {
      CNC_BARRIER();
      st.exec_segment = &segment_buffer[segment_buffer_tail];
      st.step_count = st.exec_segment->n_step;
      if (st.exec_block == NULL || st.exec_block_index != st.exec_segment->st_block_index) {
        st.exec_block_index = st.exec_segment->st_block_index;
        st.exec_block = &st_block_buffer[st.exec_block_index];
        for (int i = 0; i < CNC_N_AXIS; i++) {
          st.counter[i] = st.exec_block->step_event_count >> 1;
          st.takeup[i] = st.exec_block->takeup[i];
        }
        exec_line = st.exec_block->line;
      }
      for (int i = 0; i < CNC_N_AXIS; i++) st.steps[i] = st.exec_block->steps[i] >> st.exec_segment->amass_level;
      exec_active = true;
      if (st.step_count == 0) {
        // A segment without steps (very slow motion): only its time passes.
        out->step = 0;
        out->dirNeg = st.exec_block->direction_bits;
        out->motorOnly = 0;
        out->period = st.exec_segment->cycles_per_tick;
        st.exec_segment = NULL;
        if (segment_buffer_tail + 1 == CNC_SEGMENT_BUFFER_SIZE) segment_buffer_tail = 0;
        else segment_buffer_tail = segment_buffer_tail + 1;
        return true;
      }
    } else {
      if (exec_active && block_buffer_head != block_buffer_tail && !(step_control & STEP_CONTROL_EXECUTE_HOLD)) underruns = underruns + 1;
      exec_active = false;
      out->step = 0;
      out->period = settings.timerHz / 1000;  // idle: look again in 1 ms
      return false;
    }
  }

  uint8_t bits = 0, takeup = 0;
  for (int i = 0; i < CNC_N_AXIS; i++) {
    st.counter[i] += st.steps[i];
    if (st.counter[i] > st.exec_block->step_event_count) {
      bits |= (1 << i);
      st.counter[i] -= st.exec_block->step_event_count;
      if (st.takeup[i] > 0) {  // a jog's backlash take-up: the first steps of the axis after it reversed
        takeup |= (1 << i);
        st.takeup[i]--;
      }
    }
  }
  out->step = bits;
  out->dirNeg = st.exec_block->direction_bits;
  out->motorOnly = (st.exec_block->condition & CNC_COND_BACKLASH) ? bits : takeup;
  out->period = st.exec_segment->cycles_per_tick;

  if (--st.step_count == 0) {
    st.exec_segment = NULL;
    if (segment_buffer_tail + 1 == CNC_SEGMENT_BUFFER_SIZE) segment_buffer_tail = 0;
    else segment_buffer_tail = segment_buffer_tail + 1;
  }
  return true;
}
