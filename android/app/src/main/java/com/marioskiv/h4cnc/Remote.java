// NanoEls H4 CNC app: what a computer on the workshop's network can read from the tablet without adb (app 1.84).
// adb over WiFi ends whenever the tablet restarts (no root on the owner's Huawei); the app opens by itself at every
// start, so it answers instead, on port 8090, only to addresses of the local network:
//   GET  /status          the app, the tablet and the update state (JSON)
//   GET  /log?n=500       the app log, newest first (AppLog)
//   GET  /logcat?n=1000   Android's log of the app's own process (errors with their stack)
//   POST /update          look for an app update now and install it (silently when the app is the Device Owner),
//                         only while the H4 stands: not ON, no program, Idle
//   POST /owner/release   the app stops being the tablet's Device Owner (Owner.java)
// app 1.86 (READ_LOGS and WRITE_SECURE_SETTINGS given once over adb: pm grant):
//   GET  /logcat?n=&b=main,system,crash   Android's whole log (all apps), not only the app's
//   GET  /screenshot      the app's screen as it is now (JPEG)
//   GET  /setting?ns=global|secure|system&name=X        read a setting of the tablet
//   POST /setting?ns=global|secure|system&name=X&value=Y   change it (logged; the old value is in the answer)
//   POST /reboot          the tablet restarts (Device Owner), only while the H4 stands
//   POST /stayon?on=1|0   the screen stays on while charging (Device Owner)
// app 1.87:
//   POST /lock?on=0|1     no lock screen (the default: the app comes up at once) or the lock screen as usual
// Nothing here moves the machine or changes a setting of the H4.
// https://github.com/Marioskiv/nanoels-cnc
// Copyright (c) 2026 Marioskiv
// SPDX-License-Identifier: GPL-3.0-or-later
package com.marioskiv.h4cnc;

import android.content.Context;
import android.net.wifi.WifiInfo;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.SystemClock;
import android.provider.Settings;

import org.json.JSONObject;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.view.View;

import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.lang.ref.WeakReference;
import java.net.HttpURLConnection;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.Scanner;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

final class Remote {
    static final int PORT = 8090;
    private static volatile WeakReference<MainActivity> activity = new WeakReference<>(null);
    private static volatile boolean started;
    static volatile String lastUpdate = "";   // the last update asked from here or done by itself, for /status

    private Remote() {
    }

    static void start(MainActivity a) {
        activity = new WeakReference<>(a);
        if (started) return;
        started = true;
        Thread t = new Thread(Remote::serve, "h4-remote");
        t.setDaemon(true);
        t.start();
    }

    private static void serve() {
        while (true) {
            try (ServerSocket server = new ServerSocket(PORT)) {
                AppLog.add("REMOTE", "answers on port " + PORT + " (status, log, logcat, update)");
                while (true) {
                    final Socket s = server.accept();
                    Thread t = new Thread(() -> handle(s), "h4-remote-req");
                    t.setDaemon(true);
                    t.start();
                }
            } catch (Exception e) {
                AppLog.add("REMOTE", "port " + PORT + " stopped: " + e.getMessage() + " (again in 10 s)");
                try {
                    Thread.sleep(10000);
                } catch (InterruptedException ie) {
                    return;
                }
            }
        }
    }

    private static boolean local(InetAddress a) {
        return a.isLoopbackAddress() || a.isSiteLocalAddress() || a.isLinkLocalAddress();
    }

