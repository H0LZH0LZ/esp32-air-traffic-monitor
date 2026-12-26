// Saved Wi-Fi networks (like the oscilloscope clock): up to kMaxNets networks, chosen and
// saved on the device's web page. The device joins the strongest one in range.
// Passwords never leave the device: the page only gets the network names.
#pragma once

#include <Arduino.h>

namespace nets {

constexpr int kMaxNets = 8;

void load();
int count();
const char* ssid(int i);
/** Adds or replaces a network. False if the list is full or the input is invalid. */
bool add(const char* ssid, const char* pass);
bool remove(const char* ssid);
/** Scans and joins the strongest saved network in range (blocks, about 3 s plus up to
 *  15 s per network tried). Without saved networks it tries the network the Wi-Fi chip
 *  last used (earlier firmware) and saves it on success. */
bool connectBest();
/** Forgets all networks, also the one the Wi-Fi chip stored itself. Restart afterwards. */
void eraseAll();

}  // namespace nets
