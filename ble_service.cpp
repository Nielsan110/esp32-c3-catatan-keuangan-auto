#include "ble_service.h"
#include "config.h"
#include "storage.h"
#include "display_oled.h"

#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <BLEHIDDevice.h>
#include <BLESecurity.h>

BleManager BLE;

static BLEServer* pServer = nullptr;
static BLECharacteristic* pTxCharacteristic = nullptr;
static BLECharacteristic* pRxCharacteristic = nullptr;
static BLEHIDDevice* hid = nullptr;
static BLECharacteristic* inputGamepad = nullptr;
static bool oldDeviceConnected = false;

extern void wakeFromSleep();

// Layanan HID gamepad TIDAK menganggur: karena HP ter-bond sebagai perangkat HID, HP
// menyambung ulang sendiri setiap ESP reboot, dan sambungan itulah yang memicu Dompet
// Bridge mengirim jam (ACL_CONNECTED). Tanpa HID, jam ESP hilang sampai sinkron per jam.
struct GamepadReport {
  uint8_t reportId;  // 1
  int8_t x;          // 0
  int8_t y;          // 0
  uint8_t buttons;   // 0
} __attribute__((packed));

static const uint8_t hidReportDescriptor[] = {
  0x05, 0x01,  // Usage Page (Generic Desktop)
  0x09, 0x05,  // Usage (Gamepad)
  0xA1, 0x01,  // Collection (Application)
  0x85, 0x01,  //   Report ID (1)
  0x09, 0x01,  //   Usage (Pointer)
  0xA1, 0x00,  //   Collection (Physical)
  0x09, 0x30,  //     Usage (X)
  0x09, 0x31,  //     Usage (Y)
  0x15, 0x81,  //     Logical Minimum (-127)
  0x25, 0x7F,  //     Logical Maximum (127)
  0x75, 0x08,  //     Report Size (8)
  0x95, 0x02,  //     Report Count (2)
  0x81, 0x02,  //     Input (Data, Variable, Absolute)
  0xC0,        //   End Collection
  0x05, 0x09,  //   Usage Page (Button)
  0x19, 0x01,  //   Usage Minimum (Button 1)
  0x29, 0x08,  //   Usage Maximum (Button 8)
  0x15, 0x00,  //   Logical Minimum (0)
  0x25, 0x01,  //   Logical Maximum (1)
  0x75, 0x01,  //   Report Size (1)
  0x95, 0x08,  //   Report Count (8)
  0x81, 0x02,  //   Input (Data, Variable, Absolute)
  0xC0         // End Collection
};

// Kata kunci dicocokkan sebagai KATA UTUH: dulu "tea" ikut cocok di "Steam" dan "bp" di
// nama apa pun yang mengandung huruf b-p.
static bool hasWord(const String& text, const char* word) {
  int n = strlen(word);
  for (int at = text.indexOf(word); at >= 0; at = text.indexOf(word, at + 1)) {
    bool startOk = at == 0 || !isAlphaNumeric(text[at - 1]);
    bool endOk = at + n >= (int)text.length() || !isAlphaNumeric(text[at + n]);
    if (startOk && endOk) return true;
  }
  return false;
}

static bool hasAny(const String& text, const char* const* words) {
  for (; *words; words++) {
    if (hasWord(text, *words)) return true;
  }
  return false;
}

// Tebak kategori dari NAMA MERCHANT ("" = tanya lewat popup)
String BleManager::detectCategoryFromMerchant(const String& merch) {
  String m = merch;
  m.toLowerCase();

  // Bayar ke "Google" = top up game; tagihan langganan Google Play sudah
  // ditangkap lebih dulu oleh daftar langganan (nominal).
  static const char* const topUp[] = {"google", "google play", "codashop", "unipin", "garena", "moonton", nullptr};
  static const char* const langganan[] = {"netflix", "spotify", "youtube", "apple", "chatgpt", "openai",
                                          "anthropic", "claude", "icloud", "disney", nullptr};
  static const char* const makan[] = {"kopi", "coffee", "cafe", "kafe", "resto", "restoran", "warteg", "warung",
                                      "mie", "bakso", "ayam", "bebek", "food", "kitchen", "dapur", "roti",
                                      "juice", "tea", "teh", "boba", "snack", "sate", "pecel", "nasi", "padang",
                                      "mcd", "kfc", "grab", "gofood", "shopeefood", "sushi", "ramen", nullptr};
  static const char* const bensin[] = {"spbu", "pertamina", "shell", "bp", "parkir", "tol", nullptr};
  static const char* const belanja[] = {"indomaret", "alfamart", "superindo", "hypermart", "kelontong",
                                        "toko", "mart", "minimarket", nullptr};
  static const char* const kesehatan[] = {"apotek", "kimia farma", "guardian", "watsons", "klinik", "obat", nullptr};

  static const char* const lainnya[] = {"internet cafe", "warnet", nullptr}; // sebelum "cafe" (Makan)

  if (hasAny(m, lainnya)) return "Lainnya";
  if (hasAny(m, topUp)) return "Top Up";
  if (hasAny(m, langganan)) return "Langganan";
  if (hasAny(m, makan)) return "Makan";
  if (hasAny(m, bensin)) return "Bensin";
  // "Sinarmart", "Alfamart": "mart" sering menempel di akhir nama toko
  if (hasAny(m, belanja) || m.endsWith("mart")) return "Belanja";
  if (hasAny(m, kesehatan)) return "Kesehatan";
  return "";
}

