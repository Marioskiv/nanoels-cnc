# H4 CNC — Android app

A small app for the NanoEls H4 CNC fork: it holds **the H4 screen** (files, Start / Pause / STOP, positions, Home
All, MDI, the lathe screen, settings, firmware update) and reads a **PS4 / PS5 gamepad**
through Android itself, so no browser setting is needed. Android 5.0 and newer.

Since app 1.18 the screen is part of the app (`app/src/main/assets/h4/index.html`), not of the firmware: the app
answers the H4's page address with it, so it talks to the H4 exactly as before, and a new screen comes with an app
update, without flashing the H4. The firmware (1.16 and newer) keeps only a small emergency page for any browser.
With an older firmware the screen still works and asks once for a firmware update.

Since app 1.75 (firmware 1.54) **the screen is the H4's mode**: the app opens on *Lathe* (the H4 in a lathe mode,
nothing of G-code shown), *CNC (G-code)* puts the H4 in GCODE mode with the program inside it, and a mode changed on
the H4's keys moves the app to that screen. The lathe zeros (ZERO Z / ZERO X, ✓ or ✗) are kept by the H4, so a zero
from the H4's keys counts as one from the app.

Since app 1.77 (firmware 1.56) the CNC and Lathe screens share **one jog box** (the same steps, buttons, wheel and
speeds); in a lathe mode the H4 makes the moves itself, without G-code, and C is not shown.

Since app 1.79 (firmware 1.58) the Lathe screen keeps the jog box hidden until **Jog ▾** is pressed, the gamepad moves Z
and X together there as in GCODE mode, and *Machine parameters, Spindle encoder* has **Encoder counts the other way**
for an encoder that counts backwards (a quarter turn forward reads about 270° instead of 90°).

## Install

1. On the phone open **https://github.com/Marioskiv/nanoels-cnc/releases/latest/download/H4CNC.apk** (always the
   newest app; in the browser, not the GitHub app). If the browser warns about an APK file, choose *Download anyway*.
2. Open the downloaded file. Android asks to allow *install unknown apps* for the browser or the file manager:
   allow it (only for this install if you like). Play Protect may warn that the app is unknown: *Install anyway*.
