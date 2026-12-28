/* Macht die gemalten Tasten BOOT und KEY am gezeichneten T-Display-S3 bedienbar. In allen Projekten dieselbe Datei:
   Änderungen in alle übernehmen. Benutzt von Projektseite und Demo, nicht vom Gerät (dort ist kein Board gezeichnet).

     boardKeys(bild, { boot: ziel, key: ziel, text: {...}, live: {...} })
       bild   Element (oder Auswahl), das genau so groß ist wie das gezeichnete Board; bei mehreren zählt das sichtbare
       ziel   Funktion (lang) oder Knopf, der den Druck samt langem Halten weitergereicht bekommt; fehlt sie, gibt es die Taste nicht
       text   { boot: [deutsch, englisch, …], key: […] } für die zwei Zeilen unter dem Board
       live   { src, werte }: lässt die Demo im Board laufen; boot und key sind dann Auswahlen in der Demo
     boardKeys.demo(bild, boot, key)
       Demo-Seite: die Knöpfe unter der Anzeige werden zu zwei Textzeilen, gedrückt wird am Board */
(function () {
  var LANG = ['de', 'en', 'es'], calm = matchMedia('(prefers-reduced-motion: reduce)');
  var style = document.createElement('style');
  style.textContent =
    '.bk{position:absolute;pointer-events:none;z-index:3}' +
    '.bk button{position:absolute;left:88%;width:12%;height:34%;min-width:0;min-height:0;margin:0;padding:0;border:0;background:none;box-shadow:none;cursor:pointer;pointer-events:auto;touch-action:manipulation;-webkit-touch-callout:none;-webkit-user-select:none;user-select:none}' +
    '.bk .bk-key{top:0}.bk .bk-boot{bottom:0}' +
    '.bk button::after{content:"";position:absolute;left:50%;top:45%;width:46%;height:47%;border-radius:4px;transform:translate(-50%,-50%)}.bk .bk-boot::after{top:54%}' +
    '.bk button:hover{background:none}.bk button:hover::after,.bk button:focus-visible::after{box-shadow:0 0 0 3px var(--acc,#888)}.bk button:focus-visible{outline:none}.bk button:active::after{background:rgba(0,0,0,.35)}' +
    '.bk iframe{position:absolute;left:10.92%;top:7.63%;width:66.22%;height:83.38%;border:0;background:#000;opacity:0;transition:opacity .3s}.bk iframe.on{opacity:1}' +
    '.bk-text{margin:6px 0 0!important;font-size:13px!important;line-height:1.5!important;text-align:center!important;color:var(--mute,inherit)!important}.bk-text>span{display:none!important}html[lang=de] .bk-text>[data-l=de],html[lang=en] .bk-text>[data-l=en],html[lang=es] .bk-text>[data-l=es]{display:block!important}.bk-text b{display:inline!important;margin:0!important;font-size:inherit!important;font-weight:600!important;color:var(--fg,inherit)!important}' +
    /* Knöpfe der Demo als Textzeile */
    'button.bk-line{grid-column:1/-1!important;flex:0 0 100%!important;display:block!important;width:100%!important;max-width:none!important;min-height:0!important;margin:0!important;padding:0!important;border:0!important;background:none!important;box-shadow:none!important;font-size:13px!important;line-height:1.5!important;font-weight:400!important;text-align:center!important;color:var(--mute)!important;pointer-events:none!important;opacity:1!important}' +
    'button.bk-line *{display:inline!important;margin:0!important;font:inherit!important;color:inherit!important;letter-spacing:inherit!important}button.bk-line b{font-weight:600!important;color:var(--fg)!important}button.bk-line b+*{margin-left:.35em!important}';
  document.head.appendChild(style);

  function send(t, types) {
    var w = t.ownerDocument.defaultView;
    types.forEach(function (n) { t.dispatchEvent(new w[/^pointer/.test(n) ? 'PointerEvent' : 'MouseEvent'](n, { bubbles: true, cancelable: true, pointerId: 1, isPrimary: true, button: 0 })); });
  }

  window.boardKeys = function (bild, o) {
    var all = typeof bild === 'string' ? [].slice.call(document.querySelectorAll(bild)) : [bild];
    if (!all.length) { return null; }
    var inside = !!all[0].querySelector('canvas'), home = inside ? all[0] : all[0].parentElement;
    if (getComputedStyle(home).position === 'static') { home.style.position = 'relative'; }
    var box = document.createElement('div'), frame = null;
    box.className = 'bk';
    home.appendChild(box);
    function place() {
      if (inside) { box.style.inset = '0'; return; }
      var e = all.filter(function (x) { return x.offsetWidth; })[0];
      box.hidden = !e;
      if (e) { ['left', 'top', 'width', 'height'].forEach(function (k) { box.style[k] = e['offset' + k[0].toUpperCase() + k.slice(1)] + 'px'; }); }
    }
    place();
    if (window.ResizeObserver && !inside) { var ro = new ResizeObserver(place); all.concat(home).forEach(function (e) { ro.observe(e); }); }
    addEventListener('resize', place);
    addEventListener('load', place);

    function target(k) {
      var t = o[k];
      if (o.live) { return frame && frame.contentDocument && frame.contentDocument.querySelector(t); }
      return t;
    }
    ['key', 'boot'].forEach(function (k) {
      if (!o[k]) { return; }
      var b = document.createElement('button'), timer = 0, done = true;
      b.type = 'button'; b.className = 'bk-' + k; b.title = k.toUpperCase();
      b.setAttribute('aria-label', k.toUpperCase() + (o.text ? ': ' + (o.text[k][Math.max(0, LANG.indexOf(document.documentElement.lang))] || '') : ''));
      function down() {
        var t = target(k);
        done = false;
        if (typeof t === 'function') { timer = setTimeout(function () { done = true; t(true); }, 700); } else if (t) { send(t, ['pointerdown', 'mousedown']); }
      }
      function up(ok) {
        var t = target(k);
        clearTimeout(timer);
        if (done) { return; }
        done = true;
        if (typeof t === 'function') { if (ok) { t(false); } } else if (t) { send(t, ok ? ['pointerup', 'mouseup', 'click'] : ['pointercancel', 'pointerleave', 'mouseleave']); }
      }
      // stopPropagation: Ein Druck auf die Taste soll nicht als Wischen der Anzeige gelten
      b.addEventListener('pointerdown', function (e) { e.stopPropagation(); if (e.button) { return; } if (o.live) { start(); } try { b.setPointerCapture(e.pointerId); } catch (x) {} down(); });
      b.addEventListener('pointerup', function () { up(true); });
      b.addEventListener('pointercancel', function () { up(false); });
      b.addEventListener('contextmenu', function (e) { e.preventDefault(); });
      b.addEventListener('click', function (e) { e.stopPropagation(); if (!e.detail) { down(); up(true); } });   // Tastatur
      box.appendChild(b);
    });

    if (o.text) {
      var p = document.createElement('p');
      p.className = 'bk-text';
      ['boot', 'key'].forEach(function (k) {
        o.text[k].forEach(function (s, i) { var l = document.createElement('span'); l.setAttribute('data-l', LANG[i]); l.innerHTML = '<b>' + k.toUpperCase() + '</b> '; l.appendChild(document.createTextNode(s)); p.appendChild(l); });
      });
      if (inside) { home.insertAdjacentElement('afterend', p); } else { all[all.length - 1].insertAdjacentElement('afterend', p); }
    }

    // Die Demo im Board: Sie liegt auf derselben Adresse, darum lässt sich alles außer ihrem Display ausblenden
    function start() {
      if (frame) { return; }
      var f = frame = document.createElement('iframe'), sel = '#lcd';
      f.title = 'Demo'; f.tabIndex = -1;
      f.src = o.live.src + (o.live.src.indexOf('?') < 0 ? '?' : '&') + 'lang=' + document.documentElement.lang;
      f.onload = function () {
        var d = null;
        try { d = f.contentDocument; } catch (e) {}
        if (!d || !d.querySelector(sel)) { stop(); o.live.aus = true; return; }   // nicht erreichbar: das Bild bleibt stehen
        var c = d.createElement('style');
        c.textContent = 'html,body{overflow:hidden!important;background:#000!important}body *{visibility:hidden!important}' + sel +
          '{visibility:visible!important;position:fixed!important;inset:0!important;width:100vw!important;height:100vh!important;max-width:none!important;max-height:none!important;margin:0!important;padding:0!important;border:0!important;border-radius:0!important;background:#000!important;z-index:99999!important}' +
          'body :has(' + sel + '){transform:none!important;filter:none!important;contain:none!important;overflow:visible!important;backdrop-filter:none!important}';
        d.head.appendChild(c);
        if (o.live.werte) { f.contentWindow.fetch('/api/config', { method: 'POST', body: new f.contentWindow.URLSearchParams(o.live.werte) }); }
        setTimeout(function () { f.classList.add('on'); }, 700);
      };
      box.insertBefore(f, box.firstChild);
    }
    function stop() { if (frame) { frame.remove(); frame = null; } }
    if (o.live && window.IntersectionObserver) {
      var seen = false;
      new IntersectionObserver(function (es) { seen = es[es.length - 1].isIntersecting; if (!seen) { stop(); } else if (!calm.matches && !o.live.aus) { start(); } }, { rootMargin: '150px 0px' }).observe(box);
      new MutationObserver(function () { if (frame) { stop(); if (seen) { start(); } } place(); }).observe(document.documentElement, { attributes: true, attributeFilter: ['lang'] });
    }
    return box;
  };

  window.boardKeys.demo = function (bild, boot, key) {
    var o = {};
    [['boot', boot], ['key', key]].forEach(function (x) {
      var b = x[1] && document.querySelector(x[1]);
      if (!b) { return; }
      o[x[0]] = b;
      if (b.firstChild && b.firstChild.nodeType === 3 && b.children.length) { var n = document.createElement('b'); n.textContent = b.firstChild.data.trim(); b.replaceChild(n, b.firstChild); }
      b.classList.add('bk-line'); b.tabIndex = -1; b.setAttribute('aria-hidden', 'true');
      if (b.parentElement.children.length < 3) { b.parentElement.style.display = 'block'; } else { b.parentElement.style.flexWrap = 'wrap'; }
    });
    return window.boardKeys(bild, o);
  };
})();
