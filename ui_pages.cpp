#include "ui_pages.h"
#include "storage.h"
#include <time.h>

// Layar 128x64 mono. Header 0..10 dipakai semua halaman, isi 11..63.

static const char* const HARI[] = {"Min", "Sen", "Sel", "Rab", "Kam", "Jum", "Sab"};
static const char* const BULAN[] = {"Jan", "Feb", "Mar", "Apr", "Mei", "Jun",
                                    "Jul", "Agu", "Sep", "Okt", "Nov", "Des"};
static const char* const TITLES[PAGE_COUNT] = {"HARI INI", "BULAN INI", "KATEGORI", "RIWAYAT"};

void fmtRp(long v, char* out, size_t n) {
  char digits[16];
  snprintf(digits, sizeof(digits), "%ld", v < 0 ? -v : v);
  int len = strlen(digits);
  char buf[24];
  int j = 0;
  if (v < 0) buf[j++] = '-';
  for (int i = 0; i < len; i++) {
    if (i > 0 && (len - i) % 3 == 0) buf[j++] = '.';
    buf[j++] = digits[i];
  }
  buf[j] = '\0';
  snprintf(out, n, "%s", buf);
}

void fmtShort(long v, char* out, size_t n) {
  long a = v < 0 ? -v : v;
  const char* sign = v < 0 ? "-" : "";
  if (a >= 1000000) {
    long whole = a / 1000000, frac = (a % 1000000) / 10000; // 2 desimal
    if (frac == 0) snprintf(out, n, "%s%ldjt", sign, whole);
    else if (frac % 10 == 0) snprintf(out, n, "%s%ld,%ldjt", sign, whole, frac / 10);
    else snprintf(out, n, "%s%ld,%02ldjt", sign, whole, frac);
  } else if (a >= 1000) {
    snprintf(out, n, "%s%ldrb", sign, (a + 500) / 1000);
  } else {
    snprintf(out, n, "%s%ld", sign, a);
  }
}

static void drawRight(U8G2& g, int xRight, int y, const char* s) {
  g.drawStr(xRight - g.getStrWidth(s), y, s);
}

static void drawBtRune(U8G2& g, int x, int y) { // ikon Bluetooth 5x7
  g.drawVLine(x + 2, y, 7);
  g.drawLine(x + 2, y, x + 4, y + 2);
  g.drawLine(x + 4, y + 2, x, y + 5);
  g.drawLine(x, y + 1, x + 4, y + 4);
  g.drawLine(x + 4, y + 4, x + 2, y + 6);
}

static void drawHeader(U8G2& g, const UiState& s) {
  g.setFont(u8g2_font_5x7_tr);
  const char* title = TITLES[s.page];
  int tw = g.getStrWidth(title);
  g.drawBox(0, 0, tw + 4, 9);
  g.setDrawColor(0);
  g.drawStr(2, 7, title);
  g.setDrawColor(1);

  // Titik posisi halaman
  int dx = tw + 7;
  for (int i = 0; i < PAGE_COUNT; i++) {
    if (i == s.page) g.drawBox(dx + i * 4, 3, 3, 3);
    else g.drawPixel(dx + i * 4 + 1, 4);
  }

  // Jam / status sinkron
  g.setFont(u8g2_font_4x6_tr);
  struct tm t;
  char clk[8];
  if (Storage.localTime(t)) strftime(clk, sizeof(clk), "%H:%M", &t);
  else snprintf(clk, sizeof(clk), "--:--");
  drawRight(g, 128, 6, clk);
  if (s.bleConnected) drawBtRune(g, 101, 0);
  g.drawHLine(0, 10, 128);
}

