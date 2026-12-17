// NanoEls H4 CNC app: tells when a newer version of the app is on the repository's Releases page.
// https://github.com/Marioskiv/nanoels-cnc
// Copyright (c) 2026 Marioskiv
// SPDX-License-Identifier: MIT
//
// Automatically each time the app opens (a few seconds after; never while it is in use), and with the page's "Check for an app update"
// button (Settings, App update), in the background: GitHub's public list of releases (no account, no key), the newest
// "android-v<version>" release with an .apk. If it is newer than this app, a dialog offers to install it: the app
// downloads the APK itself (with progress), checks it and opens Android's own installer on it, which asks the user
// to confirm. Handing the link to a browser left the download at 100 % with nothing opening it.
package com.marioskiv.h4cnc;

import android.app.AlertDialog;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.Scanner;

final class UpdateCheck {
    private static final String RELEASES = "https://api.github.com/repos/Marioskiv/nanoels-cnc/releases?per_page=30";
    private static final String TAG_PREFIX = "android-v";

    private UpdateCheck() {
    }

    private static volatile boolean busy;

    static final long DELAY_MS = 5000;               // the automatic check waits this long after the app opens
    static final long RETRY_MS = 60000;              // and once more after this, when the network was not up yet
    static final long INSTALLING_MS = 3 * 60000;     // an install handed to Android this recently may still run
    static final long LATER_MS = 24L * 3600 * 1000;  // "Later" keeps that version quiet this long

    // When the app opens: first, did the last install go through? Then, after a few seconds, look for a newer version,
    // at every opening (2026-11-05: once in 12 hours missed the versions that came out the same day).
    static void maybeCheck(final MainActivity activity) {
        final SharedPreferences prefs = activity.getSharedPreferences("h4", Context.MODE_PRIVATE);
        final String current = BuildInfo.version(activity);
        final String tried = prefs.getString("installTried", null);
        if (tried != null) {
            // opened again while Android still installs it (it takes up to a minute or two): wait, ask nothing;
            // Android closes this old version and the new one opens by itself (UpdatedReceiver)
            if (newer(tried, current) && System.currentTimeMillis() - prefs.getLong("installAt", 0) < INSTALLING_MS) {
                ExitWatch.event(activity, "opened while " + tried + " installs", "άνοιξε ενώ εγκαθίσταται η " + tried);
                String pct = "";
                try {
                    for (PackageInstaller.SessionInfo si : activity.getPackageManager().getPackageInstaller().getMySessions())
                        if (si.isActive()) pct = " " + Math.round(si.getProgress() * 100) + " %";
                } catch (Exception ignored) {
                }
                final String done = pct;
                activity.web().postDelayed(() -> tell(activity, Tr.t(activity,
                        "H4 CNC " + tried + " is still being installed" + done + ". Wait a little: this version closes and the new one opens by itself.",
                        "Το H4 CNC " + tried + " εγκαθίσταται ακόμα" + done + ". Περίμενε λίγο: αυτή η έκδοση θα κλείσει και η νέα θα ανοίξει μόνη της.")), 1500);
                return;
            }
            prefs.edit().remove("installTried").apply();
            if (newer(tried, current)) {
                ExitWatch.event(activity, tried + " NOT installed (way: " + way(activity) + ")", "η " + tried + " ΔΕΝ εγκαταστάθηκε (τρόπος: " + way(activity) + ")");
                // the installer was opened for that version, but this is still the old one: the next try uses
                // Android's other installer screen
                flipWay(activity);
                activity.web().postDelayed(() -> notInstalled(activity, current, tried), 3000);
                return;
            }
        }
        activity.web().postDelayed(() -> {
            if (!activity.isFinishing()) check(activity, false);
        }, DELAY_MS);
        activity.web().postDelayed(() -> {  // the tablet's WiFi may join only after the app opened
            if (!activity.isFinishing() && System.currentTimeMillis() - prefs.getLong("updateCheck", 0) > RETRY_MS)
                check(activity, false);
        }, DELAY_MS + RETRY_MS);
    }

