#include <Arduino.h>
#include <esp_sleep.h>
#include "Arduino_GFX_Library.h"
#include "Arduino_DriveBus_Library.h"
#include "pin_config.h"
#include <Adafruit_XCA9554.h>
#include "SDManager.h"
#include "ModelList.h"
#include "AnimationPlayer.h"
#include "TouchManager.h"
#include "SequenceManager.h"
#include "ButtonManager.h"
#include "OrientationManager.h"
#include "IdleManager.h"
#include "TouchLock.h"
#include "StatusIcon.h"
#include "BatteryManager.h"
#include "DischargeLog.h"
#include "SettingsMenu.h"      // braucht die Bibliothek LVGL 8 und deren lv_conf.h

#include "HWCDC.h"
HWCDC USBSerial;

Adafruit_XCA9554 expander;
SDManager sdManager;
ModelList models;                 // 3D-Modelle auf der SD-Karte (Unterordner von MODELS_FOLDER)

Arduino_DataBus *bus = new Arduino_ESP32QSPI(
  LCD_CS, LCD_SCLK, LCD_SDIO0, LCD_SDIO1, LCD_SDIO2, LCD_SDIO3);

Arduino_CO5300 *gfx = new Arduino_CO5300(
    bus, GFX_NOT_DEFINED, 0, LCD_WIDTH, LCD_HEIGHT, 16, 0, 0, 0);

// Anzeige (AnimationPlayer.h), Touch (TouchManager.h) und Steuerung (SequenceManager.h).
// Als globale Variablen anlegen (der Player enthält den JPEG-Decoder und ist dadurch groß).
AnimationPlayer player(gfx);
TouchManager    touch;
SequenceManager sequence(player);
ButtonManager   buttons;      // BOOT-Button (GPIO0) und PWR-Button (über den AXP2101)
OrientationManager orientation;   // Lagesensor: aufrecht (Up) oder über Kopf (Down)
IdleManager     idle;          // Inaktivität: abdunkeln und Sleep
TouchLock       touchLock;     // Touch-Eingabe sperren/erlauben (BOOT lange halten)
StatusIcon      statusIcon;    // kurze Statusanzeige bei einer Änderung (z. B. Touch gesperrt)
BatteryManager  battery;       // Akku: Ladestand, Spannung, Ladestatus (über den AXP2101)
DischargeLog    dischargeLog;  // Entladung ohne USB messen (im Sleep und im Betrieb)
VoltageTrend    voltageTrend;  // Änderung der Akku-Spannung (steigt sie beim Laden wirklich?)
SettingsMenu    menu;          // Settings-Menü mit Helligkeits-Slider (BOOT kurz drücken)

// ---------------- Einstellungen ----------------
const uint32_t TARGET_FPS  = 24;     // Wunsch-Tempo der automatischen Wiedergabe (0 = ungebremst, nur zum Messen)
const float    AUTO_REVOLUTION_SECONDS = 0.0f;   // 0 = Automatik zeigt jedes Bild (Umdrehung = Bilder / FPS, bei 360 Bildern und 24 FPS = 15 s).
                                                     // Größer als 0 = gewünschte Dauer einer Umdrehung in Sekunden; der Player überspringt dafür
                                                     // passend viele Bilder (ganzzahlig, daher ungefähr). Langsamer als Bilder / FPS geht nicht.
const float    START_RAMP_SECONDS = 1.6f;    // sanfter Anlauf der Automatik: so lange dauert es bis zum vollen Tempo (0 = abrupter Start)
const float    START_RAMP_FACTOR  = 0.3f;    // Tempo am Anfang des Anlaufs als Anteil vom vollen Tempo (0.3 = 30 %).
                                             // Zu klein = die ersten Bilder springen sichtbar einzeln, größer (0.4) = noch weicher, aber weniger "langsam" 
const bool     PRINT_STATS = true;    // Statistik im Seriellen Monitor (im Dauerbetrieb ohne PC gern false)

// Touch-Steuerung
const int      FRAMES_REFERENCE       = 144;     // Bildzahl, auf die sich die Touch-Werte unten beziehen (bei anderer Bildzahl automatisch umgerechnet)
const float    PIXELS_PER_FRAME       = 4.0f;    // Wischweg pro Bild, bezogen auf FRAMES_REFERENCE (4 px bei 144 Bildern = 0,625 Grad pro Pixel)
const bool     INVERT_DRAG            = false;   // true: Wischrichtung umkehren
const float    FRICTION               = 1.2f;    // zähe Reibung beim Ausklingen (kleiner = länger, größer = kürzer)
const float    BRAKE                  = 25.0f;   // konstante Bremsung am Ende in Bildern/s², bezogen auf FRAMES_REFERENCE (größer = stoppt früher und ruhiger)
const float    FLING_GAIN             = 0.5f;    // wie viel der Wischgeschwindigkeit als Schwung bleibt (1.0 = alles)
const float    MAX_FLING_SPEED        = 120.0f;  // höchste Ausklinggeschwindigkeit in Bildern/s, bezogen auf FRAMES_REFERENCE
const uint32_t RESUME_AFTER_MS        = 5000;    // Ruhezeit bis zum automatischen Start
const bool     RESTART_AT_FIRST_FRAME = false;   // true: Auto-Start immer bei Bild 1, false: ab dem aktuellen Bild vorwärts

