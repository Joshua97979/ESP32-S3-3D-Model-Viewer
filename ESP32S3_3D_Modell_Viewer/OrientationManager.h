#pragma once

// =====================================================================
//  OrientationManager.h
//  Erkennt mit dem Beschleunigungssensor QMI8658 des Boards, ob es aufrecht
//  (Up) oder über Kopf (Down) gehalten wird, wie bei einem Handy.
//
//  Der Sensor wird direkt per I2C angesprochen (Adresse 0x6B, ersatzweise 0x6A,
//  geprüft über das Kennungs-Register 0x00 = 0x05). Es ist keine zusätzliche
//  Bibliothek nötig. Gemessen wird nur der Beschleunigungssensor.
//
//  Wie wird entschieden?
//    - Die Schwerkraft wird entlang der "senkrechten" Achse des Displays gemessen
//      (setVerticalAxis). Ist sie klar positiv, ist es "Up", klar negativ "Down".
//    - Dazwischen (Gerät liegt flach oder wird seitlich gehalten) bleibt die letzte
//      Ausrichtung bestehen.
//    - Die Ausrichtung ändert sich erst, wenn der neue Zustand mindestens holdMs lang
//      ununterbrochen anliegt, damit kurzes Wackeln nichts auslöst.
//
//  Benutzung (in loop()):
//    orientation.update();
//    Orientation o;
//    while (orientation.poll(o)) { /* o == ORIENT_UP oder ORIENT_DOWN */ }
//
//  Welche Sensor-Achse bei deinem Board "senkrecht" ist und in welche Richtung sie zeigt,
//  lässt sich mit setDebug(true) herausfinden: Dann werden die Messwerte ausgegeben.
// =====================================================================

#include <Arduino.h>
#include <Wire.h>
#include <math.h>

enum Orientation { ORIENT_UNKNOWN, ORIENT_UP, ORIENT_DOWN };

class OrientationManager {
public:
  // Welche Sensorachse beim aufrecht gehaltenen Display senkrecht steht ('X' oder 'Y') und ob
  // ihre positive Richtung nach unten zeigt (invert = true). Standard: Y, nicht invertiert.
  void setVerticalAxis(char axis, bool invert = false) {
    _axisY = !(axis == 'X' || axis == 'x');
    _sign = invert ? -1.0f : 1.0f;
  }

  // Ab welchem Betrag der Schwerkraft (in g) entlang der senkrechten Achse die Ausrichtung
  // als eindeutig gilt. 0.6 g entspricht etwa 37 Grad Neigung aus der Waagerechten.
  void setThresholdG(float g) { if (g > 0.1f && g < 1.0f) _threshold = g; }

  // So lange (in Millisekunden) muss ein neuer Zustand anliegen, bevor er gemeldet wird
  void setHoldMs(uint32_t ms) { _holdMs = ms; }

  // Optional: Meldungen und Messwerte ausgeben
  void setLog(Print &log) { _log = &log; }
  void setDebug(bool on)  { _debug = on; }

  // Sensor suchen und einschalten. addr = 0: 0x6B und 0x6A probieren.
  // Der I2C-Bus (Wire) muss schon laufen. Rückgabe false = Sensor nicht gefunden.
  bool begin(uint8_t addr = 0) {
    uint8_t candidates[2] = { 0x6B, 0x6A };
    int n = 2;
    if (addr != 0) { candidates[0] = addr; n = 1; }

    _found = false;
    for (int i = 0; i < n; i++) {
      uint8_t id = 0;
      if (readRegs(candidates[i], 0x00, &id, 1) && id == 0x05) {   // Kennung des QMI8658
        _addr = candidates[i];
        _found = true;
        break;
      }
    }
    if (!_found) return false;

    writeReg(0x02, 0x40);   // CTRL1: Adresse wird beim Lesen automatisch erhöht
    writeReg(0x03, 0x16);   // CTRL2: Beschleunigung +-4 g, ca. 125 Hz
    writeReg(0x08, 0x01);   // CTRL7: nur den Beschleunigungssensor einschalten
    if (_log) _log->printf("IMU QMI8658 gefunden (Adresse 0x%02X)\n", _addr);
    return true;
  }