    private static void notInstalled(MainActivity activity, String current, String tried) {
        if (activity.isFinishing()) return;
        new AlertDialog.Builder(activity)
                .setTitle(Tr.t(activity, "App update not installed", "Η ενημέρωση δεν εγκαταστάθηκε"))
                .setMessage(Tr.t(activity,
                        "Android did not finish installing H4 CNC " + tried + ": this is still " + current + ".\n\n"
                        + "Try again with Auto-rotate on (Huawei: or hold the tablet upright) and wait until Android "
                        + "says the app is installed; Android closes the app meanwhile, that is normal. If it still "
                        + "does not install: Settings, Apps, show system, Package installer, Storage, Clear data, "
                        + "restart the tablet and try again, or close H4 CNC (Settings, Apps, H4 CNC, Force stop) and "
                        + "open H4CNC.apk from Files.",
                        "Το Android δεν ολοκλήρωσε την εγκατάσταση του H4 CNC " + tried + ": αυτό είναι ακόμα το " + current + ".\n\n"
                        + "Δοκίμασε ξανά με την Αυτόματη περιστροφή ενεργή (Huawei: ή κράτα το tablet κάθετα) και "
                        + "περίμενε να πει το Android ότι εγκαταστάθηκε· στο μεταξύ κλείνει το app, είναι κανονικό. Αν "
                        + "πάλι δεν μπει: Ρυθμίσεις, Εφαρμογές, εμφάνιση συστήματος, Πρόγραμμα εγκατάστασης πακέτων, "
                        + "Αποθηκευτικός χώρος, Διαγραφή δεδομένων, επανεκκίνηση του tablet και ξανά· ή κλείσε το H4 CNC "
                        + "(Ρυθμίσεις, Εφαρμογές, H4 CNC, Αναγκαστική διακοπή) και άνοιξε το H4CNC.apk από τα Αρχεία."))
                .setPositiveButton(Tr.t(activity, "Try again (the other way)", "Ξανά (με τον άλλο τρόπο)"), (d, w) -> {
                    ExitWatch.event(activity, "not installed: Try again pressed", "δεν εγκαταστάθηκε: πατήθηκε Ξανά");
                    check(activity, true);
                })
                .setNegativeButton(Tr.t(activity, "Later", "Αργότερα"), (d, w) ->
                        ExitWatch.event(activity, "not installed: Later pressed", "δεν εγκαταστάθηκε: πατήθηκε Αργότερα"))
                .setOnCancelListener(d -> ExitWatch.event(activity, "not installed: message closed without a choice",
                        "δεν εγκαταστάθηκε: το μήνυμα έκλεισε χωρίς επιλογή"))
                .show();
    }

    // manual: always, and it also says when this is already the newest version or GitHub cannot be reached
    static void check(final MainActivity activity, final boolean manual) {
        check(activity, manual, false);
    }

