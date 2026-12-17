// NanoEls H4 CNC app: the app as the tablet's Device Owner (app 1.84). The owner's tablet does nothing but run the H4;
// as Device Owner the app installs its own updates without Android's "Install?" screen (Android 6 and newer let a
// Device Owner install through PackageInstaller silently), also after the tablet restarts, which adb over WiFi does not
// survive. It is set once from a computer, when the tablet has no account:
//   adb shell dpm set-device-owner com.marioskiv.h4cnc/.AdminReceiver
// and given up by the app itself (release), as Android lets nothing else remove a Device Owner but a factory reset.
// https://github.com/Marioskiv/nanoels-cnc
// Copyright (c) 2026 Marioskiv
// SPDX-License-Identifier: GPL-3.0-or-later
package com.marioskiv.h4cnc;

import android.app.admin.DevicePolicyManager;
import android.content.ComponentName;
import android.content.Context;
import android.os.Build;
import android.provider.Settings;

final class Owner {
    private Owner() {
    }

    static boolean is(Context c) {
        try {
            DevicePolicyManager d = (DevicePolicyManager) c.getSystemService(Context.DEVICE_POLICY_SERVICE);
            return d != null && d.isDeviceOwnerApp(c.getPackageName());
        } catch (Exception e) {
            return false;
        }
    }

    private static DevicePolicyManager dpm(Context c) {
        return (DevicePolicyManager) c.getSystemService(Context.DEVICE_POLICY_SERVICE);
    }

    private static ComponentName admin(Context c) {
        return new ComponentName(c, AdminReceiver.class);
    }

    // The owner's device admin is active (1.86): on the owner's Huawei it was found lost after an update (17/12),
    // while the app stayed the Device Owner; then reboot and stay-on are refused until it is set again over adb:
    //   adb shell dpm set-active-admin com.marioskiv.h4cnc/.AdminReceiver
    static boolean adminActive(Context c) {
        try {
            return dpm(c).isAdminActive(admin(c));
        } catch (Exception e) {
            return false;
        }
    }

    // at each start: say it in the log when the app is the Device Owner without its admin
    static void checkAdmin(Context c) {
        if (is(c) && !adminActive(c))
            AppLog.add("OWNER", "Device Owner but its admin is not active: restart and stay-on refused (adb shell dpm set-active-admin com.marioskiv.h4cnc/.AdminReceiver)");
    }

    // app 1.86: the tablet restarts (Android 7 and newer); the app opens again by itself at the start
    static String reboot(Context c) {
        if (!is(c)) return "H4 CNC is not the Device Owner";
        if (Build.VERSION.SDK_INT < 24) return "needs Android 7";
        try {
            AppLog.addNow("OWNER", "the tablet restarts (asked from the computer)");
            dpm(c).reboot(admin(c));
            return "restarting";
        } catch (Exception e) {
            return "could not restart: " + e.getMessage();
        }
    }

    // app 1.86: the screen stays on while the tablet charges (on) or goes dark after its timeout as usual (off)
    static String stayOn(Context c, boolean on) {
        if (!is(c)) return "H4 CNC is not the Device Owner";
        try {
            dpm(c).setGlobalSetting(admin(c), Settings.Global.STAY_ON_WHILE_PLUGGED_IN, on ? "7" : "0");
            AppLog.add("OWNER", "screen stays on while charging: " + (on ? "yes" : "no"));
            return "screen stays on while charging: " + (on ? "yes" : "no");
        } catch (Exception e) {
            return "could not change: " + e.getMessage();
        }
    }

    // The app stops being the Device Owner: the tablet is an ordinary tablet again (updates ask "Install?" again).
    @SuppressWarnings("deprecation")
    static String release(Context c) {
        if (!is(c)) return "H4 CNC is not the Device Owner";
        try {
            DevicePolicyManager d = (DevicePolicyManager) c.getSystemService(Context.DEVICE_POLICY_SERVICE);
            d.clearDeviceOwnerApp(c.getPackageName());
            AppLog.add("OWNER", "the app is no longer the Device Owner");
            return "released: H4 CNC is no longer the Device Owner";
        } catch (Exception e) {
            return "could not release: " + e.getMessage();
        }
    }
}
