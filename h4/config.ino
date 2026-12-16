// config.ino - machine settings of the NanoEls H4 CNC fork that can be changed on the web page.
// https://github.com/Marioskiv/nanoels-cnc
//
// The idea follows the Machine Config of the NanoEls H5 firmware (MIT, Copyright (c) Maxim Kachurovskiy):
// the values written at the top of h4.ino are the defaults; values saved from the web page are kept in
// Preferences (namespace "h4cfg") and loaded at start-up, before anything uses them. A change takes
// effect after a restart. Pins and axis letters stay in h4.ino.
//
// Copyright (c) 2026 Marioskiv - SPDX-License-Identifier: GPL-3.0-or-later (this fork)

#define MACHINE_CONFIG_NAMESPACE "h4cfg"
#define MACHINE_CONFIG_VERSION 1

// Types: 'l' long, 'i' int, 'b' bool, 'f' float, 'a' axis letter (Z or X).
// Units tell the page how to show a value: "du" is stored in deci-microns and shown in mm (degrees for
// a rotary A1), "v:z" / "a:z" are steps/s and steps/s^2 of an axis, shown in mm/s and mm/s^2.
struct MachineConfigItem {
  const char* key;
  char type;
  void* ptr;
  double min;
  double max;
  const char* group;
  const char* label;
  const char* unit;
};