3. Open **H4 CNC**. Everything about the connection is in the app (app 1.61, firmware 1.44): while it finds no
   H4 it shows a panel - **Find the H4** (it searches the WiFi by itself), **Direct with the H4** (the tablet
   joins the H4's own network `H4`, password `12345678`; from Android 10 Android asks once), **Connection
   settings** (Settings, Connection: direct, or through the router chosen from the networks the H4 sees),
   **Address by hand** and **Demo**.

Updating: see *Signing* below (without the signing secret, uninstall the old app first).

## Demo (no H4 needed)

On the "no connection" panel press **Demo (no H4)**: the app shows the H4 page with a simulated
machine. Everything can be tried - files, Draw, Start / Pause / STOP, feed override, Test, Diagnostics, settings,
the gamepad - and nothing moves. *Settings, Connection*, **Back to the H4** goes back to the real machine.

## Updates

The app's own dialogs (updates, H4 address) follow the language chosen on the screen (Settings, Appearance). The
versions in use are always shown under the Settings list (*App version ... · firmware ...*). While Android installs
an update it closes the app: that is normal, open it again afterwards.

5 seconds after it opens, each time (once more a minute later if the network was not up yet; *Later* keeps that version quiet for a day), and at once with *Settings, App update, Check for an app update*, the app looks at this repository's Releases (public, no account or key needed). If an install that was started did not go through (the app opens again at the old version), it says so and how to retry. When a
newer *H4 CNC* is there, it says so and offers **Install**: the app downloads it (with progress), checks that it is
this app, newer and signed with the same key, and hands it to Android in an install session (from app 1.32): Android
shows its own "Install?" screen and installs the app itself, without depending on the app's screen (with the older
way, Huawei's installer on Android 7 could stay at "Installing..."; it remains the fallback). From app 1.38 the app
keeps both ways: when an install does not go through (the app opens again at the old version) or its confirmation
is left, the next try uses the other way (as F-Droid, which below Android 12 opens Android's installer screen
directly, because makers break the session on some devices); the way that worked stays. On one Huawei tablet
with Android 7 the session's *Install* button did nothing. From app 1.39 the first try below Android 13 is Android's installer
screen (Ackpine and F-Droid advise against the session there, above all on Huawei and Xiaomi installers); from
Android 13 on, the session. **From app 1.66, below Android 13 it is always Android's installer screen, opened exactly as the
Files app opens a downloaded APK** (in a task of its own, no answer asked): opened "for a result" inside the app's
own task, as until 1.65, it had to answer an app that Android was closing to replace, and Huawei's installer stayed
at "Installing..." now and then, while the same file from Files installed at once. A try that did not go through no
longer switches later updates to the session (that made updates go fast and stick in turn). In the session (Android
13+, or as a fallback) the app now says "press Install" when Android waits for it, instead of "installs 90 %".

**After an update (from app 1.41).** When Android has installed the new version, it opens by itself (Android tells
the app, MY_PACKAGE_REPLACED); while an install handed to Android less than 3 minutes ago may still run, opening the
app says so instead of offering the update again. Every step (offered, handed to Android and how, Android's answer,
updated) is written to *Settings, App log*. From app 1.50 also what the user chose (Install, Later, the message
closed without a choice), a newer version kept quiet by an earlier Later, a failed check (no internet) and a failed or
refused download, so the log shows why a tablet stayed at an older version.

**No longer a home screen (app 1.73).** From 1.42 to 1.72 H4 CNC could be chosen as the tablet's home screen. App
updates then stuck at "Installing..." on a Huawei tablet (Android 7): Android starts a home app again at once when it
is replaced, in the middle of its own install. From 1.73 it is an ordinary app (the tablet's own home screen comes
back by itself); *Open when the tablet starts* stays. An update also closes the app as soon as Android's installer
screen is open, so nothing of the old version waits in front; the new version opens by itself.

**Opens when the tablet starts (from app 1.42).** After the tablet is switched on the app opens by itself (Android's
BOOT_COMPLETED; Android has no setting of its own for this). *Settings, Screen and jog, Open when the tablet starts*
switches it off. Huawei: if it does not open, allow H4 CNC in Phone Manager, Startup manager (EMUI 5) or Settings,
Battery, App launch (newer EMUI).

**Full screen (from app 1.40).** The app hides the tablet's status bar and its Back / Home / Recent keys (a
swipe from the top or bottom edge shows them for a moment); the page shows the clock, the battery and the WiFi
signal beside STOP. *Settings, Screen and jog, Full screen* switches it off.

**Network (from app 1.39).** While the app is on screen it keeps the WiFi at full speed (Android's WiFi power
saving answers 100-300 ms late now and then, and the gamepad's jog sends every 0.1 s to an H4 that stops 0.3 s after
the last request). On a WiFi without internet (e.g. one only for the H4) the app keeps its traffic on that WiFi, so a
tablet with a SIM card does not send it over mobile data; the update check then needs a WiFi with internet. Web
pages other than the H4's open in the browser, not inside the app. Android asks to confirm (Android 8 and
newer first ask once to allow H4 CNC to install apps). If the installed app was signed with another key (the early
test versions 1.0–1.5), Android cannot update it: the app says so and offers to uninstall it; then install
`H4CNC.apk` once by hand. Versions up to 1.10 handed the download to the browser or to a newer installer path:
install 1.11 once by hand from the Releases page.
Older Androids (up to 7.1) lack the root certificate of GitHub's download servers; from 1.15 the app keeps the
needed public roots itself (ISRG Root X1 / X2, DigiCert Global Root G2, with the full chain and host name checked),
so updates download there too. On such a device install 1.15 once by hand.

**Huawei tablets with Android 7 (EMUI 5):** turn **Auto-rotate** on (or hold the tablet upright) while Android
installs the app, the first time and at every update. With the rotation locked in landscape, Huawei's installer
stays at "Installing..." and never finishes (found on a MediaPad T3 7 and a MediaPad M3 Lite 10); with Auto-rotate
on it finishes also with the tablet mounted sideways on the machine.

## From the workshop computer (app 1.84)

The app answers a computer of the same network on port **8090** (only local-network addresses), also after the
tablet restarts (adb over WiFi does not survive a restart without root):

