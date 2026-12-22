# NanoEls H4 as a CNC controller — setup guide

Everything needed to wire, flash, set up and run the H4 with this fork's CNC firmware, from the box to the first
part. Details of the G-code language, the Grbl protocol and the settings are in [CNC.md](CNC.md); the original
lathe functions (threading, turning, ...) are in [README.md](README.md) and keep working as before.

**Status:** the firmware is tested on a PC (G-code compared line by line with LinuxCNC 2.9, motion simulated) but
not yet on many real machines. Do the first runs in the air, slowly, with a hand on the power switch.

Contents: [1 What you need](#1-what-you-need) · [2 Power](#2-power) · [3 Wiring](#3-wiring) ·
[4 Flashing](#4-flashing-the-firmware) · [5 Your machine's values](#5-your-machines-values) ·
[6 WiFi and the web page](#6-wifi-and-the-web-page) · [7 First start checklist](#7-first-start-checklist) ·
[8 G-code and CAM](#8-g-code-and-cam) · [9 Running a program](#9-running-a-program) ·
[10 Jogging and the gamepad](#10-jogging-and-the-gamepad) ·
[11 Self-test and diagnostics](#11-self-test-and-diagnostics) · [12 Safety](#12-safety) ·
[13 Troubleshooting](#13-troubleshooting) · [14 Limits of this controller](#14-limits-of-this-controller)

## 1 What you need

- A NanoEls H4 (see [parts.md](parts.md) to build one, [h4.pdf](h4.pdf) for its datasheet).
- Step/direction stepper drivers (open or closed loop) for X, Z and, for a rotary axis, C, with their own power
  supply. The H4 only gives the step, direction and enable signals.
- A USB-C phone charger (5 V, 1 A is plenty) to power the H4.
- Optional: home switches for X and Z, a spindle encoder (lathe functions), a phone, tablet or computer on the
  same WiFi (web page), an Android phone and a PS4 / PS5 gamepad (jogging).

## 2 Power

- The H4 is powered **only by 5 V on its USB-C port**, protected by a 300 mA fuse. With WiFi, programs are sent
  over the air, so USB is used for power alone; a charger is enough.
- The drivers have their own supply (12-80 V depending on the driver). Never connect that voltage to an H4
  terminal: **every H4 terminal takes at most 5.5 V**.
- Ground: the drivers' signal inputs are opto-isolated, so their power ground and the H4 ground are separate.
  Join grounds only where this guide says so (switches, alarm, external 5 V).

## 3 Wiring

![h4 back](https://github.com/kachurovskiy/nanoels/assets/517919/bd0fd006-5bda-4b00-a66b-ec7d7cab502e)

All terminals are on the back: pluggable screw terminals, 3.5 mm pitch.

### 3.1 Terminals

| Terminal | Pin | Use in CNC | ESP32 pin |
|---|---|---|---|
| **Z axis** | 5V / ENA / DIR / STEP | Z driver (axial, along the bed) | ENA 16, DIR 17, STEP 18 |
| **X axis** | 5V / ENA / DIR / STEP | X driver (cross slide, radial) | ENA 8, DIR 19, STEP 20 |
| **A1** | 5V / ENA / DIR / STEP | C driver (rotary: chuck or dividing head), or handwheel 1 | ENA 9, DIR 10, STEP 11 |
| **A2** | 5V / ENA / DIR / STEP | inputs: ENA = **A21 home X**, DIR = **A22 home Z**, STEP = **A23 driver alarm**; or handwheel 2 | 12, 13, 14 |
| **Encoder** | GND / 5V / ENCB / ENCA | spindle encoder (lathe modes, G33/G76/G95), and the GND for switches | 7, 15 |

A terminal is either an output or an input: A1 cannot drive the C motor and read handwheel 1 at the same time, A2
cannot take home switches and handwheel 2 at the same time (the settings refuse it).

### 3.2 Stepper drivers (Z, X, A1)

The H4 sinks the signals ("common anode"): the driver's `+` inputs go to 5 V, the `-` inputs to the H4 pins.

| H4 terminal pin | Driver input |
|---|---|
| 5V | `PUL+`, `DIR+`, `ENA+` (all three) |
| STEP | `PUL-` |
| DIR | `DIR-` |
| ENA | `ENA-` |

- The drivers' signal inputs must accept **5 V** (most do; drivers marked "24 V only" need resistors or a 5 V
  setting - see their manual).
- The 5V line of each terminal goes through a 200 Ω resistor, which is too weak for some drivers (three
  optocouplers on one line). If a motor misses steps, moves erratically or does not enable: feed `PUL+`, `DIR+`,
  `ENA+` from a separate regulated **5 V** supply instead, and join that supply's GND to the H4 encoder `GND`.
- **Enable**: the H4 keeps ENA high (no current) to enable the driver and pulls it low to release the motor
  (the setting "disable the driver when stopped" for open-loop drivers, or an axis switched off on the H4). If your driver works the other
  way round (motor free when it should hold), leave ENA unconnected: the driver is then always enabled.
- Step pulse length, direction set-up and direction hold time are settings (`CNC_STEP_PULSE_US`,
  `DIRECTION_SETUP_DELAY_US`, `DIRECTION_HOLD_US`, LinuxCNC `STEPLEN` / `DIRSETUP` / `DIRHOLD`); 5, 10 and 10 µs suit
  almost every driver. Take the values from a working LinuxCNC `.ini` or the driver's datasheet, not shorter.
- Use shielded cable for the signals, keep it away from motor wires, connect the shield to GND at the H4 end only.
- A wrong direction is fixed in the settings (*Invert direction*), not by rewiring.

### 3.3 Home switches and driver alarm (A2)

| A2 pin | Connect |
|---|---|
| ENA (A21) | home switch X, one wire; the other wire to GND |
| DIR (A22) | home switch Z, one wire; the other wire to GND |
| STEP (A23) | driver alarm outputs and the E-stop contact (all together, see [CNC.md](CNC.md#home-switches-limits-and-driver-alarm-wiring)) |
| 5V | nothing |

GND is the `GND` of the Encoder terminal (use a small terminal strip for the switch and alarm ground wires).

- The inputs have pull-ups to 5 V: they read a switch, an open-collector (NPN) sensor or a driver's alarm
  transistor that connects them to GND. **Never** connect a sensor that outputs 12 or 24 V (PNP sensors) directly.
- Switches may be normally open or normally closed: one setting per switch. Normally closed is safer (a broken
  wire reads as "pressed").
- A switch can also be the limit at its end of travel: *The switch also stops everything*. After it has stopped the
  machine, jog off the switch and **Home All** again before the next program (firmware 1.28, setting *After a limit
  switch stopped the machine, Home All again*; the stop is immediate, a motor or belt may have slipped).
- **Home check** (*Machine*, *Position*, firmware 1.29): has an axis moved since Home All (lost steps, a skipped
  belt)? Each axis goes to its switch again the way Home All found it, the difference is shown (e.g. `Home check:
  Z -0.002 mm OK X +0.004 mm OK`) and it goes back to where it was; nothing is corrected. Further off than the
  setting *Home check: the switch may be this far ...* (0.05 mm), or the switch found more than 2 mm early or not
  at all: that axis counts as not homed, Home All again. Useful before a long program or after a crash.
- NPN inductive sensors: their supply (often 12-24 V) has its own ground; join that ground to the H4 GND.

### 3.4 Spindle encoder

| Encoder terminal | Encoder wire |
|---|---|
| GND | 0 V (usually black) and the shield |
| 5V | supply (usually red) - only for 5 V encoders, at most 100 mA |
| ENCA / ENCB | the two signal wires (swap them if the angle counts backwards) |

**Which way it counts:** with the lathe turning the way it cuts, the chuck angle on the Lathe screen must go up (*0°
here*, a quarter turn forward: about 90°). About 270° means it counts backwards: the turning passes then stand still
and Feed and threads go the wrong way. Swap ENCA and ENCB, or (firmware 1.58) turn on *Machine parameters, Spindle
encoder, Encoder counts the other way*, which does the same.

An encoder that needs more than 5 V (e.g. 12-24 V open-collector types) gets its own supply; join its 0 V to the
H4 GND and connect only A and B to the H4. The encoder is needed for the lathe functions, G33 / G76 threading and
G95; a polar milling machine (chuck turned by the C motor) does not need it.

### 3.5 What the H4 does not have

- **No spindle output**: `M3` / `M4` / `M5` / `S` are read and ignored; switch the spindle or router by hand
  (or with its own controller).
- **The emergency stop is hardware**: a normally closed button that cuts the drivers' and the spindle's power. A
  second contact of it can go to A23 together with the driver alarms ([CNC.md](CNC.md#home-switches-limits-and-driver-alarm-wiring)),
  so that the H4 also stops and says *Driver alarm or E-stop*; the input alone is not an emergency stop. After it
  was pressed, home again: the drivers may have lost their position.
- No probe input, no coolant output.

## 4 Flashing the firmware

**Without the Arduino IDE** (general default values; your machine's values are then set on the page, section 5):
on a computer with Chrome or Edge, download `h4-firmware-<version>-usb.bin` (the one with **usb** in its name: the whole flash) from the
[Releases](https://github.com/Marioskiv/nanoels-cnc/releases) entry *H4 CNC firmware*, plug the H4 in by USB, open
[esptool-js](https://espressif.github.io/esptool-js/), *Connect* (choose the H4's port), *Flash Address* `0x0`,
choose the file, *Program*, then unplug and replug the H4. This clears the H4's stored settings (not its G-code
files). Never write the plain `h4-firmware-<version>.bin` at `0x0`: it is only the firmware, for updates over WiFi,
and the H4 would not start (writing the `-usb.bin` mends it). If it does not connect, try another USB cable (some carry
only power).

**With the Arduino IDE** (needed for your own `my_machine.h`):

1. Install the [Arduino IDE](https://docs.arduino.cc/software/ide-v2).
2. *File > Preferences > Additional boards manager URLs*: add
   `https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json`.
3. *Boards Manager*: install **esp32** (by Espressif). *Library Manager*: install **Adafruit TCA8418**.
4. Download this repository, open `h4/h4.ino` (the folder must stay named `h4`, with all its files).
5. *Tools*: Board **ESP32S3 Dev Module**, Flash Size **16MB (128Mb)**, PSRAM **QSPI PSRAM**, Partition Scheme
   **16M Flash (3MB APP/9.9MB FATFS)**, Port: the one that appears when the H4 is plugged in.
6. Upload. This first installation is over USB; **later updates go over WiFi**: the Android app compares the H4's
   firmware with the newest `firmware-v...` release of this repository and offers it (*Install*), or the page's
   *Firmware update* takes a `.bin` (the Releases entry *H4 CNC firmware*, or *Sketch > Export Compiled Binary*). The H4 keeps its
   machine settings through an update: with `my_machine.h` they are stored in the H4 at its first start, and
   *Save and restart* in *Machine settings* stores all of them.

## 5 Your machine's values

Put your machine's numbers in `h4/my_machine.h` (copy `my_machine.h.example`). A firmware built with it stores
those numbers in the H4 whenever they are new to it (firmware 1.52): at the first start, and again after an update
whose `my_machine.h` has other numbers - also over values stored before. Corrections made later in the app stay
until `my_machine.h` itself changes. The public firmware (built without `my_machine.h`) never touches the stored
values. It is not part of the repository,
so a newer firmware copied over the folder keeps it. Everything can also be changed later on the web page
(*Machine settings*, stored in the H4; *Defaults from the firmware* goes back to `my_machine.h`).

In the app (app 1.70) the machine settings have a screen of their own, **Machine parameters**: a page per axis (Z, X,
C) with its drive, motion, home switch and limits, then the H4's other groups. Each axis page calculates the drive from three values: the driver's
steps per motor turn (its DIP switches), the **ratio motor : screw** as teeth (`1:1` direct, `20:30` a 20-tooth motor
pulley and a 30-tooth screw pulley; two stages `20:48 20:86`), and the screw pitch (degrees per turn of the chuck for
the rotary axis: a chuck has no screw, one chuck turn is always 360, never 0). The result, steps per mm (or per degree),
is shown as you type (and what the axis has now when the page opens), and *Motor steps per screw turn* /
*Travel per screw turn* are filled in. **Fine adjustment by measuring**: move the axis by a known amount (e.g.
`G1 X20 F300`), measure it, write both, **Correct** (the travel per screw turn is corrected). Then *Save and restart*.

**Saved settings are never replaced silently (firmware 1.50).** If the H4 finds saved machine settings it cannot use
(they fail a check, or come from another settings version), it runs on the firmware's defaults but says so: a red
line at the top of the app, and programs, Home All and jogging from the app are refused with that reason until the
values are checked and saved again in *Machine settings*. The lathe modes are not changed.

**Directions: the lathe modes and GCODE (firmware 1.53).** The H4's lathe modes count Z+ towards the chuck and X+
towards the centre; LinuxCNC (and ISO) the other way. Set *Invert direction* so that the lathe modes are right (the
H4's arrow keys: left = towards the chuck, up = towards the centre; turning and threads then go the right way), then
switch on *GCODE counts X / Z the other way than the lathe modes* on the X and Z pages: G-code, the .ini's homing
values (HOME_SEARCH_VEL, HOME_OFFSET, HOME, MIN / MAX_LIMIT) and the converter's programs keep LinuxCNC's sense, and
every button, the gamepad, the H4 keys and the lathe drawing move the axis the same way on the machine.

**Router on the chuck centre (X).** On the X page, *Where the switch is (HOME_OFFSET)* places X 0. Home All, move X
until the router is exactly on the chuck centre, read *machine X* (Machine, Position; the X page shows it too). New
HOME_OFFSET = the present HOME_OFFSET minus that reading (e.g. -20 - 4.039 = -24.039); change MIN and MAX by the same
amount so the limits stay in place; Save and restart, Home All: X 0 is then the chuck centre.

**GCODE and the lathe modes stay apart (firmware 1.51).** The app never changes the H4's mode by itself. In a lathe
mode the app's jog (buttons, gamepad) is the H4's own arrow keys (Z and X, the H4's step; the H4 stays in its mode);
a program, MDI, Home All and a home check are refused until the **GCODE** button (Control screen) or the H4's keys
choose GCODE. After a firmware update the app waits for the H4 and says when the new version runs and is kept.

| Value | Meaning | From a LinuxCNC `.ini` |
|---|---|---|
| `MOTOR_STEPS_X`, `SCREW_X_DU` | steps per screw turn, travel per turn (deci-microns: 2 mm = 20000) | steps per mm = \|`STEP_SCALE`\| |
| `SPEED_MANUAL_MOVE_X` | top speed (G0, jogging), steps/s | `MAX_VELOCITY` x steps per mm |
| `ACCELERATION_X` | steps/s² | `MAX_ACCELERATION` x steps per mm |
| `INVERT_X` | direction | check with a move (the sign of `STEP_SCALE` does not carry over) |
| `BACKLASH_DU_X` | backlash, deci-microns | `BACKLASH` |
| (same for `_Z`, and `_A1` for C) | for a rotary A1, travel per turn is in degrees x 10000 | |
| `ACTIVE_A1`, `ROTARY_A1` | C motor connected to A1, rotary | |
| `HOME_X_*`, `LIMIT_X_*` (and Z) | home switch and soft limits | `HOME_SEARCH_VEL`, `HOME_LATCH_VEL`, `HOME_FINAL_VEL`, `HOME_OFFSET`, `HOME`, `MIN_LIMIT`, `MAX_LIMIT`: same numbers |
| `HOME_Z_FIRST` | Home All order | `HOME_SEQUENCE` |
| `SPINDLE_PAUSES_GCODE` | pause when the spindle stops | **false** for polar milling |

Keep the numbers in steps exact: for a rotary axis pick the smallest "screw" that gives whole steps
(e.g. 91.733333 steps/degree = 1376 steps per 15°).

## 6 WiFi and the web page

0. **Antenna:** the H4's ESP32-S3-WROOM-**1U** has no antenna of its own, only a small U.FL (IPEX) socket. Fit a
   2.4 GHz WiFi antenna (U.FL, or a U.FL to SMA lead with a router antenna) with the H4 switched off. Without it
   the signal is about -90 dBm: the tablet may still see the H4 right next to it, but the H4 cannot stay on a router.
   The first start after a USB installation can take a minute or more before the WiFi appears (the H4 prepares
   its 9.9 MB file storage once).
1. **Everything is set in the [H4 CNC app](../android/README.md)** (Android), *Settings, Connection*. Two ways:
   - **Direct with the H4**: the tablet joins the H4's own network **`H4`**, password **`12345678`** (the password
     can be changed there), address `192.168.4.1`, no router. The steadiest beside the machine; the tablet has no
     internet meanwhile. The app joins that network by itself (from Android 10 Android asks once: allow it).
   - **Through the router**: the app lists the networks the H4 sees (2.4 GHz, with their signal), you tap yours and
     write its password; the H4 restarts and joins it, the tablet goes back to its own WiFi and the app **finds the
     H4's new address by itself** (a search on the WiFi, UDP port 4210). A router that is not found at the start
     (wrong password, 5 GHz, out of reach): the H4 opens its own network `H4` again.
2. At the first start, and whenever no router is set, the H4 is on its own network: the display shows
   `WiFi H4`, `Password 12345678`, `Address 192.168.4.1` in turn. Open the app: while it finds no H4 it shows a
   panel with **Find the H4**, **Direct with the H4**, **Connection settings**, **Address by hand** and **Demo**.
3. The **SETTINGS key** on the H4 (while not ON) switches between its own network and the stored router; the H4
   restarts when no axis moves. The top right of the display shows the WiFi state: `W 62` on the router (signal
   quality %), `AP1` own network with 1 device connected, `W..` joining, `W--` no WiFi. When the router is lost the
   display says `WiFi lost` and that the SETTINGS key gives the own network.
4. A browser on any phone, tablet or computer opening the H4's address gets only its small **emergency page**
   (status, STOP, *Zeros checked*, firmware update, lasting log); the connection is set in the app only.

The page **never scrolls** (but *Settings*, whose pages scroll with the finger): every screen fits the phone or tablet, upright or turned. Screens are chosen with the
**button at the top left** that names the screen you are on: a tap rolls the list of screens down under it, a choice
rolls it up again (or swipe left / right; the phone's Back key goes to the screen before). Axes are always in the
order **Z, X, C**, as in the lathe drawing, on the H4's own keys and on the gamepad's sticks. What does not fit is on sub-tabs (e.g. *Run | Files | Path*), on pages (‹ 1/2 ›) or in a pop-up.
On a tablet turned sideways the parts of a screen sit side by side. **STOP** is always at the top right; beside it the clock (in the app also the tablet's battery and WiFi: the app runs full screen, see *Settings, Screen and jog*). Messages
also appear for a few seconds; a red dot on *Machine* means a new message, *CNC (G-code)* shows the progress while a
program runs.

- **The screen is the H4's mode** (app 1.75 / firmware 1.54): the app opens on **Lathe**, which puts the H4 in a
  lathe mode; **CNC (G-code)** puts it in GCODE mode, ready for programs. Nothing of G-code is shown on the Lathe
  screen. A mode changed on the H4's own keys brings the app to the matching screen; when the H4 refuses (something
  runs) the app stays where it was and says why. *Machine*, *Machine parameters* and *Settings* belong to both.
- **Control** (*CNC (G-code)*; the program, files and path are opened from its buttons *Files / Path / Program*,
  with *‹ CNC Control* to come back): Z / X / C in work coordinates with the machine position under them and a ZERO per axis (it asks
  first; on a polar machine X0 must stay the chuck centre); the step (.001 ... 10, or **Cont**) and the **jog
  lock** 🔒; the **jog buttons** X−/X+, Z+/Z−, C+/C− (a tap is one step; with *Cont* the axis moves while the
  button is held and stops when it is released) or a **jog wheel** (tap an axis, turn); START / HOLD, feed and
  rapid overrides (F / R open a pop-up), Home, Macros (your own one-line G-code buttons, kept in that phone or
  browser), MDI and Files. With the jog lock on, the jog buttons and the wheel do nothing until 🔒 is pressed, and
  lock again 15 s after the last move.
- **Lathe** (*Τόρνος*), in short. The screen is laid out in that order: on the left *where the tool is now* (Z, X
  from the zero) and the drawing; on the right **1 · Part** (its size before any cut), **2 · Zero** and **3 · Operation**
  (only what this cut does). (1) **Part** (Ø, length out of the jaws; the operations on the part wait for it); (2) **Touch Z0** on the face and
  **Touch Ø → X0** with the measured Ø (again after *New tool* or *New part*;
  after an H4 restart confirm them: the screen holds START until then); (3) choose the operation, fill the form (or a standard thread / taper), look at the drawing and
  **▶ Simulate**; (4) hold **START**; (5) after a turning, *I measured Ø…* and, if needed, the correction pass. For
  several operations in a row use **Sequence**. The details:
- **Lathe** (*Τόρνος*): the H4's own lathe modes (feed, turning, facing, taper, thread, parting, sphere, constant
  feed): large X / Z readout, spindle speed and angle, a side view with Z0, the stops and the tool, and what the
  H4 is set to (mode, feed or pitch, passes, starts, cone ratio, external / internal, stops, current pass).
  Updated about 7 times a second. Work is set from the part's zero, as on the H4 keys: **Z0** on the face, **X0**
  on the centre line from a measured diameter (**Ø → X0**, the H4's numpad + A); **How?** on the screen explains it.
  **How X and Z are shown** (*Settings, Appearance, Lathe X / Lathe Z*; kept in the H4, so the H4's own display
  and this page show the same; the **Ø / R ⚙** button in the form's X group opens it):
  - *Lathe Z*: **as on lathes (ISO, default)** - Z0 on the face, negative towards the chuck (a 20 mm long turning
    goes from Z 0 to Z -20; positive Z is the air in front of the face); or **as the original H4** - positive
    towards the chuck.
  - *Lathe X*: **diameter Ø (default)** or **radius R**, both positive and getting smaller towards the centre; or
    **as the original H4** - the radius from X0, growing towards the centre (with X0 on the centre line the
    outside is negative, e.g. -10 for Ø 20). The H4's display marks a diameter with Ø instead of X.
  Only the showing changes: the motion, the stops and the keys stay the H4's. The keys take numbers without a sign
  (the arrow gives the direction), so they work the same in every view, with one difference: **with X shown as a
  diameter, a number typed for X is a diameter** (numpad 30 + X: "the tool is on Ø 30"; numpad 2 + ↑ / ↓: 2 mm of
  diameter, 1 mm of radius), as on a lathe in diameter mode. numpad + A takes a diameter in every view. The jog
  step (STEP) stays a distance of the tool (radius). The GCODE mode is never affected: it shows the G-code
  coordinates.
  **Two zeros:** the lathe modes and the G-code mode each keep their own zero (X and Z). A touch-off for turning
  never moves the G-code (polar) zero, and a zero set in the G-code mode (keys, G10 L20) never moves the lathe one;
  the H4 changes to the right one when the mode changes. Both are kept like the H4's own zero: no Home needed,
  kept through a restart if the axes were not moved by hand meanwhile.
  **Safe place** (as a CAM's clearance / retract): each operation's form has *Safe distance Z* and *Safe distance X*
  (5 mm by default; more if you want; 0 = no move on that axis). The safe place is that far outside the part (inside
  a bore, towards the centre, for internal work) and that far to the right of the operation, so it follows the part.
  At START the tool first goes there, X first, then Z, then the H4 runs the operation; after a normal end it goes
  back there. A left-hand thread (it starts at the chuck end) goes out to the safe X, then along Z to its start from
  outside. STOP stops these moves too, and after a STOP nothing moves by itself. Feed, constant feed and taper start
  where the tool stands. Pick the operation with its button in step 3 (its list rolls down under it) and fill its form: Z values
  (green: start, length) and X values (orange: part Ø and final Ø) side by side, or a preset. **In the forms Z is
  always a positive number of mm from the face towards the chuck**, in every Z view: start 10, length 30 = from 10 to
  40 mm into the part (the H4's display and the drawing's lines show that place as Z -10 … -40 in the ISO view).
  The side view draws the part from its zero (face at Z0, its diameter), the material that comes off and the
  tool's path pass by pass; **▶ Simulate** runs the tool along it. Presets: metric and UNC threads, Morse and other tapers, spheres; every value stays editable, with the
  page's own number pad. Filling the form moves nothing and sends nothing. **Hold START**: the page sends the values
  with the same functions the H4 keys use (only while the H4 is OFF and nothing moves) and presses ON as many times
  as the H4's own setup steps need; the H4 then moves the tool to the start point by itself and cuts, and refuses
  as it does from the keys. Taper, feed and parting start where the tool stands. **STOP** turns it OFF. Inch
  measure: set the values on the H4 keys.
  **Arrows**: the buttons beside a value show where its point moves in the drawing (chuck left, face right, centre
  line up, outside down; as the H4's ↑ key, up is towards the centre): Z places **◀** towards the chuck / **▶**
  towards the face; Z lengths **◀** longer / **▶** shorter; diameters **▲** smaller / **▼** larger; the sphere's
  radius X **▲** more / **▼** less. Safe distances, passes, feed, pitch and starts keep − / +. A turning or thread start inside the part
  is pointed out: the tool goes in straight there at every pass (it needs a tool that also cuts on its side).
  **The drawing**: with a Part it always shows the whole part out of the jaws at the same scale (a changed value
  moves the cut, the scale stays), with the face (Z0), the jaws and the centre line (X0) named; without a Part
  (feed, taper) the operation at the largest size that fits; **⤢ All** also the upper half; **⊙ Close** about 24 mm around the tool, following it in the simulation and while the H4
  works. Two fingers zoom, one finger moves the drawing, a double tap goes back. While the simulation or the H4 runs it
  shows *Pass k of n*.
  The part is drawn as a half section, as on a drawing: below the centre line cut open (hatched material, the bore,
  the thread's teeth), above it seen from outside (the bore hidden, dashed; the thread as helix lines). The tool has
  the shape of the operation: an 80° insert for turning, facing and taper, a V of the thread's angle (60°, 55° or
  30°), a parting blade, a round insert for the sphere, and for inside work a boring bar along Z coming out of the
  hole.
  **Part** (button in the zero row): declare the part once - part Ø, how far it sticks out of the jaws (measured
  from the face, after *Touch Z0*), bore Ø for a tube. The drawing then shows the real part and the jaws; the forms
  take the part Ø from it (the largest over the operation's length); an operation that would come closer than 2 mm
  to the jaws, or turn through a tube's wall, does not start. When an operation started from this screen ends, the
  H4 reports it (firmware 1.17: `lathe.done`) and the app takes that material off the part - after a STOP only the
  passes that were finished. *Touch Ø → X0* corrects the part Ø while nothing was cut. The part is kept in the
  tablet, in a frame that zeroing does not move; after an H4 restart the app asks to check it. Work done from the
  H4 keys is not known to the app: *New part* starts again.
  **No ready-made numbers** (app 1.33): the forms start empty (a dash), only the safe distances (5 mm) and the starts
  (1) are set; START waits and the note says what is still to fill in. *Touch Ø → X0* fills the part Ø of the
  outside operations with the measured Ø; a declared *Part* fills it too. An arrow on an empty Z place starts from
  where the tool stands. The drawing marks where the operation starts (a green flag with an arrow along the first cut).
  **The zeros stay** where they were touched on the part (Z0 on the face, X0 from the measured Ø): every value is
  measured from them, also after facing or turning, and the H4 keeps them when switched off.
  **ZERO Z / ZERO X** (firmware 1.54): two large buttons show from the H4 whether each zero is set (✓) or still
  needed (✗). The H4 itself keeps this, so a zero set from the app or from the H4's keys (X / Z, numpad + A) counts
  the same, on any tablet. An operation that uses the zeros (Turning, Facing, Thread, Sphere: Z0 and Ø → X0;
  Parting: Ø → X0) does not START while one is needed - the first use, **New tool** (button next to the zeros), a
  **New part** (Z0 on its face; on a part not cut yet *Touch Z0* also moves the part's face there); the note under
  the form says which and why. After an H4 restart the zeros are kept: the note asks to confirm them (*The zeros are
  right*) or to touch them again. On the Lathe screen the **jog box** is the one of the CNC screen (see section 10), without C;
  it is hidden until **Jog ▾** is pressed (app 1.79, the tablet keeps the choice). The gamepad moves Z and X together.
  Stops left by an operation are shown above it with **Clear stops** (a jog button clears them first). Since firmware
  1.57 there is no **SYN** wait after a stop is cleared (the original H4 held Z until the spindle turned back into
  step): Z moves at once and Feed takes the spindle from where Z stands (the old thread phase is not kept; the
  operations' own passes still wait for the spindle). Feed, Constant feed and Taper start where the tool stands and are
  not held.
  **Speed and feed**: under Turning, Facing, Parting, Sphere and Taper the note gives a starting point for the
  material and tool chosen there (aluminium, mild steel, stainless, brass / bronze, plastic; carbide or HSS): the
  spindle rpm for the operation's largest Ø (1000 Vc / π Ø, at most the lathe's 1000 rpm; Parting at 60 % of Vc),
  the feed for roughing / finishing and, when the depth per pass is deep for the material, the number of passes
  (*Set n passes*). Conservative workshop values for a light lathe, not a standard's table; the spindle is set by
  hand. Not for threads.
  **Sequence** (recipe): fill a form as usual and add it as a step with its tool number (*Sequence* → *+ Add this
  one*); steps can be moved up / down, given another tool, edited in their form (✎, then *Save the form into step
  k*) or removed. *Run the sequence* loads step 1 into its form; each step is started with START as usual - nothing
  starts by itself. After a step ended normally the note offers **Next step ›** (measure, correct, change the tool
  first); after a STOP the step stays. A step with another tool number than the one before says which tool to put
  in and asks for the touch-offs again. Recipes are saved in the tablet (named after their steps) and can be loaded
  again; *Export* / *Import* move one as text (only known operations and their own fields are taken in).
  **Measure and correct** (Turning): after a turning that ended normally the note asks for the Ø you measured
  (*I measured Ø…*). Still too large outside (too small in a bore): **Correction pass** sets one pass from the
  measured Ø to the final Ø (START it; afterwards the form's passes come back). Within 0.005 mm: on size. Too much
  came off: said, with the final Ø to set for the next part. The part's drawing takes the measured Ø, and after a
  thread Preparation the measurement is checked against the thread's tolerance.
  **Threads** (*Male* = bolt, *Female* = nut): choose the standard from the list - ISO metric coarse (M1.6 - M64)
  and fine (ISO 261 / 262), UNC and UNF, G pipe (BSP, 55°, ISO 228-1), Tr trapezoidal (30°, ISO 2904) - or **My own
  metric thread…** (the page's keypad asks the nominal Ø and the pitch, e.g. M20 × 1.25). For metric threads the
  page shows the ISO 965-1 tolerance of what to make first - a male thread's part Ø (class 6g, e.g. M10 × 1.5:
  9.732 - 9.968) or a female thread's hole Ø (class 6H, 8.376 - 8.676, with the drill) - and fills in the middle of
  it; the usual pitches use the standard's table, other pitches and the own thread its formulas (es = -(15 + 11 P),
  Td = 180 P^(2/3) - 3.15/√P, TD1 = 230 P^0.7 or 433 P - 190 P^1.22, in µm). UN, G and Tr threads are made to their
  nominal sizes (no tolerance table): check them with the mating part. Measure what you made and write that in
  *Part Ø now* / *Hole Ø now*: the thread depth is worked out from it to the *Final Ø* (male: the root - 60°
  d - 1.22687 P, G d - 1.280654 P, Tr d - P - 2 ac; female: the nut's major Ø - D, Tr D + 2 ac), and a measured Ø
  outside the tolerance is flagged. **Preparation ›** opens Turning set to make that part Ø (male) or bore that
  hole Ø (female) over the thread's length, with the tolerance shown there too. Each thread pass goes less deep
  than the one before - the depth after pass k of n is the full depth × √(k/n), so every pass takes about the same
  material (thread mode of this fork, also from the H4 keys; turning and facing keep the same depth each pass). The
  page also gives the insert angle (60°, 55° or 30°), a relief groove for the end of the length (cut first, with a
  grooving tool in *Parting*; a little past the thread, about two pitches wide - a workshop rule, not a standard's
  table) and the chamfer at the start. Order: Preparation, groove, chamfer, thread. Check with
  a nut / bolt and run START again with a final Ø 0.05 smaller (male) or larger (female) if it is tight; START again
  with the same values is a spring pass (the earlier passes run in the air). Both rely on the H4 keeping the thread
  in step with the spindle between runs: check it in the air first (two runs, the same groove).
  **Tapered pipe threads R / Rc** (ISO 7-1, 55°, taper 1:16; firmware 1.65, app 1.95): in the list under "R / Rc".
  The form takes the Ø at the face and the thread length for a tight joint; **Taper first** fills the Taper operation
  with the cone to turn (R) or bore (Rc) before the thread. During each pass X follows Z by 1:16 (`/lathe` `tt`, `td`);
  the retract clears the larger end before Z goes back. The drawing shows the thread straight.
  **Catch the thread…** (firmware 1.67, app 1.96; under Thread): to go on with a thread already cut after a stop, a
  new tool or an H4 restart. With the spindle stopped and the H4 OFF, put the tool tip into the groove (turn the chuck by
  hand, move Z with the arrows), then OK: the H4 takes this thread's pitch and starts and keeps where the groove is
  (`/lathe do=catch`); the next passes of that pitch cut in it, until *Forget it* (`clear=1`), a new part or a restart.
  Check it in the air first.
  **Continue from pass n** (firmware 1.67, app 1.96; turning, facing, threads): after a STOP in the middle, the note
  offers to go on from the pass it stopped in (`/lathe from=n`): the H4 first goes to the start, then cuts at that
  pass's depth. Offered while the form is the same as at that START.
  **Feed %** (firmware 1.67, app 1.96): while turning, facing, a taper, parting or constant feed runs, − / + at the
  bottom right change the feed in steps of 10 % (10 ... 200 %, `/lathe do=feed pct=`); at the end of the operation
  the feed is the form's again. Not for threads (their pitch), the gearbox or the sphere.
  **The spindle turns backwards** (app 1.96): an operation that follows the spindle only waits then (the tool stays
  at the start); the page says so in red (from `/status` `lathe.sg`, the spindle's count).
  **Infeed** (firmware 1.18): *Radial* (as before) or *Flank*: each pass also moves along the thread by its
  depth × tan of the flank angle, in the direction of the cut: 29.5° for 60° threads (metric, UNC/UNF); since
  firmware 1.64 (app 1.91) the app sends the angle of each thread, 14.5° for Tr (30°) and 27° for G (55°) (an older
  H4 cuts every flank infeed at 29.5°, so there the app cuts Tr and G radially), so the tool cuts with its leading edge (less chatter, a better
  finish; usual from a 1.5 mm pitch up). The H4 does it by starting each pass that much later on the spindle: the
  tool's Z start and stops stay the same. Sent with every thread START from this screen; after an H4 restart the
  thread mode from the H4 keys is radial. Check it in the air first (two runs, the same groove).
  **Taper**: *Large Ø* towards the chuck or at the face (any side, any direction); the H4's taper starts where the
  tool stands, and the page shows the Ø it starts from and ends at.
  **Taper by angle, chamfer**: the note under Taper shows the half angle α (and the included angle); *Angle…* sets
  Ø small from α (Ø small = Ø large - 2 L tan α). *Chamfer…* asks the size c and the angle (45°): outside, Ø large =
  the part Ø; inside (a hole's mouth), Ø small = the hole Ø. The taper is then set to start 1 mm in front of the face
  on the same line, and *Take the tool there* moves X, then Z - only when the tool already is in front of the face
  (in the air) and the zeros are set. One pass: a chamfer over 1 mm is better made in steps in steel.
  **Sphere**: *Convex* is a dome on the end of the part (face side), *Concave* a cove at the face corner; Radius X
  cannot pass the centre.
  The drawing and the values sent are checked against the H4's own mode functions run on a PC
  (`h4/test/lathe/run.sh`: every point of the H4 path on the drawing, within 0.05 mm).
- **G-code**: *Run* (start / pause / resume / **STOP**, overrides, one-line MDI), *Files* (upload, draw, test,
  delete) and *Path* (the drawing of the program).
- **Machine**: positions, Home All and the inputs; diagnostics; messages.
- **Settings**: *Appearance* (language English / Ελληνικά for every screen, theme, colours, number size), *Screen and jog* (jog buttons or wheel, jog lock on or
  off; in the Android app also the screen orientation: automatic, landscape or portrait), *Gamepad* (speeds, sticks, reverse an axis, what each button does), one page per group of
  machine settings, WiFi, firmware; in the Android app also *App update* (the app's version and a button that
  looks for a newer one at once; the app also looks by itself each time it opens; *App log*, in the app only, lists how its last 30 runs ended).

## 7 First start checklist

Do it in this order, the motors free to move, nothing in the chuck, a hand on the power switch.

0. **Axes ON**: the button beside STOP in the app (green = on) switches all axes on or off together; in the
   GCODE mode the keys **A** or **B** on the H4 do the same (in the lathe modes they stay A = X, B = Z). An axis
   that is off has its driver released and its motor free, and the H4 leaves it out of the position line. With
   an axis off, a program, a jog and Home All refuse to start and say so (firmware 1.45; before, they "ran"
   without the motor holding).
1. **Inputs**: on the page, *Inputs (terminal A2)* shows each switch. Free = not active; press each by hand =
   active. Wrong: change *Switch is normally closed* for that switch.
2. **Directions** (before homing): MDI `$X` (allows moves before Home All), then
   `G91 G1 X1 F100` - X must move away from the centre (positive X = larger radius),
   `G91 G1 Z1 F100` - Z must move away from the chuck / work,
   `G91 G1 C90 F1000` - the chuck must turn **clockwise seen from the tool** (ISO / LinuxCNC rule for a C axis
   turning the work), then `G90`. Wrong: *Invert direction* for that axis.
3. **Home All** (page button, L1 + Share on the gamepad, or `$H`): Z first, then X (setting). Check that each
   axis finds its switch and stops at `HOME`.
4. **Distances**: `G53 G1 X20 F300` and `G53 G1 Z-20 F300` - measure 20 mm (a wrong distance = wrong steps per
   mm or a driver microstep switch).
5. **Lost steps on C**: a mark on the chuck, `G0 C3600` then `G0 C0`: the mark must line up. If not, lower the
   C speed / acceleration (high C speeds mean tens of thousands of steps per second).
   **Driver alarms** (if wired to A23): one driver at a time, watch *Inputs*: running = not active, alarm (e.g.
   the driver's power off) = active; then set *Driver alarm* on and its polarity, and check that an alarm stops a
   slow move. **No steps at power-on**: a dial indicator on X and on Z, a mark on the C motor pulley; switch the H4
   off / on, reset, restart from the page and update the firmware, 10 times each without homing in between: nothing
   may move.
6. **Work offset**: touch the tool on the work and set zero: `G10 L20 P1 Z0` (or L1 + D-pad down on the gamepad);
   for a polar machine X 0 is the chuck centre and stays so.
7. **Self-test**: *Test* the program on the page (section 11).
8. **Air cut**: run the program with Z raised (e.g. `G10 L20 P1 Z-20` so the work zero is 20 mm lower), check
   *Diagnostics* (section 11), then cut.

## 8 G-code and CAM

- The H4 reads **RS274/NGC as LinuxCNC 2.9** does, for a lathe with X, Z and C: G0-G3 (arcs in the X-Z plane),
  G4, G7/G8, G10 L2/L20, G20/G21, G28/G30, G33, G43.1/G49, G53, G54-G59.3, the drilling cycles G73, G81, G82,
  G83, G85, G89 and the G76 threading cycle, G80, G90/G91, G90.1/G91.1, the G92 family, G93/G94/G95, M0-M2, M30,
  U/W. The full list is in [CNC.md](CNC.md#g-code-read). A line it cannot run exactly is refused with the line
  number and the reason - nothing is skipped silently.
- **Turning on the lathe**: in the CAM choose the **LinuxCNC turning** post (Fusion 360 "LinuxCNC Turning",
  FreeCAD's LinuxCNC lathe post): mm, tool nose compensation in the computer (not G41/G42), no turning cycles
  (G70-G72), arcs allowed.
- **Polar milling** (router on the cross slide, chuck on C): make a normal 3-axis XYZ milling program and convert
  it with the polar converter. Post: **LinuxCNC** (FreeCAD `linuxcnc`, Fusion 360 "LinuxCNC"; Generic GRBL works
  too): mm, cutter compensation in the computer (not G41/G42), arcs in the XY plane only, retracts to a clearance
  height. FreeCAD: set the feeds in the Tool Controller (0 gives moves without F, which are refused). Converter:
  [polar converter](https://marioskiv.github.io/polar-cnc-converter/) (output X Z C in G93). A milling program
  with Y moves cannot run on the H4 directly: it has no Y axis.
- Programs over WiFi: upload on the page (stored in the H4, up to several MB) or stream from a Grbl sender
  (UGS, gSender, CNCjs, bCNC) to the H4's address, port 23.

## 9 Running a program

1. Home All, set the work offset (section 7).
2. Upload the file on the page, press *Draw* to check the path, then *Start*.
3. **Feed override** (10-200 %, page buttons, gamepad D-pad up / down / left, Grbl senders): changes the feed of
   everything already planned at once; rapids 100 / 50 / 25 %. A program can switch the overrides off with M49
   or M50 P0 (as in LinuxCNC; the page then shows *off*) and on again with M48 or M50.
   *Pause* stops along the path and *Resume* continues; **STOP** brakes along the path and drops the rest of the
   program (the position stays known). The H4 keys work as well (ON / OFF).
4. Messages and refused lines appear under *Messages*. A home switch hit outside homing or a driver alarm stops
   all motion at once; after a driver alarm the machine counts as not homed (Home All again).
5. **Start from a line** (firmware 1.31, *Run*, *From line…*): after a STOP (*Messages* say `Stopped at line N`) or
   a broken tool. The H4 reads the program up to line N without moving (all modes, offsets, F as in a full run),
   goes up to the program's highest Z so far, across to the start of line N, pauses: switch the router on (new
   tool: touch off Z first), *Resume*: it goes down slowly to the start and carries on. Not after threading.
6. **Indexing** (app 1.97, its own screen in the menu): work with the chuck standing and C dividing. Choose *where*
   (periphery / face) and the *head* (a fixed tool, as on a shaper / a router); the screen shows only the work that
   fits:
   - periphery, fixed tool: **keyway / splines**, outside or in a bore: Z strokes towards the chuck at the stroke
     feed, back fast with the tool lifted, each stroke deeper by the depth per stroke; C turns 360 / n between the
     slots. A slot wider than the tool: more cuts beside it (C turned by the width on the Ø given). **Marks** (a
     scale): a short stroke along Z at each division, every 5th and 10th longer;
   - face, fixed tool: **marks** from the outer edge towards the centre (a dial);
   - face, router: **holes / marks** on a circle (the radius is where the router is put), in pecks or at once;
   - periphery, router: **holes / marks** across, or **slots** along Z with an end mill, deeper each pass. The
     router's axis must be at the centre height.

   The screen makes a G-code program (*Program* shows it) that runs in GCODE mode in G91 from where the tool
   stands: put the tool where the note under the values says (*Jog ▾* opens the jog box), then *PROGRAM ▸ START*:
   the page sends it as `indexing.ngc`, the H4 checks it and asks as for any program, and the CNC screen opens
   (*Pause*, *Resume*, **STOP**). C turns only with the tool clear of the part, and the program ends where it
   started, C too. The router is switched on by hand: the program stops at its start (*Resume* when it runs).
   Needed: the C axis on, and *Settings › GCODE mode › Pause the program when the spindle stops* off (the chuck
   stands: the program would wait); the page says so and does not start otherwise.

## 10 Jogging and the gamepad

- The H4's keys or the page's jog buttons (Z across: ← towards the chuck is Z−; X up and down: ↑ is X−): they move Z and X, held keys stop when released or when the page loses its
  connection.
  In the GCODE mode (firmware 1.45) a tap of an arrow key moves one step (0.01, 0.1 or 1 mm, the STEP key); a key
  held runs smoothly at 5 %, 20 % or 60 % of the axis's maximum speed for those steps and stops soon after it is let
  go (before: step - pause - step, and 1 mm at the full speed). Since firmware 1.56 the same in the lathe modes while
  the H4 is OFF (ON: the original behaviour, it may follow the spindle).
- **One jog box for CNC and Lathe** (app 1.77, firmware 1.56): the same step chips, buttons, wheel and speeds (Settings,
  Gamepad: the normal speed) on both screens; on the Lathe screen without C. In GCODE mode a step is a G91 G1 move;
  in a lathe mode the H4 makes the same move itself (its manual move, stops and soft limits as its keys), nothing of
  G-code, and the H4 stays in its lathe mode. The same button moves the same motor the same way in both.
- PS4 / PS5 gamepad. **What each button does is set in Settings, Gamepad**: for every button an action alone and
  one while the **safety button** (*Hold to move*) is held; which axis each stick moves (left stick left / right,
  right stick up / down). Nothing moves without the safety button; Home All, touch-off Z0 and Resume are offered
  only with it held; a map without a STOP or a safety button is refused. **Defaults** gives the layout of a
  LinuxCNC `gamepad.hal`: **hold L1** to move; left stick Z, right stick X, L2 / R2 C, R1 fast, L1 + Share Home
  All, L1 + D-pad down touch off Z, Options STOP, PS unlock (`$X`), D-pad up / down / left feed override
  +10 / -10 / 100 %.
  - **Dead zones** (app 1.49): for the left stick, the right stick and L2 / R2, in % of the full travel (defaults
    35 / 45 / 5 %, 0-90 %). Below its dead zone a stick or trigger moves nothing. The same page shows where each
    stick and trigger is now: grey band = dead zone, the marker turns green when it would move. With a worn gamepad
    whose released stick does not come back to the middle, first press **Centre sticks** (app 1.80, sticks let go):
    the rest position is taken off every reading; if it still moves, raise that dead zone until the released stick
    stays in the grey.
  - **Smoothing** (app 1.80, default 50 %, 0-90 %): the speed follows the stick with a time constant (50 % = 0.3 s),
    so a little more push does not make the axis jump; letting go of the stick or the safety button stops at once.
    The dead zone has hysteresis (3 % of the travel), so a stick trembling at its edge does not start / stop the jog.
  - **Android app** (recommended): pair the gamepad with the phone, open the app. See
    [android/README.md](../android/README.md).
  - Chrome on a phone or computer: the page reads the gamepad after a one-time browser setting (see *Settings, Gamepad*).
  - Without a phone: a plain ESP32 as a Bluetooth pendant, see [h4_ps4_pendant](../h4_ps4_pendant/README.md).
- On the page: the jog buttons or wheel of the *Control* screen (see section 6).
- Jogging respects the soft limits once homed. Speeds are set in *Settings, Gamepad* (also for the jog
  buttons with *Cont*).

## 11 Self-test and diagnostics

No instrument is needed to see whether the controller keeps up with a machine and a program: it measures itself.

- **Test a program** (page, *Files*, *Test*): the file is read and planned exactly as when it runs, but nothing
  moves. The message gives how many moves per second this H4 plans and how many the program asks for at most
  (any 32 moves in a row, at their programmed speeds), with the line. `OK, N times faster than needed`, or
  `TOO CLOSE`: then the machine would slow down there (the position stays exact); fewer, longer moves in the CAM
  or the converter help. The position, offsets and modes are the same afterwards.
- **Diagnostics** (page): measured while programs run, since the start of the last program (or *Clear*):
  - the longest step interrupt, next to the time between two steps at the highest step rate given - it must stay
    well below it;
  - how often an interrupt started more than 10 µs late (WiFi, flash, other interrupts) - should be 0;
  - the highest step rate given and the limit, 1 / (pulse + the longer of pulse and direction hold + set-up): with
    the defaults (pulse 4, hold 5, set-up 5 µs) 71 000 steps/s, with 5 / 10 / 10 µs (a typical LinuxCNC `.ini`)
    40 000 steps/s;
  - how often the step buffer ran empty while moves were waiting (the controller could not keep up) - should be 0.
  - the main loop (firmware 1.27): the longest pause between two readings of the keys, the inputs and the jog, and
    how often it was over 50 ms - a few ms is normal, over 50 ms should not happen (in the GCODE mode the step
    interrupt reads the limits and the alarm itself; the lathe modes and jog rely on this loop).
  The page shows **OK** or **CHECK**.
- How to use them: *Test* the file, then run it **in the air** at full speed with the page open (WiFi in use) and
  look at *Diagnostics*. For fast rotary axes also do the mark test (section 7, step 5).

How the step interrupt works (learned from FluidNC's "timed" engine): it runs at the highest interrupt level a
handler may have (WiFi cannot delay it), puts out the step computed before at its very start, computes the next
one while the pulse is high and sets the direction pins right after the pulse, a whole step period before the
next step. A speed above what the pulse length allows is refused in the settings and lowered at start-up.

## 12 Safety

- The H4, the page, the app and the gamepad are conveniences, **not safety devices**. Wire a real emergency stop
  that cuts the drivers' power and the spindle.
- Keep the power switch within reach for every first run, every new program and every change of settings.
- Home switches as limits and soft limits only work when they are set up and the machine is homed.
- After an emergency stop, an alarm or a power cut: Home All before the next program.
- A program that is wrong in the CAM is run exactly as written: check it with *Draw* and an air cut.

## 13 Troubleshooting

| Symptom | Likely cause |
|---|---|
| Arduino IDE does not see the H4 | another USB cable (some are power-only); unplug and replug to find its port |
| Motor hums or misses steps | too high speed or acceleration; weak 5V signal line (use an external 5 V, section 3.2); step pulse too short |
| Axis moves the wrong way | *Invert direction* for that axis |
| Wrong distance | steps per turn or travel per turn; the driver's microstep switches |
| Nothing moves, Home All does nothing, no motor holds | the axes are off: **AXES ON** beside STOP (or key A on the H4 in the GCODE mode) |
| Home All stops at once / "on its switch" | switch type (normally open / closed) or wiring; check *Inputs* |
| "the switch was not pressed any more after the search" | something other than the switch stopped the search (electrical noise on its input, a loose wire): Home All again; if it repeats, screened cable, ground, a normally closed switch (firmware 1.34) |
| "Home All first" | *Programs start only after Home All* is on: home, or `$X` to unlock |
| "Paused: the app's connection was lost" | the app / page did not answer for the time set in GCODE mode, *Pause the program when the app's connection is lost* (WiFi, tablet off, app in the background); the program waits where it stopped: Resume on the page, or ON on the H4. 0 (the default since firmware 1.77): the program runs on by itself, and only the keys of the H4 and the emergency stop can stop it meanwhile |
| "X / Z / C is still moving: start again when it has stopped" | a jog with the keys or a handwheel was still moving or braking when START was pressed (since firmware 1.25 a program never starts under it); wait a moment, press START again |
| A line is refused | the message names the line and the reason; change the CAM post or the program |
| Page does not open | the address on the H4 display; the phone on the same WiFi; restart the H4 |
| "WiFi lost" on the display | the H4 lost the network; it reconnects by itself, programs on the H4 keep running |
| Gamepad does nothing | hold the safety button (L1 by default); in Chrome see *Settings, Gamepad*; in the app check that it is paired |
| Motion slows down or stutters | *Test* the file; *Diagnostics*: step buffer ran empty, interrupt late or too long |

## 14 Limits of this controller

- 3 axes: X, Z and C (A1). No Y axis.
- No spindle control, probe or coolant; the emergency stop is wired in hardware (section 3.5).
- G41 / G42 (cutter compensation in the controller), G70-G72 turning cycles, G38 probing, subprograms and
  parameters (`o` words, `#`) are refused. There is no tool table: `G43 H` is accepted with a note, touch off Z
  for every tool.
- Speeds: the step rate of the ESP32 is limited; very fast rotary axes (tens of thousands of steps per second)
  must be checked for lost steps (section 7, step 5).
