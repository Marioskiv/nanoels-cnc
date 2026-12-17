// NanoEls H4 CNC app: what a computer on the workshop's network can read from the tablet without adb (app 1.84).
// adb over WiFi ends whenever the tablet restarts (no root on the owner's Huawei); the app opens by itself at every
// start, so it answers instead, on port 8090, only to addresses of the local network:
//   GET  /status          the app, the tablet and the update state (JSON)
//   GET  /log?n=500       the app log, newest first (AppLog)
//   GET  /logcat?n=1000   Android's log of the app's own process (errors with their stack)
//   POST /update          look for an app update now and install it (silently when the app is the Device Owner),
//                         only while the H4 stands: not ON, no program, Idle
//   POST /owner/release   the app stops being the tablet's Device Owner (Owner.java)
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

import java.io.BufferedReader;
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
                reply(out, 200, "text/plain", logcat(Math.max(1, Math.min(n, 20000))));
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
                reply(out, 200, "text/plain", "H4 CNC app " + (a != null ? BuildInfo.version(a) : "?") + ": GET /status, /log?n=500, /logcat?n=1000; POST /update, /owner/release\n");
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

    private static void reply(OutputStream out, int code, String type, String body) throws Exception {
        byte[] b = body.getBytes(StandardCharsets.UTF_8);
        String head = "HTTP/1.1 " + code + " " + (code == 200 ? "OK" : code == 202 ? "Accepted" : code == 404 ? "Not Found" : code == 403 ? "Forbidden" : "Conflict")
                + "\r\nContent-Type: " + type + "; charset=utf-8\r\nContent-Length: " + b.length + "\r\nConnection: close\r\n\r\n";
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
                j.put("h4", a.h4Address());
                j.put("installTried", c.getSharedPreferences("h4", Context.MODE_PRIVATE).getString("installTried", ""));
                try {
                    j.put("playStore", c.getPackageManager().getApplicationEnabledSetting("com.android.vending"));
                } catch (Exception e) {
                    j.put("playStore", "absent");
                }
                j.put("verifier", Settings.Global.getString(c.getContentResolver(), "package_verifier_enable"));
                WifiManager w = (WifiManager) c.getSystemService(Context.WIFI_SERVICE);
                WifiInfo wi = w != null ? w.getConnectionInfo() : null;
                if (wi != null) j.put("wifiRssi", wi.getRssi()).put("wifiSsid", wi.getSSID()).put("wifiMbps", wi.getLinkSpeed());
            }
            j.put("update", lastUpdate);
        } catch (Exception ignored) {
        }
        return j;
    }

    // Android's log of this app's own process (Android 7 and newer give an app only its own lines)
    private static String logcat(int n) {
        try {
            Process p = Runtime.getRuntime().exec(new String[]{"logcat", "-d", "-v", "time", "-t", String.valueOf(n)});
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