// ---------------------------------------------------------------- HARI INI
static void pageToday(U8G2& g) {
  char a[20], b[20], line[40];
  struct tm t;

  g.setFont(u8g2_font_4x6_tr);
  g.drawStr(0, 18, "SISA JATAH HARI INI");
  if (Storage.localTime(t)) {
    snprintf(line, sizeof(line), "%s, %d %s", HARI[t.tm_wday], t.tm_mday, BULAN[t.tm_mon]);
  } else {
    snprintf(line, sizeof(line), "tgl %d (jam?)", Storage.currentDay);
  }
  drawRight(g, 128, 18, line);

  long safe = Storage.getSafeDailyBudget();
  long allow = Storage.getTodayAllowance();
  if (safe >= 0) {
    fmtRp(safe, a, sizeof(a));
    g.setFont(u8g2_font_6x10_tr);
    g.drawStr(0, 40, "Rp");
    g.setFont(u8g2_font_logisoso20_tn);
    g.drawStr(15, 41, a);
  } else {
    // Lewat jatah: kotak terbalik supaya kelihatan dari jauh
    g.drawRBox(0, 21, 128, 22, 2);
    g.setDrawColor(0);
    g.setFont(u8g2_font_5x7_tr);
    g.drawStr(3, 30, "LEWAT");
    g.drawStr(3, 39, "JATAH");
    fmtRp(-safe, a, sizeof(a));
    g.setFont(u8g2_font_logisoso18_tn);
    drawRight(g, 125, 40, a);
    g.setDrawColor(1);
  }

  // Bar pemakaian hari ini terhadap jatah
  g.drawFrame(0, 45, 128, 5);
  int w = allow > 0 ? (int)((int64_t)Storage.todaySpent * 126 / allow) : (Storage.todaySpent > 0 ? 126 : 0);
  if (w > 126) w = 126;
  if (w > 0) g.drawBox(1, 46, w, 3);

  g.setFont(u8g2_font_4x6_tr);
  fmtRp(Storage.todaySpent, a, sizeof(a));
  fmtRp(allow, b, sizeof(b));
  snprintf(line, sizeof(line), "Terpakai %s dari %s", a, b);
  g.drawStr(0, 57, line);

  fmtShort(Storage.getRemainingBudget(), a, sizeof(a));
  snprintf(line, sizeof(line), "Sisa bulan %s", a);
  g.drawStr(0, 64, line);
  int streak = Storage.getStreak();
  if (streak > 0) {
    snprintf(line, sizeof(line), "Hemat %dhr", streak);
    drawRight(g, 128, 64, line);
  }
}

// ---------------------------------------------------------------- BULAN INI
// Heatmap ala grafik kontribusi GitHub: kolom = minggu, baris = Senin..Minggu.
// Mono OLED -> kepekatan lewat pola: kosong, titik, arsir 50%, 75%, penuh.

