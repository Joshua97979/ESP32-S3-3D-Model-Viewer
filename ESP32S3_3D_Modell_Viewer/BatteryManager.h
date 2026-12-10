#pragma once

// =====================================================================
//  BatteryManager.h
//  Liest den Akku-Zustand vom Power-Management-Chip AXP2101 aus:
//    - Ladestand in Prozent (laut Chip) und eine Schätzung aus der Spannung
//    - Akku-Spannung, ob geladen wird, Ladephase
//    - USB-Spannung (VBUS) und Systemspannung
//    - die eingestellten Lade-Werte (Ladestrom und Ladeziel)
//
//  Benutzung:
//    BatteryManager battery;
//    battery.setChargeCurrentMa(150);   // optional, vor begin(): Ladestrom einstellen
//    battery.setChargeTargetMv(4200);   // optional, vor begin(): Ladeziel einstellen
//    battery.begin();                   // Wire muss schon laufen
//    ...
//    battery.printStatus(USBSerial);    // eine Zeile, z. B. jede Sekunde
//
//  Zu den Prozenten: Der AXP2101 schätzt den Ladestand. Bei einem kleinen Akku (hier
//  310 mAh) kann diese Schätzung am Anfang ungenau sein. Zum Vergleich wird deshalb eine
//  einfache Schätzung aus der Spannung mit ausgegeben. Die ist nur im Ruhezustand ohne
//  USB aussagekräftig, beim Laden liegt die Spannung höher.
// =====================================================================

#include <Arduino.h>
#include "pin_config.h"      // definiert XPOWERS_CHIP_AXP2101, muss vor XPowersLib.h stehen
#include <Wire.h>
#include <XPowersLib.h>

struct BatteryInfo {
  bool     present = false;       // Akku angeschlossen
  int      percent = -1;          // Ladestand laut AXP2101 (0..100), -1 = unbekannt
  int      percentFromVoltage = -1;   // grobe Schätzung aus der Spannung
  uint16_t voltageMv = 0;         // Akku-Spannung in mV
  bool     charging = false;      // lädt gerade
  bool     discharging = false;   // Akku versorgt das Board
  bool     usbPresent = false;    // USB-Spannung vorhanden
  uint16_t vbusMv = 0;            // USB-Spannung in mV
  uint16_t systemMv = 0;          // Systemspannung in mV
  int      phase = -1;            // Ladephase 0..5 (siehe phaseName)
  int      chargeCurrentMa = -1;  // eingestellter Ladestrom
  int      chargeTargetMv = 0;    // eingestelltes Ladeziel (0 = unbekannt)
  int      vbusLimitMa = -1;      // eingestellte Grenze für den Strom aus USB (-1 = unbekannt)
  bool     trendValid = false;    // gibt es einen Spannungs-Trend? (wird vom Programm eingetragen)
  float    trendMvPerMin = 0.0f;  // Änderung der Akku-Spannung in mV pro Minute (Plus = steigt, Minus = fällt)
};

// Verfolgt die Akku-Spannung über die letzten ca. 2,5 Minuten und liefert die Änderung in mV pro
// Minute. Beim Laden muss die Spannung steigen. Fällt sie trotzdem, bekommt der Akku weniger Strom,
// als das Board verbraucht. Ändert sich der Zustand (USB, Laden, Sleep), beginnt die Messung neu.
class VoltageTrend {
public:
  // Mit jeder Messung aufrufen. state kodiert den Zustand (z. B. USB, Laden, Sleep als Bits).
  void add(uint32_t nowMs, uint16_t mv, int state) {
    if (_n > 0 && state != _state) reset();
    _state = state;
    if (_n > 0 && (nowMs - _t[(_head + SIZE - 1) % SIZE]) < SPACING_MS) return;   // höchstens alle 5 s speichern
    _t[_head] = nowMs;
    _v[_head] = mv;
    _head = (_head + 1) % SIZE;
    if (_n < SIZE) _n++;
  }

  void reset() { _n = 0; _head = 0; }