// Ausrichtung (Lagesensor QMI8658)
const char     ORIENTATION_VERTICAL_AXIS = 'Y';    // Sensorachse, die beim aufrecht gehaltenen Display senkrecht steht ('X' oder 'Y')
const bool     ORIENTATION_INVERT        = true;  // true, falls "Up" und "Down" vertauscht sind
const bool     PRINT_IMU_DEBUG           = false;  // true: Messwerte im Monitor, um die beiden Werte oben passend einzustellen
const uint32_t ROTATE_ANIMATION_MS       = 350;    // Dauer der Drehanimation des Bildes bei Ausrichtungswechsel (0 = sofort drehen)

// Settings-Menü (BOOT kurz drücken zum Öffnen und Schließen)
const int      MENU_ROTATION       = 270;     // Drehung des Menüs im Uhrzeigersinn: 90 oder 270 = Querformat (wie die Animation), 0 = hochkant.
                                              // Steht das Menü auf dem Kopf, nimm den anderen Wert (90 <-> 270).
const bool     MENU_TOUCH_SWAP_XY  = false;   // Touch-Rohwerte sind Display-Koordinaten (hochkant). Nur ändern, wenn der Punkt (siehe unten) falsch wandert.
const bool     MENU_TOUCH_MIRROR_X = false;   // danach waagerecht spiegeln
const bool     MENU_TOUCH_MIRROR_Y = false;   // danach senkrecht spiegeln
const bool     MENU_SHOW_TOUCH_DOT = false;   // true: roter Punkt unter dem Finger, zum Prüfen der Touch-Umrechnung

// 3D-Modelle: Ordner auf der SD-Karte, dessen Unterordner je ein Modell sind (zum Beispiel /models/polo). In jedem
// Unterordner liegen nur die Bilder 1.jpg, 2.jpg, ... (es werden so viele geladen, wie da sind, höchstens 400), und
// zwar die mit convert_frames.py umgewandelten JPEGs, keine PNGs. Die Namen der Unterordner sind frei wählbar.
// Beim Start wird das Modell geladen, dessen Ordnername im Alphabet zuerst kommt. Im Settings-Menü wechselt ein
// Tipp auf den Knopf mit dem Modellnamen zum nächsten.
const char *const MODELS_FOLDER = "/models";

// Kurze Statusanzeige bei einer Änderung (Touch gesperrt oder aktiviert): im Menü links neben dem Akku,
// sonst oben rechts über der Animation. Beim Aufwachen aus dem Sleep erscheint sie nicht.
const bool     STATUS_ICON_ENABLED  = true;   // false = keine Statusanzeige
const uint32_t STATUS_ICON_MS       = 2500;   // so lange bleibt das Symbol sichtbar (Millisekunden)
const int      STATUS_ICON_SIZE     = 30;     // Durchmesser des Symbols über der Animation in Pixeln (höchstens 56)
const int      STATUS_ICON_MARGIN   = 14;     // Abstand zur Ecke oben rechts in Pixeln
const uint8_t  STATUS_ICON_BACKDROP = 150;    // Deckkraft der dunklen Scheibe hinter dem Symbol (0 bis 255, 0 = keine), damit es auf hellen Bildern lesbar bleibt
static_assert(STATUS_ICON_SIZE + 8 <= 64, "STATUS_ICON_SIZE darf hoechstens 56 sein");

// Akku (3,7-V-Lithium, 310 mAh)
const bool     PRINT_BATTERY             = false;    // Akku-Status regelmäßig im Seriellen Monitor ausgeben
const uint32_t BATTERY_PRINT_MS          = 1000;    // Abstand der Akku-Messung in Millisekunden (Monitor-Ausgabe und Menü)
const uint16_t BATTERY_CHARGE_CURRENT_MA = 150;     // Ladestrom (0 = nicht ändern). Faustregel 0,5 C: bei 310 mAh etwa 150 mA
const uint16_t BATTERY_CHARGE_TARGET_MV  = 4200;    // Ladeziel (0 = nicht ändern). 4200 = 4,20 V für normale Lithium-Akkus
const float    BATTERY_CAPACITY_MAH      = 310.0f;  // Kapazität des Akkus (zum Schätzen des Stromverbrauchs aus der Entladung)
const uint16_t BATTERY_VBUS_LIMIT_MA     = 0;       // Grenze für den Strom aus USB (0 = nicht ändern). Der Startwert steht beim Start im Monitor
const bool     BATTERY_LOG_DISCHARGE     = true;    // Entladung ohne USB messen und im Monitor melden (zeigt, wie viel Strom das Board zieht)

// Inaktivität (kein Berühren des Displays und kein Tastendruck)
const uint32_t IDLE_DIM_AFTER_MS   = 40000;   // nach dieser Zeit wird der Bildschirm abgedunkelt
const uint32_t IDLE_SLEEP_AFTER_MS = 50000;   // nach dieser Zeit geht es in den Sleep-Modus
const uint8_t  IDLE_DIM_PERCENT    = 20;      // Helligkeit beim Abdunkeln in Prozent der normalen Helligkeit
const uint32_t DIM_FADE_MS         = 800;     // so sanft wird abgedunkelt
const uint32_t BRIGHT_FADE_MS      = 200;     // so schnell wird bei Berührung wieder hell

