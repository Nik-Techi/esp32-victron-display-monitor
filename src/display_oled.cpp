#include "display_oled.h"

#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Wire.h>

namespace {

constexpr int OLED_WIDTH = 128;
constexpr int OLED_HEIGHT = 32;
constexpr int OLED_SDA_PIN = 8;
constexpr int OLED_SCL_PIN = 9;
constexpr uint8_t OLED_ADDR = 0x3C;

Adafruit_SSD1306 g_display(OLED_WIDTH, OLED_HEIGHT, &Wire, -1);
bool g_oledReady = false;
uint8_t g_animStep = 0;

void drawSun(int cx, int cy) {
    g_display.fillCircle(cx, cy, 2, SSD1306_WHITE);
    g_display.drawPixel(cx - 4, cy, SSD1306_WHITE);
    g_display.drawPixel(cx + 4, cy, SSD1306_WHITE);
    g_display.drawPixel(cx, cy - 4, SSD1306_WHITE);
    g_display.drawPixel(cx, cy + 4, SSD1306_WHITE);
    g_display.drawPixel(cx - 3, cy - 3, SSD1306_WHITE);
    g_display.drawPixel(cx + 3, cy - 3, SSD1306_WHITE);
    g_display.drawPixel(cx - 3, cy + 3, SSD1306_WHITE);
    g_display.drawPixel(cx + 3, cy + 3, SSD1306_WHITE);
}

void drawSolarPanel(int x, int y, bool hasSun) {
    // Tilted solar panel outline + grid
    g_display.drawLine(x + 3, y + 2, x + 15, y + 2, SSD1306_WHITE);
    g_display.drawLine(x, y + 10, x + 12, y + 10, SSD1306_WHITE);
    g_display.drawLine(x + 3, y + 2, x, y + 10, SSD1306_WHITE);
    g_display.drawLine(x + 15, y + 2, x + 12, y + 10, SSD1306_WHITE);
    // Grid lines
    g_display.drawLine(x + 1, y + 6, x + 13, y + 6, SSD1306_WHITE);
    g_display.drawLine(x + 9, y + 2, x + 6, y + 10, SSD1306_WHITE);
    // Stand
    g_display.drawLine(x + 6, y + 10, x + 6, y + 12, SSD1306_WHITE);
    g_display.drawLine(x + 3, y + 12, x + 9, y + 12, SSD1306_WHITE);

    if (hasSun) {
        drawSun(x + 21, y + 4);
    }
}

void drawSteppedBattery(int x, int y, int socPct) {
    // Battery outline: 24x11 + 2x5 cap
    g_display.drawRect(x, y + 1, 24, 11, SSD1306_WHITE);
    g_display.fillRect(x + 24, y + 4, 2, 5, SSD1306_WHITE);

    // 5 discrete steps (20% each)
    int steps = 0;
    if (socPct >= 0) {
        steps = (socPct + 10) / 20;
        if (steps > 5) steps = 5;
        if (socPct > 5 && steps == 0) steps = 1;
    }
    for (int i = 0; i < steps; ++i) {
        g_display.fillRect(x + 2 + i * 4, y + 3, 3, 7, SSD1306_WHITE);
    }
}

void drawLoadBulb(int x, int y, bool active) {
    int cx = x + 7;
    int cy = y + 5;
    if (active) {
        g_display.fillCircle(cx, cy, 4, SSD1306_WHITE);
        // Rays when active
        g_display.drawPixel(cx - 6, cy, SSD1306_WHITE);
        g_display.drawPixel(cx + 6, cy, SSD1306_WHITE);
        g_display.drawPixel(cx, cy - 5, SSD1306_WHITE);
        g_display.drawPixel(cx - 5, cy - 4, SSD1306_WHITE);
        g_display.drawPixel(cx + 5, cy - 4, SSD1306_WHITE);
    } else {
        g_display.drawCircle(cx, cy, 4, SSD1306_WHITE);
    }
    g_display.fillRect(cx - 2, cy + 4, 5, 3, SSD1306_WHITE);
}

void drawArrow(int x, int y, bool active) {
    if (!active) {
        return;
    }
    // 3-step running arrow animation across 7px gap
    int shift = g_animStep % 3;
    int ax = x + shift;
    g_display.drawLine(ax, y, ax + 4, y, SSD1306_WHITE);
    g_display.drawLine(ax + 2, y - 2, ax + 4, y, SSD1306_WHITE);
    g_display.drawLine(ax + 2, y + 2, ax + 4, y, SSD1306_WHITE);
}

} // namespace

