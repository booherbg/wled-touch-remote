#include "settings.h"
#include <Arduino.h>
#include <Preferences.h>

const char* idleModeName(IdleMode mode) {
  switch (mode) {
    case IdleMode::kDim:
      return "Dim";
    case IdleMode::kOff:
      return "Display Off";
    case IdleMode::kAlwaysOn:
      return "Always On";
    case IdleMode::kEco:
      return "Eco";
  }
  return "Dim";
}

IdleMode nextIdleMode(IdleMode mode) {
  switch (mode) {
    case IdleMode::kDim:
      return IdleMode::kOff;
    case IdleMode::kOff:
      return IdleMode::kAlwaysOn;
    case IdleMode::kAlwaysOn:
      return IdleMode::kEco;
    case IdleMode::kEco:
      return IdleMode::kDim;
  }
  return IdleMode::kDim;
}

const char* autoPowerOffName(AutoPowerOff mode) {
  switch (mode) {
    case AutoPowerOff::kNever:
      return "Never";
    case AutoPowerOff::k5Min:
      return "5 min";
    case AutoPowerOff::k15Min:
      return "15 min";
    case AutoPowerOff::k30Min:
      return "30 min";
    case AutoPowerOff::k60Min:
      return "60 min";
    case AutoPowerOff::k10Sec:
      return "10 sec (test)";
  }
  return "Never";
}

AutoPowerOff nextAutoPowerOff(AutoPowerOff mode) {
  switch (mode) {
    case AutoPowerOff::kNever:
      return AutoPowerOff::k10Sec;
    case AutoPowerOff::k10Sec:
      return AutoPowerOff::k5Min;
    case AutoPowerOff::k5Min:
      return AutoPowerOff::k15Min;
    case AutoPowerOff::k15Min:
      return AutoPowerOff::k30Min;
    case AutoPowerOff::k30Min:
      return AutoPowerOff::k60Min;
    case AutoPowerOff::k60Min:
      return AutoPowerOff::kNever;
  }
  return AutoPowerOff::kNever;
}

uint32_t autoPowerOffDelayMs(AutoPowerOff mode) {
  switch (mode) {
    case AutoPowerOff::kNever:
      return 0;
    case AutoPowerOff::k5Min:
      return 5UL * 60UL * 1000UL;
    case AutoPowerOff::k15Min:
      return 15UL * 60UL * 1000UL;
    case AutoPowerOff::k30Min:
      return 30UL * 60UL * 1000UL;
    case AutoPowerOff::k60Min:
      return 60UL * 60UL * 1000UL;
    case AutoPowerOff::k10Sec:
      return 10UL * 1000UL;
  }
  return 0;
}

void loadSettings() {
  bool info_seen = false;
  Preferences prefs;
  if (prefs.begin(kPrefsNamespace, true)) {
    display_flipped = prefs.getBool(kPrefsFlipKey, false);
    if (prefs.isKey(kPrefsIdleModeKey)) {
      const uint8_t saved_idle_mode = prefs.getUChar(kPrefsIdleModeKey, static_cast<uint8_t>(IdleMode::kDim));
      idle_mode = saved_idle_mode <= static_cast<uint8_t>(IdleMode::kEco)
                      ? static_cast<IdleMode>(saved_idle_mode)
                      : IdleMode::kDim;
    } else {
      idle_mode = prefs.getBool(kPrefsIdleOffKey, false) ? IdleMode::kOff : IdleMode::kDim;
    }
    const uint8_t saved_auto_off = prefs.getUChar(kPrefsAutoPowerOffKey, static_cast<uint8_t>(AutoPowerOff::kNever));
    auto_power_off = saved_auto_off <= static_cast<uint8_t>(AutoPowerOff::k10Sec)
                         ? static_cast<AutoPowerOff>(saved_auto_off)
                         : AutoPowerOff::kNever;
    info_seen = prefs.getBool(kPrefsInfoSeenKey, false);
    prefs.end();
  }
  show_info_on_first_boot = !info_seen;
#if WLED_TOUCH_SIMULATOR
  // Browser and desktop simulators do not retain device preferences reliably
  // between sessions. Start at the primary Power view instead of treating every
  // launch as a first boot and selecting the index shared by the Settings tab.
  show_info_on_first_boot = false;
#endif
  Serial.printf("Display orientation: %s\n", display_flipped ? "flipped" : "normal");
  Serial.printf("Display idle action: %s\n", idleModeName(idle_mode));
  Serial.printf("Auto power off: %s\n", autoPowerOffName(auto_power_off));
}

void markInfoTabSeen() {
  if (!show_info_on_first_boot) {
    return;
  }

  Preferences prefs;
  if (prefs.begin(kPrefsNamespace, false)) {
    prefs.putBool(kPrefsInfoSeenKey, true);
    prefs.end();
  }
  show_info_on_first_boot = false;
}

void saveSettings() {
  Preferences prefs;
  if (prefs.begin(kPrefsNamespace, false)) {
    prefs.putBool(kPrefsFlipKey, display_flipped);
    prefs.putUChar(kPrefsIdleModeKey, static_cast<uint8_t>(idle_mode));
    prefs.putUChar(kPrefsAutoPowerOffKey, static_cast<uint8_t>(auto_power_off));
    prefs.end();
  }
}