// Sleep-Modus (PWR-Button kurz drücken)
const uint8_t  AWAKE_BRIGHTNESS = 255;      // Helligkeit beim Start (danach stellst du sie im Menü ein)
const uint32_t SLEEP_FADE_MS    = 250;      // Dauer des Aus- und Einblendens
const uint32_t SLEEP_CPU_MHZ    = 80;       // Prozessortakt im Schlaf, spart Strom (danach wieder der normale Takt)
const uint32_t SLEEP_POLL_MS    = 50;       // so oft wird im Schlaf auf den PWR-Button geachtet (mit USB)
const bool     SLEEP_LIGHT_SLEEP         = true;   // im Sleep ohne USB: Light Sleep, spart sehr viel Strom (trennt dabei kein USB, da es nur ohne Kabel läuft)
const uint32_t SLEEP_LIGHT_PERIOD_MS     = 200;    // so oft wacht das Board im Light Sleep kurz auf und schaut nach PWR (länger = sparsamer, aber träger)
const uint32_t SLEEP_POWER_OFF_AFTER_MIN = 0;      // nach so vielen Minuten Sleep ohne USB ganz ausschalten (0 = nie). Einschalten dann mit PWR (Neustart)

// Buttons
const uint32_t BUTTON_LONG_PRESS_MS = 1000;   // Haltezeit für einen langen Druck am BOOT-Button (PWR: legt der AXP2101 fest, ca. 1 s)
// -----------------------------------------------

// Display ein- und ausschalten. Der Player ruft das selbst auf (nie gleichzeitig mit dem Zeichnen).
void hookBrightness(uint8_t b) { gfx->setBrightness(b); }
void hookDisplayOff()          { gfx->displayOff(); }
void hookDisplayOn()           { gfx->displayOn(); }

// ---------------------------------------------------------------------
//  Akku: wird einmal gelesen und dann für die Monitor-Ausgabe und das Menü verwendet.
// ---------------------------------------------------------------------
BatteryInfo batteryInfo;               // zuletzt gelesene Werte
bool        batteryInfoValid = false;
uint32_t    lastBatteryMs = 0;

bool sleeping = false;                 // Sleep-Modus angefordert

bool readBattery() {
  batteryInfoValid = battery.read(batteryInfo);
  if (batteryInfoValid) {
    // Spannungs-Trend (in mV pro Minute) mitführen; bei Wechsel von USB, Laden oder Sleep neu beginnen
    const int state = (batteryInfo.usbPresent ? 1 : 0) | (batteryInfo.charging ? 2 : 0) | (sleeping ? 4 : 0);
    voltageTrend.add(millis(), batteryInfo.voltageMv, state);
    batteryInfo.trendValid = voltageTrend.mvPerMin(batteryInfo.trendMvPerMin);
  }
  return batteryInfoValid;
}

// Füttert die Entladungs-Statistik mit den zuletzt gelesenen Werten. Geht ein Messzeitraum ohne
// USB zu Ende (zum Beispiel weil das Kabel angesteckt wird), steht das Ergebnis sofort im Monitor.
void trackDischarge(bool sleepingNow) {
  if (!BATTERY_LOG_DISCHARGE || !batteryInfoValid) return;
  if (dischargeLog.update(batteryInfo, sleepingNow, millis())) {
    DischargeLog::print(USBSerial, dischargeLog.latest());
  }
}

// Gibt die letzten Entladungs-Ergebnisse noch einmal aus (falls der Monitor erst später offen war)
void printDischargeSummary() {
  if (!BATTERY_LOG_DISCHARGE) return;
  DischargeLog::print(USBSerial, dischargeLog.lastSleep());
  DischargeLog::print(USBSerial, dischargeLog.lastActive());
}

// Zeigt die zuletzt gelesenen Akku-Werte oben rechts im Menü (Prozentzahl und Batterie-Symbol)
void showBatteryInMenu() {
  if (!batteryInfoValid) { menu.setBattery(-1, false); return; }
  menu.setBattery(BatteryManager::displayPercent(batteryInfo), batteryInfo.charging);
}

