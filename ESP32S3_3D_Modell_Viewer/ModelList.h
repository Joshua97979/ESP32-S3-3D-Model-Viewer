#pragma once

// =====================================================================
//  ModelList.h
//  Verwaltet die 3D-Modelle (Bildersätze) auf der SD-Karte. Jedes Modell ist ein Unterordner des
//  Ordners "models" (zum Beispiel /models/polo) und enthält nur die Bilder 1.jpg, 2.jpg, ...
//  Die Namen der Unterordner sind frei wählbar.
//
//  Die Ordner werden einmal gesucht (scan) und nach ihrem Namen sortiert (ohne Unterschied
//  zwischen Groß- und Kleinschreibung). Das erste Modell ist also das, dessen Name im Alphabet
//  zuerst kommt. Dateien und versteckte Einträge (Name beginnt mit einem Punkt) werden
//  übersprungen.
//
//  Benutzung:
//    ModelList models;
//    models.scan("/models", &USBSerial);              // nach sdManager.begin()
//    models.select(0);                                // beim Start: das erste Modell
//    char path[96];  models.path(models.current(), path, sizeof(path));   // "/models/polo"
//    int next = models.nextIndex();                   // das nächste Modell (nach dem letzten das erste)
// =====================================================================

#include <Arduino.h>
#include <SD_MMC.h>
#include <string.h>
#include <strings.h>

class ModelList {
public:
  static const int MAX_MODELS = 16;      // mehr Ordner werden nicht beachtet
  static const int MODEL_NAME_MAX   = 32;      // längster Ordnername (mit Endnull); längere werden übersprungen

  // Sucht die Unterordner von root (zum Beispiel "/models"). Rückgabe: Anzahl der gefundenen Modelle.
  int scan(const char *root, Print *log = nullptr) {
    _count = 0;
    _cur = 0;
    strncpy(_root, root ? root : "", sizeof(_root) - 1);
    _root[sizeof(_root) - 1] = '\0';
    size_t rl = strlen(_root);
    while (rl > 0 && _root[rl - 1] == '/') _root[--rl] = '\0';        // Schrägstrich am Ende entfernen

    File dir = SD_MMC.open(_root[0] ? _root : "/");
    if (!dir || !dir.isDirectory()) {
      if (log) log->printf("Hinweis: Der Ordner %s fehlt auf der SD-Karte.\n", _root);
      if (dir) dir.close();
      return 0;
    }

    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
      const bool isDir = f.isDirectory();
      const char *full = f.name();                                      // je nach Version nur der Name oder der ganze Pfad
      const char *slash = full ? strrchr(full, '/') : nullptr;
      const char *name = slash ? slash + 1 : (full ? full : "");
      char tmp[MODEL_NAME_MAX + 8];
      strncpy(tmp, name, sizeof(tmp) - 1);
      tmp[sizeof(tmp) - 1] = '\0';
      f.close();

      if (!isDir || tmp[0] == '\0' || tmp[0] == '.') continue;          // nur sichtbare Ordner
      if (strlen(tmp) >= (size_t)MODEL_NAME_MAX) {
        if (log) log->printf("Hinweis: Der Ordnername %s ist zu lang und wird uebersprungen.\n", tmp);
        continue;
      }
      if (_count >= MAX_MODELS) {
        if (log) log->printf("Hinweis: Es werden hoechstens %d Modelle beachtet.\n", MAX_MODELS);
        break;
      }
      // sortiert einfügen (ohne Unterschied zwischen Groß- und Kleinschreibung)
      int pos = _count;
      while (pos > 0 && strcasecmp(_names[pos - 1], tmp) > 0) {
        memcpy(_names[pos], _names[pos - 1], MODEL_NAME_MAX);
        pos--;
      }
      strncpy(_names[pos], tmp, MODEL_NAME_MAX - 1);
      _names[pos][MODEL_NAME_MAX - 1] = '\0';
      _count++;
    }
    dir.close();

    if (log) {
      if (_count == 0) {
        log->printf("Hinweis: In %s liegen keine Unterordner mit Modellen.\n", _root);
      } else {
        log->printf("%d Modell(e) in %s:", _count, _root);
        for (int i = 0; i < _count; i++) log->printf(" %s", _names[i]);
        log->println("");
      }
    }
    return _count;
  }

  int count() const { return _count; }

  // Name des Modells i (ohne Pfad), "" bei ungültigem Index
  const char *name(int i) const { return (i >= 0 && i < _count) ? _names[i] : ""; }

  // Das gewählte Modell (0 bis count()-1)
  int current() const { return _cur; }
  bool select(int i) { if (i < 0 || i >= _count) return false; _cur = i; return true; }

  // Das Modell nach dem gewählten (nach dem letzten kommt wieder das erste), -1 ohne Modelle
  int nextIndex() const { return _count > 0 ? (_cur + 1) % _count : -1; }

  // Pfad des Modells i, zum Beispiel "/models/polo". Rückgabe false bei ungültigem Index oder zu kleinem Puffer.
  bool path(int i, char *buf, size_t len) const {
    if (i < 0 || i >= _count || !buf || len == 0) return false;
    const int n = snprintf(buf, len, "%s/%s", _root, _names[i]);
    return n > 0 && (size_t)n < len;
  }

  const char *root() const { return _root; }

