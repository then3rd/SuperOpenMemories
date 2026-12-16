package io.github.a6000.tweak;

import android.app.AlertDialog;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.net.ConnectivityManager;
import android.net.NetworkInfo;
import android.net.wifi.WifiInfo;
import android.net.wifi.WifiManager;
import android.os.Bundle;
import android.text.format.Formatter;

import java.util.concurrent.TimeoutException;

public class DeveloperActivity extends ItemActivity {
    private ConnectivityManager connectivityManager;
    private WifiManager wifiManager;
    private BroadcastReceiver receiver;
    private BaseItem wifiSwitch;
    private AlphaPrismLook alphaPrismLook;
    private BaseItem alphaPrismSwitch;

    /** A daemon switch: start/stop, then wait for the process to appear/disappear. */
    private abstract static class DaemonAdapter implements SwitchItem.Adapter {
        private final String tag;

        DaemonAdapter(String tag) {
            this.tag = tag;
        }

        protected abstract int pid();
        protected abstract void start() throws NativeException;
        protected abstract void stop() throws NativeException;

        @Override
        public boolean isAvailable() {
            return true;
        }

        @Override
        public boolean isEnabled() {
            return pid() != -1;
        }

        @Override
        public void setEnabled(final boolean enabled) throws InterruptedException, NativeException, TimeoutException {
            try {
                Logger.info(tag, "setting to " + enabled);
                if (enabled)
                    start();
                else
                    stop();
                Condition.waitFor(() -> isEnabled() == enabled, 500, 2000);
                Logger.info(tag, "done");
            } catch (InterruptedException | NativeException | TimeoutException e) {
                Logger.error(tag, e);
                throw e;
            }
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        connectivityManager = (ConnectivityManager) getSystemService(CONNECTIVITY_SERVICE);
        wifiManager = (WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE);
        alphaPrismLook = new AlphaPrismLook(this);

        wifiSwitch = addSwitch("Enable Wifi", new SwitchItem.Adapter() {
            @Override
            public boolean isAvailable() {
                return true;
            }

            @Override
            public boolean isEnabled() {
                return isWifiEnabled();
            }

            @Override
            public void setEnabled(boolean enabled) {
                setWifiEnabled(enabled);
            }

            @Override
            public String getSummary() {
                switch (wifiManager.getWifiState()) {
                    case WifiManager.WIFI_STATE_ENABLED:
                        NetworkInfo networkInfo = connectivityManager.getNetworkInfo(ConnectivityManager.TYPE_WIFI);
                        WifiInfo wifiInfo = wifiManager.getConnectionInfo();
                        if (networkInfo.isConnected()) {
                            return String.format("Connected to %s (IP: %s)", wifiInfo.getSSID(), Formatter.formatIpAddress(wifiInfo.getIpAddress()));
                        } else {
                            NetworkInfo.DetailedState state = WifiInfo.getDetailedStateOf(wifiInfo.getSupplicantState());
                            switch (state) {
                                case SCANNING:
                                    return "Scanning...";
                                case AUTHENTICATING:
                                case CONNECTING:
                                case OBTAINING_IPADDR:
                                    return "Connecting...";
                                default:
                                    return "Wifi enabled";
                            }
                        }
                    case WifiManager.WIFI_STATE_ENABLING:
                        return "Enabling...";
                    default:
                        return "Wifi disabled";
                }
            }
        });

        addSwitch("Enable Telnet", new DaemonAdapter("TelnetAdapter.setEnabled") {
            @Override
            protected int pid() {
                return Daemons.telnetPid();
            }

            @Override
            protected void start() throws NativeException {
                Daemons.startTelnet();
            }

            @Override
            protected void stop() throws NativeException {
                Daemons.stopTelnet();
            }

            @Override
            public String getSummary() {
                return isEnabled() ? "telnetd running on port 23" : "telnetd stopped";
            }
        });

        addSwitch("Enable ADB", new DaemonAdapter("AdbAdapter.setEnabled") {
            @Override
            protected int pid() {
                return Daemons.adbPid(DeveloperActivity.this);
            }

            @Override
            protected void start() throws NativeException {
                Daemons.startAdb(DeveloperActivity.this);
            }

            @Override
            protected void stop() throws NativeException {
                Daemons.stopAdb(DeveloperActivity.this);
            }

            @Override
            public String getSummary() {
                return isEnabled() ? "adbd running on port 5555" : "adbd stopped";
            }
        });

        addLabel("These stop at power-off. To start them at every power-on, use the Boot tab.");

        addLabel("AlphaPrism");
        alphaPrismSwitch = addSwitch("Enable Look Menu", new SwitchItem.AsyncAdapter() {
            @Override
            public boolean isAvailable() {
                return alphaPrismLook.isSupported();
            }

            @Override
            public boolean isEnabled() {
                return alphaPrismLook.isInstalled();
            }

            @Override
            public boolean isPending() {
                return alphaPrismLook.isPending();
            }

            @Override
            public void setEnabled(boolean enabled) {
                if (!enabled) {
                    new AlertDialog.Builder(DeveloperActivity.this)
                            .setTitle("Full restart required")
                            .setMessage("A full reboot that restarts im.elf is required to remove this RAM-only modification. Normal camera power-off may suspend im.elf and keep it installed.")
                            .setPositiveButton("OK", null)
                            .show();
                    return;
                }

                new AlertDialog.Builder(DeveloperActivity.this)
                        .setTitle("Install Look Menu")
                        .setMessage("Close the camera's native MENU before installing. A full reboot that restarts im.elf removes this RAM-only modification; normal camera power-off may only suspend it.")
                        .setNegativeButton("Cancel", null)
                        .setPositiveButton("Install", (dialog, which) -> {
                            alphaPrismLook.install(error -> {
                                alphaPrismSwitch.update();
                                if (error != null) {
                                    new AlertDialog.Builder(DeveloperActivity.this)
                                            .setTitle("AlphaPrism installation failed")
                                            .setMessage(error)
                                            .setPositiveButton("OK", null)
                                            .show();
                                }
                            });
                            alphaPrismSwitch.update();
                        })
                        .show();
            }

            @Override
            public String getSummary() {
                return alphaPrismLook.getSummary();
            }

            @Override
            public String getUnavailableSummary() {
                return alphaPrismLook.getSummary();
            }
        });

        addButton("Wifi settings", this::onSettingsButtonClicked);

        receiver = new BroadcastReceiver() {
            @Override
            public void onReceive(Context context, Intent intent) {
                wifiSwitch.update();
            }
        };
    }

