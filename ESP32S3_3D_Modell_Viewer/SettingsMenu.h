#pragma once

// =====================================================================
//  SettingsMenu.h
//  Kleines Einstellungsmenü mit LVGL (Version 8.x, wie in den Waveshare-Beispielen):
//  Titel "Settings", oben rechts die Akkuanzeige (Prozentzahl und Batterie-Symbol mit Füllstand),
//  links daneben eine kurze Statusanzeige (z. B. Touch gesperrt), eine Karte "Brightness" mit
//  Slider und Prozentanzeige und darunter ein Knopf für das 3D-Modell: Er zeigt den Namen des
//  gewählten Modells, ein Tipp ruft den Rückruf zum Wechseln auf (setOnModelNext). Beim Laden
//  eines Modells (setModelBusy) deckt ein schwarzer Bildschirm mit einem weißen Ladebalken in der
//  Mitte das Menü ab (setLoadProgress).
//  Weitere Einträge lassen sich später in buildUi() ergänzen.
//
//  Voraussetzungen:
//    - Bibliothek "lvgl" in Version 8.x und die passende lv_conf.h (die aus den Waveshare-Beispielen).
//      Es genügt LV_COLOR_DEPTH 16. Schriften und der Slider werden normal aktiviert.
//    - Das Menü zeichnet selbst auf das Display (über gfx). Das darf es nur, wenn der
//      AnimationPlayer das Display freigegeben hat (player.setHold(true), dann isHeld()).
//
//  Benutzung:
//    SettingsMenu menu;                       // als globale Variable
//    menu.begin(gfx, 368, 448);               // einmal in setup()
//    menu.setOnBrightness(onBrightness);      // wird beim Verschieben des Sliders aufgerufen
//    ...
//    menu.open();                             // erst aufrufen, wenn der Player das Display freigegeben hat
//    menu.update(touching, rawX, rawY);       // in loop(), solange das Menü offen ist
//    menu.close();                            // danach den Player wieder zeichnen lassen
//
//  Drehung: Das Display ist von Haus aus hochkant (368 x 448). Wird das Board quer gehalten
//  (wie bei der Animation), muss das Menü gedreht werden: setRotation(90 oder 270) VOR begin().
//  Die Drehung gilt im Uhrzeigersinn auf dem Display. Steht das Menü auf dem Kopf, den
//  anderen der beiden Werte nehmen. Wird das Board über Kopf gehalten, dreht setUpsideDown()
//  das Menü zusätzlich um 180 Grad.
//
//  Touch: Die Rohwerte des Touch-Controllers sind Display-Koordinaten (hochkant). Sie werden
//  mit setTouchMapping() bei Bedarf vertauscht/gespiegelt und dann passend zur Drehung auf die
//  Menü-Koordinaten umgerechnet. Mit setShowTouchDot(true) erscheint ein roter Punkt unter
//  dem Finger, damit man das prüfen kann.
// =====================================================================

#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <lvgl.h>
#include "StatusIcon.h"
#include <esp_heap_caps.h>
#include <math.h>
#include <string.h>

#if !defined(LVGL_VERSION_MAJOR) || (LVGL_VERSION_MAJOR != 8)
#error "SettingsMenu.h ist für LVGL 8 geschrieben (die Waveshare-Beispiele nutzen 8.4.0). Bitte LVGL 8.x installieren."
#endif
#if LV_COLOR_DEPTH != 16
#error "SettingsMenu.h braucht LV_COLOR_DEPTH 16 in lv_conf.h."
#endif

class SettingsMenu {
public:
  typedef void (*BrightnessCallback)(int percent);

  static const int MIN_PERCENT = 10;     // niedrigster Wert des Sliders (nie ganz dunkel)
  static const int MAX_PERCENT = 100;

  // Drehung des Menüs auf dem Display in Grad im Uhrzeigersinn: 0, 90, 180 oder 270.
  // 90 und 270 ergeben ein Menü im Querformat. Muss VOR begin() aufgerufen werden.
  void setRotation(int degrees) {
    degrees = ((degrees % 360) + 360) % 360;
    _baseRot = (degrees / 90) * 90;
  }

