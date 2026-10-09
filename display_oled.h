#pragma once
#include <Arduino.h>
#include <U8g2lib.h>
#include "config.h"
#include "ui_pages.h"

struct NotificationPopup {
  bool active;
  char app[12];
  char merchant[24];
  long amount;
  uint32_t ts;          // Waktu transaksi (epoch), 0 = sekarang
  int selectedCategory; // Indeks CATEGORIES
  bool needsConfirm;
  unsigned long startTime;
};

struct CashEntry {
  bool active;
  long amount;
  unsigned long lastInput;
};

class DisplayOLED {
public:
  int page;             // UiPage
  int historyScroll;
  int calBack;          // Kalender: mundur berapa hari dari hari ini
  NotificationPopup notif;
  NotificationPopup pending[8]; // Popup pilih-kategori yang menunggu giliran
  int pendingCount;
  CashEntry cash;
  bool dirty;
  bool isSleeping;

  void begin();
  void nextPage(int dir);
  void action();        // Tombol BOOT di halaman biasa

  void triggerNotification(const char* app, long amount, const char* merchant,
                           const char* category, bool needsConfirm, uint32_t ts = 0);
  void handleNotificationInput(int dir, bool okPressed);

  // Catat uang tunai (tahan BOOT): L/R ubah nominal, BOOT lanjut ke pilih kategori
  void startCash();
  void cashAdjust(int dir);
  void cashConfirm();
  void cashCancel();

  void sleep();
  void wake();
  void update();
  void render();


private:
  void saveNotification();
  void closePopup(); // Tutup popup; tampilkan antrean berikutnya bila ada
};

extern DisplayOLED UI;
extern U8G2 &oled;
