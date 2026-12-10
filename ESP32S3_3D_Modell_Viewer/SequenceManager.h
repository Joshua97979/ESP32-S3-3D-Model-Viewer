#pragma once

// =====================================================================
//  SequenceManager.h
//  Steuert den AnimationPlayer mit Touch-Eingaben. Baut auf deiner Idee auf
//  (Inaktivitäts-Timeout, Auto-Start). Das Zählen der Bilder und die
//  automatische Wiedergabe übernimmt jetzt der AnimationPlayer selbst.
//
//  Zustände:
//    AUTO     Der Player spielt automatisch vorwärts (Bild 1 bis N, im Uhrzeigersinn).
//    DRAGGING Finger liegt auf: Die Animation folgt dem Finger 1:1.
//    INERTIA  Finger wurde abgehoben: Die Animation dreht mit der Wischgeschwindigkeit
//             weiter und klingt langsam aus (schneller gewischt = länger).
//    IDLE     Alles steht still. Nach RESUME_AFTER_MS ohne Eingabe geht es mit AUTO weiter.
//
//  Benutzung (in loop(), ca. alle 10 ms):
//    int x, y;
//    bool touching = touch.read(x, y);
//    sequence.update(touching, x);
// =====================================================================

#include <Arduino.h>
#include <math.h>
#include "AnimationPlayer.h"

class SequenceManager {
public:
  explicit SequenceManager(AnimationPlayer &player) : _player(player) {}

  // ---------------------------------------------------------------
  //  Einstellungen (vor begin() aufrufen)
  // ---------------------------------------------------------------

  void setLog(Print &log) { _log = &log; }

  // Alle Touch-Werte (Wischweg, Höchstgeschwindigkeit, Bremsung) beziehen sich auf diese
  // Bildzahl pro Umdrehung und werden bei einer anderen Bildzahl automatisch umgerechnet.
  // So fühlt sich das Wischen bei 144 oder 360 Bildern gleich an (gleiche Grad pro Pixel).
  void setReferenceFrames(int n) { if (n > 0) _refFrames = (float)n; }

  // Wischweg in Pixeln pro Bild (bezogen auf die Referenz-Bildzahl).
  // Beispiel: 4 Pixel pro Bild bei 144 Bildern = 0,625 Grad pro Pixel.
  void setPixelsPerFrame(float px) { if (px > 0.1f) _pxPerFrame = px; }

  // true: Wischrichtung umkehren (falls sich das Drehen "verkehrt herum" anfühlt)
  void setInvertDrag(bool invert) { _dragSign = invert ? -1.0f : 1.0f; }

  // Zähe Reibung: Wie schnell die Drehung nach dem Wischen ausklingt (pro Sekunde).
  // Kleiner = klingt länger aus, größer = bremst schneller. Wirkt vor allem bei hohem Tempo.
  void setFriction(float f) { if (f > 0.1f) _friction = f; }

  // Konstante Bremsung in Bildern pro Sekunde². Sie wirkt vor allem am Ende des Ausklingens
  // und sorgt dafür, dass die Animation zügig und ruhig zum Stehen kommt, statt in sehr
  // langsamen Einzelschritten (Bild, lange Pause, Bild, ...) auszuklingen.
  // Größer = stoppt früher. 0 = nur zähe Reibung (langer, stotternder Auslauf).
  void setBrake(float b) { if (b >= 0.0f) _brake = b; }

  // Wie viel der Wischgeschwindigkeit als Schwung mitgegeben wird (1.0 = volle Geschwindigkeit).
  void setFlingGain(float g) { if (g > 0.0f) _flingGain = g; }

  // Höchstgeschwindigkeit des Ausklingens in Bildern pro Sekunde
  void setMaxFlingSpeed(float v) { if (v > 1.0f) _maxFling = v; }

  // Ruhezeit ohne Eingabe, bis die Animation von selbst wieder startet
  void setResumeAfterMs(uint32_t ms) { _resumeAfterMs = ms; }

  // true: Der Auto-Start beginnt immer bei Bild 1. false: er läuft ab dem aktuellen Bild vorwärts.
  void setRestartAtFirstFrame(bool on) { _restartAtFirst = on; }

