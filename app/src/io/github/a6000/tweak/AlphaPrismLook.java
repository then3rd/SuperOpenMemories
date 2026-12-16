package io.github.a6000.tweak;

import android.app.Activity;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.io.IOException;
import java.util.HashMap;
import java.util.Map;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReference;

/** Coordinates the RAM-only AlphaPrism Look helper and caches its live status for the UI. */
public class AlphaPrismLook {
    public interface Listener {
        void onComplete(String error);
    }

    private static final String HELPER_NAME = "libmodsmenu.so";
    private static final String HELPER = "/android/data/lib/io.github.a6000.tweak/lib/" + HELPER_NAME;
    private static final long PROBE_TIMEOUT_MS = 120000;
    private static final long INSTALL_TIMEOUT_MS = 120000;
    private static final AtomicLong REQUEST_SEQUENCE = new AtomicLong();

    private final Activity activity;
    private final File helperFile;
    private volatile boolean pending;
    private volatile boolean supported;
    private volatile boolean installed;
    private volatile String message = "Checking camera compatibility...";
    private boolean running;

    public AlphaPrismLook(Activity activity) {
        this.activity = activity;
        helperFile = new File(activity.getApplicationInfo().nativeLibraryDir, HELPER_NAME);
    }

    public synchronized void refresh(final Listener listener) {
        if (running)
            return;
        if (!helperFile.isFile()) {
            supported = false;
            installed = false;
            message = "AlphaPrism installer is not included in this build";
            if (listener != null)
                listener.onComplete(null);
            return;
        }
        start("status", false, listener);
    }

    public synchronized void install(final Listener listener) {
        if (running || pending)
            return;
        if (!helperFile.isFile()) {
            supported = false;
            installed = false;
            message = "AlphaPrism installer is not included in this build";
            if (listener != null)
                listener.onComplete(message);
            return;
        }
        pending = true;
        installed = false;
        start("install", true, listener);
    }

    private void start(final String action, final boolean installing, final Listener listener) {
        running = true;
        final String request = Long.toString(System.currentTimeMillis()) +
                Long.toString(REQUEST_SEQUENCE.incrementAndGet());
        final String statusName = "alphaprism.status." + request;
        final File status = new File(Config.DIR, statusName);
        final String command = "/bin/busybox rm -f " + Config.ROOT_DIR + "/" + statusName + "; " +
                HELPER + " " + action + " " + request + " >/dev/null 2>&1 &";
        Thread worker = new Thread(() -> {
            String error = null;
            try {
                if (command.length() > 255)
                    throw new NativeException("AlphaPrism helper command exceeds the camera limit");
                Shell.exec(command);
                Map<String, String> result = waitForResult(request, status, installing ? INSTALL_TIMEOUT_MS : PROBE_TIMEOUT_MS);
                String state = result.get("state");
                supported = "1".equals(result.get("supported"));
                installed = "installed".equals(state);
                message = result.get("message");
                if (message == null || message.length() == 0)
                    message = installed ? "Installed in RAM" : supported ? "Not installed" : "Unsupported camera or firmware";
                String details = "state=" + state + ", model=" + result.get("model") +
                        ", firmware=" + result.get("firmware") + ", pid=" + result.get("pid") +
                        ", message=" + message + ", debug=" + result.get("debug");
                if (supported)
                    Logger.info("AlphaPrismLook." + action, details);
                else
                    Logger.error("AlphaPrismLook." + action, details);
                if (installing && !installed)
                    error = message;
            } catch (Exception e) {
                Logger.error("AlphaPrismLook." + action, e);
                supported = false;
                installed = false;
                message = e.getMessage() == null ? "AlphaPrism status check failed" : e.getMessage();
                if (installing)
                    error = message;
            } finally {
                if (status.exists() && !status.delete())
                    Logger.error("AlphaPrismLook." + action, "Could not remove status file " + status);
                pending = false;
                synchronized (AlphaPrismLook.this) {
                    running = false;
                }
                final String resultError = error;
                if (!activity.isFinishing())
                    activity.runOnUiThread(() -> {
                        if (listener != null)
                            listener.onComplete(resultError);
                    });
            }
        }, "AlphaPrismLook-" + action);
        worker.setDaemon(true);
        worker.start();
    }

    private Map<String, String> waitForResult(String request, File status, long timeout) throws Exception {
        final AtomicReference<Map<String, String>> result = new AtomicReference<Map<String, String>>();
        final AtomicReference<IOException> permissionError = new AtomicReference<IOException>();
        Condition.waitFor(() -> {
            try {
                Map<String, String> values = readStatus(status);
                if (!request.equals(values.get("request")))
                    return false;
                String state = values.get("state");
                if (state == null || "installing".equals(state))
                    return false;
                result.set(values);
                return true;
            } catch (IOException e) {
                if (e.getMessage() != null && e.getMessage().contains("Permission denied"))
                    permissionError.compareAndSet(null, e);
                return false;
            }
        }, 200, timeout);
        if (result.get() == null) {
            IOException readError = permissionError.get();
            if (readError != null)
                throw new IOException("Permission denied reading AlphaPrism status file " + status, readError);
            throw new TimeoutException("Timed out waiting for AlphaPrism status");
        }
        return result.get();
    }

    private static Map<String, String> readStatus(File status) throws IOException {
        Map<String, String> values = new HashMap<String, String>();
        BufferedReader reader = new BufferedReader(new FileReader(status));
        try {
            String line;
            while ((line = reader.readLine()) != null) {
                int equals = line.indexOf('=');
                if (equals > 0)
                    values.put(line.substring(0, equals), line.substring(equals + 1));
            }
        } finally {
            reader.close();
        }
        if (!values.containsKey("state") || !values.containsKey("request"))
            throw new IOException("Invalid AlphaPrism status result");
        return values;
    }

    public boolean isSupported() {
        return supported;
    }

    public boolean isInstalled() {
        return installed;
    }

    public boolean isPending() {
        return pending;
    }

    public String getSummary() {
        if (pending)
            return "Installing...";
        if (!supported)
            return message;
        return installed ? "Installed in RAM · full reboot to remove" :
                "Native Sony MENU · Look (Off / LogC3 / S-Log2)";
    }
}
