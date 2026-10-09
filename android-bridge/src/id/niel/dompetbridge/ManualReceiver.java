package id.niel.dompetbridge;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

/**
 * Input manual lewat adb, jalan walau layar terkunci (activity tidak):
 *   adb shell "am broadcast -n id.niel.dompetbridge/.ManualReceiver --es line 'OVO|10000|Google|Top Up|1767225600'"
 * Dilindungi izin DUMP (hanya shell/adb), jadi aplikasi lain tak bisa menyuntik transaksi.
 */
public class ManualReceiver extends BroadcastReceiver {
    @Override
    public void onReceive(Context c, Intent i) {
        String line = i.getStringExtra("line");
        if (line == null || line.isEmpty()) return;
        Bridge.log(c, "Manual: " + line);
        Bridge.enqueue(c, line);
    }
}
