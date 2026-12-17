#pragma once

// =====================================================================
//  JpegComment.h
//  Liest aus dem Kopf einer JPEG-Datei (im Speicher) den Kommentar, in dem convert_frames.py die Lage
//  des Bildausschnitts ablegt, zum Beispiel:
//      "3DV1 x=64 y=0 w=304 h=384 W=368 H=448"
//  x, y, w, h = Lage und Größe des gespeicherten Ausschnitts auf dem Display, W, H = Größe des ganzen Displays.
//  Fehlt der Kommentar oder passt er nicht, gilt das Bild als Vollbild (wie bisher).
//
//  Die Funktionen brauchen weder Arduino noch Bibliotheken und sind einzeln testbar.
// =====================================================================

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

struct CropInfo {
  int x = 0, y = 0, w = 0, h = 0;      // Ausschnitt auf dem Display
  int fullW = 0, fullH = 0;            // Größe des ganzen Displays, für das das Bild gemacht wurde
};

// Sucht das erste Kommentar-Segment (COM, Marker FF FE) im Kopf der JPEG-Datei und kopiert den Text nach
// out (mit Endnull, bei Bedarf gekürzt). Rückgabe false = keine Datei im JPEG-Format oder kein Kommentar.
static inline bool jpegFindComment(const uint8_t *d, size_t n, char *out, size_t outLen) {
  if (!out || outLen == 0) return false;
  out[0] = '\0';
  if (!d || n < 4 || d[0] != 0xFF || d[1] != 0xD8) return false;               // beginnt nicht mit SOI
  size_t i = 2;
  while (i + 2 <= n) {
    if (d[i] != 0xFF) return false;                                      // kein Marker: Datei ist kaputt
    const uint8_t m = d[i + 1];
    if (m == 0xFF) { i++; continue; }                                    // Füllbyte
    if (m == 0x01 || (m >= 0xD0 && m <= 0xD8)) { i += 2; continue; }     // Marker ohne Länge
    if (m == 0xDA || m == 0xD9) return false;                            // Bilddaten oder Ende: kein Kommentar mehr
    if (i + 4 > n) return false;
    const size_t len = ((size_t)d[i + 2] << 8) | d[i + 3];               // Länge inklusive der beiden Längenbytes
    if (len < 2 || i + 2 + len > n) return false;
    if (m == 0xFE) {                                                     // COM
      size_t t = len - 2;
      if (t > outLen - 1) t = outLen - 1;
      memcpy(out, d + i + 4, t);
      out[t] = '\0';
      return true;
    }
    i += 2 + len;
  }
  return false;
}

// Liest "3DV1 x=.. y=.. w=.. h=.. W=.. H=.." aus dem Kommentar. Rückgabe false = passt nicht.
static inline bool parseCropComment(const char *text, CropInfo &ci) {
  if (!text) return false;
  CropInfo t;
  const int n = sscanf(text, "3DV1 x=%d y=%d w=%d h=%d W=%d H=%d", &t.x, &t.y, &t.w, &t.h, &t.fullW, &t.fullH);
  if (n != 6) return false;
  ci = t;
  return true;
}

// Liegt der Ausschnitt vollständig im Display der Größe dispW x dispH, und gehört der Kommentar zu diesem Display?
static inline bool cropIsValid(const CropInfo &c, int dispW, int dispH) {
  if (c.fullW != dispW || c.fullH != dispH) return false;                // für ein anderes Display gemacht
  if (c.w <= 0 || c.h <= 0 || c.x < 0 || c.y < 0) return false;
  if (c.x + c.w > dispW || c.y + c.h > dispH) return false;
  return true;
}

// Alles in einem: Ausschnitt aus den Rohdaten einer JPEG-Datei bestimmen. Rückgabe true = gültiger Ausschnitt gefunden.
static inline bool jpegCropFromData(const uint8_t *d, size_t n, int dispW, int dispH, CropInfo &out) {
  char text[96];
  CropInfo c;
  if (!jpegFindComment(d, n, text, sizeof(text))) return false;
  if (!parseCropComment(text, c)) return false;
  if (!cropIsValid(c, dispW, dispH)) return false;
  out = c;
  return true;
}