    private static void handle(Socket s) {
        try (Socket sock = s) {
            sock.setSoTimeout(5000);
            BufferedReader in = new BufferedReader(new InputStreamReader(sock.getInputStream(), StandardCharsets.UTF_8));
            String first = in.readLine();
            if (first == null) return;
            for (String h; (h = in.readLine()) != null && !h.isEmpty(); ) {
                // headers: not needed
            }
            OutputStream out = sock.getOutputStream();
            if (!local(sock.getInetAddress())) {
                reply(out, 403, "text/plain", "only from the local network\n");
                return;
            }
            String[] p = first.split(" ");
            String method = p.length > 0 ? p[0] : "", target = p.length > 1 ? p[1] : "/";
            String path = target.contains("?") ? target.substring(0, target.indexOf('?')) : target;
            int n = number(target, "n", 500);
            MainActivity a = activity.get();
            if ("GET".equals(method) && "/status".equals(path)) {
                reply(out, 200, "application/json", status(a).toString(1) + "\n");
            } else if ("GET".equals(method) && "/log".equals(path)) {
                reply(out, 200, "text/plain", AppLog.read(Math.max(1, Math.min(n, 20000))));
            } else if ("GET".equals(method) && "/logcat".equals(path)) {
                reply(out, 200, "text/plain", logcat(Math.max(1, Math.min(n, 50000)), param(target, "b", "main,system,crash")));
            } else if ("GET".equals(method) && "/screenshot".equals(path)) {
                if (a == null || a.isFinishing()) {
                    reply(out, 409, "text/plain", "the app is not open\n");
                    return;
                }
                reply(out, 200, "image/jpeg", screenshot(a));
            } else if ("/setting".equals(path) && ("GET".equals(method) || "POST".equals(method))) {
                reply(out, 200, "text/plain", setting(a, param(target, "ns", "global"), param(target, "name", ""),
                        "POST".equals(method) ? param(target, "value", null) : null, sock.getInetAddress().getHostAddress()) + "\n");
            } else if ("POST".equals(method) && "/reboot".equals(path)) {
                if (a == null) {
                    reply(out, 409, "text/plain", "the app is not open\n");
                    return;
                }
                String busy = h4Busy(a);
                if (busy != null) {
                    reply(out, 409, "text/plain", "not now: " + busy + "\n");
                    return;
                }
                reply(out, 200, "text/plain", "restart asked; the app answers again about a minute after the tablet starts\n");
                final Context c = a.getApplicationContext();
                new Thread(() -> {
                    try {
                        Thread.sleep(1000);
                    } catch (InterruptedException ignored) {
                    }
                    Owner.reboot(c);
                }).start();
            } else if ("POST".equals(method) && "/lock".equals(path)) {
                reply(out, 200, "text/plain", (a == null ? "the app is not open" : Owner.lock(a, number(target, "on", 0) != 0, true)) + "\n");
            } else if ("POST".equals(method) && "/stayon".equals(path)) {
                reply(out, 200, "text/plain", (a == null ? "the app is not open" : Owner.stayOn(a, number(target, "on", 1) != 0)) + "\n");
            } else if ("POST".equals(method) && "/update".equals(path)) {
                if (a == null || a.isFinishing()) {
                    reply(out, 409, "text/plain", "the app is not open\n");
                    return;
                }
                String busy = h4Busy(a);
                if (busy != null) {
                    reply(out, 409, "text/plain", "not now: " + busy + "\n");
                    return;
                }
                AppLog.add("REMOTE", "update asked from " + sock.getInetAddress().getHostAddress());
                a.runOnUiThread(() -> UpdateCheck.check(a, true, true));
                reply(out, 202, "text/plain", "looking for an update; " + (Owner.is(a) ? "it installs by itself" : "Android asks Install? on the tablet")
                        + ". See /status (update) and /log.\n");
            } else if ("POST".equals(method) && "/owner/release".equals(path)) {
                Context c = a != null ? a : null;
                reply(out, 200, "text/plain", (c == null ? "the app is not open" : Owner.release(c)) + "\n");
            } else if ("GET".equals(method) && "/".equals(path)) {
                reply(out, 200, "text/plain", "H4 CNC app " + (a != null ? BuildInfo.version(a) : "?") + ": GET /status, /log?n=500, /logcat?n=1000&b=main,system,crash, /screenshot, /setting?ns=&name=; POST /update, /reboot, /stayon?on=1, /lock?on=0, /setting?ns=&name=&value=, /owner/release\n");
            } else {
                reply(out, 404, "text/plain", "not here\n");
            }
        } catch (Exception ignored) {
        }
    }

    private static int number(String target, String key, int def) {
        try {
            for (String kv : target.substring(target.indexOf('?') + 1).split("&"))
                if (kv.startsWith(key + "=")) return Integer.parseInt(kv.substring(key.length() + 1));
        } catch (Exception ignored) {
        }
        return def;
    }

