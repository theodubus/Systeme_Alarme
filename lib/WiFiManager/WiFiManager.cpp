#include "WiFiManager.h"
#include "../WiFiServer/WiFiConfig.h"
#include <WiFi.h>
#include <Arduino.h>

static bool wasConnected = false;

void setupWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.persistent(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.println("[WiFi] Connexion en cours (non bloquant)...");
}

void handleWiFi() {
  bool connected = (WiFi.status() == WL_CONNECTED);

  if (connected && !wasConnected) {
    Serial.print("[WiFi] Connecte ! IP: ");
    Serial.println(WiFi.localIP());
  } else if (!connected && wasConnected) {
    Serial.println("[WiFi] Deconnecte, reconnexion auto...");
  }

  wasConnected = connected;
}

bool isWiFiConnected() {
  return WiFi.status() == WL_CONNECTED;
}
