#pragma once

// =====================================================================
//  AnimationPlayer.h
//  Spielt eine Bildfolge (1.jpg, 2.jpg, ... in einem Ordner der SD-Karte, siehe
//  setFolder) auf dem Display ab und kann sie auch Bild für Bild vor und zurück bewegen.
//
//  Bildausschnitt: Sind die JPEGs auf den Bereich mit dem Motiv beschnitten (convert_frames.py), steht
//  dessen Lage als Kommentar im ersten JPEG. Der Player dekodiert dann nur diesen Ausschnitt an die
//  richtige Stelle seines Vollbild-Puffers, der Rest bleibt schwarz. Ohne Kommentar gilt Vollbild.
//
//  So funktioniert es:
//    - begin() lädt alle JPEGs einmalig in den PSRAM und startet zwei Tasks:
//        Decoder-Task (Core 1): dekodiert einen JPEG in einen Vollbild-Puffer.
//        Player-Task  (Core 0): entscheidet, welches Bild als Nächstes kommt,
//                               hält das Tempo und sendet es ans Display.
//      Während ein Bild gesendet wird, wird das voraussichtlich nächste Bild
//      schon dekodiert. Dadurch bleibt die Wiedergabe flüssig.
//    - Alle Steuer-Funktionen (play, pause, step, showFrame, ...) blockieren
//      nicht und dürfen jederzeit aus loop() aufgerufen werden.
//    - Mit setHold() überlässt der Player das Display zeitweise einer anderen Anzeige
//      (zum Beispiel einem Menü) und zeichnet danach das aktuelle Bild wieder.
//    - Mit setSleep() geht die Anzeige in den Schlafmodus (Bildschirm aus) und wacht wieder auf.
//    - Mit setUpsideDown() lässt sich das Bild um 180 Grad drehen (Board über Kopf).
//      Dabei dreht sich das aktuelle Bild mit einer kurzen Animation, die Bildfolge
//      läuft danach beim selben Bild weiter.
//
//  Wichtig: Das Objekt als GLOBALE Variable anlegen (es enthält den
//  JPEG-Decoder und ist dadurch groß), z. B.:   AnimationPlayer player(gfx);
//
//  Beispiel:
//    player.setLog(USBSerial);   // optional: Meldungen/Statistik ausgeben
//    player.setFps(22);          // Wunsch-Tempo der Wiedergabe
//    player.begin();             // lädt die Frames und startet die Wiedergabe
//    ...
//    player.pause();             // Bild bleibt stehen
//    player.step(+1);            // ein Bild vor
//    player.showFrame(10);       // direkt zu Bild 11 springen
//    player.play();              // weiter abspielen
// =====================================================================

#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include "JpegComment.h"
#include <JPEGDEC.h>          // Bibliothek "JPEGDEC" von Larry Bank (Library Manager)
#include <SD_MMC.h>
#include <atomic>
#include <math.h>

class AnimationPlayer {
public:
  static const int MAX_FRAMES = 400;   // mehr Bilder werden nicht geladen

  explicit AnimationPlayer(Arduino_GFX *gfx) : _gfx(gfx) {}

  // ---------------------------------------------------------------
  //  Einstellungen (vor begin() aufrufen)
  // ---------------------------------------------------------------

  // Wohin Meldungen und Statistik geschrieben werden (z. B. USBSerial). Optional.
  void setLog(Print &log) { _log = &log; }

  // Wunsch-Tempo in Bildern pro Sekunde. 0 = so schnell wie möglich.
  // Ein Wert knapp unter dem Maximum des Boards gibt ein besonders gleichmäßiges Tempo.
  void setFps(uint32_t fps) { _fps = fps; }

  // Statistik (FPS, Dekodier-/Sendezeit) nach jedem vollen Durchlauf ausgeben.
  void setStats(bool on) { _stats = on; }

  // Bei der automatischen Wiedergabe nur jedes n-te Bild zeigen (1 = jedes Bild).
  // Dauer einer Umdrehung = Bilder / (FPS x Schrittweite). Beim Wischen, Springen und
  // Schalten stehen trotzdem immer alle Bilder zur Verfügung.
  void setAutoStride(int stride) { _strideSetting = (stride < 1) ? 1 : stride; _revSecs = 0.0f; }

  // Sanfter Anlauf der Automatik: Jedes Mal, wenn sie aus dem Stand startet (beim Einschalten
  // und nach dem Wischen), beginnt sie mit dem Bruchteil startFactor des normalen Tempos und
  // beschleunigt innerhalb von seconds Sekunden auf das volle Tempo. Der Anfang ist zügig
  // (wie ein Motor, der anzieht), das Ende sanft.
  // Ein zu kleiner startFactor lässt die ersten Bilder sichtbar einzeln springen, weil sie bei
  // sehr langsamem Tempo lange stehen bleiben. Mit 0.3 bis 0.4 ist der Anlauf deutlich weicher.
  // seconds = 0 schaltet den Anlauf aus. Braucht ein Tempo über setFps() größer als 0.
  void setStartRamp(float seconds, float startFactor = 0.3f) {
    if (startFactor < 0.02f) startFactor = 0.02f;
    if (startFactor > 1.0f)  startFactor = 1.0f;
    _rampStart = startFactor;
    _rampSecs  = (seconds > 0.0f) ? seconds : 0.0f;
  }

  // Alternative dazu: gewünschte Dauer einer Umdrehung in der Automatik in Sekunden.
  // Der Player wählt dafür beim Start selbst die passende ganzzahlige Schrittweite, die
  // Dauer stimmt deshalb nur ungefähr. Langsamer als Bilder / FPS geht nicht (dazu bräuchte
  // man mehr Bilder oder weniger FPS). Braucht ein Tempo über setFps() größer als 0.
  void setAutoRevolutionSeconds(float seconds) { _revSecs = seconds; _strideSetting = 0; }

  // Dauer der Drehanimation in Millisekunden (0 = Bild sofort umdrehen).
  void setRotateAnimationMs(uint32_t ms) { _flipAnimMs = ms; }

  // Kleines Symbol über der Animation (zum Beispiel eine kurze Statusanzeige). Es wird nur auf
  // dem Display über jedes gesendete Bild gelegt, die Bilder selbst bleiben unverändert.
  //   fg    Deckkraft des weißen Symbols (0 bis 255), w*h Werte, Zeile für Zeile
  //   bg    Deckkraft einer dunklen Unterlage hinter dem Symbol (0 bis 255), w*h Werte
  //   x, y  linke obere Ecke auf dem Display (Display-Koordinaten, hochkant)
  // Größer als OV_MAX x OV_MAX Pixel geht nicht (wird ignoriert). Blockiert nicht. Ein geändertes
  // Symbol erscheint beim nächsten Bild, steht die Wiedergabe, sofort. Nach begin() aufrufen.
  void setOverlay(const uint8_t *fg, const uint8_t *bg, int x, int y, int w, int h) {
    if (!_ov || !fg || !bg || w <= 0 || h <= 0 || w > OV_MAX || h > OV_MAX) return;
    ovLock();
    _ov->x = x; _ov->y = y; _ov->w = w; _ov->h = h;
    memcpy(_ov->fg, fg, (size_t)w * h);
    memcpy(_ov->bg, bg, (size_t)w * h);
    _ov->active = true;
    ovUnlock();
    _ovDirty = true;
    wake();
  }

  // Symbol wieder entfernen
  void clearOverlay() {
    if (!_ov) return;
    ovLock();
    const bool was = _ov->active;
    _ov->active = false;
    ovUnlock();
    if (was) { _ovDirty = true; wake(); }
  }

  // Funktionen für den Schlafmodus, damit der Player das Display ein- und ausschalten kann.
  // Sie werden im Player-Task aufgerufen, also nie gleichzeitig mit dem Zeichnen.
  //   setBrightness(0..255)  Helligkeit setzen (zum sanften Aus- und Einblenden)
  //   displayOff()           Display ausschalten (spart Strom)
  //   displayOn()            Display wieder einschalten
  void setDisplayHooks(void (*setBrightness)(uint8_t), void (*displayOff)(), void (*displayOn)()) {
    _hookBrightness = setBrightness;
    _hookOff = displayOff;
    _hookOn = displayOn;
  }

  // Helligkeit, mit der das Display beim Start schon läuft (Standard 255). Vor begin() aufrufen.
  void setAwakeBrightness(uint8_t b) {
    _brCur = _brGoal = b;
    _brFrom = b;
    _brReq = _brSeenReq = (uint32_t)b;
  }

