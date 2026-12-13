# UI-Vorschau am PC

Rendert `src/ui.cpp` (also genau den Zeichencode der Firmware) mit Beispieldaten in
PNG-Bilder. So lässt sich das Layout anpassen, ohne jedes Mal zu flashen.

Voraussetzungen: `g++`, `python3` mit Pillow (`pip install pillow`) und eine Kopie
von Arduino_GFX 1.4.x:

```bash
git clone --depth 1 -b v1.4.9 https://github.com/moononournation/Arduino_GFX /tmp/Arduino_GFX
GFX_DIR=/tmp/Arduino_GFX tools/preview/build.sh
```

Die Bilder landen in `tools/preview/out/` (Originalgröße und dreifach vergrößert).
Beispieldaten und Szenarien stehen in `preview.cpp`; `stub/` enthält das Nötigste
der Arduino-API, damit die Bibliothek auf dem PC kompiliert.

Zeichenzeit messen (80 Flugzeuge mit Spuren, Zeit pro Bild am PC):

```bash
tools/preview/out/preview tools/preview/out --bench
```

Auf dem Gerät meldet die serielle Konsole alle 10 s die echte Zeit für Zeichnen und Übertragen.
