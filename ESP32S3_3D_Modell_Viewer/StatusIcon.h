#pragma once

// =====================================================================
//  StatusIcon.h
//  Kurze Statusanzeige als Symbol: erscheint bei einer Zustandsänderung für ein paar Sekunden
//  und verschwindet dann von selbst. Hier liegen
//    - die Steuerung (welches Symbol, wie lange) und
//    - ein Renderer, der die Symbole als Deckkraft-Masken erzeugt (für die Anzeige über der
//      Animation). Die Symbole sind dem Entwurf nachgebaut: Ring mit Innenradius 0,80, im
//      Symbol "Touch aktiv" ein Punkt mit Radius 0,51, im Symbol "Touch gesperrt" ein
//      diagonaler Balken von links oben nach rechts unten mit der Breite 0,31
//      (alle Maße als Bruchteil des Außenradius).
//
//  Benutzung:
//    statusIcon.show(STATUS_ICON_TOUCH_OFF, millis(), 2500);   // bei einer Änderung
//    if (statusIcon.update(millis())) { ... }                  // in loop(); true = gerade ausgeblendet
//    statusIcon.kind()                                         // was ist gerade zu sehen (NONE = nichts)
// =====================================================================

#include <Arduino.h>
#include <math.h>

enum StatusIconKind {
  STATUS_ICON_NONE = 0,         // nichts anzeigen
  STATUS_ICON_TOUCH_ON,         // Touch-Eingabe aktiviert: Ring mit Punkt
  STATUS_ICON_TOUCH_OFF         // Touch-Eingabe gesperrt: durchgestrichener Kreis
};

class StatusIcon {
public:
  // Maße der Symbole als Bruchteil des Außenradius
  static constexpr float RING_INNER = 0.804f;  // Innenradius des Rings
  static constexpr float DOT_RADIUS = 0.511f;  // Radius des Punkts ("Touch aktiv")
  static constexpr float BAR_HALF   = 0.155f;  // halbe Breite des Balkens ("Touch gesperrt")

  // Symbol für durationMs Millisekunden zeigen. Ein schon sichtbares Symbol wird ersetzt.
  void show(StatusIconKind kind, uint32_t nowMs, uint32_t durationMs) {
    _kind = kind;
    _hideAtMs = nowMs + durationMs;
  }

  // Sofort ausblenden (zum Beispiel beim Einschlafen)
  void hide() { _kind = STATUS_ICON_NONE; }

  // Zeit prüfen. Rückgabe true = das Symbol wurde gerade ausgeblendet.
  bool update(uint32_t nowMs) {
    if (_kind != STATUS_ICON_NONE && (int32_t)(nowMs - _hideAtMs) >= 0) {
      _kind = STATUS_ICON_NONE;
      return true;
    }
    return false;
  }

  StatusIconKind kind() const { return _kind; }
  bool visible() const { return _kind != STATUS_ICON_NONE; }

  // ---------------------------------------------------------------
  //  Renderer
  // ---------------------------------------------------------------

  // Kantenlänge der quadratischen Maske: Symbol plus Rand für die dunkle Unterlage
  static int maskSide(int diameter, int pad) { return diameter + 2 * pad; }

  // Erzeugt das Symbol als zwei Masken (je side*side Bytes, Zeile für Zeile):
  //   fg = Deckkraft des weißen Symbols (0 bis 255)
  //   bg = Deckkraft der dunklen Unterlage (0 bis backdropAlpha); die Unterlage ist eine Scheibe,
  //        die das ganze Quadrat ausfüllt. Mit backdropAlpha = 0 gibt es keine Unterlage.
  // rotDeg = Drehung des Symbols im Uhrzeigersinn (0, 90, 180 oder 270). Die Kanten sind
  // geglättet (4 x 4 Teilpunkte pro Pixel).
  static void renderMask(StatusIconKind kind, int diameter, int pad, int rotDeg,
                         uint8_t backdropAlpha, uint8_t *fg, uint8_t *bg) {
    const int side = maskSide(diameter, pad);
    const float c = side * 0.5f;                  // Mitte
    const float R = diameter * 0.5f;              // Außenradius des Symbols
    const float Rb = side * 0.5f;                 // Radius der Unterlage
    const int rot = (((rotDeg % 360) + 360) % 360) / 90 * 90;
    const float cs = (rot == 90 || rot == 270) ? 0.0f : (rot == 0 ? 1.0f : -1.0f);
    const float sn = (rot == 0 || rot == 180) ? 0.0f : (rot == 90 ? 1.0f : -1.0f);
    const int N = 4;

    for (int py = 0; py < side; py++) {
      for (int px = 0; px < side; px++) {
        int hitFg = 0, hitBg = 0;
        for (int j = 0; j < N; j++) {
          for (int i = 0; i < N; i++) {
            const float x = (px + (i + 0.5f) / N) - c;      // Position relativ zur Mitte (y nach unten)
            const float y = (py + (j + 0.5f) / N) - c;
            if (x * x + y * y <= Rb * Rb) hitBg++;
            // zurückdrehen in das Bild des Symbols (die Drehung im Uhrzeigersinn rückgängig machen)
            const float u = (x * cs + y * sn) / R;
            const float v = (-x * sn + y * cs) / R;
            if (insideSymbol(kind, u, v)) hitFg++;
          }
        }
        const int total = N * N;
        fg[(size_t)py * side + px] = (uint8_t)((hitFg * 255 + total / 2) / total);
        bg[(size_t)py * side + px] = (uint8_t)((hitBg * (int)backdropAlpha + total / 2) / total);
      }
    }
  }

  // Liegt der Punkt (u, v) in Einheiten des Außenradius, y nach unten, im Symbol?
  static bool insideSymbol(StatusIconKind kind, float u, float v) {
    const float r2 = u * u + v * v;
    if (r2 > 1.0f) return false;
    if (r2 >= RING_INNER * RING_INNER) return true;                 // Ring
    switch (kind) {
      case STATUS_ICON_TOUCH_ON:
        return r2 <= DOT_RADIUS * DOT_RADIUS;                       // Punkt in der Mitte
      case STATUS_ICON_TOUCH_OFF: {
        const float d = fabsf(v - u) * 0.70710678f;                 // Abstand zur Diagonalen y = x
        return d <= BAR_HALF;                                       // Balken von links oben nach rechts unten
      }
      default:
        return false;
    }
  }

private:
  StatusIconKind _kind = STATUS_ICON_NONE;
  uint32_t _hideAtMs = 0;
};
