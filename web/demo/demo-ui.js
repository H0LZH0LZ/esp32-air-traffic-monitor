/* Demo-Bedienung (wird von tools/gen_demo.py nach dem Skript der Seite eingefügt):
   „Mein Standort“, Setup-WLAN simulieren, Demo zurücksetzen. BOOT, KEY und Live bindet radar-sim.js.
   Die Knöpfe „WLAN auswählen“ und „Einrichtung beenden“ führen am Gerät zu den Seiten der
   WLAN-Bibliothek; in der Demo gibt es dafür nur eine Meldung. */
(function () {
  'use strict';
  var $d = function (id) { return document.getElementById(id); };
  function ap() { $d('demoAp').textContent = window.DEMO_AP() ? T('Heimnetz simulieren', 'Simulate home network') : T('Setup-WLAN simulieren', 'Simulate setup Wi-Fi'); }
  $d('demoAp').addEventListener('click', function () { window.DEMO_AP(!window.DEMO_AP()); load(); ap(); });
  $d('demoReset').addEventListener('click', function () {
    if (!confirm(T('Einstellungen und eingetragene Schlüssel der Demo löschen?', 'Delete the demo settings and the keys entered?'))) { return; }
    window.DEMO_RESET(); load(); ap(); note(true, T('Demo zurückgesetzt', 'Demo reset'));
  });
  /* Standort des Browsers als Mittelpunkt (wie Breitengrad/Längengrad eintragen) */
  $d('dLoc').addEventListener('click', function () {
    if (!navigator.geolocation) { note(false, T('Dieser Browser kann den Standort nicht ermitteln.', 'This browser cannot determine the location.')); return; }
    note(true, T('Standort wird ermittelt …', 'Locating …'));
    navigator.geolocation.getCurrentPosition(function (p) {
      var c = p.coords;
      $('lat').value = c.latitude.toFixed(5); $('lon').value = c.longitude.toFixed(5);
      send({ lat: c.latitude.toFixed(5), lon: c.longitude.toFixed(5) });
    }, function (e) {
      note(false, e.code === 1 ? T('Ortung blockiert – bitte unten einen Ort suchen.', 'Location blocked – please search for a place below.')
        : T('Standort nicht verfügbar – bitte unten einen Ort suchen.', 'Location unavailable – please search for a place below.'));
    }, { enableHighAccuracy: false, timeout: 15000, maximumAge: 600000 });
  });
  ['wifiBtn', 'exitBtn'].forEach(function (id) {
    $d(id).addEventListener('click', function (e) {
      e.stopImmediatePropagation();
      note(true, T('Am Gerät öffnet sich hier die WLAN-Auswahl.', 'On the device this opens the Wi-Fi selection.'));
    }, true);
  });
  langSel.addEventListener('change', ap);
  ap();
})();
