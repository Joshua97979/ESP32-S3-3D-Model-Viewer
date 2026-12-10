# Arduino IDE Einstellungen: 3D-Modell-Viewer (Waveshare ESP32-S3 1.8" AMOLED)

Diese Datei beschreibt, wie die Arduino IDE eingerichtet sein muss, damit der Sketch `ESP32S3_3D_Modell_Viewer` kompiliert und auf dem Board läuft.

## 1. Hardware & SD-Karte
* **Board:** Waveshare ESP32-S3 1.8inch AMOLED Touch Display Development Board, 32-bit LX7 Dual-core Processor, 368×448 Pixels, Accelerometer And Gyroscope Sensor, ESP32 With Display (8 MB PSRAM, 16 MB Flash).
* **SD-Karte:** microSD-Karte, formatiert als **FAT32**.
* **Inhalt der Karte:** Im Ordner `models` liegt je Modell ein Unterordner (Name frei wählbar) mit den umgewandelten JPEG-Bildern `1.jpg`, `2.jpg`, ... **ohne führende Nullen** und lückenlos nummeriert. In den Modell-Unterordnern liegen nur die Bilder (ab `1.jpg`, höchstens 400 Bilder), keine anderen Dateien:
  ```
  models/
   ├── modell1/
   │    ├── 1.jpg
   │    ├── 2.jpg
   │    └── ... (bis zu 400 Bilder)
   └── weiteres_modell/
        └── ...
  ```

Die Bilder müssen mit `tools/convert_frames.py` erzeugt werden (368 × 448 Pixel, gedreht). PNGs oder andere Formate kann der Sketch nicht lesen.




## 2. Board-Verwaltung (Core)
* **Zusätzliche Boardverwalter-URL** (unter *Datei > Einstellungen* eintragen):
  `https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json`
* **Paket:** `esp32` von **Espressif Systems** (über den Boardverwalter der Arduino IDE installieren). Getestet mit Version **3.3.12**




## 3. IDE-Einstellungen unter *Werkzeuge*
Damit der Sketch fehlerfrei kompiliert und läuft, müssen folgende Parameter eingestellt werden:
* **Platine (Board):** ESP32S3 Dev Module
* **Flash Size:** 16MB (128Mb)
* **Flash Mode:** QIO 80MHz
* **PSRAM:** OPI PSRAM
* **Partition Scheme:** 16M Flash (3MB APP/9.9MB FATFS)
* **USB CDC On Boot:** Enabled (wichtig für die serielle USB-Konsole beim Start)


Diese Einstellungen sollten auf ihrem Standardwert bleiben:
* **CPU Frequency:** 240MHz (im Sleep schaltet der Sketch selbst auf 80 MHz zurück und danach wieder hoch)
* **USB Mode:** Hardware CDC and JTAG
* **Arduino Runs On / Events Run On:** Core 1

Optional können noch die folgenden Parameter eingestellt werden:
* **Upload Speed:** 921600
* **Core Debug Level:** None
* **JTAG Adapter:** Disabled




## 4. Bibliotheken
Bezug über den Library Manager der Arduino IDE (*Sketch > Bibliothek einbinden > Bibliotheken verwalten*) oder aus den Waveshare-Beispielen für dieses Board:
* **GFX Library for Arduino**
* **Wofür:** Ansteuerung des AMOLED-Displays (CO5300, QSPI)
* **Hinweis:** Version aus den Waveshare-Beispielen (laut Dokumentation 1.4.9)

* **lvgl**
* **Wofür:** Einstellungsmenü
* **Hinweis:** Version **8.x** (Waveshare-Beispiele: 8.4.0). **LVGL 9 funktioniert nicht**, der Compiler bricht mit einem Hinweis ab.

* **JPEGDEC** (Larry Bank)
* **Wofür:** Dekodieren der JPEG-Bilder
* **Hinweis:** getestet mit 1.8.5

* **XPowersLib** (lewisxhe)
* **Wofür:** Power-Chip AXP2101 (Akku, `PWR`-Button, Versorgung der SD-Karte)
 
* **Adafruit XCA9554**
* **Wofür:** I/O-Expander des Boards
* **Hinweis:** aus den Waveshare-Beispielen bzw. Library Manager

* **Arduino_DriveBus_Library**
* **Wofür:** Treiber aus den Waveshare-Beispielen
* **Hinweis:** wird in der `.ino` eingebunden

Bereits im ESP32 Core enthalten und nicht extra zu installieren: `Wire`, `SD_MMC`.




### LVGL-Konfiguration (`lv_conf.h`)
LVGL braucht eine Konfigurationsdatei `lv_conf.h`. Am einfachsten verwendet man die aus den Waveshare-Beispielen. Sie liegt bei den Arduino-Bibliotheken neben dem Ordner `lvgl` (also direkt im Ordner `libraries`).