#pragma once

// =====================================================================
//  DischargeLog.h
//  Misst, wie schnell sich der Akku entlädt, solange KEIN USB-Kabel steckt, und schätzt
//  daraus den mittleren Stromverbrauch. So lässt sich der Verbrauch im Sleep prüfen, ohne
//  dass das Kabel (und damit das Laden) die Messung stört.
//
//  Ein Messzeitraum läuft, solange ein Akku da ist, kein USB steckt und sich der Modus
//  (Sleep oder Betrieb) nicht ändert. Er endet, sobald USB angesteckt wird, der Modus
//  wechselt oder der Akku fehlt. Dann wird das Ergebnis gespeichert.
//
//  Die Schätzung nutzt die Änderung des Ladestands in Prozent und die Akku-Kapazität:
//      Strom = (Prozent-Änderung / 100) * Kapazität / Dauer in Stunden
//  Der Ladestand hat nur 1 % Auflösung (bei 310 mAh sind das 3,1 mAh). Je länger der Zeitraum,
//  desto genauer: Plane mindestens eine halbe Stunde, besser mehrere Stunden, ein.
//
//  Benutzung (jedes Mal, wenn der Akku gelesen wurde):
//    dischargeLog.setCapacityMah(310);
//    if (dischargeLog.update(info, sleeping, millis())) { DischargeLog::print(USBSerial, dischargeLog.latest()); }
// =====================================================================

#include <Arduino.h>
#include "BatteryManager.h"      // für BatteryInfo und displayPercent()

struct DischargeResult {
  bool     valid = false;
  bool     sleeping = false;        // Messung im Sleep (true) oder im Betrieb (false)
  uint32_t durationS = 0;           // Dauer ohne USB in Sekunden
  int      percentStart = -1, percentEnd = -1;
  int      mvStart = 0, mvEnd = 0;  // Akku-Spannung in mV
  float    mA = -1.0f;              // geschätzter mittlerer Strom (-1 = nicht bestimmbar)
  float    mAUpper = -1.0f;         // wenn sich der Ladestand nicht geändert hat: Obergrenze
};

class DischargeLog {
public:
  // Kapazität des Akkus in mAh (zum Umrechnen von Prozent in Strom)
  void setCapacityMah(float mah) { if (mah > 1.0f) _capacity = mah; }

  // Kürzere Zeiträume werden nicht ausgewertet (Standard 120 Sekunden)
  void setMinDurationS(uint32_t s) { _minS = s; }

  // Mit den aktuellen Akku-Werten aufrufen. sleeping = ist das Board gerade im Sleep?
  // Rückgabe true = ein Messzeitraum ist zu Ende gegangen, das Ergebnis steht in latest().
  bool update(const BatteryInfo &i, bool sleeping, uint32_t nowMs) {
    const bool onBattery = i.present && !i.usbPresent;
    bool finished = false;

    if (_active && (!onBattery || sleeping != _mode)) {
      finished = finish();                         // der Zeitraum endet (mit den letzten Werten ohne USB)
      _active = false;
    }

    if (onBattery) {
      const int pct = BatteryManager::displayPercent(i);
      if (!_active) {
        _active = true;
        _mode = sleeping;
        _startMs = nowMs;
        _startPct = pct;
        _startMv = i.voltageMv;
      }
      _lastMs = nowMs;
      _lastPct = pct;
      _lastMv = i.voltageMv;
    }
    return finished;
  }

  const DischargeResult &latest()     const { return _latest; }
  const DischargeResult &lastSleep()  const { return _sleep; }
  const DischargeResult &lastActive() const { return _awake; }

  // Läuft gerade ein Messzeitraum (ohne USB)? Wie lange schon (in Sekunden)?
  bool     running() const { return _active; }
  uint32_t runningS(uint32_t nowMs) const { return _active ? (nowMs - _startMs) / 1000UL : 0; }

  // Eine Zeile Text, z. B.:
  //  Entladung im Sleep ohne USB: 47 min, 60 % -> 58 % (3.89 V -> 3.86 V), ca. 7.9 mA
  static void print(Print &out, const DischargeResult &r) {
    if (!r.valid) return;
    const char *mode = r.sleeping ? "im Sleep" : "im Betrieb";
    char dur[24];
    if (r.durationS >= 3600) snprintf(dur, sizeof(dur), "%u h %u min", (unsigned)(r.durationS / 3600), (unsigned)((r.durationS % 3600) / 60));
    else                     snprintf(dur, sizeof(dur), "%u min", (unsigned)((r.durationS + 30) / 60));
    if (r.mA >= 0.0f) {
      out.printf("Entladung %s ohne USB: %s, %d %% -> %d %% (%.2f V -> %.2f V), ca. %.1f mA\n",
                 mode, dur, r.percentStart, r.percentEnd, r.mvStart / 1000.0f, r.mvEnd / 1000.0f, r.mA);
    } else {
      out.printf("Entladung %s ohne USB: %s, Ladestand unveraendert bei %d %% (%.2f V -> %.2f V), unter ca. %.1f mA\n",
                 mode, dur, r.percentEnd, r.mvStart / 1000.0f, r.mvEnd / 1000.0f, r.mAUpper);
    }
  }

private:
  float    _capacity = 310.0f;
  uint32_t _minS = 120;

  bool     _active = false;
  bool     _mode = false;                // Modus des laufenden Zeitraums (true = Sleep)
  uint32_t _startMs = 0, _lastMs = 0;
  int      _startPct = -1, _lastPct = -1;
  int      _startMv = 0, _lastMv = 0;

  DischargeResult _latest, _sleep, _awake;

  // Beendet den laufenden Zeitraum und speichert das Ergebnis (Rückgabe false = zu kurz)
  bool finish() {
    const uint32_t durS = (_lastMs - _startMs) / 1000UL;
    if (durS < _minS) return false;

    DischargeResult r;
    r.valid = true;
    r.sleeping = _mode;
    r.durationS = durS;
    r.percentStart = _startPct;
    r.percentEnd = _lastPct;
    r.mvStart = _startMv;
    r.mvEnd = _lastMv;

    const float hours = (float)durS / 3600.0f;
    const int dPct = _startPct - _lastPct;
    if (_startPct >= 0 && _lastPct >= 0 && dPct > 0) {
      r.mA = (float)dPct / 100.0f * _capacity / hours;
    } else {
      r.mA = -1.0f;
      r.mAUpper = 0.01f * _capacity / hours;       // weniger als 1 % Änderung
    }

    _latest = r;
    if (_mode) _sleep = r; else _awake = r;
    return true;
  }
};