  bool isReady() const { return _found; }

  // In loop() aufrufen (liest den Sensor nur alle 40 ms)
  void update() {
    if (!_found) return;
    const uint32_t now = millis();
    if ((now - _lastReadMs) < READ_INTERVAL_MS) return;
    _lastReadMs = now;

    uint8_t raw[6];
    if (!readRegs(_addr, 0x35, raw, 6)) return;       // Register 0x35 bis 0x3A: Beschleunigung X, Y, Z
    const float lsbPerG = 8192.0f;                    // bei +-4 g
    float ax = (int16_t)(raw[0] | (raw[1] << 8)) / lsbPerG;
    float ay = (int16_t)(raw[2] | (raw[3] << 8)) / lsbPerG;
    float az = (int16_t)(raw[4] | (raw[5] << 8)) / lsbPerG;

    // Messwerte glätten
    if (!_haveFilter) { _fx = ax; _fy = ay; _fz = az; _haveFilter = true; }
    else {
      _fx += FILTER_ALPHA * (ax - _fx);
      _fy += FILTER_ALPHA * (ay - _fy);
      _fz += FILTER_ALPHA * (az - _fz);
    }

    const float v = _sign * (_axisY ? _fy : _fx);     // Schwerkraft entlang der senkrechten Achse (in g)

    // Wohin zeigt es gerade? (dazwischen: kein Wechsel)
    Orientation candidate = _current;
    if (v >  _threshold) candidate = ORIENT_UP;
    if (v < -_threshold) candidate = ORIENT_DOWN;

    if (candidate != _current) {
      if (candidate != _pending) { _pending = candidate; _pendingSinceMs = now; }
      if ((now - _pendingSinceMs) >= _holdMs) {
        _current = candidate;
        _pending = candidate;
        _changed = true;
      }
    } else {
      _pending = _current;                            // zurück im alten Zustand: Wechsel abbrechen
    }

    if (_debug && _log && (now - _lastDebugMs) >= 500) {
      _lastDebugMs = now;
      _log->printf("IMU ax=%.2f ay=%.2f az=%.2f g | senkrecht=%.2f | Ausrichtung: %s\n",
                   _fx, _fy, _fz, v, name(_current));
    }
  }

  // Meldet eine Änderung der Ausrichtung (einmalig). Rückgabe false = nichts Neues.
  bool poll(Orientation &o) {
    if (!_changed) return false;
    _changed = false;
    o = _current;
    return true;
  }

  Orientation current() const { return _current; }

  static const char *name(Orientation o) {
    return (o == ORIENT_UP) ? "Up" : (o == ORIENT_DOWN) ? "Down" : "unbekannt";
  }

private:
  static const uint32_t READ_INTERVAL_MS = 40;
  static constexpr float FILTER_ALPHA = 0.25f;

  Print   *_log = nullptr;
  bool     _debug = false;
  bool     _found = false;
  uint8_t  _addr = 0x6B;

  bool     _axisY = true;
  float    _sign = 1.0f;
  float    _threshold = 0.6f;
  uint32_t _holdMs = 500;

  uint32_t _lastReadMs = 0;
  uint32_t _lastDebugMs = 0;
  bool     _haveFilter = false;
  float    _fx = 0, _fy = 0, _fz = 0;

  Orientation _current = ORIENT_UNKNOWN;
  Orientation _pending = ORIENT_UNKNOWN;
  uint32_t    _pendingSinceMs = 0;
  bool        _changed = false;

  bool readRegs(uint8_t addr, uint8_t reg, uint8_t *buf, uint8_t len) {
    Wire.beginTransmission(addr);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom((int)addr, (int)len) != len) return false;
    for (uint8_t i = 0; i < len; i++) buf[i] = (uint8_t)Wire.read();
    return true;
  }

  void writeReg(uint8_t reg, uint8_t value) {
    Wire.beginTransmission(_addr);
    Wire.write(reg);
    Wire.write(value);
    Wire.endTransmission();
  }
};
