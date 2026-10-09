#include "storage.h"
#include "config.h"
#include <Preferences.h>
#include <sys/time.h>
#include <time.h>

// =====================================================================
//  Model data (4 Okt 2026)
//  v2: HP mengirim "TIME|epoch" tiap tersambung; ESP menjalankan jam WIB sendiri.
//      tick() di loop(): ganti hari -> "hari ini" otomatis nol, ganti bulan -> total
//      bulan diarsipkan lalu dinolkan. Riwayat transaksi menyimpan waktu (blob NVS).
//  v3: total per kategori per bulan.
//  v4: kategori Tunai; total kategori disimpan per nama (blob "catn").
//  Migrasi v1..v3 sudah dijalankan di ESP2 (4 Okt) lalu dihapus dari kode.
// =====================================================================

AppStorage Storage;
static Preferences prefs;

const char* const CATEGORIES[NUM_CATS] = {"Makan", "Belanja", "Bensin", "Top Up", "Tunai",
                                          "Kesehatan", "Langganan", "Lainnya"};

// Total kategori di NVS: pasangan nama+nilai (blob "catn"), bukan indeks, supaya
// menambah/mengurutkan ulang kategori tidak menggeser angka ke kategori lain.
struct CatSlot {
  char name[12];
  int32_t value;
};
static const int MAX_CAT_SLOTS = 16;

static const uint8_t MODEL_VERSION = 4;
static const uint32_t MIN_VALID_EPOCH = 1735689600; // 1 Jan 2025

static int32_t monthKeyOf(const struct tm& t) {
  return (t.tm_year + 1900) * 100 + (t.tm_mon + 1);
}

static bool toLocal(uint32_t epoch, struct tm& out) {
  if (epoch < MIN_VALID_EPOCH) return false;
  time_t tt = (time_t)epoch;
  localtime_r(&tt, &out);
  return true;
}

int AppStorage::catIndex(const char* name) {
  for (int i = 0; i < NUM_CATS; i++) {
    if (strcasecmp(name, CATEGORIES[i]) == 0) return i;
  }
  return CAT_LAINNYA;
}

void AppStorage::begin() {
  setenv("TZ", "WIB-7", 1); // POSIX: UTC+7
  tzset();
  timeValid = false;
  lastMinute = -1;
  prefs.begin("dompet2", false);
  subCount = prefs.getBytesLength("subs") / sizeof(SubItem);
  if (subCount > MAX_SUBS) subCount = MAX_SUBS;
  if (subCount > 0) prefs.getBytes("subs", subs, subCount * sizeof(SubItem));
  if (prefs.getUChar("ver", 0) == MODEL_VERSION) {
    load();
  } else {
    initFresh(); // NVS kosong (chip baru / dihapus)
  }
}

void AppStorage::initFresh() {
  budgetTotal = DEFAULT_MONTHLY_BUDGET;
  budgetSpent = subSpent = 0;
  currentDay = 1;
  monthKey = 0; // Diisi saat jam pertama kali disinkron
  memset(dailySpentHistory, 0, sizeof(dailySpentHistory));
  memset(catSpent, 0, sizeof(catSpent));
  txHistoryCount = 0;
  archiveCount = 0;
  memset(&lastTx, 0, sizeof(lastTx));
  strncpy(lastTx.merchant, "Belum ada", sizeof(lastTx.merchant) - 1);
  recalcToday();
  save();
}