    private static String param(String target, String key, String def) {
        try {
            for (String kv : target.substring(target.indexOf('?') + 1).split("&"))
                if (kv.startsWith(key + "=")) return java.net.URLDecoder.decode(kv.substring(key.length() + 1), "UTF-8");
        } catch (Exception ignored) {
        }
        return def;
    }

    private static void reply(OutputStream out, int code, String type, String body) throws Exception {
        reply(out, code, type, body.getBytes(StandardCharsets.UTF_8));
    }

    private static void reply(OutputStream out, int code, String type, byte[] b) throws Exception {
        String head = "HTTP/1.1 " + code + " " + (code == 200 ? "OK" : code == 202 ? "Accepted" : code == 404 ? "Not Found" : code == 403 ? "Forbidden" : "Conflict")
                + "\r\nContent-Type: " + type + (type.startsWith("text") || type.endsWith("json") ? "; charset=utf-8" : "") + "\r\nContent-Length: " + b.length + "\r\nConnection: close\r\n\r\n";
        out.write(head.getBytes(StandardCharsets.US_ASCII));
        out.write(b);
        out.flush();
    }

    @SuppressWarnings("deprecation")
    private static JSONObject status(MainActivity a) {
        JSONObject j = new JSONObject();
        try {
            j.put("app", a != null ? BuildInfo.version(a) : "?");
            j.put("open", a != null && !a.isFinishing());
            j.put("android", Build.VERSION.RELEASE).put("model", Build.MANUFACTURER + " " + Build.MODEL);
            j.put("upMinutes", SystemClock.elapsedRealtime() / 60000);
            j.put("memory", AppLog.memory().replaceFirst("^ · ", ""));
            if (a != null) {
                Context c = a.getApplicationContext();
                j.put("deviceOwner", Owner.is(c));
                j.put("adminActive", Owner.adminActive(c));
                j.put("h4", a.h4Address());
                j.put("installTried", c.getSharedPreferences("h4", Context.MODE_PRIVATE).getString("installTried", ""));
                try {
                    j.put("playStore", c.getPackageManager().getApplicationEnabledSetting("com.android.vending"));
                } catch (Exception e) {
                    j.put("playStore", "absent");
                }
                j.put("verifier", Settings.Global.getString(c.getContentResolver(), "package_verifier_enable"));
                j.put("readLogs", c.checkCallingOrSelfPermission("android.permission.READ_LOGS") == android.content.pm.PackageManager.PERMISSION_GRANTED);
                j.put("secureSettings", c.checkCallingOrSelfPermission("android.permission.WRITE_SECURE_SETTINGS") == android.content.pm.PackageManager.PERMISSION_GRANTED);
                j.put("stayOn", Settings.Global.getString(c.getContentResolver(), Settings.Global.STAY_ON_WHILE_PLUGGED_IN));
                j.put("screenOffMs", Settings.System.getString(c.getContentResolver(), Settings.System.SCREEN_OFF_TIMEOUT));
                j.put("adb", Settings.Global.getString(c.getContentResolver(), Settings.Global.ADB_ENABLED));
                WifiManager w = (WifiManager) c.getSystemService(Context.WIFI_SERVICE);
                WifiInfo wi = w != null ? w.getConnectionInfo() : null;
                if (wi != null) j.put("wifiRssi", wi.getRssi()).put("wifiSsid", wi.getSSID()).put("wifiMbps", wi.getLinkSpeed());
            }
            j.put("update", lastUpdate);
        } catch (Exception ignored) {
        }
        return j;
    }

    // Android's log: only the app's own lines, or every app's once READ_LOGS was given over adb (1.86)
    private static String logcat(int n, String buffers) {
        try {
            java.util.List<String> cmd = new java.util.ArrayList<>(java.util.Arrays.asList("logcat", "-d", "-v", "time", "-t", String.valueOf(n)));
            for (String b : buffers.split(",")) if (b.matches("main|system|crash|events|radio")) {
                cmd.add("-b");
                cmd.add(b);
            }
            Process p = Runtime.getRuntime().exec(cmd.toArray(new String[0]));
            InputStream in = p.getInputStream();
            Scanner sc = new Scanner(in, "UTF-8").useDelimiter("\\A");
            String s = sc.hasNext() ? sc.next() : "";
            in.close();
            p.destroy();
            return s;
        } catch (Exception e) {
            return "logcat: " + e.getMessage() + "\n";
        }
    }

