#!/usr/bin/env python3
"""
Wandelt die Einzelbilder der Animation (zum Beispiel PNGs) in JPEGs um (1.jpg, 2.jpg, ...), passend
für den ESP32-S3-Sketch. Die Bilder werden dabei gedreht (Querformat -> Hochformat) und auf 368x448 gebracht.

Zusätzlich werden die Bilder auf den Bereich beschnitten, in dem überhaupt etwas zu sehen ist (der
Hintergrund muss schwarz sein). Dafür wird der kleinste Rahmen bestimmt, in den das Motiv in ALLEN Bildern
passt. Alle Bilder bekommen denselben Rahmen. Seine Lage steht als Kommentar in jedem JPEG
("3DV1 x=.. y=.. w=.. h=.. W=368 H=448"). Der Sketch liest ihn und setzt das Bild an die richtige Stelle
des Displays, der Rest bleibt schwarz. Das spart Dekodierzeit. Ohne diesen Kommentar zeigt der Sketch das
Bild wie bisher als Vollbild.

Aufruf:
    pip install pillow
    python convert_frames.py <Ordner_mit_Originalbildern> <Zielordner> [Qualität] [Drehung] [Optionen]

    Qualität: JPEG-Qualität, Standard 85
    Drehung:  Grad gegen den Uhrzeigersinn, Standard 90
              90  = 90° gegen den Uhrzeigersinn
              270 = 90° im Uhrzeigersinn (falls das Bild auf dem Display verkehrt herum steht)
              0   = nicht drehen

Optionen:
    --nur-analyse        Nichts schreiben, nur ausgeben, welcher Rahmen sich ergibt und wie viel Fläche
                         dadurch wegfällt. Der Zielordner wird dann nicht gebraucht.
    --nicht-beschneiden  Alle Bilder als Vollbild speichern (ohne Kommentar)
    --schwelle N         Ein Pixel zählt als Motiv, wenn sein hellster Farbwert größer als N ist
                         (Standard 8, Bereich 0 bis 255). Bei rein schwarzem Hintergrund passt der Standard.
    --rand N             Zusätzlicher Rand um das Motiv in Pixeln (Standard 8), damit weiche Kanten
                         und Glanzlichter nicht abgeschnitten werden

Beispiele:
    python convert_frames.py ./frames ./sd_inhalt
    python convert_frames.py ./frames ./sd_inhalt 85 270
    python convert_frames.py ./frames --nur-analyse

Tipp: Am besten rendert man direkt mit 448x368 (Querformat). Nach der Drehung sind es
exakt 368x448, und es wird nichts abgeschnitten.

Danach den Inhalt des Zielordners (1.jpg, 2.jpg, ...) in einen eigenen Unterordner von "models" auf der
SD-Karte kopieren, zum Beispiel nach models/polo. Jeder Unterordner ist ein 3D-Modell (der Name ist frei wählbar),
im Settings-Menü wechselt man zwischen ihnen. Der Ordner "models" steht als MODELS_FOLDER oben in der .ino.
Der Player liest nur diese JPEGs, die PNG-Originale braucht er nicht.
"""
import argparse
import io
import re
import struct
import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageOps

W, H = 368, 448          # Display im Hochformat
MCU = 16                 # Rahmen werden auf Vielfache von 16 Pixeln (JPEG-Block bei 4:2:0) gelegt
EXTENSIONS = {".png", ".jpg", ".jpeg", ".bmp", ".tif", ".tiff", ".webp"}
MIN_SAVING = 0.05        # Beschneiden lohnt sich erst ab 5 % weniger Fläche


def natural_key(path: Path):
    # "2.png" soll vor "10.png" kommen
    return [int(t) if t.isdigit() else t.lower() for t in re.split(r"(\d+)", path.name)]