void AppStorage::load() {
  budgetTotal = prefs.getLong("b_total", DEFAULT_MONTHLY_BUDGET);
  budgetSpent = prefs.getLong("b_spent", 0);
  subSpent    = prefs.getLong("s_spent", 0);
  currentDay  = prefs.getInt("c_day", 1);
  monthKey    = prefs.getInt("m_key", 0);

  memset(dailySpentHistory, 0, sizeof(dailySpentHistory));
  int32_t daily[32] = {0};
  if (prefs.getBytesLength("daily") == sizeof(daily)) {
    prefs.getBytes("daily", daily, sizeof(daily));
    for (int d = 0; d < 32; d++) dailySpentHistory[d] = daily[d];
  }

  memset(catSpent, 0, sizeof(catSpent));
  CatSlot slots[MAX_CAT_SLOTS];
  size_t len = prefs.getBytesLength("catn");
  if (len > 0 && len % sizeof(CatSlot) == 0 && len <= sizeof(slots)) {
    prefs.getBytes("catn", slots, len);
    for (size_t i = 0; i < len / sizeof(CatSlot); i++) {
      slots[i].name[sizeof(slots[i].name) - 1] = '\0';
      catSpent[catIndex(slots[i].name)] += slots[i].value; // nama tak dikenal -> Lainnya
    }
  }

  txHistoryCount = prefs.getBytesLength("txh") / sizeof(TransactionRecord);
  if (txHistoryCount > MAX_TX_HISTORY) txHistoryCount = MAX_TX_HISTORY;
  if (txHistoryCount > 0) prefs.getBytes("txh", txHistory, txHistoryCount * sizeof(TransactionRecord));
  sortHistory(); // Data sebelum 4 Okt tersimpan urut kedatangan

  archiveCount = prefs.getBytesLength("arch") / sizeof(MonthArchive);
  if (archiveCount > MAX_MONTH_ARCHIVE) archiveCount = MAX_MONTH_ARCHIVE;
  if (archiveCount > 0) prefs.getBytes("arch", archive, archiveCount * sizeof(MonthArchive));

  memset(&lastTx, 0, sizeof(lastTx));
  if (txHistoryCount > 0) lastTx = txHistory[txHistoryCount - 1];
  else strncpy(lastTx.merchant, "Belum ada", sizeof(lastTx.merchant) - 1);
  recalcToday();
}

void AppStorage::save() {
  prefs.putUChar("ver", MODEL_VERSION);
  prefs.putLong("b_total", budgetTotal);
  prefs.putLong("b_spent", budgetSpent);
  prefs.putLong("s_spent", subSpent);
  prefs.putInt("c_day", currentDay);
  prefs.putInt("m_key", monthKey);
  prefs.putBytes("subs", subs, subCount * sizeof(SubItem));

  int32_t daily[32];
  for (int d = 0; d < 32; d++) daily[d] = dailySpentHistory[d];
  prefs.putBytes("daily", daily, sizeof(daily));
  CatSlot slots[NUM_CATS];
  memset(slots, 0, sizeof(slots));
  for (int i = 0; i < NUM_CATS; i++) {
    strncpy(slots[i].name, CATEGORIES[i], sizeof(slots[i].name) - 1);
    slots[i].value = catSpent[i];
  }
  prefs.putBytes("catn", slots, sizeof(slots));
  prefs.putBytes("txh", txHistory, txHistoryCount * sizeof(TransactionRecord));
  prefs.putBytes("arch", archive, archiveCount * sizeof(MonthArchive));
}

bool AppStorage::inCurrentMonth(uint32_t ts) const {
  struct tm t;
  if (!toLocal(ts, t)) return true; // Tanpa waktu dianggap bulan ini
  return monthKey == 0 || monthKeyOf(t) == monthKey;
}

void AppStorage::recalcToday() {
  if (currentDay < 1 || currentDay > 31) currentDay = 1;
  todaySpent = dailySpentHistory[currentDay];
}

bool AppStorage::localTime(struct tm& out) const {
  if (!timeValid) return false;
  time_t now = time(nullptr);
  localtime_r(&now, &out);
  return true;
}

void AppStorage::setTime(uint32_t epochUtc) {
  if (epochUtc < MIN_VALID_EPOCH) return;
  struct timeval tv = {(time_t)epochUtc, 0};
  settimeofday(&tv, nullptr);
  timeValid = true;
  tick();
}

bool AppStorage::tick() {
  struct tm t;
  if (!localTime(t)) return false;
  bool changed = false;

  int32_t mk = monthKeyOf(t);
  if (monthKey == 0) {
    monthKey = mk; // Data migrasi v1 dianggap milik bulan berjalan
    save();
  } else if (mk > monthKey) {
    rollMonth(mk);
    changed = true;
  }

  if (t.tm_mday != currentDay) {
    currentDay = t.tm_mday;
    recalcToday();
    save();
    changed = true;
  }

  if (t.tm_min != lastMinute) { // Jam di header
    lastMinute = t.tm_min;
    changed = true;
  }
  return changed;
}