// Bisa dua klien sekaligus: HP (Dompet Bridge) dan ESP1 meja yang datang sebentar untuk
// SYNC_TX. Karena itu iklan BLE tetap dinyalakan selama masih ada slot (NimBLE maks 3).
static volatile int connCount = 0;

class MyServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer* pServer) {
    connCount++;
    BLE.connected = true;
    UI.dirty = true;
    Serial.printf(">>> CLIENT TERHUBUNG VIA BLE (%d) <<<\n", connCount);
    if (connCount < 3) BLEDevice::startAdvertising();
  }

  void onDisconnect(BLEServer* pServer) {
    if (connCount > 0) connCount--;
    BLE.connected = connCount > 0;
    UI.dirty = true;
    Serial.printf(">>> CLIENT TERPUTUS (sisa %d) <<<\n", connCount);
    BLEDevice::startAdvertising();
  }
};

// Kirim satu baris ke klien yang berlangganan TX (ESP1 meja; Dompet Bridge tidak berlangganan)
static void txLine(const String& s) {
  Serial.println(s); // salinan di Serial USB: cara melihat epoch tiap transaksi untuk EDIT_TX/DEL_TX
  if (!pTxCharacteristic) return;
  pTxCharacteristic->setValue((uint8_t*)s.c_str(), s.length());
  pTxCharacteristic->notify();
  delay(12); // beri waktu stack BLE mengosongkan antrean notifikasi
}

// Kolom teks tidak boleh mengandung pemisah '|'
static String clean(const char* s) {
  String r(s);
  r.replace('|', '/');
  return r;
}

// SYNC_TX: seluruh riwayat (maks 40, urut lama -> baru) + ringkasan bulan, untuk ESP1 meja.
//   TX|epoch|app|merchant|kategori|nominal|langganan(0/1)
//   SUM|yyyymm|budget|terpakai|langganan|jumlahTx
//   END
static void sendSyncDump() {
  for (int i = 0; i < Storage.txHistoryCount; i++) {
    const TransactionRecord& r = Storage.txHistory[i];
    txLine("TX|" + String(r.ts) + "|" + clean(r.app) + "|" + clean(r.merchant) + "|" + clean(r.category) +
           "|" + String(r.amount) + "|" + (r.isSubscription ? "1" : "0"));
  }
  txLine("SUM|" + String(Storage.monthKey) + "|" + String(Storage.budgetTotal) + "|" + String(Storage.budgetSpent) +
         "|" + String(Storage.subSpent) + "|" + String(Storage.txHistoryCount));
  txLine("END");
  Serial.printf("SYNC_TX: %d transaksi dikirim\n", Storage.txHistoryCount);
}

// Pairing "Just Works" bawaan Android
class MySecurityCallbacks : public BLESecurityCallbacks {
  bool onSecurityRequest() override { return true; }
  uint32_t onPassKeyRequest() override { return 0; }
  void onPassKeyNotify(uint32_t pass_key) override {}
  bool onConfirmPIN(uint32_t pin) override { return true; }
};

// Pecah "a|b|c" mulai indeks `from` ke maksimal n kolom; kolom kosong tetap dihitung
// (strtok melompatinya: "Grab||4" dulu membuat tanggal masuk ke kolom kategori).
static void splitFields(const String& s, int from, String* f, int n) {
  for (int k = 0; k < n; k++) {
    int bar = s.indexOf('|', from);
    f[k] = bar < 0 ? s.substring(from) : s.substring(from, bar);
    if (bar < 0) break;
    from = bar + 1;
  }
}