  // Änderung in mV pro Minute. Rückgabe false = noch zu wenig Daten (weniger als 60 Sekunden).
  bool mvPerMin(float &out) const {
    if (_n < 14) return false;                            // 14 Werte im 5-s-Abstand = 65 s
    const int k = 3;                                      // Mittel aus je 3 Werten gegen Rauschen
    float vOld = 0, tOld = 0, vNew = 0, tNew = 0;
    for (int i = 0; i < k; i++) {
      const int io = (_head + SIZE - _n + i) % SIZE;      // älteste Werte
      const int in = (_head + SIZE - 1 - i) % SIZE;       // neueste Werte
      vOld += _v[io]; tOld += (float)(_t[io] - _t[(_head + SIZE - _n) % SIZE]);
      vNew += _v[in]; tNew += (float)(_t[in] - _t[(_head + SIZE - _n) % SIZE]);
    }
    vOld /= k; tOld /= k; vNew /= k; tNew /= k;
    const float minutes = (tNew - tOld) / 60000.0f;
    if (minutes < 0.5f) return false;
    out = (vNew - vOld) / minutes;
    return true;
  }

private:
  static const int SIZE = 30;                             // 30 Werte x 5 s = 150 s
  static const uint32_t SPACING_MS = 5000;
  uint32_t _t[SIZE];
  uint16_t _v[SIZE];
  int _head = 0, _n = 0, _state = 0;
};

class BatteryManager {
public:
  // Ladestrom in mA einstellen (0 = nicht verändern). Gültige Stufen: 25 bis 200 mA in 25er-Schritten,
  // darüber 300 bis 1000 mA in 100er-Schritten. Andere Werte werden nach unten gerundet.
  // Faustregel für Lithium-Akkus: höchstens 0,5 C, bei 310 mAh also etwa 150 mA.
  void setChargeCurrentMa(uint16_t ma) { _wantCurrentMa = ma; }

  // Ladeziel in mV einstellen (0 = nicht verändern): 4000, 4100, 4200, 4350 oder 4400.
  // Für normale 3,7-V-Lithium-Akkus gilt 4200.
  void setChargeTargetMv(uint16_t mv) { _wantTargetMv = mv; }

  // Grenze für den Strom, den das Board aus USB zieht, in mA (0 = nicht verändern). Gültig: 100, 500,
  // 900, 1000, 1500, 2000 (nach unten gerundet). Übersteigt der Verbrauch (Board plus Laden) diese
  // Grenze, wird zuerst der Ladestrom gedrosselt und dann der Akku mit herangezogen. Wähle nicht
  // mehr, als dein USB-Anschluss liefern kann (Computer-Port meist 500 mA, gutes Netzteil 1000 bis 2000 mA).
  void setVbusLimitMa(uint16_t ma) { _wantVbusMa = ma; }

  // Richtet die Messung ein. Rückgabe false = AXP2101 hat nicht geantwortet.
  bool begin() {
    _ok = _pmu.begin(Wire, AXP2101_SLAVE_ADDRESS, IIC_SDA, IIC_SCL);
    if (!_ok) return false;

    _pmu.enableBattDetection();
    _pmu.enableVbusVoltageMeasure();
    _pmu.enableBattVoltageMeasure();
    _pmu.enableSystemVoltageMeasure();

    if (_wantCurrentMa > 0) _pmu.setChargerConstantCurr(encodeChargeCurrent(_wantCurrentMa));
    if (_wantVbusMa > 0) {
      const int vc = encodeVbusLimit(_wantVbusMa);
      if (vc >= 0) _pmu.setVbusCurrentLimit((uint8_t)vc);
    }
    const int target = encodeChargeTarget(_wantTargetMv);
    if (_wantTargetMv > 0 && target > 0) _pmu.setChargeTargetVoltage((uint8_t)target);
    return true;
  }

  bool isReady() const { return _ok; }

  // Schaltet das Board ganz aus (der AXP2101 trennt alle Spannungen). Eingeschaltet wird es
  // wieder mit dem PWR-Button (oder durch Anstecken von USB). Das Board startet dann neu.
  void powerOff() { if (_ok) _pmu.shutdown(); }

