#!/usr/bin/env python3
"""Erzeugt die Demo der Weboberfläche: docs/demo/index.html (+ font.woff2)
(veröffentlicht über GitHub Pages: https://h0lzh0lz.github.io/esp32-air-traffic-monitor/demo/)

Die Demo ist genau die Seite, die das Gerät ausliefert (web/index.html, ohne Kommentare wie in
src/webpage.h), ergänzt um eine Demo-Schicht:
  web/demo/mock-api.js   simuliert /api/config, /api/status, /api/log, /api/restart
  web/demo/radar-sim.js  zeichnet das Display (Simulation oder „Live“ mit echten Flugzeugen)
  web/demo/demo-ui.js    BOOT, KEY, Live, Mein Standort, Setup-WLAN simulieren, Demo zurücksetzen
Standardwerte liest das Skript aus src/settings.h und src/config.h, so passt die Demo zur Firmware.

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

    def field(n):
        m = re.search(r'\b%s\s*=\s*([^;]+);' % n, s)
        if not m:
            sys.exit('gen_demo: Feld %s nicht in settings.h' % n)
        return m.group(1).strip()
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
        'keys': {k: False for k in ('fr24', 'apl', 'oskyid', 'oskysec', 'al', 'fa', 'appw')}, 'ap': False,
        'nets': ['FRITZ!Box Demo'],
    }


BUTTONS = '''<div class="dbtn">
<button type="button" class="sec" id="dBoot">BOOT <small data-i="d_boot">Flugzeug</small></button>
<button type="button" class="sec" id="dKey">KEY <small data-i="d_key">Reichweite</small></button>
<button type="button" class="sec" id="dLive" aria-pressed="false">Live</button>
<button type="button" class="sec" id="dLoc" data-i="d_loc">Mein Standort</button>
</div>
<p class="livemsg" id="dLiveMsg" aria-live="polite" hidden></p>'''
BANNER = '''<div class="card demo" id="demo"><p><b data-i="d_t">Demo – kein Gerät verbunden.</b>
<span data-i="d_x">Das ist die echte Einstellungsseite des Geräts; das Display oben ist simuliert und folgt den Einstellungen. „Live“ zeigt echte Flugzeuge um den Standort aus „Standort“. Tasten wie am Gerät: BOOT kurz = nächstes Flugzeug, 1 s = Auto-Modus; KEY kurz = Reichweite, 3 s = hell/dunkel. Ein Klick aufs Display wählt ein Flugzeug.</span></p>
<p class="dsm" data-i="d_k">Gespeichert wird nur in diesem Browser. Schlüssel für airplanes.live, AirLabs und Flightradar24 nutzt die Demo wirklich und schickt sie nur an den jeweiligen Dienst; AirLabs und Flightradar24 nur für die Route eines Flugzeugs, das du selbst auswählst. FlightAware und OpenSky-Konto gehen aus dem Browser nicht, am Gerät schon.</p>
<div class="btns"><button type="button" class="sec" id="demoAp"></button><button type="button" class="sec" id="demoReset" data-i="d_r">Demo zurücksetzen</button></div></div>'''
DEMO_EN = {
    'd_boot': 'aircraft', 'd_key': 'range', 'd_loc': 'My location', 'lcdcap': 'Simulated display, like on the device',
    'd_t': 'Demo – no device connected.',
    'd_x': 'This is the real settings page of the device; the display above is simulated and follows the settings. “Live” shows real aircraft around the location under “Location”. Buttons as on the device: BOOT short = next aircraft, 1 s = auto mode; KEY short = range, 3 s = light/dark. Clicking the display selects an aircraft.',
    'd_k': 'Everything is stored in this browser only. The demo really uses keys for airplanes.live, AirLabs and Flightradar24 and sends them only to the respective service; AirLabs and Flightradar24 only for the route of an aircraft you select yourself. FlightAware and the OpenSky account do not work from the browser, but they do on the device.',
    'd_r': 'Reset demo'}
CSS = ('.demo{margin-top:12px;border-style:dashed;padding:2px 16px 14px}.demo p{margin:12px 0 0;font-size:15px}'
       '.demo p.dsm{font-size:13px;color:var(--mute)}.demo .btns button{margin-top:12px}'
       '.dbtn{display:flex;flex-wrap:wrap;gap:8px;margin-top:8px}.dbtn button{flex:1;min-width:84px;width:auto;margin:0;padding:8px 10px;'
       'touch-action:manipulation;-webkit-user-select:none;user-select:none}'
       '.dbtn small{display:inline;margin:0;font-size:12px;font-weight:400;color:inherit;opacity:.75}'
       '.dbtn button.press{background:var(--hov)}#dLive[aria-pressed=true]{background:var(--acc);color:var(--accfg);border-color:var(--acc)}'
       '.livemsg{margin:8px 0 0;font-size:14px;color:var(--mute)}.livemsg.err{color:var(--err)}'
       '#lcd{cursor:pointer;touch-action:manipulation}</style>')
FONTS = ("<style>@font-face{font-family:'B612';src:url(b612-Regular.woff2) format('woff2');font-weight:400}"
         "@font-face{font-family:'B612';src:url(b612-Bold.woff2) format('woff2');font-weight:700}</style>\n"
         '<link rel="preload" href="b612-Regular.woff2" as="font" type="font/woff2" crossorigin>\n'
         '<link rel="preload" href="b612-Bold.woff2" as="font" type="font/woff2" crossorigin>\n')


LANG_JS = """<script>/* ?lang=de oder ?lang=en in der Adresse geht vor */try{const l=new URLSearchParams(location.search).get('lang');if(l==='de'||l==='en')localStorage.setItem('airtraffic.lang',l)}catch(e){}</script>"""


def main():
    page = gen_webpage.minify(read('web', 'index.html'))

    def once(a, b):
        if page.count(a) != 1:
            sys.exit('gen_demo: Ankerstelle nicht eindeutig: ' + a)
        return page.replace(a, b)
    cap = '<small id="lcdcap" data-i="lcdcap">Live-Bild des Displays</small>'
    page = once(cap, BUTTONS + '\n<small id="lcdcap" data-i="lcdcap">Simuliertes Display, wie am Gerät</small>\n' + BANNER)
    page = once('</style>', CSS)
    page = once('<title>Air Traffic Monitor</title>', '<title>Air Traffic Monitor – Demo</title>\n' + FONTS)
    page = once('<span class="tag" id="mode"></span>', '<span class="tag" id="mode"></span><span class="tag">Demo</span>')
    mock = ('<script>window.DEMO_DEF=' + json.dumps(defaults(), separators=(',', ':')) + ';\n'
            + read('web', 'demo', 'mock-api.js') + '</script>\n<script>')
    page = once('<script>\n', mock + '\n')
    page = once('const $=id=>', 'Object.assign(EN,' + json.dumps(DEMO_EN, ensure_ascii=False) + ');\nconst $=id=>')
    page = once('</script></body>', '</script>\n<script>' + read('web', 'demo', 'radar-sim.js') + '</script>\n<script>'
                + read('web', 'demo', 'demo-ui.js') + '</script></body>')
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, 'index.html'), 'w', encoding='utf-8') as f:
        f.write(page.replace('<meta charset="utf-8">', '<meta charset="utf-8">\n' + LANG_JS, 1).replace('</head>', '<style>\n' + read('web', 'board.css') + '</style></head>', 1).replace('</body>', '<script src="tasten.js"></script>\n<script>boardKeys.demo(".bezel","#dBoot","#dKey")</script>\n</body>', 1))
    shutil.copyfile(os.path.join(ROOT, 'web', 'font.woff2'), os.path.join(OUT, 'font.woff2'))
    shutil.copyfile(os.path.join(ROOT, 'web', 'tasten.js'), os.path.join(OUT, 'tasten.js'))   # Tasten am gezeichneten Board, auch für die Projektseite
    for name in ('b612-Regular.woff2', 'b612-Bold.woff2'):   # Schrift des Displays (SIL OFL, tools/fontgen/ttf)
        shutil.copyfile(os.path.join(ROOT, 'web', 'demo', name), os.path.join(OUT, name))
    print('docs/demo/index.html: %d Byte' % len(page.encode()))


if __name__ == '__main__':
    main()