// Satu baris perintah/transaksi. Dipanggil dari antrean BLE (HP) dan dari Serial USB (PC).
void bleProcessLine(String rxValue) {
  if (rxValue.length() == 0) return;
  wakeFromSleep();
  Serial.printf("[BLE RX RAW] len=%d: '%s'\n", rxValue.length(), rxValue.c_str());

  // ---------- Perintah ----------
  if (rxValue.startsWith("TIME|")) {
    // Jam dari HP (epoch UTC detik); dikirim Dompet Bridge tiap tersambung
    Storage.setTime(strtoul(rxValue.c_str() + 5, nullptr, 10));
    UI.dirty = true;
    return;
  }
  if (rxValue.startsWith("EDIT_TX|")) {
    // Koreksi transaksi tercatat: EDIT_TX|epoch|nominal|merchant|kategori
    String f[4];
    splitFields(rxValue, 8, f, 4);
    bool ok = Storage.editTx(strtoul(f[0].c_str(), nullptr, 10), atol(f[1].c_str()), f[2].c_str(), f[3].c_str());
    Serial.printf("EDIT_TX %s\n", ok ? "berhasil" : "GAGAL: transaksi tidak ditemukan");
    UI.dirty = true;
    return;
  }
  if (rxValue.startsWith("RECAT|")) {
    // Ganti kategori transaksi tercatat: RECAT|epoch|Kategori
    String f[2];
    splitFields(rxValue, 6, f, 2);
    bool ok = Storage.recategorize(strtoul(f[0].c_str(), nullptr, 10), f[1].c_str());
    Serial.printf("RECAT %s\n", ok ? "berhasil" : "GAGAL: transaksi tidak ditemukan");
    UI.dirty = true;
    return;
  }
  if (rxValue.startsWith("SET_DAY|")) {
    // Koreksi total satu tanggal: SET_DAY|tanggal|total
    String f[2];
    splitFields(rxValue, 8, f, 2);
    Storage.setDaySpent(f[0].toInt(), f[1].toInt());
    UI.dirty = true;
    return;
  }
  if (rxValue.startsWith("SUB_SET|") || rxValue.startsWith("SUB_DEL|")) {
    // SUB_SET|nama|nominal|yyyymmdd|kata/kunci[|yyyymmdd terakhir dibayar]   SUB_DEL|nama
    String f[5];
    splitFields(rxValue, 8, f, 5);
    if (rxValue.startsWith("SUB_DEL|")) {
      Serial.printf("SUB_DEL %s\n", Storage.delSub(f[0].c_str()) ? "berhasil" : "GAGAL: tidak ada");
    } else {
      Storage.setSub(f[0].c_str(), atol(f[1].c_str()), atol(f[2].c_str()), f[3].c_str(),
                     f[4].length() ? atol(f[4].c_str()) : -1);
      Serial.printf("SUB_SET %s (%d langganan)\n", f[0].c_str(), Storage.subCount);
    }
    return;
  }
  if (rxValue.startsWith("SET_BUDGET|")) {
    long newB = rxValue.substring(11).toInt();
    if (newB > 0) Storage.setBudgetTotal(newB);
    UI.dirty = true;
    return;
  }
  if (rxValue == "RESET_MONTH") {
    Storage.resetMonth();
    UI.dirty = true;
    return;
  }
  if (rxValue == "WIPE_MONTH") {
    // Kosongkan bulan ini sebelum impor ulang riwayat (mis. dari e-statement)
    Storage.wipeMonth();
    Serial.println("Data bulan ini dikosongkan (WIPE_MONTH)");
    UI.dirty = true;
    return;
  }
  if (rxValue.startsWith("DEL_TX|")) {
    bool ok = Storage.deleteTx(strtoul(rxValue.c_str() + 7, nullptr, 10));
    Serial.printf("DEL_TX %s\n", ok ? "berhasil" : "GAGAL: transaksi tidak ditemukan");
    UI.dirty = true;
    return;
  }
  if (rxValue == "SYNC_TX") {
    sendSyncDump();
    return;
  }
  if (rxValue == "EXPORT_CSV") {
    // Dicetak ke Serial USB: cara membaca seluruh data dari PC tanpa membongkar flash
    Serial.println("CSV_START");
    Serial.print(Storage.getCSVData());
    Serial.println("CSV_END");
    return;
  }

  // ---------- Transaksi: App|Nominal|Merchant|Kategori|Epoch ----------
  // Hanya format terstruktur Dompet Bridge yang dipercaya. Macro MacroDroid lama meneruskan
  // SEMUA notifikasi (promo Gojek, dsb.) sebagai teks mentah.
  if (rxValue.indexOf('|') < 0) {
    Serial.println("Teks mentah diabaikan (bukan format App|Nominal|...)");
    return;
  }
  String f[5];
  splitFields(rxValue, 0, f, 5);
  String app = f[0].length() ? f[0] : String("?");
  long amount = atol(f[1].c_str());
  String merchant = f[2].length() ? f[2] : app;
  String category = f[3];
  uint32_t txTime = strtoul(f[4].c_str(), nullptr, 10); // 0 = sekarang

  Serial.printf("BLE In: App=%s, Amt=%ld, Merch=%s\n", app.c_str(), amount, merchant.c_str());
  if (amount <= 0) return;

  String lowerApp = app;
  lowerApp.toLowerCase();
  String lowerMerch = merchant;
  lowerMerch.toLowerCase();

  // Pembayaran dibatalkan / refund (mis. OVO "Google Play Refund +Rp10.000"): bukan
  // pengeluaran baru, tapi membatalkan transaksi asli bernominal sama.
  if (lowerMerch.indexOf("dibatalkan") >= 0 || lowerMerch.indexOf("refund") >= 0 ||
      lowerMerch.indexOf("pengembalian") >= 0) {
    uint32_t now = txTime > 100000 ? txTime : (uint32_t)time(nullptr);
    uint32_t target = Storage.findRefundTarget(amount, now);
    Serial.printf("Refund %ld: %s\n", amount, target && Storage.deleteTx(target) ? "transaksi asli dihapus" : "transaksi asli tidak ditemukan");
    UI.dirty = true;
    return;
  }

  // Anti-duplikat: nominal sama dalam 2 menit = sekali. Diukur dengan WAKTU TRANSAKSI bila
  // ada; waktu kedatangan saja akan membuang dua top up asli yang terkirim berurutan dari
  // antrean HP (mis. 00:06 dan 00:11).
  static unsigned long lastAmtTime = 0;
  static uint32_t lastAmtTs = 0;
  static long lastAmt = 0;
  bool dup;
  if (txTime && lastAmtTs) {
    uint32_t gap = txTime > lastAmtTs ? txTime - lastAmtTs : lastAmtTs - txTime;
    dup = amount == lastAmt && gap < 120;
  } else {
    dup = amount == lastAmt && (millis() - lastAmtTime < 120000);
  }
  if (dup) {
    Serial.println("Notifikasi duplikat diabaikan.");
    return;
  }
  lastAmtTime = millis();
  lastAmtTs = txTime;
  lastAmt = amount;

  // Uang pindah ke rekening/dompet sendiri: yang dicatat hanya biayanya
  bool ownTransfer = false;
  bool fromBrimo = lowerApp.indexOf("brimo") >= 0;
  if (lowerMerch.indexOf("top up ovo") >= 0 || lowerMerch.indexOf("briva 88099") >= 0 ||
      lowerMerch.indexOf("briva88099") >= 0 || (fromBrimo && lowerMerch.indexOf("ovo") >= 0)) {
    ownTransfer = true;
    amount = 1200; // "Biaya Top Up" di riwayat OVO (dipotong di sisi OVO, tak tampak di mutasi BRI)
    merchant = "Admin Top Up OVO";
    category = "Lainnya";
  } else if (fromBrimo && lowerMerch.indexOf("mandiri") >= 0) {
    // Ke rekening Mandiri milik sendiri: hanya biaya BI-FAST Rp2.500
    ownTransfer = true;
    amount = 2500;
    merchant = "Admin Transfer Mandiri";
    category = "Lainnya";
  }

  // Tagihan langganan terdaftar: kategori Langganan, nama dirapikan, tagihan berikutnya maju sebulan
  if (!ownTransfer) {
    int si = Storage.paySubIfMatch(merchant.c_str(), amount, txTime);
    if (si >= 0) {
      category = "Langganan";
      merchant = Storage.subs[si].name;
    }
  }

  bool needsConfirm = false;
  if (category.length() == 0 || category == "-") {
    category = BLE.detectCategoryFromMerchant(merchant);
    if (category.length() == 0) {
      needsConfirm = true; // Popup pilih kategori, default Makan
      category = "Makan";
    }
  }

  if (!needsConfirm) {
    Storage.addExpense(amount, app.c_str(), merchant.c_str(), category.c_str(), category == "Langganan", txTime);
  }
  UI.triggerNotification(app.c_str(), amount, merchant.c_str(), category.c_str(), needsConfirm, txTime);
}