void AppStorage::rollMonth(int32_t newKey) {
  addToArchive(monthKey, budgetSpent, subSpent);
  budgetSpent = 0;
  subSpent = 0;
  memset(dailySpentHistory, 0, sizeof(dailySpentHistory));
  memset(catSpent, 0, sizeof(catSpent));
  monthKey = newKey;
  recalcToday();
  save();
}

void AppStorage::addToArchive(int32_t key, long spent, long sub) {
  if (key == 0) return;
  for (int i = 0; i < archiveCount; i++) {
    if (archive[i].monthKey == key) {
      archive[i].spent += spent;
      archive[i].subSpent += sub;
      return;
    }
  }
  if (archiveCount == MAX_MONTH_ARCHIVE) {
    memmove(archive, archive + 1, (MAX_MONTH_ARCHIVE - 1) * sizeof(MonthArchive));
    archiveCount--;
  }
  archive[archiveCount++] = {key, (int32_t)spent, (int32_t)sub};
}

void AppStorage::addExpense(long amount, const char* app, const char* merchant, const char* category, bool isSub, uint32_t ts) {
  if (amount <= 0) return;
  if (ts < MIN_VALID_EPOCH && timeValid) ts = (uint32_t)time(nullptr);
  if (ts >= MIN_VALID_EPOCH && !timeValid) setTime(ts); // Perkiraan jam sampai TIME| datang

  // Transaksi yang telat terkirim (antrean HP) masuk ke tanggal/bulan aslinya,
  // bukan ke hari ini, dan TIDAK menggeser tanggal ESP.
  struct tm t;
  int day = currentDay;
  int32_t mk = monthKey;
  if (toLocal(ts, t)) {
    day = t.tm_mday;
    mk = monthKeyOf(t);
  }

  if (monthKey != 0 && mk != 0 && mk < monthKey) {
    addToArchive(mk, isSub ? 0 : amount, isSub ? amount : 0);
  } else {
    catSpent[catIndex(category)] += amount;
    if (isSub) {
      subSpent += amount;
    } else {
      budgetSpent += amount;
      dailySpentHistory[day] += amount;
    }
  }
  recalcToday();

  TransactionRecord r;
  memset(&r, 0, sizeof(r));
  r.ts = ts < MIN_VALID_EPOCH ? 0 : ts;
  strncpy(r.app, app, sizeof(r.app) - 1);
  strncpy(r.merchant, merchant, sizeof(r.merchant) - 1);
  strncpy(r.category, category, sizeof(r.category) - 1);
  r.amount = amount;
  r.isSubscription = isSub;

  if (txHistoryCount == MAX_TX_HISTORY) {
    memmove(txHistory, txHistory + 1, (MAX_TX_HISTORY - 1) * sizeof(TransactionRecord));
    txHistoryCount--;
  }
  // Sisipkan urut waktu transaksi: yang telat terkirim (antrean HP / impor) tidak
  // muncul sebagai "terbaru" di halaman Riwayat
  int pos = txHistoryCount++;
  while (pos > 0 && r.ts != 0 && txHistory[pos - 1].ts > r.ts) {
    txHistory[pos] = txHistory[pos - 1];
    pos--;
  }
  txHistory[pos] = r;
  lastTx = r;
  save();
}

void AppStorage::sortHistory() {
  for (int i = 1; i < txHistoryCount; i++) {
    TransactionRecord r = txHistory[i];
    int j = i;
    while (j > 0 && r.ts != 0 && txHistory[j - 1].ts > r.ts) {
      txHistory[j] = txHistory[j - 1];
      j--;
    }
    txHistory[j] = r;
  }
}

