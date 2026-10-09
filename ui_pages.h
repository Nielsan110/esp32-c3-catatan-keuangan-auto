#pragma once
#include <U8g2lib.h>

// Halaman utama, digeser dengan tombol L/R
enum UiPage {
  PAGE_TODAY = 0,   // Sisa jatah hari ini
  PAGE_MONTH,       // Kalender heatmap bulan ini + proyeksi akhir bulan
  PAGE_CATEGORY,    // Total per kategori
  PAGE_HISTORY,     // Riwayat transaksi (BOOT = gulir)
  PAGE_COUNT
};

struct UiState {
  int page;
  int historyScroll;  // Indeks baris teratas di halaman riwayat (0 = terbaru)
  int calBack;        // Kalender: hari terpilih = hari ini dikurangi calBack
  bool bleConnected;
};

struct PopupState {
  const char* app;
  const char* merchant;
  long amount;
  bool needsConfirm;
  int category;       // Indeks CATEGORIES
  float timeLeft;     // 1.0 -> 0.0 sampai tersimpan otomatis
  long safeAfter;     // Sisa jatah hari ini setelah transaksi (negatif = lewat)
};

// Semua fungsi gambar murni (tanpa I/O) supaya bisa dirender di PC untuk pratinjau.
void uiDrawPage(U8G2& g, const UiState& s);
void uiDrawPopup(U8G2& g, const PopupState& p);
void uiDrawCash(U8G2& g, long amount); // Layar catat uang tunai

// Format "25.000" dan ringkas "185rb" / "1,25jt"
void fmtRp(long v, char* out, size_t n);
void fmtShort(long v, char* out, size_t n);
