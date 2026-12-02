#pragma once

#include <Arduino.h>
#include <WebServer.h>

struct AppConfig {
    String wifiSsid;
    String wifiPass;
    String victronMac;
    String victronKey;
};

using SaveConfigCallback = void (*)(const AppConfig& newConfig);

/**
 * Register HTTP routes (/, /api/data, /api/config) on the WebServer.
 */
void webDashboardInit(WebServer& server, AppConfig& config, SaveConfigCallback onSave);