// Hapus transaksi ber-ts itu (salah catat, atau dibatalkan/di-refund); total ikut dikurangi
bool AppStorage::deleteTx(uint32_t ts) {
  if (ts == 0) return false;
  for (int i = txHistoryCount - 1; i >= 0; i--) {
    const TransactionRecord r = txHistory[i];
    if (r.ts != ts) continue;
    if (inCurrentMonth(r.ts)) {
      catSpent[catIndex(r.category)] -= r.amount;
      struct tm t;
      int day = toLocal(r.ts, t) ? t.tm_mday : currentDay;
      if (r.isSubscription) subSpent -= r.amount;
      else { dailySpentHistory[day] -= r.amount; budgetSpent -= r.amount; }
    }
    for (int j = i; j < txHistoryCount - 1; j++) txHistory[j] = txHistory[j + 1];
    txHistoryCount--;
    if (txHistoryCount > 0) lastTx = txHistory[txHistoryCount - 1];
    recalcToday();
    save();
    return true;
  }
  return false;
}

// Transaksi terbaru bernominal sama dalam 30 hari sebelum `ts` (target refund). 0 = tidak ada
uint32_t AppStorage::findRefundTarget(long amount, uint32_t ts) const {
  for (int i = txHistoryCount - 1; i >= 0; i--) {
    const TransactionRecord& r = txHistory[i];
    if (r.amount == amount && r.ts != 0 && r.ts <= ts && ts - r.ts <= 30UL * 86400) return r.ts;
  }
  return 0;
}

void AppStorage::setDaySpent(int day, long amount) {
  if (day < 1 || day > 31 || amount < 0) return;
  budgetSpent += amount - dailySpentHistory[day];
  dailySpentHistory[day] = amount;
  recalcToday();
  save();
}

bool AppStorage::recategorize(uint32_t ts, const char* category) {
  if (ts == 0) return false;
  for (int i = txHistoryCount - 1; i >= 0; i--) {
    TransactionRecord& r = txHistory[i];
    if (r.ts != ts) continue;
    // Langganan dihitung terpisah dari budget, jadi pindah ke/dari sana tidak didukung di sini
    if (inCurrentMonth(r.ts)) {
      catSpent[catIndex(r.category)] -= r.amount;
      catSpent[catIndex(category)] += r.amount;
    }
    strncpy(r.category, category, sizeof(r.category) - 1);
    r.category[sizeof(r.category) - 1] = '\0';
    if (i == txHistoryCount - 1) lastTx = r;
    save();
    return true;
  }
  return false;
}

bool AppStorage::editTx(uint32_t ts, long amount, const char* merchant, const char* category) {
  if (ts == 0 || amount <= 0) return false;
  for (int i = txHistoryCount - 1; i >= 0; i--) {
    TransactionRecord& r = txHistory[i];
    if (r.ts != ts) continue;
    // Pindah ke/dari Langganan juga memindahkan nominal antara budget dan subSpent
    bool newSub = catIndex(category) == CAT_LANGGANAN;
    if (inCurrentMonth(r.ts)) {
      catSpent[catIndex(r.category)] -= r.amount;
      catSpent[catIndex(category)] += amount;
      struct tm t;
      int day = toLocal(r.ts, t) ? t.tm_mday : currentDay;
      if (r.isSubscription) subSpent -= r.amount;
      else { dailySpentHistory[day] -= r.amount; budgetSpent -= r.amount; }
      if (newSub) subSpent += amount;
      else { dailySpentHistory[day] += amount; budgetSpent += amount; }
    }
    r.isSubscription = newSub;
    r.amount = amount;
    if (merchant && merchant[0]) {
      strncpy(r.merchant, merchant, sizeof(r.merchant) - 1);
      r.merchant[sizeof(r.merchant) - 1] = '\0';
    }
    strncpy(r.category, category, sizeof(r.category) - 1);
    r.category[sizeof(r.category) - 1] = '\0';
    if (i == txHistoryCount - 1) lastTx = r;
    recalcToday();
    save();
    return true;
  }
  return false;
}

void AppStorage::setBudgetTotal(long total) {
  if (total > 0) {
    budgetTotal = total;
    save();
  }
}