  // Helligkeit des Displays (0..255) sanft in fadeMs Millisekunden ändern, auch bei stehender
  // Wiedergabe (zum Abdunkeln bei Inaktivität). Im Schlafmodus wird sie erst beim Aufwachen
  // eingestellt. Blockiert nicht und läuft zwischen den Bildern mit.
  void setBrightness(uint8_t level, uint32_t fadeMs = 0) {
    _brReq = ((fadeMs & 0xFFFFFFu) << 8) | level;
    wake();
  }

  // Dauer des Aus- und Einblendens beim Schlafengehen und Aufwachen in Millisekunden
  void setSleepFadeMs(uint32_t ms) { _sleepFadeMs = ms; }

  // ---------------------------------------------------------------
  //  Start
  // ---------------------------------------------------------------

  // Ordner auf der SD-Karte, in dem die Bilder 1.jpg, 2.jpg, ... liegen, zum Beispiel "/models/polo".
  // Vor begin() aufrufen. Ohne Aufruf (oder mit "" oder "/") wird das Hauptverzeichnis benutzt.
  // Ein fehlender Schrägstrich am Anfang wird ergänzt, Schrägstriche am Ende werden entfernt,
  // aus Rückwärts-Schrägstrichen (Windows-Schreibweise) werden normale.
  // Rückgabe false = Pfad zu lang (höchstens FOLDER_MAX - 1 Zeichen), der bisherige bleibt.
  bool setFolder(const char *folder) {
    char tmp[FOLDER_MAX];
    if (!normalizeFolder(folder, tmp)) return false;
    memcpy(_folder, tmp, FOLDER_MAX);
    return true;
  }

  // Der eingestellte Ordner ("" = Hauptverzeichnis)
  const char *folder() const { return _folder; }

  // ---- Anderen Bildersatz laden (zum Beispiel ein anderes 3D-Modell) ----
  enum { RELOAD_IDLE = 0, RELOAD_LOADING, RELOAD_OK, RELOAD_FAILED, RELOAD_LOST };

  // Lädt den Bildersatz aus einem anderen Ordner, zum Beispiel "/models/porsche". Das geht nur,
  // solange das Display freigegeben ist (setHold, isHeld). Das Laden läuft im Player-Task und kann
  // einige Sekunden dauern (isReloading()). Danach sagt reloadResult(), wie es ausging:
  //   RELOAD_OK      der neue Satz ist geladen
  //   RELOAD_FAILED  der neue Satz ließ sich nicht laden, der bisherige wurde wieder geladen
  //   RELOAD_LOST    auch der bisherige ließ sich nicht laden (frameCount() ist 0)
  // Nach setHold(false) zeigt der Player wieder Bild 1 des geladenen Satzes. Mit ackReload()
  // quittiert man das Ergebnis. Rückgabe false = nicht möglich (Display nicht freigegeben, es läuft
  // schon ein Wechsel oder der Pfad ist zu lang).
  bool requestModel(const char *folder) {
    if (!_started || !_held || _reloadState.load() == RELOAD_LOADING) return false;
    char tmp[FOLDER_MAX];
    if (!normalizeFolder(folder, tmp)) return false;
    memcpy(_reloadFolder, tmp, FOLDER_MAX);
    _loadTotal = 0;                                 // Fortschritt beginnt bei 0 (nicht mit den Werten des letzten Satzes)
    _reloadState.store(RELOAD_LOADING);
    _reloadReq.store(true);
    wake();
    return true;
  }
  bool isReloading() const { return _reloadState.load() == RELOAD_LOADING; }

  // Fortschritt beim Laden eines Bildersatzes in Prozent (0 bis 100) und die erwartete Bildanzahl.
  // Die Anzahl wird vor dem Laden mit wenigen Dateiabfragen bestimmt. Solange sie noch unbekannt ist, ist der Fortschritt 0.
  int loadTotal() const { return _loadTotal; }
  int loadProgress() const {
    const int total = _loadTotal, done = _count;
    if (total <= 0) return 0;
    const int pct = (int)(((long)done * 100) / total);
    return pct > 100 ? 100 : (pct < 0 ? 0 : pct);
  }
  int  reloadResult() const { return _reloadState.load(); }
  void ackReload() { int s = _reloadState.load(); if (s != RELOAD_LOADING) _reloadState.store(RELOAD_IDLE); }

  // Reserviert die Puffer, lädt <Ordner>/1.jpg, <Ordner>/2.jpg, ... in den PSRAM (bis die erste
  // Datei fehlt, maximal MAX_FRAMES) und startet die Tasks. Die SD-Karte muss bereits
  // initialisiert sein (SDManager). autoplay = false: erstes Bild zeigen und pausieren.
  bool begin(bool autoplay = true) {
    if (_started) return true;
    self() = this;
    _playing = autoplay;

    _w = _gfx->width();
    _h = _gfx->height();
    _frameBytes = (size_t)_w * _h * 2;

    if (!psramFound()) {
      if (_log) _log->println("Warnung: PSRAM nicht aktiv! (Arduino IDE: Tools -> PSRAM -> OPI PSRAM)");
    }

    // Die Vollbild-Puffer zuerst reservieren, den Rest bekommen die JPEGs
    _fbuf[0] = (uint16_t *)ps_malloc(_frameBytes);
    _fbuf[1] = (uint16_t *)ps_malloc(_frameBytes);
    if (!_fbuf[0] || !_fbuf[1]) {
      if (_log) _log->println("Fehler: Kein PSRAM fuer die Frame-Puffer!");
      return false;
    }
    // Ein dritter Puffer wird nur für die Drehanimation gebraucht (optional)
    _fbuf[2] = (uint16_t *)ps_malloc(_frameBytes);
    if (!_fbuf[2] && _log) _log->println("Hinweis: Kein PSRAM fuer die Drehanimation, das Bild wird sofort gedreht.");

    for (int i = 0; i < 3; i++) _bufRect[i] = { 0, 0, _w, _h };   // Inhalt unbekannt: gilt als ganzes Display
    _cropX = 0; _cropY = 0; _cropW = _w; _cropH = _h;

    // Speicher für das Symbol über dem Bild (optional)
    _ov = (OvData *)ps_malloc(sizeof(OvData));
    _ovBackup = (uint16_t *)ps_malloc((size_t)OV_MAX * OV_MAX * sizeof(uint16_t));
    if (_ov && _ovBackup) {
      memset(_ov, 0, sizeof(OvData));
    } else {
      _ov = nullptr;
      _ovBackup = nullptr;
      if (_log) _log->println("Hinweis: Kein Speicher fuer das Symbol ueber dem Bild.");
    }

    if (_log) _log->printf("Lade Frames aus %s in den PSRAM ...\n", _folder[0] ? _folder : "/");
    uint32_t t0 = millis();
    bool ok = loadFrames();
    if (_log) _log->printf("Laden dauerte %lu ms\n", (unsigned long)(millis() - t0));
    if (!ok) return false;

    computeStride();                    // Schrittweite der Automatik festlegen

    _jobQ  = xQueueCreate(1, sizeof(Job));
    _doneQ = xQueueCreate(1, sizeof(Done));
    if (!_jobQ || !_doneQ) {
      if (_log) _log->println("Fehler: Queues konnten nicht angelegt werden!");
      return false;
    }

    _req.store(0);   // als Erstes Bild 1 (Index 0) zeigen

    xTaskCreatePinnedToCore(decoderEntry, "anim_decode", 8192, this, 1, &_decoderTask, 1);
    xTaskCreatePinnedToCore(playerEntry,  "anim_player", 8192, this, 2, &_playerTask,  0);
    _started = true;
    return true;
  }

  // ---------------------------------------------------------------
  //  Steuerung (jederzeit aufrufbar, blockiert nicht)
  // ---------------------------------------------------------------

  void play()  { _playing = true; wake(); }     // automatisch abspielen
  void pause() { _playing = false; }            // Bild bleibt stehen
  void togglePlay() { if (_playing) pause(); else play(); }

  // Laufrichtung der automatischen Wiedergabe: +1 vorwärts, -1 rückwärts
  void setDirection(int dir) { _dir = (dir >= 0) ? 1 : -1; _lastDir = _dir; }
  void reverseDirection()    { setDirection(-_dir); }