def load_frame(path: Path, rotation: int) -> Image.Image:
    """Bild laden, drehen und auf 368x448 bringen (wie bisher)."""
    img = Image.open(path).convert("RGB")
    if rotation:
        # Vielfache von 90° sind verlustfrei (reine Pixel-Umsortierung)
        img = img.rotate(rotation, expand=True)
    # Auf 368x448 skalieren und bei abweichendem Seitenverhältnis mittig beschneiden
    return ImageOps.fit(img, (W, H), Image.LANCZOS)


def motive_mask(img: Image.Image, threshold: int) -> Image.Image:
    """Schwarzweiß-Maske: weiß, wo das Bild heller als die Schwelle ist (hellster Farbkanal)."""
    r, g, b = img.split()
    brightest = ImageChops.lighter(ImageChops.lighter(r, g), b)
    return brightest.point(lambda v: 255 if v > threshold else 0)


def align_box(bbox, margin: int):
    """bbox (x0, y0, x1, y1) mit Rand versehen und auf Vielfache von 16 legen, innerhalb des Bildes."""
    x0, y0, x1, y1 = bbox
    x0 = max(0, x0 - margin)
    y0 = max(0, y0 - margin)
    x1 = min(W, x1 + margin)
    y1 = min(H, y1 + margin)
    x0 = (x0 // MCU) * MCU
    y0 = (y0 // MCU) * MCU
    x1 = min(W, -(-x1 // MCU) * MCU)
    y1 = min(H, -(-y1 // MCU) * MCU)
    return x0, y0, x1, y1


def add_jpeg_comment(data: bytes, text: str) -> bytes:
    """Fügt einem JPEG ein Kommentar-Segment (COM) hinzu, hinter dem JFIF-Segment, falls vorhanden."""
    payload = text.encode("ascii")
    segment = b"\xFF\xFE" + struct.pack(">H", len(payload) + 2) + payload
    pos = 2                                            # hinter dem SOI-Marker
    if data[2:4] == b"\xFF\xE0":                       # JFIF (APP0) soll direkt nach SOI stehen bleiben
        pos = 4 + struct.unpack(">H", data[4:6])[0]
    return data[:pos] + segment + data[pos:]


def comment_text(box) -> str:
    x0, y0, x1, y1 = box
    return f"3DV1 x={x0} y={y0} w={x1 - x0} h={y1 - y0} W={W} H={H}"


def main():
    ap = argparse.ArgumentParser(description="Bilder für den ESP32-S3 3D-Modell-Viewer umwandeln und beschneiden.",
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("quelle", help="Ordner mit den Originalbildern")
    ap.add_argument("ziel", nargs="?", default=None, help="Zielordner für die JPEGs (bei --nur-analyse nicht nötig)")
    ap.add_argument("qualitaet", nargs="?", type=int, default=85, help="JPEG-Qualität (Standard 85)")
    ap.add_argument("drehung", nargs="?", type=int, default=90, choices=[0, 90, 180, 270],
                    help="Drehung in Grad gegen den Uhrzeigersinn (Standard 90)")
    ap.add_argument("--nur-analyse", action="store_true", help="nichts schreiben, nur den Rahmen und die Ersparnis ausgeben")
    ap.add_argument("--nicht-beschneiden", action="store_true", help="alle Bilder als Vollbild speichern")
    ap.add_argument("--schwelle", type=int, default=8, help="Helligkeit, ab der ein Pixel als Motiv zählt (Standard 8)")
    ap.add_argument("--rand", type=int, default=8, help="Rand um das Motiv in Pixeln (Standard 8)")
    if len(sys.argv) < 3:
        print(__doc__)
        sys.exit(1)
    args = ap.parse_args()
    if not args.nur_analyse and not args.ziel:
        ap.error("Bitte einen Zielordner angeben (oder --nur-analyse verwenden).")

    src = Path(args.quelle)
    files = sorted((p for p in src.iterdir() if p.suffix.lower() in EXTENSIONS), key=natural_key)
    if not files:
        print(f"Keine Bilder in {src} gefunden.")
        sys.exit(1)
    print(f"{len(files)} Bilder gefunden.")

    # ---- Durchgang 1: Rahmen um das Motiv in allen Bildern bestimmen ----
    union = Image.new("L", (W, H), 0)
    areas = []
    for i, f in enumerate(files, 1):
        img = load_frame(f, args.drehung)
        if i == 1:
            print(f"Erstes Bild nach der Drehung und Anpassung: {img.width}x{img.height} (Ziel: {W}x{H})")
        mask = motive_mask(img, args.schwelle)
        union = ImageChops.lighter(union, mask)
        bb = mask.getbbox()
        areas.append(0 if bb is None else (bb[2] - bb[0]) * (bb[3] - bb[1]))

    bbox = union.getbbox()
    box = None
    full = W * H
    if bbox is None:
        print("Achtung: In keinem Bild ist etwas heller als die Schwelle. Es wird nicht beschnitten.")
    else:
        box = align_box(bbox, args.rand)
        share = (box[2] - box[0]) * (box[3] - box[1]) / full
        print(f"\nRahmen um das Motiv in allen Bildern: x={box[0]}, y={box[1]}, "
              f"{box[2] - box[0]} x {box[3] - box[1]} Pixel = {share * 100:.0f} % der Fläche "
              f"({(1 - share) * 100:.0f} % weniger zu dekodieren)")
        print(f"Zum Vergleich einzelne Bilder: Das Motiv füllt {min(areas) / full * 100:.0f} % bis "
              f"{max(areas) / full * 100:.0f} % (Mittel {sum(areas) / len(areas) / full * 100:.0f} %)")
        if share > 1 - MIN_SAVING:
            print("Das Beschneiden würde weniger als 5 % bringen und wird deshalb nicht angewendet.")
            box = None
        elif share > 0.9:
            print("Hinweis: Das Motiv füllt fast das ganze Bild. Ist der Hintergrund wirklich schwarz? "
                  "Sonst eine höhere --schwelle probieren.")

    if args.nur_analyse:
        print("\nNur Analyse: Es wurde nichts geschrieben.")
        return

    # ---- Durchgang 2: Bilder beschneiden und speichern ----
    if args.nicht_beschneiden:
        box = None
    dst = Path(args.ziel)
    dst.mkdir(parents=True, exist_ok=True)
    comment = comment_text(box) if box else None
    total = 0
    outside_max = 0
    for i, f in enumerate(files, 1):
        img = load_frame(f, args.drehung)
        if box:
            rest = img.copy()
            rest.paste((0, 0, 0), box)                   # alles außerhalb des Rahmens prüfen: sollte schwarz sein
            outside_max = max(outside_max, max(hi for _, hi in rest.getextrema()))
            img = img.crop(box)
        buf = io.BytesIO()
        # Baseline-JPEG mit 4:2:0 (kein Progressive) -> schnellster Weg für JPEGDEC
        img.save(buf, "JPEG", quality=args.qualitaet, subsampling=2, progressive=False, optimize=False)
        data = add_jpeg_comment(buf.getvalue(), comment) if comment else buf.getvalue()
        out = dst / f"{i}.jpg"
        out.write_bytes(data)
        total += len(data)
        print(f"{f.name} -> {out.name} ({len(data) / 1024:.1f} KB)")

    print(f"\nFertig: {len(files)} Dateien, zusammen {total / 1024 / 1024:.2f} MB "
          f"(Ø {total / max(len(files), 1) / 1024:.1f} KB pro Frame)")
    if comment:
        print(f"Beschnitten auf den Rahmen: {comment}")
        if outside_max > 0:
            print(f"Hinweis: Außerhalb des Rahmens gab es Pixel bis zur Helligkeit {outside_max} "
                  f"(unter der Schwelle {args.schwelle}). Sie fallen weg und werden schwarz.")
    else:
        print("Nicht beschnitten (Vollbild, ohne Kommentar).")
    print("Der PSRAM hat 8 MB - bleib am besten unter ca. 6 MB Gesamtgröße.")


if __name__ == "__main__":
    main()