- `GET /status` — app version, tablet, WiFi signal, memory, Device Owner, Play Store / verifier state, the last update;
- `GET /log?n=500` — the app log, newest first; `GET /logcat?n=1000` — Android's log of the app (errors with stack);
- `POST /update` — look for an app update now and install it, only while the H4 stands (not ON, no program, Idle,
  nothing jogging, C not turning as the spindle);
- `POST /owner/release` — see below.

From 1.86 (once over adb: `adb shell pm grant com.marioskiv.h4cnc android.permission.READ_LOGS` and the same for
`android.permission.WRITE_SECURE_SETTINGS`; they stay after restarts):

- `GET /logcat?n=2000&b=main,system,crash` — Android's whole log (every app), not only the app's;
- `GET /screenshot` — the app's screen now (JPEG);
- `GET /setting?ns=global&name=X`, `POST /setting?ns=global&name=X&value=Y` — a tablet setting (changes are logged);
- `POST /reboot` — the tablet restarts (Device Owner, only while the H4 stands); `POST /stayon?on=1` — the screen
  stays on while it charges (Device Owner).

From 1.83 every app log line is also in Android's log (`adb logcat -s H4CNC`) and in
`Android/data/com.marioskiv.h4cnc/files/applog.txt`.

### The app as the tablet's Device Owner (optional)

On a tablet that only runs the H4, the app can be Android's **Device Owner**: its updates then install without the
"Install?" screen, also after a restart. An automatic check installs a newer version by itself only while the H4
stands; otherwise it is offered as before. Android allows it only on a tablet without any account (remove the Google
account first), once, over adb:

    adb shell dpm set-device-owner com.marioskiv.h4cnc/.AdminReceiver

From 1.87 the Device Owner app also turns the tablet's lock screen off (a lock without PIN or password), and the app
comes up over the lock screen anyway, so the tablet goes straight to H4 CNC when it starts or its screen comes on.
`POST /lock?on=1` brings the lock screen back (`/lock?on=0` turns it off again).

Only the app can give it up again (`POST /owner/release` from the computer), or a factory reset. While it is the
Device Owner the app cannot be uninstalled from the tablet's settings.

## When the app closed by itself

From app 1.34 the app notes every 10 s that it runs, whether it is on screen and the tablet's free memory, and
writes down any error in its own code. If it ended while on screen without being closed by the user, the next start
says what was seen last: an error (with where in the code), the screen's browser part (WebView) gone, or Android
closing it - with little free memory: memory (close other apps); with plenty: the maker's power saving (Huawei:
Phone Manager, Battery, Protected apps: H4 CNC on). Kept only in the tablet; a photo of that message tells the cause.

From app 1.37 every run is also written to a list, the last 30: when it started, when and how it ended (closed by
you, closed for an update, an error, the screen part ended, closed by Android on screen or in the background, with the
free memory then). *Settings, App log* shows it and can clear it. **Back** on the first screen asks before closing
the app (a Back pressed by mistake used to close it at once, which looked like the app throwing you out).

