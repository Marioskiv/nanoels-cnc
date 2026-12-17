// NanoEls H4 CNC app: the device admin part Android needs for the app to be the tablet's Device Owner (Owner.java).
// It asks for no policy: the app only installs its own updates as the owner.
// https://github.com/Marioskiv/nanoels-cnc
// Copyright (c) 2026 Marioskiv
// SPDX-License-Identifier: GPL-3.0-or-later
package com.marioskiv.h4cnc;

import android.app.admin.DeviceAdminReceiver;
import android.content.Context;
import android.content.Intent;

public final class AdminReceiver extends DeviceAdminReceiver {
    @Override
    public void onEnabled(Context c, Intent i) {
        AppLog.init(c);
        AppLog.add("OWNER", "device admin enabled");
    }

    @Override
    public void onDisabled(Context c, Intent i) {
        AppLog.init(c);
        AppLog.add("OWNER", "device admin disabled");
    }
}
