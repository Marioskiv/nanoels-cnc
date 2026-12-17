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
import android.content.Context;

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