  // ---------------------------------------------------------------
  //  Ablauf
  // ---------------------------------------------------------------

  void begin() {
    _state = AUTO;
    _lastInputMs  = millis();
    _lastUpdateMs = _lastInputMs;
  }

  // In loop() aufrufen. touching = liegt ein Finger auf?, x = aktuelle Finger-X-Position.
  void update(bool touching, int x) {
    const uint32_t now = millis();
    float dt = (now - _lastUpdateMs) / 1000.0f;
    _lastUpdateMs = now;
    if (dt > 0.1f) dt = 0.1f;

    if (touching) {
      _lastInputMs = now;
      if (_state != DRAGGING) beginDrag(x, now);
      else                    dragTo(x, now);
      return;
    }

    if (_state == DRAGGING) endDrag(now);        // Finger wurde abgehoben
    if (_state == INERTIA)  glide(dt);           // Schwung ausklingen lassen

    if (_state == IDLE && (now - _lastInputMs) >= _resumeAfterMs) {
      resumeAutoplay();
    }
  }

  bool isAutoPlaying() const { return _state == AUTO; }

private:
  enum State { AUTO, DRAGGING, INERTIA, IDLE };

  struct Sample { uint32_t t; float pos; };
  static const int   HIST = 12;           // gemerkte Positionen (ca. 120 ms bei 10-ms-Takt)
  static const uint32_t VEL_WINDOW_MS = 100;   // für die Wischgeschwindigkeit ausgewertetes Zeitfenster

  AnimationPlayer &_player;
  Print *_log = nullptr;

  // Einstellungen
  float    _refFrames     = 144.0f;   // Bildzahl, auf die sich die Werte unten beziehen
  float    _pxPerFrame    = 4.0f;
  float    _dragSign      = 1.0f;
  float    _friction      = 1.2f;     // pro Sekunde
  float    _brake         = 25.0f;    // Bilder pro Sekunde²
  float    _flingGain     = 0.5f;
  float    _maxFling      = 120.0f;   // Bilder pro Sekunde
  float    _minFling      = 5.0f;     // darunter gibt es keinen Schwung
  float    _stopSpeed     = 0.5f;     // darunter ist das Ausklingen in jedem Fall zu Ende
  uint32_t _resumeAfterMs = 5000;
  bool     _restartAtFirst = false;

  // Zustand
  State    _state = AUTO;
  float    _pos = 0.0f;               // aktuelle Position in Bildern (mit Nachkommastellen)
  float    _vel = 0.0f;               // Geschwindigkeit beim Ausklingen (Bilder pro Sekunde)
  int      _lastX = 0;
  int      _lastShown = -1;           // zuletzt an den Player geschicktes Bild
  uint32_t _lastInputMs = 0;
  uint32_t _lastUpdateMs = 0;

  Sample   _hist[HIST];
  int      _histCount = 0;
  int      _histHead = 0;             // nächster Schreibplatz

  // ---------------------------------------------------------------
  //  Hilfsfunktionen
  // ---------------------------------------------------------------

  void pushSample(uint32_t now) {
    _hist[_histHead].t = now;
    _hist[_histHead].pos = _pos;
    _histHead = (_histHead + 1) % HIST;
    if (_histCount < HIST) _histCount++;
  }

  // Probe Nr. i (0 = älteste gemerkte)
  const Sample &sampleAt(int i) const {
    int idx = (_histHead - _histCount + i + 2 * HIST) % HIST;
    return _hist[idx];
  }

  // Position in den Bereich 0 bis N-1 zurückholen (nur ohne laufende Geschwindigkeitsmessung)
  void normalizePos() {
    int n = _player.frameCount();
    if (n <= 0) return;
    _pos = fmodf(_pos, (float)n);
    if (_pos < 0.0f) _pos += (float)n;
  }

  // Verhältnis der tatsächlichen Bildzahl zur Referenz (z. B. 360 / 144 = 2,5)
  float scale() const {
    int n = _player.frameCount();
    return (n > 0) ? ((float)n / _refFrames) : 1.0f;
  }