private:
  char _root[48] = "";
  char _names[MAX_MODELS][MODEL_NAME_MAX];
  int  _count = 0;
  int  _cur = 0;
};


// =====================================================================
//  ModelSwitch: Ablauf beim Wechsel des 3D-Modells
//  Ein Tipp auf den Knopf wählt nur das nächste Modell aus (der Name ändert sich sofort). Geladen wird
//  erst, wenn das Menü verlassen wird, entweder mit BOOT oder weil das Board schlafen geht (PWR oder
//  Inaktivität). Wurde mehrmals getippt, wird nur das zuletzt ausgewählte Modell geladen, und gar nichts,
//  wenn man wieder beim geladenen angekommen ist. Während des Ladens bleibt das Menü sichtbar; danach wird
//  ausgeführt, was der Nutzer wollte (Menü schließen oder schlafen, Sleep hat Vorrang).
//
//  Die Klasse kennt weder Player noch Menü, sie sagt nur, was zu tun ist:
//    switch.tap()                         beim Tipp auf den Knopf (true = Name auf dem Knopf aktualisieren)
//    Action a = switch.leave(reason)      beim Verlassen des Menüs
//        START_LOAD  -> Laden beim Player anfordern, dann loadStarted() oder (abgelehnt) loadRejected()
//        NONE        -> es wird schon geladen, nichts tun (die Aktion kommt von loadFinished)
//        CLOSE_MENU / SLEEP -> sofort ausführen
//    Action a = switch.loadFinished(ok)   wenn der Player fertig ist; a ausführen (kann NONE sein)
// =====================================================================
class ModelSwitch {
public:
  enum Action { NONE = 0, START_LOAD, CLOSE_MENU, SLEEP };
  enum Reason { LEAVE_MENU = 0, LEAVE_SLEEP };

  // Anzahl der Modelle und das gerade geladene festlegen (nach dem Suchen)
  void reset(int count, int loaded) {
    _count = count;
    _loaded = _selected = (loaded >= 0 && loaded < count) ? loaded : 0;
    _wanted = -1;
    _busy = false;
    _after = NONE;
  }

  int count() const { return _count; }
  int selected() const { return _selected; }        // angezeigtes (ausgewähltes) Modell
  int loaded() const { return _loaded; }            // tatsächlich geladenes Modell
  int wanted() const { return _wanted; }            // Modell, das gerade geladen wird
  bool busy() const { return _busy; }
  bool changePending() const { return _count > 0 && _selected != _loaded; }

  // Tipp auf den Knopf: nächstes Modell auswählen (nach dem letzten das erste). true = Auswahl geändert.
  bool tap() {
    if (_busy || _count < 2) return false;
    _selected = (_selected + 1) % _count;
    return true;
  }

  // Das Menü soll verlassen werden (LEAVE_MENU) oder das Board soll schlafen (LEAVE_SLEEP)
  Action leave(Reason reason) {
    const Action wish = (reason == LEAVE_SLEEP) ? SLEEP : CLOSE_MENU;
    if (_busy) {                                    // schon am Laden: Wunsch merken, Sleep hat Vorrang
      if (wish == SLEEP || _after != SLEEP) _after = wish;
      return NONE;
    }
    if (changePending()) {                          // anderes Modell ausgewählt: erst laden
      _after = wish;
      return START_LOAD;
    }
    return wish;
  }

  // Der Player hat das Laden angenommen
  void loadStarted() {
    _busy = true;
    _wanted = _selected;
  }

  // Der Player hat das Laden abgelehnt: Auswahl zurücknehmen. Rückgabe: was der Nutzer eigentlich wollte.
  Action loadRejected() {
    const Action a = _after;
    _after = NONE;
    _selected = _loaded;
    return a;
  }

  // Der Player ist fertig (ok = Satz geladen). Rückgabe: was jetzt zu tun ist (kann NONE sein).
  Action loadFinished(bool ok) {
    _busy = false;
    if (ok) _loaded = _wanted; else _selected = _loaded;     // bei einem Fehler bleibt das bisherige Modell
    const Action a = _after;
    _after = NONE;
    return a;
  }

private:
  int _count = 0, _loaded = 0, _selected = 0, _wanted = -1;
  bool _busy = false;
  Action _after = NONE;
};