void AppStorage::resetMonth() {
  addToArchive(monthKey, budgetSpent, subSpent);
  budgetSpent = 0;
  subSpent = 0;
  memset(dailySpentHistory, 0, sizeof(dailySpentHistory));
  memset(catSpent, 0, sizeof(catSpent));
  recalcToday();
  save();
}

void AppStorage::wipeMonth() {
  budgetSpent = 0;
  subSpent = 0;
  memset(dailySpentHistory, 0, sizeof(dailySpentHistory));
  memset(catSpent, 0, sizeof(catSpent));
  txHistoryCount = 0;
  memset(&lastTx, 0, sizeof(lastTx));
  strncpy(lastTx.merchant, "Belum ada", sizeof(lastTx.merchant) - 1);
  recalcToday();
  save();
}

// ---------------------------------------------------------------- Langganan
static int32_t ymdOf(const struct tm& t) {
  return (t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday;
}

static long dayNumber(int32_t ymd) { // hari sejak epoch sipil (algoritma Howard Hinnant)
  int y = ymd / 10000, m = (ymd / 100) % 100, d = ymd % 100;
  y -= m <= 2;
  long era = (y >= 0 ? y : y - 399) / 400;
  long yoe = y - era * 400;
  long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

int AppStorage::daysBetween(int32_t a, int32_t b) {
  return (int)(dayNumber(b) - dayNumber(a));
}

int32_t AppStorage::addMonth(int32_t ymd) {
  static const int dim[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  int y = ymd / 10000, m = (ymd / 100) % 100, d = ymd % 100;
  if (++m > 12) { m = 1; y++; }
  int maxd = dim[m - 1] + (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0));
  if (d > maxd) d = maxd;
  return y * 10000 + m * 100 + d;
}

int32_t AppStorage::todayYmd() const {
  struct tm t;
  return localTime(t) ? ymdOf(t) : 0;
}

void AppStorage::setSub(const char* name, long amount, int32_t nextDue, const char* keyword, int32_t lastPaid) {
  int i = 0;
  while (i < subCount && strcasecmp(subs[i].name, name) != 0) i++;
  if (i == subCount) {
    if (subCount == MAX_SUBS) return;
    memset(&subs[subCount++], 0, sizeof(SubItem));
  }
  SubItem& s = subs[i];
  strncpy(s.name, name, sizeof(s.name) - 1);
  strncpy(s.keyword, keyword && keyword[0] ? keyword : name, sizeof(s.keyword) - 1);
  s.amount = amount;
  s.nextDue = nextDue;
  if (lastPaid >= 0) s.lastPaid = lastPaid; // -1 = biarkan
  save();
}

bool AppStorage::delSub(const char* name) {
  for (int i = 0; i < subCount; i++) {
    if (strcasecmp(subs[i].name, name) != 0) continue;
    memmove(subs + i, subs + i + 1, (subCount - i - 1) * sizeof(SubItem));
    subCount--;
    save();
    return true;
  }
  return false;
}

int AppStorage::paySubIfMatch(const char* merchant, long amount, uint32_t ts) {
  String m = merchant;
  m.toLowerCase();
  // Beberapa langganan bisa sama-sama ditagih lewat "Google Play" (dibayar pakai OVO),
  // jadi dari yang kata kuncinya cocok dipilih yang nominalnya PALING DEKAT.
  int best = -1;
  long bestDiff = 0;
  for (int i = 0; i < subCount; i++) {
    SubItem& s = subs[i];
    // Nominal harus mirip (+-15%): "Google" juga dipakai untuk top up game
    if (s.amount > 0 && (amount * 100 < s.amount * 85L || amount * 100 > s.amount * 115L)) continue;
    char kw[sizeof(s.keyword)];
    strncpy(kw, s.keyword, sizeof(kw));
    kw[sizeof(kw) - 1] = '\0';
    bool hit = false;
    for (char* tok = strtok(kw, "/"); tok && !hit; tok = strtok(nullptr, "/")) {
      String k = tok;
      k.toLowerCase();
      k.trim();
      if (k.length() && m.indexOf(k) >= 0) hit = true;
    }
    if (!hit) continue;
    long diff = s.amount > amount ? s.amount - amount : amount - s.amount;
    if (best < 0 || diff < bestDiff) {
      best = i;
      bestDiff = diff;
    }
  }
  if (best < 0) return -1;

  SubItem& s = subs[best];
  struct tm t;
  int32_t paid = toLocal(ts, t) ? ymdOf(t) : todayYmd();
  s.lastPaid = paid;
  s.amount = amount; // ikuti tagihan sebenarnya (kurs/pajak berubah)
  if (s.nextDue == 0) s.nextDue = paid;
  while (paid && s.nextDue <= addMonth(paid) && daysBetween(paid, s.nextDue) < 10) s.nextDue = addMonth(s.nextDue);
  save();
  return best;
}

long AppStorage::getRemainingBudget() const {
  return budgetTotal - budgetSpent;
}

int AppStorage::daysInMonth() const {
  static const int dim[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (monthKey == 0) return 30;
  int y = monthKey / 100, m = monthKey % 100;
  if (m < 1 || m > 12) return 30;
  if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
  return dim[m - 1];
}

long AppStorage::getDailyTarget() const {
  return budgetTotal / daysInMonth();
}

long AppStorage::getTodayAllowance() const {
  // Sisa budget di AWAL hari ini dibagi hari tersisa (termasuk hari ini)
  long remainingAtDayStart = budgetTotal - (budgetSpent - todaySpent);
  int daysLeft = daysInMonth() - currentDay + 1;
  if (daysLeft < 1) daysLeft = 1;
  return remainingAtDayStart > 0 ? remainingAtDayStart / daysLeft : 0;
}

long AppStorage::getSafeDailyBudget() const {
  return getTodayAllowance() - todaySpent;
}

long AppStorage::getProjection() const {
  if (currentDay < 1) return budgetSpent;
  return (long)((int64_t)budgetSpent * daysInMonth() / currentDay);
}

int AppStorage::getStreak() const {
  long target = getDailyTarget();
  int n = 0;
  for (int d = currentDay - 1; d >= 1; d--) {
    if (dailySpentHistory[d] > target) break;
    n++;
  }
  return n;
}

String AppStorage::getCSVData() const {
  String csv = "=== RIWAYAT TRANSAKSI ===\r\n";
  csv += "No,Waktu,Aplikasi,Merchant,Kategori,Tipe,Nominal (Rp)\r\n";
  for (int i = 0; i < txHistoryCount; i++) {
    const TransactionRecord& r = txHistory[i];
    char when[20] = "?";
    struct tm t;
    if (toLocal(r.ts, t)) strftime(when, sizeof(when), "%Y-%m-%d %H:%M", &t);
    csv += String(i + 1) + "," + when + ",";
    csv += String(r.app) + ",";
    csv += "\"" + String(r.merchant) + "\",";
    csv += String(r.category) + ",";
    csv += (r.isSubscription ? "Langganan App" : "Harian/Variabel") + String(",");
    csv += String(r.amount) + "\r\n";
  }

  csv += "\r\n=== REKAP HARIAN BULAN INI (" + String(monthKey) + ") ===\r\n";
  csv += "Tanggal,Total Pengeluaran (Rp)\r\n";
  for (int d = 1; d <= daysInMonth(); d++) {
    if (dailySpentHistory[d] > 0 || d <= currentDay) {
      csv += String(d) + "," + String(dailySpentHistory[d]) + "\r\n";
    }
  }

  csv += "\r\n=== KATEGORI BULAN INI ===\r\nKategori,Total (Rp)\r\n";
  for (int i = 0; i < NUM_CATS; i++) {
    if (catSpent[i] != 0) csv += String(CATEGORIES[i]) + "," + String(catSpent[i]) + "\r\n";
  }

  if (archiveCount > 0) {
    csv += "\r\n=== ARSIP BULANAN ===\r\nBulan,Pengeluaran,Langganan\r\n";
    for (int i = 0; i < archiveCount; i++) {
      csv += String(archive[i].monthKey) + "," + String(archive[i].spent) + "," + String(archive[i].subSpent) + "\r\n";
    }
  }
  return csv;
}
