package id.niel.dompetbridge;

import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Ubah notifikasi bank/e-wallet jadi baris "App|Nominal|Merchant|Kategori|Tanggal"
 * yang dipahami firmware esp32-c3-catatan-keuangan-auto (ble_service.cpp). Kategori dikosongkan:
 * ESP menebaknya dari nama merchant atau menanyakannya lewat popup.
 */
public final class Parser {
    private Parser() {}

    /** Paket yang dipantau -> nama aplikasi di ESP. Grab sengaja tidak ada:
     *  notif "Rp... ditahan" hanya dana tahanan, potongan aslinya datang dari OVO. */
    static final Map<String, String> APPS = new HashMap<>();
    static {
        APPS.put("ovo.id", "OVO");
        APPS.put("id.co.bri.brimo", "BRImo");
        APPS.put("id.dana", "DANA");
        APPS.put("com.gojek.app", "GoPay");
        APPS.put("com.gojek.gopay", "GoPay");
        APPS.put("com.shopeepay.id", "ShopeePay");
        APPS.put("com.shopee.id", "ShopeePay");
    }

    private static final Pattern PROMO = Pattern.compile(
            "promo|diskon|cashback|voucher|hadiah|undian|gratis|hemat|s\\.d\\.|s/d|kuota|poin|point|penawaran|spesial");
    private static final Pattern INCOMING = Pattern.compile(
            "diterima|menerima|masuk|kredit|refund|pengembalian|dikembalikan");
    private static final Pattern WALLET_TOPUP = Pattern.compile("top ?up");
    private static final Pattern OUTGOING = Pattern.compile(
            "pembayaran|bayar|transfer|berhasil|debit|debet|transaksi|pembelian|qris|tarik|top ?up");
    private static final Pattern TOPUP_TARGET = Pattern.compile(
            "top ?up (?:saldo )?(?!berhasil|gagal|sukses)([A-Za-z]+)", Pattern.CASE_INSENSITIVE);
    private static final Pattern AMOUNT = Pattern.compile(
            "(?:rp|idr)\\.?\\s*([0-9][0-9.,]*)", Pattern.CASE_INSENSITIVE);
    private static final Pattern OVO_MERCHANT = Pattern.compile(
            "di merchant (.+?) sebesar", Pattern.CASE_INSENSITIVE);
    // Format BRImo: "04/10/2026 15:18:22 - Transaksi <uraian> sebesar Rp20.000,00 BERHASIL"
    private static final Pattern BRIMO_DESC = Pattern.compile(
            "\\d{2}:\\d{2}(?::\\d{2})?\\s*-\\s*transaksi\\s+(.+?)\\s+sebesar", Pattern.CASE_INSENSITIVE);
    // Bank tujuan ditulis pendek ("Transfer Mandiri"): merchant dibatasi 23 karakter, dan
    // ESP mengenali transfer ke rekening sendiri dari nama banknya.
    private static final Pattern BANK = Pattern.compile(
            "\\b(mandiri|bca|bni|bsi|btn|cimb|permata|danamon|seabank|jago|jenius|blu|maybank|ocbc|mega)\\b",
            Pattern.CASE_INSENSITIVE);
    private static final Pattern GENERIC_MERCHANT = Pattern.compile(
            "(?:\\bke|\\bdi|merchant)\\s+([A-Za-z0-9][A-Za-z0-9 &'.\\-]{1,30}?)\\s*(?:\\bsebesar|\\bsenilai|\\bberhasil|\\btelah|\\bsudah|\\bpada|\\btanggal|\\brp|\\bidr|,|\\.\\s|\\.$|$)",
            Pattern.CASE_INSENSITIVE);

    /** @return baris siap kirim, atau null kalau bukan transaksi keluar. */
    public static String parse(String pkg, String title, String text, long postTime) {
        String app = APPS.get(pkg);
        if (app == null) return null;
        String full = ((title == null ? "" : title) + " " + (text == null ? "" : text)).trim();
        String low = full.toLowerCase(Locale.ROOT);

        if (PROMO.matcher(low).find()) return null;
        if (INCOMING.matcher(low).find()) return null;
        // Top up yang tampil di dompet digital = uang masuk ke dompet itu.
        // Top up dari BRImo tetap lolos: ESP mencatatnya sebagai biaya admin.
        if (!app.equals("BRImo") && WALLET_TOPUP.matcher(low).find()) return null;
        if (!OUTGOING.matcher(low).find()) return null;

        long amount = parseAmount(full);
        if (amount < 100) return null;

        String merchant = null;
        Matcher m = TOPUP_TARGET.matcher(full);
        // "Top Up OVO" harus utuh: ESP mengenalinya dan hanya mencatat biaya admin
        if (m.find()) merchant = "Top Up " + m.group(1).toUpperCase(Locale.ROOT);
        if (merchant == null && (m = OVO_MERCHANT.matcher(full)).find()) merchant = m.group(1);
        if (merchant == null && app.equals("BRImo") && (m = BRIMO_DESC.matcher(full)).find()) {
            String desc = m.group(1);
            Matcher b = BANK.matcher(desc);
            if (b.find()) {
                String bank = b.group(1);
                merchant = "Transfer " + (bank.length() <= 3 ? bank.toUpperCase(Locale.ROOT)
                        : Character.toUpperCase(bank.charAt(0)) + bank.substring(1).toLowerCase(Locale.ROOT));
            } else {
                // Buang nomor rekening / HP (>= 5 digit), sisakan uraian
                merchant = desc.replaceAll("\\b\\d{5,}\\b", "").replaceAll("\\s+", " ").trim();
                if (merchant.isEmpty()) merchant = null;
            }
        }
        if (merchant == null) {
            m = GENERIC_MERCHANT.matcher(text == null ? full : text);
            if (m.find()) merchant = m.group(1);
        }
        merchant = clean(merchant == null ? app : merchant);

        // Kolom terakhir = epoch detik waktu notifikasi: ESP memasukkan transaksi yang
        // telat terkirim ke tanggal aslinya (firmware lama membacanya sebagai tanggal).
        long epoch = (postTime > 0 ? postTime : System.currentTimeMillis()) / 1000;
        return app + "|" + amount + "|" + merchant + "||" + epoch;
    }

    static long parseAmount(String s) {
        Matcher m = AMOUNT.matcher(s);
        if (!m.find()) return -1;
        String num = m.group(1).replaceAll("[.,]+$", "");
        // Buang desimal 2 digit di ujung: "25000.00" / "20.000,00"
        num = num.replaceAll("[.,]\\d{2}$", "");
        num = num.replaceAll("[.,]", "");
        if (num.isEmpty() || num.length() > 12) return -1;
        try {
            return Long.parseLong(num);
        } catch (NumberFormatException e) {
            return -1;
        }
    }

    private static String clean(String s) {
        s = s.replace('|', ' ').replaceAll("\\s+", " ").trim();
        // Nama merchant di ESP dibatasi char[24]
        return s.length() > 23 ? s.substring(0, 23).trim() : s;
    }
}