    // force (app 1.84, Remote /update): asked from the workshop computer; a newer version is installed at once, without
    // the offer (silently when the app is the Device Owner). An automatic check of a Device Owner app installs a newer
    // version by itself too, but only while the H4 stands (not ON, no program, Idle); otherwise it is offered as before.
    static void check(final MainActivity activity, final boolean manual, final boolean force) {
        final SharedPreferences prefs = activity.getSharedPreferences("h4", Context.MODE_PRIVATE);
        if (busy) return;
        busy = true;
        final String current = BuildInfo.version(activity);
        new Thread(() -> {
            try {
                HttpURLConnection c = Net.get(RELEASES, 5000, 8000, "Accept", "application/vnd.github+json");
                if (c.getResponseCode() != 200) throw new Exception("GitHub answered " + c.getResponseCode());
                InputStream in = c.getInputStream();
                Scanner sc = new Scanner(in, "UTF-8").useDelimiter("\\A");
                String body = sc.hasNext() ? sc.next() : "[]";
                in.close();
                c.disconnect();
                JSONArray releases = new JSONArray(body);
                String best = null, bestUrl = null;
                for (int i = 0; i < releases.length(); i++) {
                    JSONObject r = releases.getJSONObject(i);
                    String tag = r.optString("tag_name", "");
                    if (!tag.startsWith(TAG_PREFIX) || r.optBoolean("draft") || r.optBoolean("prerelease")) continue;
                    String version = tag.substring(TAG_PREFIX.length());
                    if (!newer(version, current) || (best != null && !newer(version, best))) continue;
                    JSONArray assets = r.optJSONArray("assets");
                    String url = null;
                    for (int k = 0; assets != null && k < assets.length(); k++) {
                        String u = assets.getJSONObject(k).optString("browser_download_url", "");
                        if (u.endsWith(".apk")) url = u;
                    }
                    if (url == null) continue;
                    best = version;
                    bestUrl = url;
                }
                prefs.edit().putLong("updateCheck", System.currentTimeMillis()).apply();
                if (force && best == null) {
                    Remote.lastUpdate = "no newer version than " + current;
                    ExitWatch.event(activity, "update asked from the computer: " + current + " is the newest", "ενημέρωση από τον υπολογιστή: η " + current + " είναι η νεότερη");
                    return;
                }
                if (best != null && (force || (!manual && Owner.is(activity)))) {
                    final String v = best, u = bestUrl;
                    String busy = Remote.h4Busy(activity);
                    if (busy == null) {
                        Remote.lastUpdate = v + ": installing" + (Owner.is(activity) ? " (Device Owner, no question)" : "");
                        ExitWatch.event(activity, "update " + v + " installed by itself" + (force ? " (asked from the computer)" : "") + (Owner.is(activity) ? ", Device Owner" : ""),
                                "η ενημέρωση " + v + " μπαίνει μόνη της" + (force ? " (από τον υπολογιστή)" : "") + (Owner.is(activity) ? ", Device Owner" : ""));
                        activity.runOnUiThread(() -> install(activity, u, v));
                        return;
                    }
                    Remote.lastUpdate = v + ": not installed by itself: " + busy;
                    ExitWatch.event(activity, "update " + v + " not installed by itself: " + busy, "η ενημέρωση " + v + " δεν μπήκε μόνη της: " + busy);
                    if (force) return;
                }
                if (best != null && !manual && best.equals(prefs.getString("laterVersion", ""))
                        && System.currentTimeMillis() - prefs.getLong("laterAt", 0) < LATER_MS) {
                    long h = (LATER_MS - (System.currentTimeMillis() - prefs.getLong("laterAt", 0))) / 3600000;
                    ExitWatch.event(activity, "update " + best + " found, not offered: Later was pressed (asks again in " + h + " h)",
                            "βρέθηκε η " + best + ", δεν προτάθηκε: είχε πατηθεί Αργότερα (ξαναρωτά σε " + h + " ώρες)");
                    best = null;
                }
                if (best == null) {
                    if (manual) tell(activity, Tr.t(activity, "H4 CNC " + current + " is the newest version.", "Το H4 CNC " + current + " είναι η νεότερη έκδοση."));
                    return;
                }
                final String version = best, url = bestUrl;
                ExitWatch.event(activity, "update " + version + " offered", "προτάθηκε η ενημέρωση " + version);
                activity.runOnUiThread(() -> offer(activity, current, version, url, prefs));
            } catch (Exception e) {
                // no network or GitHub unreachable: the automatic check tries again next time
                ExitWatch.event(activity, "update check failed" + (manual ? "" : " (automatic)") + ": " + e.getMessage(),
                        "ο έλεγχος ενημέρωσης απέτυχε" + (manual ? "" : " (αυτόματος)") + ": " + e.getMessage());
                if (manual) tell(activity, Tr.t(activity, "Could not look for an update (no internet?): ", "Δεν έγινε έλεγχος για ενημέρωση (χωρίς internet;): ") + e.getMessage());
            } finally {
                busy = false;
            }
        }).start();
    }

    // The update's progress (app 1.63): a bar and a line, step 1 of 3 download (%), 2 checking the file, 3 Android
    // installs it (% where Android gives it: the install session). "Hide" only closes the window.
    static final class Progress {
        final AlertDialog dialog;
        final ProgressBar bar;
        final TextView text;

        Progress(MainActivity a) {
            LinearLayout l = new LinearLayout(a);
            l.setOrientation(LinearLayout.VERTICAL);
            int pad = (int) (20 * a.getResources().getDisplayMetrics().density);
            l.setPadding(pad, pad / 2, pad, 0);
            text = new TextView(a);
            text.setTextSize(16);
            bar = new ProgressBar(a, null, android.R.attr.progressBarStyleHorizontal);
            bar.setMax(100);
            bar.setIndeterminate(true);
            l.addView(text);
            l.addView(bar);
            dialog = new AlertDialog.Builder(a).setTitle(Tr.t(a, "App update", "Ενημέρωση app")).setView(l).setCancelable(false)
                    .setNegativeButton(Tr.t(a, "Hide", "Απόκρυψη"), null).show();
        }

        void set(String t, int pct) {
            text.setText(pct >= 0 ? t + "  " + pct + " %" : t);
            if (pct < 0) {
                bar.setIndeterminate(true);
            } else {
                bar.setIndeterminate(false);
                bar.setProgress(pct);
            }
        }