const MachineConfigItem MACHINE_CONFIG[] = {
  {"encPpr", 'i', (void*)&ENCODER_PPR, 1, 10000, "Spindle encoder", "Encoder pulses per turn (PPR)", ""},
  {"encBl", 'i', (void*)&ENCODER_BACKLASH, 0, 100, "Spindle encoder", "Encoder backlash (counts)", ""},
  {"encRev", 'b', (void*)&ENCODER_REVERSE, 0, 1, "Spindle encoder", "Encoder counts the other way (instead of swapping its A and B wires)", ""},

  {"zSteps", 'l', (void*)&MOTOR_STEPS_Z, 1, 1000000, "Z axis", "Motor steps per screw turn", "steps"},
  {"zScrew", 'l', (void*)&SCREW_Z_DU, 1, 10000000, "Z axis", "Travel per screw turn", "du"},
  {"zStart", 'l', (void*)&SPEED_START_Z, 1, 1000000, "Z axis", "Start speed", "v:z"},
  {"zSpeed", 'l', (void*)&SPEED_MANUAL_MOVE_Z, 1, 1000000, "Z axis", "Maximum speed (manual moves, G0)", "v:z"},
  {"zAcc", 'l', (void*)&ACCELERATION_Z, 1, 100000000, "Z axis", "Acceleration", "a:z"},
  {"zInv", 'b', (void*)&INVERT_Z, 0, 1, "Z axis", "Invert direction", ""},
  {"zRest", 'b', (void*)&NEEDS_REST_Z, 0, 1, "Z axis", "Disable the driver when stopped (open loop)", ""},
  {"zTravel", 'l', (void*)&MAX_TRAVEL_MM_Z, 1, 100000, "Z axis", "Longest manual travel", "mm"},
  {"zBl", 'l', (void*)&BACKLASH_DU_Z, 0, 100000, "Z axis", "Backlash", "du"},
  {"zGcRev", 'b', (void*)&GCODE_REV_Z, 0, 1, "Z axis", "GCODE counts Z the other way than the lathe modes (LinuxCNC / ISO: Z- towards the chuck)", ""},

  {"xSteps", 'l', (void*)&MOTOR_STEPS_X, 1, 1000000, "X axis", "Motor steps per screw turn", "steps"},
  {"xScrew", 'l', (void*)&SCREW_X_DU, 1, 10000000, "X axis", "Travel per screw turn", "du"},
  {"xStart", 'l', (void*)&SPEED_START_X, 1, 1000000, "X axis", "Start speed", "v:x"},
  {"xSpeed", 'l', (void*)&SPEED_MANUAL_MOVE_X, 1, 1000000, "X axis", "Maximum speed (manual moves, G0)", "v:x"},
  {"xAcc", 'l', (void*)&ACCELERATION_X, 1, 100000000, "X axis", "Acceleration", "a:x"},
  {"xInv", 'b', (void*)&INVERT_X, 0, 1, "X axis", "Invert direction", ""},
  {"xRest", 'b', (void*)&NEEDS_REST_X, 0, 1, "X axis", "Disable the driver when stopped (open loop)", ""},
  {"xTravel", 'l', (void*)&MAX_TRAVEL_MM_X, 1, 100000, "X axis", "Longest manual travel", "mm"},
  {"xBl", 'l', (void*)&BACKLASH_DU_X, 0, 100000, "X axis", "Backlash", "du"},
  {"xGcRev", 'b', (void*)&GCODE_REV_X, 0, 1, "X axis", "GCODE counts X the other way than the lathe modes (LinuxCNC / ISO: X+ away from the centre)", ""},

  {"aAct", 'b', (void*)&ACTIVE_A1, 0, 1, "A1 axis (C)", "Connected (terminal A1)", ""},
  {"aRot", 'b', (void*)&ROTARY_A1, 0, 1, "A1 axis (C)", "Rotary (degrees)", ""},
  {"aSteps", 'l', (void*)&MOTOR_STEPS_A1, 1, 1000000, "A1 axis (C)", "Motor steps per screw turn", "steps"},
  {"aScrew", 'l', (void*)&SCREW_A1_DU, 1, 100000000, "A1 axis (C)", "Travel per screw turn", "du"},
  {"aStart", 'l', (void*)&SPEED_START_A1, 1, 1000000, "A1 axis (C)", "Start speed", "v:a"},
  {"aSpeed", 'l', (void*)&SPEED_MANUAL_MOVE_A1, 1, 1000000, "A1 axis (C)", "Maximum speed (manual moves, G0)", "v:a"},
  {"aAcc", 'l', (void*)&ACCELERATION_A1, 1, 100000000, "A1 axis (C)", "Acceleration", "a:a"},
  {"aInv", 'b', (void*)&INVERT_A1, 0, 1, "A1 axis (C)", "Invert direction", ""},
  {"aRest", 'b', (void*)&NEEDS_REST_A1, 0, 1, "A1 axis (C)", "Disable the driver when stopped (open loop)", ""},
  {"aTravel", 'l', (void*)&MAX_TRAVEL_MM_A1, 1, 1000000, "A1 axis (C)", "Longest manual travel (mm or degrees)", ""},
  {"aBl", 'l', (void*)&BACKLASH_DU_A1, 0, 100000, "A1 axis (C)", "Backlash", "du"},
  {"cSpMax", 'f', (void*)&C_SPIN_MAX_RPM, 1, 1000, "A1 axis (C)", "C as the spindle (lathe modes): highest rpm of the chuck", ""},
  {"cSpRev", 'b', (void*)&C_SPIN_REVERSE, 0, 1, "A1 axis (C)", "C as the spindle: forward (the encoder counts up) is C-", ""},

  {"p1Use", 'b', (void*)&PULSE_1_USE, 0, 1, "Handwheels", "Handwheel on terminal A1", ""},
  {"p1Axis", 'a', (void*)&PULSE_1_AXIS, 0, 0, "Handwheels", "Handwheel A1 moves", ""},
  {"p1Inv", 'b', (void*)&PULSE_1_INVERT, 0, 1, "Handwheels", "Handwheel A1 inverted", ""},
  {"p2Use", 'b', (void*)&PULSE_2_USE, 0, 1, "Handwheels", "Handwheel on terminal A2", ""},
  {"p2Axis", 'a', (void*)&PULSE_2_AXIS, 0, 0, "Handwheels", "Handwheel A2 moves", ""},
  {"p2Inv", 'b', (void*)&PULSE_2_INVERT, 0, 1, "Handwheels", "Handwheel A2 inverted", ""},
  {"pPpr", 'f', (void*)&PULSE_PER_REVOLUTION, 1, 10000, "Handwheels", "Handwheel pulses per turn", ""},

  {"stepMs", 'l', (void*)&STEP_TIME_MS, 1, 10000, "Manual stepping", "Time for one manual step", "ms"},
  {"stepGap", 'l', (void*)&DELAY_BETWEEN_STEPS_MS, 0, 10000, "Manual stepping", "Pause between steps", "ms"},

  {"gcPause", 'b', (void*)&SPINDLE_PAUSES_GCODE, 0, 1, "GCODE mode", "Pause the program when the spindle stops (off for polar milling)", ""},
  {"gcM3Pause", 'b', (void*)&CNC_SPINDLE_START_PAUSE, 0, 1, "GCODE mode", "M3 / M4 pause: switch the spindle / router on by hand, then Resume", ""},
  {"cncLink", 'l', (void*)&CNC_LINK_LOSS_PAUSE_S, 0, 60, "GCODE mode", "Pause the program when the app's connection is lost for (0: never)", "s"},
  {"cncResumeF", 'f', (void*)&CNC_RESUME_PLUNGE_FEED, 1, 5000, "GCODE mode", "Start from a line: feed down to its start", "mm/min"},
  {"gcRpm", 'i', (void*)&GCODE_MIN_RPM, 1, 10000, "GCODE mode", "Spindle stopped below", "rpm"},
  {"cncJd", 'f', (void*)&CNC_JUNCTION_DEVIATION, 0.001, 1, "GCODE mode", "Corner tolerance, junction deviation", "mm"},
  {"cncPulse", 'i', (void*)&CNC_STEP_PULSE_US, 1, 50, "GCODE mode", "Step pulse length", "µs"},
  {"cncDir", 'l', (void*)&DIRECTION_SETUP_DELAY_US, 0, 100, "GCODE mode", "Direction set-up time before a step (LinuxCNC DIRSETUP)", "µs"},
  {"cncHold", 'l', (void*)&DIRECTION_HOLD_US, 0, 100, "GCODE mode", "Direction hold time after a step (LinuxCNC DIRHOLD)", "µs"},
  {"cncIram", 'b', (void*)&CNC_STEP_TIMER_IRAM, 0, 1, "GCODE mode", "Step interrupt keeps running while the flash is busy (IRAM timer)", ""},
  {"cncStops", 'b', (void*)&CNC_RESPECT_STOPS, 0, 1, "GCODE mode", "Refuse moves outside the H4 stops", ""},
  {"cncArc", 'f', (void*)&CNC_ARC_TOLERANCE, 0.0005, 0.1, "GCODE mode", "Arc tolerance (G2/G3 cut in straight pieces)", "mm"},
  {"cncM1", 'b', (void*)&CNC_OPTIONAL_STOP, 0, 1, "GCODE mode", "Optional stop: M1 pauses the program", ""},
  {"grblUsb", 'b', (void*)&GRBL_ON_USB, 0, 1, "GCODE mode", "USB speaks the Grbl protocol (UGS, gSender, CNCjs); WiFi port 23 always does", ""},

  {"hxUse", 'b', (void*)&HOME_X_USE, 0, 1, "Home switch and limits X (A21)", "Home switch connected", ""},
  {"hxNc", 'b', (void*)&HOME_X_NC, 0, 1, "Home switch and limits X (A21)", "Switch is normally closed (off: normally open)", ""},
  {"hxSearch", 'f', (void*)&HOME_X_SEARCH_VEL, -1000, 1000, "Home switch and limits X (A21)", "HOME_SEARCH_VEL, sign = towards the switch", "mm/s"},
  {"hxLatch", 'f', (void*)&HOME_X_LATCH_VEL, -1000, 1000, "Home switch and limits X (A21)", "HOME_LATCH_VEL (opposite sign: leave the switch)", "mm/s"},
  {"hxFinal", 'f', (void*)&HOME_X_FINAL_VEL, 0, 1000, "Home switch and limits X (A21)", "HOME_FINAL_VEL (0: maximum speed)", "mm/s"},
  {"hxOff", 'f', (void*)&HOME_X_OFFSET, -100000, 100000, "Home switch and limits X (A21)", "HOME_OFFSET: machine coordinate of the switch", "mm"},
  {"hxHome", 'f', (void*)&HOME_X_HOME, -100000, 100000, "Home switch and limits X (A21)", "HOME: go there after homing", "mm"},
  {"hxLim", 'b', (void*)&HOME_X_IS_LIMIT, 0, 1, "Home switch and limits X (A21)", "The switch also stops everything (limit)", ""},
  {"lxUse", 'b', (void*)&LIMIT_X_USE, 0, 1, "Home switch and limits X (A21)", "Soft limits once homed", ""},
  {"lxMin", 'f', (void*)&LIMIT_X_MIN, -100000, 100000, "Home switch and limits X (A21)", "MIN_LIMIT (machine coordinate)", "mm"},
  {"lxMax", 'f', (void*)&LIMIT_X_MAX, -100000, 100000, "Home switch and limits X (A21)", "MAX_LIMIT (machine coordinate)", "mm"},
  {"hzUse", 'b', (void*)&HOME_Z_USE, 0, 1, "Home switch and limits Z (A22)", "Home switch connected", ""},
  {"hzNc", 'b', (void*)&HOME_Z_NC, 0, 1, "Home switch and limits Z (A22)", "Switch is normally closed (off: normally open)", ""},
  {"hzSearch", 'f', (void*)&HOME_Z_SEARCH_VEL, -1000, 1000, "Home switch and limits Z (A22)", "HOME_SEARCH_VEL, sign = towards the switch", "mm/s"},
  {"hzLatch", 'f', (void*)&HOME_Z_LATCH_VEL, -1000, 1000, "Home switch and limits Z (A22)", "HOME_LATCH_VEL (opposite sign: leave the switch)", "mm/s"},
  {"hzFinal", 'f', (void*)&HOME_Z_FINAL_VEL, 0, 1000, "Home switch and limits Z (A22)", "HOME_FINAL_VEL (0: maximum speed)", "mm/s"},
  {"hzOff", 'f', (void*)&HOME_Z_OFFSET, -100000, 100000, "Home switch and limits Z (A22)", "HOME_OFFSET: machine coordinate of the switch", "mm"},
  {"hzHome", 'f', (void*)&HOME_Z_HOME, -100000, 100000, "Home switch and limits Z (A22)", "HOME: go there after homing", "mm"},
  {"hzLim", 'b', (void*)&HOME_Z_IS_LIMIT, 0, 1, "Home switch and limits Z (A22)", "The switch also stops everything (limit)", ""},
  {"lzUse", 'b', (void*)&LIMIT_Z_USE, 0, 1, "Home switch and limits Z (A22)", "Soft limits once homed", ""},
  {"lzMin", 'f', (void*)&LIMIT_Z_MIN, -100000, 100000, "Home switch and limits Z (A22)", "MIN_LIMIT (machine coordinate)", "mm"},
  {"lzMax", 'f', (void*)&LIMIT_Z_MAX, -100000, 100000, "Home switch and limits Z (A22)", "MAX_LIMIT (machine coordinate)", "mm"},
  {"hZFirst", 'b', (void*)&HOME_Z_FIRST, 0, 1, "Home All and driver alarm", "Home All: Z first, then X", ""},
  {"hUnhome", 'b', (void*)&LIMIT_UNHOMES, 0, 1, "Home All and driver alarm", "After a limit switch stopped the machine, Home All again", ""},
  {"hCheckTol", 'f', (void*)&HOME_CHECK_TOL_MM, 0.001, 10, "Home All and driver alarm", "Home check: the switch may be this far from where Home All found it", "mm"},
  {"hReq", 'b', (void*)&HOME_REQUIRED, 0, 1, "Home All and driver alarm", "Programs start only after Home All", ""},
  {"alUse", 'b', (void*)&ALARM_USE, 0, 1, "Home All and driver alarm", "Driver alarm / E-stop contact connected (A23)", ""},
  {"alLow", 'b', (void*)&ALARM_WHEN_LOW, 0, 1, "Home All and driver alarm", "Alarm connects A23 to GND (off: opens it)", ""},
};
const int MACHINE_CONFIG_COUNT = sizeof(MACHINE_CONFIG) / sizeof(MACHINE_CONFIG[0]);
double machineConfigDefaults[MACHINE_CONFIG_COUNT];

