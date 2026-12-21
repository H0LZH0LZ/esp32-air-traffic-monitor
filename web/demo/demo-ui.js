/* Demo-Hinweis unter dem Displaybild: Setup-WLAN simulieren, Demo zurücksetzen.
   Die Knöpfe "WLAN auswählen" und "Einrichtung beenden" führen am Gerät zu den Seiten
   der WLAN-Bibliothek; in der Demo gibt es dafür nur eine Meldung. */
(function () {
  'use strict';
  function ap() { var b = document.getElementById('demoAp'); b.textContent = window.DEMO_AP() ? T('Heimnetz simulieren', 'Simulate home network') : T('Setup-WLAN simulieren', 'Simulate setup Wi-Fi'); }
  document.getElementById('demoAp').addEventListener('click', function () { window.DEMO_AP(!window.DEMO_AP()); load(); ap(); });
  document.getElementById('demoReset').addEventListener('click', function () {
    window.DEMO_RESET(); load(); ap(); note(true, T('Demo zurückgesetzt', 'Demo reset'));
  });
  ['wifiBtn', 'exitBtn'].forEach(function (id) {
    document.getElementById(id).addEventListener('click', function (e) {
      e.stopImmediatePropagation();
      note(true, T('Am Gerät öffnet sich hier die WLAN-Auswahl.', 'On the device this opens the Wi-Fi selection.'));
    }, true);
  });
  langSel.addEventListener('change', ap);
  ap();
})();
