/* Demo-Schicht: simuliert die Schnittstellen des Geräts im Browser (wird von tools/gen_demo.py
   vor das Skript der Seite gesetzt). Das Displaybild zeichnet radar-sim.js direkt; Status und
   Protokoll kommen von dort.
   Einstellungen bleiben nur in diesem Browser. Schlüssel für airplanes.live, AirLabs und
   Flightradar24 nutzt die Demo wirklich (nur in diesem Browser gespeichert, nur an den jeweiligen
   Dienst geschickt, wie früher auf der Projektseite); von den übrigen Zugangsdaten wird nur
   gespeichert, ob etwas eingetragen ist – der Wert selbst wird verworfen. */
(function () {
  'use strict';
  var DEF = window.DEMO_DEF;  /* Standardwerte aus der Firmware (gen_demo.py) */
  var KEY = 'airtraffic.demo', REAL = { apl: 'aplkey', al: 'alkey', fr24: 'fr24key' };
  var S, started = Date.now(), LOG = [], used = [0, 0, 0], host = 'air-traffic-monitor';
  /* ?vorschau: Übersichtsseite, immer im Auslieferungszustand, eigene gespeicherte Werte bleiben unberührt */
  var PREVIEW = /[?&]vorschau/.test(location.search);
  function ls(k, v) {
    if (PREVIEW) { return ''; }
    try {
      if (v === undefined) { return localStorage.getItem(k) || ''; }
      if (v === null) { localStorage.removeItem(k); } else { localStorage.setItem(k, v); }
    } catch (e) {}
    return '';
  }
  function load() {
    var s = {};
    try { s = JSON.parse(ls(KEY)) || {}; } catch (e) {}
    S = JSON.parse(JSON.stringify(DEF));
    Object.keys(s).forEach(function (k) { if (k in S) { S[k] = k === 'keys' ? Object.assign(S.keys, s.keys) : s[k]; } });
    if (!s.lang) { var l = ls('airtraffic.lang'); if (l === 'en' || l === 'de') { S.lang = l; } }
    Object.keys(REAL).forEach(function (k) { S.keys[k] = !!ls('airtraffic.' + REAL[k]).trim(); });
  }
  function save() { var c = JSON.parse(JSON.stringify(S)); delete c.ap; ls(KEY, JSON.stringify(c)); }
  function sim() { if (window.SIM) { window.SIM.apply(S); } }
  load();
  S.ap = false;
  window.DEMO_STATE = function () { return S; };
  window.DEMO_RESET = function () {
    ls(KEY, null);
    Object.keys(REAL).forEach(function (k) { ls('airtraffic.' + REAL[k], null); });
    load(); S.ap = false; sim(); if (window.SIM) { window.SIM.keysChanged(); }
  };
  window.DEMO_AP = function (on) { if (on === undefined) { return !!S.ap; } S.ap = !!on; sim(); };
  /* Protokoll wie am Gerät: Zeit in UTC, neueste oben */
  window.DEMO_LOG = function (who, text) {
    LOG.unshift(new Date().toISOString().slice(11, 19) + ' [' + who + '] ' + text);
    if (LOG.length > 80) { LOG.pop(); }
  };
  window.DEMO_USE = function (name) { var i = ['AirLabs', 'FlightAware', 'Flightradar24'].indexOf(name); if (i >= 0) { used[i]++; } };
  window.DEMO_LOG('demo', 'Air Traffic Monitor (Demo): Simulation mit ausgedachten Flügen; „Live“ zeigt echte Flugzeuge');

  function lim(v, lo, hi) { v = parseInt(v, 10); return isNaN(v) ? lo : Math.min(hi, Math.max(lo, v)); }
  function config() { var c = JSON.parse(JSON.stringify(S)); c.used = used.slice(); return c; }
  function post(body) {  /* gleiche Grenzen wie handleConfigPost() im Gerät */
    var a = new URLSearchParams(body || ''), has = function (k) { return a.has(k); }, keys = false;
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
      if (!has(k + 'key')) { return; }
      var v = a.get(k + 'key').trim();
      if (!v || (k === 'appw' && v !== '-' && (v.length < 8 || v.length > 63))) { return; }
      S.keys[k] = v !== '-';
      if (REAL[k]) { ls('airtraffic.' + REAL[k], v === '-' ? null : v); keys = true; }   /* nur diese drei nutzt die Demo */
    });
    save(); sim();
    if (keys && window.SIM) { window.SIM.keysChanged(); }
    window.DEMO_LOG('settings', 'saved: ' + (+S.lat).toFixed(5) + ' ' + (+S.lon).toFixed(5) + ' units=' + S.units +
      ' flip=' + (S.flip ? 1 : 0) + ' lang=' + (S.lang === 'en' ? 1 : 0));
    return config();
  }
  function status() {
    var now = Date.now(), k = S.keys, m = window.SIM ? window.SIM.status() : { src: '', shown: 0, total: 0, poll: 2 };
    return { src: m.src, age: Math.floor(now / 1000) % m.poll, total: m.total, shown: m.shown, poll: m.poll,
      fail: 0, http: 200, kerr: 0, kerr_src: '', cr: -1, cr_src: '',
      used: used.slice(), have: [k.al, k.fa, k.fr24], lim: [S.limal, S.limfa, S.limfr],
      ap: !!S.ap, ssid: S.ap ? '' : (S.nets[0] || ''), rssi: -58 - Math.floor(now / 10000) % 5,
      ip: S.ap ? '192.168.4.1' : '192.168.178.57', host: host + '-1.local', base: host, boards: [],
      up: Math.floor((now - started) / 1000), heap: 142, psram: 7610, v: 'Demo' };
  }
  function reply(body, type, code) {
    return new Response(body, { status: code || 200, headers: { 'Content-Type': type || 'application/json' } });
  }
  var real = window.fetch.bind(window);
  window.fetch = function (url, o) {
    var u = typeof url === 'string' ? url : url.url, m = (o && o.method) || 'GET';
    if (!/^\/api\//.test(u)) { return real(url, o); }   /* nur die Schnittstelle des Geräts */
    /* Antwort erst nach kurzer Zeit berechnen, wie über das Netz */
    var wait = function (f) { return new Promise(function (ok) { setTimeout(function () { ok(f()); }, 40 + Math.random() * 80); }); };
    if (u === '/api/config') { return wait(function () { return reply(JSON.stringify(m === 'POST' ? post(o.body) : config())); }); }
    if (u === '/api/status') { return wait(function () { return reply(JSON.stringify(status())); }); }
    if (u === '/api/log') { return wait(function () { return reply(LOG.join('\n') + '\n', 'text/plain'); }); }
    if (u === '/api/defaults') {
      var keep = { lat: S.lat, lon: S.lon, lang: S.lang, lanweb: S.lanweb, keys: S.keys, nets: S.nets, ap: S.ap };
      S = Object.assign(JSON.parse(JSON.stringify(DEF)), keep); save(); sim(); window.DEMO_LOG('settings', 'reset to defaults');
      return wait(function () { return reply(JSON.stringify(config())); });
    }
    if (u === '/api/reset') { window.DEMO_RESET(); setTimeout(function () { location.reload(); }, 1200); return wait(function () { return reply('ok', 'text/plain'); }); }
    if (u === '/api/restart') { started = Date.now(); LOG = []; window.DEMO_LOG('demo', 'Air Traffic Monitor (Demo) neu gestartet'); return wait(function () { return reply('ok', 'text/plain'); }); }
    /* WLAN: nur die Namen werden gespeichert, Passwörter verwirft die Demo */
    var res = function (ok, de, en) { return reply(JSON.stringify({ ok: ok, msg: T(de, en) })); };
    var a = new URLSearchParams((o && o.body) || '');
    if (u === '/api/scan') {
      return wait(function () {
        return reply(JSON.stringify({ running: false, networks: [
          { ssid: 'FRITZ!Box Demo', rssi: -52, open: false }, { ssid: 'Nachbar-WLAN', rssi: -71, open: false },
          { ssid: 'Café Gast', rssi: -78, open: true }, { ssid: 'FRITZ!Box Demo', rssi: -80, open: false }]
          .filter(function (n, i, l) { return l.findIndex(function (x) { return x.ssid === n.ssid; }) === i; }) }));
      });
    }
    if (u === '/api/wifi') {
      return wait(function () {
        var id = (a.get('ssid') || '').trim(), pw = a.get('pw') || '';
        if (!id || id.length > 32 || pw.length > 63 || (pw && pw.length < 8)) {
          return res(false, 'Ungültig: Name 1–32 Zeichen, Passwort leer oder 8–63 Zeichen', 'Invalid: name 1–32 characters, password empty or 8–63 characters');
        }
        if (S.nets.indexOf(id) < 0) {
          if (S.nets.length >= 8) { return res(false, 'Liste voll (8 Netze) – bitte erst ein Netz löschen', 'List full (8 networks) – please delete one first'); }
          S.nets.push(id);
        }
        save(); window.DEMO_LOG('wifi', 'network saved: ' + id);
        return res(true, 'Gespeichert (Demo: das Passwort wird nicht gespeichert).', 'Saved (demo: the password is not stored).');
      });
    }
    if (u === '/api/wifi/delete') {
      return wait(function () {
        var i = S.nets.indexOf(a.get('ssid'));
        if (i >= 0) { S.nets.splice(i, 1); save(); window.DEMO_LOG('wifi', 'network deleted: ' + a.get('ssid')); }
        return res(i >= 0, 'Gelöscht', 'Deleted');
      });
    }
    if (u === '/api/host') {
      return wait(function () {
        var n = new URLSearchParams(String(o.body)).get('name') || '';
        if (!/^[a-z0-9]([a-z0-9-]{0,30}[a-z0-9])?$/i.test(n)) { return res(false, 'Nur Buchstaben, Ziffern und Bindestrich', 'Letters, digits and hyphens only'); }
        host = n.toLowerCase(); return res(true, 'Gespeichert', 'Saved');
      });
    }
    if (u === '/api/reconnect') {
      return wait(function () { return res(true, 'Am Gerät verbindet es sich jetzt neu mit dem stärksten Netz.', 'On the device it now reconnects to the strongest network.'); });
    }
    /* /api/screen: das Bild zeichnet radar-sim.js selbst */
    return wait(function () { return reply('', 'text/plain', 404); });
  };
})();
