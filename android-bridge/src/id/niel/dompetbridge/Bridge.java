package id.niel.dompetbridge;

import android.Manifest;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCallback;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothProfile;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;

import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Date;
import java.util.List;
import java.util.Locale;
import java.util.UUID;

/**
 * Antrean transaksi + pengirim BLE ke ESP (Nordic UART, karakteristik RX).
 * Antrean disimpan di SharedPreferences, jadi transaksi saat ESP jauh/mati
 * tetap terkirim begitu tersambung lagi (dicoba ulang tiap menit).
 */
public final class Bridge {
    private Bridge() {}

    static final String DEVICE_PREFIX = "Dompet-Ganci";
    static final UUID SERVICE = UUID.fromString("6E400001-B5A3-F393-E0A9-E50E24DCCA9E");
    static final UUID RX = UUID.fromString("6E400002-B5A3-F393-E0A9-E50E24DCCA9E");

    private static final long RETRY_MS = 60_000;
    private static final long TIMEOUT_MS = 25_000;
    private static final long DEDUP_MS = 3L * 24 * 3600_000;

    private static final Handler H = new Handler(Looper.getMainLooper());
    private static boolean busy;
    private static BluetoothGatt gatt;
    private static String inFlight;
    private static boolean discovering; // onMtuChanged bisa datang 2x bila link sudah ada (HID)
    private static Runnable onSent;
    private static boolean timeSent;    // TIME| sudah dikirim di koneksi ini
    private static boolean timeWanted;  // minta sambung walau antrean kosong (sinkron jam)
    private static final long TIME_SYNC_MS = 60 * 60_000; // dipanggil sekali setelah antrean kosong (tombol tes)

    static SharedPreferences prefs(Context c) {
        return c.getApplicationContext().getSharedPreferences("bridge", Context.MODE_PRIVATE);
    }

    // ---------------- log & antrean ----------------

    static synchronized void log(Context c, String msg) {
        String t = new SimpleDateFormat("dd/MM HH:mm:ss", Locale.ROOT).format(new Date());
        List<String> lines = list(prefs(c).getString("log", ""));
        lines.add(t + "  " + msg);
        while (lines.size() > 40) lines.remove(0);
        prefs(c).edit().putString("log", join(lines)).apply();
    }

    static String logText(Context c) {
        List<String> l = list(prefs(c).getString("log", ""));
        StringBuilder sb = new StringBuilder();
        for (int i = l.size() - 1; i >= 0; i--) sb.append(l.get(i)).append('\n');
        return sb.toString();
    }

    static synchronized List<String> queue(Context c) {
        return list(prefs(c).getString("queue", ""));
    }

    private static synchronized void saveQueue(Context c, List<String> q) {
        prefs(c).edit().putString("queue", join(q)).apply();
    }

    static synchronized void enqueue(Context c, String line) {
        List<String> q = queue(c);
        q.add(line);
        saveQueue(c, q);
        kick(c);
    }

    /** true kalau kunci ini belum pernah terlihat dalam 3 hari terakhir. */
    static synchronized boolean firstTime(Context c, String key) {
        long now = System.currentTimeMillis();
        List<String> keep = new ArrayList<>();
        boolean seen = false;
        for (String e : list(prefs(c).getString("seen", ""))) {
            int sep = e.indexOf(' ');
            if (sep < 0) continue;
            long t = Long.parseLong(e.substring(0, sep));
            if (now - t > DEDUP_MS) continue;
            if (e.substring(sep + 1).equals(Integer.toHexString(key.hashCode()))) seen = true;
            keep.add(e);
        }
        if (!seen) keep.add(now + " " + Integer.toHexString(key.hashCode()));
        prefs(c).edit().putString("seen", join(keep)).apply();
        return !seen;
    }

    static void sendNow(Context c, String line, Runnable done) {
        onSent = done;
        enqueue(c, line);
    }

    // ---------------- BLE ----------------

    static boolean hasBtPermission(Context c) {
        return c.checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED;
    }

