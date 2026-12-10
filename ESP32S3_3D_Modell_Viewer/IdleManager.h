#pragma once

// =====================================================================
//  IdleManager.h
//  Erkennt Inaktivität und meldet, wann der Bildschirm abgedunkelt, wieder
//  hell gemacht oder in den Sleep-Modus geschickt werden soll.
//
//  Ablauf (gezählt ab der letzten Eingabe):
//    nach dimAfterMs    ->  IDLE_EVENT_DIM     (Bildschirm abdunkeln)
//    nach sleepAfterMs  ->  IDLE_EVENT_SLEEP   (Sleep-Modus)
//    Eingabe, solange abgedunkelt  ->  IDLE_EVENT_BRIGHT  (wieder normal hell)
//
//  Als Eingabe zählt: ein Finger auf dem Display (update(true)) und alles, was
//  activity() meldet (zum Beispiel ein Tastendruck).
//
//  Benutzung (in loop()):
//    idle.update(touching);
//    IdleEvent e;
//    while (idle.poll(e)) { /* DIM, BRIGHT oder SLEEP ausführen */ }
//
//  Nach dem Aufwachen aus dem Sleep-Modus reset() aufrufen, damit die Zeit neu zu zählen beginnt.
// =====================================================================

#include <Arduino.h>

enum IdleEvent { IDLE_EVENT_DIM, IDLE_EVENT_BRIGHT, IDLE_EVENT_SLEEP };

class IdleManager {
public:
  // Nach so vielen Millisekunden ohne Eingabe abdunkeln (0 = nie)
  void setDimAfterMs(uint32_t ms)   { _dimAfterMs = ms; }

  // Nach so vielen Millisekunden ohne Eingabe in den Sleep-Modus (0 = nie)
  void setSleepAfterMs(uint32_t ms) { _sleepAfterMs = ms; }

  // Zeit neu zu zählen beginnen, ohne ein Ereignis auszulösen
  void reset() {
    _lastActivityMs = millis();
    _dimmed = false;
    _sleepSent = false;
    _qHead = _qTail = _qCount = 0;
  }

  void begin() { reset(); }

  // Eine Eingabe hat stattgefunden (zum Beispiel ein Button wurde gedrückt)
  void activity() {
    _lastActivityMs = millis();
    _sleepSent = false;
    if (_dimmed) {
      _dimmed = false;
      push(IDLE_EVENT_BRIGHT);
    }
  }

  // In loop() aufrufen. touching = liegt ein Finger auf dem Display?
  void update(bool touching) {
    if (touching) {
      activity();
      return;
    }
    const uint32_t idle = millis() - _lastActivityMs;
    if (!_dimmed && _dimAfterMs > 0 && idle >= _dimAfterMs) {
      _dimmed = true;
      push(IDLE_EVENT_DIM);
    }
    if (!_sleepSent && _sleepAfterMs > 0 && idle >= _sleepAfterMs) {
      _sleepSent = true;
      push(IDLE_EVENT_SLEEP);
    }
  }

  // Holt das nächste Ereignis ab. Rückgabe false = keins mehr da.
  bool poll(IdleEvent &e) {
    if (_qCount == 0) return false;
    e = _queue[_qTail];
    _qTail = (_qTail + 1) % QUEUE_SIZE;
    _qCount--;
    return true;
  }

  bool isDimmed() const { return _dimmed; }

private:
  static const int QUEUE_SIZE = 4;

  uint32_t _dimAfterMs = 40000;
  uint32_t _sleepAfterMs = 60000;
  uint32_t _lastActivityMs = 0;
  bool     _dimmed = false;
  bool     _sleepSent = false;

  IdleEvent _queue[QUEUE_SIZE];
  int _qHead = 0, _qTail = 0, _qCount = 0;

  void push(IdleEvent e) {
    if (_qCount >= QUEUE_SIZE) return;
    _queue[_qHead] = e;
    _qHead = (_qHead + 1) % QUEUE_SIZE;
    _qCount++;
  }
};
