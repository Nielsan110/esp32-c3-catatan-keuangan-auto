# ESP32-C3 Catatan Keuangan Auto

Dibuat Oktober 2026, dirapikan dan diunggah Desember 2026.

Gantungan kunci ESP32-C3 + OLED 1,3" yang **mencatat pengeluaran sendiri**. HP membaca
notifikasi pembayaran dari e-wallet/bank, mengambil nominal + nama merchant, lalu
mengirimnya ke alat lewat Bluetooth LE. Alat menyimpannya di memori internal (NVS) dan
menampilkan sisa jatah harian, rekap bulanan, dan total per kategori. Tidak perlu buka HP
untuk mengetik.

![Demo: transaksi masuk otomatis lalu pilih kategori](assets/demo.gif)

*Simulasi dari [`simulator_esp2.html`](simulator_esp2.html): notifikasi e-wallet masuk →
tercatat otomatis → untuk merchant yang belum dikenali, pilih kategori (L/R) lalu simpan (BOOT)
→ geser ke halaman lain. Buka filenya di browser untuk mencoba semua tombolnya.*

Empat halaman, popup kategori, dan catat uang tunai (piksel sama dengan OLED, datanya contoh):

![Empat halaman UI, popup kategori, dan catat uang tunai](assets/ui-preview.png)

> Data keuangan ada sepenuhnya di alat ini dan di HP; tidak ada server/cloud.
> Stasiun meja terpisah (`esp1-dompet-meja`, proyek lain) bisa menyalin data ke
> Excel saat alat didekatkan ke laptop.

## Cara kerja singkat

```
Notifikasi bayar (OVO/BRImo/DANA/GoPay/ShopeePay)
        │  app "Dompet Bridge" baca & parse
        ▼
  nominal + merchant  ──BLE (Nordic UART)──►  Catatan Keuangan
                                                 ├─ simpan ke NVS
                                                 ├─ tebak/ tanya kategori
                                                 └─ tampilkan sisa jatah & rekap
```

- HP hanya mengirim transaksi **keluar**. Promo, uang masuk, dan top-up ke dompet sendiri
  diabaikan otomatis.
- Kalau alat sedang mati/jauh, transaksi **diantre di HP** dan terkirim begitu tersambung
  lagi (dicoba ulang tiap menit, antre maks. beberapa hari).
- HP juga **menyinkronkan jam** alat setiap tersambung, supaya alat bisa ganti hari/bulan
  sendiri.

---

## A. Setting ke HP (aplikasi Dompet Bridge)

Aplikasi Android kecil di `android-bridge/` yang membaca notifikasi pembayaran dan
meneruskannya ke alat. Mendukung **OVO, BRImo, DANA, GoPay, ShopeePay** (daftar paket ada di
`android-bridge/src/.../Parser.java`). Minimal Android 12 (SDK 31).

1. **Pasang APK.** Build sendiri dengan `android-bridge/build.sh` (butuh Android SDK + JDK 17;
   sesuaikan path `SDK`/`JDK` di skrip), lalu pasang `DompetBridge.apk` yang dihasilkan.
   APK sengaja tidak di-commit. Build lokal atau ambil dari GitHub Release bila tersedia.
2. **Pair alat di Bluetooth HP.** Setelan → Bluetooth → sambungkan **`Dompet-Ganci-ESP2`**.
   Pairing ini penting: HP otomatis menyambung ulang tiap alat menyala, dan di saat itulah
   jam alat ikut disinkronkan.
3. **Buka Dompet Bridge, beri izin:**
   - **Akses notifikasi** (Notification access), supaya bisa membaca notifikasi pembayaran.
   - **Bluetooth** (Connect & Scan).
4. **Tes koneksi.** Tekan tombol tes di aplikasi; log harus menampilkan
   `Terkirim ke ESP: PING` (atau `... sinkron jam`).
5. **Matikan optimasi baterai** untuk Dompet Bridge: Setelan → Aplikasi → Dompet Bridge →
   Baterai → **Tidak dibatasi**. Tanpa ini HP (mis. Samsung) bisa mematikan listener di
   latar belakang dan notifikasi terlewat.

**Ganti ke alat baru?** Tidak perlu hapus data aplikasi, cukup pair alat baru dan hapus
pairing alat lama. Aplikasi mencari alat dari **awalan nama** `Dompet-Ganci`, jadi kalau
mengubah `BLE_DEVICE_NAME` di `config.h`, awalannya harus tetap `Dompet-Ganci`.