// Functions take the index into MACHINE_CONFIG (the Arduino IDE puts prototypes above the struct).
double configGet(int index) {
  const MachineConfigItem& it = MACHINE_CONFIG[index];
  switch (it.type) {
    case 'l': return *(long*)it.ptr;
    case 'i': return *(int*)it.ptr;
    case 'b': return *(bool*)it.ptr ? 1 : 0;
    case 'f': return *(float*)it.ptr;
    case 'a': return *(char*)it.ptr;
  }
  return 0;
}

void configSet(int index, double v) {
  const MachineConfigItem& it = MACHINE_CONFIG[index];
  switch (it.type) {
    case 'l': *(long*)it.ptr = lround(v); break;
    case 'i': *(int*)it.ptr = (int)lround(v); break;
    case 'b': *(bool*)it.ptr = v != 0; break;
    case 'f': *(float*)it.ptr = (float)v; break;
    case 'a': *(char*)it.ptr = (char)lround(v); break;
  }
}

bool configValid(int index, double v) {
  const MachineConfigItem& it = MACHINE_CONFIG[index];
  if (isnan(v) || isinf(v)) return false;
  if (it.type == 'a') return v == NAME_Z || v == NAME_X;
  if (it.type == 'b') return v == 0 || v == 1;
  if ((it.type == 'l' || it.type == 'i') && v != floor(v)) return false;
  return v >= it.min && v <= it.max;
}

