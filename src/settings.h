#pragma once

#include "app_state.h"

const char* idleModeName(IdleMode mode);
IdleMode nextIdleMode(IdleMode mode);

const char* autoPowerOffName(AutoPowerOff mode);
AutoPowerOff nextAutoPowerOff(AutoPowerOff mode);
uint32_t autoPowerOffDelayMs(AutoPowerOff mode);

void loadSettings();
void saveSettings();
void markInfoTabSeen();