  // Liest alle Werte. Rückgabe false = AXP2101 nicht erreichbar.
  bool read(BatteryInfo &i) {
    if (!_ok) return false;
    i.present     = _pmu.isBatteryConnect();
    i.voltageMv   = i.present ? _pmu.getBattVoltage() : 0;
    i.percent     = i.present ? _pmu.getBatteryPercent() : -1;
    i.percentFromVoltage = i.present ? percentFromVoltage(i.voltageMv) : -1;
    i.charging    = _pmu.isCharging();
    i.discharging = _pmu.isDischarge();
    i.usbPresent  = _pmu.isVbusIn();
    i.vbusMv      = i.usbPresent ? _pmu.getVbusVoltage() : 0;
    i.systemMv    = _pmu.getSystemVoltage();
    i.phase       = (int)_pmu.getChargerStatus();
    i.chargeCurrentMa = decodeChargeCurrent(_pmu.getChargerConstantCurr());
    i.chargeTargetMv  = decodeChargeTarget(_pmu.getChargeTargetVoltage());
    i.vbusLimitMa     = decodeVbusLimit(_pmu.getVbusCurrentLimit());
    return true;
  }

  // Gibt die Lade-Einstellungen einmal aus (zum Beispiel beim Start)
  void printSettings(Print &out) {
    BatteryInfo i;
    if (!read(i)) { out.println("Akku: AXP2101 nicht erreichbar"); return; }
    out.printf("Akku-Ladeeinstellung: Ladestrom %d mA, Ladeziel %.2f V, USB-Grenze %d mA\n",
               i.chargeCurrentMa, i.chargeTargetMv / 1000.0f, i.vbusLimitMa);
    if (i.chargeTargetMv != 4200) {
      out.println("Hinweis: Das Ladeziel ist nicht 4,20 V. Fuer eine normale 3,7-V-Lithium-Zelle sollte es 4,20 V sein.");
    }
  }

  // Liest die Werte und gibt eine Zeile aus, z. B.:
  //  Akku: 87 % [Lädt] 4.05 V | Konstantstrom | USB ja (5.02 V) | System 4.95 V | Ladung 150 mA bis 4.20 V | aus Spannung: 83 %
  void printStatus(Print &out) {
    BatteryInfo i;
    if (!read(i)) { out.println("Akku: AXP2101 nicht erreichbar"); return; }
    printInfo(out, i);
  }

  // Gibt bereits gelesene Werte als eine Zeile aus (wie printStatus, ohne noch einmal zu lesen)
  void printInfo(Print &out, const BatteryInfo &i) {
    char usb[24];
    if (i.usbPresent) snprintf(usb, sizeof(usb), "ja (%.2f V)", i.vbusMv / 1000.0f);
    else              snprintf(usb, sizeof(usb), "nein");

    if (!i.present) {
      out.printf("Akku: nicht erkannt [kein Akku] | USB %s | System %.2f V\n", usb, i.systemMv / 1000.0f);
      return;
    }

    char pct[16];
    if (i.percent >= 0) snprintf(pct, sizeof(pct), "%d %%", i.percent);
    else                snprintf(pct, sizeof(pct), "? %%");

    out.printf("Akku: %s [%s] %.2f V | %s | USB %s | System %.2f V | Ladung %d mA bis %.2f V | aus Spannung: %d %%",
               pct, statusText(i), i.voltageMv / 1000.0f, phaseName(i.phase),
               usb, i.systemMv / 1000.0f,
               i.chargeCurrentMa, i.chargeTargetMv / 1000.0f, i.percentFromVoltage);
    if (i.trendValid) {
      out.printf(" | Trend %+.1f mV/min", i.trendMvPerMin);
      if (i.charging && i.trendMvPerMin < -1.0f) out.printf(" ACHTUNG: Spannung faellt trotz Laden");
    }
    out.println("");
  }

  // ---------------------------------------------------------------
  //  Hilfsfunktionen (auch einzeln nutzbar)
  // ---------------------------------------------------------------