void oledInit() {
    Wire.begin(OLED_SDA_PIN, OLED_SCL_PIN);
    Wire.beginTransmission(OLED_ADDR);
    if (Wire.endTransmission() != 0) {
        Serial.println("[OLED] Not detected at 0x3C (skipping)");
        g_oledReady = false;
        return;
    }

    if (!g_display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR)) {
        Serial.println("[OLED] SSD1306 init failed");
        g_oledReady = false;
        return;
    }

    g_oledReady = true;
    g_display.clearDisplay();
    g_display.setTextColor(SSD1306_WHITE);
    g_display.setTextSize(1);
    g_display.setCursor(10, 12);
    g_display.print("Victron MPPT 75/15");
    g_display.display();
    Serial.println("[OLED] 128x32 SSD1306 initialized");
}

void oledUpdate(const VictronData& data) {
    if (!g_oledReady) {
        return;
    }

    g_animStep++;
    g_display.clearDisplay();
    g_display.setTextColor(SSD1306_WHITE);
    g_display.setTextSize(1);

    if (!data.valid) {
        g_display.setCursor(8, 12);
        g_display.print("Warte auf Victron...");
        g_display.display();
        return;
    }

    bool solarActive = (data.solarPower != 0xFFFF && data.solarPower > 0);
    bool loadActive = (!isnan(data.loadCurrent) && data.loadCurrent > 0.05f);
    int soc = victronBatterySoc3S(data.batteryVoltage);
    float loadW = (!isnan(data.batteryVoltage) && !isnan(data.loadCurrent))
                      ? (data.batteryVoltage * data.loadCurrent)
                      : 0.0f;

    // 1. Solar Column (x = 0..36)
    drawSolarPanel(4, 0, solarActive);
    g_display.setCursor(0, 16);
    if (data.solarPower != 0xFFFF) {
        g_display.printf("%uW", data.solarPower);
    } else {
        g_display.print("--W");
    }
    g_display.setCursor(0, 25);
    if (data.yieldTodayWh != 0xFFFF) {
        g_display.printf("%uWh", data.yieldTodayWh);
    } else {
        g_display.print("--Wh");
    }

    // Arrow 1: Solar -> Battery
    drawArrow(38, 7, solarActive);

    // 2. Battery Column (x = 46..82)
    drawSteppedBattery(50, 0, soc);
    g_display.setCursor(46, 16);
    if (!isnan(data.batteryVoltage)) {
        g_display.printf("%.1fV", data.batteryVoltage);
    } else {
        g_display.print("--.-V");
    }
    g_display.setCursor(46, 25);
    if (soc >= 0) {
        g_display.printf("%d%%", soc);
    } else {
        g_display.print("--%");
    }

    // Arrow 2: Battery -> Load
    drawArrow(85, 7, loadActive);

    // 3. Load Column (x = 93..127)
    drawLoadBulb(100, 0, loadActive);
    g_display.setCursor(93, 16);
    g_display.printf("%.1fW", loadW);
    g_display.setCursor(93, 25);
    if (!isnan(data.loadCurrent)) {
        g_display.printf("%.1fA", data.loadCurrent);
    } else {
        g_display.print("--A");
    }

    g_display.display();
}