// ---------------------------------------------------------------------
//  Statusanzeige: im Menü links neben dem Akku, sonst oben rechts über der Animation.
// ---------------------------------------------------------------------
// Überträgt den Zustand der Statusanzeige auf das Menü und auf die Animation. Aufrufen, wenn sich das
// Symbol oder die Ausrichtung des Boards ändert.
void refreshStatusIcon() {
  const StatusIconKind kind = statusIcon.kind();
  menu.setStatusIcon(kind);                                   // im Menü
  if (kind == STATUS_ICON_NONE) { player.clearOverlay(); return; }

  // Über der Animation: oben rechts aus Sicht des Betrachters, also mit der Drehung des Menüs
  const int pad = 4;                                          // Rand für die dunkle Scheibe
  const int side = StatusIcon::maskSide(STATUS_ICON_SIZE, pad);
  static uint8_t ovFg[(STATUS_ICON_SIZE + 8) * (STATUS_ICON_SIZE + 8)];
  static uint8_t ovBg[(STATUS_ICON_SIZE + 8) * (STATUS_ICON_SIZE + 8)];
  const int rot = menu.totalRotation();
  StatusIcon::renderMask(kind, STATUS_ICON_SIZE, pad, rot, STATUS_ICON_BACKDROP, ovFg, ovBg);

  const int lx = menu.menuWidth() - STATUS_ICON_MARGIN - side;   // linke obere Ecke im Menü-Koordinatensystem
  const int ly = STATUS_ICON_MARGIN;
  int ax, ay, bx, by;                                         // gegenüberliegende Ecken auf dem Display
  SettingsMenu::menuToPanel(rot, lx, ly, LCD_WIDTH, LCD_HEIGHT, ax, ay);
  SettingsMenu::menuToPanel(rot, lx + side - 1, ly + side - 1, LCD_WIDTH, LCD_HEIGHT, bx, by);
  player.setOverlay(ovFg, ovBg, (ax < bx ? ax : bx), (ay < by ? ay : by), side, side);
}

// ---------------------------------------------------------------------
//  Settings-Menü: Der Player gibt das Display frei, solange das Menü offen ist.
// ---------------------------------------------------------------------
uint8_t normalBrightness = AWAKE_BRIGHTNESS;   // aktuelle normale Helligkeit (im Menü einstellbar)
bool    menuWanted = false;                    // Menü soll offen sein
bool    menuReady  = false;                    // LVGL wurde erfolgreich eingerichtet
ModelSwitch modelSwitch;                       // Auswahl und Laden des 3D-Modells (Ablauf beim Verlassen des Menüs)
bool    modelSwitchPending = false;            // im Menü wurde der Modell-Knopf getippt

// Wird beim Verschieben des Sliders aufgerufen (der Player hat das Display freigegeben)
void onMenuBrightness(int percent) {
  normalBrightness = (uint8_t)((percent * 255) / 100);
  gfx->setBrightness(normalBrightness);
  player.syncBrightness(normalBrightness);       // der Player merkt sich den neuen Wert
}

void openMenu() {
  if (!menuReady || menuWanted) return;
  menuWanted = true;
  player.setHold(true);                          // Player hört auf zu zeichnen, dann geht das Menü auf
  USBSerial.println("Menue: geoeffnet");
}

void closeMenu(bool resume) {
  if (!menuWanted) return;
  menuWanted = false;
  menu.close();
  player.setHold(false);                         // Player zeichnet das aktuelle Bild wieder
  if (resume) {
    sequence.begin();                            // Steuerung beginnt wieder im Automatik-Zustand
    player.play();
  }
  USBSerial.printf("Menue: geschlossen (Helligkeit %d %%)\n", menu.brightnessPercent());
}

void leaveMenu(ModelSwitch::Reason reason);     // weiter unten
void doEnterSleep();                            // weiter unten

void toggleMenu() {
  if (menuWanted) leaveMenu(ModelSwitch::LEAVE_MENU);   // verlassen (lädt vorher ein ausgewähltes Modell)
  else            openMenu();
}

// In loop() aufrufen, solange das Menü offen sein soll: wartet, bis der Player das Display
// freigegeben hat, öffnet dann das Menü und gibt ihm die Touch-Eingaben.
void handleMenu(bool touching, int rawX, int rawY) {
  if (!menu.isOpen() && player.isHeld()) {
    gfx->setBrightness(normalBrightness);        // falls gerade abgedunkelt war: im Menü normal hell
    player.syncBrightness(normalBrightness);
    menu.setBrightnessPercent((normalBrightness * 100) / 255);
    readBattery();                               // aktuelle Akku-Werte beim Öffnen anzeigen
    showBatteryInMenu();
    menu.setModelName(models.count() > 0 ? models.name(modelSwitch.selected()) : "-");
    menu.setModelBusy(modelSwitch.busy());
    menu.open();
  }
  if (menu.isOpen()) menu.update(touching, rawX, rawY);
}

// ---------------------------------------------------------------------
//  3D-Modell wechseln (Knopf im Menü)
//  Ein Tipp wählt nur das nächste Modell aus, der Name auf dem Knopf ändert sich sofort. Geladen wird erst
//  beim Verlassen des Menüs (BOOT, oder Sleep per PWR bzw. nach Inaktivität). Das Menü bleibt währenddessen
//  sichtbar (Name gedimmt) und schließt danach von selbst. Den Ablauf regelt ModelSwitch (ModelList.h).
// ---------------------------------------------------------------------
// Rückruf des Knopfs: nur vormerken, die Arbeit macht handleModels()
void onModelNext() { modelSwitchPending = true; }

// Führt aus, was nach dem Verlassen des Menüs zu tun ist
void runModelAction(ModelSwitch::Action action) {
  if (action == ModelSwitch::CLOSE_MENU)  closeMenu(true);
  else if (action == ModelSwitch::SLEEP)  doEnterSleep();
}

