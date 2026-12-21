#!/usr/bin/env python3
"""Erzeugt src/webpage.h aus web/index.html und web/font.woff2.

Aufruf (im Projektordner):   python3 tools/gen_webpage.py

  1. Kommentare entfernen: HTML <!-- ... -->, CSS /* ... */ (nur im <style>) und
     ganze JavaScript-Kommentarzeilen (// am Zeilenanfang). Code bleibt unverändert.
  2. Mit gzip (Stufe 9) komprimieren.
  3. Als Byte-Felder INDEX_HTML_GZ und FONT_WOFF2 (PROGMEM) in src/webpage.h schreiben.

Das Gerät schickt die Seite mit "Content-Encoding: gzip"; jeder Browser entpackt sie selbst.
Die Schrift (Raleway, SIL Open Font License, web/font-OFL.txt) wird unverändert ausgeliefert.
"""
import gzip
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'web', 'index.html')
FONT = os.path.join(ROOT, 'web', 'font.woff2')
DST = os.path.join(ROOT, 'src', 'webpage.h')


def minify(html):
    """Kommentare entfernen (keine Änderung an Code oder Texten)."""
    html = re.sub(r'<!--.*?-->\n?', '', html, flags=re.S)
    html = re.sub(r'<style>.*?</style>', lambda m: re.sub(r'/\*.*?\*/', '', m.group(0), flags=re.S), html, flags=re.S)

    def js(m):
        return '\n'.join(l for l in m.group(0).split('\n') if not l.lstrip().startswith('//'))
    return re.sub(r'<script>.*?</script>', js, html, flags=re.S)


def c_array(name, data):
    rows = [', '.join('0x%02x' % b for b in data[i:i + 20]) for i in range(0, len(data), 20)]
    return ('static const uint8_t %s[] PROGMEM = {\n%s\n};\nstatic const size_t %s_LEN = %d;\n'
            % (name, ',\n'.join(rows), name, len(data)))


def main():
    with open(SRC, encoding='utf-8') as f:
        html = minify(f.read())
    gz = gzip.compress(html.encode('utf-8'), 9, mtime=0)
    with open(FONT, 'rb') as f:
        font = f.read()
    out = ('// Weboberfläche des Geräts. Erzeugt von tools/gen_webpage.py aus web/index.html\n'
           '// und web/font.woff2 (Raleway, SIL Open Font License) - nicht von Hand ändern.\n'
           '#pragma once\n#include <Arduino.h>\n\n'
           + c_array('INDEX_HTML_GZ', gz) + '\n' + c_array('FONT_WOFF2', font))
    with open(DST, 'w', encoding='utf-8') as f:
        f.write(out)
    print('webpage.h: Seite %d -> %d Byte (gzip), Schrift %d Byte' % (len(html.encode()), len(gz), len(font)))


if __name__ == '__main__':
    main()