  // Um delta Bilder weiter (positiv) oder zurück (negativ). Am Ende geht es mit dem
  // ersten Bild weiter (und umgekehrt). Mehrere schnelle Aufrufe addieren sich.
  void step(int delta) {
    if (_count <= 0 || delta == 0) return;
    int base = _req.load();
    if (base < 0) base = _shown;
    if (base < 0) base = 0;
    _lastDir = (delta > 0) ? 1 : -1;
    _req.store(wrap(base + delta));
    wake();
  }

  // Direkt zu einem Bild springen (0 = erstes Bild; zu große/negative Werte laufen im Kreis).
  // Mehrere schnelle Aufrufe sind erlaubt, angezeigt wird immer das zuletzt gewünschte Bild.
  void showFrame(int index) {
    if (_count <= 0) return;
    int target = wrap(index);
    int base = _req.load();
    if (base < 0) base = _shown;
    if (base >= 0) {
      // Bewegungsrichtung merken (kürzester Weg im Kreis): so wird das nächste Bild
      // schon vorab dekodiert, wenn man in dieselbe Richtung weiterwischt
      int d = target - base;
      if (d > _count / 2) d -= _count;
      else if (d < -(_count / 2)) d += _count;
      if (d != 0) _lastDir = (d > 0) ? 1 : -1;
    }
    _req.store(target);
    wake();
  }

  // Display zeitweise für eine andere Anzeige freigeben (zum Beispiel ein Menü):
  // true  = der Player hört auf zu zeichnen und die Wiedergabe steht still. Sobald isHeld() true
  //         meldet, darf ein anderer Task das Display benutzen.
  // false = der Player zeichnet das zuletzt gezeigte Bild wieder und läuft weiter.
  // Eingaben (step, showFrame, ...) werden solange ignoriert.
  void setHold(bool hold) {
    if (!_started) return;
    _holdTarget = hold;
    wake();
  }

  // Wird nur aufgerufen, solange das Display angehalten ist (isHeld()): Die Helligkeit wurde
  // von außen auf level gesetzt, der Player übernimmt den Wert, ohne das Display anzufassen.
  void syncBrightness(uint8_t level) {
    _brCur = _brGoal = level;
    _brFrom = level;
    _brReq = _brSeenReq = (uint32_t)level;
  }

  // Schlafmodus: true = Bild ausblenden und das Display ausschalten, die Wiedergabe steht still.
  // false = aufwachen: Display an, das zuletzt gezeigte Bild blendet ein und die Automatik läuft
  // mit sanftem Anlauf weiter. Eingaben (step, showFrame, ...) werden im Schlaf ignoriert.
  void setSleep(bool sleep) {
    if (!_started) return;
    _sleepTarget = sleep;
    wake();
  }

  // Ausrichtung des Bildes: false = normal, true = um 180 Grad gedreht (Board über Kopf).
  // Läuft die Wiedergabe schon, dreht sich das aktuelle Bild mit einer kurzen Animation
  // und die Bildfolge läuft danach beim selben Bild weiter (auch pausiert bleibt alles
  // wie es ist). Vor begin() wird die Ausrichtung ohne Animation übernommen.
  void setUpsideDown(bool upsideDown) {
    _flipTarget = upsideDown;
    if (!_started) _flipActive = upsideDown;
    wake();
  }

  // ---------------------------------------------------------------
  //  Abfragen
  // ---------------------------------------------------------------

  bool isUpsideDown() const { return _flipTarget; }
  bool isAsleep()     const { return _asleep; }     // true, sobald das Display wirklich aus ist
  bool isHeld()       const { return _held; }       // true, sobald der Player das Display freigegeben hat

  bool isRunning()   const { return _started; }
  bool isPlaying()   const { return _playing; }
  int  direction()   const { return _dir; }
  int  frameCount()  const { return _count; }
  int  currentFrame() const { return _shown; }   // zuletzt angezeigtes Bild (0-basiert), -1 = noch keins

private:
  enum JobKind { JOB_DECODE = 0, JOB_ROTATE = 1, JOB_FLIP = 2 };
  struct Job  { int kind; int frame; int buf; int src; float angle; float scale; };
  struct Done { int frame; int buf; bool ok; uint32_t us; };

  Arduino_GFX *_gfx;
  Print       *_log   = nullptr;
  uint32_t     _fps   = 22;
  bool         _stats = true;
  bool         _started = false;

  int    _w = 0, _h = 0;
  size_t _frameBytes = 0;

  // Komprimierte JPEG-Frames (PSRAM)
  uint8_t *_jpgData[MAX_FRAMES];
  size_t   _jpgSize[MAX_FRAMES];
  volatile int _count = 0;

  // Vollbild-Puffer (PSRAM): einer wird gesendet, der andere dekodiert.
  // Der dritte wird nur für die Drehanimation gebraucht.
  uint16_t *_fbuf[3] = { nullptr, nullptr, nullptr };
  uint16_t *_decodeTarget = nullptr;
  volatile bool _decodeFlip = false;  // aktueller Dekodier-Auftrag legt das Bild um 180 Grad gedreht ab
  JPEGDEC   _jpeg;

  QueueHandle_t _jobQ = nullptr;      // Auftrag an den Decoder (höchstens einer gleichzeitig)
  QueueHandle_t _doneQ = nullptr;     // Ergebnis vom Decoder
  TaskHandle_t  _decoderTask = nullptr;
  TaskHandle_t  _playerTask  = nullptr;

  // Zustand, der von außen (loop) gesetzt und im Player-Task gelesen wird
  std::atomic<int> _req{-1};          // gewünschtes Bild (-1 = keins angefordert)
  volatile bool _playing = true;
  volatile int  _dir     = 1;         // Richtung der automatischen Wiedergabe
  volatile int  _lastDir = 1;         // letzte Bewegungsrichtung (für das Vorab-Dekodieren)
  volatile int  _stride  = 1;         // Schrittweite der automatischen Wiedergabe (wird in begin() bestimmt)
  volatile float _rampSecs  = 0.0f;   // Dauer des Anlaufs (0 = aus)
  volatile float _rampStart = 0.3f;   // Tempo am Anfang des Anlaufs (Anteil vom vollen Tempo)
  int           _strideSetting = 1;   // gewünschte feste Schrittweite (0 = aus der Umdrehungsdauer berechnen)
  float         _revSecs = 0.0f;      // gewünschte Umdrehungsdauer der Automatik in Sekunden
  volatile int  _shown   = -1;        // zuletzt angezeigtes Bild
  volatile bool _abort   = false;     // laufendes Dekodieren abbrechen
  void (*_hookBrightness)(uint8_t) = nullptr;   // Schlafmodus: Helligkeit setzen
  void (*_hookOff)() = nullptr;                 // Schlafmodus: Display aus
  void (*_hookOn)()  = nullptr;                 // Schlafmodus: Display an
  uint32_t      _sleepFadeMs = 250;
  // Helligkeit: _brReq ist der Wunsch von außen (Fade-Dauer in ms << 8 | Helligkeit)
  volatile uint32_t _brReq = 255;
  uint32_t      _brSeenReq = 255;     // zuletzt übernommener Wunsch
  uint8_t       _brCur = 255;         // Helligkeit, die das Display gerade hat
  uint8_t       _brGoal = 255;        // Ziel der laufenden Änderung
  int           _brFrom = 255;
  uint32_t      _brT0 = 0, _brDur = 0;
  volatile bool _holdTarget = false;  // gewünscht: Display freigeben (true)
  volatile bool _held = false;        // Display ist freigegeben
  volatile bool _sleepTarget = false; // gewünscht: schlafen (true) oder wach (false)
  volatile bool _asleep = false;      // Display ist wirklich aus
  volatile bool _flipTarget = false;  // gewünschte Ausrichtung (true = um 180 Grad gedreht)
  volatile bool _flipActive = false;  // Ausrichtung, in der gerade dekodiert und angezeigt wird
  uint32_t      _flipAnimMs = 350;    // Dauer der Drehanimation

  // Bildausschnitt auf dem Display (aus dem JPEG-Kommentar). Ohne Kommentar ist es das ganze Display.
  struct Rect { int x, y, w, h; };
  int  _cropX = 0, _cropY = 0, _cropW = 0, _cropH = 0;
  Rect _bufRect[3] = { {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0} };   // Bereich, in den zuletzt dekodiert wurde (der Rest ist schwarz)
  int  _decodeOffX = 0, _decodeOffY = 0;    // Versatz des gerade dekodierten Bildes (nur der Decoder-Task)

