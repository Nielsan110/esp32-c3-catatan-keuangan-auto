#pragma once
#include <Arduino.h>

#define MAX_TX_HISTORY 40
#define MAX_MONTH_ARCHIVE 12

// Kategori tetap; total per kategori disimpan per bulan. Nama dipakai juga oleh
// ble_service (tebak kategori) dan popup konfirmasi.
// Urutan = urutan pilih di popup (L/R). Total disimpan per NAMA, jadi urutan bebas diubah.
#define NUM_CATS 8
extern const char* const CATEGORIES[NUM_CATS]; // Makan, Belanja, Bensin, Top Up, Tunai, Kesehatan, Langganan, Lainnya
#define CAT_TUNAI 4
#define CAT_LANGGANAN 6
#define CAT_LAINNYA 7

struct TransactionRecord {
  uint32_t ts;         // Epoch UTC (detik); 0 = waktu tidak diketahui (data sebelum model v2)
  char app[12];
  char merchant[24];
  char category[12];
  int32_t amount;
  bool isSubscription; // True jika langganan app (tidak memotong budget bulanan)
};

// Langganan berulang (Claude, ChatGPT, ...). Dikenali dari kata kunci merchant + nominal (+-15%).
#define MAX_SUBS 8
struct SubItem {
  char name[14];
  char keyword[24];   // Dipisah '/': "claude/anthropic"
  int32_t amount;     // Perkiraan tagihan (termasuk pajak)
  int32_t nextDue;    // yyyymmdd tagihan berikutnya
  int32_t lastPaid;   // yyyymmdd terakhir terbayar (0 = belum)
};

struct MonthArchive {
  int32_t monthKey;    // yyyymm, mis. 202610
  int32_t spent;
  int32_t subSpent;
};

class AppStorage {
public:
  long budgetTotal;       // Budget bulanan (default Rp 2.000.000)
  long budgetSpent;       // Pengeluaran variabel BULAN INI
  long subSpent;          // Langganan aplikasi BULAN INI (di luar budget)
  long todaySpent;        // = dailySpentHistory[currentDay]
  int currentDay;         // 1..31 (tanggal lokal WIB)
  int32_t monthKey;       // yyyymm bulan yang sedang berjalan; 0 = belum diketahui
  bool timeValid;         // Jam sudah disinkron dari HP sejak boot

  long dailySpentHistory[32]; // Pengeluaran per tanggal, KHUSUS bulan berjalan
  long catSpent[NUM_CATS];    // Pengeluaran per kategori, KHUSUS bulan berjalan

  TransactionRecord lastTx;
  TransactionRecord txHistory[MAX_TX_HISTORY]; // Urut lama -> baru
  int txHistoryCount;

  MonthArchive archive[MAX_MONTH_ARCHIVE];     // Urut lama -> baru
  int archiveCount;

  SubItem subs[MAX_SUBS];
  int subCount;

  void begin();
  void save();

  // Jam: HP mengirim epoch UTC; ESP menjalankan jam sendiri dalam WIB.
  void setTime(uint32_t epochUtc);
  // Panggil di loop(): cek ganti menit/hari/bulan. true = layar perlu digambar ulang.
  bool tick();

  void addExpense(long amount, const char* app, const char* merchant, const char* category, bool isSub, uint32_t ts = 0);
  void setDaySpent(int day, long amount); // Koreksi manual satu tanggal
  bool recategorize(uint32_t ts, const char* category); // Ganti kategori transaksi ber-ts itu
  // Ganti nominal/merchant/kategori transaksi ber-ts itu; total harian, bulan & kategori ikut disesuaikan
  bool editTx(uint32_t ts, long amount, const char* merchant, const char* category);
  bool deleteTx(uint32_t ts);
  uint32_t findRefundTarget(long amount, uint32_t ts) const;
  void setBudgetTotal(long total);
  void resetMonth();
  void wipeMonth(); // Hapus data bulan ini + riwayat TANPA arsip (untuk impor ulang dari mutasi)

  // Langganan: SUB_SET menambah/memperbarui menurut nama, SUB_DEL menghapus
  void setSub(const char* name, long amount, int32_t nextDue, const char* keyword, int32_t lastPaid = -1);
  bool delSub(const char* name);
  // Cocokkan transaksi ke langganan; bila cocok tanggal tagihan maju sebulan. -1 = bukan langganan
  int paySubIfMatch(const char* merchant, long amount, uint32_t ts);
  int32_t todayYmd() const;            // 0 bila jam belum valid
  static int daysBetween(int32_t ymdA, int32_t ymdB); // b - a
  static int32_t addMonth(int32_t ymd);

  long getRemainingBudget() const;
  long getDailyTarget() const;     // Budget / jumlah hari bulan ini
  long getSafeDailyBudget() const; // Sisa jatah HARI INI (boleh negatif)
  long getTodayAllowance() const;  // Jatah hari ini (sebelum dikurangi pemakaian)
  long getProjection() const;      // Perkiraan total akhir bulan dengan laju sekarang
  int getStreak() const;           // Hari berturut-turut (s.d. kemarin) di bawah target harian
  int daysInMonth() const;
  bool localTime(struct tm& out) const; // false bila jam belum valid
  static int catIndex(const char* name);
  String getCSVData() const;

private:
  int lastMinute;
  void load();
  void initFresh();
  void sortHistory(); // Urutkan riwayat menurut waktu transaksi (ts 0 tetap di depan)
  bool inCurrentMonth(uint32_t ts) const;
  void rollMonth(int32_t newKey);
  void addToArchive(int32_t key, long spent, long sub);
  void recalcToday();
};

extern AppStorage Storage;
