# Quick-Start-Guide: 3D-Modell-Viewer auf dem eigenen ESP32 einrichten

Diese Anleitung bringt das Projekt (Beschreibung und Bedienung stehen in der [README](README.md)) in wenigen Schritten auf einem Waveshare ESP32-S3 1.8" AMOLED zum Laufen.

## Das brauchst du

* **Board:** Waveshare ESP32-S3 1.8inch AMOLED Touch Display Development Board (8 MB PSRAM, 16 MB Flash)
* **microSD-Karte**, formatiert als **FAT32**
* **PC** mit Arduino IDE und Python 3 (Python nur für die Bildumwandlung)
* **Dieses Repository** (heruntergeladen oder geklont). Es enthält auch alle benötigten Bibliotheken.
* **Gerenderte Einzelbilder** des 3D-Modells (z. B. PNGs aus Blender) mit **schwarzem Hintergrund**

## 1. Arduino IDE einrichten

### Board-Core

* **Zusätzliche Boardverwalter-URL** (unter *Datei > Einstellungen* eintragen):
  `https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json`
* **Paket:** `esp32` von **Espressif Systems** (über den Boardverwalter installieren). Getestet mit Version **3.3.12**.

### Einstellungen unter *Werkzeuge*

* **Platine (Board):** ESP32S3 Dev Module
* **Flash Size:** 16MB (128Mb)
* **Flash Mode:** QIO 80MHz
* **PSRAM:** OPI PSRAM (Pflicht, die Bilder liegen im PSRAM)
* **Partition Scheme:** 16M Flash (3MB APP/9.9MB FATFS)
* **USB CDC On Boot:** Enabled (für den Seriellen Monitor)

Auf dem Standardwert lassen: **CPU Frequency** 240MHz, **USB Mode** Hardware CDC and JTAG, **Arduino Runs On / Events Run On** Core 1.
Optional: **Upload Speed** 921600, **Core Debug Level** None, **JTAG Adapter** Disabled.

### Bibliotheken

Alle benötigten Bibliotheken liegen in diesem Repository im Ordner `libraries`, zusammen mit der Konfigurationsdatei `lv_conf.h`. Kopiere **alle Ordner und die Datei `lv_conf.h`** aus `libraries` in den Bibliotheken-Ordner der Arduino IDE und starte die IDE danach neu:

* Standardort: `Documents/Arduino/libraries` (Windows: `C:\Users\<Name>\Documents\Arduino\libraries`). Den Sketchbook-Ort zeigt die IDE unter *Datei > Einstellungen*.
* Die Datei `lv_conf.h` muss direkt im Ordner `libraries` liegen, neben den Bibliotheks-Ordnern (nicht in einem Unterordner).

Das sind die mitgelieferten Bibliotheken:

* **GFX_Library_for_Arduino** – Ansteuerung des AMOLED-Displays (CO5300, QSPI).
* **Lvgl** – Einstellungsmenü. Es muss Version **8.x** sein, **LVGL 9 funktioniert nicht**.
* **JPEGDEC** – Dekodieren der JPEG-Bilder.
* **bb_spi_lcd** – Zusatzbibliothek zu JPEGDEC (vom selben Autor).
* **XPowersLib** – Power-Chip AXP2101 (Akku, `PWR`-Button, Versorgung der SD-Karte).
* **Adafruit_XCA9554** – I/O-Expander des Boards.
* **Adafruit_BusIO** – Hilfsbibliothek für I²C, wird von Adafruit_XCA9554 gebraucht.
* **Arduino_DriveBus** – Treiber aus den Waveshare-Beispielen.

`Wire` und `SD_MMC` sind schon im ESP32 Core enthalten. Die mitgelieferten Versionen sind die getesteten. Hast du eine dieser Bibliotheken oder eine eigene `lv_conf.h` schon installiert, sichere sie vorher oder entferne sie, damit nichts doppelt vorhanden ist.

