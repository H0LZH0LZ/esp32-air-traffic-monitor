/* Demo-Schicht: simuliert die Schnittstellen des Geräts im Browser (wird von tools/gen_demo.py
   vor das Skript der Seite gesetzt). Einstellungen bleiben nur in diesem Browser; von Zugangsdaten
   wird nur gespeichert, ob etwas eingetragen ist – der Wert selbst wird verworfen. */
(function () {
  'use strict';
  var DEF = window.DEMO_DEF;  /* Standardwerte aus der Firmware (gen_demo.py) */
  var KEY = 'airtraffic.demo';
  var S, started = Date.now() - 41 * 60000, LOG = [], used = [37, 4, 11];
  function load() {
    var s = {};
    try { s = JSON.parse(localStorage.getItem(KEY)) || {}; } catch (e) {}
    S = JSON.parse(JSON.stringify(DEF));
    Object.keys(s).forEach(function (k) { if (k in S) { S[k] = s[k]; } });
    if (!s.lang) { try { var l = localStorage.getItem('airtraffic.lang'); if (l === 'en' || l === 'de') { S.lang = l; } } catch (e) {} }
  }
  function save() { try { localStorage.setItem(KEY, JSON.stringify(S)); } catch (e) {} }
  load();
  window.DEMO_RESET = function () { try { localStorage.removeItem(KEY); } catch (e) {} load(); };
  window.DEMO_AP = function (on) { if (on === undefined) { return !!S.ap; } S.ap = !!on; };
  function clock(t) { return new Date(t).toISOString().slice(11, 19); }
  function log(t, m) { LOG.unshift(clock(t) + ' ' + m); if (LOG.length > 80) { LOG.pop(); } }
  [[6, '[route] 214 routes in the flash cache'],
   [9, 'Settings in the home network: http://air-traffic-monitor.local or http://192.168.178.57'],
   [11, '[feed] data from adsb.fi: 37 aircraft'], [95, '[route] DLH4AB -> found FRA-JFK (adsbdb, HTTP 200)'],
   [410, '[route] BCS6NL -> found LEJ-EMA (cache, HTTP 200)'], [1210, '[feed] adsb.fi: HTTP 429, skipped for 45 s (Retry-After)'],
   [1211, '[feed] data from adsb.lol: 35 aircraft'], [1256, '[feed] trying adsb.fi again'],
   [1257, '[feed] data from adsb.fi: 36 aircraft'], [1830, '[route] EWG7MJ -> found CGN-VIE (AirLabs, HTTP 200)']
  ].forEach(function (x) { log(started + x[0] * 1000, x[1]); });

  function lim(v, lo, hi) { v = parseInt(v, 10); return isNaN(v) ? lo : Math.min(hi, Math.max(lo, v)); }
  function config() {
    var c = JSON.parse(JSON.stringify(S)); c.used = used.slice(); return c;
  }
  function post(body) {  /* gleiche Grenzen wie handleConfigPost() im Gerät */
    var a = new URLSearchParams(body || ''), has = function (k) { return a.has(k); };
    if (has('lat') && has('lon')) {
      var la = parseFloat(a.get('lat')), lo = parseFloat(a.get('lon'));
      if (Math.abs(la) <= 90 && Math.abs(lo) <= 180 && (la !== 0 || lo !== 0)) { S.lat = la; S.lon = lo; }
    }
    if (has('lang')) { S.lang = a.get('lang') === 'en' ? 'en' : 'de'; }
    [['units', 1], ['theme', 2], ['motion', 1]].forEach(function (x) { if (has(x[0])) { S[x[0]] = lim(a.get(x[0]), 0, x[1]); } });
    ['flip', 'cycle', 'lanweb', 'fr24pos'].forEach(function (k) { if (has(k)) { S[k] = a.get(k) === '1'; } });
    [['bright', 10, 255], ['floor', 0, 60000], ['poll', 5, 3600], ['limal', 0, 60000], ['limfa', 0, 60000], ['limfr', 0, 60000]]
      .forEach(function (x) { if (has(x[0])) { S[x[0]] = lim(a.get(x[0]), x[1], x[2]); } });
    Object.keys(S.keys).forEach(function (k) {
      var v = has(k + 'key') ? a.get(k + 'key').trim() : '';
      if (v === '-') { S.keys[k] = false; } else if (v) { S.keys[k] = true; }   /* Wert wird verworfen */
    });
    save();
    log(Date.now(), 'Settings saved: ' + (+S.lat).toFixed(5) + ' ' + (+S.lon).toFixed(5) + ' units=' + S.units +
      ' flip=' + (S.flip ? 1 : 0) + ' lang=' + (S.lang === 'en' ? 1 : 0));
    return config();
  }
  function status() {
    var now = Date.now(), k = S.keys, src = S.fr24pos && k.fr24 ? 'Flightradar24' : k.apl ? 'airplanes.live' : k.oskyid && k.oskysec ? 'OpenSky' : 'adsb.fi';
    var shown = 9 + Math.floor(now / 7000) % 5;
    return { src: src, age: src === 'adsb.fi' ? 1 + Math.floor(now / 1000) % 3 : Math.floor(now / 1000) % S.poll,
      total: shown * 3 + 7, shown: shown, poll: src === 'adsb.fi' ? 3 : Math.max(S.poll, src === 'OpenSky' ? 20 : 5),
      fail: 0, http: 200, kerr: 0, kerr_src: '', cr: src === 'OpenSky' ? 3610 - Math.floor((now - started) / 60000) * 3 : -1, cr_src: src,
      used: used.slice(), have: [k.al, k.fa, k.fr24], lim: [S.limal, S.limfa, S.limfr],
      ap: !!S.ap, ssid: S.ap ? '' : 'FRITZ!Box Demo', rssi: -58 - Math.floor(now / 10000) % 5,
      ip: S.ap ? '192.168.4.1' : '192.168.178.57', host: 'air-traffic-monitor.local',
      up: Math.floor((now - started) / 1000), heap: 142, psram: 7610 };
  }
  /* Displaybild: Bildschirmfoto der Projektseite, als Lauflängen-Daten wie /api/screen */
  var img = {}, screen = null;
  function picture() {
    var f = S.units === 1 ? 'radar-aviation.png' : S.lang === 'en' ? 'radar-metric-en.png' : 'radar-metric.png';
    if (img[f]) { return img[f]; }
    img[f] = new Promise(function (ok) {
      var i = new Image(); i.onload = function () { ok(i); }; i.onerror = function () { ok(null); }; i.src = '../img/' + f;
    });
    return img[f];
  }
  function encode(i) {
    var W = 320, H = 170, c = document.createElement('canvas'); c.width = W; c.height = H;
    var x = c.getContext('2d');
    if (S.flip) { x.translate(W, H); x.rotate(Math.PI); }
    if (i) { x.drawImage(i, 0, 0, W, H); } else { x.fillStyle = '#000'; x.fillRect(0, 0, W, H); }
    var d = x.getImageData(0, 0, W, H).data, out = [W, H], p, run = 0, last = -1;
    for (p = 0; p < W * H; p++) {
      var v = ((d[p * 4] & 248) << 8) | ((d[p * 4 + 1] & 252) << 3) | (d[p * 4 + 2] >> 3);
      if (v === last && run < 65535) { run++; } else { if (run) { out.push(run, last); } last = v; run = 1; }
    }
    out.push(run, last);
    return new Uint16Array(out).buffer;  /* little endian wie im Gerät */
  }
  function reply(body, type, code) {
    return new Response(body, { status: code || 200, headers: { 'Content-Type': type || 'application/json' } });
  }
  var real = window.fetch.bind(window);
  window.fetch = function (url, o) {
    var u = typeof url === 'string' ? url : url.url, m = (o && o.method) || 'GET';
    var path = u.replace(/^https?:\/\/[^/]+/, '').replace(/^\.?\//, '/');
    var wait = function (v) { return new Promise(function (ok) { setTimeout(function () { ok(v); }, 60 + Math.random() * 120); }); };
    if (path === '/api/config') { return wait(reply(JSON.stringify(m === 'POST' ? post(o.body) : config()))); }
    if (path === '/api/status') { return wait(reply(JSON.stringify(status()))); }
    if (path === '/api/log') { return wait(reply(LOG.join('\n') + '\n', 'text/plain')); }
    if (path === '/api/restart') { started = Date.now(); LOG = []; log(started + 1000, 'Air Traffic Monitor (T-Display-S3)'); return wait(reply('ok', 'text/plain')); }
    if (path === '/api/screen') {
      return picture().then(function (i) {
        var key = S.units + S.lang + S.flip;
        if (!screen || screen.key !== key) { screen = { key: key, buf: encode(i) }; }
        return reply(screen.buf, 'application/octet-stream');
      });
    }
    return real(url, o);
  };
})();