        void dismiss() {
            try {
                dialog.dismiss();
            } catch (Exception ignored) {
            }
        }
    }

    private static void tell(MainActivity activity, String text) {
        activity.runOnUiThread(() -> {
            if (activity.isFinishing()) return;
            new AlertDialog.Builder(activity).setTitle(Tr.t(activity, "App update", "Ενημέρωση app")).setMessage(text).setPositiveButton("OK", null).show();
        });
    }

    private static void offer(MainActivity activity, String current, String version, String url, SharedPreferences prefs) {
        if (activity.isFinishing()) return;
        new AlertDialog.Builder(activity)
                .setTitle(Tr.t(activity, "Update available", "Υπάρχει ενημέρωση"))
                .setMessage(Tr.t(activity,
                        "Installed: " + current + "\nNew: " + version + "\n\n"
                        + "Install downloads it and Android asks you to confirm. Android closes the app while it "
                        + "installs it: that is normal, open it again afterwards. If Android says it cannot (an older "
                        + "app signed differently), uninstall H4 CNC first and install again.\n\n"
                        + "Huawei tablets (Android 7): keep Auto-rotate on (or hold the tablet upright) while Android "
                        + "installs; with the rotation locked sideways its installer stays at \"Installing...\".",
                        "Εγκατεστημένη: " + current + "\nΝέα: " + version + "\n\n"
                        + "Το Εγκατάσταση το κατεβάζει και το Android ζητά επιβεβαίωση. Στην εγκατάσταση το Android "
                        + "κλείνει το app: είναι κανονικό, άνοιξέ το ξανά μετά. Αν το Android λέει ότι δεν μπορεί "
                        + "(παλιό app με άλλη υπογραφή), απεγκατάστησε πρώτα το H4 CNC και εγκατάστησε ξανά.\n\n"
                        + "Tablet Huawei (Android 7): άφησε την Αυτόματη περιστροφή ενεργή (ή κράτα το tablet κάθετα) "
                        + "όσο εγκαθιστά· με κλειδωμένη πλάγια περιστροφή ο εγκαταστάτης μένει στο «Εγκατάσταση...»."))
                .setPositiveButton(Tr.t(activity, "Install", "Εγκατάσταση"), (d, w) -> {
                    ExitWatch.event(activity, "update " + version + ": Install pressed", "ενημέρωση " + version + ": πατήθηκε Εγκατάσταση");
                    install(activity, url, version);
                })
                .setNegativeButton(Tr.t(activity, "Later", "Αργότερα"), (d, w) -> {
                    ExitWatch.event(activity, "update " + version + ": Later pressed (asks again in 24 h)",
                            "ενημέρωση " + version + ": πατήθηκε Αργότερα (ξαναρωτά σε 24 ώρες)");
                    prefs.edit().putString("laterVersion", version).putLong("laterAt", System.currentTimeMillis()).apply();
                })
                .setOnCancelListener(d -> ExitWatch.event(activity, "update " + version + ": message closed without a choice (asks again at the next opening)",
                        "ενημέρωση " + version + ": το μήνυμα έκλεισε χωρίς επιλογή (ξαναρωτά στο επόμενο άνοιγμα)"))
                .show();
    }

    static final int INSTALL_REQUEST = 7;

