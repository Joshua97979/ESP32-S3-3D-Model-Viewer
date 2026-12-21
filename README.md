# ESP32-S3 3D-Modell-Viewer

Ein interaktiver 3D-Modell-Viewer auf Basis des **Waveshare ESP32-S3 1.8" AMOLED** Boards. Gerenderte Bildsequenzen (z. B. aus Blender) werden von einer microSD-Karte geladen, im PSRAM gepuffert und als flüssige Animation mit Touch-Trägheit, automatischer Rotation, Ausrichtungserkennung, Energiemanagement und LVGL-Einstellungsmenü dargestellt.

> **Hinweis:** Die Idee zu diesem Projekt stammt von einem Produkt namens [RepliKey](https://replikey.com), welches in Deutschland aber leider nicht verkauft wird. Der Code für dieses Projekt wurde fast vollständig von Claude (Anthropic) programmiert.

## Schnellstart

Wie du das Projekt auf deinem eigenen ESP32 zum Laufen bringst (Arduino IDE einrichten, die mitgelieferten Bibliotheken kopieren, Bilder umwandeln, SD-Karte vorbereiten, Sketch hochladen), steht im [Quick-Start-Guide](Arduino_IDE_Einstellungen_quick_start_guide.md).

## Hardware

* **Board:** Waveshare ESP32-S3 1.8" AMOLED (Display CO5300, 368 × 448 Pixel; Touch CST820; Power-Chip AXP2101; Lagesensor QMI8658; 8 MB PSRAM)

* **Speicher:** microSD-Karte

* **Optional:** Akku für den Mobilbetrieb

## Funktionen

* **Flüssige Sequenz-Wiedergabe:** Lädt JPEG-Frames von der SD-Karte in den PSRAM und spielt sie als Endlosschleife ab (Ziel: 24 Bilder pro Sekunde). Pro Modell sind bis zu 400 Bilder möglich, z. B. 360 Bilder für eine Drehung mit 1° pro Frame. Das Dekodieren und das Senden an das Display laufen auf getrennten Prozessorkernen.

* **Beschnittene Bilder:** Der Konverter schneidet die Bilder auf den Bereich mit dem Motiv zu und legt die Lage des Ausschnitts als Kommentar (`3DV1 x=… y=… w=… h=… W=368 H=448`) in jedem JPEG ab. Der Player dekodiert dann nur diesen Ausschnitt, der Rest des Displays bleibt schwarz. Das spart Dekodierzeit. Ohne Kommentar zeigt der Player ein Bild als Vollbild, ältere JPEGs funktionieren also weiter.

* **Touch-Steuerung mit Trägheit:** Wischen dreht das Modell vor- oder rückwärts und klingt je nach Wischgeschwindigkeit weich aus. Nach 5 Sekunden ohne Eingabe startet automatisch wieder die Vorwärtsrotation (mit sanftem Anlauf).

* **Automatische Ausrichtung (Auto-Rotate):** Erkennt über den Lagesensor des Boards (`alignment Up` / `alignment Down`), ob das Gerät über Kopf gehalten wird, und dreht die Darstellung um 180° inklusive Anpassung der Wischrichtung. Das Einstellungsmenü dreht mit.

* **Einstellungsmenü (LVGL):** Öffnen und Schließen per kurzem Druck auf den `BOOT`-Button, dargestellt im Querformat:

  * Helligkeitsregler (waagerecht)

  * Batterieanzeige (Prozentwert und Füllstandssymbol)

  * Kurze Statusanzeige bei Änderung der Touch-Sperre (links neben der Batterieanzeige)

  * Modellauswahl-Button zum Durchschalten der Ordner unter `/models`: Ein Tipp wählt nur das nächste Modell aus, geladen wird erst beim Verlassen des Menüs (weißer Ladebalken auf schwarzem Hintergrund)

* **Touch-Sperre:** Langes Halten des `BOOT`-Buttons schaltet die Touch-Eingabe gegen versehentliches Berühren ein oder aus. Bei jeder Änderung erscheint kurz ein Symbol (im Menü neben der Batterieanzeige, sonst oben rechts über der Animation). Die Sperre bleibt über Sleep-Phasen erhalten, nach einem Neustart ist Touch wieder aktiv.

* **Energie- & Sleep-Management:**

  * Abdunkeln nach 40 Sekunden Inaktivität, automatischer Sleep nach 60 Sekunden (beide Zeiten sind in der `.ino` einstellbar).

  * Sleep-Modus per kurzem Druck auf den `PWR`-Button (`Button 2`). Aufgeweckt wird nur mit dem `PWR`-Button.

  * Im Sleep ohne USB-Kabel nutzt das Board Light Sleep (deutlich weniger Strom). Mit angestecktem Kabel bleibt die USB-Verbindung bestehen. Optional schaltet sich das Board nach langem Sleep ganz aus (`SLEEP_POWER_OFF_AFTER_MIN`).

* **Akku-Verwaltung:** Ladestrom und Ladeziel sind einstellbar (für den kleinen 310-mAh-Akku voreingestellt auf 150 mA und 4,20 V). Der Serielle Monitor zeigt jede Sekunde Ladestand, Spannung und Ladestatus. Eine Entladungsmessung schätzt den Stromverbrauch im Sleep, ohne dass das Laden die Messung stört.

## Bedienung

* **Wischen:** Modell drehen (mit Ausklingen); nach 5 s Inaktivität automatischer Weiterlauf.

* **BOOT kurz:** Einstellungsmenü öffnen / schließen. Wurde im Menü ein anderes Modell ausgewählt, wird es beim Schließen geladen (das Menü bleibt dabei sichtbar und schließt danach von selbst).

* **Im Menü:** Helligkeit mit dem Regler einstellen. Ein Tipp auf den Modell-Button wählt das nächste Modell aus.

* **BOOT lang:** Touch-Sperre umschalten (die Buttons bleiben aktiv).

* **PWR kurz:** Sleep-Modus ein- / ausschalten. Aufgeweckt wird nur mit `PWR`. Ist im Menü ein anderes Modell ausgewählt, wird es vor dem Einschlafen noch geladen.

## Wichtige Einstellungen

Am Anfang der `.ino`:

| Einstellung | Wirkung |
|---|---|
| `MODELS_FOLDER` | Ordner auf der SD-Karte, dessen Unterordner die Modelle sind (`/models`) |
| `TARGET_FPS` | Ziel-Bildrate der Automatik |
| `INVERT_DRAG` | Wischrichtung umkehren |
| `MENU_ROTATION` | Drehung des Menüs (270 oder 90 für Querformat; bei verkehrter Anzeige den anderen Wert nehmen) |
| `MENU_SHOW_TOUCH_DOT` | roter Punkt unter dem Finger zum Prüfen der Touch-Umrechnung im Menü |
| `IDLE_DIM_AFTER_MS`, `IDLE_SLEEP_AFTER_MS`, `IDLE_DIM_PERCENT` | Zeiten bis zum Abdunkeln und zum Sleep, Helligkeit beim Abdunkeln |
| `SLEEP_LIGHT_SLEEP`, `SLEEP_POWER_OFF_AFTER_MIN` | Light Sleep ohne USB, automatisches Ausschalten nach langem Sleep (0 = nie) |
| `BATTERY_CHARGE_CURRENT_MA`, `BATTERY_CHARGE_TARGET_MV`, `BATTERY_CAPACITY_MAH` | Ladestrom, Ladeziel und Akku-Kapazität |
| `STATUS_ICON_ENABLED`, `STATUS_ICON_MS`, `STATUS_ICON_SIZE` | Statusanzeige ein/aus, Anzeigedauer, Größe |
| `PRINT_STATS`, `PRINT_BATTERY`, `BATTERY_LOG_DISCHARGE` | Ausgaben im Seriellen Monitor (für den Dauerbetrieb auf `false` stellen) |

## Hinweise

* **Modelle:** Beim Start wird das erste Modell geladen, das heißt der erste Unterordner von `/models` in alphabetischer Reihenfolge (ohne Unterscheidung von Groß- und Kleinschreibung). Dateien und Ordner, deren Name mit einem Punkt beginnt, werden ignoriert. Es werden höchstens 16 Modelle mit Namen unter 32 Zeichen berücksichtigt.

* **SD-Karte:** Sie läuft im 1-Bit-Modus, weil auf dem Board nur eine Datenleitung (D0) verdrahtet ist. Deshalb werden alle Bilder eines Modells einmal beim Start (und beim Modellwechsel) in den PSRAM geladen.

* **Modellwechsel:** Das Laden eines Modells mit 360 Bildern dauert einige Sekunden. Ein weißer Ladebalken zeigt den Fortschritt.

* **Laden:** Am USB-Port eines Computers reicht der Strom oft nicht für Board und Laden gleichzeitig, besonders bei laufender Animation. Besser mit einem Netzteil laden oder das Board dazu in den Sleep schicken.

* **Light Sleep:** Wird nur ohne angestecktes USB-Kabel verwendet, weil er die USB-Verbindung trennt. Mit Kabel bleibt die serielle Verbindung (und damit der Serielle Monitor) auch im Sleep bestehen.

## Projektstruktur

Das Repository enthält den Sketch-Ordner (er muss genauso heißen wie die `.ino`-Datei) und daneben die benötigten Bibliotheken, die README, den Quick-Start-Guide und den Konverter:

```
esp32-s3-3d-modell-viewer/            Repository (Name frei wählbar)
 ├── README.md
 ├── Arduino_IDE_Einstellungen_quick_start_guide.md
 ├── ESP32S3_3D_Modell_Viewer/        Arduino-Sketch
 │    ├── ESP32S3_3D_Modell_Viewer.ino
 │    ├── AnimationPlayer.h
 │    ├── SequenceManager.h
 │    ├── ModelList.h
 │    ├── JpegComment.h
 │    ├── TouchManager.h
 │    ├── TouchLock.h
 │    ├── ButtonManager.h
 │    ├── OrientationManager.h
 │    ├── IdleManager.h
 │    ├── BatteryManager.h
 │    ├── DischargeLog.h
 │    ├── SettingsMenu.h
 │    ├── StatusIcon.h
 │    ├── SDManager.h
 │    └── pin_config.h
 ├── libraries/                       benötigte Bibliotheken
 │    ├── GFX_Library_for_Arduino/
 │    ├── Lvgl/
 │    ├── JPEGDEC/
 │    ├── XPowersLib/
 │    ├── bb_spi_lcd/
 │    ├── Adafruit_XCA9554/
 │    ├── Adafruit_BusIO/
 │    ├── Arduino_DriveBus/
 │    └── lv_conf.h
 └── tools/
      └── convert_frames.py
```

Die Dateien im Einzelnen:

**Hauptprogramm**

| Datei | Aufgabe |
|---|---|
| `ESP32S3_3D_Modell_Viewer.ino` | Hauptprogramm: Einrichtung der Hardware, Hauptschleife, Button-, Touch-, Sleep- und Menü-Logik. Alle Einstellungen stehen am Anfang der Datei (u. a. `MODELS_FOLDER`, `TARGET_FPS`, `MENU_ROTATION`). |

**Wiedergabe & Steuerung**

| Datei | Aufgabe |
|---|---|
| `AnimationPlayer.h` | Lädt die JPEGs in den PSRAM, dekodiert sie (Kern 1) und sendet sie an das Display (Kern 0). Außerdem: Wiedergabetempo und Sanftanlauf, Drehen um 180°, Sleep und Helligkeit, Nachladen eines anderen Modells, Symbol-Überlagerung über der Animation. |
| `SequenceManager.h` | Touch-Steuerung der Wiedergabe: Wischen mit Trägheit, Zustände (Automatik, Ziehen, Ausklingen), automatischer Weiterlauf nach 5 Sekunden. |
| `ModelList.h` | Sucht die Modellordner unter `/models` (sortiert) und steuert den Modellwechsel (`ModelSwitch`: Auswahl per Tipp, Laden beim Verlassen des Menüs oder vor dem Sleep). |
| `JpegComment.h` | Liest aus dem Kopf eines JPEGs den Kommentar mit der Lage des Bildausschnitts (von `convert_frames.py` geschrieben). |

**Eingabe**

| Datei | Aufgabe |
|---|---|
| `TouchManager.h` | Liest den Touch-Controller CST820 per I²C. |
| `TouchLock.h` | Touch-Sperre (`BOOT` lang) mit Meldung jeder Änderung. |
| `ButtonManager.h` | Liest `BOOT` (GPIO0) und `PWR` (über den AXP2101): kurzer und langer Druck. |
| `OrientationManager.h` | Lagesensor QMI8658: erkennt, ob das Board aufrecht oder über Kopf gehalten wird. |

**Energie & Akku**

| Datei | Aufgabe |
|---|---|
| `IdleManager.h` | Erkennt Inaktivität: Abdunkeln, wieder Aufhellen, Sleep. |
| `BatteryManager.h` | Akku über den AXP2101: Ladestand, Spannung, Ladestatus, Ladestrom und Ladeziel, USB-Grenze, Ausschalten, Zeile für den Seriellen Monitor. |
| `DischargeLog.h` | Misst die Entladung ohne USB-Kabel und schätzt daraus den Stromverbrauch (z. B. im Sleep). |

**Oberfläche**

| Datei | Aufgabe |
|---|---|
| `SettingsMenu.h` | LVGL-Menü: Helligkeit, Batterieanzeige, Statusanzeige, Modell-Button und Ladebildschirm. Dreht das Menü ins Querformat und rechnet den Touch passend um. |
| `StatusIcon.h` | Kurze Statusanzeige (Symbole „Touch aktiv“ und „Touch gesperrt“): Zeitsteuerung und Erzeugen der Symbole. |

**Board (Hardware)**

| Datei | Aufgabe |
|---|---|
| `pin_config.h` | Pin-Belegungen für Display, Touch, SD und Buttons. |
| `SDManager.h` | Schaltet die Versorgung der SD-Karte ein (AXP2101-Spannungen, I/O-Expander) und bindet die SD-Karte ein (`SD_MMC`, 1-Bit). |

**Bibliotheken (`libraries/`)**

Sie werden in den Bibliotheken-Ordner der Arduino IDE kopiert (siehe Quick-Start-Guide).

| Ordner / Datei | Aufgabe |
|---|---|
| `GFX_Library_for_Arduino` | Ansteuerung des AMOLED-Displays (CO5300, QSPI) |
| `Lvgl` | Oberfläche des Einstellungsmenüs (Version 8.x) |
| `lv_conf.h` | Konfiguration von LVGL |
| `JPEGDEC` | Dekodieren der JPEG-Bilder |
| `bb_spi_lcd` | Zusatzbibliothek zu JPEGDEC (vom selben Autor) |
| `XPowersLib` | Power-Chip AXP2101: Akku, `PWR`-Button, Versorgung der SD-Karte |
| `Adafruit_XCA9554` | I/O-Expander des Boards |
| `Adafruit_BusIO` | Hilfsbibliothek für I²C, wird von `Adafruit_XCA9554` gebraucht |
| `Arduino_DriveBus` | Treiber aus den Waveshare-Beispielen |

**Werkzeuge**

| Datei | Aufgabe |
|---|---|
| `tools/convert_frames.py` | Wandelt Originalbilder in die passenden JPEGs um, dreht und beschneidet sie (Anleitung im Quick-Start-Guide). Läuft am PC, nicht auf dem ESP32. |
