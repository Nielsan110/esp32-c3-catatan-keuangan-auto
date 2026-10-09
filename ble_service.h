#pragma once
#include <Arduino.h>

class BleManager {
public:
  bool connected;

  void begin();
  void update();
  String detectCategoryFromMerchant(const String& merchant);
};

extern BleManager BLE;

// Proses satu baris (transaksi "App|Nominal|..." atau perintah TIME|, EDIT_TX|, ...)
void bleProcessLine(String line);
// Proses baris BLE yang mengantre (panggil di loop())
void bleProcessQueued();