static int dayOfWeek(int y, int m, int d) { // 0 = Minggu (Sakamoto)
  static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  if (m < 3) y -= 1;
  return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

// Tingkat 0..4 relatif target harian
static int heatLevel(long v, long target) {
  if (v <= 0) return 0;
  if (target <= 0) return 4;
  if (v * 2 <= target) return 1;
  if (v <= target) return 2;
  if (v * 2 <= target * 3) return 3;
  return 4;
}

static void drawCell(U8G2& g, int x, int y, int sz, int level) {
  switch (level) {
    case 0: g.drawFrame(x, y, sz, sz); break;
    case 1: g.drawFrame(x, y, sz, sz); g.drawBox(x + sz / 2 - 1, y + sz / 2 - 1, 2, 2); break;
    case 2:
    case 3:
      g.drawFrame(x, y, sz, sz);
      for (int yy = 1; yy < sz - 1; yy++)
        for (int xx = 1; xx < sz - 1; xx++)
          if (level == 3 ? ((xx + yy) % 2 == 0 || yy % 2 == 0) : (xx + yy) % 2 == 0) g.drawPixel(x + xx, y + yy);
      break;
    default: g.drawBox(x, y, sz, sz); break;
  }
}

static void pageMonth(U8G2& g, const UiState& s) {
  char a[20], b[20], line[40];
  int dim = Storage.daysInMonth();
  long target = Storage.getDailyTarget();
  int year = Storage.monthKey / 100, mon = Storage.monthKey % 100;
  if (mon < 1 || mon > 12) { year = 2026; mon = 1; }

  // Grid: sel 6 px + jarak 1, baris 7 (Sen..Min), mulai x=6 (label hari)
  const int CELL = 6, STEP = 7, gx = 6, gy = 12;
  int offset = (dayOfWeek(year, mon, 1) + 6) % 7; // Senin = 0
  g.setFont(u8g2_font_4x6_tr);
  g.drawStr(0, gy + 0 * STEP + 6, "S");
  g.drawStr(0, gy + 2 * STEP + 6, "R");
  g.drawStr(0, gy + 4 * STEP + 6, "J");
  g.drawStr(0, gy + 6 * STEP + 6, "M");

  int sel = Storage.currentDay - s.calBack;
  if (sel < 1) sel = 1;
  for (int d = 1; d <= dim; d++) {
    int idx = offset + d - 1;
    int x = gx + (idx / 7) * STEP, y = gy + (idx % 7) * STEP;
    if (d > Storage.currentDay) {
      g.drawPixel(x + CELL / 2, y + CELL / 2); // belum terjadi
    } else {
      drawCell(g, x, y, CELL, heatLevel(Storage.dailySpentHistory[d], target));
    }
    if (d == sel) g.drawFrame(x - 1, y - 1, CELL + 2, CELL + 2); // pakai celah 1 px
  }

  // Panel kanan: detail hari terpilih (seperti tooltip "Sep 3: 383")
  const int px = 52;
  g.drawVLine(px - 3, 12, 52);
  g.setFont(u8g2_font_5x7_tr);
  snprintf(line, sizeof(line), "%s %d %s", HARI[dayOfWeek(year, mon, sel)], sel, BULAN[mon - 1]);
  g.drawStr(px, 19, line);
  long v = Storage.dailySpentHistory[sel];
  fmtRp(v, a, sizeof(a));
  g.setFont(u8g2_font_6x10_tr);
  snprintf(line, sizeof(line), "Rp%s", a);
  g.drawStr(px, 30, line);
  g.setFont(u8g2_font_4x6_tr);
  if (target > 0) {
    snprintf(line, sizeof(line), "%d%% dr target", (int)((int64_t)v * 100 / target));
    g.drawStr(px, 37, line);
  }

  g.drawHLine(px, 40, 128 - px);
  fmtShort(Storage.budgetSpent, a, sizeof(a));
  fmtShort(Storage.budgetTotal, b, sizeof(b));
  snprintf(line, sizeof(line), "Bulan %s/%s", a, b);
  g.drawStr(px, 47, line);
  fmtShort(Storage.getProjection(), a, sizeof(a));
  snprintf(line, sizeof(line), "Akhir ~%s", a);
  g.drawStr(px, 54, line);
  bool over = Storage.getProjection() > Storage.budgetTotal;
  const char* st = over ? "BOROS" : "AMAN";
  int sw = g.getStrWidth(st) + 3;
  g.drawBox(128 - sw, 47, sw, 8);
  g.setDrawColor(0);
  g.drawStr(128 - sw + 2, 54, st);
  g.setDrawColor(1);

  // Legenda: irit -> boros
  g.drawStr(px, 63, "irit");
  for (int l = 0; l <= 4; l++) drawCell(g, px + 18 + l * 6, 58, 5, l);
  g.drawStr(px + 50, 63, "boros");
}

// ---------------------------------------------------------------- KATEGORI
static void pageCategory(U8G2& g) {
  int idx[NUM_CATS], n = 0;
  for (int i = 0; i < NUM_CATS; i++) {
    if (Storage.catSpent[i] > 0) idx[n++] = i;
  }
  for (int i = 1; i < n; i++) { // urut terbesar dulu
    for (int j = i; j > 0 && Storage.catSpent[idx[j]] > Storage.catSpent[idx[j - 1]]; j--) {
      int t = idx[j]; idx[j] = idx[j - 1]; idx[j - 1] = t;
    }
  }
  if (n == 0) {
    g.setFont(u8g2_font_5x7_tr);
    g.drawStr(10, 38, "Belum ada transaksi");
    return;
  }

  long total = 0;
  for (int i = 0; i < n; i++) total += Storage.catSpent[idx[i]];
  long top = Storage.catSpent[idx[0]];
  char a[16], line[24];
  int rows = n < 5 ? n : 5;
  for (int r = 0; r < rows; r++) {
    int y = 12 + r * 10;
    long v = Storage.catSpent[idx[r]];
    g.setFont(u8g2_font_5x7_tr);
    g.drawStr(0, y + 7, CATEGORIES[idx[r]]);
    int bw = (int)((int64_t)v * 40 / top);
    if (bw < 1) bw = 1;
    g.drawBox(48, y + 2, bw, 5);
    g.setFont(u8g2_font_4x6_tr);
    snprintf(line, sizeof(line), "%d%%", (int)((int64_t)v * 100 / total));
    if (bw + 3 + g.getStrWidth(line) <= 50) g.drawStr(48 + bw + 2, y + 7, line);
    fmtShort(v, a, sizeof(a));
    g.setFont(u8g2_font_5x7_tr);
    drawRight(g, 128, y + 7, a);
  }
}

// ---------------------------------------------------------------- RIWAYAT
static void pageHistory(U8G2& g, const UiState& s) {
  int count = Storage.txHistoryCount;
  if (count == 0) {
    g.setFont(u8g2_font_5x7_tr);
    g.drawStr(10, 38, "Belum ada transaksi");
    return;
  }
  char amt[16], merch[24], line[40];
  for (int r = 0; r < 4; r++) {
    int i = count - 1 - s.historyScroll - r;
    if (i < 0) break;
    const TransactionRecord& tx = Storage.txHistory[i];
    int y = 11 + r * 13;

    g.setFont(u8g2_font_5x7_tr);
    fmtRp(tx.amount, amt, sizeof(amt));
    int aw = g.getStrWidth(amt);
    drawRight(g, 124, y + 7, amt);
    // Potong nama merchant supaya tidak menabrak nominal
    snprintf(merch, sizeof(merch), "%s", tx.merchant);
    while (strlen(merch) > 1 && g.getStrWidth(merch) > 124 - aw - 4) merch[strlen(merch) - 1] = '\0';
    g.drawStr(0, y + 7, merch);

    g.setFont(u8g2_font_4x6_tr);
    struct tm t;
    char when[16] = "--/-- --:--";
    if (tx.ts > 0) {
      time_t tt = tx.ts;
      localtime_r(&tt, &t);
      strftime(when, sizeof(when), "%d/%m %H:%M", &t);
    }
    snprintf(line, sizeof(line), "%s  %s  %s", when, tx.app, tx.category);
    g.drawStr(0, y + 13, line);
  }
  // Batang gulir
  int track = 52, th = count <= 4 ? track : track * 4 / count;
  if (th < 4) th = 4;
  int maxScroll = count > 4 ? count - 4 : 0;
  int ty = maxScroll ? 11 + (track - th) * s.historyScroll / maxScroll : 11;
  g.drawVLine(127, 11, track);
  g.drawBox(126, ty, 2, th);
}

void uiDrawPage(U8G2& g, const UiState& s) {
  drawHeader(g, s);
  switch (s.page) {
    case PAGE_TODAY: pageToday(g); break;
    case PAGE_MONTH: pageMonth(g, s); break;
    case PAGE_CATEGORY: pageCategory(g); break;
    case PAGE_HISTORY: pageHistory(g, s); break;
  }
}

// ---------------------------------------------------------------- POPUP
void uiDrawPopup(U8G2& g, const PopupState& p) {
  char a[20];
  g.drawRFrame(0, 0, 128, 64, 3);
  g.drawBox(0, 0, 128, 11);
  g.setDrawColor(0);
  g.setFont(u8g2_font_5x7_tr);
  g.drawStr(4, 8, p.app);
  drawRight(g, 124, 8, p.needsConfirm ? "PILIH KATEGORI" : CATEGORIES[p.category]);
  g.setDrawColor(1);

  fmtRp(p.amount, a, sizeof(a));
  g.setFont(u8g2_font_6x10_tr);
  g.drawStr(4, 30, "-Rp");
  g.setFont(u8g2_font_logisoso16_tn);
  g.drawStr(24, 31, a);

  g.setFont(u8g2_font_5x7_tr);
  char merch[26];
  snprintf(merch, sizeof(merch), "%s", p.merchant);
  while (strlen(merch) > 1 && g.getStrWidth(merch) > 120) merch[strlen(merch) - 1] = '\0';
  g.drawStr(4, 42, merch);

  const char* cat = CATEGORIES[p.category];
  if (p.needsConfirm) {
    g.setFont(u8g2_font_6x10_tr);
    int cw = g.getStrWidth(cat);
    int cx = (128 - cw) / 2;
    g.drawRBox(cx - 4, 45, cw + 8, 11, 2);
    g.setDrawColor(0);
    g.drawStr(cx, 54, cat);
    g.setDrawColor(1);
    g.drawTriangle(cx - 12, 50, cx - 8, 47, cx - 8, 53);         // <
    g.drawTriangle(cx + cw + 12, 50, cx + cw + 8, 47, cx + cw + 8, 53); // >
    int w = (int)(120 * p.timeLeft);
    if (w > 0) g.drawBox(4, 59, w, 2); // hitung mundur simpan otomatis
  } else {
    // Dampak ke jatah hari ini: langsung kelihatan kalau transaksi ini bikin lewat
    char line[32], v[16];
    fmtShort(p.safeAfter < 0 ? -p.safeAfter : p.safeAfter, v, sizeof(v));
    g.setFont(u8g2_font_5x7_tr);
    if (p.safeAfter >= 0) {
      snprintf(line, sizeof(line), "Sisa jatah hari ini %s", v);
      g.drawStr(4, 57, line);
    } else {
      g.drawBox(2, 48, 124, 13);
      g.setDrawColor(0);
      snprintf(line, sizeof(line), "! LEWAT JATAH %s", v);
      int lw = g.getStrWidth(line);
      g.drawStr((128 - lw) / 2, 57, line);
      g.setDrawColor(1);
    }
  }
}

// ---------------------------------------------------------------- CATAT TUNAI
void uiDrawCash(U8G2& g, long amount) {
  char a[20];
  g.drawBox(0, 0, 128, 11);
  g.setDrawColor(0);
  g.setFont(u8g2_font_5x7_tr);
  g.drawStr(4, 8, "CATAT UANG TUNAI");
  g.setDrawColor(1);

  fmtRp(amount, a, sizeof(a));
  g.setFont(u8g2_font_logisoso20_tn);
  int w = g.getStrWidth(a);
  g.setFont(u8g2_font_6x10_tr);
  int rw = g.getStrWidth("Rp") + 3;
  int x = (128 - (w + rw)) / 2;
  g.drawStr(x, 36, "Rp");
  g.setFont(u8g2_font_logisoso20_tn);
  g.drawStr(x + rw, 37, a);

  // L kurangi, R tambah
  g.drawTriangle(4, 28, 10, 22, 10, 34);
  g.drawTriangle(123, 28, 117, 22, 117, 34);

  g.setFont(u8g2_font_4x6_tr);
  g.drawStr(0, 50, "L -");
  drawRight(g, 128, 50, "+ R");
  g.drawHLine(0, 54, 128);
  g.drawStr(0, 62, "BOOT: lanjut");
  drawRight(g, 128, 62, "tahan BOOT: batal");
}