    // Downloads the APK into the app's own storage, checks it (this app, a newer version, the same signature as
    // the installed app) and opens Android's installer on it, the way that exists on every Android from 5 on
    // (a file on 5 and 6, a content:// address from 7). A file signed with another key is caught before the
    // installer opens: some installers only hang on it instead of saying why.
    private static void install(final MainActivity activity, final String url, final String version) {
        if (Build.VERSION.SDK_INT >= 26 && !activity.getPackageManager().canRequestPackageInstalls()) {
            ExitWatch.event(activity, "update " + version + ": Android does not yet allow H4 CNC to install apps",
                    "ενημέρωση " + version + ": το Android δεν επιτρέπει ακόμα στο H4 CNC να εγκαθιστά εφαρμογές");
            new AlertDialog.Builder(activity).setTitle(Tr.t(activity, "App update", "Ενημέρωση app"))
                    .setMessage(Tr.greek(activity) ? "Το Android πρέπει να επιτρέψει στο H4 CNC να εγκαθιστά εφαρμογές (μία φορά). "
                            + "Ενεργοποίησέ το στην επόμενη οθόνη, γύρνα πίσω και πάτα ξανά Έλεγχος για ενημέρωση." : "Android must allow H4 CNC to install apps (once). Switch it on in the next screen, "
                            + "come back and press Check for an app update again.")
                    .setPositiveButton(Tr.t(activity, "Open settings", "Άνοιγμα ρυθμίσεων"), (d, w) -> {
                        try {
                            activity.startActivity(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                                    Uri.parse("package:" + activity.getPackageName())));
                        } catch (Exception ignored) {
                        }
                    })
                    .setNegativeButton(Tr.t(activity, "Later", "Αργότερα"), null).show();
            return;
        }
        final Progress progress = new Progress(activity);
        progress.set(Tr.t(activity, "Step 1 of 3: downloading " + version + " ...", "Βήμα 1 από 3: λήψη της " + version + " ..."), -1);
        new Thread(() -> {
            try {
                final File apk = ApkProvider.file(activity);
                HttpURLConnection c = Net.get(url, 8000, 20000);  // follows GitHub's redirect to its download host
                if (c.getResponseCode() != 200) throw new Exception("GitHub answered " + c.getResponseCode());
                final long total = c.getContentLength();
                try (InputStream in = c.getInputStream(); OutputStream out = new FileOutputStream(apk)) {
                    byte[] buf = new byte[65536];
                    long done = 0;
                    int lastPct = -1;
                    for (int n; (n = in.read(buf)) > 0; ) {
                        out.write(buf, 0, n);
                        done += n;
                        final int pct = total > 0 ? (int) (100 * done / total) : -1;
                        if (pct != lastPct) {
                            lastPct = pct;
                            final String mb = String.format(java.util.Locale.US, "%.1f", done / 1048576.0) + (total > 0 ? String.format(java.util.Locale.US, " / %.1f", total / 1048576.0) : "") + " MB";
                            activity.runOnUiThread(() -> progress.set(Tr.t(activity, "Step 1 of 3: downloading (", "Βήμα 1 από 3: λήψη (") + mb + ")", pct));
                        }
                    }
                }
                c.disconnect();
                if (total > 0 && apk.length() != total) throw new Exception("the download was cut off");
                activity.runOnUiThread(() -> progress.set(Tr.t(activity, "Step 2 of 3: checking the file ...", "Βήμα 2 από 3: έλεγχος του αρχείου ..."), 100));
                final String problem = check(activity, apk);
                ExitWatch.event(activity, "update " + version + " downloaded (" + apk.length() / 1024 + " kB)" + (problem == null ? "" : ", refused: " + problem),
                        "η " + version + " κατέβηκε (" + apk.length() / 1024 + " kB)" + (problem == null ? "" : ", απορρίφθηκε: " + problem));
                activity.runOnUiThread(() -> {
                    if (problem == null) {
                        // a Device Owner app installs through the session: Android then asks nothing (app 1.84)
                        if (WAY_INTENT.equals(way(activity)) && !Owner.is(activity)) {
                            progress.dismiss();  // Android's own installer screen shows its progress
                            openInstaller(activity, apk, version);
                        } else {
                            sessionInstall(activity, apk, version, progress);
                        }
                        return;
                    }
                    progress.dismiss();
                    if (problem.equals(SIGNED_DIFFERENTLY)) offerUninstall(activity);
                    else tell(activity, Tr.t(activity, "The update was not installed: ", "Η ενημέρωση δεν εγκαταστάθηκε: ") + problem);
                });
            } catch (Exception e) {
                ExitWatch.event(activity, "update " + version + ": download failed: " + e.getMessage(),
                        "ενημέρωση " + version + ": η λήψη απέτυχε: " + e.getMessage());
                activity.runOnUiThread(() -> {
                    progress.dismiss();
                    tell(activity, Tr.t(activity, "The update was not installed: ", "Η ενημέρωση δεν εγκαταστάθηκε: ") + e.getMessage());
                });
            }
        }).start();
    }

    private static final String SIGNED_DIFFERENTLY = "signed differently";

    // Two ways to hand the new APK to Android: the install session (from app 1.32) or Android's installer screen
    // opened directly (the way F-Droid uses below Android 12, since makers break the session on some phones). On a
    // Huawei tablet with Android 7 the session's Install button did nothing (2026-11-05). When an install does not go
    // through (the app opens again at the old version, or the confirmation is left), the next try uses the other way;
    // the way that worked stays.
    static final String WAY_SESSION = "session", WAY_INTENT = "intent";

    static String way(Context c) {
        // first try: Android's installer screen below Android 13, the session from 13 on (Ackpine and F-Droid advise
        // against the session below that, above all on Huawei / Xiaomi installers)
        // App 1.66: below Android 13 always Android's installer screen, opened as the Files app opens an APK (see
        // openInstaller). Before, a try that did not go through switched every later update to the session, whose
        // "Install?" screen often does not come up on the owner's Huawei (Android 7): updates went fast and stuck in turn.
        if (Build.VERSION.SDK_INT < 33) return WAY_INTENT;
        return c.getSharedPreferences("h4", Context.MODE_PRIVATE).getString("installWay", WAY_SESSION);
    }

    static void flipWay(Context c) {
        c.getSharedPreferences("h4", Context.MODE_PRIVATE).edit()
                .putString("installWay", WAY_INTENT.equals(way(c)) ? WAY_SESSION : WAY_INTENT).commit();
    }

    // null when the file is this app, newer, and signed like the installed app (Android refuses anything else)
    @SuppressWarnings("deprecation")
    private static String check(MainActivity activity, File apk) {
        PackageManager pm = activity.getPackageManager();
        PackageInfo n = pm.getPackageArchiveInfo(apk.getPath(), PackageManager.GET_SIGNATURES);
        if (n == null) return "the downloaded file is not a readable app";
        if (!activity.getPackageName().equals(n.packageName)) return "the downloaded file is another app";
        try {
            PackageInfo o = pm.getPackageInfo(activity.getPackageName(), PackageManager.GET_SIGNATURES);
            if (n.versionCode <= o.versionCode) return "the downloaded app is not newer";
            // older Androids may not read an archive's signatures: then the installer itself decides
            if (n.signatures != null && n.signatures.length > 0 && o.signatures != null && o.signatures.length > 0
                    && !n.signatures[0].equals(o.signatures[0])) return SIGNED_DIFFERENTLY;
        } catch (Exception ignored) {
        }
        return null;
    }

    // App 1.32: Android's install session (PackageInstaller, Android 5 and newer): the app hands the APK to Android,
    // Android asks "Install?" in a screen of its own task (InstallReceiver) and installs it itself. With the older way
    // (the installer's screen opened by this app and waiting for its answer) some installers, Huawei's on Android 7,
    // stayed at "Installing..." when Android stopped this app to replace it. The older way stays as the fallback.
    private static void sessionInstall(MainActivity activity, File apk, String version, Progress progress) {
        final boolean owner = Owner.is(activity);
        try {
            PackageInstaller pi = activity.getPackageManager().getPackageInstaller();
            PackageInstaller.SessionParams p = new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
            p.setAppPackageName(activity.getPackageName());
            p.setSize(apk.length());
            final int id = pi.createSession(p);
            // the install's progress and its end, from Android (the app is closed by Android when it succeeds)
            pi.registerSessionCallback(new PackageInstaller.SessionCallback() {
                @Override
                public void onCreated(int sessionId) {
                }

                @Override
                public void onBadgingChanged(int sessionId) {
                }

                @Override
                public void onActiveChanged(int sessionId, boolean active) {
                }

                @Override
                public void onProgressChanged(int sessionId, float pr) {
                    if (sessionId != id) return;
                    // from 80 % the file is all with Android, which waits for "Install" on its own screen: say so
                    // (until 1.65 "installs 90 %" covered it and looked as if it were still installing)
                    // a Device Owner app (1.84): Android asks nothing, it installs and this app closes and opens again (1.85)
                    if (owner) progress.set(Tr.t(activity, "Step 3 of 3: Android installs " + version + " (no question). This app closes and opens again by itself.",
                            "Βήμα 3 από 3: το Android εγκαθιστά την " + version + " (χωρίς ερώτηση). Το app κλείνει και ξανανοίγει μόνο του."), Math.round(pr * 100));
                    else if (pr >= 0.8f) progress.set(Tr.t(activity, "Step 3 of 3: Android waits for you: press Install on its screen (if it is not in front: the square key, Package installer).",
                            "Βήμα 3 από 3: το Android περιμένει εσένα: πάτα Εγκατάσταση στη δική του οθόνη (αν δεν φαίνεται: το τετράγωνο πλήκτρο, Πρόγραμμα εγκατάστασης)."), -1);
                    else progress.set(Tr.t(activity, "Step 3 of 3: Android takes " + version, "Βήμα 3 από 3: το Android παίρνει την " + version), Math.round(pr * 100));
                }

                @Override
                public void onFinished(int sessionId, boolean ok) {
                    if (sessionId != id) return;
                    progress.dismiss();
                    if (!ok) tell(activity, Tr.t(activity, "The install of " + version + " did not finish (cancelled or refused by Android). Try again: the next try uses Android's other way.",
                            "Η εγκατάσταση της " + version + " δεν ολοκληρώθηκε (ακυρώθηκε ή την αρνήθηκε το Android). Ξαναδοκίμασε: η επόμενη προσπάθεια γίνεται με τον άλλο τρόπο του Android."));
                }
            }, new Handler(Looper.getMainLooper()));
            PackageInstaller.Session s = pi.openSession(id);
            try {
                try (InputStream in = new FileInputStream(apk); OutputStream out = s.openWrite("H4CNC.apk", 0, apk.length())) {
                    byte[] buf = new byte[65536];
                    for (int n; (n = in.read(buf)) > 0; ) out.write(buf, 0, n);
                    s.fsync(out);
                }
                Intent cb = new Intent(activity, InstallReceiver.class).setAction(InstallReceiver.ACTION);
                int flags = PendingIntent.FLAG_UPDATE_CURRENT | (Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0);
                PendingIntent pending = PendingIntent.getBroadcast(activity, id, cb, flags);
                activity.getSharedPreferences("h4", Context.MODE_PRIVATE).edit().putString("installTried", version)
                        .putLong("installAt", System.currentTimeMillis()).commit();
                ExitWatch.event(activity, version + " handed to Android (session)", "η " + version + " δόθηκε στο Android (session)");
                s.commit(pending.getIntentSender());
                if (owner) progress.set(Tr.t(activity, "Step 3 of 3: Android installs " + version + " (no question). This app closes and opens again by itself.",
                        "Βήμα 3 από 3: το Android εγκαθιστά την " + version + " (χωρίς ερώτηση). Το app κλείνει και ξανανοίγει μόνο του."), -1);
                else progress.set(Tr.t(activity, "Step 3 of 3: Android asks \"Install?\": press Install (tablet upright). Then this app closes and H4 CNC " + version + " opens by itself.",
                        "Βήμα 3 από 3: το Android ρωτά «Εγκατάσταση;»: πάτα Εγκατάσταση (tablet όρθιο). Μετά αυτό το app κλείνει και το H4 CNC " + version + " ανοίγει μόνο του."), -1);
            } catch (Exception e) {
                s.abandon();
                throw e;
            } finally {
                try {
                    s.close();
                } catch (Exception ignored) {
                }
            }
        } catch (Exception e) {
            progress.dismiss();
            openInstaller(activity, apk, version);   // the older way
        }
    }

    // Android's installer screen, opened as the Files app opens a downloaded APK (app 1.66): ACTION_VIEW in a task of
    // its own, no answer asked. Until 1.65 it was opened with startActivityForResult (ACTION_INSTALL_PACKAGE,
    // EXTRA_RETURN_RESULT): the installer then ran in this app's own task and had to answer this app while Android
    // closed this app to replace it; on the owner's Huawei (Android 7) it stayed at "Installing..." now and then, while
    // the same file opened from Files installed at once. The end is seen as before: the new version opens by itself
    // (UpdatedReceiver); still the old one at the next opening = not installed (maybeCheck).
    @SuppressWarnings("deprecation")
    private static void openInstaller(MainActivity activity, File apk, String version) {
        Intent i = new Intent(Intent.ACTION_VIEW);
        if (Build.VERSION.SDK_INT >= 24) {
            i.setDataAndType(ApkProvider.uri(activity), "application/vnd.android.package-archive");
            i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } else {
            // Android 5 and 6 take a plain file: make it readable by the installer
            apk.setReadable(true, false);
            apk.getParentFile().setExecutable(true, false);
            i.setDataAndType(Uri.fromFile(apk), "application/vnd.android.package-archive");
        }
        i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        try {
            // remembered: if the app opens again still at the old version, it says the install did not go through
            activity.getSharedPreferences("h4", Context.MODE_PRIVATE).edit().putString("installTried", version)
                    .putLong("installAt", System.currentTimeMillis()).commit();
            ExitWatch.event(activity, version + " handed to Android (installer screen, own task)", "η " + version + " δόθηκε στο Android (οθόνη εγκατάστασης, χωριστή)");
            activity.startActivity(i);
            // app 1.73: this app then closes, as one leaves the Files app: nothing of it is in front or waiting while
            // Android replaces it (the owner: "maybe it is stuck because the app stays open"). The new version opens
            // by itself (UpdatedReceiver); if Android's screen is cancelled, the app is simply opened again.
            activity.web().postDelayed(() -> {
                try {
                    activity.finishAndRemoveTask();
                } catch (Exception ignored) {
                }
            }, 1200);
        } catch (Exception e) {
            tell(activity, Tr.t(activity, "Android's installer did not open: ", "Ο εγκαταστάτης του Android δεν άνοιξε: ") + e.getMessage());
        }
    }

    // The installed app was signed with another key (the early test versions): Android can only install the new
    // one after this one is removed. Uninstalling loses only the app's own settings (the H4 address, screen).
    private static void offerUninstall(MainActivity activity) {
        if (activity.isFinishing()) return;
        new AlertDialog.Builder(activity).setTitle(Tr.t(activity, "App update", "Ενημέρωση app"))
                .setMessage(Tr.greek(activity) ? "Το εγκατεστημένο H4 CNC έχει άλλη υπογραφή (παλιά δοκιμαστική έκδοση), οπότε το Android "
                        + "δεν μπορεί να το ενημερώσει.\n\nΑπεγκατάστησέ το τώρα, κατέβασε ξανά το H4CNC.apk από\n" + LATEST
                        + "\nκαι άνοιξέ το. Χάνονται μόνο οι ρυθμίσεις του app (διεύθυνση H4, οθόνη)· το H4 τα κρατά όλα." : "The installed H4 CNC was signed with another key (an early test version), so Android "
                        + "cannot update it.\n\nUninstall it now, then download H4CNC.apk once more from\n"
                        + LATEST + "\nand open it. Only the app's own settings are lost (the H4 address, the "
                        + "screen); the H4 keeps everything.")
                .setPositiveButton(Tr.t(activity, "Uninstall", "Απεγκατάσταση"), (d, w) -> {
                    try {
                        activity.startActivity(new Intent(Intent.ACTION_DELETE, Uri.parse("package:" + activity.getPackageName())));
                    } catch (Exception ignored) {
                    }
                })
                .setNegativeButton(Tr.t(activity, "Later", "Αργότερα"), null).show();
    }

    static final String LATEST = "https://github.com/Marioskiv/nanoels-cnc/releases/latest/download/H4CNC.apk";

    // The installer's answer (MainActivity.onActivityResult). On success Android replaces and restarts the app.
    static void installResult(MainActivity activity, int result, Intent data) {
        ExitWatch.event(activity, "installer screen answered " + result + (data != null ? " (" + data.getIntExtra("android.intent.extra.INSTALL_RESULT", 0) + ")" : ""),
                "η οθόνη εγκατάστασης απάντησε " + result + (data != null ? " (" + data.getIntExtra("android.intent.extra.INSTALL_RESULT", 0) + ")" : ""));
        // cancelled in the installer: not a failed install, no reminder at the next start
        if (result == android.app.Activity.RESULT_CANCELED) {
            activity.getSharedPreferences("h4", Context.MODE_PRIVATE).edit().remove("installTried").apply();
            flipWay(activity);  // the next try uses the install session
        }
        if (result == android.app.Activity.RESULT_OK || result == android.app.Activity.RESULT_CANCELED) return;
        flipWay(activity);
        int code = data != null ? data.getIntExtra("android.intent.extra.INSTALL_RESULT", 0) : 0;
        // -7 INSTALL_FAILED_UPDATE_INCOMPATIBLE: another signature
        if (code == -7) offerUninstall(activity);
        else tell(activity, Tr.t(activity, "The update was not installed (Android code " + code + ").", "Η ενημέρωση δεν εγκαταστάθηκε (κωδικός Android " + code + ")."));
    }

    // "1.10" > "1.9": compares the numbers between the dots.
    static boolean newer(String a, String b) {
        String[] x = a.split("\\."), y = b.split("\\.");
        for (int i = 0; i < Math.max(x.length, y.length); i++) {
            int p = i < x.length ? parse(x[i]) : 0, q = i < y.length ? parse(y[i]) : 0;
            if (p != q) return p > q;
        }
        return false;
    }

    private static int parse(String s) {
        try {
            return Integer.parseInt(s.replaceAll("[^0-9]", ""));
        } catch (Exception e) {
            return 0;
        }
    }
}