// Das Menü soll verlassen werden (BOOT) oder das Board soll schlafen (PWR, Inaktivität).
// Ist ein anderes Modell ausgewählt, wird es zuerst geladen.
void leaveMenu(ModelSwitch::Reason reason) {
  ModelSwitch::Action action = modelSwitch.leave(reason);
  if (action == ModelSwitch::START_LOAD) {
    char path[96];
    if (models.path(modelSwitch.selected(), path, sizeof(path)) && player.requestModel(path)) {
      modelSwitch.loadStarted();
      menu.setModelBusy(true);
      USBSerial.printf("Modell: lade %s ...\n", models.name(modelSwitch.wanted()));
      return;                                                   // das Menü bleibt bis zum Ende offen
    }
    USBSerial.println("Hinweis: Das Modell kann gerade nicht geladen werden");
    action = modelSwitch.loadRejected();
    menu.setModelName(models.name(modelSwitch.selected()));
  } else if (action == ModelSwitch::NONE) {
    USBSerial.println("Menue: es wird noch geladen, danach geht es weiter");
    return;
  }
  runModelAction(action);
}

// In loop() aufrufen: Tipps auf den Knopf auswerten und ein fertiges Laden abschließen
void handleModels() {
  if (modelSwitchPending) {
    modelSwitchPending = false;
    if (modelSwitch.tap()) {
      menu.setModelName(models.name(modelSwitch.selected()));   // sofort anzeigen, geladen wird erst beim Verlassen
      USBSerial.printf("Modell ausgewaehlt: %s%s\n", models.name(modelSwitch.selected()),
                       modelSwitch.changePending() ? " (wird beim Verlassen des Menues geladen)" : "");
    }
  }
  if (modelSwitch.busy() && player.isReloading()) {
    menu.setLoadProgress(player.loadProgress());                // Ladebalken nachführen
  }
  if (modelSwitch.busy() && !player.isReloading()) {
    menu.setLoadProgress(100);
    const int result = player.reloadResult();
    player.ackReload();
    const bool ok = (result == AnimationPlayer::RELOAD_OK);
    const int wanted = modelSwitch.wanted();
    const ModelSwitch::Action action = modelSwitch.loadFinished(ok);
    menu.setModelBusy(false);
    if (ok) {
      models.select(wanted);
      USBSerial.printf("Modell: %s (%d Bilder)\n", models.name(wanted), player.frameCount());
    } else {
      menu.setModelName(models.name(modelSwitch.selected()));   // Anzeige zurück auf das bisherige Modell
      USBSerial.printf("Fehler: Das Modell %s liess sich nicht laden%s\n", models.name(wanted),
                       result == AnimationPlayer::RELOAD_LOST ? " (auch das bisherige nicht!)" : ", das bisherige bleibt");
    }
    runModelAction(action);                                     // danach Menü schließen oder schlafen
  }
}

uint32_t sleepStartMs  = 0;       // seit wann das Board schläft
bool     cpuLowered    = false;   // Prozessortakt im Schlaf abgesenkt
uint32_t normalCpuMhz  = 240;     // normaler Prozessortakt (wird in setup() gelesen)

// Sleep-Modus starten: Bildschirm aus und Strom sparen.
void doEnterSleep() {
  if (sleeping) return;
  closeMenu(false);                              // ein offenes Menü zuerst schließen
  if (statusIcon.visible()) { statusIcon.hide(); refreshStatusIcon(); }   // keine Statusanzeige mit in den Sleep nehmen
  sleeping = true;
  sleepStartMs = millis();
  player.setSleep(true);                         // blendet aus und schaltet das Display ab
  USBSerial.println("Sleep: Bildschirm geht aus (PWR kurz druecken zum Aufwachen)");
}

// Sleep angefordert (PWR oder Inaktivität). Ist das Menü offen und ein anderes Modell ausgewählt,
// wird es vorher geladen (das Menü bleibt dabei sichtbar), danach geht das Board schlafen.
void enterSleep() {
  if (sleeping) return;
  if (menuWanted) leaveMenu(ModelSwitch::LEAVE_SLEEP);
  else            doEnterSleep();
}

// Aufwachen: Takt zurück, Display an und einblenden, Automatik startet sanft.
void exitSleep() {
  if (!sleeping) return;
  sleeping = false;
  if (cpuLowered) { setCpuFrequencyMhz(normalCpuMhz); cpuLowered = false; }
  player.setBrightness(normalBrightness, 0);     // beim Aufwachen auf die eingestellte Helligkeit
  player.setSleep(false);
  sequence.begin();                              // Steuerung beginnt wieder im Automatik-Zustand
  idle.reset();                                  // Inaktivitäts-Zeit beginnt neu
  USBSerial.println("Sleep: aufgewacht");
  printDischargeSummary();                       // was der Sleep ohne USB gekostet hat
}

// Touch-Eingabe sperren oder wieder erlauben (gegen versehentliche Berührungen).
// Der Status bleibt auch über den Sleep-Modus hinweg erhalten.
void toggleTouchInput() {
  bool on = touchLock.toggle();
  USBSerial.println(on ? "Touch-Eingabe: aktiviert" : "Touch-Eingabe: deaktiviert");
  if (touchLock.consumeChange() && STATUS_ICON_ENABLED) {      // echte Änderung: kurz das passende Symbol zeigen
    statusIcon.show(on ? STATUS_ICON_TOUCH_ON : STATUS_ICON_TOUCH_OFF, millis(), STATUS_ICON_MS);
    refreshStatusIcon();
  }
}

