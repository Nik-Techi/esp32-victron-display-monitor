#pragma once

#include "victron_ble.h"

/**
 * Initialize the 0.91" 128x32 I2C SSD1306 OLED display (SDA=GPIO8, SCL=GPIO9).
 * Safe to call even if the display is not yet connected.
 */
void oledInit();

/**
 * Render the side-by-side Solar -> Battery -> Load UI on the 128x32 OLED.
 */
void oledUpdate(const VictronData& data);