  // Prozentwert für Anzeigen: der des AXP2101, ersatzweise die Schätzung aus der Spannung.
  // -1 = kein Akku oder unbekannt.
  static int displayPercent(const BatteryInfo &i) {
    if (!i.present) return -1;
    if (i.percent >= 0) return i.percent > 100 ? 100 : i.percent;
    return i.percentFromVoltage;
  }

  // Kurzer Status: Lädt / Voll / Entlädt / Standby
  static const char *statusText(const BatteryInfo &i) {
    if (!i.present)  return "kein Akku";
    if (i.charging)  return "L\xC3\xA4" "dt";            // "Lädt" (UTF-8)
    if (i.usbPresent && i.phase == 4) return "Voll";
    if (i.discharging) return "Entl\xC3\xA4" "dt";       // "Entlädt" (UTF-8)
    return "Standby";
  }

  // Ladephase des AXP2101 (Werte 0 bis 5)
  static const char *phaseName(int phase) {
    switch (phase) {
      case 0:  return "Vorladen (sehr leer)";
      case 1:  return "Vorladen";
      case 2:  return "Konstantstrom";
      case 3:  return "Konstantspannung";
      case 4:  return "Laden fertig";
      case 5:  return "nicht am Laden";
      default: return "Phase ?";
    }
  }

  // Grobe Ladestandschätzung aus der Ruhespannung einer Lithium-Zelle (in mV)
  static int percentFromVoltage(uint16_t mv) {
    static const uint16_t V[] = { 3270, 3610, 3690, 3710, 3730, 3750, 3770, 3790, 3800, 3820,
                                  3840, 3850, 3870, 3910, 3950, 3980, 4020, 4080, 4110, 4150, 4200 };
    const int n = (int)(sizeof(V) / sizeof(V[0]));       // Stützstellen im 5-%-Raster
    if (mv <= V[0]) return 0;
    if (mv >= V[n - 1]) return 100;
    for (int k = 1; k < n; k++) {
      if (mv <= V[k]) {
        const float frac = (float)(mv - V[k - 1]) / (float)(V[k] - V[k - 1]);
        return (int)((k - 1) * 5 + frac * 5 + 0.5f);
      }
    }
    return 100;
  }

  // Ladestrom: mA -> Registerwert des AXP2101 (nach unten gerundet) und zurück
  static uint8_t encodeChargeCurrent(uint16_t ma) {
    if (ma >= 300) { uint16_t c = ma / 100 + 6; return (uint8_t)(c > 16 ? 16 : c); }
    uint16_t c = ma / 25;
    return (uint8_t)(c > 8 ? 8 : c);
  }
  static int decodeChargeCurrent(uint8_t code) {
    if (code <= 8)  return code * 25;
    if (code <= 16) return (code - 6) * 100;
    return -1;
  }

  // USB-Strom-Grenze: mA -> Registerwert des AXP2101 (-1 = ungültig, nach unten gerundet) und zurück
  static int encodeVbusLimit(uint16_t ma) {
    if (ma >= 2000) return 5;
    if (ma >= 1500) return 4;
    if (ma >= 1000) return 3;
    if (ma >= 900)  return 2;
    if (ma >= 500)  return 1;
    if (ma >= 100)  return 0;
    return -1;
  }
  static int decodeVbusLimit(uint8_t code) {
    static const int mA[] = { 100, 500, 900, 1000, 1500, 2000 };
    return (code < 6) ? mA[code] : -1;                    // größere Werte gibt es bei neueren Chips, hier unbekannt
  }

  // Ladeziel: mV -> Registerwert (0 = ungültig) und zurück
  static int encodeChargeTarget(uint16_t mv) {
    switch (mv) { case 4000: return 1; case 4100: return 2; case 4200: return 3; case 4350: return 4; case 4400: return 5; default: return 0; }
  }
  static int decodeChargeTarget(uint8_t code) {
    switch (code) { case 1: return 4000; case 2: return 4100; case 3: return 4200; case 4: return 4350; case 5: return 4400; default: return 0; }
  }

private:
  XPowersAXP2101 _pmu;
  bool     _ok = false;
  uint16_t _wantCurrentMa = 0;
  uint16_t _wantTargetMv = 0;
  uint16_t _wantVbusMa = 0;
};