  // Aktuelle Position als Bildnummer (0 bis N-1, gerundet)
  int posFrame() const {
    int n = _player.frameCount();
    if (n <= 0) return 0;
    int f = (int)floorf(_pos + 0.5f);
    f %= n;
    if (f < 0) f += n;
    return f;
  }

  // Aktuelle Position als Bild an den Player schicken, wenn sie sich geändert hat
  void showPos() {
    if (_player.frameCount() <= 0) return;
    int f = posFrame();
    if (f != _lastShown) {
      _lastShown = f;
      _player.showFrame(f);

      // Sofortige Ausgabe im Seriellen Monitor bei manueller Änderung
      /*if (_log) {
        _log->printf("Bild gewechselt zu: %d\n", f + 1);
      }*/
    }
  }

  // Wischgeschwindigkeit in Bildern pro Sekunde aus den letzten ~100 ms.
  // Hat der Finger vor dem Abheben stillgestanden, ist das Ergebnis ca. 0 (kein Schwung).
  float dragVelocity() const {
    if (_histCount < 2) return 0.0f;
    const Sample &newest = sampleAt(_histCount - 1);
    const Sample *oldest = &newest;
    for (int i = _histCount - 2; i >= 0; i--) {
      const Sample &s = sampleAt(i);
      if (newest.t - s.t > VEL_WINDOW_MS) break;
      oldest = &s;
    }
    float span = (newest.t - oldest->t) / 1000.0f;
    if (span < 0.02f) return 0.0f;
    return (newest.pos - oldest->pos) / span;
  }

  // ---------------------------------------------------------------
  //  Zustandswechsel
  // ---------------------------------------------------------------

  void beginDrag(int x, uint32_t now) {
    if (_state == AUTO) {
      // Aus der laufenden Wiedergabe: Position vom angezeigten Bild übernehmen
      int f = _player.currentFrame();
      _pos = (f < 0) ? 0.0f : (float)f;
    }                                   // aus INERTIA/IDLE gilt die gemerkte Position weiter
    normalizePos();
    _player.pause();
    _state = DRAGGING;
    _lastX = x;
    _vel = 0.0f;
    _histCount = 0;
    _histHead = 0;
    pushSample(now);
    _lastShown = posFrame();            // kein Sprung beim Aufsetzen
  }

  void dragTo(int x, uint32_t now) {
    int dx = x - _lastX;
    _lastX = x;
    if (dx != 0) _pos += _dragSign * (float)dx * scale() / _pxPerFrame;
    pushSample(now);                    // auch bei Stillstand, damit er in die Geschwindigkeit eingeht
    showPos();
  }

  void endDrag(uint32_t now) {
    (void)now;
    const float s = scale();
    float v = dragVelocity() * _flingGain;
    if (v >  _maxFling * s) v =  _maxFling * s;
    if (v < -_maxFling * s) v = -_maxFling * s;

    if (fabsf(v) >= _minFling * s) {
      _vel = v;
      _state = INERTIA;
      if (_log) _log->printf("Schwung: %.0f Bilder/s\n", v);
    } else {
      _vel = 0.0f;
      _state = IDLE;
    }
  }

  void glide(float dt) {
    _pos += _vel * dt;

    // Zähe Reibung (exponentiell) plus konstante Bremsung: Die Geschwindigkeit fällt am Ende
    // zügig auf 0, statt ewig langsamer zu werden.
    const float s = scale();
    float speed = fabsf(_vel) * expf(-_friction * dt) - _brake * s * dt;
    if (speed <= _stopSpeed * s) {
      _vel = 0.0f;
      _pos = floorf(_pos + 0.5f);       // sauber auf einem ganzen Bild enden
      normalizePos();
      showPos();
      _state = IDLE;
      return;
    }
    _vel = (_vel > 0.0f) ? speed : -speed;
    normalizePos();
    showPos();
  }

  void resumeAutoplay() {
    _state = AUTO;
    _player.setDirection(+1);           // immer vorwärts (Bild 1 bis N), egal wie gewischt wurde
    if (_restartAtFirst) _player.showFrame(0);
    _player.play();
    if (_log) _log->println("Ruhe erkannt -> Auto-Wiedergabe gestartet.");
  }
};
