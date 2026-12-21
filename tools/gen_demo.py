#!/usr/bin/env python3
"""Erzeugt die Demo der Weboberfläche: docs/demo/index.html (+ font.woff2)
(veröffentlicht über GitHub Pages: https://h0lzh0lz.github.io/esp32-air-traffic-monitor/demo/)

Die Demo ist genau die Seite, die das Gerät ausliefert (web/index.html, ohne Kommentare wie in
src/webpage.h), ergänzt um eine Demo-Schicht, die die Schnittstellen des Geräts im Browser simuliert:
  web/demo/mock-api.js  /api/config, /api/status, /api/log, /api/screen, /api/restart
  web/demo/demo-ui.js   Demo-Hinweis: Setup-WLAN simulieren, Demo zurücksetzen
Standardwerte liest das Skript aus src/settings.h und src/config.h, so passt die Demo zur Firmware.
Das Displaybild kommt aus den Bildschirmfotos der Projektseite (docs/img/radar-*.png).

Aufruf:  python3 tools/gen_demo.py      (nach Änderungen an web/index.html auch tools/gen_webpage.py)
"""
import json
import os
import re
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import gen_webpage  # noqa: E402

DEMO = os.path.join(ROOT, 'web', 'demo')
OUT = os.path.join(ROOT, 'docs', 'demo')


def read(*p):
    with open(os.path.join(ROOT, *p), encoding='utf-8') as f:
        return f.read()


def const(src, name):
    m = re.search(r'\b%s\s*=\s*([-\d.]+)' % name, src)
    if not m:
        sys.exit('gen_demo: %s nicht gefunden' % name)
    return float(m.group(1))


def defaults():
    c, s = read('src', 'config.h'), read('src', 'settings.h')
    field = lambda n: re.search(r'\b%s\s*=\s*([^;]+);' % n, s).group(1).strip()
    theme = {'Theme::Dark': 0, 'Theme::Light': 1, 'Theme::Auto': 2}[field('theme')]
    return {
        'lang': 'en' if field('lang') == 'Lang::En' else 'de',
        'lat': const(c, 'kDefaultLat'), 'lon': const(c, 'kDefaultLon'),
        'units': 1 if field('units') == 'Units::Aviation' else 0, 'theme': theme,
        'motion': 1 if field('motion') == 'Motion::Smooth' else 0,
        'flip': field('flip') == 'true', 'cycle': field('auto_cycle') == 'true', 'lanweb': field('lan_portal') == 'true',
        'bright': int(field('brightness')), 'floor': int(field('alt_floor_ft')), 'fr24pos': field('fr24_positions') == 'true',
        'poll': int(const(c, 'kFr24DefaultPollS')), 'limal': int(const(c, 'kAirLabsDefaultLimit')),
        'limfa': int(const(c, 'kFlightAwareDefaultLimit')), 'limfr': int(const(c, 'kFr24RouteDefaultLimit')),
        'keys': {k: False for k in ('fr24', 'apl', 'oskyid', 'oskysec', 'al', 'fa')}, 'ap': False,
    }


BANNER = '''<div class="card demo" id="demo"><p><b data-i="d_t">Demo – kein Gerät verbunden, alles wird simuliert.</b>
<span data-i="d_x">Das ist die echte Einstellungsseite des Geräts. Gespeichert wird nur hier im Browser; von Zugangsdaten nur, ob etwas eingetragen ist.</span></p>
<div class="btns"><button type="button" class="sec" id="demoAp"></button><button type="button" class="sec" id="demoReset" data-i="d_r">Demo zurücksetzen</button></div></div>'''
DEMO_EN = {'d_t': 'Demo – no device connected, everything is simulated.',
           'd_x': 'This is the real settings page of the device. Settings are only stored here in the browser; for access data only whether something was entered.',
           'd_r': 'Reset demo'}
CSS = ('.demo{margin-top:12px;border-style:dashed;padding:2px 16px 14px}.demo p{margin:12px 0 0;font-size:15px}'
       '.demo .btns button{margin-top:12px}</style>')


def main():
    page = gen_webpage.minify(read('web', 'index.html'))
    def once(a, b):
        global_page = page
        if global_page.count(a) != 1:
            sys.exit('gen_demo: Ankerstelle nicht eindeutig: ' + a)
        return global_page.replace(a, b)
    # Platzhalter <!--DEMO--> ist mit den Kommentaren entfernt: Hinweis nach der Bildunterschrift
    page = once('<small id="lcdcap" data-i="lcdcap">Live-Bild des Displays</small>',
                '<small id="lcdcap" data-i="lcdcap">Live-Bild des Displays</small>\n' + BANNER)
    page = once('</style>', CSS)
    page = once('<title>Air Traffic Monitor</title>', '<title>Air Traffic Monitor – Demo</title>')
    page = once('<span class="tag" id="mode"></span>', '<span class="tag" id="mode"></span><span class="tag">Demo</span>')
    mock = ('<script>window.DEMO_DEF=' + json.dumps(defaults(), separators=(',', ':')) + ';\n'
            + read('web', 'demo', 'mock-api.js') + '</script>\n<script>')
    page = once('<script>\n', mock + '\n')
    page = once('const $=id=>', 'Object.assign(EN,' + json.dumps(DEMO_EN, ensure_ascii=False) + ');\nconst $=id=>')
    page = once('</script></body>', '</script>\n<script>' + read('web', 'demo', 'demo-ui.js') + '</script></body>')
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, 'index.html'), 'w', encoding='utf-8') as f:
        f.write(page)
    shutil.copyfile(os.path.join(ROOT, 'web', 'font.woff2'), os.path.join(OUT, 'font.woff2'))
    print('docs/demo/index.html: %d Byte' % len(page.encode()))


if __name__ == '__main__':
    main()
