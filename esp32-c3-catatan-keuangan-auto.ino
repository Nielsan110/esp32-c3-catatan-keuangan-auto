// =====================================================================
//  Catatan Keuangan Auto -- ESP32-C3 SuperMini + OLED 1,3" I2C 128x64
//  Pencatat pengeluaran: transaksi dari HP (Dompet Bridge, BLE) + uang tunai (tahan BOOT)
//  4 halaman: Hari ini / Bulan ini / Kategori / Riwayat (L/R geser, BOOT aksi)
// =====================================================================

#include <Arduino.h>
#include "config.h"
#include <nvs.h>
#include "storage.h"
#include "display_oled.h"
#include "ble_service.h"

static unsigned long lastActivityTime = 0;

void wakeFromSleep() {
  lastActivityTime = millis();
  if (UI.isSleeping) {
    UI.wake();
  }
}

// Tombol fisik dengan debounce. Versi lama membandingkan "sedang ditekan" dengan HIGH,
// sehingga pemicu aktif tiap loop (20 ms) selama tombol ditahan -> halaman melompat-lompat.
struct Button {
  uint8_t pin;
  bool raw;                 // Bacaan terakhir (true = ditekan)
  bool stable;              // Status setelah debounce
  unsigned long changedAt;  // Kapan bacaan mentah terakhir berubah
  unsigned long firedAt;    // Kapan terakhir memicu aksi
  unsigned long downAt;     // Kapan mulai ditekan (untuk tekan-tahan)
  bool longFired;

  static const unsigned long DEBOUNCE_MS = 30;  // Harus stabil selama ini
  static const unsigned long LOCKOUT_MS = 180;  // Jeda minimum antar-aksi
  static const unsigned long LONG_MS = 700;     // Tekan-tahan

  enum { NONE = 0, SHORT = 1, LONG = 2 };

  // withLong=false: SHORT sekali saat tombol turun.
  // withLong=true : SHORT saat dilepas (< 700 ms), LONG saat sudah ditahan 700 ms.
  int poll(bool withLong) {
    unsigned long now = millis();
    bool r = digitalRead(pin) == LOW;
    if (r != raw) {
      raw = r;
      changedAt = now;
    }
    if (now - changedAt >= DEBOUNCE_MS && raw != stable) {
      stable = raw;
      if (stable) {
        downAt = now;
        longFired = false;
        if (!withLong && now - firedAt >= LOCKOUT_MS) {
          firedAt = now;
          return SHORT;
        }
      } else if (withLong && !longFired && now - firedAt >= LOCKOUT_MS) {
        firedAt = now;
        return SHORT;
      }
    }
    if (withLong && stable && !longFired && now - downAt >= LONG_MS) {
      longFired = true;
      firedAt = now;
      return LONG;
    }
    return NONE;
  }
};

static Button btnL = {PIN_BTN_L, false, false, 0, 0, 0, false};
static Button btnR = {PIN_BTN_R, false, false, 0, 0, 0, false};
static Button btnBoot = {PIN_BTN_BOOT, false, false, 0, 0, 0, false};

// Alasan reset: bedakan listrik putus (POWERON), tegangan drop (BROWNOUT) dan crash (PANIC/WDT).
// Ikut dicetak di laporan MEM tiap menit, karena baris saat boot sering terlewat (USB CDC daftar ulang).
static const char* const REASONS[] = {"UNKNOWN", "POWERON", "EXT", "SW", "PANIC", "INT_WDT",
                                      "TASK_WDT", "WDT", "DEEPSLEEP", "BROWNOUT", "SDIO"};
static const char* resetReason = "?";

void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println("=== BOOTING CATATAN KEUANGAN ===");
  int rr = (int)esp_reset_reason();
  resetReason = rr < 11 ? REASONS[rr] : "?";
  Serial.printf("Reset: %s (%d)\n", resetReason, rr);

  // Pin tombol dengan internal pull-up (Active LOW ke GND)
  pinMode(PIN_BTN_L, INPUT_PULLUP);
  pinMode(PIN_BTN_R, INPUT_PULLUP);
  pinMode(PIN_BTN_BOOT, INPUT_PULLUP);

  Storage.begin(); // NVS: data keuangan, langganan
  UI.begin();      // OLED SH1106
  BLE.begin();     // Dompet Bridge (Nordic UART) + HID untuk sambung-ulang otomatis

  lastActivityTime = millis();
  Serial.println("=== SETUP SELESAI, SYSTEM SIAP ===");
}

