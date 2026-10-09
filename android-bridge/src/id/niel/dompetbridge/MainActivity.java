package id.niel.dompetbridge;

import android.Manifest;
import android.app.Activity;
import android.bluetooth.BluetoothDevice;
import android.content.ComponentName;
import android.content.Intent;
import android.graphics.Typeface;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

public class MainActivity extends Activity {
    private TextView status;
    private TextView log;
    private final Handler h = new Handler(Looper.getMainLooper());
    private final Runnable refresh = new Runnable() {
        @Override
        public void run() {
            update();
            h.postDelayed(this, 1500);
        }
    };

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        int pad = (int) (16 * getResources().getDisplayMetrics().density);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(pad, pad * 2, pad, pad);

        TextView title = new TextView(this);
        title.setText("Dompet Bridge → ESP2");
        title.setTextSize(22);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        root.addView(title);

        status = new TextView(this);
        status.setTextSize(15);
        status.setPadding(0, pad / 2, 0, pad / 2);
        root.addView(status);

        root.addView(button("1. Izinkan baca notifikasi", v ->
                startActivity(new Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS))));
        root.addView(button("2. Izinkan Bluetooth", v ->
                requestPermissions(new String[]{
                        Manifest.permission.BLUETOOTH_CONNECT,
                        Manifest.permission.BLUETOOTH_SCAN}, 1)));
        root.addView(button("Tes koneksi ke ESP (tidak dicatat)", v -> {
            Bridge.log(this, "Tes koneksi...");
            Bridge.sendNow(this, "PING", () -> Bridge.log(this, "Tes koneksi BERHASIL"));
        }));
        root.addView(button("Kirim ulang antrean", v -> Bridge.kick(this)));
        root.addView(button("Cek parser (contoh notif OVO)", v -> {
            String r = Parser.parse("ovo.id", "OVO",
                    "Pembayaran di Merchant Grab sebesar Rp 25000.", System.currentTimeMillis());
            Bridge.log(this, "Contoh OVO -> " + r);
        }));

        TextView lt = new TextView(this);
        lt.setText("Log:");
        lt.setTypeface(Typeface.DEFAULT_BOLD);
        lt.setPadding(0, pad, 0, 0);
        root.addView(lt);

        log = new TextView(this);
        log.setTypeface(Typeface.MONOSPACE);
        log.setTextSize(12);
        log.setTextIsSelectable(true);
        ScrollView sv = new ScrollView(this);
        sv.addView(log);
        root.addView(sv, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));

        setContentView(root);
        handleManual(getIntent());
    }

    @Override
    protected void onNewIntent(Intent i) {
        super.onNewIntent(i);
        handleManual(i);
    }

    /** Catat manual: adb shell am start -n id.niel.dompetbridge/.MainActivity --es line "OVO|25000|Grab||4" */
    private void handleManual(Intent i) {
        String line = i == null ? null : i.getStringExtra("line");
        if (line == null || line.split("\\|", -1).length < 2) return;
        i.removeExtra("line");
        Bridge.log(this, "Manual: " + line);
        Bridge.enqueue(this, line);
    }

    private Button button(String text, View.OnClickListener l) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setOnClickListener(l);
        return b;
    }

    @Override
    protected void onResume() {
        super.onResume();
        h.post(refresh);
    }

    @Override
    protected void onPause() {
        super.onPause();
        h.removeCallbacks(refresh);
    }

    private void update() {
        String listeners = Settings.Secure.getString(getContentResolver(), "enabled_notification_listeners");
        String me = new ComponentName(this, NotifService.class).flattenToString();
        boolean notif = listeners != null && listeners.contains(me);
        boolean bt = Bridge.hasBtPermission(this);
        String dev = "-";
        if (bt) {
            try {
                BluetoothDevice d = Bridge.findDevice(this);
                dev = d == null ? "belum ketemu" : d.getName() + " (" + d.getAddress() + ")";
            } catch (SecurityException ignored) {
            }
        }
        status.setText("Akses notifikasi: " + (notif ? "✅" : "❌")
                + "\nIzin Bluetooth: " + (bt ? "✅" : "❌")
                + "\nESP: " + dev
                + "\nAntrean belum terkirim: " + Bridge.queue(this).size());
        log.setText(Bridge.logText(this));
    }
}