    // the app's screen as it is now, drawn on the UI thread (JPEG: the tablet's WiFi is weak)
    private static byte[] screenshot(final MainActivity a) throws Exception {
        final byte[][] res = new byte[1][];
        final String[] err = new String[1];
        final CountDownLatch done = new CountDownLatch(1);
        a.runOnUiThread(() -> {
            try {
                View v = a.getWindow().getDecorView();
                Bitmap bm = Bitmap.createBitmap(v.getWidth(), v.getHeight(), Bitmap.Config.ARGB_8888);
                v.draw(new Canvas(bm));
                ByteArrayOutputStream o = new ByteArrayOutputStream();
                bm.compress(Bitmap.CompressFormat.JPEG, 80, o);
                bm.recycle();
                res[0] = o.toByteArray();
            } catch (Throwable e) {
                err[0] = e.toString();
            }
            done.countDown();
        });
        if (!done.await(5, TimeUnit.SECONDS)) throw new Exception("the screen did not answer in 5 s");
        if (err[0] != null) throw new Exception(err[0]);
        return res[0];
    }

    // a setting of the tablet: read, or changed (WRITE_SECURE_SETTINGS for global and secure, given once over adb)
    private static String setting(MainActivity a, String ns, String name, String value, String from) {
        if (a == null) return "the app is not open";
        if (name == null || !name.matches("[A-Za-z0-9_.]+")) return "name?";
        android.content.ContentResolver r = a.getContentResolver();
        try {
            String old = "global".equals(ns) ? Settings.Global.getString(r, name) : "secure".equals(ns) ? Settings.Secure.getString(r, name)
                    : "system".equals(ns) ? Settings.System.getString(r, name) : null;
            if (!ns.matches("global|secure|system")) return "ns: global, secure or system";
            if (value == null) return ns + " " + name + " = " + old;
            boolean ok = "global".equals(ns) ? Settings.Global.putString(r, name, value) : "secure".equals(ns) ? Settings.Secure.putString(r, name, value)
                    : Settings.System.putString(r, name, value);
            AppLog.add("REMOTE", "setting " + ns + " " + name + ": " + old + " -> " + value + (ok ? "" : " (refused)") + " from " + from);
            return ns + " " + name + ": " + old + " -> " + value + (ok ? "" : " (refused)");
        } catch (Exception e) {
            return "could not: " + e.getMessage();
        }
    }

    // null when the H4 stands (not ON, no program, Idle) so the app may close for an update; else why not. Asked of
    // the H4 itself; not reachable counts as busy (the app cannot know what it does).
    static String h4Busy(MainActivity a) {
        String addr = a != null ? a.h4Address() : null;
        if (addr == null) return "no H4 address";
        try {
            HttpURLConnection c = Net.get("http://" + addr + "/status", 3000, 4000);
            if (c.getResponseCode() != 200) return "the H4 answered " + c.getResponseCode();
            InputStream in = c.getInputStream();
            Scanner sc = new Scanner(in, "UTF-8").useDelimiter("\\A");
            JSONObject st = new JSONObject(sc.hasNext() ? sc.next() : "{}");
            in.close();
            c.disconnect();
            if (st.optInt("on", 0) != 0) return "the H4 is ON";
            if (st.optInt("jog", 0) != 0) return "an axis is jogging";
            if (st.optBoolean("running", false) || st.optInt("running", 0) != 0) return "a program runs";
            String state = st.optString("state", "");
            if (!state.isEmpty() && !"Idle".equals(state)) return "the H4 is " + state;
            JSONObject cs = st.optJSONObject("cs");
            if (cs != null && (cs.optInt("on", 0) != 0 || cs.optDouble("want", 0) != 0)) return "C turns as the spindle";
            return null;
        } catch (Exception e) {
            return "the H4 did not answer (" + e.getMessage() + ")";
        }
    }
}
