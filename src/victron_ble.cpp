#include "victron_ble.h"

#include <NimBLEDevice.h>
#include <mbedtls/aes.h>
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>

namespace {

constexpr uint16_t VICTRON_COMPANY_ID = 0x02E1;
constexpr uint8_t VICTRON_RECORD_SOLAR = 0x01;
constexpr size_t AES_KEY_LEN = 16;

portMUX_TYPE g_dataMux = portMUX_INITIALIZER_UNLOCKED;
VictronData g_latestData;
double g_loadWhAcc = 0.0;
uint32_t g_lastLoadSampleMs = 0;
uint16_t g_prevYieldWh = 0xFFFF;

String g_targetMacNormalized;
uint8_t g_aesKey[AES_KEY_LEN] = {0};
bool g_keyValid = false;
bool g_blePaused = false;
NimBLEScan* g_pScan = nullptr;

String normalizeMac(const String& mac) {
    String out;
    out.reserve(12);
    for (size_t i = 0; i < mac.length(); ++i) {
        char c = mac[i];
        if (isxdigit(static_cast<unsigned char>(c))) {
            out += static_cast<char>(tolower(static_cast<unsigned char>(c)));
        }
    }
    return out;
}

bool parseHexKey(const String& hex, uint8_t* outKey) {
    String clean;
    clean.reserve(32);
    for (size_t i = 0; i < hex.length(); ++i) {
        char c = hex[i];
        if (isxdigit(static_cast<unsigned char>(c))) {
            clean += c;
        }
    }
    if (clean.length() != AES_KEY_LEN * 2) {
        return false;
    }
    for (size_t i = 0; i < AES_KEY_LEN; ++i) {
        char buf[3] = {clean[i * 2], clean[i * 2 + 1], '\0'};
        outKey[i] = static_cast<uint8_t>(strtoul(buf, nullptr, 16));
    }
    return true;
}

/**
 * Extract bitLen (1..16) bits starting at bitOffset (LSB-first) from data.
 */
uint32_t getBits(const uint8_t* data, size_t dataLen, size_t bitOffset, size_t bitLen) {
    uint32_t value = 0;
    for (size_t i = 0; i < bitLen; ++i) {
        size_t bitPos = bitOffset + i;
        size_t byteIdx = bitPos / 8;
        if (byteIdx >= dataLen) {
            break;
        }
        uint8_t bit = (data[byteIdx] >> (bitPos % 8)) & 0x01;
        value |= (static_cast<uint32_t>(bit) << i);
    }
    return value;
}

int16_t toSigned16(uint32_t raw) {
    return static_cast<int16_t>(static_cast<uint16_t>(raw));
}

bool decryptAndDecodeSolar(const uint8_t* payload, size_t payloadLen, int rssi) {
    // Minimum header (8 bytes) + 12 bytes of solar charger data
    if (payloadLen < 20 || !g_keyValid) {
        return false;
    }

    // Header: [0..1]=0x10,0x02 | [2..3]=modelId | [4]=recordType | [5..6]=nonce | [7]=keyCheck
    if (payload[0] != 0x10) {
        return false;
    }
    if (payload[4] != VICTRON_RECORD_SOLAR) {
        return false;
    }
    if (payload[7] != g_aesKey[0]) {
        return false;
    }

    const size_t cipherLen = payloadLen - 8;
    if (cipherLen > 32) {
        return false;
    }

    uint8_t plain[32] = {0};
    uint8_t nonceCounter[16] = {0};
    nonceCounter[0] = payload[5];
    nonceCounter[1] = payload[6];
    uint8_t streamBlock[16] = {0};
    size_t ncOff = 0;

    mbedtls_aes_context ctx;
    mbedtls_aes_init(&ctx);
    mbedtls_aes_setkey_enc(&ctx, g_aesKey, 128);
    int rc = mbedtls_aes_crypt_ctr(&ctx, cipherLen, &ncOff, nonceCounter, streamBlock, payload + 8, plain);
    mbedtls_aes_free(&ctx);

    if (rc != 0) {
        return false;
    }

    VictronData decoded;
    decoded.valid = true;
    decoded.modelId = static_cast<uint16_t>(payload[2]) | (static_cast<uint16_t>(payload[3]) << 8);
    decoded.deviceState = static_cast<uint8_t>(getBits(plain, cipherLen, 0, 8));
    decoded.chargerError = static_cast<uint8_t>(getBits(plain, cipherLen, 8, 8));

    int16_t rawBattV = toSigned16(getBits(plain, cipherLen, 16, 16));
    decoded.batteryVoltage = (rawBattV == 0x7FFF) ? NAN : (rawBattV * 0.01f);

    int16_t rawBattI = toSigned16(getBits(plain, cipherLen, 32, 16));
    decoded.batteryCurrent = (rawBattI == 0x7FFF) ? NAN : (rawBattI * 0.1f);

    uint16_t rawYield = static_cast<uint16_t>(getBits(plain, cipherLen, 48, 16));
    decoded.yieldTodayWh = (rawYield == 0xFFFF) ? 0xFFFF : static_cast<uint16_t>(rawYield * 10);

    uint16_t rawPvW = static_cast<uint16_t>(getBits(plain, cipherLen, 64, 16));
    decoded.solarPower = rawPvW;

    uint16_t rawLoadI = static_cast<uint16_t>(getBits(plain, cipherLen, 80, 9));
    decoded.loadCurrent = (rawLoadI == 0x01FF) ? NAN : (rawLoadI * 0.1f);

    decoded.rssi = rssi;
    uint32_t nowMs = millis();
    decoded.lastUpdateMs = nowMs;

    portENTER_CRITICAL(&g_dataMux);
    // Reset daily load Wh when Victron's own daily solar yield resets to 0
    if (decoded.yieldTodayWh == 0 && g_prevYieldWh != 0xFFFF && g_prevYieldWh > 0) {
        g_loadWhAcc = 0.0;
    }
    if (decoded.yieldTodayWh != 0xFFFF) {
        g_prevYieldWh = decoded.yieldTodayWh;
    }

    if (g_lastLoadSampleMs != 0 && !isnan(decoded.batteryVoltage) && !isnan(decoded.loadCurrent)) {
        uint32_t dtMs = nowMs - g_lastLoadSampleMs;
        if (dtMs > 0 && dtMs <= 15000) {
            double loadW = static_cast<double>(decoded.batteryVoltage) * static_cast<double>(decoded.loadCurrent);
            g_loadWhAcc += loadW * (static_cast<double>(dtMs) / 3600000.0);
        }
    }
    g_lastLoadSampleMs = nowMs;
    decoded.loadWhToday = static_cast<float>(g_loadWhAcc);
    decoded.packetCount = g_latestData.packetCount + 1;
    g_latestData = decoded;
    portEXIT_CRITICAL(&g_dataMux);

    return true;
}

class VictronScanCallbacks : public NimBLEScanCallbacks {
    void onResult(const NimBLEAdvertisedDevice* advertisedDevice) override {
        if (!advertisedDevice->haveManufacturerData()) {
            return;
        }

        if (!g_targetMacNormalized.isEmpty()) {
            String devMac = normalizeMac(advertisedDevice->getAddress().toString().c_str());
            if (devMac != g_targetMacNormalized) {
                return;
            }
        }

        std::string mfg = advertisedDevice->getManufacturerData();
        if (mfg.size() < 10) {
            return;
        }

        const uint8_t* raw = reinterpret_cast<const uint8_t*>(mfg.data());
        uint16_t companyId = static_cast<uint16_t>(raw[0]) | (static_cast<uint16_t>(raw[1]) << 8);
        if (companyId != VICTRON_COMPANY_ID) {
            return;
        }

        if (decryptAndDecodeSolar(raw + 2, mfg.size() - 2, advertisedDevice->getRSSI())) {
            if (g_latestData.packetCount % 10 == 1) {
                Serial.printf("[Victron] Batt=%.2fV I=%.1fA PV=%uW Yield=%uWh State=%s RSSI=%d\n",
                              g_latestData.batteryVoltage,
                              g_latestData.batteryCurrent,
                              g_latestData.solarPower,
                              g_latestData.yieldTodayWh,
                              victronStateToString(g_latestData.deviceState),
                              g_latestData.rssi);
            }
        }
    }
};

VictronScanCallbacks g_scanCallbacks;

} // namespace