// Wertet die Button-Ereignisse aus: Meldung im Seriellen Monitor, PWR kurz = Sleep ein/aus,
// BOOT lang = Touch-Eingabe sperren/erlauben (nur bei eingeschaltetem Bildschirm).
void handleButtons() {
  buttons.update();
  ButtonEvent ev;
  while (buttons.poll(ev)) {
    USBSerial.printf("Button %d (%s) %s\n", ev.button, ButtonManager::name(ev.button),
                     (ev.type == BUTTON_LONG_PRESS) ? "held (long press)" : "pressed (short press)");
    idle.activity();                             // Tastendruck zählt als Eingabe
    if (ev.button == ButtonManager::BUTTON_PWR && ev.type == BUTTON_SHORT_PRESS) {
      if (sleeping) exitSleep(); else enterSleep();
    }
    if (ev.button == ButtonManager::BUTTON_BOOT && ev.type == BUTTON_LONG_PRESS && !sleeping) {
      toggleTouchInput();
    }
    if (ev.button == ButtonManager::BUTTON_BOOT && ev.type == BUTTON_SHORT_PRESS && !sleeping) {
      toggleMenu();
    }
  }
}

// Inaktivität: nach IDLE_DIM_AFTER_MS abdunkeln, nach IDLE_SLEEP_AFTER_MS schlafen.
// Berühren oder ein Tastendruck macht den Bildschirm wieder normal hell.
void handleIdle(bool touching) {
  idle.update(touching);
  IdleEvent e;
  while (idle.poll(e)) {
    if (menuWanted && e != IDLE_EVENT_SLEEP) continue;   // bei offenem Menü wird nicht abgedunkelt
    if (e == IDLE_EVENT_DIM) {
      const uint8_t level = (uint8_t)(((uint32_t)normalBrightness * IDLE_DIM_PERCENT) / 100);
      player.setBrightness(level, DIM_FADE_MS);
      USBSerial.printf("Inaktiv: Bildschirm wird auf %d %% abgedunkelt\n", IDLE_DIM_PERCENT);
    } else if (e == IDLE_EVENT_BRIGHT) {
      player.setBrightness(normalBrightness, BRIGHT_FADE_MS);
      USBSerial.println("Aktiv: Bildschirm wieder normal hell");
    } else {
      USBSerial.println("Inaktiv: Sleep-Modus startet");
      enterSleep();
    }
  }
}

bool upsideDown = false;   // aktuelle Ausrichtung des Bildes (true = um 180 Grad gedreht)

// Übernimmt eine neue Ausrichtung: Meldung im Monitor, Bild drehen und die Wischrichtung des
// Touchs mitdrehen (das Touchfeld dreht sich mit dem Board, das Bild soll sich aber gleich anfühlen).
void applyOrientation(Orientation o) {
  upsideDown = (o == ORIENT_DOWN);
  USBSerial.printf("alignment %s\n", OrientationManager::name(o));
  player.setUpsideDown(upsideDown);                       // dreht das Bild mit kurzer Animation
  sequence.setInvertDrag(INVERT_DRAG != upsideDown);
  menu.setUpsideDown(upsideDown);                         // Menü und dessen Touch mitdrehen
  if (statusIcon.visible()) refreshStatusIcon();          // ein sichtbares Symbol wandert in die neue obere rechte Ecke
}

// Prüft die Lage des Boards und dreht bei Bedarf das Bild.
void handleOrientation() {
  orientation.update();
  Orientation o;
  while (orientation.poll(o)) applyOrientation(o);
}

// Liest den Akku einmal pro BATTERY_PRINT_MS. Die Werte gehen in den Seriellen Monitor
// (wenn PRINT_BATTERY an ist), in die Entladungs-Statistik und, solange es offen ist, in die
// Akkuanzeige des Menüs.
void handleBattery() {
  if (!PRINT_BATTERY && !menu.isOpen() && !BATTERY_LOG_DISCHARGE) return;   // nur lesen, wenn es jemand braucht
  if ((millis() - lastBatteryMs) < BATTERY_PRINT_MS) return;
  lastBatteryMs = millis();
  if (readBattery()) {
    trackDischarge(false);
    if (PRINT_BATTERY) battery.printInfo(USBSerial, batteryInfo);
    if (menu.isOpen()) showBatteryInMenu();
  } else if (PRINT_BATTERY) {
    USBSerial.println("Akku: AXP2101 nicht erreichbar");
  }
}