int configIndex(const char* key) {
  for (int i = 0; i < MACHINE_CONFIG_COUNT; i++) if (strcmp(MACHINE_CONFIG[i].key, key) == 0) return i;
  return -1;
}

// Checks between values. values[] in MACHINE_CONFIG order. Empty string = fine.
String configCrossCheck(const double* values) {
  const char* axes[3] = {"z", "x", "a"};
  for (int a = 0; a < 3; a++) {
    double start = values[configIndex((String(axes[a]) + "Start").c_str())];
    double speed = values[configIndex((String(axes[a]) + "Speed").c_str())];
    if (start > speed) return String("Start speed above the maximum speed (") + axes[a] + ")";
  }
  // as cncStepRateLimit(): pulse + the longer of pulse and direction set-up time between two steps of one axis
  double pulse = values[configIndex("cncPulse")];
  if (pulse < 1) pulse = 1;
  double dirSetup = values[configIndex("cncDir")];
  double rateLimit = 1000000.0 / (pulse + (dirSetup > pulse ? dirSetup : pulse));
  for (int a = 0; a < 3; a++) {
    if (values[configIndex((String(axes[a]) + "Speed").c_str())] > rateLimit) {
      return String("Maximum speed of ") + axes[a] + " above " + String((long)rateLimit) +
          " steps/s, the most the step pulse and direction set-up times allow";
    }
  }
  if (values[configIndex("aAct")] != 0 && values[configIndex("p1Use")] != 0) {
    return "The A1 axis and handwheel 1 use the same terminal (A1): choose one";
  }
  bool a2Inputs = values[configIndex("hxUse")] != 0 || values[configIndex("hzUse")] != 0 || values[configIndex("alUse")] != 0;
  if (a2Inputs && values[configIndex("p2Use")] != 0) {
    return "Handwheel 2 and the home switches / alarm use the same terminal (A2): choose one";
  }
  const char* ax[2] = {"x", "z"};
  for (int i = 0; i < 2; i++) {
    String a = ax[i];
    if (values[configIndex(("h" + a + "Use").c_str())] != 0) {
      if (values[configIndex(("h" + a + "Search").c_str())] == 0 || values[configIndex(("h" + a + "Latch").c_str())] == 0) {
        return "Home " + a + ": search and latch speeds must not be 0";
      }
    }
    if (values[configIndex(("l" + a + "Use").c_str())] != 0 && values[configIndex(("l" + a + "Min").c_str())] >= values[configIndex(("l" + a + "Max").c_str())]) {
      return "Soft limits " + a + ": MIN_LIMIT must be below MAX_LIMIT";
    }
  }
  return "";
}

