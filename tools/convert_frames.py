#!/usr/bin/env python3
"""
Wandelt die Einzelbilder der Animation (zum Beispiel PNGs) in 368x448-JPEGs um (1.jpg, 2.jpg, ...),
passend für den ESP32-S3-Sketch. Die Bilder werden dabei gedreht (Querformat -> Hochformat).

Aufruf:
    pip install pillow
    python convert_frames.py <Ordner_mit_Originalbildern> <Zielordner> [Qualität] [Drehung]

    Qualität: JPEG-Qualität, Standard 85
    Drehung:  Grad gegen den Uhrzeigersinn, Standard 90
              90  = 90° gegen den Uhrzeigersinn
              270 = 90° im Uhrzeigersinn (falls das Bild auf dem Display verkehrt herum steht)
              0   = nicht drehen

Beispiele:
    python convert_frames.py ./frames ./sd_inhalt
    python convert_frames.py ./frames ./sd_inhalt 85 270

Tipp: Am besten rendert man direkt mit 448x368 (Querformat). Nach der Drehung sind es
exakt 368x448, und es wird nichts abgeschnitten.

Danach den Inhalt des Zielordners (1.jpg, 2.jpg, ...) in einen eigenen Unterordner von "models" auf der
SD-Karte kopieren, zum Beispiel nach models/polo. Jeder Unterordner ist ein 3D-Modell (der Name ist frei wählbar),
im Settings-Menü wechselt man zwischen ihnen. Der Ordner "models" steht als MODELS_FOLDER oben in der .ino.
Der Player liest nur diese JPEGs, die PNG-Originale braucht er nicht.
"""
import re
import sys
from pathlib import Path

from PIL import Image, ImageOps

W, H = 368, 448          # Display im Hochformat
EXPECTED = 72
EXTENSIONS = {".png", ".jpg", ".jpeg", ".bmp", ".tif", ".tiff", ".webp"}


def natural_key(path: Path):
    # "2.png" soll vor "10.png" kommen
    return [int(t) if t.isdigit() else t.lower() for t in re.split(r"(\d+)", path.name)]


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        sys.exit(1)

    src = Path(sys.argv[1])
    dst = Path(sys.argv[2])
    quality = int(sys.argv[3]) if len(sys.argv) > 3 else 85
    rotation = int(sys.argv[4]) if len(sys.argv) > 4 else 90
    if rotation not in (0, 90, 180, 270):
        print("Drehung muss 0, 90, 180 oder 270 sein.")
        sys.exit(1)
    dst.mkdir(parents=True, exist_ok=True)

    files = sorted((p for p in src.iterdir() if p.suffix.lower() in EXTENSIONS), key=natural_key)
    if len(files) != EXPECTED:
        print(f"Achtung: {len(files)} Bilder gefunden, erwartet waren {EXPECTED}.")

    total = 0
    for i, f in enumerate(files, 1):
        img = Image.open(f).convert("RGB")
        if rotation:
            # Vielfache von 90° sind verlustfrei (reine Pixel-Umsortierung)
            img = img.rotate(rotation, expand=True)
        if i == 1:
            print(f"Erstes Bild nach der Drehung: {img.width}x{img.height} (Ziel: {W}x{H})")
        # Auf 368x448 skalieren und bei abweichendem Seitenverhältnis mittig beschneiden
        img = ImageOps.fit(img, (W, H), Image.LANCZOS)
        out = dst / f"{i}.jpg"
        # Baseline-JPEG mit 4:2:0 (kein Progressive) -> schnellster Weg für JPEGDEC
        img.save(out, "JPEG", quality=quality, subsampling=2, progressive=False, optimize=False)
        size = out.stat().st_size
        total += size
        print(f"{f.name} -> {out.name} ({size / 1024:.1f} KB)")

    print(f"\nFertig: {len(files)} Dateien, zusammen {total / 1024 / 1024:.2f} MB "
          f"(Ø {total / max(len(files), 1) / 1024:.1f} KB pro Frame)")
    print("Der PSRAM hat 8 MB - bleib am besten unter ca. 6 MB Gesamtgröße.")


if __name__ == "__main__":
    main()
