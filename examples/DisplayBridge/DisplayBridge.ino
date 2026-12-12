// Bench example: the board hosts the settings page and connects to the dial.
// For a vehicle integration, call xiaote::observeCan() from your CAN RX task.
#include <Arduino.h>
#include <BLEDevice.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_random.h>
#include <Xiaote.h>
#include "Panel.generated.h"  // Run "make panel" once in the repository root.

WebServer server(80);
char passphrase[25];
bool serving = false;

unsigned otherConnections() {
  // This standalone demo has no phone service or other BLE clients.
  return 0;
}

bool authorize(WebServer &request) {
  if (request.authenticate("xiaote", passphrase)) return true;
  request.sendHeader("WWW-Authenticate", "Basic realm=\"Xiaote display\"");
  return false;
}

void setup() {
  Serial.begin(115200);
  if (!xiaote::begin(otherConnections)) {
    Serial.println("Cannot start the Xiaote worker.");
    return;
  }
  if (!BLEDevice::init("Xiaote Bridge")) {
    Serial.println("Check the ESP-Hosted BLE controller.");
    return;
  }
  xiaote::onHostReady();
  if (!WiFi.mode(WIFI_AP)) {
    Serial.println("Cannot start Wi-Fi.");
    return;
  }

  // Local bench only. A fresh random password is printed to USB at startup.
  uint8_t randomBytes[12];
  esp_fill_random(randomBytes, sizeof(randomBytes));
  for (size_t i = 0; i < sizeof(randomBytes); ++i) {
    snprintf(passphrase + 2 * i, 3, "%02x", unsigned(randomBytes[i]));
  }
  if (!WiFi.softAP("Xiaote-Display", passphrase) ||
      !xiaote::registerWeb(server, authorize, xiaotePage)) {
    Serial.println("Cannot start the settings page.");
    return;
  }
  server.begin();
  serving = true;
  Serial.printf("Wi-Fi: Xiaote-Display, web user: xiaote, Wi-Fi and web password: %s\n", passphrase);
  Serial.printf("Open http://%s/xiaote\n", WiFi.softAPIP().toString().c_str());
}

void loop() {
  if (serving) server.handleClient();
  delay(2);
}