  static const int FOLDER_MAX = 96;   // längster Ordner-Pfad (mit Endnull)
  char          _folder[FOLDER_MAX] = "";   // Ordner der Bilder auf der SD-Karte ("" = Hauptverzeichnis)
  char          _reloadFolder[FOLDER_MAX] = "";     // gewünschter neuer Ordner (nur mit _reloadReq gültig)
  std::atomic<bool> _reloadReq{false};      // der Player-Task soll einen anderen Satz laden
  std::atomic<int>  _reloadState{0};        // RELOAD_IDLE ... RELOAD_LOST
  volatile int      _loadTotal = 0;         // erwartete Bildanzahl beim Laden (0 = noch unbekannt)

  // Symbol über dem Bild
  static const int OV_MAX = 64;       // größte Kantenlänge in Pixeln
  struct OvData {
    int  x, y, w, h;
    bool active;
    uint8_t fg[OV_MAX * OV_MAX];      // Deckkraft des weißen Symbols
    uint8_t bg[OV_MAX * OV_MAX];      // Deckkraft der dunklen Unterlage
  };
  OvData   *_ov = nullptr;            // gemeinsam genutzt (PSRAM), nur unter ovLock() anfassen
  uint16_t *_ovBackup = nullptr;      // gesicherte Pixel unter dem Symbol (nur der Player-Task)
  std::atomic<bool> _ovBusy{false};   // kurze Sperre für _ov
  std::atomic<bool> _ovDirty{false};  // das Symbol wurde geändert

  // ---------------------------------------------------------------
  //  Hilfsfunktionen
  // ---------------------------------------------------------------

  static AnimationPlayer *&self() {
    static AnimationPlayer *p = nullptr;
    return p;
  }

  int wrap(int i) const {
    if (_count <= 0) return 0;
    i %= _count;
    if (i < 0) i += _count;
    return i;
  }

  void wake() {
    if (_playerTask) xTaskNotifyGive(_playerTask);
  }

  // Kurze Sperre für die Symbol-Daten (der Abschnitt dauert nur Mikrosekunden)
  void ovLock()   { while (_ovBusy.exchange(true, std::memory_order_acquire)) { } }
  void ovUnlock() { _ovBusy.store(false, std::memory_order_release); }

  // Legt das Symbol in den Puffer (die Pixel sind Big-Endian RGB565). Die überdeckten Pixel werden
  // vorher gesichert. Rückgabe true = es wurde etwas verändert (ox, oy, ow, oh = der Bereich).
  bool overlayApply(uint16_t *buf, int &ox, int &oy, int &ow, int &oh) {
    if (!_ov || !_ovBackup) return false;
    ovLock();
    if (!_ov->active) { ovUnlock(); return false; }
    int x0 = _ov->x, y0 = _ov->y, w = _ov->w, h = _ov->h;
    int sx = 0, sy = 0;                                       // Versatz in der Maske, falls links/oben abgeschnitten
    if (x0 < 0) { sx = -x0; w -= sx; x0 = 0; }
    if (y0 < 0) { sy = -y0; h -= sy; y0 = 0; }
    if (x0 + w > _w) w = _w - x0;
    if (y0 + h > _h) h = _h - y0;
    if (w <= 0 || h <= 0) { ovUnlock(); return false; }

    for (int j = 0; j < h; j++) {
      uint16_t *row = buf + (size_t)(y0 + j) * _w + x0;
      memcpy(_ovBackup + (size_t)j * w, row, (size_t)w * 2);
      const uint8_t *fg = _ov->fg + (size_t)(sy + j) * _ov->w + sx;
      const uint8_t *bg = _ov->bg + (size_t)(sy + j) * _ov->w + sx;
      for (int i = 0; i < w; i++) {
        const int a = fg[i], b = bg[i];
        if (!a && !b) continue;
        const uint16_t px = __builtin_bswap16(row[i]);
        int r = (px >> 11) & 31, g = (px >> 5) & 63, bl = px & 31;
        if (b) {                                              // dunkle Unterlage: Pixel abdunkeln
          const int k = 255 - b;
          r = (r * k + 127) / 255; g = (g * k + 127) / 255; bl = (bl * k + 127) / 255;
        }
        if (a) {                                              // weißes Symbol: zu Weiß überblenden
          r  += ((31 - r)  * a + 127) / 255;
          g  += ((63 - g)  * a + 127) / 255;
          bl += ((31 - bl) * a + 127) / 255;
        }
        row[i] = __builtin_bswap16((uint16_t)((r << 11) | (g << 5) | bl));
      }
    }
    ox = x0; oy = y0; ow = w; oh = h;
    ovUnlock();
    return true;
  }

  // Stellt die gesicherten Pixel wieder her, damit derselbe Puffer später unverändert neu gesendet werden kann
  void overlayRestore(uint16_t *buf, int ox, int oy, int ow, int oh) {
    for (int j = 0; j < oh; j++) {
      memcpy(buf + (size_t)(oy + j) * _w + ox, _ovBackup + (size_t)j * ow, (size_t)ow * 2);
    }
  }

  // Sendet einen Puffer auf das Display, mit dem Symbol darüber (falls eines gesetzt ist)
  void sendFrame(uint16_t *buf) {
    int ox = 0, oy = 0, ow = 0, oh = 0;
    const bool applied = overlayApply(buf, ox, oy, ow, oh);
    _gfx->draw16bitBeRGBBitmap(0, 0, buf, _w, _h);
    if (applied) overlayRestore(buf, ox, oy, ow, oh);
  }