From app 1.44 there is also a **full log** (*Settings, App log, Full log*, newest first; about 2 × 256 KB in the app's
own files, the oldest part goes first). It holds one line, with the time, for each of these:
- the app opening and how (icon, Home key, tablet start, after an update), and how the previous run ended;
- the app coming on and off the screen, the tablet's screen on, off and unlocked, and the charger;
- memory requests from Android and, every 2 minutes, the free memory;
- the WiFi (connected, lost, with or without internet), the link to the H4 (lost, back, slow answers) and gamepads;
- the screens opened, the commands sent to the H4 (not the jog's repeats) and the messages shown;
- page errors and update steps;
- every **freeze**: when the app does not answer for 2 s (with where in its code it was stuck), or the screen does
  not answer for 4 s (with the screen it was on), and how long it lasted.

**Copy** puts the log on the clipboard (to paste it into a chat), and **Send** hands it to another app, such as
Viber or Gmail.

## H4 firmware updates

When the app opens the H4 page it compares the H4's firmware with the newest `firmware-v...` release here (at most
every 6 hours; the page's *Check for a firmware update* button asks at once). A newer one is offered: **Install**
downloads it and sends it to the H4 over WiFi. Nothing may run; the H4 restarts and keeps its machine settings, and
it keeps its present firmware if anything goes wrong on the way. An H4 with a firmware older than this feature is
never offered an update: install the new firmware once over USB.

## Gamepad

Pair it once: Android Settings > Bluetooth > pair new device, hold **Share + PS** on the gamepad until the
light flashes quickly. Then the PS button alone connects it. The layout is the one of the LinuxCNC `gamepad.hal`:

| Button | Action |
|---|---|
| **L1 (hold)** | jog enable (deadman): nothing moves without it; releasing it stops at once |
| R1 (hold) | fast speed |
| Left stick left/right | Z (right = +Z) |
| Right stick up/down | X (down = +X) |
| L2 / R2 | C+ / C- (press further = faster) |
| L1 + Share | Home All |
| L1 + D-pad down | touch off Z: the tool's current point becomes Z0 of the active work offset |
| Options | **STOP** |
| PS | unlock (`$X`, moves before Home All) |
| D-pad up / down (without L1) | feed override +10 / -10 % (10-200 %) |
| D-pad left | feed override back to 100 % |

Speeds, sticks, reversed axes and what each button does: *Settings, Gamepad* (the same map in the app and in Chrome; Defaults = the layout above). The gamepad's state and any refusal of the H4 are shown
there; a refusal also rumbles the gamepad. The button last pressed is shown there too, by the name printed on the
pad: if it is not the one you pressed, the gamepad is read with another layout. A DualShock 4 on Android versions
without Sony's layout (seen on Huawei, Android 7: L2 arrived as L1, R2 as R1) is recognised and translated (app 1.64).

The path (app 1.68): a polar program can be shown as the machine does it: the part turns with the chuck by the C angle
the H4 reports (with the chuck's outline and jaws), the cutter stays on the X slide's line; or fixed, the cutter
moving round it (button under the drawing). Moves with C are drawn round the centre, as the machine moves, not as
straight chords.

The link (app 1.65, firmware 1.48): the page and the gamepad keep one lasting connection each to the H4 (WebSocket,
port 81): the H4 sends its state by itself and the jogs go on it, faster and steadier over a weak WiFi than a new
connection per request. When it cannot be opened (an older firmware), everything goes over HTTP as before.

Safety: the app sends the wanted speeds every 0.1 s; the H4 jogs every axis on its own, as LinuxCNC does (each
with its own acceleration, braking for its soft limit; adding, reversing or letting go one axis does not change the
others - firmware 1.47) and every axis brakes to a stop by itself 0.3 s after the last request: when L1 or the stick is released, the
app goes to the background, the screen turns off, the gamepad or the WiFi is lost. The screen stays on while the
app is open. **This is not an emergency stop**: keep the power-supply switch within reach.


**Fine control near the centre (app 1.72):** beyond the dead zone the speed follows a curve, so a small push of a stick
or trigger moves slowly and full travel still gives the same top speed (70 %: 10 % travel = 3 % speed, 50 % = 24 %).
Settings, Gamepad, *Fine control near the centre*: 0 = straight as before.

**Smoothing and Centre sticks (app 1.80):** the speed follows the stick gently instead of jumping with it (*Smoothing*,
50 % = 0.3 s, 0 = at once as before); letting the stick go or the safety button stops at once, never smoothed, and
reversing goes through 0 at once. The dead zone has hysteresis: the jog starts at the dead zone and stops only 3 % of
the travel inside it, so a stick trembling at its edge does not start and stop the jog again and again. **Centre
sticks** (let both sticks go, then press) measures where each released stick rests and takes that off every reading:
a stick that drifts no longer needs a large dead zone.

## Build

GitHub builds the APK (workflow `.github/workflows/android.yml`) on every change of this folder and publishes it
as a release from `main`. Locally: Android SDK, JDK 17, Gradle 8.7: `gradle -p android assembleRelease`.

Signing: Android installs a newer APK over the old one only when both are signed with the same key. Without a key
the build signs with a temporary debug key, so before installing a newer release uninstall the app (only the saved
address is lost). For updates in place, make one key once and give it to GitHub as two repository secrets
(Settings > Secrets and variables > Actions): `ANDROID_KEYSTORE_BASE64` (the keystore file in base64) and
`ANDROID_KEYSTORE_PASSWORD`, key alias `h4cnc`. The key never goes into the repository.

Copyright (c) 2026 Marioskiv. The app's Java code: MIT licence; the H4 screen it carries
(`app/src/main/assets/h4/index.html`, from the firmware's page): GPL-3.0-or-later, like the firmware.
