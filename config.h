#pragma once
// =====================================================================
//  Catatan Keuangan Auto -- ESP32-C3 SuperMini + OLED 1,3" I2C 128x64
//  Budget Awal: Rp 2.000.000 (Di luar langganan aplikasi)
//  Komunikasi: Bluetooth Low Energy (BLE 5.0) + Mode Hemat Baterai
// =====================================================================

// ---------- Layar OLED (I2C) ----------
#define PIN_SDA        6
#define PIN_SCL        5
#define USE_SH1106     1       // 1 = SH1106 (OLED 1,3"), 0 = SSD1306 (0,96")

// ---------- Tombol Fisik (ke GND, pull-up internal) ----------
#define PIN_BTN_L      10      // Tombol Kiri (L)
#define PIN_BTN_R      3       // Tombol Kanan (R)
#define PIN_BTN_BOOT   9       // Tombol BOOT (aksi halaman / tahan = catat tunai)

// Tidak ada pemantau baterai: LiPo tersambung langsung ke 5V tanpa pembagi tegangan ke ADC
// (GPIO4 terukur ~0,5 V mengambang), jadi persen baterai tidak bisa dibaca.

// ---------- Konfigurasi Bluetooth Low Energy (BLE - Nordic UART Standard) ----------
#define BLE_DEVICE_NAME "Dompet-Ganci-ESP2"

#define BLE_SERVICE_UUID        "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define BLE_CHAR_RX_UUID        "6E400002-B5A3-F393-E0A9-E50E24DCCA9E" // Phone -> ESP32 (Write)
#define BLE_CHAR_TX_UUID        "6E400003-B5A3-F393-E0A9-E50E24DCCA9E" // ESP32 -> Phone (Notify)

// ---------- Manajemen Daya (Auto-Sleep Baterai) ----------
#define SLEEP_TIMEOUT_MS        20000   // 20 detik tanpa aktivitas -> layar OLED tidur

// ---------- Nilai Default Keuangan ----------
#define DEFAULT_MONTHLY_BUDGET  2000000 // Rp 2.000.000 (budget bulanan; langganan dicatat terpisah)
