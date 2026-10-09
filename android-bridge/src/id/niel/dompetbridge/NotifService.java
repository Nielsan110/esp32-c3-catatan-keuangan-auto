package id.niel.dompetbridge;

import android.app.Notification;
import android.bluetooth.BluetoothDevice;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.Bundle;
import android.service.notification.NotificationListenerService;
import android.service.notification.StatusBarNotification;

public class NotifService extends NotificationListenerService {

    // HP otomatis menyambung ulang ke ESP (bond HID) setelah ESP reboot -> saat itu jam ESP
    // hilang, jadi langsung kirim jam.
    private final BroadcastReceiver acl = new BroadcastReceiver() {
        @Override
        public void onReceive(Context c, Intent i) {
            BluetoothDevice d = i.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE, BluetoothDevice.class);
            try {
                // Koneksi GATT kita sendiri juga memicu ACL_CONNECTED: batasi 1x / menit
                long last = Bridge.prefs(c).getLong("lastTime", 0);
                if (System.currentTimeMillis() - last < 60_000) return;
                if (d != null && d.getName() != null && d.getName().startsWith(Bridge.DEVICE_PREFIX)) {
                    Bridge.log(c, "ESP tersambung -> sinkron jam");
                    Bridge.syncTime(c);
                }
            } catch (SecurityException ignored) {
            }
        }
    };
    private boolean aclRegistered;

    @Override
    public void onListenerConnected() {
        Bridge.log(this, "Listener notifikasi aktif");
        if (!aclRegistered) {
            registerReceiver(acl, new IntentFilter(BluetoothDevice.ACTION_ACL_CONNECTED));
            aclRegistered = true;
        }
        Bridge.scheduleTimeSync(this);
        Bridge.kick(this);
    }

    @Override
    public void onListenerDisconnected() {
        if (aclRegistered) {
            unregisterReceiver(acl);
            aclRegistered = false;
        }
    }

    @Override
    public void onNotificationPosted(StatusBarNotification sbn) {
        String pkg = sbn.getPackageName();
        if (!Parser.APPS.containsKey(pkg)) return;
        Notification n = sbn.getNotification();
        if ((n.flags & Notification.FLAG_GROUP_SUMMARY) != 0) return;

        Bundle ex = n.extras;
        String title = str(ex.getCharSequence(Notification.EXTRA_TITLE));
        String text = str(ex.getCharSequence(Notification.EXTRA_BIG_TEXT));
        if (text.isEmpty()) text = str(ex.getCharSequence(Notification.EXTRA_TEXT));

        // n.when = waktu kejadian; tetap sama saat notifikasi lama di-post ulang (OVO
        // menampilkan ulang "Pembayaran ... Grab" 30 menit kemudian). Yang sudah basi diabaikan.
        long when = n.when > 0 ? n.when : sbn.getPostTime();
        if (System.currentTimeMillis() - when > 30 * 60_000L) return;

        String line = Parser.parse(pkg, title, text, when);
        if (line == null) return;
        // Notifikasi yang sama sering di-post ulang (update); cegah dobel catat
        if (!Bridge.firstTime(this, pkg + "|" + when + "|" + text)) return;
        Bridge.log(this, "Tangkap: " + line);
        Bridge.enqueue(this, line);
    }

    private static String str(CharSequence cs) {
        return cs == null ? "" : cs.toString();
    }
}