void configDerived() {
  cncDirSign[CNC_X] = GCODE_REV_X ? -1 : 1;  // the step interrupt's copy (h4.ino)
  cncDirSign[CNC_Z] = GCODE_REV_Z ? -1 : 1;
  ENCODER_STEPS_INT = ENCODER_PPR * 2;
  ENCODER_STEPS_FLOAT = ENCODER_STEPS_INT;
  RPM_BULK = ENCODER_STEPS_INT;
}

// Stores every setting as it is now (not only the ones that differ from the firmware defaults), so that a firmware
// with other defaults - an update over WiFi, built without your my_machine.h - keeps this machine's values.
void storeMachineConfigAll() {
  Preferences cfg;
  if (!cfg.begin(MACHINE_CONFIG_NAMESPACE, false)) return;
  cfg.clear();
  cfg.putInt("v", MACHINE_CONFIG_VERSION);
  for (int i = 0; i < MACHINE_CONFIG_COUNT; i++) cfg.putDouble(MACHINE_CONFIG[i].key, configGet(i));
  cfg.end();
}

// Firmware 1.50: the machine settings are never replaced by the defaults without saying so. Until 1.49 a stored set
// that failed the checks (or was written by another settings version) was ignored as a whole, silently: the H4 then
// ran with the firmware's defaults (the owner's X did not go to HOME after Home All: the default HOME_OFFSET 0).
// Now the reason is kept here, logged, shown by the app in red, and programs, Home All and jogs are refused
// (cncStartRefusal) until the settings are saved again from the app.
char machineConfigProblem[160] = "";
bool machineConfigStored = false;  // a stored set is in use (false: the firmware's defaults, nothing was ever saved)
bool machineConfigFromMyMachine = false;  // this start stored the my_machine.h values (firmware 1.52)