    @Override
    protected void onResume() {
        super.onResume();

        IntentFilter f = new IntentFilter();
        f.addAction(WifiManager.WIFI_STATE_CHANGED_ACTION);
        f.addAction(WifiManager.SUPPLICANT_STATE_CHANGED_ACTION);
        f.addAction(WifiManager.NETWORK_STATE_CHANGED_ACTION);
        registerReceiver(receiver, f);
        alphaPrismLook.refresh(error -> alphaPrismSwitch.update());
    }

    @Override
    protected void onPause() {
        super.onPause();
        unregisterReceiver(receiver);
    }

    public boolean isWifiEnabled() {
        int state = wifiManager.getWifiState();
        return state == WifiManager.WIFI_STATE_ENABLING || state == WifiManager.WIFI_STATE_ENABLED;
    }

    public void setWifiEnabled(boolean enabled) {
        Logger.info("setWifiEnabled", "setting wifi to " + enabled);
        wifiManager.setWifiEnabled(enabled);
    }

    public void onSettingsButtonClicked() {
        Logger.info("onSettingsButtonClicked", "starting wifi settings activity");
        boolean wifiEnabled = isWifiEnabled();
        setWifiEnabled(true);
        startActivityForResult(new Intent("com.sony.scalar.app.wifisettings.WifiSettings"), wifiEnabled ? 1 : 0);
    }

    @Override
    protected void onActivityResult(int wifiEnabled, int result, Intent intent) {
        Logger.info("onActivityResult", "back from wifi settings activity");
        super.onActivityResult(wifiEnabled, result, intent);
        setWifiEnabled(wifiEnabled == 1);
    }
}
