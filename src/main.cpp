#include <Arduino.h>
#include <ArduinoOTA.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>

#include "display_oled.h"
#include "victron_ble.h"
#include "web_dashboard.h"

namespace {

constexpr char DEFAULT_VICTRON_MAC[] = ""; // Configure via Web UI (12-char hex MAC)
constexpr char DEFAULT_VICTRON_KEY[] = ""; // Configure via Web UI (32-char Instant Readout AES key)
constexpr char AP_SSID[] = "ESP32-Victron";

Preferences g_prefs;
WebServer g_server(80);
DNSServer g_dnsServer;
AppConfig g_config;
bool g_apMode = false;
bool g_otaActive = false;

void loadConfig() {
    g_prefs.begin("victron-cfg", true);
    g_config.wifiSsid = g_prefs.getString("ssid", "");
    g_config.wifiPass = g_prefs.getString("pass", "");
    g_config.victronMac = g_prefs.getString("mac", DEFAULT_VICTRON_MAC);
    g_config.victronKey = g_prefs.getString("key", DEFAULT_VICTRON_KEY);
    g_prefs.end();
}

void saveConfig(const AppConfig& cfg) {
    g_prefs.begin("victron-cfg", false);
    g_prefs.putString("ssid", cfg.wifiSsid);
    g_prefs.putString("pass", cfg.wifiPass);
    g_prefs.putString("mac", cfg.victronMac);
    g_prefs.putString("key", cfg.victronKey);
    g_prefs.end();
}

void setupWifi() {
    if (!g_config.wifiSsid.isEmpty()) {
        Serial.printf("[WiFi] Connecting to %s", g_config.wifiSsid.c_str());
        WiFi.mode(WIFI_STA);
        WiFi.begin(g_config.wifiSsid.c_str(), g_config.wifiPass.c_str());

        uint32_t start = millis();
        while (WiFi.status() != WL_CONNECTED && (millis() - start) < 15000) {
            delay(300);
            Serial.print(".");
        }
        Serial.println();

        if (WiFi.status() == WL_CONNECTED) {
            WiFi.setSleep(WIFI_PS_MIN_MODEM);
            WiFi.setTxPower(WIFI_POWER_11dBm);
            Serial.printf("[WiFi] Connected! IP: %s\n", WiFi.localIP().toString().c_str());
            if (MDNS.begin("victron")) {
                Serial.println("[mDNS] http://victron.local");
            }
            ArduinoOTA.setHostname("victron");
            ArduinoOTA.onStart([]() {
                g_otaActive = true;
                WiFi.setSleep(false);
                victronBlePause();
                Serial.println("[OTA] Update started...");
            });
            ArduinoOTA.onEnd([]() {
                Serial.println("\n[OTA] Update complete, rebooting...");
            });
            ArduinoOTA.onError([](ota_error_t err) {
                g_otaActive = false;
                Serial.printf("[OTA] Error[%u]\n", err);
            });
            ArduinoOTA.begin();
            Serial.println("[OTA] Ready for wireless uploads");
            return;
        }
        Serial.println("[WiFi] Connection failed, starting AP fallback...");
    }

    g_apMode = true;
    WiFi.mode(WIFI_AP);
    WiFi.setTxPower(WIFI_POWER_11dBm);
    WiFi.softAP(AP_SSID);
    delay(100);
    IPAddress apIp = WiFi.softAPIP();
    g_dnsServer.start(53, "*", apIp);
    Serial.printf("[WiFi] AP '%s' started. Open http://%s\n", AP_SSID, apIp.toString().c_str());
}

} // namespace

void setup() {
    setCpuFrequencyMhz(80);
    Serial.begin(115200);
    delay(1000);
    Serial.println("\n=== ESP32-C3 Victron SmartSolar Dashboard (80MHz Eco) ===");

    loadConfig();
    setupWifi();
    victronBleInit(g_config.victronMac, g_config.victronKey);
    oledInit();
    webDashboardInit(g_server, g_config, saveConfig);

    Serial.println("[Web] Dashboard server running on port 80");
}

void loop() {
    if (g_apMode) {
        g_dnsServer.processNextRequest();
    } else {
        ArduinoOTA.handle();
    }
    g_server.handleClient();
    victronBleLoop();

    static uint32_t lastOledMs = 0;
    if (!g_otaActive && millis() - lastOledMs >= 400) {
        lastOledMs = millis();
        oledUpdate(victronBleGetData());
    }

    // Yield to FreeRTOS idle so the CPU enters WFI sleep between events
    if (!g_otaActive) {
        delay(15);
    }
}