// Ein Durchgang im Sleep: Akku lesen (USB erkennen, Statistik, Ausgabe), nach langem Sleep ohne USB
// ganz ausschalten, sonst Strom sparen: ohne USB im Light Sleep, mit USB nur eine kurze Pause.
void sleepTick() {
  const uint32_t now = millis();

  if (!batteryInfoValid || (now - lastBatteryMs) >= BATTERY_PRINT_MS) {
    lastBatteryMs = now;
    if (readBattery()) {
      trackDischarge(true);
      if (PRINT_BATTERY) battery.printInfo(USBSerial, batteryInfo);
    } else if (PRINT_BATTERY) {
      USBSerial.println("Akku: AXP2101 nicht erreichbar");
    }
  }

  const bool onBattery = batteryInfoValid && batteryInfo.present && !batteryInfo.usbPresent;

  // Mit Kabel gelegentlich die letzten Entladungs-Ergebnisse zeigen (der Monitor ist dann offen)
  static uint32_t lastSummaryMs = 0;
  if (!onBattery && (now - lastSummaryMs) >= 10000) {
    lastSummaryMs = now;
    printDischargeSummary();
  }

  // Lange im Sleep ohne USB: ganz ausschalten (Einschalten mit PWR)
  if (SLEEP_POWER_OFF_AFTER_MIN > 0 && onBattery &&
      (now - sleepStartMs) >= (uint32_t)SLEEP_POWER_OFF_AFTER_MIN * 60000UL) {
    USBSerial.println("Sleep: lange ohne USB, das Board wird ausgeschaltet (PWR druecken zum Einschalten)");
    delay(100);
    battery.powerOff();
    delay(1000);
    sleepStartMs = millis();                     // läuft es doch weiter, später noch einmal versuchen
  }

  // Strom sparen: Light Sleep, aber nur ohne USB (das Kabel würde dabei die Verbindung verlieren)
  if (SLEEP_LIGHT_SLEEP && onBattery && cpuLowered && player.isAsleep()) {
    esp_sleep_enable_timer_wakeup((uint64_t)SLEEP_LIGHT_PERIOD_MS * 1000ULL);
    esp_light_sleep_start();
  } else {
    delay(SLEEP_POLL_MS);
  }
}

