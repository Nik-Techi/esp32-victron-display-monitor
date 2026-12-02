# ESP32-C3 Victron SmartSolar Display Monitor

[![Platform](https://img.shields.io/badge/Platform-ESP32--C3%20SuperMini-00979D?style=flat-square&logo=espressif&logoColor=white)](https://www.espressif.com/)
[![Protocol](https://img.shields.io/badge/Protocol-Victron%20BLE%20(AES--128--CTR)-0284c7?style=flat-square)](#4-key-code-explained)
[![Display](https://img.shields.io/badge/Display-SSD1306%20128%C3%9732%20OLED-22c55e?style=flat-square)](#5-visual-preview)
[![License](https://img.shields.io/badge/License-MIT-blue?style=flat-square)](LICENSE)

A compact, low-power **solar telemetry dashboard** for Victron Energy SmartSolar MPPT charge controllers.  
An **ESP32-C3** passively listens to Victron's encrypted **BLE Instant Readout** advertisements, decrypts them locally via AES-128-CTR, and renders live **Solar → Battery → Load** power flow on a **0.91" 128×32 OLED display** as well as a built-in **Web Dashboard** (`http://victron.local`).

<p align="center">
  <img src="docs/images/victron_mppt_75_15.png" alt="Victron Energy SmartSolar MPPT 75/15 Charge Controller" width="380">
</p>

> [!NOTE]
> **Passive BLE Monitoring:** No VE.Direct cable or cloud connection is required. The ESP32-C3 never pairs with the charge controller — it only decodes standard Victron BLE advertising packets using your Instant Readout encryption key.

---

## Table of Contents

- [1. What Does This Project Do?](#1-what-does-this-project)
- [2. Hardware & Wiring](#2-hardware--wiring)
- [3. Setup & Configuration](#3-setup--configuration)
- [4. Key Code Explained](#4-key-code-explained)
- [5. Visual Preview](#5-visual-preview)
- [6. Repository Structure](#6-repository-structure)

---

## 1. What Does This Project Do?

Instead of opening the VictronConnect smartphone app every time you want to check solar yield or battery status, this project turns a tiny ESP32-C3 and a 0.91" OLED into an always-on desk or camper dashboard:

1. **Passive BLE Decryption (`NimBLE` + `mbedTLS`):** Scans for Victron manufacturer advertisements (`0x02E1`), matches your controller's MAC address, and decrypts Record Type `0x01` (Solar Charger) with AES-128-CTR.
2. **Live OLED Power-Flow UI (`128×32 SSD1306`):** Displays three side-by-side columns with animated power-flow arrows:
   - **Solar:** Live PV power (`W`) and daily yield (`Wh`)
   - **Battery:** 5-step battery icon, voltage (`V`), and estimated 3S Li-Ion state of charge (`%`)
   - **Load:** Active load power (`W`) and current (`A`)
3. **Built-in Web Dashboard & Captive Portal:** Serves a live JSON API (`/api/data`) and responsive web UI on port `80` (`http://victron.local`). If no Wi-Fi credentials are saved or reachable, it opens a `ESP32-Victron` Wi-Fi AP with a captive portal for easy setup.
4. **80 MHz Eco Mode & Wireless OTA:** Runs the ESP32-C3 at `80 MHz` with modem sleep (`WIFI_PS_MIN_MODEM`) and supports wireless firmware updates via `ArduinoOTA`.

---

## 2. Hardware & Wiring

### Components

| Component | Specification | Role in System |
| :--- | :--- | :--- |
| **Microcontroller** | ESP32-C3 SuperMini / DevKitM-1 | BLE scanning, AES-128 decryption, Wi-Fi web server & OLED driver |
| **Charge Controller** | Victron SmartSolar MPPT (e.g. 75/15) | Broadcasts encrypted BLE Instant Readout packets |
| **OLED Display** | 0.91" SSD1306 (128×32, I2C `0x3C`) | Compact Solar → Battery → Load live status screen |

### Pinout (ESP32-C3 → SSD1306 OLED)

| ESP32-C3 Pin | OLED Pin | Function |
| :--- | :--- | :--- |
| `3V3` | `VCC` | 3.3 V power supply |
| `GND` | `GND` | Common ground |
| `GPIO 8` | `SDA` | I2C data line (`OLED_SDA_PIN`) |
| `GPIO 9` | `SCL` | I2C clock line (`OLED_SCL_PIN`) |

---

## 3. Setup & Configuration

### Flash Firmware (PlatformIO)

1. Open the project folder in **VS Code + PlatformIO** (or use the `pio` CLI).
2. Connect your ESP32-C3 via USB and flash:
   ```bash
   pio run -t upload
   ```
3. *(Optional)* Subsequent updates can be flashed wirelessly over Wi-Fi:
   ```bash
   pio run -e esp32-c3-ota -t upload
   ```

### Configure Wi-Fi, MAC & Encryption Key

No credentials or device addresses are hardcoded in the repository:

1. On first boot (with no saved Wi-Fi), the ESP32-C3 starts an open access point named **`ESP32-Victron`**.
2. Connect to `ESP32-Victron` — the captive portal opens automatically (or browse to `http://192.168.4.1`).
3. Open **VictronConnect** on your phone → select your SmartSolar MPPT → **Settings → Product Info → Instant Readout** → enable Instant Readout and copy:
   - **MAC Address** (12 hex characters)
   - **Encryption Key** (32 hex characters)
4. Enter your Wi-Fi SSID, Wi-Fi password, Victron MAC, and Encryption Key in the dashboard settings, then click **Save & Reboot**.
5. Once connected to your network, open **`http://victron.local`** in any browser.

---

## 4. Key Code Explained

### 1. AES-128-CTR BLE Decryption (`victron_ble.cpp`)

```cpp
// Victron BLE manufacturer ID (0x02E1) + Record Type 0x01 (Solar Charger)
uint8_t nonceCounter[16] = {0};
nonceCounter[0] = payload[6]; // 16-bit little-endian data counter / IV
nonceCounter[1] = payload[7];

mbedtls_aes_crypt_ctr(&aes, encLen, &ncOff, nonceCounter, streamBlock,
                      payload + 8, decrypted);
```
* **Why:** Victron Instant Readout broadcasts are encrypted with a 128-bit key in AES-CTR mode using the 2-byte little-endian counter in bytes `6..7` as the initial nonce.

### 2. Bit-Packed Telemetry Decoding (`victron_ble.cpp`)

```cpp
uint8_t deviceState = static_cast<uint8_t>(getBits(decrypted, encLen, 0, 8));
int16_t battMv      = toSigned16(getBits(decrypted, encLen, 16, 16));
int16_t battMa      = toSigned16(getBits(decrypted, encLen, 32, 16));
uint16_t yieldRaw   = static_cast<uint16_t>(getBits(decrypted, encLen, 48, 16));
uint16_t pvPowerW   = static_cast<uint16_t>(getBits(decrypted, encLen, 64, 16));
```
* **Why:** All metrics are packed LSB-first at arbitrary bit offsets inside the decrypted payload (`0.01 V` battery voltage, `0.1 A` current, `10 Wh` daily yield, `1 W` PV power).

### 3. 128×32 OLED Power-Flow UI (`display_oled.cpp`)

```cpp
drawSolarPanel(4, 0, solarActive);
drawArrow(38, 7, solarActive);
drawSteppedBattery(50, 0, soc);
drawArrow(85, 7, loadActive);
drawLoadBulb(100, 0, loadActive);
```
* **Why:** Renders an iconographic **Solar → Battery → Load** flow across three columns on a `128×32` screen, with animated flow arrows whenever solar generation or load draw is active.

---

## 5. Visual Preview

### 128×32 OLED Display Layout

<p align="center">
  <img src="docs/images/oled_preview.png" alt="128x32 OLED Display Preview showing Solar, Battery, and Load" width="640">
</p>

### Hardware Components

<p align="center">
  <img src="docs/images/esp32_c3_supermini.png" alt="ESP32-C3 SuperMini Board" width="280">
  &nbsp;&nbsp;
  <img src="docs/images/oled_091_module.jpg" alt="0.91 inch 128x32 SSD1306 I2C OLED Module" width="280">
</p>

## 6. Repository Structure

```text
ESP32-Victron/
├── docs/
│   └── images/
│       ├── victron_mppt_75_15.png
│       ├── esp32_c3_supermini.png
│       ├── oled_091_module.jpg
│       └── oled_preview.png
├── src/
│   ├── main.cpp              # Wi-Fi / Captive Portal, OTA, 80 MHz Eco loop
│   ├── victron_ble.h/.cpp    # NimBLE passive scanner & AES-128-CTR decoder
│   ├── display_oled.h/.cpp   # 128x32 SSD1306 Solar -> Battery -> Load UI
│   └── web_dashboard.h/.cpp  # HTTP server, /api/data JSON & config page
├── platformio.ini            # ESP32-C3 SuperMini + OTA build configuration
├── .gitignore
├── LICENSE
└── README.md
```

---

## License

This project is licensed under the [MIT License](LICENSE).
