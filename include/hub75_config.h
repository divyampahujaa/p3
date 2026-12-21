
#pragma once

// Panel dimensions
#define PANEL_WIDTH  64
#define PANEL_HEIGHT 64
#define PANEL_CHAIN  1

// ESP32-S3 GPIO mapping
#define HUB75_R1   4
#define HUB75_G1   1
#define HUB75_B1   5

#define HUB75_R2   6
#define HUB75_G2   2
#define HUB75_B2   7

#define HUB75_A    15
#define HUB75_B    41
#define HUB75_C    16
#define HUB75_D    39
#define HUB75_E    42

#define HUB75_LAT  40
#define HUB75_OE   18
#define HUB75_CLK  17

// Display settings
#define HUB75_BRIGHTNESS 255
#define HUB75_I2S_SPEED  HUB75_I2S_CFG::HZ_20M
#define HUB75_CLOCK_PHASE false
#define HUB75_DRIVER HUB75_I2S_CFG::FM6124
#define HUB75_LINE_DECODER HUB75_I2S_CFG::TYPE138
#define HUB75_SCAN_RATE HUB75_I2S_CFG::SCAN_32
