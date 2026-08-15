#pragma once

#include <cstdint>

#include "app_state.h"

// LVGL is the sole renderer.  This header deliberately exposes only the small
// hardware boundary needed by the application; no graphics-library types leak
// into the rest of the code.
void displayPrepareForBoot();
void initDisplay();
bool displayHardwareReady();
void finishDisplaySplash();
void displayRestart();
void applyDisplayRotation();
void touchActivity();
void displayUpdateIdle(uint32_t now);
void displayUpdateAutoPowerOff(uint32_t now);
// Panel to sleep, touch controller to sleep, backlight pin latched off through
// deep sleep. Only a cold boot undoes it.
void displayPrepareForDeepSleep();
// True blocks auto power-off entirely, not just for one timer period. Nothing
// sets it today: the remote drives WLED's JSON API and only receives live
// preview. It exists so a future streaming mode (ArtNet/DDP source) can hold
// the device awake for as long as the stream runs.
bool autoPowerOffInhibited();
uint32_t displayTakeFlushMs();
void displayClear(uint16_t rgb565 = 0);
void displaySetBrightness(uint8_t brightness);
bool displaySupportsBatteryMonitor();
void displayReadLineRgb888(uint16_t y, uint8_t* rgb, uint16_t width);

#if WLED_TOUCH_SIMULATOR
extern uint16_t sim_framebuffer[kScreenWidth * kScreenHeight];
void simulatorSetTouch(bool down, int16_t x, int16_t y);
#endif