  // Bis zum Zeitpunkt targetUs warten: grob schlafen (gibt die CPU frei), Rest genau abwarten.
  // Kommt währenddessen ein Wunsch von außen (step/showFrame) oder pause(), wird sofort
  // abgebrochen (Rückgabe false), damit Eingaben auch bei langsamem Tempo sofort wirken.
  bool waitOrInterrupt(uint32_t targetUs) {
    for (;;) {
      if (_req.load() >= 0 || !_playing || _flipTarget != _flipActive || _sleepTarget != _asleep || _holdTarget != _held) return false;
      int32_t w = (int32_t)(targetUs - micros());
      if (w <= 0) return true;
      if (w > 2000) {
        int32_t ms = (w - 1000) / 1000;
        if (ms > 10) ms = 10;                                   // in kurzen Scheiben schlafen
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ms));            // wacht früher auf, wenn play()/step()/showFrame() aufgerufen wird
      }
    }
  }

  // Zeit zwischen zwei Bildern der Automatik. Während des Anlaufs ist sie länger und
  // wird bis zur normalen Periode kürzer: schnell am Anfang, sanft am Ende (Ease-out).
  // So bleibt die Phase mit sehr langen Bild-Pausen, in der man einzelne Sprünge sieht, kurz.
  uint32_t rampedPeriod(uint32_t period, uint32_t rampStartUs) const {
    const float secs = _rampSecs;
    if (secs <= 0.0f || period == 0) return period;
    float x = (float)(micros() - rampStartUs) / (secs * 1000000.0f);
    if (x >= 1.0f) return period;
    if (x < 0.0f) x = 0.0f;
    float s = 1.0f - (1.0f - x) * (1.0f - x);        // Ease-out
    float factor = _rampStart + (1.0f - _rampStart) * s;
    return (uint32_t)((float)period / factor);
  }

  bool rampActive(uint32_t period, uint32_t rampStartUs) const {
    const float secs = _rampSecs;
    return secs > 0.0f && period > 0 && (micros() - rampStartUs) < (uint32_t)(secs * 1000000.0f);
  }

  // JPEGDEC ruft das für jeden dekodierten Block auf -> in den Vollbild-Puffer kopieren
  static int drawCb(JPEGDRAW *p) {
    AnimationPlayer *s = self();
    if (s->_abort) return 0;   // Abbruch angefordert -> Dekodieren beenden

    const int ax = p->x + s->_decodeOffX;     // Lage auf dem Display (bei beschnittenen Bildern verschoben)
    const int ay = p->y + s->_decodeOffY;
    int w = (ax + p->iWidth  > s->_w) ? s->_w - ax : p->iWidth;
    int h = (ay + p->iHeight > s->_h) ? s->_h - ay : p->iHeight;
    if (w <= 0 || h <= 0) return 1;

    if (s->_decodeFlip) {
      // Um 180 Grad gedreht ablegen: Zeilen und Pixel in umgekehrter Reihenfolge
      for (int row = 0; row < h; row++) {
        uint16_t *d = s->_decodeTarget + (size_t)(s->_h - 1 - (ay + row)) * s->_w + (s->_w - 1 - ax);
        const uint16_t *sp = p->pPixels + (size_t)row * p->iWidth;
        for (int c = 0; c < w; c++) d[-c] = sp[c];
      }
      return 1;
    }

    uint16_t *dst = s->_decodeTarget + (size_t)ay * s->_w + ax;
    uint16_t *src = p->pPixels;
    for (int row = 0; row < h; row++) {
      memcpy(dst, src, w * 2);
      dst += s->_w;
      src += p->iWidth;
    }
    return 1;
  }

  // Liest alle JPEGs einmalig von der SD-Karte in den PSRAM
  bool loadFrames() {
    _count = 0;
    _cropX = 0; _cropY = 0; _cropW = _w; _cropH = _h;   // zunächst Vollbild
    _loadTotal = probeFrameCount();                 // erwartete Anzahl, nur für die Fortschrittsanzeige
    size_t total = 0;
    const size_t reserve = 64 * 1024;   // etwas PSRAM für das System übrig lassen

    for (int i = 0; i < MAX_FRAMES; i++) {
      char name[FOLDER_MAX + 16];
      snprintf(name, sizeof(name), "%s/%d.jpg", _folder, i + 1);

      if (!SD_MMC.exists(name)) break;   // Ende der Sequenz

      File f = SD_MMC.open(name, FILE_READ);
      if (!f) {
        if (_log) _log->printf("Fehler beim Oeffnen: %s\n", name);
        return false;
      }

      size_t sz = f.size();
      if (sz == 0 || ESP.getFreePsram() < sz + reserve) {
        if (_log) _log->printf("Fehler bei %s: leere Datei oder PSRAM voll (%u KB frei)\n",
                               name, (unsigned)(ESP.getFreePsram() / 1024));
        f.close();
        return false;
      }

      uint8_t *buf = (uint8_t *)ps_malloc(sz);
      if (!buf) {
        if (_log) _log->printf("Fehler: ps_malloc fehlgeschlagen bei %s\n", name);
        f.close();
        return false;
      }

      size_t got = f.read(buf, sz);
      f.close();
      if (got != sz) {
        if (_log) _log->printf("Fehler: %s unvollstaendig gelesen\n", name);
        free(buf);
        return false;
      }

      _jpgData[i] = buf;
      _jpgSize[i] = sz;
      total += sz;
      _count = i + 1;
    }

    if (_count == 0) {
      if (_log) {
        _log->printf("Fehler: %s/1.jpg nicht gefunden!\n", _folder);
        char alt[FOLDER_MAX + 16];
        snprintf(alt, sizeof(alt), "%s/1.png", _folder);
        if (_folder[0] && !SD_MMC.exists(_folder)) {
          _log->printf("Hinweis: Den Ordner %s gibt es auf der SD-Karte nicht.\n", _folder);
        } else if (SD_MMC.exists(alt)) {
          _log->println("Hinweis: Im Ordner liegen PNG-Dateien. Der Player braucht JPEGs (1.jpg, 2.jpg, ...), bitte mit convert_frames.py umwandeln.");
        }
      }
      return false;
    }

    // Bildausschnitt aus dem Kommentar des ersten Bildes (fehlt er oder ist er ungültig: Vollbild)
    {
      CropInfo ci;
      if (_count > 0 && jpegCropFromData(_jpgData[0], _jpgSize[0], _w, _h, ci)) {
        _cropX = ci.x; _cropY = ci.y; _cropW = ci.w; _cropH = ci.h;
        if (_log) _log->printf("Bildausschnitt: x=%d y=%d %dx%d (%d %% der Flaeche, der Rest bleibt schwarz)\n",
                               _cropX, _cropY, _cropW, _cropH, (int)(((long)_cropW * _cropH * 100) / ((long)_w * _h)));
      }
    }

    if (_log) _log->printf("%d Frames geladen: %u KB gesamt, Ø %u KB pro Frame, freier PSRAM: %u KB\n",
                           _count, (unsigned)(total / 1024), (unsigned)(total / _count / 1024),
                           (unsigned)(ESP.getFreePsram() / 1024));
    return true;
  }

  // Gibt es das Bild mit dieser Nummer (1 = erstes) im Ordner?
  bool frameFileExists(int number) {
    char name[FOLDER_MAX + 16];
    snprintf(name, sizeof(name), "%s/%d.jpg", _folder, number);
    return SD_MMC.exists(name);
  }

  // Bestimmt die Bildanzahl mit wenigen Dateiabfragen (die Bilder sind lückenlos ab 1 nummeriert):
  // erst verdoppeln, dann eingrenzen. Bei 360 Bildern sind das etwa 18 Abfragen statt 360.
  int probeFrameCount() {
    if (!frameFileExists(1)) return 0;
    int lo = 1, hi = 2;                             // lo gibt es sicher
    while (hi <= MAX_FRAMES && frameFileExists(hi)) { lo = hi; hi *= 2; }
    if (hi > MAX_FRAMES) hi = MAX_FRAMES + 1;       // mehr als MAX_FRAMES werden ohnehin nicht geladen
    while (hi - lo > 1) {
      const int mid = (lo + hi) / 2;
      if (frameFileExists(mid)) lo = mid; else hi = mid;
    }
    return lo;
  }

  // Normalisiert einen Ordner-Pfad: Schrägstrich am Anfang ergänzen, am Ende entfernen, aus
  // Rückwärts-Schrägstrichen normale machen. out muss FOLDER_MAX Zeichen fassen. false = zu lang.
  static bool normalizeFolder(const char *in, char *out) {
    size_t n = 0;
    if (in) {
      const char *s = in;
      while (*s == ' ') s++;                                   // Leerzeichen am Anfang
      if (*s && *s != '/' && *s != '\\') out[n++] = '/';        // Schrägstrich am Anfang ergänzen
      for (; *s; s++) {
        if (n >= FOLDER_MAX - 1) return false;                 // zu lang
        out[n++] = (*s == '\\') ? '/' : *s;
      }
    }
    while (n > 0 && (out[n - 1] == '/' || out[n - 1] == ' ')) n--;   // Schrägstriche und Leerzeichen am Ende entfernen
    out[n] = '\0';
    return true;
  }

  // Schrittweite der Automatik aus den Einstellungen und der Bildanzahl bestimmen
  void computeStride() {
    int stride = _strideSetting;
    if (stride <= 0) {
      stride = 1;
      if (_revSecs > 0.0f && _fps > 0) {
        stride = (int)floorf((float)_count / ((float)_fps * _revSecs) + 0.5f);
        if (stride < 1) stride = 1;
      }
    }
    _stride = stride;
    if (_log && _fps > 0 && _count > 0) {
      _log->printf("Automatik: jedes %d. Bild bei %lu FPS -> eine Umdrehung in ca. %.1f s\n",
                   stride, (unsigned long)_fps, (float)_count / ((float)_fps * stride));
    }
  }

  // Gibt alle geladenen Bilder frei
  void freeFrames() {
    const int n = _count;
    _count = 0;
    for (int i = 0; i < n; i++) { free(_jpgData[i]); _jpgData[i] = nullptr; _jpgSize[i] = 0; }
  }

  // Lädt den Satz aus _reloadFolder. Nur im Player-Task, bei freigegebenem Display und ohne laufenden Auftrag.
  void doReload(int &cur, int &curBuf, bool &curValid) {
    char oldFolder[FOLDER_MAX];
    memcpy(oldFolder, _folder, FOLDER_MAX);
    if (_log) _log->printf("Wechsle das Modell: %s -> %s\n", oldFolder[0] ? oldFolder : "/", _reloadFolder);
    const uint32_t t0 = millis();

    freeFrames();                                   // erst den alten Satz freigeben, sonst reicht der PSRAM nicht
    memcpy(_folder, _reloadFolder, FOLDER_MAX);
    int result = RELOAD_OK;
    if (!loadFrames()) {
      freeFrames();
      memcpy(_folder, oldFolder, FOLDER_MAX);
      if (_log) _log->printf("Fehler: %s konnte nicht geladen werden, lade wieder %s\n", _reloadFolder, oldFolder[0] ? oldFolder : "/");
      if (loadFrames()) {
        result = RELOAD_FAILED;
      } else {
        freeFrames();
        result = RELOAD_LOST;
        if (_log) _log->println("Fehler: auch der bisherige Satz liess sich nicht laden!");
      }
    }
    computeStride();

    cur = (_count > 0) ? 0 : -1;                    // danach gilt Bild 1 des neuen Satzes als das gezeigte
    curBuf = -1;
    curValid = false;
    _shown = cur;
    _req.store(-1);
    if (_log) _log->printf("Modellwechsel beendet nach %lu ms\n", (unsigned long)(millis() - t0));
    _reloadState.store(result);
  }

  // ---------------------------------------------------------------
  //  Decoder-Task (Core 1): führt Dekodier-Aufträge aus
  // ---------------------------------------------------------------

  static void decoderEntry(void *arg) { ((AnimationPlayer *)arg)->decoderLoop(); }

  // Löscht einen Bereich des Puffers (schwarz)
  void clearRect(uint16_t *buf, const Rect &r) {
    if (r.w <= 0 || r.h <= 0) return;
    if (r.x == 0 && r.w >= _w) {
      memset(buf + (size_t)r.y * _w, 0, (size_t)r.h * _w * 2);
      return;
    }
    for (int row = 0; row < r.h; row++) memset(buf + (size_t)(r.y + row) * _w + r.x, 0, (size_t)r.w * 2);
  }

  // Sorgt dafür, dass im Puffer b außerhalb des Bereichs "want", in den gleich dekodiert wird, nur Schwarz steht.
  // Nur wenn sich der Bereich ändert (anderes Modell, Drehung um 180 Grad), wird der alte gelöscht.
  void prepareBuffer(int b, const Rect &want) {
    Rect &have = _bufRect[b];
    if (have.x == want.x && have.y == want.y && have.w == want.w && have.h == want.h) return;
    const bool wantFull = (want.x == 0 && want.y == 0 && want.w >= _w && want.h >= _h);
    if (!wantFull) clearRect(_fbuf[b], have);       // sonst überschreibt das Dekodieren ohnehin alles
    have = want;
  }

  bool decodeInto(int frame, int buf) {
    uint16_t *dst = _fbuf[buf];
    _decodeTarget = dst;
    bool ok = false;
    if (_jpeg.openRAM(_jpgData[frame], (int)_jpgSize[frame], drawCb)) {
      const int iw = _jpeg.getWidth(), ih = _jpeg.getHeight();
      // Hat das Bild die Größe des Ausschnitts, kommt es an dessen Stelle, sonst (zum Beispiel Vollbild) an die Stelle 0/0
      if (iw == _cropW && ih == _cropH) { _decodeOffX = _cropX; _decodeOffY = _cropY; }
      else                              { _decodeOffX = 0;      _decodeOffY = 0; }
      int rw = (_decodeOffX + iw > _w) ? _w - _decodeOffX : iw;
      int rh = (_decodeOffY + ih > _h) ? _h - _decodeOffY : ih;
      Rect want = { _decodeOffX, _decodeOffY, rw, rh };
      if (_decodeFlip) want = { _w - (_decodeOffX + rw), _h - (_decodeOffY + rh), rw, rh };   // gespiegelt
      prepareBuffer(buf, want);
      _jpeg.setPixelType(RGB565_BIG_ENDIAN);   // CO5300 erwartet Big-Endian -> kein Byte-Tausch nötig
      ok = (_jpeg.decode(0, 0, 0) != 0);
      _jpeg.close();
    }
    return ok;
  }

  void decoderLoop() {
    for (;;) {
      Job job;
      xQueueReceive(_jobQ, &job, portMAX_DELAY);

      uint32_t t0 = micros();
      bool ok = true;
      if (job.kind == JOB_DECODE) {
        _decodeFlip = _flipActive;
        ok = decodeInto(job.frame, job.buf);
      } else if (job.kind == JOB_ROTATE) {
        rotateScale(_fbuf[job.src], _fbuf[job.buf], _w, _h, job.angle, job.scale);
        _bufRect[job.buf] = { 0, 0, _w, _h };   // der ganze Puffer wurde überschrieben
      } else {
        flip180(_fbuf[job.src], _fbuf[job.buf], (size_t)_w * _h);
        _bufRect[job.buf] = { 0, 0, _w, _h };
      }

      Done d = { job.frame, job.buf, ok, micros() - t0 };
      xQueueSend(_doneQ, &d, portMAX_DELAY);
    }
  }

  // Es läuft immer höchstens ein Auftrag. Darauf achtet der Player-Task.
  void postJob(int frame, int buf) {
    _abort = false;
    Job j = { JOB_DECODE, frame, buf, 0, 0.0f, 1.0f };
    xQueueSend(_jobQ, &j, portMAX_DELAY);
  }

  void postRender(int kind, int src, int dst, float angle, float scale) {
    Job j = { kind, -1, dst, src, angle, scale };
    xQueueSend(_jobQ, &j, portMAX_DELAY);
  }

  // Ein Puffer, der nicht src ist und nie der dritte (nur als Notlösung ohne dritten Puffer)
  static int otherBuf(int b) { return (b == 0) ? 1 : 0; }

  // Ein vorhandener Puffer, der weder a noch b ist (-1 = keiner)
  int pickBuf(int a, int b) const {
    for (int i = 0; i < 3; i++) if (_fbuf[i] && i != a && i != b) return i;
    return -1;
  }

  // ---------------------------------------------------------------
  //  Drehen (Ausrichtung des Bildes)
  // ---------------------------------------------------------------

  // Das ganze Bild um 180 Grad drehen (Pixel in umgekehrter Reihenfolge)
  static void flip180(const uint16_t *src, uint16_t *dst, size_t n) {
    for (size_t i = 0; i < n; i++) dst[i] = src[n - 1 - i];
  }

  // Bild um die Bildmitte drehen (angle in Bogenmaß, positiv = im Uhrzeigersinn) und mit
  // scale verkleinern/vergrößern. Der Rest bleibt schwarz. Rechnet mit Festkomma und
  // schreibt Zeile für Zeile.
  static void rotateScale(const uint16_t *src, uint16_t *dst, int W, int H, float angle, float scale) {
    const float cs = cosf(angle) / scale;
    const float sn = sinf(angle) / scale;
    const int32_t a = (int32_t)lroundf(cs * 65536.0f);     // Schritt der Quell-X pro Ziel-X
    const int32_t b = (int32_t)lroundf(sn * 65536.0f);     // Schritt der Quell-Y pro Ziel-X (negativ)
    const float cx = (W - 1) * 0.5f, cy = (H - 1) * 0.5f;

    for (int y = 0; y < H; y++) {
      const float py = (float)y - cy;
      int32_t u = (int32_t)lroundf((cs * (-cx) + sn * py + cx) * 65536.0f) + 0x8000;   // +0.5 zum Runden
      int32_t v = (int32_t)lroundf((sn * cx + cs * py + cy) * 65536.0f) + 0x8000;
      uint16_t *d = dst + (size_t)y * W;
      for (int x = 0; x < W; x++) {
        const int32_t sx = u >> 16;
        const int32_t sy = v >> 16;
        d[x] = (((uint32_t)sx < (uint32_t)W) && ((uint32_t)sy < (uint32_t)H)) ? src[sy * W + sx] : 0;
        u += a;
        v -= b;
      }
    }
  }

  // Während der Drehung wird das Bild sanft verkleinert (bei 90 Grad auf 75 %) und am Ende
  // wieder auf 100 %. So bleibt das gedrehte Bild besser im Display. Die Ecken dürfen dabei
  // abgeschnitten werden, sie sind bei deinen Bildern schwarz.
  float shrinkScale(float angle) const { return 1.0f - 0.25f * fabsf(sinf(angle)); }

  // Auftrag für den nächsten Schritt der Drehanimation abschicken (je nach vergangener Zeit).
  // Rückgabe true = das war das Endbild (exakt um 180 Grad gedreht).
  bool postFlipStep(int src, int dst, uint32_t t0Us, uint32_t durUs, float dir) {
    const uint32_t el = micros() - t0Us;
    if (el >= durUs) {
      postRender(JOB_FLIP, src, dst, 0.0f, 1.0f);
      return true;
    }
    const float x = (float)el / (float)durUs;
    const float s = x * x * (3.0f - 2.0f * x);            // sanfter Start und sanftes Ende
    const float angle = dir * 3.14159265f * s;
    postRender(JOB_ROTATE, src, dst, angle, shrinkScale(angle));
    return false;
  }

  // ---------------------------------------------------------------
  //  Schlafmodus (läuft im Player-Task)
  // ---------------------------------------------------------------

  // Helligkeit in kurzen Schritten von from nach to ändern
  void fadeBrightness(uint8_t from, uint8_t to, uint32_t ms) {
    if (!_hookBrightness) return;
    if (ms == 0) { _hookBrightness(to); return; }
    const uint32_t t0 = millis();
    for (;;) {
      uint32_t el = millis() - t0;
      if (el >= ms) break;
      float x = (float)el / (float)ms;
      _hookBrightness((uint8_t)((float)from + ((float)to - (float)from) * x));
      vTaskDelay(pdMS_TO_TICKS(15));
    }
    _hookBrightness(to);
  }

  // Neuen Helligkeitswunsch übernehmen, ohne etwas am Display zu ändern (im Schlaf)
  void takeBrightnessRequest() {
    const uint32_t req = _brReq;
    _brSeenReq = req;
    _brGoal = (uint8_t)(req & 0xFF);
  }

  // Läuft in jedem Durchgang der Player-Schleife: nimmt neue Helligkeitswünsche an und
  // führt die laufende sanfte Änderung ein Stück weiter
  void stepBrightness() {
    const uint32_t req = _brReq;
    if (req != _brSeenReq) {
      _brSeenReq = req;
      _brGoal = (uint8_t)(req & 0xFF);
      _brDur  = req >> 8;
      _brFrom = _brCur;
      _brT0   = millis();
    }
    if (_brCur == _brGoal) return;
    const uint32_t el = millis() - _brT0;
    uint8_t level;
    if (_brDur == 0 || el >= _brDur) {
      level = _brGoal;
    } else {
      level = (uint8_t)((float)_brFrom + ((float)_brGoal - (float)_brFrom) * ((float)el / (float)_brDur));
    }
    if (level != _brCur) {
      _brCur = level;
      if (_hookBrightness) _hookBrightness(level);
    }
  }

  void doSleep(bool &inflight) {
    if (inflight) {                         // laufendes Vorab-Dekodieren beenden
      _abort = true;
      Done d;
      xQueueReceive(_doneQ, &d, portMAX_DELAY);
      inflight = false;
      _abort = false;
    }
    _playing = false;
    _req.store(-1);
    fadeBrightness(_brCur, 0, _sleepFadeMs);
    _brCur = 0;
    takeBrightnessRequest();              // ein offener Helligkeitswunsch gilt erst beim Aufwachen
    if (_hookOff) _hookOff();
    _asleep = true;
    _held = _holdTarget;                  // ein Menü, das vorher geschlossen wurde, ist damit auch freigegeben
  }

  // Display freigeben: Vorab-Dekodieren beenden, Helligkeit endgültig setzen
  void doHold(bool &inflight) {
    if (inflight) {
      _abort = true;
      Done d;
      xQueueReceive(_doneQ, &d, portMAX_DELAY);
      inflight = false;
      _abort = false;
    }
    _req.store(-1);
    takeBrightnessRequest();
    if (_brCur != _brGoal) {
      _brCur = _brGoal;
      if (_hookBrightness) _hookBrightness(_brCur);
    }
    _held = true;                          // ab jetzt zeichnet der Player nicht mehr
  }

  // Display zurücknehmen: das zuletzt gezeigte Bild neu zeichnen
  void doRelease(int cur, int &curBuf, bool &curValid) {
    if (cur >= 0) {
      if (!curValid || curBuf < 0) {       // Puffer nicht mehr gültig: Bild neu dekodieren
        const int b = pickBuf(curBuf, -1);
        postJob(cur, b);
        Done d;
        xQueueReceive(_doneQ, &d, portMAX_DELAY);
        curBuf = b;
        curValid = true;
      }
      sendFrame(_fbuf[curBuf]);
    }
    _req.store(-1);
    _held = false;
  }

  void doWake(int cur, int &curBuf, bool &curValid) {
    takeBrightnessRequest();
    if (_hookOn) _hookOn();
    if (_hookBrightness) _hookBrightness(0);          // beim Einschalten noch dunkel bleiben
    if (cur >= 0) {
      // Das zuletzt gezeigte Bild neu zeichnen (der Bildspeicher des Displays ist nach dem Schlafen nicht sicher erhalten)
      if (!curValid || curBuf < 0) {
        const int b = pickBuf(curBuf, -1);
        postJob(cur, b);
        Done d;
        xQueueReceive(_doneQ, &d, portMAX_DELAY);
        curBuf = b;
        curValid = true;
      }
      sendFrame(_fbuf[curBuf]);
    }
    fadeBrightness(0, _brGoal, _sleepFadeMs);
    _brCur = _brGoal;
    _req.store(-1);
    _asleep = false;
    _playing = true;                                  // Automatik läuft wieder (mit sanftem Anlauf)
  }

  // Dreht das angezeigte Bild um 180 Grad (kurze Animation) und stellt danach die Ausrichtung
  // für alle weiteren Bilder um. Läuft im Player-Task.
  void runFlip(int cur, int &curBuf, bool &curValid, bool &inflight) {
    const bool target = _flipTarget;

    // Ein laufendes Vorab-Dekodieren beenden (der Decoder wird für die Drehung gebraucht)
    if (inflight) {
      _abort = true;
      Done d;
      xQueueReceive(_doneQ, &d, portMAX_DELAY);
      inflight = false;
      _abort = false;
    }

    if (cur < 0 || curBuf < 0 || !curValid) {
      // Nichts zu drehen (noch nichts angezeigt, oder der Puffer des angezeigten Bildes ist schon
      // überschrieben): nur die Ausrichtung umstellen und dasselbe Bild gleich neu anzeigen
      _flipActive = target;
      if (cur >= 0 && _req.load() < 0) _req.store(cur);
      return;
    }

    const int S = curBuf;                 // Quelle: das angezeigte Bild (bleibt unverändert)

    if (_flipAnimMs == 0 || !_fbuf[2]) {  // ohne Animation: sofort das gedrehte Bild zeigen
      const int dst = pickBuf(S, -1);
      postRender(JOB_FLIP, S, dst, 0.0f, 1.0f);
      Done d;
      xQueueReceive(_doneQ, &d, portMAX_DELAY);
      sendFrame(_fbuf[dst]);
      curBuf = dst;
      curValid = true;
      _flipActive = target;
      return;
    }

    // Mit Animation: Ein Bild wird gerendert (Core 1), während das vorige gesendet wird (Core 0)
    const uint32_t durUs = _flipAnimMs * 1000UL;
    const float dir = target ? 1.0f : -1.0f;              // hin: im Uhrzeigersinn, zurück: dagegen
    const uint32_t t0 = micros();
    int pending = (S + 1) % 3;            // Puffer des laufenden Auftrags
    int spare   = (S + 2) % 3;            // der andere freie Puffer
    bool pendingFinal = postFlipStep(S, pending, t0, durUs, dir);
    for (;;) {
      Done d;
      xQueueReceive(_doneQ, &d, portMAX_DELAY);           // das Bild in 'pending' ist fertig
      const int shownBuf = pending;
      const bool wasFinal = pendingFinal;
      if (!wasFinal) {
        pending = spare;                                  // nächstes Bild gleich rendern lassen
        pendingFinal = postFlipStep(S, pending, t0, durUs, dir);
        spare = shownBuf;                                 // nach dem Senden ist dieser Puffer wieder frei
      }
      sendFrame(_fbuf[shownBuf]);
      if (wasFinal) { curBuf = shownBuf; curValid = true; break; }
    }
    _flipActive = target;
  }

  // ---------------------------------------------------------------
  //  Player-Task (Core 0): wählt das nächste Bild, hält das Tempo, sendet
  // ---------------------------------------------------------------

  static void playerEntry(void *arg) { ((AnimationPlayer *)arg)->playerLoop(); }

  void playerLoop() {
    int  cur       = -1;      // aktuell angezeigtes Bild
    int  curBuf    = -1;      // Puffer, in dem es lag
    bool curValid  = false;   // enthält dieser Puffer noch genau das angezeigte Bild?
    bool inflight  = false;   // läuft gerade ein Vorab-Dekodier-Auftrag?
    int  inflFrame = -1;      // ... und für welches Bild
    uint32_t nextUs = micros();
    bool resync = true;       // nächstes Bild startet das Tempo-Raster neu
    uint32_t rampStartUs = micros();   // Beginn des sanften Anlaufs

    // Statistik (nur für ununterbrochene automatische Wiedergabe)
    uint32_t stFrames = 0, stDecUs = 0, stSendUs = 0, stStartMs = millis();
    int      stLate = 0;

    for (;;) {
      // ---- Anderen Bildersatz laden (nur bei freigegebenem Display, noch vor Schlaf und Zurücknehmen) ----
      if (_held && !_asleep && _reloadReq.exchange(false)) {
        doReload(cur, curBuf, curValid);
        continue;
      }

      // ---- 00) Schlafmodus ----
      if (_sleepTarget != _asleep) {
        if (_sleepTarget) {
          doSleep(inflight);
        } else {
          doWake(cur, curBuf, curValid);
          stFrames = 0; stDecUs = 0; stSendUs = 0; stLate = 0; stStartMs = millis();
          resync = true;                                // Automatik startet mit sanftem Anlauf neu
        }
        continue;
      }
      if (_asleep) {
        // Im Schlaf werden Eingaben ignoriert. Eine geänderte Ausrichtung wird nur vermerkt:
        // beim Aufwachen wird das Bild dann gleich richtig herum neu gezeichnet.
        _req.store(-1);
        takeBrightnessRequest();
        if (_flipTarget != _flipActive) { _flipActive = _flipTarget; curValid = false; }
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        continue;
      }

      // ---- Display für ein Menü freigeben / zurücknehmen ----
      if (_holdTarget != _held) {
        if (_holdTarget) {
          doHold(inflight);
        } else {
          doRelease(cur, curBuf, curValid);
          stFrames = 0; stDecUs = 0; stSendUs = 0; stLate = 0; stStartMs = millis();
          resync = true;
        }
        continue;
      }
      if (_held) {
        // Solange ein anderer das Display benutzt, werden Eingaben ignoriert. Eine geänderte
        // Ausrichtung wird nur vermerkt, beim Zurücknehmen wird das Bild neu gezeichnet.
        _req.store(-1);
        if (_flipTarget != _flipActive) { _flipActive = _flipTarget; curValid = false; }
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        continue;
      }

      // ---- Symbol über dem Bild geändert? Dann das angezeigte Bild noch einmal senden ----
      if (_ovDirty.exchange(false)) {
        // Läuft die Automatik, kommt das nächste Bild ohnehin gleich mit dem neuen Symbol
        const bool running = _playing && _count > 1;
        if (!running && cur >= 0 && _req.load() < 0) {
          if (curValid && curBuf >= 0) sendFrame(_fbuf[curBuf]);   // Puffer ist noch gültig: gleich neu senden
          else _req.store(cur);                                    // sonst das Bild neu dekodieren lassen
        }
      }

      // ---- Helligkeit (sanftes Abdunkeln und Aufhellen) ----
      stepBrightness();

      // ---- 0) Ausrichtung geändert? Dann das angezeigte Bild drehen ----
      if (_flipTarget != _flipActive) {
        runFlip(cur, curBuf, curValid, inflight);
        // Die Bildfolge läuft beim selben Bild weiter, ohne neuen Anlauf
        stFrames = 0; stDecUs = 0; stSendUs = 0; stLate = 0; stStartMs = millis();
        if (_playing) {
          resync = false;
          nextUs = micros() + (_fps ? (1000000UL / _fps) : 0);
          rampStartUs = micros() - (uint32_t)(_rampSecs * 1000000.0f) - 1;
        } else {
          resync = true;
        }
        continue;
      }

      // ---- 1) Was soll als Nächstes angezeigt werden? ----
      int  want = _req.exchange(-1);              // Wunsch von außen (step/showFrame)
      const bool user = (want >= 0);
      const bool playing = _playing;
      const int  dir = _dir;
      const int  lastDir = _lastDir;
      const int  stride = _stride;

      if (!user) {
        if (!playing || _count <= 1) {
          // Nichts zu tun: schlafen, bis play()/step()/showFrame() aufgerufen wird.
          // Läuft gerade eine Helligkeitsänderung, wird zwischendurch kurz aufgewacht.
          resync = true;
          const bool fading = (_brCur != _brGoal) || (_brReq != _brSeenReq);
          ulTaskNotifyTake(pdTRUE, fading ? pdMS_TO_TICKS(15) : portMAX_DELAY);
          continue;
        }
        want = wrap((cur < 0) ? 0 : cur + dir * stride);
      }

      // ---- 2) Dekodiertes Bild beschaffen ----
      int  buf;
      bool ok;
      uint32_t decUs;
      if (inflight && inflFrame == want) {
        // Die Vorhersage war richtig: das Bild ist (bald) fertig
        Done d;
        xQueueReceive(_doneQ, &d, portMAX_DELAY);
        inflight = false;
        buf = d.buf; ok = d.ok; decUs = d.us;
      } else {
        if (inflight) {
          // Vorhersage war falsch: laufendes Dekodieren abbrechen und verwerfen
          _abort = true;
          Done d;
          xQueueReceive(_doneQ, &d, portMAX_DELAY);
          inflight = false;
        }
        buf = pickBuf(curBuf, -1);                // nie den Puffer des angezeigten Bildes
        postJob(want, buf);
        Done d;
        xQueueReceive(_doneQ, &d, portMAX_DELAY);
        ok = d.ok; decUs = d.us;
      }

      if (!ok) {
        if (_log) _log->printf("Fehler: Bild %d konnte nicht dekodiert werden\n", want + 1);
        cur = want; curValid = false; _shown = want;   // angezeigt bleibt das vorige Bild
        resync = true;
        vTaskDelay(1);
        continue;
      }

      // ---- 3) Nächstes Bild schon jetzt vorab dekodieren (läuft parallel zu Warten und Senden) ----
      if (_count > 1) {
        int pending = _req.load();                         // schon der nächste Wunsch da?
        int pred = (pending >= 0) ? pending : wrap(want + (playing ? dir * stride : lastDir));
        if (pred != want) {
          int pb = pickBuf(buf, curBuf);            // mit drittem Puffer bleibt das angezeigte Bild unberührt
          if (pb < 0) pb = otherBuf(buf);
          if (pb == curBuf) curValid = false;       // der Puffer des angezeigten Bildes wird überschrieben
          postJob(pred, pb);
          inflight = true;
          inflFrame = pred;
        }
      }

      // ---- 4) Tempo ----
      const uint32_t period = _fps ? (1000000UL / _fps) : 0;
      bool counted = false;   // zählt dieses Bild für die Statistik?
      if (user || !playing) {
        nextUs = micros();    // Eingriff von außen: sofort zeigen, Tempo-Raster und Anlauf neu starten
        rampStartUs = nextUs;
        resync = false;
      } else {
        const bool restart = resync;
        if (restart) {
          // Automatik startet aus dem Stand: erster Schritt erst nach der ersten (langsamen) Periode
          rampStartUs = micros();
          nextUs = rampStartUs + rampedPeriod(period, rampStartUs);
        }
        if ((int32_t)(nextUs - micros()) > 0) {
          if (!waitOrInterrupt(nextUs)) {   // Eingabe von außen: dieses Bild verwerfen
            resync = true;
            continue;
          }
          counted = !restart;
        } else if (!restart) {
          nextUs = micros();  // zu spät: neu synchronisieren
          stLate++;
          counted = true;
        } else {
          nextUs = micros();
        }
        resync = false;
        if (counted && rampActive(period, rampStartUs)) counted = false;   // Anlauf zählt nicht in die Statistik
      }

      // ---- 5) Senden ----
      uint32_t t0 = micros();
      sendFrame(_fbuf[buf]);
      uint32_t sendUs = micros() - t0;
      nextUs += rampedPeriod(period, rampStartUs);
      cur = want; curBuf = buf; curValid = true; _shown = want;

      // ---- Statistik ----
      if (!counted) {
        stFrames = 0; stDecUs = 0; stSendUs = 0; stLate = 0;
        stStartMs = millis();
      } else {
        stFrames++; stDecUs += decUs; stSendUs += sendUs;
        int perRev = _count / stride;                 // gezeigte Bilder pro Umdrehung
        if (perRev < 1) perRev = 1;
        if ((int)stFrames >= perRev) {
          uint32_t now = millis();
          uint32_t dur = now - stStartMs;
          if (_stats && _log && dur > 0) {
            _log->printf("Durchlauf: %lu ms -> %.1f FPS | Dekodieren Ø %.1f ms | Senden Ø %.1f ms | zu spät: %d\n",
                         (unsigned long)dur, stFrames * 1000.0f / dur,
                         stDecUs / 1000.0f / stFrames, stSendUs / 1000.0f / stFrames, stLate);
          }
          stFrames = 0; stDecUs = 0; stSendUs = 0; stLate = 0;
          stStartMs = now;
        }
      }
    }
  }
};
