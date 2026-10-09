#include "display_oled.h"
#include "storage.h"
#include "ble_service.h"

#if USE_SH1106
static U8G2_SH1106_128X64_NONAME_F_HW_I2C panel(U8G2_R0, U8X8_PIN_NONE, PIN_SCL, PIN_SDA);
#else
static U8G2_SSD1306_128X64_NONAME_F_HW_I2C panel(U8G2_R0, U8X8_PIN_NONE, PIN_SCL, PIN_SDA);
#endif
U8G2 &oled = panel;

DisplayOLED UI;

static const unsigned long POPUP_SHOW_MS = 4500;     // Tercatat otomatis
static const unsigned long POPUP_CONFIRM_MS = 12000; // Pilih kategori, lalu simpan sendiri
static const unsigned long CASH_IDLE_MS = 20000;     // Layar catat tunai ditinggal -> batal

void DisplayOLED::begin() {
  oled.begin();
  oled.clearBuffer();
  page = PAGE_TODAY;
  historyScroll = 0;
  calBack = 0;
  notif.active = false;
  pendingCount = 0;
  cash.active = false;
  isSleeping = false;
  dirty = true;
}

void DisplayOLED::nextPage(int dir) {
  page = (page + dir + PAGE_COUNT) % PAGE_COUNT;
  historyScroll = 0;
  calBack = 0;
  dirty = true;
}

void DisplayOLED::action() {
  if (page == PAGE_HISTORY) {
    // Gulir satu transaksi; balik ke atas setelah yang terakhir
    int maxScroll = Storage.txHistoryCount > 4 ? Storage.txHistoryCount - 4 : 0;
    historyScroll = historyScroll >= maxScroll ? 0 : historyScroll + 1;
  } else if (page == PAGE_MONTH) {
    // Pilih hari sebelumnya; dari tanggal 1 kembali ke hari ini
    calBack = (Storage.currentDay - calBack <= 1) ? 0 : calBack + 1;
  } else {
    nextPage(1);
  }
  dirty = true;
}

void DisplayOLED::sleep() {
  if (isSleeping) return;
  isSleeping = true;
  oled.setPowerSave(1);
}

void DisplayOLED::wake() {
  if (!isSleeping) return;
  isSleeping = false;
  oled.setPowerSave(0);
  dirty = true;
}

void DisplayOLED::triggerNotification(const char* app, long amount, const char* merchant,
                                      const char* category, bool needsConfirm, uint32_t ts) {
  NotificationPopup p;
  memset(&p, 0, sizeof(p));
  p.active = true;
  strncpy(p.app, app, sizeof(p.app) - 1);
  strncpy(p.merchant, merchant, sizeof(p.merchant) - 1);
  p.amount = amount;
  p.ts = ts;
  p.selectedCategory = AppStorage::catIndex(category);
  p.needsConfirm = needsConfirm;
  p.startTime = millis();

  if (notif.active && notif.needsConfirm) {
    // Masih memilih kategori: jangan ditimpa (dulu transaksi pertama hilang tanpa tercatat).
    // Yang butuh kategori ikut antre; yang sudah tercatat otomatis cukup dilewati popup-nya.
    if (needsConfirm) {
      if (pendingCount < (int)(sizeof(pending) / sizeof(pending[0]))) {
        pending[pendingCount++] = p;
      } else {
        // Antrean penuh: simpan langsung dengan kategori tebakannya
        Storage.addExpense(amount, app, merchant, CATEGORIES[p.selectedCategory],
                           p.selectedCategory == CAT_LANGGANAN, ts);
      }
    }
    return;
  }
  notif = p;
  dirty = true;
}

void DisplayOLED::closePopup() {
  notif.active = false;
  if (pendingCount > 0) {
    notif = pending[0];
    memmove(pending, pending + 1, (pendingCount - 1) * sizeof(NotificationPopup));
    pendingCount--;
    notif.active = true;
    notif.startTime = millis(); // Hitung mundur mulai saat giliran tampil
  }
  dirty = true;
}

void DisplayOLED::saveNotification() {
  bool isSub = (notif.selectedCategory == CAT_LANGGANAN);
  Storage.addExpense(notif.amount, notif.app, notif.merchant, CATEGORIES[notif.selectedCategory], isSub, notif.ts);
  // Tampilkan ringkasan "tercatat" + dampaknya ke jatah hari ini sebentar
  notif.needsConfirm = false;
  notif.startTime = millis();
  dirty = true;
}

void DisplayOLED::startCash() {
  cash.active = true;
  cash.amount = 10000;
  cash.lastInput = millis();
  dirty = true;
}

void DisplayOLED::cashAdjust(int dir) {
  // Langkah membesar mengikuti nominal: 1rb, 5rb, 10rb, 50rb
  long ref = dir > 0 ? cash.amount : cash.amount - 1;
  long step = ref < 20000 ? 1000 : ref < 100000 ? 5000 : ref < 500000 ? 10000 : 50000;
  cash.amount += dir * step;
  if (cash.amount < 1000) cash.amount = 1000;
  if (cash.amount > 5000000) cash.amount = 5000000;
  cash.lastInput = millis();
  dirty = true;
}

void DisplayOLED::cashConfirm() {
  cash.active = false;
  triggerNotification("Tunai", cash.amount, "Uang tunai", "Tunai", true, 0);
}

void DisplayOLED::cashCancel() {
  cash.active = false;
  dirty = true;
}

void DisplayOLED::handleNotificationInput(int dir, bool okPressed) {
  if (!notif.active) return;
  if (!notif.needsConfirm) { // Popup info: tombol apa pun menutup
    closePopup();
    return;
  }
  if (dir != 0) {
    notif.selectedCategory = (notif.selectedCategory + dir + NUM_CATS) % NUM_CATS;
    notif.startTime = millis(); // Masih memilih: hitung mundur diulang
    dirty = true;
  }
  if (okPressed) saveNotification();
}

void DisplayOLED::update() {
  if (cash.active && millis() - cash.lastInput > CASH_IDLE_MS) cashCancel();
  if (!notif.active) return;
  unsigned long age = millis() - notif.startTime;
  if (!notif.needsConfirm && age > POPUP_SHOW_MS) {
    closePopup();
  } else if (notif.needsConfirm) {
    if (age > POPUP_CONFIRM_MS) saveNotification();
    else dirty = true; // Bar hitung mundur bergerak
  }
}

void DisplayOLED::render() {
  if (isSleeping || !dirty) return;
  dirty = false;

  oled.clearBuffer();
  if (notif.active) {
    PopupState p;
    p.app = notif.app;
    p.merchant = notif.merchant;
    p.amount = notif.amount;
    p.needsConfirm = notif.needsConfirm;
    p.category = notif.selectedCategory;
    p.timeLeft = 1.0f - (float)(millis() - notif.startTime) / POPUP_CONFIRM_MS;
    if (p.timeLeft < 0) p.timeLeft = 0;
    p.safeAfter = Storage.getSafeDailyBudget(); // Popup info muncul setelah tersimpan
    uiDrawPopup(oled, p);
  } else if (cash.active) {
    uiDrawCash(oled, cash.amount);
  } else {
    UiState s;
    s.page = page;
    s.historyScroll = historyScroll;
    s.calBack = calBack;
    s.bleConnected = BLE.connected;
    uiDrawPage(oled, s);
  }
  oled.sendBuffer();
}