## 2. Bilder umwandeln

Das Skript `tools/convert_frames.py` (im Repository) wandelt die Originalbilder in passende JPEGs um: Es dreht sie ins Hochformat des Displays (368 × 448 Pixel) und schneidet sie auf den Bereich zu, in dem das Motiv zu sehen ist. Das spart Dekodierzeit. Die Lage des Ausschnitts steht als Kommentar im JPEG.

```
pip install pillow
python tools/convert_frames.py <Ordner_mit_Originalbildern> <Zielordner> [Qualität] [Drehung] [Optionen]
```

* **Qualität:** JPEG-Qualität, Standard 85. Niedrigere Werte (z. B. 60) sparen Speicher und Dekodierzeit.
* **Drehung:** Grad gegen den Uhrzeigersinn, Standard 90. Steht das Bild auf dem Display verkehrt herum, 270 verwenden.
* **`--nur-analyse`:** Schreibt nichts, zeigt nur den Ausschnitt und wie viel Fläche dadurch wegfällt. Der Zielordner wird dafür nicht gebraucht.
* **`--nicht-beschneiden`:** Alle Bilder als Vollbild speichern.
* **`--schwelle N`:** Ab dieser Helligkeit (0 bis 255, Standard 8) zählt ein Pixel als Motiv. Bei reinem Schwarz als Hintergrund passt der Standard.
* **`--rand N`:** Zusätzlicher Rand um das Motiv in Pixeln (Standard 8).

Tipps:

* Zuerst mit `--nur-analyse` prüfen. Füllt das Motiv fast das ganze Bild (über 95 %), wird nicht beschnitten.
* Das Skript meldet am Ende „Außerhalb des Rahmens gab es Pixel bis zur Helligkeit …“. Ist die Zahl hoch, wurde Sichtbares abgeschnitten: Schwelle senken oder `--rand` erhöhen.
* Alle Bilder eines Modells in einem Durchgang umwandeln und nicht mit Bildern anderer Durchgänge mischen.
* Am besten gleich mit 448 × 368 (Querformat) rendern.
* Die Gesamtgröße sollte unter ca. 6 MB bleiben (das Skript zeigt sie an), denn alle Bilder eines Modells müssen in den PSRAM passen.

## 3. SD-Karte vorbereiten

Kopiere die umgewandelten JPEGs in einen Unterordner von `models`:

```
models/
 ├── modell1/
 │    ├── 1.jpg
 │    ├── 2.jpg
 │    └── ... (bis zu 400 Bilder)
 └── weiteres_modell/
      └── ...
```

* Der Ordner `models` muss existieren, je Modell gibt es einen Unterordner (Name frei wählbar). Darin liegen nur die Bilder, keine anderen Dateien.
* Die Dateien heißen `1.jpg`, `2.jpg`, ... **ohne führende Nullen** und sind lückenlos ab 1 nummeriert (höchstens 400).
* PNGs oder andere Formate kann der Sketch nicht lesen.

## 4. Hochladen und prüfen

1. In der Arduino IDE `ESP32S3_3D_Modell_Viewer/ESP32S3_3D_Modell_Viewer.ino` öffnen. Der Sketch-Ordner muss genauso heißen wie die `.ino`.
2. Die Einstellungen aus Abschnitt 1 prüfen, das Board per USB anschließen, Port wählen, hochladen.
3. Die SD-Karte einstecken und den Seriellen Monitor öffnen (Baudrate egal). Beim Start erscheinen Zeilen wie „… Modell(e) in /models: …“, „Lade Frames aus /models/… in den PSRAM …“ und die Anzahl der geladenen Bilder. Bei Problemen nennen Fehler- und Hinweiszeilen die Ursache (zum Beispiel ein fehlender Ordner oder PNGs statt JPEGs).
4. Danach startet die Animation. Die Bedienung steht in der [README](README.md).