void victronBleSetConfig(const String& macHex, const String& keyHex) {
    g_targetMacNormalized = normalizeMac(macHex);
    g_keyValid = parseHexKey(keyHex, g_aesKey);
    Serial.printf("[BLE] Config: MAC=%s KeyValid=%s\n",
                  g_targetMacNormalized.c_str(),
                  g_keyValid ? "yes" : "no");
}

void victronBleInit(const String& macHex, const String& keyHex) {
    victronBleSetConfig(macHex, keyHex);

    NimBLEDevice::init("ESP32-Victron");
    g_pScan = NimBLEDevice::getScan();
    g_pScan->setScanCallbacks(&g_scanCallbacks, true);
    g_pScan->setActiveScan(false);
    g_pScan->setInterval(320);
    g_pScan->setWindow(40);
    g_pScan->setMaxResults(0);
    g_pScan->start(0, false);
    Serial.println("[BLE] Continuous Victron scanner started");
}

void victronBleLoop() {
    if (!g_blePaused && g_pScan && !g_pScan->isScanning()) {
        g_pScan->start(0, false);
    }
}

void victronBlePause() {
    g_blePaused = true;
    if (g_pScan && g_pScan->isScanning()) {
        g_pScan->stop();
    }
}

VictronData victronBleGetData() {
    portENTER_CRITICAL(&g_dataMux);
    VictronData copy = g_latestData;
    portEXIT_CRITICAL(&g_dataMux);
    return copy;
}

