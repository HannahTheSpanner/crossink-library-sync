#pragma once

#include <cstddef>

// Applies the Hostname setting (System > Device > Hostname) to the network
// stack. With the setting empty, the reader keeps CrossInk's defaults:
// "CrossPoint-Reader-<MAC>" in the router and crosspoint.local for mDNS.
namespace DeviceHostname {

// Sets the DHCP hostname for the next station connection. Call after
// WiFi.mode(WIFI_STA) and before WiFi.begin().
void applyStationHostname();

// The mDNS name, without ".local". Writes into out and returns it.
const char* mdnsName(char* out, size_t capacity);

}  // namespace DeviceHostname
