#pragma once

// =====================================================================
//  TouchLock.h
//  Sperrt und erlaubt die Touch-Eingabe (Schutz vor versehentlichen Berührungen).
//
//  Gesperrt: Berührungen werden komplett ignoriert und der Touch-Controller muss
//  gar nicht gelesen werden. Die Buttons sind davon nicht betroffen.
//
//  Wird wieder entsperrt, während schon ein Finger auf dem Display liegt, zählt diese
//  Berührung erst nach dem Loslassen: Es braucht eine neue Berührung. So startet nicht
//  versehentlich ein Wischen, nur weil der Finger beim Drücken des Buttons noch auf dem
//  Display ruhte.
//
//  Jede echte Änderung des Zustands wird einmal gemeldet (consumeChange), zum Beispiel für eine
//  kurze Statusanzeige. Setzt man den schon geltenden Zustand noch einmal, ist das keine Änderung.
//
//  Benutzung (in loop()):
//    bool raw = touchLock.isEnabled() && touch.read(x, y);   // gesperrt: nicht lesen
//    bool touching = touchLock.filter(raw);                  // nur diesen Wert weiterverwenden
//    if (touchLock.consumeChange()) { ... touchLock.isEnabled() ... }   // Zustand hat sich geändert
// =====================================================================

class TouchLock {
public:
  bool isEnabled() const { return _enabled; }

  // Eingabe sperren (false) oder erlauben (true)
  void setEnabled(bool on) {
    if (on == _enabled) return;                 // schon so eingestellt: keine Änderung
    if (on) _waitRelease = true;                // ein schon aufliegender Finger wird ignoriert
    _enabled = on;
    _changed = true;
  }

  // Hat sich der Zustand seit dem letzten Aufruf geändert? Jede Änderung wird genau einmal gemeldet.
  bool consumeChange() {
    const bool c = _changed;
    _changed = false;
    return c;
  }

  // Umschalten, Rückgabe ist der neue Zustand (true = Eingabe erlaubt)
  bool toggle() {
    setEnabled(!_enabled);
    return _enabled;
  }

  // Wertet die rohe Berührung aus. Rückgabe true = diese Berührung soll weiterverwendet werden.
  bool filter(bool rawTouching) {
    if (!_enabled) return false;
    if (_waitRelease) {
      if (!rawTouching) _waitRelease = false;   // Finger ist weg: ab jetzt zählt die nächste Berührung
      return false;
    }
    return rawTouching;
  }

private:
  bool _enabled = true;
  bool _waitRelease = false;
  bool _changed = false;
};
