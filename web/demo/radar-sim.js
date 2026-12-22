/* Radar-Simulation der Demo: zeichnet das Live-Bild der Geräteseite (#lcd) im Browser,
   nachgebaut aus src/ui.cpp (Farben, Schriftgrößen, Aufteilung wie am Gerät).
   Ohne „Live“ ausgedachte Flüge; mit „Live“ echte Flugzeuge um den Standort aus den Einstellungen
   (airplanes.live mit Schlüssel, adsb.fi, adsb.lol, OpenSky; Routen von adsbdb, mit Schlüssel bei
   eigener Auswahl auch AirLabs und Flightradar24).
   Wird von tools/gen_demo.py nach dem Skript der Seite eingefügt: nutzt deren T() und lang.
   Gesteuert über window.SIM (aus mock-api.js mit den gespeicherten Einstellungen) und die Knöpfe
   BOOT, KEY und Live im Demo-Hinweis. */
(function () {
  'use strict';
  var KEY = 'airtraffic.';
  var q = function (sel) { return document.querySelector(sel); };
  var L = function () { return lang; };   /* Sprache der Geräteseite */
  var cv = q('#lcd'), ctx = cv.getContext('2d');
  var W = 320, H = 170, PW = 174, CX = 87, CY = 85, R = 82, IX = 176, IW = W - IX;
  var DARK = {
    fade: 0.5, black: '#000', scopeBg: '#020e05', ring: '#18602c', ringDim: '#0e3a1b', sweep: '#46ff78', blip: '#78ff96',
    ground: '#6e8273', sel: '#ffd600', mil: '#ff783c', emg: '#ff2828', trail: '#46be64', rim: '#3c9650',
    panel: '#060a0e', divider: '#1e3c2d', text: '#f0f5f0', dim: '#788c87', accent: '#ffbe32', climb: '#3ce65a',
    descent: '#ff3c32', warn: '#ff503c'
  };
  var LIGHT = {  /* kLightPalette in ui.cpp */
    fade: 0.3, black: '#e2e8e3', scopeBg: '#f4faf5', ring: '#6ea07a', ringDim: '#c4d8c8', sweep: '#1eaa4b', blip: '#00782d',
    ground: '#7d8a82', sel: '#c88c00', mil: '#e15514', emg: '#d70f0f', trail: '#46a05f', rim: '#3c8755',
    panel: '#f6f8f6', divider: '#b4c8ba', text: '#121814', dim: '#5c6c64', accent: '#b96e00', climb: '#0f9b32',
    descent: '#d22319', warn: '#cd2d19'
  };
  var C = DARK;
  var FONT = 'B612, Raleway, sans-serif';
  /* Reichweiten wie kRangePresetsKm / kRangePresetsNm in model.h */
  var RANGES = [5, 10, 20, 40, 80], RANGES_NM = [3, 5, 10, 20, 40], ri = 2;
  var POLL = 2000, SWEEP = 4000, SPEED = 10;   // Zeitraffer für sichtbare Bewegung
  var FLEET = [
    { cs: 'DLH4AB', al: 'Lufthansa', o: 'FRA', oc: 'Frankfurt am Main', d: 'JFK', dc: 'New York', t: 'A321', r: 'D-AIDA', alt: 6200, gs: 245, vr: 1800 },
    { cs: 'CFG1KT', al: 'Condor', o: 'FRA', oc: 'Frankfurt am Main', d: 'PMI', dc: 'Palma de Mallorca', t: 'A320', r: 'D-AICA', alt: 11500, gs: 290, vr: -1200 },
    { cs: 'UAE45', al: 'Emirates', o: 'DXB', oc: 'Dubai', d: 'FRA', dc: 'Frankfurt am Main', t: 'A388', r: 'A6-EUB', alt: 34000, gs: 470, vr: 0 },
    { cs: 'RYR8PD', al: 'Ryanair', o: 'HHN', oc: 'Hahn', d: 'STN', dc: 'London', t: 'B738', r: 'EI-DCL', alt: 23000, gs: 410, vr: 2200 },
    { cs: 'EWG7MJ', al: 'Eurowings', o: 'CGN', oc: 'Köln', d: 'VIE', dc: 'Wien', t: 'A20N', r: 'D-AENA', alt: 9000, gs: 270, vr: -900 },
    { cs: 'BAW903', al: 'British Airways', o: 'LHR', oc: 'London', d: 'FRA', dc: 'Frankfurt am Main', t: 'A320', r: 'G-EUUA', alt: 15000, gs: 330, vr: -1500 },
    { cs: 'AFR1418', al: 'Air France', o: 'CDG', oc: 'Paris', d: 'FRA', dc: 'Frankfurt am Main', t: 'A318', r: 'F-GUGA', alt: 21000, gs: 380, vr: -800 },
    { cs: 'KLM1763', al: 'KLM', o: 'AMS', oc: 'Amsterdam', d: 'FRA', dc: 'Frankfurt am Main', t: 'E190', r: 'PH-EZA', alt: 27000, gs: 420, vr: 0 },
    { cs: 'SWR1072', al: 'Swiss', o: 'ZRH', oc: 'Zürich', d: 'FRA', dc: 'Frankfurt am Main', t: 'BCS3', r: 'HB-JCA', alt: 13000, gs: 300, vr: -1100 },
    { cs: 'BCS6NL', al: 'DHL', o: 'LEJ', oc: 'Leipzig', d: 'EMA', dc: 'East Midlands', t: 'A332', r: 'D-ALMA', alt: 31000, gs: 455, vr: 0 },
    { cs: 'RCH472', mil: true, t: 'C17', r: '07-7180', alt: 26000, gs: 430, vr: 0 },
    { cs: '', t: 'C172', r: 'D-EFLY', alt: 2500, gs: 105, vr: 0 },
    { cs: 'TUI3KC', al: 'TUIfly', o: 'FRA', oc: 'Frankfurt am Main', d: 'HER', dc: 'Heraklion', t: 'B38M', r: 'D-AMAX', alt: 8000, gs: 260, vr: 2500 }
  ];
  var planes = [], list = [], selKey = null, sel = -1, auto = true;
  var lastPoll = 0, lastCycle = 0, lastManual = -1e9, msgUntil = 0, running = false, visible = true;
  var paused = false, sweepDeg = 45, lastFrame = 0, simTime = 0;
  var smooth = true;  /* Bewegung: true = fließend, false = Radar (Position beim Überstreichen) */
  var units = 0, flip = false, themeSet = 0, center = null;   /* aus den Einstellungen der Seite */
  var keyOf = function (p) { return p.cs || p.r || (p.hex ? p.hex.toUpperCase() : ''); };
  var live = false, liveOk = false, liveCtr = null, liveBusy = false, liveNext = 0, liveFails = 0, liveCorner = '', liveCornerErr = false;
  var LIVE_MS = 20000;  /* anonym gibt OpenSky rund 400 Abfragen pro Tag und neue Positionen etwa alle 10 s */
  var rangeKm = function () { return units ? RANGES_NM[ri] * 1.852 : RANGES[ri]; };
  var rangeLabel = function () { return units ? RANGES_NM[ri] + ' nm' : RANGES[ri] + ' km'; };

  function rnd(a, b) { return a + Math.random() * (b - a); }
  function spawn(def, inside) {
    var b = rnd(0, 360), rk = rangeKm();
    var d = inside ? rnd(0.15, 1.25) * rk : 1.35 * rk;
    var rad = b * Math.PI / 180;
    var p = Object.assign({}, def);
    p.x = Math.sin(rad) * d; p.y = Math.cos(rad) * d;
    var toC = (b + 180) % 360;
    p.trk = inside ? rnd(0, 360) : (toC + rnd(-35, 35) + 360) % 360;
    p.trail = [];
    return p;
  }
  function seed() {
    var pool = FLEET.slice().sort(function () { return Math.random() - 0.5; });
    planes = pool.slice(0, 8).map(function (d) { return spawn(d, true); });
  }
  function freeDef() {
    var used = {};
    planes.forEach(function (p) { used[keyOf(p)] = 1; });
    var free = FLEET.filter(function (d) { return !used[keyOf(d)]; });
    return free[Math.floor(Math.random() * free.length)] || FLEET[0];
  }
  function move(dtMs) {
    var rk = rangeKm();
    if (live && liveOk) {
      var k = 1 - Math.exp(-dtMs / 500);
      planes.forEach(function (p) {
        var km = p.gs * 1.852 / 3600 * (dtMs / 1000), r = p.trk * Math.PI / 180;
        p.x += Math.sin(r) * km + (p.ex || 0) * k; p.y += Math.cos(r) * km + (p.ey || 0) * k;
        p.ex = (p.ex || 0) * (1 - k); p.ey = (p.ey || 0) * (1 - k);
        if (p.vr && !p.gnd) { p.alt = Math.max(0, p.alt + p.vr * dtMs / 60000); }
      });
      return;
    }
    planes = planes.map(function (p) {
      var km = p.gs * 1.852 / 3600 * (dtMs / 1000) * SPEED * (rk / 20);
      var r = p.trk * Math.PI / 180;
      p.x += Math.sin(r) * km; p.y += Math.cos(r) * km;
      if (p.vr) { p.alt = Math.max(1500, Math.min(39000, p.alt + p.vr * dtMs / 60000 * SPEED)); if (p.alt >= 39000 || p.alt <= 1500) { p.vr = 0; } }
      var d = Math.hypot(p.x, p.y);
      var away = p.x * Math.sin(r) + p.y * Math.cos(r) > 0;
      return (d > 1.5 * rk && away) ? spawn(freeDef(), false) : p;
    });
  }
  /* Abfrage wie auf dem Gerät: Liste nach Entfernung */
  function poll() {
    var lim = live && liveOk ? rangeKm() * 1.5 + 2 : Infinity;  /* wie feed::setQuery am Gerät */
    list = planes.filter(function (p) { return Math.hypot(p.x, p.y) <= lim; }).map(function (p) {
      var d = Math.hypot(p.x, p.y), b = (Math.atan2(p.x, p.y) * 180 / Math.PI + 360) % 360;
      if (smooth && p.px === undefined) { paint(p); }
      return { p: p, dist: d, brg: b };
    }).sort(function (a, b) { return a.dist - b.dist; });
    var idx = -1;
    list.forEach(function (e, i) { if (keyOf(e.p) === selKey) { idx = i; } });
    if (idx < 0) { select(list.length ? 0 : -1, true); } else { sel = idx; }
    if (live && liveOk && list[sel]) { enrich(list[sel].p); }
  }
  /* Wie ein echtes Radar: die angezeigte Position (px/py) wird erst erneuert,
     wenn die Sweep-Linie über das Flugzeug läuft; dort entsteht auch die Spur. */
  function paint(p) {
    p.px = p.x; p.py = p.y; p.ptrk = p.trk;
    var last = p.trail[p.trail.length - 1];
    if (!last || Math.hypot(last[0] - p.x, last[1] - p.y) > rangeKm() * 0.006) {
      p.trail.push([p.x, p.y, simTime]);
      if (p.trail.length > 12) { p.trail.shift(); }
    }
  }
  function sweepPaint(prev, swept) {
    planes.forEach(function (p) {
      var b = (Math.atan2(p.x, p.y) * 180 / Math.PI + 360) % 360;
      var behind = (((sweepDeg - b) % 360) + 360) % 360;
      if (behind <= swept || (smooth && p.px === undefined)) { paint(p); }
    });
  }
  function shown(en) {  /* angezeigte Position: fließend = aktuell, Radar = zuletzt überstrichen */
    var p = en.p, x = smooth ? p.x : p.px, y = smooth ? p.y : p.py;
    if (x === undefined) { return null; }  /* noch nicht vom Sweep erfasst */
    return { dist: Math.hypot(x, y), brg: (Math.atan2(x, y) * 180 / Math.PI + 360) % 360, trk: smooth ? p.trk : p.ptrk };
  }
  function inRangeCount() { return list.filter(function (e) { return e.dist <= rangeKm(); }).length; }
  function select(i, quiet, manual) {
    sel = i;
    selKey = (i >= 0 && list[i]) ? keyOf(list[i].p) : null;
    if (live && liveOk && list[i]) { enrich(list[i].p, manual); }
    if (!quiet) { announce(); }
  }
  function selectNext(manual) {
    if (!list.length) { select(-1); return; }
    var any = inRangeCount() > 0;
    for (var s = 1; s <= list.length; s++) {
      var i = (sel + s + list.length) % list.length;
      if (!any || list[i].dist <= rangeKm()) { select(i, false, manual); return; }
    }
  }
  function announce() {
    var e = list[sel];
    cv.setAttribute('aria-label', T('Simulierte Geräteanzeige', 'Simulated device screen') + (e ? ': ' + keyOf(e.p) + (e.p.al ? ', ' + e.p.al : '') + (e.p.o ? ', ' + e.p.o + ' – ' + e.p.d : '') : ''));
  }

  /* ---- Zeichnen (nachgebaut aus src/ui.cpp) ---- */
  function hex2rgb(h) { return [parseInt(h.substr(1, 2), 16), parseInt(h.substr(3, 2), 16), parseInt(h.substr(5, 2), 16)]; }
  function blend(a, b, t) {   // Mischfarbe als #rrggbb, t = 0 → a, t = 1 → b
    t = Math.max(0, Math.min(1, t));
    var x = hex2rgb(a), y = hex2rgb(b);
    return '#' + [0, 1, 2].map(function (i) { return Math.round(x[i] + (y[i] - x[i]) * t).toString(16).padStart(2, '0'); }).join('');
  }
  function polar(b, r) { var a = b * Math.PI / 180; return [CX + Math.sin(a) * r, CY - Math.cos(a) * r]; }
  /* Schriftgrößen wie in der Firmware (B612 in Pixeln), y ist immer die Grundlinie */
  function big(px) { ctx.font = '700 ' + px + 'px ' + FONT; ctx.textBaseline = 'alphabetic'; }
  function small() { ctx.font = '400 11px ' + FONT; ctx.textBaseline = 'alphabetic'; }
  function label() { big(9); }
  function tw(s) { return ctx.measureText(s).width; }
  function txt(s, x, y, c) { ctx.fillStyle = c; ctx.fillText(s, x, y); return x + tw(s); }
  function txtR(s, x, y, c) { txt(s, x - tw(s), y, c); }
  function txtC(s, x, y, c) { txt(s, x - tw(s) / 2, y, c); }
  function fit(s, w) {
    if (tw(s) <= w) { return s; }
    var parts = s.split(' ');
    while (parts.length > 1) {
      parts.pop();
      // kleingeschriebene Füllwörter am Ende mit abwerfen („Frankfurt am“ → „Frankfurt“)
      while (parts.length > 1 && /^[a-zäöüß]+$/.test(parts[parts.length - 1])) { parts.pop(); }
      if (tw(parts.join(' ')) <= w) { return parts.join(' '); }
    }
    var t = s;
    while (t.length > 2 && tw(t + '.') > w) { t = t.slice(0, -1).replace(/\s+$/, ''); }
    return t + '.';
  }
  function fitBig(s, w, sizes) { for (var i = 0; i < sizes.length; i++) { big(sizes[i]); if (tw(s) <= w) { return; } } }
  function icon(x, y, trk, size, c) {
    ctx.fillStyle = c;
    if (trk == null) { ctx.beginPath(); ctx.arc(x, y, size * 0.55, 0, 2 * Math.PI); ctx.fill(); return; }
    var t = trk * Math.PI / 180, fx = Math.sin(t), fy = -Math.cos(t), rx = -fy, ry = fx;
    ctx.beginPath();
    ctx.moveTo(x + fx * size, y + fy * size);
    ctx.lineTo(x - fx * size * 0.8 - rx * size * 0.8, y - fy * size * 0.8 - ry * size * 0.8);
    ctx.lineTo(x - fx * size * 0.3, y - fy * size * 0.3);
    ctx.lineTo(x - fx * size * 0.8 + rx * size * 0.8, y - fy * size * 0.8 + ry * size * 0.8);
    ctx.closePath(); ctx.fill();
  }
  function color(p) { return p.emg ? C.emg : p.mil ? C.mil : p.gnd ? C.ground : C.blip; }
  function line(x0, y0, x1, y1, c, w, a) {
    ctx.globalAlpha = a == null ? 1 : a;
    ctx.strokeStyle = c; ctx.lineWidth = w || 1; ctx.lineCap = 'round';
    ctx.beginPath(); ctx.moveTo(x0, y0); ctx.lineTo(x1, y1); ctx.stroke();
    ctx.globalAlpha = 1;
  }
  function gradLine(x0, y0, x1, y1, w0, w1, a0, a1, c) {
    var dx = x1 - x0, dy = y1 - y0, len = Math.hypot(dx, dy);
    if (len < 0.01) { return; }
    var nx = -dy / len, ny = dx / len, h0 = w0 / 2, h1 = w1 / 2, rgb = hex2rgb(c).join(',');
    var g = ctx.createLinearGradient(x0, y0, x1, y1);
    g.addColorStop(0, 'rgba(' + rgb + ',' + a0 + ')'); g.addColorStop(1, 'rgba(' + rgb + ',' + a1 + ')');
    ctx.fillStyle = g; ctx.beginPath();
    ctx.moveTo(x0 + nx * h0, y0 + ny * h0); ctx.lineTo(x1 + nx * h1, y1 + ny * h1);
    ctx.lineTo(x1 - nx * h1, y1 - ny * h1); ctx.lineTo(x0 - nx * h0, y0 - ny * h0);
    ctx.closePath(); ctx.fill();
  }
  function circle(r, c, w) { ctx.strokeStyle = c; ctx.lineWidth = w || 1; ctx.beginPath(); ctx.arc(CX, CY, r, 0, 2 * Math.PI); ctx.stroke(); }

  function drawScope() {
    var rk = rangeKm(), ppk = R / rk;
    ctx.save();
    ctx.beginPath(); ctx.rect(0, 0, PW, H); ctx.clip();   // Radar bleibt im linken Feld
    ctx.fillStyle = C.black; ctx.fillRect(0, 0, PW, H);
    ctx.fillStyle = C.scopeBg; ctx.beginPath(); ctx.arc(CX, CY, R + 1, 0, 2 * Math.PI); ctx.fill();
    // Sweep mit Nachleuchten
    var N = 25, span = 50;
    for (var i = N - 1; i >= 0; i--) {
      var a0 = sweepDeg - (i + 1) * span / N, a1 = sweepDeg - i * span / N + 0.4;
      ctx.fillStyle = blend(blend(C.scopeBg, C.sweep, 0.45), C.scopeBg, Math.pow(i / N, 0.7));
      var p0 = polar(a0, R), p1 = polar(a1, R);
      ctx.beginPath(); ctx.moveTo(CX, CY); ctx.lineTo(p0[0], p0[1]); ctx.lineTo(p1[0], p1[1]); ctx.closePath(); ctx.fill();
    }
    line(CX - R, CY + 0.5, CX + R, CY + 0.5, C.ringDim); line(CX + 0.5, CY - R, CX + 0.5, CY + R, C.ringDim);
    circle(R / 3, C.ringDim); circle(2 * R / 3, C.ringDim); circle(R, C.ring); circle(R + 1.5, C.ring, 1.3);
    for (var a = 0; a < 360; a += 30) { var q0 = polar(a, R - (a % 90 === 0 ? 7 : 4)), q1 = polar(a, R + 1); line(q0[0], q0[1], q1[0], q1[1], C.ring); }
    var e = polar(sweepDeg, R); line(CX, CY, e[0], e[1], C.sweep, 1.4);
    // Nordmarke knapp innerhalb des äußeren Rings
    ctx.fillStyle = C.scopeBg; ctx.fillRect(CX - 5, CY - R + 4, 11, 11); small(); txtC('N', CX + 1, CY - R + 14, C.text);
    line(CX - 3, CY, CX + 3, CY, C.text); line(CX, CY - 3, CX, CY + 3, C.text);
    // Spuren: am Flugzeug hell und etwas breiter, nach hinten mit dem Alter stufenlos auslaufend
    var FADE = 12 * SWEEP;
    function strength(pt) {  /* im Radar-Modus altert ein Punkt nur, wenn der Sweep über ihn läuft */
      var age = simTime - pt[2];
      if (!smooth) {
        var brg = Math.atan2(pt[0], pt[1]) * 180 / Math.PI;
        var since = (((sweepDeg - brg) % 360) + 360) % 360 / 360 * SWEEP;
        age = Math.max(0, age - since);
      }
      var x = 1 - age / FADE; return x <= 0 ? 0 : Math.pow(x, 1.4);
    }
    function flash(pt) {  /* kurzes Aufleuchten, wo der Sweep gerade war (Viertelumlauf) */
      var brg = Math.atan2(pt[0], pt[1]) * 180 / Math.PI;
      var g = 1 - (((sweepDeg - brg) % 360) + 360) % 360 / 90; return g <= 0 ? 0 : g * g;
    }
    list.forEach(function (en) {
      var sh = shown(en);
      if (!sh || sh.dist > rk) { return; }  /* Spur nur, solange der Pfeil zu sehen ist */
      var tr = smooth && en.p.trail.length ? en.p.trail.concat([[en.p.x, en.p.y, simTime]]) : en.p.trail, n = tr.length;
      for (var k = 0; k < n - 1; k++) {
        var x0 = CX + tr[k][0] * ppk, y0 = CY - tr[k][1] * ppk, x1 = CX + tr[k + 1][0] * ppk, y1 = CY - tr[k + 1][1] * ppk;
        if (Math.hypot(x0 - CX, y0 - CY) > R || Math.hypot(x1 - CX, y1 - CY) > R) { continue; }
        var s0 = strength(tr[k]), s1 = strength(tr[k + 1]);
        if (s0 < 0.02 && s1 < 0.02) { continue; }
        var g0 = flash(tr[k]), g1 = flash(tr[k + 1]);
        gradLine(x0, y0, x1, y1, 0.6 + (0.9 + 0.4 * g0) * s0, 0.6 + (0.9 + 0.4 * g1) * s1,
          (0.75 + 0.25 * g0) * s0, (0.75 + 0.25 * g1) * s1, C.trail);
      }
    });
    // Flugzeuge, ausgewähltes zuletzt
    [false, true].forEach(function (pass) {
      list.forEach(function (en, i) {
        var isSel = i === sel;
        if (isSel !== pass) { return; }
        var p = en.p, sh = shown(en);
        if (!sh) { return; }
        if (sh.dist > rk) {
          var m = polar(sh.brg, R - 4);
          ctx.fillStyle = isSel ? C.sel : C.rim; ctx.beginPath(); ctx.arc(m[0], m[1], 1.5, 0, 2 * Math.PI); ctx.fill();
          return;
        }
        var pt = polar(sh.brg, sh.dist * ppk), x = pt[0], y = pt[1];
        if (isSel) {
          icon(x, y, sh.trk, 6.5, C.sel);
          /* Ecken an der exakten Position, damit sie mit dem Symbol gleiten statt pixelweise zu springen */
          ctx.strokeStyle = C.sel; ctx.lineWidth = 1.2; ctx.lineCap = 'round';
          var bx = x, by = y, s = 10, l = 3.5;
          [-1, 1].forEach(function (sx) { [-1, 1].forEach(function (sy) {
            ctx.beginPath(); ctx.moveTo(bx + sx * s + -sx * l, by + sy * s); ctx.lineTo(bx + sx * s, by + sy * s); ctx.lineTo(bx + sx * s, by + sy * s - sy * l); ctx.stroke();
          }); });
          small();
          /* Name ebenfalls an der exakten Position, sonst hüpft er gegenüber den Ecken */
          var lbl = keyOf(p), w = tw(lbl), tx = x + 14;
          if (tx + w > PW - 2) { tx = x - 14 - w; }
          var ty = Math.max(11, Math.min(H - 3, y + 4));
          ctx.fillStyle = C.black; ctx.fillRect(tx - 2, ty - 10, w + 4, 13);
          txt(lbl, tx, ty, C.sel);
        } else {
          var since = (((sweepDeg - sh.brg) % 360) + 360) % 360 / 360, glow = 1 - since, base = color(p);
          icon(x, y, sh.trk, 4.5, blend(blend(base, C.scopeBg, C.fade), base, glow * glow));
        }
      });
    });
    // Ecken
    small();
    txt(rangeLabel(), 2, 10, C.dim);
    var cnt = String(inRangeCount());
    txtR(cnt, PW - 2, 10, C.dim);
    icon(PW - 2 - tw(cnt) - 7, 6, 45, 3.5, C.dim);
    if (auto) { txt('AUTO', 2, H - 3, C.accent); }
    if (live) { txtR(liveCorner, PW - 2, H - 3, liveCornerErr ? C.warn : C.dim); }
    ctx.restore();
  }

  function cell(x, y, w, lbl, value, unit) {
    label(); txt(lbl, x, y + 8, C.dim);
    small(); var uw = unit ? tw(unit) + 3 : 0;
    fitBig(value, w - 2 - uw, [16, 14]);
    var v = fit(value, w - 2 - uw);
    var end = txt(v, x, y + 23, C.text);
    if (uw) { small(); txt(unit, end + 3, y + 23, C.dim); }
  }
  function drawInfo() {
    var x0 = IX, w = IW, xr = x0 + w - 4, xl = x0 + 4;
    ctx.fillStyle = C.panel; ctx.fillRect(PW, 0, W - PW, H);
    ctx.fillStyle = C.divider; ctx.fillRect(PW, 0, 1, H);
    if (sel < 0 || !list[sel]) {
      big(16); txtC(T('Kein Verkehr', 'No traffic'), x0 + w / 2, 70, C.text);
      small(); txtC(T('im Umkreis von ', 'within ') + rangeLabel(), x0 + w / 2, 90, C.dim);
      txtC(T('KEY: Reichweite +', 'KEY: range +'), x0 + w / 2, 108, C.dim);
      return;
    }
    var en = list[sel], p = en.p, lbl = keyOf(p);
    small(); var idx = (sel + 1) + '/' + list.length; txtR(idx, xr, 11, C.dim);
    fitBig(lbl, w - tw(idx) - 12, [26, 22, 18]);
    txt(lbl, xl, 24, p.mil ? C.mil : C.text);
    big(14);
    var op = p.al || (p.mil ? 'MIL' : null);
    if (op) { txt(fit(op, w - 8), xl, 42, p.mil ? C.mil : C.dim); }
    if (p.o) {
      big(22); txt(p.o, xl, 66, C.accent); txtR(p.d, xr, 66, C.accent);
      var gl = xl + tw(p.o), gr = xr - tw(p.d), mid = (gl + gr) / 2;
      line(mid - 11, 58, mid - 3, 58, C.dim);
      icon(mid + 2, 58, 90, 5, C.text);
      // the shorter city name leaves its space to the longer one (as on the device)
      small();
      var av = xr - xl - 8, wo = tw(p.oc || ''), wd = tw(p.dc || ''), mo = av / 2, md = av / 2;
      if (wo + wd <= av) { mo = wo; md = wd; } else if (wo < av / 2) { md = av - wo; } else if (wd < av / 2) { mo = av - wd; }
      txt(fit(p.oc || "", mo), xl, 78, C.dim); txtR(fit(p.dc || "", md), xr, 78, C.dim);
    } else {
      small(); txt(p.cs ? (p.rt === 1 ? T('Route wird geladen …', 'Loading route …') : T('Route unbekannt', 'Route unknown')) : T('kein Rufzeichen', 'no callsign'), xl, 62, C.dim);
    }
    ctx.fillStyle = C.divider; ctx.fillRect(x0 + 3, CY, w - 6, 1);
    var cw = Math.floor((w - 8) / 2), c1 = xl, c2 = xl + cw + 2, y = CY + 3;   // Trennlinie auf Höhe der Radar-Querlinie
    var altLbl = T('HÖHE', 'ALT');
    if (p.gnd) { cell(c1, y, cw, altLbl, T('Boden', 'GND'), ''); } else { cell(c1, y, cw, altLbl, String(Math.round(units ? p.alt : p.alt * 0.3048)), units ? 'ft' : 'm'); }
    if (Math.abs(p.vr) > 250) {
      label(); var ax = c1 + tw(altLbl) + 7, ay = y + 4.5; ctx.beginPath();
      if (p.vr > 0) { ctx.fillStyle = C.climb; ctx.moveTo(ax - 3.5, ay + 3); ctx.lineTo(ax + 3.5, ay + 3); ctx.lineTo(ax, ay - 3); }
      else { ctx.fillStyle = C.descent; ctx.moveTo(ax - 3.5, ay - 3); ctx.lineTo(ax + 3.5, ay - 3); ctx.lineTo(ax, ay + 3); }
      ctx.closePath(); ctx.fill();
    }
    cell(c2, y, cw, T('TEMPO', 'SPEED'), String(Math.round(units ? p.gs : p.gs * 1.852)), units ? 'kt' : 'km/h');
    y += 27;
    var dv = units ? en.dist / 1.852 : en.dist, dk = dv < 10 ? dv.toFixed(1) : String(Math.round(dv));
    if (L() === 'de') { dk = dk.replace('.', ','); }
    cell(c1, y, cw, T('ENTFERNUNG', 'DISTANCE'), dk, units ? 'nm' : 'km');
    cell(c2, y, cw, T('KURS', 'TRACK'), String(Math.round(p.trk) % 360).padStart(3, '0') + '°', '');
    y += 27;
    cell(c1, y, cw, T('TYP', 'TYPE'), p.t || '---', '');
    cell(c2, y, cw, T('KENNUNG', 'REG'), p.r || '---', '');
  }
  function drawSetup() {
    ctx.fillStyle = C.panel; ctx.fillRect(0, 0, W, H);
    var cx = 44, cy = 85, r = 34;
    ctx.fillStyle = C.scopeBg; ctx.beginPath(); ctx.arc(cx, cy, r, 0, 2 * Math.PI); ctx.fill();
    [1, 2, 3].forEach(function (i) { ctx.lineWidth = 1; ctx.strokeStyle = i === 3 ? C.ring : C.ringDim; ctx.beginPath(); ctx.arc(cx, cy, r * i / 3, 0, 2 * Math.PI); ctx.stroke(); });
    var a = Math.PI / 4; ctx.lineWidth = 1.4; ctx.strokeStyle = C.sweep; ctx.beginPath(); ctx.moveTo(cx, cy); ctx.lineTo(cx + Math.sin(a) * r, cy - Math.cos(a) * r); ctx.stroke();
    big(22); txt(T('WLAN Setup', 'Wi-Fi setup'), 92, 40, C.text);
    big(14);
    var lines = [[T('Mit WLAN verbinden:', 'Join Wi-Fi network:'), C.dim], ['AirTraffic-Setup', C.accent],
      [T('Dann im Browser:', 'Then open in browser:'), C.dim], ['192.168.4.1', C.accent]];
    lines.forEach(function (l, i) { txt(l[0], 92, 66 + i * 22, l[1]); });
  }
  function draw() {
    var s = cv.width / W;
    if (flip) { ctx.setTransform(-s, 0, 0, -s, cv.width, cv.height); } else { ctx.setTransform(s, 0, 0, s, 0, 0); }
    ctx.imageSmoothingEnabled = true;
    if (msgUntil > simTime) { drawSetup(); } else { drawScope(); drawInfo(); }
  }

  /* ---- Ablauf ---- */
  function tick(now) {
    running = false;
    var dt = lastFrame ? Math.min(100, now - lastFrame) : 16;
    lastFrame = now;
    if (!paused) {
      simTime += dt;
      sweepDeg = (sweepDeg + dt * 360 / SWEEP) % 360;
      move(dt);
      sweepPaint(0, dt * 360 / SWEEP);
      if (simTime - lastPoll >= POLL) { lastPoll = simTime; poll(); }
      if (live && liveCtr && !liveBusy && Date.now() >= liveNext) { liveFetch(); }
      if (auto && simTime - lastManual > 20000 && simTime - lastCycle >= 8000) { lastCycle = simTime; selectNext(); }
    }
    draw();
    schedule();
  }
  function schedule() {
    if (!running && !paused && visible && !document.hidden) { running = true; lastFrame = 0; requestAnimationFrame(tick); }
  }
  function redraw() { if (paused || !visible) { draw(); } }

  function resize() {
    var r = cv.getBoundingClientRect(), dpr = window.devicePixelRatio || 1;
    var s = Math.max(1, Math.round(r.width * dpr / W * 100) / 100);
    var w = Math.round(W * s), h = Math.round(H * s);
    if (cv.width !== w || cv.height !== h) { cv.width = w; cv.height = h; }
    draw();
  }

  /* Tasten wie am Gerät: kurz oder lang (BOOT 1 s; KEY 3 s, weiter bis 8 s) */
  function bindButton(btn, longMs, onShort, onLong, veryLongMs, onVeryLong, onDouble) {
    var t0 = 0, timer = null, timer2 = null, fired = false, pending = null;
    function down() {
      if (t0) { return; }
      t0 = Date.now(); fired = false; btn.classList.add('press');
      timer = setTimeout(function () { fired = true; onLong(); redraw(); }, longMs);
      if (onVeryLong) { timer2 = setTimeout(function () { onVeryLong(); redraw(); }, veryLongMs); }
    }
    function up(cancel) {
      if (!t0) { return; }
      clearTimeout(timer); clearTimeout(timer2); btn.classList.remove('press');
      if (!fired && !cancel) {
        if (!onDouble) { onShort(); redraw(); }
        else if (pending) { clearTimeout(pending); pending = null; onDouble(); redraw(); }
        else { pending = setTimeout(function () { pending = null; onShort(); redraw(); }, 300); }
      }
      t0 = 0;
    }
    btn.addEventListener('pointerdown', function (e) { if (e.button === 0) { btn.setPointerCapture && btn.setPointerCapture(e.pointerId); down(); } });
    btn.addEventListener('pointerup', function () { up(false); });
    btn.addEventListener('pointercancel', function () { up(true); });
    btn.addEventListener('keydown', function (e) { if ((e.key === 'Enter' || e.key === ' ') && !e.repeat) { e.preventDefault(); down(); } });
    btn.addEventListener('keyup', function (e) { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); up(false); } });
    btn.addEventListener('blur', function () { up(true); });
    btn.addEventListener('contextmenu', function (e) { e.preventDefault(); });
    btn.addEventListener('dblclick', function (e) { e.preventDefault(); });
  }
  bindButton(q('#dBoot'), 1000, function () {
    if (msgUntil > simTime) { msgUntil = 0; return; }
    selectNext(true); lastManual = simTime;
  }, function () { auto = !auto; lastCycle = simTime; });
  bindButton(q('#dKey'), 3000, function () {
    if (msgUntil > simTime) { msgUntil = 0; return; }
    var old = rangeKm(); ri = (ri + 1) % RANGES.length; var f = rangeKm() / old;
    if (live && liveOk) { f = 1; }  /* echte Positionen bleiben, nur der Maßstab ändert sich */
    planes.forEach(function (p) {
      p.x *= f; p.y *= f; if (p.px !== undefined) { p.px *= f; p.py *= f; }
      p.trail.forEach(function (q) { q[0] *= f; q[1] *= f; });
    });
    poll();
  }, function () {
    C = C === DARK ? LIGHT : DARK;
  }, 8000, function () {
    C = C === DARK ? LIGHT : DARK;  /* wie am Gerät: Portal statt Umschalten */
    msgUntil = simTime + 6000; if (paused) { msgUntil = Infinity; }
  }, function () { C = C === DARK ? LIGHT : DARK; });

  // Klick auf ein Flugzeug wählt es aus, Klick rechts blättert weiter
  // Doppelklick = hell/dunkel (wie Doppeltipp an der Touch-Version); ein Klick wartet deshalb kurz
  var clickTimer = null;
  cv.addEventListener('click', function (e) {
    if (msgUntil > simTime) { msgUntil = 0; redraw(); return; }
    if (clickTimer) { clearTimeout(clickTimer); clickTimer = null; C = C === DARK ? LIGHT : DARK; redraw(); return; }
    var cx0 = e.clientX, cy0 = e.clientY;
    clickTimer = setTimeout(function () { clickTimer = null; canvasClick(cx0, cy0); }, 300);
  });
  function canvasClick(clientX, clientY) {
    var r = cv.getBoundingClientRect(), x = (clientX - r.left) / r.width * W, y = (clientY - r.top) / r.height * H;
    if (flip) { x = W - x; y = H - y; }
    if (x > PW) { selectNext(true); lastManual = simTime; redraw(); return; }
    var best = -1, bd = 14, ppk = R / rangeKm();
    list.forEach(function (en, i) {
      var sh = shown(en);
      if (!sh || sh.dist > rangeKm()) { return; }
      var pt = polar(sh.brg, sh.dist * ppk), d = Math.hypot(pt[0] - x, pt[1] - y);
      if (d < bd) { bd = d; best = i; }
    });
    if (best >= 0) { select(best, false, true); lastManual = simTime; redraw(); }
  }

  // ---- Protokoll: jede Abfrage der Demo mit Ergebnis (nie mit Schlüsseln), im Protokoll der Geräteseite ----
  function hhmm(t, sec) { var d = new Date(t); return ('0' + d.getHours()).slice(-2) + ':' + ('0' + d.getMinutes()).slice(-2) + (sec ? ':' + ('0' + d.getSeconds()).slice(-2) : ''); }
  function log(kind, who, text) {
    if (window.DEMO_LOG) { window.DEMO_LOG(who, text); }
    (kind === 'err' ? console.warn : console.info)('[demo] ' + who + ' ' + text);
  }

  // ---- Live-Modus (Positionen von airplanes.live, adsb.fi, adsb.lol oder OpenSky; Route von adsbdb.com) ----
  var bLive = q('#dLive'), liveMsgEl = q('#dLiveMsg'), liveMsgKey = null, liveSeq = 0;
  var LIVE_TXT = {
    locating: ['Standort wird ermittelt …', 'Locating …'],
    noloc: ['Kein Standort: bitte unten bei „Standort“ Koordinaten eintragen oder einen Ort suchen.', 'No location: please enter coordinates or search for a place under “Location” below.'],
    loading: ['Lade Flugzeuge …', 'Loading aircraft …'],
    ok: ['Live: echte Flugzeuge um {c}, Daten von {s} (alle 20 s neu, dazwischen entlang des Kurses weitergerechnet). Der Standort geht auf etwa 1 km gerundet an {s}.', 'Live: real aircraft around {c}, data from {s} (refreshed every 20 s, moved along their track in between). The location is sent to {s}, rounded to about 1 km.'],
    fail: ['Keine Datenquelle hat geantwortet ({e}). Ein Browser darf diese Dienste nur abfragen, wenn der Dienst es für fremde Seiten freigibt; daran scheitert es meist, nicht an deinem Netz. Mit einem API-Schlüssel von airplanes.live (unten bei „Positionsdaten“) klappt es. Neuer Versuch in einer Minute; bis dahin läuft die Simulation weiter.', 'No data source answered ({e}). A browser may only query these services if the service allows it for other sites; that is usually the reason, not your network. With an airplanes.live API key (under “Position data” below) it works. Retrying in a minute; the simulation keeps running meanwhile.'],
    stale: ['Die Datenquellen antworten gerade nicht ({e}); die Flugzeuge werden entlang ihres Kurses weitergerechnet.', 'The data sources are not answering right now ({e}); aircraft are moved along their track.']
  };
  var liveArg = {};
  function liveMsg(key, args) {
    liveMsgKey = key; liveArg = args || {};
    if (!key) { liveMsgEl.hidden = true; liveMsgEl.textContent = ''; return; }
    var t = LIVE_TXT[key][L() === 'de' ? 0 : 1].replace('{c}', liveArg.c || '').replace('{e}', liveArg.e || '').replace(/\{s\}/g, liveArg.s || '');
    liveMsgEl.hidden = false; liveMsgEl.textContent = t;
    liveMsgEl.classList.toggle('err', key === 'noloc' || key === 'fail');
  }
  function liveUi() {
    bLive.setAttribute('aria-pressed', live ? 'true' : 'false');
    bLive.title = live ? T('Zurück zur Simulation', 'Back to the simulation') : T('Echte Flugzeuge rund um deinen Standort zeigen', 'Show real aircraft around your location');
    if (liveMsgKey) { liveMsg(liveMsgKey, liveArg); }
  }
  function liveStart() {
    live = true; liveOk = false; liveFails = 0; liveNext = 0; liveCtr = null; liveUi();
    liveCorner = 'LIVE …'; liveCornerErr = false;
    if (center) { liveGo(center.lat, center.lon, center.name); } else { liveNoLoc(); }
  }
  function liveNoLoc() { liveCorner = T('KEIN ORT', 'NO LOC'); liveCornerErr = true; liveMsg('noloc'); log('err', 'Live', T('kein Standort', 'no location')); redraw(); }
  function liveGo(lat, lon, name) {
    /* auf 2 Nachkommastellen (gut 1 km) runden: genauer braucht das Radar den Mittelpunkt nicht */
    liveCtr = { lat: Math.round(lat * 100) / 100, lon: Math.round(lon * 100) / 100, name: name || '' };
    log('info', 'Live', T('Standort: ', 'location: ') + (name && !/^(deinen Standort|your location)$/.test(name) ? name + ', ' : '') + T('gerundet ', 'rounded ') + liveCtr.lat.toFixed(2) + ' / ' + liveCtr.lon.toFixed(2));
    liveNext = 0; liveMsg('loading'); schedule();
    if (paused || !visible) { liveFetch(); }
  }
  function liveStop() {
    log('info', 'Live', T('beendet, zurück zur Simulation', 'stopped, back to the simulation'));
    live = false; liveSeq++; liveCtr = null; liveMsg(null); liveUi();
    if (liveOk) { liveOk = false; seed(); selKey = null; poll(); }
    redraw();
  }
  /* Quellen der Demo in dieser Reihenfolge; die erste, die antwortet, liefert.
     Der Browser darf nur Dienste abfragen, die das für fremde Seiten erlauben (CORS). */
  function aplKey() { try { return (localStorage.getItem(KEY + 'aplkey') || '').trim(); } catch (e) { return ''; } }
  var NM = (RANGES[RANGES.length - 1] * 1.5 + 2) / 1.852;  /* ein festes Feld für alle Reichweiten */
  function pt(c) { return c.lat.toFixed(2) + '/' + c.lon.toFixed(2); }
  var LIVE_SRC = [
    { id: 'apl', name: 'airplanes.live', need: function () { return !!aplKey(); },
      url: function (c) { return 'https://api.airplanes.live/v2/point/' + pt(c) + '/' + NM.toFixed(0); },
      headers: function () { return { 'X-API-Key': aplKey() }; }, parse: parseReadsb },
    { id: 'fi', name: 'adsb.fi', url: function (c) { return 'https://opendata.adsb.fi/api/v3/lat/' + c.lat.toFixed(2) + '/lon/' + c.lon.toFixed(2) + '/dist/' + NM.toFixed(0); }, parse: parseReadsb },
    { id: 'lol', name: 'adsb.lol', url: function (c) { return 'https://api.adsb.lol/v2/point/' + pt(c) + '/' + NM.toFixed(0); }, parse: parseReadsb },
    { id: 'osky', name: 'OpenSky', url: function (c) {
        var rk = NM * 1.852, dLat = rk / 110.574, dLon = rk / (111.32 * Math.cos(c.lat * Math.PI / 180));
        return 'https://opensky-network.org/api/states/all?lamin=' + (c.lat - dLat).toFixed(2) + '&lomin=' + (c.lon - dLon).toFixed(2) +
          '&lamax=' + (c.lat + dLat).toFixed(2) + '&lomax=' + (c.lon + dLon).toFixed(2);
      }, parse: parseOpenSky }
  ];
  var liveBlock = {};  /* Quelle → Zeitpunkt, ab dem sie wieder versucht wird */
  /* readsb-Format (adsb.fi, adsb.lol, airplanes.live) → einheitliche Liste */
  function parseReadsb(d) {
    var ac = d && (d.ac || d.aircraft);
    if (!Array.isArray(ac)) { throw new Error(T('unerwartete Antwort', 'unexpected answer')); }
    return ac.filter(function (a) { return a && a.lat != null && a.lon != null && a.hex; }).map(function (a) {
      var gnd = a.alt_baro === 'ground', alt = typeof a.alt_baro === 'number' ? a.alt_baro : (a.alt_geom || 0);
      return { hex: String(a.hex).replace('~', '').toLowerCase(), cs: callsign(a.flight), lat: a.lat, lon: a.lon,
        age: Math.min(30, a.seen_pos || 0), gnd: gnd, alt: gnd ? 0 : alt, gs: a.gs || 0, trk: a.track != null ? a.track : (a.true_heading || 0),
        vr: a.baro_rate != null ? a.baro_rate : (a.geom_rate || 0), sq: a.squawk, t: a.t || '', r: a.r || '', mil: !!(a.dbFlags & 1) };
    });
  }
  function parseOpenSky(d) {
    if (!d || typeof d.time !== 'number') { throw new Error(T('unerwartete Antwort', 'unexpected answer')); }
    return (d.states || []).filter(function (s) { return s && s[0] && s[5] != null && s[6] != null && !(s[4] && d.time - s[4] > 60); }).map(function (s) {
      var m = s[7] != null ? s[7] : s[13];
      return { hex: String(s[0]).toLowerCase(), cs: callsign(s[1]), lat: s[6], lon: s[5],
        age: Math.max(0, Math.min(30, Date.now() / 1000 - (s[3] || s[4] || Date.now() / 1000))), gnd: !!s[8],
        alt: s[8] ? 0 : Math.max(0, (m || 0) / 0.3048), gs: (s[9] || 0) * 1.943844, trk: s[10] || 0, vr: (s[11] || 0) * 196.85, sq: s[14] };
    });
  }
  /* nur Buchstaben und Ziffern: ohne gesetzte Flugnummer kommt „@@@@@@@@“, das gilt als kein Rufzeichen */
  function callsign(v) { return String(v || '').toUpperCase().replace(/[^A-Z0-9]/g, ''); }
  function errText(e) {
    return e && e.status ? 'HTTP ' + e.status : (e && e.name === 'AbortError' ? 'Timeout' : (e && e.parse ? e.message : T('gesperrt oder keine Verbindung', 'blocked or no connection')));
  }
  function getLive(src, c) {
    var ctl = window.AbortController ? new AbortController() : null, to = setTimeout(function () { if (ctl) { ctl.abort(); } }, 12000);
    var o = { headers: src.headers ? src.headers() : {} };
    if (ctl) { o.signal = ctl.signal; }
    return fetch(src.url(c), o).then(function (r) {
      if (!r.ok) { var e = new Error('HTTP ' + r.status); e.status = r.status; throw e; }
      return r.json().catch(function () { var e = new Error(T('keine JSON-Antwort', 'no JSON answer')); e.parse = true; throw e; });
    }).then(function (d) {
      try { return src.parse(d); } catch (x) { x.parse = true; throw x; }
    }).then(function (v) { clearTimeout(to); return v; }, function (e) { clearTimeout(to); throw e; });
  }
  var liveSkipLogged = {};
  function liveFetch() {
    if (!liveCtr) { return; }
    liveBusy = true; liveNext = Date.now() + LIVE_MS;
    var my = liveSeq, c = liveCtr, now = Date.now(), tried = [];
    var usable = LIVE_SRC.filter(function (s) { return !s.need || s.need(); });
    var order = usable.filter(function (s) { return !(liveBlock[s.id] > now); });
    if (!order.length) { order = usable.slice().sort(function (a, b) { return liveBlock[a.id] - liveBlock[b.id]; }).slice(0, 1); }
    LIVE_SRC.forEach(function (s) {
      if (s.need && !s.need()) { return; }
      if (order.indexOf(s) < 0 && liveSkipLogged[s.id] !== liveBlock[s.id]) {
        liveSkipLogged[s.id] = liveBlock[s.id];
        log('info', s.name, T('Pause bis ', 'paused until ') + hhmm(liveBlock[s.id]));
      }
    });
    (function next(i) {
      if (my !== liveSeq || !live) { if (my === liveSeq) { liveBusy = false; } return; }
      if (i >= order.length) { liveBusy = false; liveError(tried); return; }
      var src = order[i], t0 = Date.now();
      getLive(src, c).then(function (list) {
        if (my !== liveSeq || !live) { return; }
        log('ok', src.name, list.length + T(' Flugzeuge', ' aircraft') + ' (' + (Date.now() - t0) + ' ms)');
        liveBusy = false; liveApply(list, c, src);
      }, function (e) {
        /* nicht gefragt werden: 429 10 Minuten, gesperrt/keine Verbindung 30 Minuten, sonst 5 Minuten */
        var min = e && e.status === 429 ? 10 : e && (e.status || e.parse || e.name === 'AbortError') ? 5 : 30;
        liveBlock[src.id] = Date.now() + min * 60000;
        liveSkipLogged[src.id] = liveBlock[src.id];
        log('err', src.name, errText(e) + ' (' + (Date.now() - t0) + ' ms), ' + T('Pause ', 'pause ') + min + ' min');
        tried.push(src.name + ': ' + errText(e));
        next(i + 1);
      });
    })(0);
  }
  function liveError(tried) {
    liveFails++;
    liveCornerErr = true; liveCorner = 'LIVE ✕';
    liveNext = Date.now() + 60000;
    if (liveOk && liveFails >= 6) { liveOk = false; seed(); selKey = null; poll(); }  /* lange ohne Daten: zurück zur Simulation */
    liveMsg(liveOk ? 'stale' : 'fail', { e: tried.join('; ') });
    redraw();
  }
  function liveApply(list, c, src) {
    var kx = 111.32 * Math.cos(c.lat * Math.PI / 180), ky = 110.574;
    var byHex = {}, next = [];
    if (liveOk) { planes.forEach(function (p) { byHex[p.hex] = p; }); }
    list.forEach(function (a) {
      var r = a.trk * Math.PI / 180, km = a.gs * 1.852 / 3600 * a.age;
      var x = (a.lon - c.lon) * kx + Math.sin(r) * km, y = (a.lat - c.lat) * ky + Math.cos(r) * km;  /* von der Meldezeit bis jetzt weiterrechnen */
      var p = byHex[a.hex];
      if (!p) { p = { hex: a.hex, trail: [], x: x, y: y, ex: 0, ey: 0 }; }
      else {
        var ex = x - p.x, ey = y - p.y;
        if (Math.hypot(ex, ey) > 3) { p.x = x; p.y = y; p.ex = 0; p.ey = 0; p.trail = []; } else { p.ex = ex; p.ey = ey; }  /* kleine Korrektur gleitet */
      }
      if (p.cs !== a.cs) { p.rt = 0; p.al = p.o = p.d = p.oc = p.dc = undefined; }
      p.cs = a.cs; p.gnd = a.gnd; p.alt = a.alt; p.gs = a.gs; p.trk = a.trk; p.vr = a.vr; p.mil = a.mil;
      p.emg = a.sq === '7500' || a.sq === '7600' || a.sq === '7700';
      if (a.t || a.r) { p.t = a.t; p.r = a.r; p.ac = 2; }  /* Typ und Kennung schon geliefert */
      if (p.r === undefined) { p.r = ''; }
      next.push(p);
    });
    if (!liveOk) { liveOk = true; selKey = null; }
    planes = next; liveFails = 0; liveCornerErr = false; liveCorner = 'LIVE · ' + src.name;
    liveMsg('ok', { c: c.name || (c.lat.toFixed(2) + ', ' + c.lon.toFixed(2)), s: src.name });
    poll(); redraw();
  }
  function stored(n) { try { return (localStorage.getItem(KEY + n) || '').trim(); } catch (e) { return ''; } }
  function alKey() { return stored('alkey'); }
  function fr24Key() { return stored('fr24key'); }
  function hasRouteKey() { return !!(alKey() || fr24Key()); }
  /* Schlüssel geändert (Felder der Geräteseite): Routen neu fragen, airplanes.live gleich versuchen */
  function keysChanged() {
    paidRoutes = {}; liveBlock.apl = 0;
    if (live && liveCtr) { liveNext = 0; if (paused || !visible) { liveFetch(); } }
  }
  /* Route, Airline, Typ und Kennung des ausgewählten Flugzeugs; einmal pro Flugzeug.
     Reihenfolge wie am Gerät: Speicher -> (nur bei eigener Auswahl) AirLabs -> Flightradar24 -> adsbdb */
  var routeCache = {}, acCache = {}, paidRoutes = {}, placesP = null;
  function getJson(url) { return fetch(url).then(function (r) { if (r.status === 404) { return null; } if (!r.ok) { throw new Error(r.status); } return r.json(); }); }
  function svcJson(url, headers) {
    return fetch(url, { headers: headers || {} }).then(function (r) {
      if (!r.ok) { var e = new Error('HTTP ' + r.status); e.status = r.status; throw e; }
      return r.json();
    });
  }
  /* Flughäfen und Airlines aus tools/data/make_tables.py, nur geladen, wenn ein Dienst nur Codes liefert */
  function places() {
    return placesP || (placesP = fetch('../data/places.json').then(function (r) { return r.json(); }).then(function (pl) {
      pl.iata = {};
      Object.keys(pl.ap).forEach(function (k) { if (!pl.iata[pl.ap[k][0]]) { pl.iata[pl.ap[k][0]] = k; } });
      return pl;
    }).catch(function () { placesP = null; return { ap: {}, al: {}, iata: {} }; }));
  }
  function airport(pl, code) {
    code = (code || '').toUpperCase();
    var a = pl.ap[code] || pl.ap[pl.iata[code]];
    return a ? { c: a[0], city: a[1] } : { c: code, city: '' };
  }
  function savedRoutes() { try { return JSON.parse(localStorage.getItem(KEY + 'routes') || '{}'); } catch (e) { return {}; } }
  function savedRoute(cs) {
    var r = savedRoutes()[cs];
    return r && Date.now() - r.t < 30 * 864e5 ? r : null;
  }
  function saveRoute(cs, r) {
    var all = savedRoutes(), keys = Object.keys(all);
    if (keys.length >= 300) { keys.sort(function (a, b) { return all[a].t - all[b].t; }).slice(0, 60).forEach(function (k) { delete all[k]; }); }
    all[cs] = { o: r.o, oc: r.oc, d: r.d, dc: r.dc, al: r.al, src: r.src, t: Date.now() };
    try { localStorage.setItem(KEY + 'routes', JSON.stringify(all)); } catch (e) {}
  }
  function routeAirLabs(cs, k) {
    return svcJson('https://airlabs.co/api/v9/flight?flight_icao=' + encodeURIComponent(cs) + '&api_key=' + encodeURIComponent(k)).then(function (j) {
      if (j && j.error) { var e = new Error(j.error.message || j.error.code || 'error'); e.code = j.error.code; throw e; }
      var f = j && j.response; if (Array.isArray(f)) { f = f[0]; }
      var o = f && (f.dep_iata || f.dep_icao), d = f && (f.arr_iata || f.arr_icao);
      return o && d ? { o: o, d: d, al: f.airline_icao || '', src: 'AirLabs' } : null;
    });
  }
  function fr24Window() {
    var n = Date.now();
    return '&flight_datetime_from=' + new Date(n - 12 * 3600e3).toISOString().slice(0, 19) + '&flight_datetime_to=' + new Date(n + 2 * 3600e3).toISOString().slice(0, 19);
  }
  function routeFr24(cs, k) {
    return svcJson('https://fr24api.flightradar24.com/api/flight-summary/light?limit=5&sort=desc&callsigns=' + encodeURIComponent(cs) + fr24Window(),
      { 'Accept-Version': 'v1', 'Authorization': 'Bearer ' + k }).then(function (j) {
      var list = j && j.data || [], f = list[0];
      list.forEach(function (x) { if (x.flight_ended === false && f === list[0]) { f = x; } });
      var d = f && (f.dest_icao_actual || f.dest_icao);
      return f && f.orig_icao && d ? { o: f.orig_icao, d: d, al: f.painted_as || f.operating_as || '', src: 'Flightradar24' } : null;
    });
  }
  /* Codes in IATA umsetzen, Städte und Airline-Namen ergänzen */
  function completeRoute(r) {
    return places().then(function (pl) {
      var a = airport(pl, r.o), b = airport(pl, r.d);
      return { o: a.c, oc: a.city, d: b.c, dc: b.city, al: pl.al[(r.al || '').toUpperCase()] || r.al || '', src: r.src };
    });
  }
  function paidRoute(cs) {
    if (paidRoutes[cs]) { return paidRoutes[cs]; }
    var al = alKey(), fr = fr24Key();
    var chain = Promise.resolve(null);
    function svc(name, fn, key) {
      chain = chain.then(function (r) {
        return r || fn(cs, key).then(function (x) {
          if (window.DEMO_USE) { window.DEMO_USE(name); }
          log(x ? 'ok' : 'info', name, cs + ': ' + (x ? x.o + ' → ' + x.d : T('keine Route', 'no route')));
          return x;
        }, function (e) {
          log('err', name, cs + ': ' + (e instanceof TypeError ? T('keine Antwort (Browser-Sperre/CORS oder Netz)', 'no answer (browser block/CORS or network)') : e.message));
          return null;
        });
      });
    }
    if (al) { svc('AirLabs', routeAirLabs, al); }
    if (fr) { svc('Flightradar24', routeFr24, fr); }
    return (paidRoutes[cs] = chain.then(function (r) {
      if (!r) { return null; }
      return completeRoute(r).then(function (c) { saveRoute(cs, c); return c; });
    }));
  }
  function freeRoute(cs) {
    return routeCache[cs] || (routeCache[cs] = getJson('https://api.adsbdb.com/v0/callsign/' + encodeURIComponent(cs)).then(function (j) {
      var f = j && j.response && j.response.flightroute;
      if (!f || !f.origin || !f.destination) { log('info', 'adsbdb', cs + ': ' + T('Route unbekannt', 'route unknown')); return null; }
      log('ok', 'adsbdb', cs + ': ' + (f.origin.iata_code || f.origin.icao_code) + ' → ' + (f.destination.iata_code || f.destination.icao_code));
      return { al: f.airline && f.airline.name || '',
        o: f.origin.iata_code || f.origin.icao_code, oc: f.origin.municipality || f.origin.name || '',
        d: f.destination.iata_code || f.destination.icao_code, dc: f.destination.municipality || f.destination.name || '', src: 'adsbdb' };
    }).catch(function (e) { log('err', 'adsbdb', cs + ': ' + errText(e)); delete routeCache[cs]; return null; }));
  }
  function applyRoute(p, cs, r) {
    p.rt = 2;
    if (r && p.cs === cs) { p.al = r.al || p.al || ''; p.o = r.o; p.oc = r.oc || ''; p.d = r.d; p.dc = r.dc || ''; }
    announce(); redraw();
  }
  function enrich(p, manual) {
    var cs = p.cs;
    if (cs && !p.rt) {
      p.rt = 1;
      var c = savedRoute(cs), useKeys = manual && hasRouteKey();
      if (c) { log('info', T('Speicher', 'memory'), cs + ': ' + c.o + ' → ' + c.d + ' (' + (c.src || '?') + ')'); }
      if (useKeys) { p.paid = true; }
      var pr = c ? Promise.resolve(c) : useKeys ? paidRoute(cs).then(function (r) { return r || freeRoute(cs); }) : freeRoute(cs);
      pr.then(function (r) { applyRoute(p, cs, r); });
    } else if (cs && manual && p.rt === 2 && !p.o && !p.paid && hasRouteKey()) {
      /* vorher nur kostenlos gesucht und nichts gefunden: jetzt einmal die Dienste mit Schlüssel */
      p.paid = true; p.rt = 1; redraw();
      paidRoute(cs).then(function (r) { applyRoute(p, cs, r); });
    }
    if (p.hex && !p.ac) {
      p.ac = 1;
      var hx = p.hex;
      var pa = acCache[hx] || (acCache[hx] = getJson('https://api.adsbdb.com/v0/aircraft/' + hx).then(function (j) {
        return j && j.response && j.response.aircraft || null;
      }).catch(function () { delete acCache[hx]; return null; }));
      pa.then(function (a) {
        p.ac = 2;
        if (a) { p.t = a.icao_type || a.type || ''; p.r = a.registration || ''; }
        redraw();
      });
    }
  }
  bLive.addEventListener('click', function () { if (live) { liveStop(); } else { liveStart(); } });
  liveUi();


  /* Design „Automatisch“: hell bei Tag, nach dem Sonnenstand am Standort (wie sunElevationDeg in main.cpp) */
  function sunElevation(t, lat, lon) {
    var k = Math.PI / 180, d = (t / 1000 - 946728000) / 86400, g = (357.529 + 0.98560028 * d) * k, qq = 280.459 + 0.98564736 * d;
    var l = (qq + 1.915 * Math.sin(g) + 0.020 * Math.sin(2 * g)) * k, e = (23.439 - 0.00000036 * d) * k;
    var ra = Math.atan2(Math.cos(e) * Math.sin(l), Math.cos(l)), dec = Math.asin(Math.sin(e) * Math.sin(l));
    var gmst = ((18.697374558 + 24.06570982441908 * d) % 24) * 15 * k, ha = gmst + lon * k - ra;
    return Math.asin(Math.sin(lat * k) * Math.sin(dec) + Math.cos(lat * k) * Math.cos(dec) * Math.cos(ha)) / k;
  }
  function applyTheme() {
    var light = themeSet === 1 || (themeSet === 2 && center && sunElevation(Date.now(), center.lat, center.lon) > -3);
    C = light ? LIGHT : DARK;
  }
  setInterval(function () { if (themeSet === 2) { applyTheme(); redraw(); } }, 30000);

  /* Schnittstelle für mock-api.js: Einstellungen übernehmen, Status liefern */
  function rescale(f) {
    planes.forEach(function (p) {
      p.x *= f; p.y *= f; if (p.px !== undefined) { p.px *= f; p.py *= f; }
      p.trail.forEach(function (t) { t[0] *= f; t[1] *= f; });
    });
  }
  window.SIM = {
    apply: function (s) {
      var old = rangeKm();
      units = +s.units; flip = !!s.flip; smooth = +s.motion === 1; auto = !!s.cycle; themeSet = +s.theme;
      if (!(live && liveOk) && rangeKm() !== old) { rescale(rangeKm() / old); }
      var c = { lat: +s.lat, lon: +s.lon, name: '' }, moved = !center || c.lat !== center.lat || c.lon !== center.lon;
      center = c;
      msgUntil = s.ap ? Infinity : (msgUntil === Infinity ? 0 : msgUntil);
      applyTheme();
      if (moved && live) { liveSeq++; liveBusy = false; if (liveOk) { liveOk = false; seed(); selKey = null; } liveStart(); }
      poll(); redraw();
    },
    keysChanged: keysChanged,
    status: function () {
      var lv = live && liveOk;
      return { src: lv ? liveCorner.replace(/^LIVE · /, '') : T('Simulation', 'simulation'),
        live: lv, shown: inRangeCount(), total: list.length, poll: lv ? LIVE_MS / 1000 : POLL / 1000 };
    }
  };

  q('#langSel').addEventListener('change', function () { liveUi(); redraw(); });

  // Nur animieren, wenn sichtbar
  if ('IntersectionObserver' in window) {
    new IntersectionObserver(function (es) { visible = es[0].isIntersecting; schedule(); }).observe(cv);
  }
  document.addEventListener('visibilitychange', schedule);
  if ('ResizeObserver' in window) { new ResizeObserver(resize).observe(cv); } else { window.addEventListener('resize', resize); }
  if (document.fonts && document.fonts.ready) { document.fonts.ready.then(redraw); }

  if (window.DEMO_STATE) { window.SIM.apply(window.DEMO_STATE()); }
  seed(); poll(); resize(); schedule();
})();
