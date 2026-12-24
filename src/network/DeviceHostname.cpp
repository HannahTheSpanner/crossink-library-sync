#include "DeviceHostname.h"

#include <Logging.h>
#include <WiFi.h>
#ifndef SIMULATOR
#include <esp_mac.h>
#endif

#include <cstdio>

#include "CrossPointSettings.h"
#include "util/NetworkHostname.h"

static_assert(sizeof(CrossPointSettings::networkHostname) == NetworkHostname::kMaxLength + 1,
              "Hostname setting must hold exactly one maximum-length name");

namespace DeviceHostname {

void applyStationHostname() {
  char hostname[NetworkHostname::kMaxLength + 1];
  if (NetworkHostname::sanitise(SETTINGS.networkHostname, hostname, sizeof(hostname))) {
    WiFi.setHostname(hostname);
    return;
  }

  // Default: routers show "CrossPoint-Reader-AABBCCDDEEFF" instead of
  // "esp32-XXXXXXXXXXXX". The station may be stopped after
  // disconnect(true, true), so read the hardware address directly rather than
  // depending on an active WiFi interface.
  uint8_t mac[6] = {};
#ifndef SIMULATOR
  const bool macRead = esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK;
#else
  WiFi.macAddress(mac);
  const bool macRead = true;
#endif
  if (!macRead) {
    LOG_ERR("WIFI", "Failed to read station MAC for hostname");
    return;
  }
  snprintf(hostname, sizeof(hostname), "CrossPoint-Reader-%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3],
           mac[4], mac[5]);
  WiFi.setHostname(hostname);
}

const char* mdnsName(char* out, const size_t capacity) {
  if (!NetworkHostname::sanitise(SETTINGS.networkHostname, out, capacity)) {
    snprintf(out, capacity, "%s", NetworkHostname::kDefaultMdnsName);
  }
  return out;
}

}  // namespace DeviceHostname