// Called first in setup().
void loadMachineConfig() {
  for (int i = 0; i < MACHINE_CONFIG_COUNT; i++) machineConfigDefaults[i] = configGet(i);
#ifdef HAS_MY_MACHINE
  {
    // A firmware built with my_machine.h (the machine's LinuxCNC values) stores them whenever they are new to this H4:
    // at its first start, and again each time my_machine.h has other values than the last ones it stored (firmware
    // 1.52, the owner: "with an update all the machine's parameters must go in, as in LinuxCNC"). A fingerprint of
    // the my_machine.h values is kept ("mh"); corrections made later in the app stay until my_machine.h changes.
    // Until 1.51 they were stored only when nothing was stored yet, so an H4 that had a set already kept it.
    uint32_t mh = 2166136261u;  // FNV-1a over the values
    for (int i = 0; i < MACHINE_CONFIG_COUNT; i++) {
      double d = machineConfigDefaults[i];
      const uint8_t* b = (const uint8_t*)&d;
      for (size_t k = 0; k < sizeof(d); k++) mh = (mh ^ b[k]) * 16777619u;
    }
    Preferences check;
    bool open = check.begin(MACHINE_CONFIG_NAMESPACE, true);
    bool same = open && check.getInt("v", 0) == MACHINE_CONFIG_VERSION && (uint32_t)check.getUInt("mh", 0) == mh;
    // the scale of an axis changes: positions and stops kept in steps would be wrong (as a save from the app does)
    bool scale = false;
    if (open && !same) {
      const char* keys[] = {"encPpr", "zSteps", "zScrew", "xSteps", "xScrew", "aSteps", "aScrew"};
      for (const char* k : keys) {
        int i = configIndex(k);
        if (check.isKey(k) && check.getDouble(k, 0) != machineConfigDefaults[i]) scale = true;
      }
    }
    check.end();
    if (!same) {
      storeMachineConfigAll();
      Preferences put;
      if (put.begin(MACHINE_CONFIG_NAMESPACE, false)) {
        put.putUInt("mh", mh);
        put.end();
      }
      if (scale) {
        Preferences pref;
        if (pref.begin(PREF_NAMESPACE, false)) {
          pref.clear();
          pref.end();
        }
      }
      machineConfigFromMyMachine = true;
    }
  }
#endif
  Preferences cfg;
  if (cfg.begin(MACHINE_CONFIG_NAMESPACE, true)) {
    int version = cfg.getInt("v", 0);
    if (version != 0 && version != MACHINE_CONFIG_VERSION) {
      snprintf(machineConfigProblem, sizeof(machineConfigProblem), "Machine settings of another version (%d) were not used: "
          "check every value in the app (Settings, Machine) and save", version);
    }
    if (version == MACHINE_CONFIG_VERSION) {
      double values[MACHINE_CONFIG_COUNT];
      for (int i = 0; i < MACHINE_CONFIG_COUNT; i++) {
        const MachineConfigItem& it = MACHINE_CONFIG[i];
        values[i] = machineConfigDefaults[i];
        if (cfg.isKey(it.key)) {
          double v = cfg.getDouble(it.key, values[i]);
          if (configValid(i, v)) values[i] = v;
        }
      }
      // A stored set that does not pass the checks is not used (the defaults are in effect), and that is said.
      String why = configCrossCheck(values);
      if (why.length() == 0) {
        for (int i = 0; i < MACHINE_CONFIG_COUNT; i++) configSet(i, values[i]);
        machineConfigStored = true;
      } else {
        snprintf(machineConfigProblem, sizeof(machineConfigProblem), "The saved machine settings were NOT loaded (%s): "
            "the firmware's defaults are in effect. Check every value in the app (Settings, Machine) and save", why.c_str());
      }
    }
    cfg.end();
  }
  configDerived();
}

