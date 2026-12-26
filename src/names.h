// Name im Heimnetz, auch für mehrere gleiche Boards im selben WLAN. In allen ESP-Projekten dieselbe Datei.
//   - Jedes Board heißt <Name>-1, <Name>-2 … Das erste nimmt die 1, das nächste die 2. Die Nummer wird
//     gespeichert und bleibt gleich, solange sie kein anderes Board benutzt.
//   - Das Board mit der kleinsten Nummer hört zusätzlich auf <Name>.local. Fällt es aus, übernimmt das nächste.
//   - Die Boards finden sich über den mDNS-Dienst _esp-board._tcp (TXT: n = Nummer, base = Name).
// Läuft in einem eigenen Task, Abfragen dauern 1 bis 3 s. Verfahren aus der Oszilloskop-Uhr (MIT, gleicher Autor).
#pragma once
#include <Arduino.h>

namespace names {
void   begin(const char* fallback);    // Vorgabe, wenn kein eigener Name gespeichert ist
void   enable(bool on);                // false = im Heimnetz nicht melden
bool   valid(const String& name);      // 1 bis 32 Zeichen: Buchstaben, Ziffern, Bindestrich in der Mitte
bool   set(const String& name);        // speichern, wirkt sofort; false = ungültig
void   erase();                        // Name und Nummer vergessen (Werkszustand, danach neu starten)
String base();                         // "formelregen"
String host();                         // "formelregen-2"; solange keine Nummer feststeht: base()
String json();                         // "base":"…","host":"…","boards":[["formelregen-1","192.168.178.20"],…] (die anderen)
}