void setup() {
  normalCpuMhz = getCpuFrequencyMhz();   // wird nach dem Sleep wieder eingestellt
  USBSerial.setTxBufferSize(1024);   // genug Platz für die Statistik-Zeilen
  USBSerial.begin(115200);
  USBSerial.setTxTimeoutMs(0);       // nie auf einen nicht lesenden PC warten (sonst ca. 100 ms Hänger pro Ausgabe)
  delay(500);

  Wire.begin(IIC_SDA, IIC_SCL);
  if (!expander.begin(0x20)) {
    USBSerial.println("Fehler: XCA9554 Chip nicht gefunden!");
    while (1);
  }

  expander.pinMode(0, OUTPUT);
  expander.pinMode(1, OUTPUT);
  expander.pinMode(2, OUTPUT);
  expander.digitalWrite(0, LOW);
  expander.digitalWrite(1, LOW);
  expander.digitalWrite(2, LOW);
  delay(20);
  expander.digitalWrite(0, HIGH);
  expander.digitalWrite(1, HIGH);
  expander.digitalWrite(2, HIGH);
  delay(50);

  gfx->begin();
  gfx->fillScreen(RGB565_BLACK);

  for (int i = 0; i <= 255; i++) {
    gfx->setBrightness(i);
    delay(2);
  }

  // Settings-Menü (LVGL) einrichten
  menu.setRotation(MENU_ROTATION);               // Querformat wie die Animation (vor begin())
  menuReady = menu.begin(gfx, LCD_WIDTH, LCD_HEIGHT);
  if (menuReady) {
    menu.setOnBrightness(onMenuBrightness);
    menu.setOnModelNext(onModelNext);
    menu.setTouchMapping(MENU_TOUCH_SWAP_XY, MENU_TOUCH_MIRROR_X, MENU_TOUCH_MIRROR_Y);
    menu.setShowTouchDot(MENU_SHOW_TOUCH_DOT);
    menu.setBrightnessPercent((normalBrightness * 100) / 255);
  } else {
    USBSerial.println("Hinweis: LVGL konnte nicht eingerichtet werden (zu wenig Speicher), das Menue steht nicht zur Verfuegung.");
  }

  // Lagesensor (I2C läuft bereits)
  orientation.setLog(USBSerial);
  orientation.setVerticalAxis(ORIENTATION_VERTICAL_AXIS, ORIENTATION_INVERT);
  orientation.setDebug(PRINT_IMU_DEBUG);
  if (!orientation.begin()) {
    USBSerial.println("Hinweis: Lagesensor QMI8658 nicht gefunden, die Ausrichtung wird nicht erkannt.");
  } else {
    // Anfangslage bestimmen, bevor das erste Bild erscheint (ohne Drehanimation beim Einschalten)
    uint32_t t0 = millis();
    while (millis() - t0 < 700) {
      orientation.update();
      Orientation o;
      while (orientation.poll(o)) applyOrientation(o);
      delay(10);
    }
  }

  // Akku: Messung einrichten und einen schonenden Ladestrom für die kleine Zelle einstellen
  battery.setChargeCurrentMa(BATTERY_CHARGE_CURRENT_MA);
  battery.setChargeTargetMv(BATTERY_CHARGE_TARGET_MV);
  battery.setVbusLimitMa(BATTERY_VBUS_LIMIT_MA);
  dischargeLog.setCapacityMah(BATTERY_CAPACITY_MAH);
  if (battery.begin()) {
    battery.printSettings(USBSerial);
  } else {
    USBSerial.println("Hinweis: AXP2101 hat nicht geantwortet, der Akku-Status steht nicht zur Verfügung.");
  }

  if (!sdManager.begin()) {
    USBSerial.println("Fehler: SD-Karte konnte nicht initialisiert werden!");
    return;
  }

  // Buttons (BOOT an GPIO0, PWR über den AXP2101; I2C läuft bereits)
  buttons.setLongPressMs(BUTTON_LONG_PRESS_MS);
  if (!buttons.begin()) {
    USBSerial.println("Hinweis: AXP2101 hat nicht geantwortet, der PWR-Button steht nicht zur Verfügung.");
  }

  player.setLog(USBSerial);
  player.setDisplayHooks(hookBrightness, hookDisplayOff, hookDisplayOn);
  player.setAwakeBrightness(AWAKE_BRIGHTNESS);
  player.setSleepFadeMs(SLEEP_FADE_MS);
  player.setFps(TARGET_FPS);
  player.setStats(PRINT_STATS);
  player.setAutoRevolutionSeconds(AUTO_REVOLUTION_SECONDS);
  player.setStartRamp(START_RAMP_SECONDS, START_RAMP_FACTOR);
  player.setRotateAnimationMs(ROTATE_ANIMATION_MS);

  // 3D-Modelle suchen: jeder Unterordner von MODELS_FOLDER ist ein Modell, beim Start gilt das erste
  char modelPath[96] = "";
  models.scan(MODELS_FOLDER, &USBSerial);
  modelSwitch.reset(models.count(), 0);          // beim Start gilt das erste Modell
  if (models.select(0) && models.path(0, modelPath, sizeof(modelPath))) {
    USBSerial.printf("Modell beim Start: %s\n", models.name(0));
  } else {
    strncpy(modelPath, MODELS_FOLDER, sizeof(modelPath) - 1);   // Notlösung: Bilder direkt in MODELS_FOLDER versuchen
    USBSerial.printf("Fehler: In %s liegt kein Modell (Unterordner mit 1.jpg, 2.jpg, ...)!\n", MODELS_FOLDER);
  }
  if (!player.setFolder(modelPath)) {
    USBSerial.println("Fehler: Der Pfad des Modells ist zu lang (hoechstens 95 Zeichen)");
  }
  if (!player.begin()) {   // lädt die Frames und startet die Wiedergabe
    USBSerial.println("Fehler: Animation konnte nicht gestartet werden!");
    return;
  }

  // Touch (CST820 an Adresse 0x15, I2C ist oben bereits gestartet)
  if (!touch.begin(0x15, TP_INT)) {
    USBSerial.println("Hinweis: Touch hat noch nicht geantwortet (kann im Ruhemodus normal sein).");
  }

  sequence.setLog(USBSerial);
  sequence.setReferenceFrames(FRAMES_REFERENCE);
  sequence.setPixelsPerFrame(PIXELS_PER_FRAME);
  sequence.setInvertDrag(INVERT_DRAG != upsideDown);   // upsideDown: Anfangslage vom Lagesensor
  sequence.setFriction(FRICTION);
  sequence.setBrake(BRAKE);
  sequence.setFlingGain(FLING_GAIN);
  sequence.setMaxFlingSpeed(MAX_FLING_SPEED);
  sequence.setResumeAfterMs(RESUME_AFTER_MS);
  sequence.setRestartAtFirstFrame(RESTART_AT_FIRST_FRAME);
  sequence.begin();

  idle.setDimAfterMs(IDLE_DIM_AFTER_MS);
  idle.setSleepAfterMs(IDLE_SLEEP_AFTER_MS);
  idle.begin();

  USBSerial.println("Setup abgeschlossen. Animation startet.");
}

void loop() {
  if (sleeping) {
    // Im Schlaf: nur auf den PWR-Button (und die Lage) achten, alles andere ruht
    if (!cpuLowered && player.isAsleep()) {   // erst absenken, wenn das Display wirklich aus ist
      setCpuFrequencyMhz(SLEEP_CPU_MHZ);
      cpuLowered = true;
    }
    handleButtons();
    handleOrientation();
    sleepTick();
    return;
  }

  // Die Steuerung ist hier nur noch: Touch lesen und an die Sequenz-Steuerung geben.
  int x = 0, y = 0;
  bool raw = touchLock.isEnabled() && touch.read(x, y);   // gesperrt: Touch wird gar nicht gelesen
  bool touching = touchLock.filter(raw);                  // gesperrt: Berührungen zählen nicht (auch nicht für Abdunkeln/Sleep)
  if (menuWanted) handleMenu(touching, x, y);   // Menü offen: es bekommt die Touch-Eingaben
  else            sequence.update(touching, y);
  handleModels();                               // Modellwechsel starten und abschließen
  handleButtons();
  if (statusIcon.update(millis())) refreshStatusIcon();   // Anzeigedauer abgelaufen: ausblenden
  handleIdle(touching);
  handleOrientation();
  handleBattery();
  delay(10);
}
