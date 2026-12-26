#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_mac.h>
#include "Pair.h"

namespace bug {
constexpr uint8_t Channel = 6;
inline bool radio(const uint8_t *local, const uint8_t *remote) {
  WiFi.persistent(false);
  if (esp_iface_mac_addr_set(local, ESP_MAC_WIFI_STA) != ESP_OK) return false;
  if (!WiFi.mode(WIFI_STA)) return false;
  for (unsigned i = 0; i < 100 && !WiFi.STA.started(); ++i) delay(10);
  if (!WiFi.STA.started()) return false;
  uint8_t actual[6]{};
  if (esp_wifi_get_mac(WIFI_IF_STA, actual) != ESP_OK || memcmp(actual, local, 6)) return false;
  if (esp_wifi_set_channel(Channel, WIFI_SECOND_CHAN_NONE) != ESP_OK ||
      esp_now_init() != ESP_OK || esp_now_set_pmk(PMK) != ESP_OK) return false;
  esp_now_peer_info_t peer{};
  memcpy(peer.peer_addr, remote, 6);
  memcpy(peer.lmk, LMK, 16);
  peer.channel = Channel;
  peer.ifidx = WIFI_IF_STA;
  peer.encrypt = true;
  return esp_now_add_peer(&peer) == ESP_OK;
}
}  // namespace bug
