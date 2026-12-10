#pragma once

// =====================================================================
//  ButtonManager.h
//  Liest die beiden Buttons des Waveshare ESP32-S3 Touch AMOLED 1.8:
//
//    Button 1 = BOOT   direkt an GPIO0 (aktiv LOW)
//    Button 2 = PWR    hängt am Power-Management-Chip AXP2101. Dessen Tastenereignisse
//                      (kurzer und langer Druck) werden per I2C abgefragt.
//
//  Es gibt zwei Ereignisse pro Button:
//    BUTTON_SHORT_PRESS  kurz gedrückt und wieder losgelassen
//    BUTTON_LONG_PRESS   länger gehalten (kommt einmalig, sobald die Haltezeit erreicht ist)
//
//  Benutzung (in loop(), mindestens alle 20 ms):
//    buttons.update();
//    ButtonEvent ev;
//    while (buttons.poll(ev)) { /* ev.button (1 oder 2), ev.type */ }
//
//  Hinweis zum PWR-Button: Die Haltezeit für "lang" legt der AXP2101 selbst fest
//  (werksseitig etwa 1 Sekunde). Beim BOOT-Button bestimmt sie setLongPressMs().
//  Wird PWR noch viel länger gehalten (werksseitig ca. 6 Sekunden), schaltet der AXP2101
//  das Board aus. Das ist eine Funktion des Chips, nicht dieses Codes.
// =====================================================================

#include <Arduino.h>
#include "pin_config.h"      // definiert XPOWERS_CHIP_AXP2101, muss vor XPowersLib.h stehen
#include <Wire.h>
#include <XPowersLib.h>

enum ButtonEventType { BUTTON_SHORT_PRESS, BUTTON_LONG_PRESS };

struct ButtonEvent {
  uint8_t         button;    // 1 = BOOT, 2 = PWR
  ButtonEventType type;
};

class ButtonManager {
public:
  static const uint8_t BUTTON_BOOT = 1;
  static const uint8_t BUTTON_PWR  = 2;

  // Haltezeit in Millisekunden, ab der ein Druck am BOOT-Button als "lang" gilt
  void setLongPressMs(uint32_t ms) { _longMs = ms; }

  // Richtet beide Buttons ein. Der I2C-Bus (Wire) muss schon laufen.
  // Rückgabe false = der AXP2101 hat nicht geantwortet (dann geht nur BOOT).
  bool begin(int bootPin = 0) {
    _bootPin = bootPin;
    pinMode(_bootPin, INPUT_PULLUP);

    // War der Button schon beim Start gedrückt, wird dieser Druck ignoriert (bis zum Loslassen)
    _bootRaw = _bootStable = (digitalRead(_bootPin) == LOW);
    _bootLongSent = true;
    _bootChangeMs = millis();

    _pwrOk = _pmu.begin(Wire, AXP2101_SLAVE_ADDRESS, IIC_SDA, IIC_SCL);
    if (_pwrOk) {
      _pmu.disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
      _pmu.clearIrqStatus();
      _pmu.enableIRQ(XPOWERS_AXP2101_PKEY_SHORT_IRQ | XPOWERS_AXP2101_PKEY_LONG_IRQ);
    }
    return _pwrOk;
  }

  // In loop() aufrufen
  void update() {
    const uint32_t now = millis();
    updateBoot(now);
    if (_pwrOk && (now - _lastPmuMs) >= PMU_POLL_MS) {
      _lastPmuMs = now;
      pollPmu();
    }
  }

  // Holt das nächste Ereignis ab. Rückgabe false = keins mehr da.
  bool poll(ButtonEvent &ev) {
    if (_qCount == 0) return false;
    ev = _queue[_qTail];
    _qTail = (_qTail + 1) % QUEUE_SIZE;
    _qCount--;
    return true;
  }

  static const char *name(uint8_t button) { return (button == BUTTON_BOOT) ? "BOOT" : "PWR"; }

private:
  static const uint32_t DEBOUNCE_MS  = 30;    // so lange muss der BOOT-Pegel stabil sein
  static const uint32_t PMU_POLL_MS  = 20;    // so oft wird der AXP2101 abgefragt
  static const int      QUEUE_SIZE   = 8;

  XPowersAXP2101 _pmu;
  bool     _pwrOk = false;
  uint32_t _lastPmuMs = 0;

  int      _bootPin = 0;
  uint32_t _longMs = 1000;
  bool     _bootRaw = false;          // gerade gelesener Zustand (true = gedrückt)
  bool     _bootStable = false;       // entprellter Zustand
  bool     _bootLongSent = false;     // "lang" wurde für diesen Druck schon gemeldet
  uint32_t _bootChangeMs = 0;         // Zeitpunkt der letzten Pegeländerung
  uint32_t _bootDownMs = 0;           // Zeitpunkt, ab dem der Button als gedrückt gilt

  ButtonEvent _queue[QUEUE_SIZE];
  int _qHead = 0, _qTail = 0, _qCount = 0;

  void push(uint8_t button, ButtonEventType type) {
    if (_qCount >= QUEUE_SIZE) return;           // voll: neues Ereignis verwerfen
    _queue[_qHead].button = button;
    _queue[_qHead].type = type;
    _qHead = (_qHead + 1) % QUEUE_SIZE;
    _qCount++;
  }

  void updateBoot(uint32_t now) {
    bool raw = (digitalRead(_bootPin) == LOW);   // aktiv LOW
    if (raw != _bootRaw) {                       // Pegel hat gewechselt: Entprellzeit neu starten
      _bootRaw = raw;
      _bootChangeMs = now;
    }
    if (raw != _bootStable && (now - _bootChangeMs) >= DEBOUNCE_MS) {
      _bootStable = raw;
      if (raw) {                                 // gedrückt
        _bootDownMs = _bootChangeMs;
        _bootLongSent = false;
      } else if (!_bootLongSent) {               // losgelassen, ohne dass "lang" schon gemeldet wurde
        push(BUTTON_BOOT, BUTTON_SHORT_PRESS);
      }
    }
    if (_bootStable && !_bootLongSent && (now - _bootDownMs) >= _longMs) {
      _bootLongSent = true;                      // gehalten: sofort melden, nicht erst beim Loslassen
      push(BUTTON_BOOT, BUTTON_LONG_PRESS);
    }
  }

  void pollPmu() {
    _pmu.getIrqStatus();                         // Status-Register des AXP2101 lesen
    if (_pmu.isPekeyShortPressIrq()) push(BUTTON_PWR, BUTTON_SHORT_PRESS);
    if (_pmu.isPekeyLongPressIrq())  push(BUTTON_PWR, BUTTON_LONG_PRESS);
    _pmu.clearIrqStatus();                       // danach immer löschen, sonst kommen keine neuen Ereignisse
  }
};
