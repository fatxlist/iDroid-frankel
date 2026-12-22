// SPDX-License-Identifier: GPL-3.0-or-later
package dev.idroid.panel;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.net.ConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;

import java.io.File;
import java.io.FileDescriptor;
import java.io.IOException;
import java.lang.ref.WeakReference;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;

/** Android reports its own capabilities. Only idroid-installd can supply the guest checks. */
final class NetworkCheck {
    // 主线程管理同一次检查。重新打开对话框只订阅现有任务，不再发出网络请求。
    private static NetworkCheck current;
    static String lastResult(Context c) {
        android.content.SharedPreferences prefs = c.getSharedPreferences("network-check", Context.MODE_PRIVATE);
        String summary = prefs.getString("summary", null);
        if (summary == null) return "not run";
        return prefs.getLong("boot", -1) == prefs.getLong("active", 0)
                ? summary : "previous boot or version only\n" + summary;
    }
    private final Device device;
    private final ArrayList<WeakReference<Dialogs.Modal>> dialogs = new ArrayList<>();
    private String unseen;

    private NetworkCheck(Device device) { this.device = device; }

    static String androidNetwork(Context c) {
        try {
            ConnectivityManager cm = c.getSystemService(ConnectivityManager.class);
            if (cm == null) return c.getString(R.string.net_unknown);
            Network network = cm.getActiveNetwork();
            NetworkCapabilities caps = cm.getNetworkCapabilities(network);
            if (caps == null) return c.getString(R.string.net_offline);
            String dns = c.getString(R.string.net_unknown);
            if (android.os.Build.VERSION.SDK_INT >= 28) {
                try {
                    LinkProperties links = cm.getLinkProperties(network);
                    if (links != null) dns = c.getString(NetworkLink.privateDnsActive(links)
                            ? R.string.net_enabled : R.string.net_disabled);
                } catch (RuntimeException ignored) {
                    // Keep the validation and VPN result if the network disappeared.
                }
            }
            String vpn = c.getString(caps.hasTransport(NetworkCapabilities.TRANSPORT_VPN)
                    ? R.string.net_enabled : R.string.net_disabled);
            return c.getString(caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)
                    ? R.string.net_validated : R.string.net_unverified)
                    + "\n" + c.getString(R.string.net_context, vpn, dns);
        } catch (RuntimeException e) {
            return c.getString(R.string.net_unknown);
        }
    }

    private static String host(Context c) {
        return c.getString(R.string.net_host, androidNetwork(c)) + "\n\n";
    }

    static void show(Activity a, Device device) {
        if (current != null && current.unseen == null) {
            current.observe(a);
            return;
        }
        Dialogs.Builder dialog = Dialogs.builder(a).setTitle(R.string.net_check)
                .setNegativeButton(android.R.string.cancel, null);
        if (current != null && current.device == device) {
            selectable(dialog.setMessage(a.getString(R.string.net_previous, current.unseen)).show());
            current = null;
            return;
        }
        if (!device.installed(a)) {
            dialog.setMessage(host(a) + a.getString(R.string.net_not_running)).show();
            return;
        }
        dialog.setMessage(host(a) + a.getString(R.string.net_consent, device.system))
                .setPositiveButton(R.string.net_run, (d, w) -> run(a, device)).show();
    }

    private void observe(Activity a) {
        Dialogs.Modal dialog = Dialogs.builder(a).setTitle(R.string.net_check)
                .setMessage(host(a) + a.getString(R.string.net_in_progress, device.system))
                .setPositiveButton(android.R.string.ok, null).show();
        dialog.setOwnerActivity(a);
        dialogs.add(new WeakReference<>(dialog));
    }

    private static void run(Activity a, Device device) {
        if (current != null && current.unseen == null) {
            current.observe(a);
            return;
        }
        current = new NetworkCheck(device);
        current.observe(a);
        current.start(a.getApplicationContext());
    }

    private void start(Context app) {
        new Thread(() -> {
            String result;
            try {
                result = check(app, device);
            } catch (IOException | ErrnoException | RuntimeException e) {
                result = app.getString(R.string.net_unavailable);
            }
            String guest = result;
            new Handler(Looper.getMainLooper()).post(() -> finish(host(app) + guest));
        }, "guest network check").start();
    }

    private static void selectable(Dialogs.Modal dialog) {
        android.widget.TextView text = dialog.findViewById(android.R.id.message);
        if (text != null) text.setTextIsSelectable(true);
    }

    private void finish(String message) {
        boolean shown = false;
        for (WeakReference<Dialogs.Modal> ref : dialogs) {
            Dialogs.Modal dialog = ref.get();
            if (dialog == null || !dialog.isShowing()) continue;
            Activity a = dialog.getOwnerActivity();
            if (a == null || a.isDestroyed() || a.isFinishing()) continue;
            dialog.setMessage(message);
            selectable(dialog);
            shown = true;
        }
        dialogs.clear();
        if (shown) current = null;
        else unseen = message;
    }

    // A user-requested comparison on the same Android default route. Verify
    // the hostname and chain without sending HTTP headers, cookies or files.
    private static String androidTls(Context c) {
        final String name = "example.com";
        javax.net.ssl.SSLSocketFactory factory =
                (javax.net.ssl.SSLSocketFactory) javax.net.ssl.SSLSocketFactory.getDefault();
        try (java.net.Socket tcp = new java.net.Socket()) {
            tcp.connect(new java.net.InetSocketAddress(name, 443), 5000);
            try (javax.net.ssl.SSLSocket tls = (javax.net.ssl.SSLSocket)
                    factory.createSocket(tcp, name, 443, true)) {
                tls.setSoTimeout(5000);
                javax.net.ssl.SSLParameters params = tls.getSSLParameters();
                params.setEndpointIdentificationAlgorithm("HTTPS");
                tls.setSSLParameters(params);
                tls.startHandshake();
                return c.getString(R.string.net_ok);
            }
        } catch (java.net.SocketTimeoutException e) {
            return c.getString(R.string.net_timeout);
        } catch (javax.net.ssl.SSLException e) {
            return c.getString(R.string.net_tls);
        } catch (IOException | RuntimeException e) {
            return c.getString(R.string.net_failed);
        }
    }

    private static String check(Context c, Device device) throws IOException, ErrnoException {
        if (Device.current(c) != device || !device.ios() || !device.installed(c))
            return c.getString(R.string.net_not_running);
        // 只读取本次独占创建的文件描述符，旧进程的迟到结果无法写入下一次检查。
        long boot = c.getSharedPreferences("network-check", Context.MODE_PRIVATE).getLong("active", 0);
        File file = new File(device.home(c), "network-check.report");
        Files.deleteIfExists(file.toPath());
        FileDescriptor fd = Os.open(file.getPath(), OsConstants.O_CREAT | OsConstants.O_EXCL | OsConstants.O_NOFOLLOW
                | OsConstants.O_RDONLY | OsConstants.O_CLOEXEC, 0600);
        try {
            if (!Installer.checkNetwork(c, device)) return c.getString(R.string.net_not_running);
            long deadline = SystemClock.elapsedRealtime() + 22000;
            byte[] codes = new byte[3];
            int n = 0;
            while (SystemClock.elapsedRealtime() < deadline) {
                if (Device.current(c) != device) return c.getString(R.string.net_unavailable);
                int bytes = Os.read(fd, codes, n, codes.length - n);
                if (bytes > 0) n += bytes;
                if (NetworkReport.complete(codes, n)) break;
                SystemClock.sleep(150);
            }
            String raw = new String(codes, 0, n, StandardCharsets.US_ASCII);
            String guest = report(c, device.system, raw);
            String stages = NetworkReport.stages(raw);
            if (stages != null && stages.startsWith("++") && stages.charAt(2) != '+') {
                guest += "\n" + c.getString(R.string.net_android_tls, androidTls(c));
            }
            // Logs can be collected after the settings process has restarted.
            // Keep only outcomes and time, never addresses or resolver names.
            String summary = new java.util.Date() + "\n" + androidNetwork(c) + "\n" + guest;
            if (raw.equals("++")) summary += "\nGuest HTTPS completion missing at Android deadline";
            c.getSharedPreferences("network-check", Context.MODE_PRIVATE).edit()
                    .putLong("boot", boot)
                    .putString("summary", summary).apply();
            return guest;
        } finally {
            try { Os.close(fd); } finally { Files.deleteIfExists(file.toPath()); }
        }
    }

    private static String report(Context c, String system, String codes) {
        if ("B".equals(codes)) return c.getString(R.string.net_busy, system);
        String stages = NetworkReport.stages(codes);
        if (stages == null) return c.getString(R.string.net_unavailable);
        return c.getString(R.string.net_report, system, status(c, stages.charAt(0)),
                status(c, stages.charAt(1)), status(c, stages.charAt(2)));
    }

    private static String status(Context c, char code) {
        switch (code) {
            case '+': return c.getString(R.string.net_ok);
            case '-': return c.getString(R.string.net_failed);
            case 'H': return c.getString(R.string.net_http);
            case 'S': return c.getString(R.string.net_tls);
            case 'T': return c.getString(R.string.net_timeout);
            default: return c.getString(R.string.net_skipped);
        }
    }
}