  // Richtet LVGL, den Touch-Eingang und die Oberfläche ein (einmal in setup(), nach gfx->begin()).
  // width/height sind die Maße des Displays (hochkant, 368 x 448). Rückgabe false = nicht genug Speicher.
  bool begin(Arduino_GFX *gfx, int width, int height) {
    _gfx = gfx;
    _w = width;                                      // Display
    _h = height;
    const bool landscape = (_baseRot == 90 || _baseRot == 270);
    _lw = landscape ? _h : _w;                       // Maße des Menüs
    _lh = landscape ? _w : _h;

    lv_init();

    const size_t lines = 40;                         // Teil-Puffer: 40 Zeilen
    const size_t px = (size_t)_lw * lines;
    _buf = (lv_color_t *)heap_caps_malloc(px * sizeof(lv_color_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!_buf) _buf = (lv_color_t *)ps_malloc(px * sizeof(lv_color_t));
    if (!_buf) return false;
    if (landscape) {                                 // für das Drehen der Blöcke um 90 Grad
      _rotBuf = (uint16_t *)heap_caps_malloc(px * sizeof(uint16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
      if (!_rotBuf) _rotBuf = (uint16_t *)ps_malloc(px * sizeof(uint16_t));
      if (!_rotBuf) return false;
    }
    lv_disp_draw_buf_init(&_drawBuf, _buf, NULL, (uint32_t)px);

    lv_disp_drv_init(&_dispDrv);
    _dispDrv.hor_res = (lv_coord_t)_lw;
    _dispDrv.ver_res = (lv_coord_t)_lh;
    _dispDrv.flush_cb = flushCb;
    _dispDrv.rounder_cb = rounderCb;
    _dispDrv.draw_buf = &_drawBuf;
    _dispDrv.user_data = this;
    lv_disp_drv_register(&_dispDrv);

    lv_indev_drv_init(&_indevDrv);
    _indevDrv.type = LV_INDEV_TYPE_POINTER;
    _indevDrv.read_cb = indevReadCb;
    _indevDrv.user_data = this;
    lv_indev_drv_register(&_indevDrv);

    buildUi();
    _lastTickMs = millis();
    return true;
  }

  // Wird mit dem neuen Wert (MIN_PERCENT bis 100) aufgerufen, wenn der Slider bewegt wird
  void setOnBrightness(BrightnessCallback cb) { _cb = cb; }

  // Slider und Anzeige auf einen Wert setzen (ohne den Callback auszulösen)
  void setBrightnessPercent(int percent) {
    if (percent < MIN_PERCENT) percent = MIN_PERCENT;
    if (percent > MAX_PERCENT) percent = MAX_PERCENT;
    _percent = percent;
    if (_slider) lv_slider_set_value(_slider, percent, LV_ANIM_OFF);
    if (_valueLabel) lv_label_set_text_fmt(_valueLabel, "%d%%", percent);
  }

  int brightnessPercent() const { return _percent; }

  // Umrechnung der Rohwerte des Touch-Controllers auf das Display:
  // swapXY: Achsen vertauschen, mirrorX / mirrorY: danach spiegeln
  void setTouchMapping(bool swapXY, bool mirrorX, bool mirrorY) {
    _swap = swapXY;
    _mirrorX = mirrorX;
    _mirrorY = mirrorY;
  }

  // Das Bild steht auf dem Kopf (Board über Kopf gehalten): Menü und Touch um 180 Grad drehen
  void setUpsideDown(bool on) {
    if (_flip == on) return;
    _flip = on;
    if (_open) lv_obj_invalidate(lv_scr_act());      // komplett neu zeichnen
  }

  // Akkuanzeige oben rechts: percent 0 bis 100 (-1 = unbekannt oder kein Akku), charging = lädt gerade.
  // Das Symbol ist weiß, beim Laden grün und bei fast leerem Akku (15 % oder weniger) rot.
  // Darf jederzeit aufgerufen werden, gezeichnet wird erst, wenn das Menü offen ist.
  void setBattery(int percent, bool charging) {
    if (percent > 100) percent = 100;
    if (percent < -1) percent = -1;
    _batPercent = percent;
    _batCharging = charging;
    updateBatteryWidget();
  }

  // Knopf "3D-Modell" unter der Helligkeit: zeigt den Namen des gewählten Modells. Ein Tipp ruft
  // den Rückruf auf (dort zum nächsten Modell wechseln). Die Arbeit selbst gehört nicht in den
  // Rückruf, er soll nur etwas vormerken.
  typedef void (*ModelCallback)();
  void setOnModelNext(ModelCallback cb) { _modelCb = cb; }

  // Text des Knopfs (Name des Modells). nullptr oder "" zeigt einen Strich.
  void setModelName(const char *name) {
    strncpy(_modelText, (name && name[0]) ? name : "-", sizeof(_modelText) - 1);
    _modelText[sizeof(_modelText) - 1] = '\0';
    if (_modelLabel) lv_label_set_text(_modelLabel, _modelText);
  }

  // busy = true: Das Modell wird gerade geladen. Der Text wird gedimmt, der Knopf reagiert nicht.
  void setModelBusy(bool busy) {
    _modelBusy = busy;
    if (busy) setLoadProgress(0);                    // der Ladebalken beginnt von vorn
    if (_loadOverlay) {                              // schwarzer Bildschirm mit Ladebalken
      if (busy) lv_obj_clear_flag(_loadOverlay, LV_OBJ_FLAG_HIDDEN);
      else      lv_obj_add_flag(_loadOverlay, LV_OBJ_FLAG_HIDDEN);
    }
    if (!_modelBtn || !_modelLabel) return;
    lv_obj_set_style_text_opa(_modelLabel, busy ? 110 : LV_OPA_COVER, 0);
    if (busy) lv_obj_clear_flag(_modelBtn, LV_OBJ_FLAG_CLICKABLE);
    else      lv_obj_add_flag(_modelBtn, LV_OBJ_FLAG_CLICKABLE);
  }
  bool modelBusy() const { return _modelBusy; }

  // Fortschritt des Ladebalkens in Prozent (0 bis 100), solange setModelBusy(true) gilt
  void setLoadProgress(int percent) {
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    _loadPct = percent;
    if (!_loadFill) return;
    int w = (_loadBarW * percent) / 100;
    if (percent > 0 && w < LOAD_BAR_H) w = LOAD_BAR_H;   // ein kleiner Rest bleibt als runder Punkt sichtbar
    if (percent <= 0) {
      lv_obj_add_flag(_loadFill, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_clear_flag(_loadFill, LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_width(_loadFill, w);
    }
  }
  int loadProgress() const { return _loadPct; }

  // Kurze Statusanzeige links neben der Akkuanzeige (Touch aktiviert oder gesperrt).
  // STATUS_ICON_NONE blendet sie aus. Ein und Ausblenden steuert das Hauptprogramm.
  void setStatusIcon(StatusIconKind kind) {
    _stKind = kind;
    if (!_stOn || !_stOff) return;
    if (kind == STATUS_ICON_TOUCH_ON)  lv_obj_clear_flag(_stOn, LV_OBJ_FLAG_HIDDEN);  else lv_obj_add_flag(_stOn, LV_OBJ_FLAG_HIDDEN);
    if (kind == STATUS_ICON_TOUCH_OFF) lv_obj_clear_flag(_stOff, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(_stOff, LV_OBJ_FLAG_HIDDEN);
  }
  StatusIconKind statusIcon() const { return _stKind; }

  // Maße des Menüs (bei Querformat vertauscht gegenüber dem Display) und aktuelle Gesamtdrehung auf dem
  // Display in Grad im Uhrzeigersinn. Damit kann das Hauptprogramm eine Anzeige über der Animation
  // an dieselbe Stelle setzen wie die Menü-Ecke.
  int menuWidth() const { return _lw; }
  int menuHeight() const { return _lh; }
  int totalRotation() const { return rotation(); }

  // Zum Prüfen der Touch-Umrechnung: roter Punkt unter dem Finger
  void setShowTouchDot(bool on) { _showDot = on; }

  // Menü anzeigen und sofort zeichnen
  void open() {
    if (_open) return;
    _open = true;
    _down = false;
    _lastTickMs = millis();
    lv_obj_invalidate(lv_scr_act());
    lv_timer_handler();
  }

  // Menü schließen. Danach wird nicht mehr gezeichnet.
  void close() {
    _open = false;
    _down = false;
  }

  bool isOpen() const { return _open; }

  // In loop() aufrufen, solange das Menü offen ist. touching = liegt ein Finger auf?
  // rawX/rawY = Rohwerte des Touch-Controllers.
  void update(bool touching, int rawX, int rawY) {
    if (!_open) return;

    _down = touching;
    if (touching) mapTouch(rawX, rawY, _swap, _mirrorX, _mirrorY, rotation(), _w, _h, _px, _py);

    if (_dot) {
      if (_showDot && touching) {
        lv_obj_clear_flag(_dot, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(_dot, _px - 7, _py - 7);
      } else {
        lv_obj_add_flag(_dot, LV_OBJ_FLAG_HIDDEN);
      }
    }

    const uint32_t now = millis();
#if !LV_TICK_CUSTOM
    lv_tick_inc(now - _lastTickMs);
#endif
    _lastTickMs = now;
    lv_timer_handler();
  }

  // ---------------------------------------------------------------
  //  Hilfsfunktionen (ohne LVGL, einzeln testbar)
  // ---------------------------------------------------------------

  // Rohwerte des Touch-Controllers -> Koordinaten im Menü.
  // Erst werden die Rohwerte bei Bedarf vertauscht/gespiegelt (Ergebnis: Display-Koordinaten,
  // hochkant, pw x ph), dann passend zur Drehung rot (0/90/180/270, im Uhrzeigersinn) umgerechnet.
  static void mapTouch(int rawX, int rawY, bool swapXY, bool mirrorX, bool mirrorY, int rot,
                       int pw, int ph, int &outX, int &outY) {
    int px = swapXY ? rawY : rawX;
    int py = swapXY ? rawX : rawY;
    if (mirrorX) px = pw - 1 - px;
    if (mirrorY) py = ph - 1 - py;
    if (px < 0) px = 0;
    if (px > pw - 1) px = pw - 1;
    if (py < 0) py = 0;
    if (py > ph - 1) py = ph - 1;

    int lx, ly;
    switch (rot) {
      case 90:  lx = py;           ly = pw - 1 - px; break;
      case 180: lx = pw - 1 - px;  ly = ph - 1 - py; break;
      case 270: lx = ph - 1 - py;  ly = px;          break;
      default:  lx = px;           ly = py;          break;
    }
    outX = lx;
    outY = ly;
  }

  // Punkt im Menü (lx, ly) -> Position auf dem hochkanten Display (pw x ph) bei Drehung rot
  // (0/90/180/270, im Uhrzeigersinn). Gegenstück zu mapTouch.
  static void menuToPanel(int rot, int lx, int ly, int pw, int ph, int &px, int &py) {
    switch (rot) {
      case 90:  px = pw - 1 - ly; py = lx;           break;
      case 180: px = pw - 1 - lx; py = ph - 1 - ly;  break;
      case 270: px = ly;          py = ph - 1 - lx;  break;
      default:  px = lx;          py = ly;           break;
    }
  }

  // Block (w x h, Zeile für Zeile) um 90 Grad im Uhrzeigersinn drehen: out ist h breit und w hoch
  static void rotateBlock90(const uint16_t *in, uint16_t *out, int w, int h) {
    for (int j = 0; j < h; j++)
      for (int i = 0; i < w; i++) out[(size_t)i * h + (h - 1 - j)] = in[(size_t)j * w + i];
  }

  // Block um 90 Grad gegen den Uhrzeigersinn drehen: out ist h breit und w hoch
  static void rotateBlock270(const uint16_t *in, uint16_t *out, int w, int h) {
    for (int j = 0; j < h; j++)
      for (int i = 0; i < w; i++) out[(size_t)(w - 1 - i) * h + j] = in[(size_t)j * w + i];
  }

  // Pixel eines Blocks in umgekehrter Reihenfolge (= Block um 180 Grad gedreht)
  static void reversePixels(uint16_t *px, size_t n) {
    for (size_t i = 0; i < n / 2; i++) {
      const uint16_t t = px[i];
      px[i] = px[n - 1 - i];
      px[n - 1 - i] = t;
    }
  }

private:
  // Farben (an das Beispielbild angelehnt)
  static const uint32_t COL_BG    = 0x0A1424;   // Hintergrund
  static const uint32_t COL_CARD  = 0x1E3A66;   // Karte
  static const uint32_t COL_TRACK = 0x3F63A0;   // Slider-Schiene
  static const uint32_t COL_FILL  = 0xA8D8FF;   // gefüllter Teil des Sliders
  static const uint32_t COL_CARD_PRESSED = 0x2B4F86;   // Karte (Knopf) beim Berühren
  static const int CARD_Y = 90, CARD_H = 112;          // Karte "Brightness": Lage und Höhe (der Knopf darunter ist gleich groß)
  static const int CARD_GAP = 16;                      // Abstand zwischen den Karten
  static const int LOAD_BAR_W = 260;                   // Ladebalken: Breite (bei schmalem Menü kleiner) und Höhe
  static const int LOAD_BAR_H = 10;
  static const uint32_t COL_BAT_NORMAL   = 0xFFFFFF;   // Akku-Füllstand
  static const uint32_t COL_BAT_CHARGING = 0x4CD964;   // beim Laden
  static const uint32_t COL_BAT_LOW      = 0xFF453A;   // fast leer
  static const int STATUS_D = 30;                      // Durchmesser der Statusanzeige im Menü
  static const int BAT_LABEL_W = 56;                   // Breite der Prozentzahl neben dem Akku-Symbol
  static const int BAT_BODY_W = 40, BAT_BODY_H = 20;   // Akku-Symbol: Gehäuse
  static const int BAT_INNER_W = 34, BAT_INNER_H = 14; // ... Platz für den Füllstand (innerhalb des Rahmens)

  Arduino_GFX *_gfx = nullptr;
  int  _w = 368, _h = 448;               // Display (hochkant)
  int  _lw = 368, _lh = 448;             // Menü (bei 90/270 Grad Querformat)
  int  _baseRot = 0;                     // Grundrichtung des Menüs
  bool _open = false;
  bool _flip = false;                    // Board über Kopf: zusätzlich 180 Grad
  bool _showDot = false;
  bool _swap = false, _mirrorX = false, _mirrorY = false;   // Rohwerte des Touch-Controllers sind Display-Koordinaten
  bool _down = false;
  int  _px = 0, _py = 0;
  int  _percent = 100;
  uint32_t _lastTickMs = 0;
  BrightnessCallback _cb = nullptr;

  lv_color_t       *_buf = nullptr;
  uint16_t         *_rotBuf = nullptr;   // Ziel beim Drehen eines Blocks um 90 Grad
  lv_disp_draw_buf_t _drawBuf;
  lv_disp_drv_t      _dispDrv;
  lv_indev_drv_t     _indevDrv;

  lv_obj_t *_slider = nullptr;
  lv_obj_t *_valueLabel = nullptr;
  lv_obj_t *_dot = nullptr;
  lv_obj_t *_batLabel = nullptr;
  lv_obj_t *_batFill = nullptr;
  lv_obj_t *_loadOverlay = nullptr;        // schwarzer Bildschirm mit Ladebalken (beim Laden eines Modells)
  lv_obj_t *_loadFill = nullptr;           // weißer Füllstand des Ladebalkens
  int  _loadBarW = LOAD_BAR_W;     // tatsächliche Breite des Ladebalkens
  int  _loadPct = 0;
  lv_obj_t *_modelBtn = nullptr;           // Knopf mit dem Namen des 3D-Modells
  lv_obj_t *_modelLabel = nullptr;
  ModelCallback _modelCb = nullptr;
  bool _modelBusy = false;
  char _modelText[40] = "-";
  lv_obj_t *_stOn = nullptr;               // Statusanzeige "Touch aktiv" (Ring mit Punkt)
  lv_obj_t *_stOff = nullptr;              // Statusanzeige "Touch gesperrt" (durchgestrichener Kreis)
  StatusIconKind _stKind = STATUS_ICON_NONE;
  int  _batPercent = -1;
  bool _batCharging = false;

  // Gesamtdrehung des Menüs auf dem Display (Grundrichtung plus ggf. 180 Grad bei Board über Kopf)
  int rotation() const { return (_baseRot + (_flip ? 180 : 0)) % 360; }

  // Nimmt die größte aktivierte Montserrat-Schrift bis zur gewünschten Größe
  static const lv_font_t *pickFont(int wanted) {
#if LV_FONT_MONTSERRAT_48
    if (wanted >= 48) return &lv_font_montserrat_48;
#endif
#if LV_FONT_MONTSERRAT_40
    if (wanted >= 40) return &lv_font_montserrat_40;
#endif
#if LV_FONT_MONTSERRAT_36
    if (wanted >= 36) return &lv_font_montserrat_36;
#endif
#if LV_FONT_MONTSERRAT_32
    if (wanted >= 32) return &lv_font_montserrat_32;
#endif
#if LV_FONT_MONTSERRAT_28
    if (wanted >= 28) return &lv_font_montserrat_28;
#endif
#if LV_FONT_MONTSERRAT_26
    if (wanted >= 26) return &lv_font_montserrat_26;
#endif
#if LV_FONT_MONTSERRAT_24
    if (wanted >= 24) return &lv_font_montserrat_24;
#endif
#if LV_FONT_MONTSERRAT_22
    if (wanted >= 22) return &lv_font_montserrat_22;
#endif
#if LV_FONT_MONTSERRAT_20
    if (wanted >= 20) return &lv_font_montserrat_20;
#endif
#if LV_FONT_MONTSERRAT_18
    if (wanted >= 18) return &lv_font_montserrat_18;
#endif
#if LV_FONT_MONTSERRAT_16
    if (wanted >= 16) return &lv_font_montserrat_16;
#endif
    return LV_FONT_DEFAULT;
  }

  // ---------------------------------------------------------------
  //  Oberfläche
  // ---------------------------------------------------------------

  void buildUi() {
    lv_obj_t *scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    // Titel
    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "Settings");
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_style_text_font(title, pickFont(28), 0);
    lv_obj_set_pos(title, 24, 28);

    buildBatteryIndicator(scr);

    // Karte "Brightness"
    const int cardW = _lw - 32;
    lv_obj_t *card = lv_obj_create(scr);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, cardW, CARD_H);
    lv_obj_set_pos(card, 16, CARD_Y);
    lv_obj_set_style_bg_color(card, lv_color_hex(COL_CARD), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 24, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    buildSunIcon(card, 20, 16);

    lv_obj_t *name = lv_label_create(card);
    lv_label_set_text(name, "Brightness");
    lv_obj_set_style_text_color(name, lv_color_white(), 0);
    lv_obj_set_style_text_font(name, pickFont(20), 0);
    lv_obj_set_pos(name, 64, 16);

    _valueLabel = lv_label_create(card);
    lv_label_set_text_fmt(_valueLabel, "%d%%", _percent);
    lv_obj_set_style_text_color(_valueLabel, lv_color_white(), 0);
    lv_obj_set_style_text_font(_valueLabel, pickFont(18), 0);
    lv_obj_align(_valueLabel, LV_ALIGN_TOP_RIGHT, -24, 18);

    // Slider
    _slider = lv_slider_create(card);
    lv_obj_set_size(_slider, cardW - 52, 10);
    lv_obj_set_pos(_slider, 26, 72);
    lv_slider_set_range(_slider, MIN_PERCENT, MAX_PERCENT);
    lv_slider_set_value(_slider, _percent, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(_slider, lv_color_hex(COL_TRACK), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(_slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(_slider, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(_slider, lv_color_hex(COL_FILL), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(_slider, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(_slider, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(_slider, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(_slider, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(_slider, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(_slider, 6, LV_PART_KNOB);      // größerer Griff
    lv_obj_set_ext_click_area(_slider, 24);                  // leichter zu treffen
    lv_obj_add_event_cb(_slider, sliderCb, LV_EVENT_VALUE_CHANGED, this);

    // Knopf für das 3D-Modell: genauso groß und gefärbt wie die Karte darüber
    _modelBtn = lv_obj_create(scr);
    lv_obj_remove_style_all(_modelBtn);
    lv_obj_set_size(_modelBtn, cardW, CARD_H);
    lv_obj_set_pos(_modelBtn, 16, CARD_Y + CARD_H + CARD_GAP);
    lv_obj_set_style_bg_color(_modelBtn, lv_color_hex(COL_CARD), 0);
    lv_obj_set_style_bg_color(_modelBtn, lv_color_hex(COL_CARD_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(_modelBtn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(_modelBtn, 24, 0);
    lv_obj_clear_flag(_modelBtn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(_modelBtn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(_modelBtn, modelClickCb, LV_EVENT_CLICKED, this);

    const lv_font_t *mf = pickFont(28);
    _modelLabel = lv_label_create(_modelBtn);
    lv_label_set_long_mode(_modelLabel, LV_LABEL_LONG_DOT);          // zu lange Namen enden mit ...
    lv_obj_set_size(_modelLabel, cardW - 48, lv_font_get_line_height(mf));
    lv_obj_set_style_text_font(_modelLabel, mf, 0);
    lv_obj_set_style_text_color(_modelLabel, lv_color_white(), 0);
    lv_obj_set_style_text_align(_modelLabel, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(_modelLabel, _modelText);
    lv_obj_center(_modelLabel);

    // Punkt zum Prüfen der Touch-Umrechnung (meist unsichtbar)
    _dot = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(_dot);
    lv_obj_set_size(_dot, 14, 14);
    lv_obj_set_style_radius(_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(_dot, lv_color_hex(0xFF3030), 0);
    lv_obj_set_style_bg_opa(_dot, LV_OPA_COVER, 0);
    lv_obj_add_flag(_dot, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(_dot, LV_OBJ_FLAG_CLICKABLE);

    // Ladebildschirm: ganz schwarz, in der Mitte ein weißer Ladebalken auf dunkler Schiene
    _loadOverlay = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(_loadOverlay);
    lv_obj_set_size(_loadOverlay, _lw, _lh);
    lv_obj_set_pos(_loadOverlay, 0, 0);
    lv_obj_set_style_bg_color(_loadOverlay, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(_loadOverlay, LV_OPA_COVER, 0);
    lv_obj_clear_flag(_loadOverlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(_loadOverlay, LV_OBJ_FLAG_CLICKABLE);               // fängt Berührungen ab
    lv_obj_add_flag(_loadOverlay, LV_OBJ_FLAG_HIDDEN);

    _loadBarW = (_lw - 80 < LOAD_BAR_W) ? (_lw - 80) : LOAD_BAR_W;
    lv_obj_t *track = lv_obj_create(_loadOverlay);
    lv_obj_remove_style_all(track);
    lv_obj_set_size(track, _loadBarW, LOAD_BAR_H);
    lv_obj_set_pos(track, (_lw - _loadBarW) / 2, (_lh - LOAD_BAR_H) / 2);
    lv_obj_set_style_bg_color(track, lv_color_hex(0x2E2E2E), 0);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(track, LOAD_BAR_H / 2, 0);
    lv_obj_clear_flag(track, LV_OBJ_FLAG_SCROLLABLE);

    _loadFill = lv_obj_create(track);
    lv_obj_remove_style_all(_loadFill);
    lv_obj_set_size(_loadFill, LOAD_BAR_H, LOAD_BAR_H);
    lv_obj_set_pos(_loadFill, 0, 0);
    lv_obj_set_style_bg_color(_loadFill, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(_loadFill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(_loadFill, LOAD_BAR_H / 2, 0);
    lv_obj_add_flag(_loadFill, LV_OBJ_FLAG_HIDDEN);
  }

  // Akkuanzeige oben rechts: Prozentzahl links neben einem Batterie-Symbol mit Füllstand
  void buildBatteryIndicator(lv_obj_t *scr) {
    const int iconW = 46, iconH = BAT_BODY_H;
    const int iconX = _lw - 24 - iconW, iconY = 34;

    lv_obj_t *bat = lv_obj_create(scr);
    lv_obj_remove_style_all(bat);
    lv_obj_set_size(bat, iconW, iconH);
    lv_obj_set_pos(bat, iconX, iconY);
    lv_obj_clear_flag(bat, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *body = lv_obj_create(bat);              // Gehäuse (Rahmen)
    lv_obj_remove_style_all(body);
    lv_obj_set_size(body, BAT_BODY_W, BAT_BODY_H);
    lv_obj_set_pos(body, 0, 0);
    lv_obj_set_style_radius(body, 5, 0);
    lv_obj_set_style_border_width(body, 2, 0);
    lv_obj_set_style_border_color(body, lv_color_white(), 0);
    lv_obj_set_style_border_opa(body, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);

    lv_obj_t *nub = lv_obj_create(bat);               // Pluspol
    lv_obj_remove_style_all(nub);
    lv_obj_set_size(nub, 4, 10);
    lv_obj_set_pos(nub, BAT_BODY_W + 1, (BAT_BODY_H - 10) / 2);
    lv_obj_set_style_radius(nub, 2, 0);
    lv_obj_set_style_bg_color(nub, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(nub, LV_OPA_COVER, 0);

    _batFill = lv_obj_create(bat);                    // Füllstand
    lv_obj_remove_style_all(_batFill);
    lv_obj_set_size(_batFill, BAT_INNER_W, BAT_INNER_H);
    lv_obj_set_pos(_batFill, 3, 3);
    lv_obj_set_style_radius(_batFill, 3, 0);
    lv_obj_set_style_bg_opa(_batFill, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(_batFill, lv_color_white(), 0);

    _batLabel = lv_label_create(scr);                 // Prozentzahl, rechtsbündig links neben dem Symbol
    lv_obj_set_width(_batLabel, BAT_LABEL_W);
    lv_obj_set_style_text_align(_batLabel, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(_batLabel, lv_color_white(), 0);
    lv_obj_set_style_text_font(_batLabel, pickFont(18), 0);
    lv_obj_set_pos(_batLabel, iconX - 8 - BAT_LABEL_W, iconY - 1);

    updateBatteryWidget();

    // Statusanzeige links neben der Prozentzahl, auf der Höhe des Akku-Symbols
    const int stX = iconX - 8 - BAT_LABEL_W - 8 - STATUS_D;
    const int stY = iconY + BAT_BODY_H / 2 - STATUS_D / 2;
    _stOn  = buildStatusRing(scr, stX, stY, STATUS_ICON_TOUCH_ON);
    _stOff = buildStatusRing(scr, stX, stY, STATUS_ICON_TOUCH_OFF);
    setStatusIcon(_stKind);
  }

  // Ring mit Punkt (aktiv) oder durchgestrichener Kreis (gesperrt), maßgetreu zum Entwurf (siehe StatusIcon.h)
  lv_obj_t *buildStatusRing(lv_obj_t *scr, int x, int y, StatusIconKind kind) {
    const int D = STATUS_D;
    const float R = D * 0.5f;

    lv_obj_t *box = lv_obj_create(scr);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, D, D);
    lv_obj_set_pos(box, x, y);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *ring = lv_obj_create(box);
    lv_obj_remove_style_all(ring);
    lv_obj_set_size(ring, D, D);
    lv_obj_set_pos(ring, 0, 0);
    lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(ring, (int)lroundf(R * (1.0f - StatusIcon::RING_INNER)), 0);
    lv_obj_set_style_border_color(ring, lv_color_white(), 0);
    lv_obj_set_style_border_opa(ring, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);

    if (kind == STATUS_ICON_TOUCH_ON) {
      const int dd = 2 * (int)lroundf(R * StatusIcon::DOT_RADIUS);        // Punkt, auf gerade Größe gerundet
      lv_obj_t *dot = lv_obj_create(box);
      lv_obj_remove_style_all(dot);
      lv_obj_set_size(dot, dd, dd);
      lv_obj_set_pos(dot, (D - dd) / 2, (D - dd) / 2);
      lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
      lv_obj_set_style_bg_color(dot, lv_color_white(), 0);
      lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    } else {
      static lv_point_t barPts[2];                                         // LVGL merkt sich nur den Zeiger
      const int c = D / 2;
      const int k = (int)lroundf(R * 0.9f * 0.70710678f);                  // Enden liegen mitten im Ring
      barPts[0].x = (lv_coord_t)(c - k); barPts[0].y = (lv_coord_t)(c - k);
      barPts[1].x = (lv_coord_t)(c + k); barPts[1].y = (lv_coord_t)(c + k);
      lv_obj_t *bar = lv_line_create(box);
      lv_line_set_points(bar, barPts, 2);
      lv_obj_set_style_line_width(bar, (int)lroundf(2.0f * R * StatusIcon::BAR_HALF), 0);
      lv_obj_set_style_line_color(bar, lv_color_white(), 0);
    }
    return box;
  }

  // Prozentzahl, Füllstand und Farbe des Akku-Symbols aktualisieren
  void updateBatteryWidget() {
    if (!_batLabel || !_batFill) return;

    if (_batPercent < 0) lv_label_set_text(_batLabel, "--%");
    else                 lv_label_set_text_fmt(_batLabel, "%d%%", _batPercent);

    int fillW = (_batPercent <= 0) ? 0 : (BAT_INNER_W * _batPercent + 50) / 100;
    if (_batPercent > 0 && fillW < 2) fillW = 2;      // ein Rest bleibt sichtbar
    if (fillW <= 0) {
      lv_obj_add_flag(_batFill, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_clear_flag(_batFill, LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_width(_batFill, fillW);
    }

    uint32_t col = COL_BAT_NORMAL;
    if (_batCharging) col = COL_BAT_CHARGING;
    else if (_batPercent >= 0 && _batPercent <= 15) col = COL_BAT_LOW;
    lv_obj_set_style_bg_color(_batFill, lv_color_hex(col), 0);
  }

  // Kleine Sonne aus einem Kreis und acht Strahlen
  void buildSunIcon(lv_obj_t *parent, int x, int y) {
    lv_obj_t *icon = lv_obj_create(parent);
    lv_obj_remove_style_all(icon);
    lv_obj_set_size(icon, 30, 30);
    lv_obj_set_pos(icon, x, y);
    lv_obj_clear_flag(icon, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *circle = lv_obj_create(icon);
    lv_obj_remove_style_all(circle);
    lv_obj_set_size(circle, 12, 12);
    lv_obj_set_pos(circle, 9, 9);
    lv_obj_set_style_radius(circle, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(circle, 2, 0);
    lv_obj_set_style_border_color(circle, lv_color_white(), 0);
    lv_obj_set_style_border_opa(circle, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(circle, LV_OPA_TRANSP, 0);

    static lv_point_t rays[8][2];                    // LVGL merkt sich nur den Zeiger auf die Punkte
    for (int i = 0; i < 8; i++) {
      const float a = (float)i * 3.14159265f / 4.0f;
      const float c = cosf(a), s = sinf(a);
      rays[i][0].x = (lv_coord_t)lroundf(15.0f + 9.0f * c);
      rays[i][0].y = (lv_coord_t)lroundf(15.0f + 9.0f * s);
      rays[i][1].x = (lv_coord_t)lroundf(15.0f + 13.5f * c);
      rays[i][1].y = (lv_coord_t)lroundf(15.0f + 13.5f * s);
      lv_obj_t *ray = lv_line_create(icon);
      lv_line_set_points(ray, rays[i], 2);
      lv_obj_set_style_line_width(ray, 2, 0);
      lv_obj_set_style_line_color(ray, lv_color_white(), 0);
      lv_obj_set_style_line_rounded(ray, true, 0);
    }
  }

  // ---------------------------------------------------------------
  //  LVGL-Rückrufe
  // ---------------------------------------------------------------

  static void modelClickCb(lv_event_t *e) {
    SettingsMenu *m = (SettingsMenu *)lv_event_get_user_data(e);
    if (m->_modelBusy) return;                       // während des Ladens ignorieren
    if (m->_modelCb) m->_modelCb();
  }

  static void sliderCb(lv_event_t *e) {
    SettingsMenu *m = (SettingsMenu *)lv_event_get_user_data(e);
    lv_obj_t *s = lv_event_get_target(e);
    const int v = (int)lv_slider_get_value(s);
    m->_percent = v;
    lv_label_set_text_fmt(m->_valueLabel, "%d%%", v);
    if (m->_cb) m->_cb(v);
  }

  // Der AMOLED verlangt Bereiche, die auf gerade Pixel beginnen und auf ungerade enden
  static void rounderCb(lv_disp_drv_t *drv, lv_area_t *area) {
    (void)drv;
    area->x1 = (lv_coord_t)(area->x1 & ~1);
    area->y1 = (lv_coord_t)(area->y1 & ~1);
    area->x2 = (lv_coord_t)(area->x2 | 1);
    area->y2 = (lv_coord_t)(area->y2 | 1);
  }

  // LVGL liefert fertig gezeichnete Bereiche (im Koordinatensystem des Menüs). Sie werden
  // passend zur Drehung auf das hochkante Display geschrieben.
  static void flushCb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *colorP) {
    SettingsMenu *m = (SettingsMenu *)drv->user_data;
    const int w = area->x2 - area->x1 + 1;
    const int h = area->y2 - area->y1 + 1;
    uint16_t *px = (uint16_t *)colorP;
    uint16_t *out = px;
    int x = area->x1, y = area->y1, ow = w, oh = h;

    switch (m->rotation()) {
      case 90:                                        // Menü-Oberkante liegt rechts auf dem Display
        rotateBlock90(px, m->_rotBuf, w, h);
        out = m->_rotBuf;
        x = m->_w - 1 - area->y2;
        y = area->x1;
        ow = h; oh = w;
        break;
      case 180:
        reversePixels(px, (size_t)w * h);
        x = m->_w - 1 - area->x2;
        y = m->_h - 1 - area->y2;
        break;
      case 270:                                       // Menü-Oberkante liegt links auf dem Display
        rotateBlock270(px, m->_rotBuf, w, h);
        out = m->_rotBuf;
        x = area->y1;
        y = m->_h - 1 - area->x2;
        ow = h; oh = w;
        break;
      default:
        break;
    }
#if LV_COLOR_16_SWAP
    m->_gfx->draw16bitBeRGBBitmap(x, y, out, ow, oh);
#else
    m->_gfx->draw16bitRGBBitmap(x, y, out, ow, oh);
#endif
    lv_disp_flush_ready(drv);
  }

  static void indevReadCb(lv_indev_drv_t *drv, lv_indev_data_t *data) {
    SettingsMenu *m = (SettingsMenu *)drv->user_data;
    data->state = m->_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    data->point.x = (lv_coord_t)m->_px;
    data->point.y = (lv_coord_t)m->_py;
  }
};
