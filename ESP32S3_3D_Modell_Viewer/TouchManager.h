#pragma once

// =====================================================================
//  TouchManager.h
//  Liest den Touch-Controller CST820 (Waveshare ESP32-S3 AMOLED 1.8, V2)
//  per I2C aus. Die Register entsprechen deinem funktionierenden TouchTest:
//  ab Register 0x02 kommen 5 Byte: Anzahl Finger, X (hoch/tief), Y (hoch/tief).
//
//  Voraussetzung: Wire.begin(IIC_SDA, IIC_SCL) wurde bereits aufgerufen.
//  Nur aus loop() verwenden (derselbe I2C-Bus wird auch vom Rest genutzt).
//
//  Beispiel:
//    TouchManager touch;
//    touch.begin(0x15, TP_INT);
//    ...
//    int x, y;
//    if (touch.read(x, y)) { /* Finger liegt auf, bei (x, y) */ }
// =====================================================================

#include <Arduino.h>
#include <Wire.h>

class TouchManager {
public:
  // i2cAddr: 0x15 beim CST820. intPin ist optional (wird nur als Eingang gesetzt,
  // abgefragt wird per Polling).
  // Rückgabe false heißt nur: der Controller hat jetzt nicht geantwortet. Das kann auch
  // bedeuten, dass er im Ruhemodus schläft, dann ist es kein Fehler.
  bool begin(uint8_t i2cAddr = 0x15, int intPin = -1) {
    _addr = i2cAddr;
    if (intPin >= 0) pinMode(intPin, INPUT_PULLUP);
    Wire.beginTransmission(_addr);
    return Wire.endTransmission() == 0;
  }

  // Fragt den Touch-Controller ab. Rückgabe true = ein Finger liegt auf, x/y gesetzt.
  // Einzelne I2C-Fehler werden überbrückt; erst mehrere Fehler in Folge
  // gelten als "Finger abgehoben".
  bool read(int &x, int &y) {
    Wire.beginTransmission(_addr);
    Wire.write((uint8_t)0x02);   // Startregister: Anzahl Finger, dann X/Y
    bool ok = (Wire.endTransmission(false) == 0) &&
              (Wire.requestFrom((int)_addr, 5) == 5);

    if (!ok) {
      if (_fails < FAIL_LIMIT) _fails++;
      if (_fails >= FAIL_LIMIT) _down = false;
      x = _x;
      y = _y;
      return _down;
    }
    _fails = 0;

    uint8_t points = Wire.read();
    uint8_t xH = Wire.read();
    uint8_t xL = Wire.read();
    uint8_t yH = Wire.read();
    uint8_t yL = Wire.read();

    if (points == 0 || points >= 5) {   // kein (gültiger) Finger
      _down = false;
      x = _x;
      y = _y;
      return false;
    }

    _x = ((xH & 0x0F) << 8) | xL;
    _y = ((yH & 0x0F) << 8) | yL;
    _down = true;
    x = _x;
    y = _y;
    return true;
  }

  bool isDown() const { return _down; }

private:
  static const uint8_t FAIL_LIMIT = 5;   // so viele Fehler in Folge = Finger weg

  uint8_t _addr  = 0x15;
  bool    _down  = false;
  int     _x     = 0;
  int     _y     = 0;
  uint8_t _fails = 0;
};
