// zeros.ino - the two zeros of the NanoEls H4 CNC fork: the lathe modes' and the GCODE mode's.
// https://github.com/Marioskiv/nanoels-cnc
//
// The lathe modes use the H4's own zero, touched off on the part with a lathe tool (Z and X keys, numpad + A).
// The GCODE mode (G54) has its own, e.g. the router on the chuck centre for polar work: the tools are not at the
// same place, so a touch-off in one family must never move the other's zero. Both are kept as the H4 keeps its
// zero (originPos: relative to the motor steps, saved in Preferences, no homing needed). originPos is the active
// one, otherOriginPos the other; markAxisOrigin() moves both alike, and they swap when the mode changes between
// a lathe mode and the GCODE mode (setModeFromLoop). Until a GCODE zero was ever stored it equals the lathe one.
//
// Firmware 1.75: once X or Z has been homed, its GCODE zero is also remembered in machine coordinates, and homing puts
// it back there, as LinuxCNC's G54 (which is kept in machine coordinates). Before, homing corrected only the machine
// coordinates: after lost steps, or an axis moved by hand while the H4 was off, the programs' X0 stayed off by as much
// (found by reading, 2026-12-22). A zero set while the axis is not homed is a new one: it stays where it was set. The
// lathe modes' zero is not touched (it belongs to the part), nor C's (C has no switch).
//
// Copyright (c) 2026 Marioskiv - SPDX-License-Identifier: GPL-3.0-or-later (this fork)

long latheOriginOf(Axis* a) {
  return cncZeroActive ? a->otherOriginPos : a->originPos;
}

long cncOriginOf(Axis* a) {
  return cncZeroActive ? a->originPos : a->otherOriginPos;
}

// A save to Preferences waits a few seconds after this (as after a key press), so it never sees a half-swapped pair.
void swapZeros(bool cnc) {
  keypadTimeUs = micros();
  Axis* axes[] = {&z, &x, &a1};
  for (Axis* a : axes) {
    long t = a->originPos;
    a->originPos = a->otherOriginPos;
    a->otherOriginPos = t;
  }
  cncZeroActive = cnc;
}

struct GcZero {
  bool known;         // machine is where the GCODE zero belongs
  long machine;       // machine position of the GCODE zero, in steps (the H4's own direction)
  bool savedKnown;    // as stored in Preferences
  long savedMachine;
  bool seen;          // last is set
  long last;          // the zero's place in the present frame at the last look
};
GcZero gcZero[2] = {};  // X, Z

void gcZeroLoaded(int i, bool known, long machine) {
  gcZero[i].known = gcZero[i].savedKnown = known;
  gcZero[i].machine = gcZero[i].savedMachine = machine;
  gcZero[i].seen = false;
}

// From loop(), holding motionMutex: a homed axis's GCODE zero is remembered; one set while not homed forgets the old
// place. (machineOffset - origin does not change when the positions are re-based: markAxisOrigin moves both.)
void gcZeroTick() {
  if (homingActive) return;  // homeAxis() is changing the machine coordinates
  Axis* axes[2] = {&x, &z};
  for (int i = 0; i < 2; i++) {
    Axis* a = axes[i];
    GcZero& g = gcZero[i];
    long now = a->machineOffset - cncOriginOf(a);
    if (a->homed) {
      g.machine = now;
      g.known = true;
    } else if (g.seen && now != g.last) {
      g.known = false;
    }
    g.last = now;
    g.seen = true;
  }
}

bool gcZeroUnsaved(int i) {
  return gcZero[i].known != gcZero[i].savedKnown || gcZero[i].machine != gcZero[i].savedMachine;
}

// For saveIfChanged(): the values to store, when they are not stored yet (then they count as stored).
bool gcZeroTake(int i, bool* known, long* machine) {
  if (!gcZeroUnsaved(i)) return false;
  *known = gcZero[i].savedKnown = gcZero[i].known;
  *machine = gcZero[i].savedMachine = gcZero[i].machine;
  return true;
}

// From homeAxis(), once the axis's machine coordinates are right again: its GCODE zero back to its place. Returns how
// far it was off, in steps (0: it was right, or no place is known).
long gcZeroAfterHome(Axis* a) {
  if (a != &x && a != &z) return 0;
  GcZero& g = gcZero[a == &x ? 0 : 1];
  if (!g.known) return 0;
  long origin = a->machineOffset - g.machine;
  long off = origin - cncOriginOf(a);
  if (cncZeroActive) a->originPos = origin;
  else a->otherOriginPos = origin;
  if (off != 0) keypadTimeUs = micros();  // saved a few seconds later
  return off;
}
