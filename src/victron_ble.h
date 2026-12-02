#pragma once

#include <Arduino.h>

/**
 * Decoded live telemetry from a Victron Energy SmartSolar MPPT (Record Type 0x01).
 */
struct VictronData {
    bool valid = false;
    uint16_t modelId = 0;
    uint8_t deviceState = 0xFF;
    uint8_t chargerError = 0xFF;
    float batteryVoltage = NAN;   // V
    float batteryCurrent = NAN;   // A
    uint16_t solarPower = 0xFFFF; // W
    uint16_t yieldTodayWh = 0xFFFF; // Wh
    float loadCurrent = NAN;      // A
    float loadWhToday = 0.0f;     // Wh (integrated from load power)
    int rssi = 0;
    uint32_t lastUpdateMs = 0;
    uint32_t packetCount = 0;
};

/**
 * Initialize NimBLE scanner and configure target MAC address & 16-byte AES key.
 * @param macHex 12-char hex MAC (e.g. "aabbccddeeff") or colon-separated
 * @param keyHex 32-char hex AES-128 key from VictronConnect Instant Readout
 */
void victronBleInit(const String& macHex, const String& keyHex);

/**
 * Update target MAC and AES key at runtime.
 */
void victronBleSetConfig(const String& macHex, const String& keyHex);

/**
 * Must be called periodically in loop() to keep continuous BLE scanning active.
 */
void victronBleLoop();

/**
 * Pause BLE scanning (e.g. during OTA firmware updates).
 */
void victronBlePause();

/**
 * Thread-safe copy of the latest decoded Victron telemetry.
 */
VictronData victronBleGetData();

/**
 * Reset the daily integrated load Wh counter to 0.
 */
void victronResetLoadWh();

/**
 * Estimate 3S Lithium-Ion SoC (0..100%) from battery voltage.
 */
int victronBatterySoc3S(float voltage);

/**
 * Human-readable German string for Victron VE.Direct device state.
 */
const char* victronStateToString(uint8_t state);

/**
 * Human-readable German string for Victron charger error code.
 */
const char* victronErrorToString(uint8_t err);