    static BluetoothDevice findDevice(Context c) {
        BluetoothManager bm = (BluetoothManager) c.getSystemService(Context.BLUETOOTH_SERVICE);
        BluetoothAdapter ad = bm == null ? null : bm.getAdapter();
        if (ad == null || !ad.isEnabled()) return null;
        // MAC tersimpan dipakai hanya selama ESP itu masih ter-pair: ESP rakitan baru (MAC lain)
        // langsung ditemukan lagi dari namanya tanpa perlu hapus data aplikasi.
        String mac = prefs(c).getString("mac", null);
        BluetoothDevice byName = null;
        for (BluetoothDevice d : ad.getBondedDevices()) {
            if (d.getAddress().equals(mac)) return d;
            String n = d.getName();
            if (byName == null && n != null && n.startsWith(DEVICE_PREFIX)) byName = d;
        }
        if (byName != null) prefs(c).edit().putString("mac", byName.getAddress()).apply();
        return byName;
    }

    static void kick(Context ctx) {
        final Context c = ctx.getApplicationContext();
        H.post(() -> start(c));
    }

    /** Sinkron jam ESP tanpa transaksi: ESP butuh jam untuk ganti hari/bulan sendiri. */
    static void syncTime(Context ctx) {
        final Context c = ctx.getApplicationContext();
        H.post(() -> {
            timeWanted = true;
            start(c);
        });
    }

    /** Jadwalkan sinkron jam tiap jam selama proses listener hidup. */
    static void scheduleTimeSync(Context ctx) {
        final Context c = ctx.getApplicationContext();
        H.removeCallbacksAndMessages(TIME_TOKEN);
        H.postAtTime(new Runnable() {
            @Override
            public void run() {
                syncTime(c);
                H.postAtTime(this, TIME_TOKEN, android.os.SystemClock.uptimeMillis() + TIME_SYNC_MS);
            }
        }, TIME_TOKEN, android.os.SystemClock.uptimeMillis() + 5_000);
    }

    private static final Object TIME_TOKEN = new Object();

    private static void start(Context c) {
        if (busy || (queue(c).isEmpty() && !timeWanted)) return;
        if (!hasBtPermission(c)) {
            log(c, "Belum ada izin Bluetooth");
            return;
        }
        BluetoothDevice dev = findDevice(c);
        if (dev == null) {
            log(c, "ESP belum ter-pair / Bluetooth mati; coba lagi 1 menit");
            retryLater(c);
            return;
        }
        busy = true;
        discovering = false;
        timeSent = false;
        H.postDelayed(timeout, TIMEOUT_MS);
        timeoutCtx = c;
        gatt = dev.connectGatt(c, false, callback(c), BluetoothDevice.TRANSPORT_LE);
    }

    private static Context timeoutCtx;
    private static final Runnable timeout = () -> {
        if (timeoutCtx != null) log(timeoutCtx, "ESP tidak menjawab; antrean disimpan");
        finish(timeoutCtx, true);
    };

    private static void retryLater(Context c) {
        H.removeCallbacksAndMessages(RETRY_TOKEN);
        H.postAtTime(() -> start(c), RETRY_TOKEN, android.os.SystemClock.uptimeMillis() + RETRY_MS);
    }

    private static final Object RETRY_TOKEN = new Object();

    private static void finish(Context c, boolean retry) {
        H.removeCallbacks(timeout);
        if (gatt != null) {
            try {
                gatt.disconnect();
                gatt.close();
            } catch (SecurityException ignored) {
            }
        }
        gatt = null;
        inFlight = null;
        busy = false;
        if (c == null) return;
        // Sinkron jam yang gagal tidak dicoba tiap menit (hemat baterai): tunggu jadwal berikutnya
        if (retry && queue(c).isEmpty()) timeWanted = false;
        if (!queue(c).isEmpty() || timeWanted) {
            if (retry) retryLater(c);
            else H.post(() -> start(c));
        } else if (onSent != null) {
            Runnable r = onSent;
            onSent = null;
            r.run();
        }
    }

