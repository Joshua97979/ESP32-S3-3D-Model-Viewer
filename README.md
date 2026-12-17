# ESP32-S3 3D-Modell-Viewer

Ein interaktiver 3D-Modell-Viewer auf Basis des **Waveshare ESP32-S3 1.8" AMOLED** Boards. Gerenderte Bildsequenzen (z. B. aus Blender) werden von einer microSD-Karte geladen, im PSRAM gepuffert und als flüssige Animation mit Touch-Trägheit, automatischer Rotation, Ausrichtungserkennung, Energiemanagement und LVGL-Einstellungsmenü dargestellt.

> **Hinweis:** Die Idee zu diesem Projekt stammt von einem Produkt namens [RepliKey](https://replikey.com), welches in Deutschland aber leider nicht verkauft wird. Der Code für dieses Projekt wurde fast vollständig von Claude (Anthropic) programmiert.


## Funktionen

* **Flüssige Sequenz-Wiedergabe:** Lädt JPEG-Frames von der SD-Karte in den PSRAM und spielt sie als Endlosschleife ab (Ziel: 24 Bilder pro Sekunde). Pro Modell sind bis zu 400 Bilder möglich, z. B. 360 Bilder für eine Drehung mit 1° pro Frame. Das Dekodieren und das Senden an das Display laufen auf getrennten Prozessorkernen. Sind die Bilder auf den Bereich mit dem Motiv beschnitten (siehe „Bilder vorbereiten“), dekodiert der Player nur diesen Ausschnitt, das spart Dekodierzeit.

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

## Voraussetzungen & Umgebung

* **Hardware:** Waveshare ESP32-S3 1.8" AMOLED (Display CO5300, 368 × 448 Pixel; Touch CST820; Power-Chip AXP2101; Lagesensor QMI8658; 8 MB PSRAM), microSD-Karte, optional ein Akku für den Mobilbetrieb.

* **Arduino IDE, Board-Core & Bibliotheken:** Die Boardverwalter-URL, alle *Werkzeuge*-Einstellungen, benötigten Bibliotheken (inkl. LVGL 8.x und `lv_conf.h`) sind in [`Arduino_IDE_Einstellungen_quick_start_guide.md`] beschrieben.

## Erste Schritte

1. Repository herunterladen.

2. In der Arduino IDE die Datei `ESP32S3_3D_Modell_Viewer/ESP32S3_3D_Modell_Viewer.ino` öffnen. Der Sketch-Ordner heißt genauso wie die `.ino`-Datei, so verlangt es die Arduino IDE.

3. Board-Core, IDE-Parameter und Bibliotheken nach [`Arduino_IDE_Einstellungen_quick_start_guide.md`] einrichten und installieren.

4. Die SD-Karte vorbereiten (siehe unten: Bilder umwandeln und in `models/<Name>` kopieren).

5. Den Sketch hochladen und den Seriellen Monitor öffnen, dort erscheinen die Meldungen beim Start.

## SD-Karten-Struktur

Grundlagen zur Formatierung (FAT32) und zur Ordner-/Dateistruktur (`models/<Modell>/1.jpg` ... ohne führende Nullen) stehen in [`Arduino_IDE_Einstellungen_quick_start_guide.md`]. Zusätzlich gilt für den Betrieb:

* Alle Bilder eines Modells müssen zusammen in den PSRAM passen (etwa 7 MB stehen dafür zur Verfügung).

* Alle Bilder eines Modells müssen denselben Ausschnitt haben. Der Sketch liest ihn aus dem Kommentar des ersten Bildes. Der Konverter sorgt dafür, mischt man aber Bilder aus verschiedenen Konvertierungen in einem Ordner, erscheinen sie verschoben.

* Beim Start wird der erste unter `models` gefundene Ordner (alphabetisch, ohne Unterscheidung von Groß- und Kleinschreibung) ausgewählt. Dateien und Ordner, deren Name mit einem Punkt beginnt, werden ignoriert. Es werden höchstens 16 Modelle mit Namen unter 32 Zeichen berücksichtigt.

* Die SD-Karte läuft im 1-Bit-Modus, weil auf dem Board nur eine Datenleitung (D0) verdrahtet ist. Deshalb werden alle Bilder einmal beim Start (und beim Modellwechsel) in den PSRAM geladen.

## Bilder vorbereiten

Das Skript `convert_frames.py` wandelt die Originalbilder (z. B. PNGs aus Blender im Querformat) in 368 × 448 große JPEGs um und dreht sie dabei ins Hochformat des Displays. Außerdem **beschneidet** es die Bilder auf den Bereich, in dem überhaupt etwas zu sehen ist: Es sucht den kleinsten Rahmen, in den das Motiv in allen Bildern passt, und schneidet alle Bilder darauf zu. Die Lage des Rahmens steht als Kommentar in jedem JPEG (`3DV1 x=… y=… w=… h=… W=368 H=448`). Der Sketch liest ihn und setzt das Bild an die richtige Stelle, der Rest des Displays bleibt schwarz. Das spart Dekodierzeit und Speicher. Voraussetzung ist ein **schwarzer Hintergrund**. Ohne den Kommentar zeigt der Sketch ein Bild wie bisher als Vollbild, ältere JPEGs funktionieren also weiter.

```
pip install pillow
python tools/convert_frames.py <Ordner_mit_Originalbildern> <Zielordner> [Qualität] [Drehung] [Optionen]
```

* **Qualität:** JPEG-Qualität, Standard 85. Niedrigere Werte sparen Speicher und Dekodierzeit.

* **Drehung:** Grad gegen den Uhrzeigersinn, Standard 90. Steht das Bild auf dem Display verkehrt herum, 270 verwenden. Mit 0 wird nicht gedreht.

* **`--nur-analyse`:** Schreibt nichts, zeigt nur den Rahmen und wie viel Fläche dadurch wegfällt. Der Zielordner wird dafür nicht gebraucht, z. B. `python tools/convert_frames.py ./frames --nur-analyse`.

* **`--nicht-beschneiden`:** Speichert alle Bilder als Vollbild (ohne Kommentar).

* **`--schwelle N`:** Ab dieser Helligkeit (0 bis 255, Standard 8) zählt ein Pixel als Motiv. Bei reinem Schwarz als Hintergrund passt der Standard, bei einem dunklen, aber nicht schwarzen Hintergrund eine höhere Schwelle wählen.

* **`--rand N`:** Zusätzlicher Rand um das Motiv in Pixeln (Standard 8), damit weiche Kanten nicht abgeschnitten werden.

Bringt das Beschneiden weniger als 5 % Fläche, speichert das Skript Vollbilder.

Danach den Inhalt des Zielordners in einen Unterordner von `models` auf der SD-Karte kopieren, z. B. nach `models/modell1`.

## Projektstruktur

Das Repository enthält den Sketch-Ordner (er muss genauso heißen wie die `.ino`-Datei) und daneben die README, den Quick-Start-Guide und den Konverter:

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

**Werkzeuge**

| Datei | Aufgabe |
|---|---|
| `tools/convert_frames.py` | Wandelt Originalbilder in die passenden JPEGs um, dreht und beschneidet sie (siehe „Bilder vorbereiten“). Läuft am PC, nicht auf dem ESP32. |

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

* **Laden:** Am USB-Port eines Computers reicht der Strom oft nicht für Board und Laden gleichzeitig, besonders bei laufender Animation. Besser mit einem Netzteil laden oder das Board dazu in den Sleep schicken.

* **Light Sleep:** Wird nur ohne angestecktes USB-Kabel verwendet, weil er die USB-Verbindung trennt. Mit Kabel bleibt die serielle Verbindung (und damit der Serielle Monitor) auch im Sleep bestehen.

* **Modellwechsel:** Das Laden eines Modells mit 360 Bildern dauert einige Sekunden. Ein weißer Ladebalken zeigt den Fortschritt.