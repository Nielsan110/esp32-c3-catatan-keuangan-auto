# Perakitan ESP32-C3 Catatan Keuangan Auto

Panduan merakit ulang alat pencatat pengeluaran ini dari nol: komponen, sambungan pin,
daya, firmware, aplikasi HP, dan tips membuat versi yang lebih ramping.
Semua pin di sini sama persis dengan firmware (`config.h`), jadi kalau kabelnya diikuti,
firmware bisa langsung di-flash tanpa diubah.

---

## 1. Komponen

| Komponen | Keterangan |
|---|---|
| ESP32-C3 SuperMini | 22,5 × 18 mm, USB-C, flash 4 MB. Prototipe memakai v1601 |
| OLED 1,3" I2C 128×64 (driver **SH1106**) | Alamat I2C 0x3C, 4 pin: GND VCC SCL SDA |
| 2 tombol tactile | Tombol kiri (L) dan kanan (R). Tombol tengah memakai tombol BOOT bawaan board |
| Baterai LiPo 1 sel (3,7 V) | Prototipe memakai 3500 mAh. Lihat bagian Daya, **jangan** dipasang langsung ke 5V |
| Modul charger TP4056 **dengan proteksi** (ada chip DW01 + 8205A) | Mengisi dan melindungi LiPo |
| Dioda Schottky SS14 / 1N5817 | Supaya USB tidak mendorong 5V ke baterai |
| Saklar geser kecil (opsional) | Untuk memutus baterai |

Kalau mau memakai OLED 0,96" (driver SSD1306), ubah `USE_SH1106` jadi `0` di `config.h`.
Pin dan semua kodenya tetap sama.

---

## 2. Sambungan pin

```
                ESP32-C3 SuperMini (tampak atas, USB-C di atas)
                ┌──────────[USB-C]──────────┐
         5V  ◄──┤ 5V                    GPIO5├──► SCL  OLED
        GND  ◄──┤ GND                   GPIO6├──► SDA  OLED
        3V3  ◄──┤ 3V3                   GPIO7│
                │ GPIO4                 GPIO8│  (LED bawaan, jangan dipakai)
                │ GPIO3 ├──► Tombol R   GPIO9│  (= tombol BOOT bawaan, dipakai firmware)
                │ GPIO2                GPIO10├──► Tombol L
                │ GPIO1                GPIO20│
                │ GPIO0                GPIO21│
                └───────────────────────────┘
```

| Dari | Ke | Catatan |
|---|---|---|
| OLED **VCC** | **3V3** | Jangan ke 5V |
| OLED **GND** | **GND** | |
| OLED **SCL** | **GPIO5** | |
| OLED **SDA** | **GPIO6** | |
| Tombol **L**, kaki 1 | **GPIO10** | Kaki 2 ke GND. Tidak perlu resistor (pull-up internal) |
| Tombol **R**, kaki 1 | **GPIO3** | Kaki 2 ke GND |
| Tombol **tengah** | sudah ada | Tombol BOOT bawaan board (GPIO9) |

Fungsi tombol: **L/R** pindah halaman dan memilih kategori. **BOOT** untuk aksi halaman
(gulir riwayat, pilih hari di kalender) dan menyimpan. **Tahan BOOT 0,7 detik**
untuk mencatat uang tunai.

**Pin yang sengaja dihindari:** GPIO2, GPIO8, GPIO9 adalah *strapping pin*. Kalau dipakai
untuk I2C atau tombol lain, board bisa gagal boot. Itu sebabnya I2C memakai GPIO5/6, bukan
default Arduino (8/9). GPIO9 hanya aman sebagai tombol BOOT bawaan.

**Pin yang masih bebas** untuk tambahan nanti: GPIO0, GPIO1, GPIO4, GPIO7, GPIO20, GPIO21.

---

## 3. Daya (PENTING)

**Jangan tiru prototipe pertama:** LiPo 3500 mAh disambung **langsung** ke pin 5V/GND
tanpa charger. Saat USB dicolok, tegangan 5V dari USB ikut masuk ke baterai yang maksimal
4,2V. Ini **mengisi berlebihan tanpa batas** dan berisiko membuat LiPo menggelembung atau
terbakar. Ini juga kemungkinan besar penyebab prototipe sempat reboot sendiri (reset `POWERON`)
saat dicolok ke laptop.

Rangkaian yang benar:

```
 LiPo + ──► TP4056 B+          TP4056 OUT+ ──► [saklar] ──►|── (SS14) ──► 5V  ESP32-C3
 LiPo − ──► TP4056 B−          TP4056 OUT− ─────────────────────────────► GND ESP32-C3

 Isi baterai lewat USB-C di modul TP4056. USB-C di ESP32 tetap bisa dipakai untuk flash:
 dioda mencegah 5V dari USB ESP mengalir balik ke baterai.
```

- Dioda menyebabkan turun tegangan sekitar 0,3V. LDO bawaan SuperMini masih bekerja sampai
  baterai sekitar 3,5V, jadi kapasitas yang terpakai tetap hampir penuh.
- Opsional, untuk menampilkan persen baterai: pembagi tegangan 2 × 100 kΩ dari OUT+ ke
  GPIO4, dengan titik tengah ke GPIO4 dan ujung lainnya ke GND. Fitur ini sudah dihapus
  dari firmware karena prototipe tidak punya pembagi tersebut. Kalau dipasang, kodenya
  perlu ditambahkan lagi.

**Konsumsi daya belum diukur.** Firmware belum memakai *light sleep*. Bluetooth tetap aktif
dan hanya layar yang dimatikan setelah 20 detik. Ukur arusnya dengan multimeter sebelum
memilih baterai kecil.