> Catatan: parsing notifikasi bergantung pada format teks tiap aplikasi. Kalau ada e-wallet
> yang formatnya berubah atau belum didukung, sesuaikan pola regex di `Parser.java`.

---

## B. Tutorial pakai alat

### Tombol

| Tombol | Fungsi |
|---|---|
| **L / R** | Pindah antar halaman · pilih kategori saat popup muncul |
| **BOOT** (ketuk) | Aksi halaman (gulir riwayat, pilih hari di kalender) · konfirmasi pilihan |
| **BOOT** (tahan ~0,7 dtk) | **Catat uang tunai** manual |

Layar tidur setelah 20 detik tanpa aktivitas (Bluetooth tetap aktif); tekan tombol apa saja
untuk membangunkan.

### Empat halaman (geser dengan L/R)

1. **HARI INI**: sisa jatah yang boleh dipakai hari ini (budget bulanan dibagi rata, plus
   sisa hari-hari sebelumnya), total terpakai, dan status hemat/boros.
2. **BULAN INI**: kalender *heatmap* pengeluaran harian + proyeksi total akhir bulan
   terhadap target.
3. **KATEGORI**: total pengeluaran per kategori bulan ini (batang relatif).
4. **RIWAYAT**: daftar transaksi terbaru; **BOOT** untuk menggulir ke bawah.

### Memilih kategori

Kalau sebuah transaksi masuk tanpa kategori, alat menampilkan **popup**
(`-Rp <nominal>` + nama merchant). Pilih kategori dengan **L/R**, konfirmasi dengan **BOOT**.
Merchant yang dikenali dari kata kunci (mis. "kopi", "SPBU", "apotek") langsung tercatat tanpa
bertanya; daftarnya ada di `ble_service.cpp`. Kalau dibiarkan 12 detik, pilihan yang tampil
tersimpan sendiri.

### Mencatat uang tunai

Pengeluaran tunai tidak terdeteksi notifikasi. **Tahan BOOT ~0,7 detik** → muncul layar
*CATAT UANG TUNAI* → atur nominal dan kategori dengan tombol → simpan dengan BOOT.

Budget bawaan **Rp2.000.000/bulan** (langganan dicatat terpisah). Ubah `DEFAULT_MONTHLY_BUDGET`
di [`config.h`](config.h).

---

## Rakit & firmware

Panduan lengkap komponen, sambungan pin, daya (LiPo + TP4056), dan cara flash ada di
**[PERAKITAN.md](PERAKITAN.md)**. Ringkas:

- ESP32-C3 SuperMini + OLED SH1106 128×64 (I²C GPIO5/6), 2 tombol (GPIO10/GPIO3) + BOOT.
- `arduino-cli`, core esp32 3.3.12 (NimBLE), library U8g2.
  ```bash
  arduino-cli compile --fqbn esp32:esp32:esp32c3:CDCOnBoot=cdc --build-path build .
  ```
- Melihat isi data tanpa bongkar flash: kirim `EXPORT_CSV` lewat Serial USB (115200 baud).

## Struktur

| Berkas | Isi |
|---|---|
| `esp32-c3-catatan-keuangan-auto.ino` | Loop utama, tombol, manajemen daya |
| `ble_service.*` | BLE Nordic UART: terima transaksi + protokol sync stasiun meja |
| `storage.*` | Penyimpanan NVS (budget, riwayat, kategori, langganan) |
| `ui_pages.*` | Empat halaman OLED + popup kategori + catat tunai |
| `display_oled.*` | Driver layar (U8g2, SH1106/SSD1306) |
| `config.h` | Pin, UUID BLE, budget default |
| `android-bridge/` | Aplikasi Android "Dompet Bridge" (listener notifikasi → BLE) |
| `PERAKITAN.md` | Panduan rakit ulang dari nol |
| `scan_ble.ps1` | Cek cepat dari Windows: apakah alat memancarkan Bluetooth |
| `simulator_esp2.html` | Simulator di browser: semua halaman, popup, dan tombol |

Semua angka di gambar, GIF, dan simulator adalah data contoh. Dump NVS dan CSV transaksi
jangan pernah di-commit; [`.gitignore`](.gitignore) sudah memblokirnya.