void victronResetLoadWh() {
    portENTER_CRITICAL(&g_dataMux);
    g_loadWhAcc = 0.0;
    g_latestData.loadWhToday = 0.0f;
    portEXIT_CRITICAL(&g_dataMux);
}

int victronBatterySoc3S(float voltage) {
    if (isnan(voltage)) {
        return -1;
    }
    static constexpr float V_TABLE[] = {
        9.00f, 10.20f, 10.65f, 10.95f, 11.15f, 11.35f, 11.55f, 11.85f, 12.15f, 12.40f, 12.60f
    };
    static constexpr int SOC_TABLE[] = {
        0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100
    };
    constexpr size_t N = sizeof(V_TABLE) / sizeof(V_TABLE[0]);

    if (voltage <= V_TABLE[0]) return 0;
    if (voltage >= V_TABLE[N - 1]) return 100;

    for (size_t i = 0; i < N - 1; ++i) {
        if (voltage <= V_TABLE[i + 1]) {
            float t = (voltage - V_TABLE[i]) / (V_TABLE[i + 1] - V_TABLE[i]);
            return static_cast<int>(SOC_TABLE[i] + t * (SOC_TABLE[i + 1] - SOC_TABLE[i]) + 0.5f);
        }
    }
    return 100;
}

const char* victronStateToString(uint8_t state) {
    switch (state) {
        case 0:   return "Aus";
        case 2:   return "Fehler";
        case 3:   return "Bulk (Hauptladung)";
        case 4:   return "Absorption";
        case 5:   return "Float (Erhaltung)";
        case 7:   return "Ausgleich (Equalize)";
        case 245: return "Startet";
        case 247: return "Auto-Ausgleich";
        case 252: return "Externe Steuerung";
        case 0xFF: return "Unbekannt";
        default:  return "Aktiv";
    }
}

const char* victronErrorToString(uint8_t err) {
    switch (err) {
        case 0:   return "Kein Fehler";
        case 2:   return "Batteriespannung zu hoch";
        case 17:  return "Regler ueberhitzt";
        case 18:  return "Regler Ueberstrom";
        case 20:  return "Maximale Bulk-Zeit ueberschritten";
        case 21:  return "Stromsensor-Fehler";
        case 26:  return "Anschluss ueberhitzt";
        case 33:  return "PV-Ueberspannung";
        case 34:  return "PV-Ueberstrom";
        case 38:  return "Eingang abgeschaltet (Batteriespannung hoch)";
        case 0xFF: return "Unbekannt";
        default:  return "Fehlercode aktiv";
    }
}