void handleInputs() {
  bool trigL    = btnL.poll(false) == Button::SHORT;
  bool trigR    = btnR.poll(false) == Button::SHORT;
  int boot      = btnBoot.poll(true);
  bool trigBoot = boot == Button::SHORT;
  bool longBoot = boot == Button::LONG;

  // Bangunkan dari mode tidur jika ada tombol disentuh
  if (trigL || trigR || trigBoot || longBoot) {
    bool wasSleeping = UI.isSleeping;
    wakeFromSleep();
    if (wasSleeping) {
      return; // Sentuhan pertama hanya menyalakan layar
    }
  }

  // Catat tunai: L/R nominal, BOOT lanjut pilih kategori, tahan BOOT batal
  if (UI.cash.active) {
    if (trigL) UI.cashAdjust(-1);
    if (trigR) UI.cashAdjust(1);
    if (trigBoot) UI.cashConfirm();
    if (longBoot) UI.cashCancel();
    return;
  }

  // Popup transaksi: L/R pilih kategori, BOOT simpan
  if (UI.notif.active) {
    if (trigL) UI.handleNotificationInput(-1, false);
    if (trigR) UI.handleNotificationInput(1, false);
    if (trigBoot) UI.handleNotificationInput(0, true);
    return;
  }

  // Halaman: L/R geser, BOOT = gulir riwayat (di halaman lain: halaman berikutnya)
  if (trigL) UI.nextPage(-1);
  if (trigR) UI.nextPage(1);
  if (trigBoot) UI.action();
  if (longBoot) UI.startCash();
}

// Laporan memori ke serial (heap asli setelah stack BLE jalan + pemakaian NVS)
static void logMemory() {
  nvs_stats_t st;
  nvs_get_stats(NULL, &st);
  Serial.printf("MEM heap bebas %u B (terendah %u) dari %u B | NVS %u/%u entri | app %u B | reset %s, nyala %lu mnt\n",
                ESP.getFreeHeap(), ESP.getMinFreeHeap(), ESP.getHeapSize(),
                (unsigned)st.used_entries, (unsigned)st.total_entries, ESP.getSketchSize(),
                resetReason, millis() / 60000UL);
}

void loop() {
  // Layani koneksi BLE
  BLE.update();

  // Jam: ganti menit/hari/bulan (reset "hari ini", arsip bulanan)
  static unsigned long lastTick = 0;
  if (millis() - lastTick >= 1000) {
    lastTick = millis();
    if (Storage.tick()) UI.dirty = true;
  }

  // Baca tombol fisik
  handleInputs();

  // Baris dari HP yang mengantre (dititipkan callback BLE)
  bleProcessQueued();

  // Perintah lewat kabel USB (PC): format sama dengan BLE, satu baris per perintah
  static String serialLine;
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch == '\n' || ch == '\r') {
      if (serialLine.length()) bleProcessLine(serialLine);
      serialLine = "";
    } else if (serialLine.length() < 128) {
      serialLine += ch;
    }
  }

  static unsigned long lastMem = 0;
  if (millis() - lastMem >= 60000 || lastMem == 0) {
    lastMem = millis() | 1;
    logMemory();
  }

  // Auto-Sleep penghemat baterai ganci. Popup pilih kategori / catat tunai menahan
  // layar tetap menyala: dulu popup antrean bisa tersimpan otomatis saat layar sudah gelap.
  if (UI.notif.active || UI.cash.active) lastActivityTime = millis();
  if (!UI.isSleeping && (millis() - lastActivityTime > SLEEP_TIMEOUT_MS)) {
    UI.sleep();
  }

  // Popup: tutup / simpan otomatis
  UI.update();

  // Render ke layar OLED
  UI.render();

  if (UI.isSleeping) {
    delay(50); // Hemat daya CPU saat layar tidur
  } else {
    delay(20); // ~50 FPS
  }
}