---

## 4. Tips versi yang lebih ramping

- **Jangan pakai pin header.** Solder kabel tipis (AWG 30, kabel wire-wrap, atau kabel
  enamel) langsung ke pad SuperMini. Ini menghemat sekitar 8 mm ketebalan.
  Catatan dari prototipe: layar sempat gelap berjam-jam karena header belum disolder, padahal
  board tetap hidup lewat USB. Kalau layar tidak menyala, cek dulu solderan sebelum
  mencurigai firmware.
- **Tumpuk:** OLED di atas, SuperMini di bawahnya (isolasi pakai kapton), lalu baterai pouch
  pipih paling bawah. OLED 1,3" sekitar 35 × 33 mm, sedangkan OLED 0,96" (SSD1306) sekitar
  27 × 27 mm.
- **Baterai pouch tipis** 1 sel, misalnya ukuran 402030 (~4 mm) atau 503035 (~5 mm).
  Kapasitasnya jauh di bawah 3500 mAh, jadi ukur dulu arusnya (lihat bagian 3).
- **Tombol samping** 3 × 6 mm atau tombol SMD tipis lebih ramping daripada tactile 6 × 6 mm.
  Tombol BOOT bawaan bisa diakses dari luar lewat lubang kecil di casing, atau ganti dengan
  tombol eksternal dari GPIO9 ke GND (paralel dengan tombol bawaan).
- **TP4056 versi mini** (sekitar 17 × 13 mm, Type-C) jauh lebih kecil daripada modul biasa.

---

## 5. Firmware

Lingkungan yang terbukti jalan (Windows 11):

- `arduino-cli`, core **esp32 3.3.12** (backend BLE: NimBLE), library **U8g2 2.36.19**
- FQBN: `esp32:esp32:esp32c3:CDCOnBoot=cdc`, partisi default

```bash
arduino-cli compile --fqbn esp32:esp32:esp32c3:CDCOnBoot=cdc --build-path build .
```

Flash pertama untuk board baru (bootloader + tabel partisi + aplikasi sekaligus):

```bash
esptool --chip esp32c3 --port COMx --after watchdog-reset write-flash 0x0 build/esp32-c3-catatan-keuangan-auto.ino.merged.bin
```

Untuk pembaruan berikutnya cukup aplikasinya saja (data di NVS tidak tersentuh):

```bash
esptool --chip esp32c3 --port COMx --after watchdog-reset write-flash 0x10000 build/esp32-c3-catatan-keuangan-auto.ino.bin
```

- `esptool` yang dipakai adalah versi 5.3.1 bawaan core
  (`AppData/Local/Arduino15/packages/esp32/tools/esptool_py/5.3.1`).
- Pakai `--after watchdog-reset`. Tanpa itu, chip berhenti di mode download dan terlihat
  mati (layar gelap, tidak ada Serial), dan harus dicabut-colok dulu.
- Port COM bisa berubah. Cocokkan lewat MAC (tercetak saat `esptool` tersambung).

---

## 6. Memindahkan data ke ESP baru

Semua data (budget, riwayat, kategori, langganan) ada di partisi NVS 0x9000,
ukurannya 0x5000.

```bash
# dari ESP lama
esptool --chip esp32c3 --port COMlama --after watchdog-reset read-flash 0x9000 0x5000 nvs.bin
# ke ESP baru (setelah firmware di-flash)
esptool --chip esp32c3 --port COMbaru --after watchdog-reset write-flash 0x9000 nvs.bin
```

Untuk melihat isi data tanpa membongkar flash, kirim `EXPORT_CSV` lewat Serial USB
(115200 baud). ESP mencetak seluruh riwayat, rekap harian, dan kategori.

---

## 7. HP (Dompet Bridge)

1. Pasang `android-bridge/DompetBridge.apk` (build ulang: `android-bridge/build.sh`).
2. Buka aplikasinya, lalu izinkan **baca notifikasi** dan **Bluetooth**.
3. *Pair* ESP baru di **Pengaturan → Bluetooth** (nama `Dompet-Ganci-ESP2`). Pairing ini
   penting: HP jadi otomatis menyambung ulang setiap ESP menyala, dan saat itulah jam ESP
   disinkronkan.
4. Hapus pairing ESP lama. Aplikasi otomatis beralih ke ESP baru berdasarkan nama, tanpa
   perlu menghapus data aplikasi.
5. Tekan **Tes koneksi**. Log aplikasi harus menunjukkan "Terkirim ke ESP: PING".
6. Atur Pengaturan → Aplikasi → Dompet Bridge → Baterai → **Tidak dibatasi**, supaya
   Samsung tidak mematikannya di latar belakang.

Kalau mengganti nama perangkat di `config.h` (`BLE_DEVICE_NAME`), awalannya harus tetap
`Dompet-Ganci`, karena aplikasi mencari ESP dari awalan nama itu.

---

## 8. Kalau ada masalah

| Gejala | Penyebab yang pernah terjadi |
|---|---|
| Layar gelap, board hidup | Header atau kabel belum tersolder. Cek dulu sebelum mencurigai OLED atau firmware |
| Setelah flash tidak ada apa-apa | Chip masih di mode download. Flash ulang dengan `--after watchdog-reset`, atau cabut-colok |
| HP tidak menemukan service Dompet | Service NUS harus dibuat **sebelum** `hid->startServices()` (sudah benar di kode) |
| Header jam menampilkan `--:--` | Jam belum disinkron. Buka Dompet Bridge atau tunggu sambungan ulang (maksimal 1 jam) |
| Reboot sendiri saat dicolok USB | LiPo langsung ke 5V (lihat bagian 3) |