// The scale of an axis (steps per mm) or of the encoder changed: positions and stops stored in steps
// would be wrong, so the saved H4 state is cleared (as the H4 does when its storage format changes).
bool configScaleChanged(const double* values) {
  const char* keys[] = {"encPpr", "zSteps", "zScrew", "xSteps", "xScrew", "aSteps", "aScrew"};
  for (const char* k : keys) {
    int i = configIndex(k);
    if (values[i] != configGet(i)) return true;
  }
  return false;
}

// ------------------------------------------------------------------ for the web page (wifi.ino)

String machineConfigJson() {
  String json = "{\"items\":[";
  for (int i = 0; i < MACHINE_CONFIG_COUNT; i++) {
    const MachineConfigItem& it = MACHINE_CONFIG[i];
    if (i > 0) json += ",";
    json += "{\"k\":\"" + String(it.key) + "\",\"t\":\"" + String(it.type) + "\",\"g\":\"" + it.group + "\",\"l\":\"" + it.label +
        "\",\"u\":\"" + it.unit + "\",\"min\":" + String(it.min, 4) + ",\"max\":" + String(it.max, 1);
    if (it.type == 'a') {
      json += ",\"v\":\"" + String((char)configGet(i)) + "\",\"d\":\"" + String((char)machineConfigDefaults[i]) + "\"";
    } else {
      json += ",\"v\":" + String(configGet(i), 6) + ",\"d\":" + String(machineConfigDefaults[i], 6);
    }
    json += "}";
  }
  json += "],\"a1Name\":\"" + String(NAME_A1) + "\"}";
  return json;
}