// Antrean baris masuk: callback BLE hanya menitipkan, pemrosesan (termasuk simpan ke flash)
// jalan di loop() satu per satu supaya banyak baris beruntun tidak menahan stack BLE.
struct RxLine { char text[160]; };
static QueueHandle_t rxQueue = nullptr;

class MyRxCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *pCharacteristic) {
    RxLine l;
    strncpy(l.text, pCharacteristic->getValue().c_str(), sizeof(l.text) - 1);
    l.text[sizeof(l.text) - 1] = '\0';
    // Antrean penuh: tunggu sebentar (balasan tulis ke HP ikut tertunda) daripada membuang data
    if (!rxQueue || xQueueSend(rxQueue, &l, pdMS_TO_TICKS(500)) != pdTRUE) {
      Serial.println("Antrean RX penuh, baris diproses langsung");
      bleProcessLine(l.text);
    }
  }
};

void bleProcessQueued() {
  RxLine l;
  // Maksimal 4 baris per putaran loop supaya tombol & layar tetap responsif
  for (int n = 0; n < 4 && rxQueue && xQueueReceive(rxQueue, &l, 0) == pdTRUE; n++) bleProcessLine(l.text);
}

void BleManager::begin() {
  connected = false;
  rxQueue = xQueueCreate(32, sizeof(RxLine)); // 32 x 160 B = 5 KB

  BLEDevice::init(BLE_DEVICE_NAME);

  BLESecurity *pSecurity = new BLESecurity();
  pSecurity->setAuthenticationMode(ESP_LE_AUTH_NO_BOND);
  BLEDevice::setSecurityCallbacks(new MySecurityCallbacks());

  pServer = BLEDevice::createServer();
  pServer->setCallbacks(new MyServerCallbacks());

  hid = new BLEHIDDevice(pServer);
  hid->manufacturer()->setValue("Espressif");
  hid->pnp(0x02, 0x05ac, 0x820a, 0x0110);
  hid->hidInfo(0x00, 0x01);
  hid->reportMap((uint8_t *)hidReportDescriptor, sizeof(hidReportDescriptor));
  inputGamepad = hid->inputReport(1);
  hid->setBatteryLevel(100);

  // Service Dompet (Nordic UART) HARUS dibuat sebelum hid->startServices(): di backend NimBLE
  // startServices() memanggil ble_gatts_start(), service yang dibuat sesudahnya tidak pernah
  // masuk tabel GATT (HP hanya melihat 1800/1801/180a/1812/180f).
  BLEService *pService = pServer->createService(BLE_SERVICE_UUID);

  pTxCharacteristic = pService->createCharacteristic(
                        BLE_CHAR_TX_UUID,
                        BLECharacteristic::PROPERTY_NOTIFY | BLECharacteristic::PROPERTY_READ);
  pTxCharacteristic->addDescriptor(new BLE2902());

  pRxCharacteristic = pService->createCharacteristic(
                        BLE_CHAR_RX_UUID,
                        BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  pRxCharacteristic->setCallbacks(new MyRxCallbacks());

  pService->start();
  hid->startServices();

  BLEAdvertising *pAdvertising = BLEDevice::getAdvertising();
  BLEAdvertisementData advData;
  advData.setFlags(0x06); // General Discoverable + BR/EDR Not Supported
  advData.setName(BLE_DEVICE_NAME);
  advData.setAppearance(0x03C4); // Gamepad
  advData.setCompleteServices(BLEUUID(hid->hidService()->getUUID()));

  BLEAdvertisementData scanData;
  scanData.setCompleteServices(BLEUUID(BLE_SERVICE_UUID));

  pAdvertising->setAdvertisementData(advData);
  pAdvertising->setScanResponseData(scanData);
  pAdvertising->setMinPreferred(0x06);
  pAdvertising->setMaxPreferred(0x12);

  BLEDevice::startAdvertising();
  Serial.println(">>> BLE HID + NORDIC UART ADVERTISING AKTIF: " BLE_DEVICE_NAME " <<<");
}

void BleManager::update() {
  if (connected && !oldDeviceConnected && inputGamepad) {
    // Laporan gamepad diam sekali saat tersambung (HP mengharapkan laporan awal dari HID)
    GamepadReport idle = {1, 0, 0, 0};
    inputGamepad->setValue((uint8_t *)&idle, sizeof(idle));
    inputGamepad->notify();
  }
  oldDeviceConnected = connected;
}