    private static BluetoothGattCallback callback(final Context c) {
        return new BluetoothGattCallback() {
            @Override
            public void onConnectionStateChange(BluetoothGatt g, int status, int newState) {
                H.post(() -> {
                    if (newState == BluetoothProfile.STATE_CONNECTED) {
                        try {
                            g.requestMtu(185); // merchant panjang > 20 byte
                        } catch (SecurityException e) {
                            finish(c, true);
                        }
                    } else if (newState == BluetoothProfile.STATE_DISCONNECTED && busy) {
                        log(c, "Terputus dari ESP (status " + status + ")");
                        finish(c, true);
                    }
                });
            }

            @Override
            public void onMtuChanged(BluetoothGatt g, int mtu, int status) {
                H.post(() -> {
                    if (discovering) return;
                    discovering = true;
                    // Cache GATT HP bisa basi kalau firmware ESP di-flash ulang setelah pairing
                    // (ESP tidak mengirim Service Changed) -> handle RX lama = status 3.
                    try {
                        g.getClass().getMethod("refresh").invoke(g);
                    } catch (Exception ignored) {
                    }
                    H.postDelayed(() -> {
                        try {
                            g.discoverServices();
                        } catch (SecurityException e) {
                            finish(c, true);
                        }
                    }, 600);
                });
            }

            @Override
            public void onServicesDiscovered(BluetoothGatt g, int status) {
                H.post(() -> {
                    if (inFlight == null) writeNext(c, g);
                });
            }

            @Override
            public void onCharacteristicWrite(BluetoothGatt g, BluetoothGattCharacteristic ch, int status) {
                H.post(() -> {
                    if (status == BluetoothGatt.GATT_SUCCESS && inFlight != null) {
                        if (inFlight.startsWith("TIME|")) {
                            timeSent = true;
                            timeWanted = false;
                            prefs(c).edit().putLong("lastTime", System.currentTimeMillis()).apply();
                            inFlight = null;
                            writeNext(c, g);
                            return;
                        }
                        List<String> q = queue(c);
                        q.remove(inFlight);
                        saveQueue(c, q);
                        log(c, "Terkirim ke ESP: " + inFlight);
                        inFlight = null;
                        writeNext(c, g);
                    } else {
                        log(c, "Gagal tulis (status " + status + ")");
                        finish(c, true);
                    }
                });
            }
        };
    }

    @SuppressWarnings("deprecation")
    private static void writeNext(Context c, BluetoothGatt g) {
        List<String> q = queue(c);
        if (timeSent && q.isEmpty()) {
            finish(c, false);
            return;
        }
        BluetoothGattService s = g.getService(SERVICE);
        BluetoothGattCharacteristic ch = s == null ? null : s.getCharacteristic(RX);
        if (ch == null) {
            StringBuilder sb = new StringBuilder();
            for (BluetoothGattService sv : g.getServices()) {
                sb.append(' ').append(sv.getUuid().toString(), 4, 8);
            }
            log(c, "Service Dompet tidak ditemukan di ESP; ada:" + sb);
            finish(c, true);
            return;
        }
        // Jam selalu dikirim duluan: ESP perlu jam sebelum memproses transaksi
        inFlight = timeSent ? q.get(0) : "TIME|" + (System.currentTimeMillis() / 1000);
        byte[] v = inFlight.getBytes(StandardCharsets.UTF_8);
        try {
            boolean ok;
            if (Build.VERSION.SDK_INT >= 33) {
                ok = g.writeCharacteristic(ch, v, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT)
                        == BluetoothGatt.GATT_SUCCESS;
            } else {
                ch.setWriteType(BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT);
                ch.setValue(v);
                ok = g.writeCharacteristic(ch);
            }
            if (!ok) {
                log(c, "writeCharacteristic ditolak");
                finish(c, true);
            }
        } catch (SecurityException e) {
            finish(c, true);
        }
    }

    // ---------------- util ----------------

    private static List<String> list(String s) {
        List<String> l = new ArrayList<>();
        if (s != null && !s.isEmpty()) l.addAll(Arrays.asList(s.split("\n")));
        return l;
    }

    private static String join(List<String> l) {
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < l.size(); i++) {
            if (i > 0) sb.append('\n');
            sb.append(l.get(i));
        }
        return sb.toString();
    }
}
