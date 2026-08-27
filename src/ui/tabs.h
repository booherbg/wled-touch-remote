#pragma once

#include "../app_state.h"

void createLiveTab(lv_obj_t* tab);
void createPresetsTab(lv_obj_t* tab);
void createColorsTab(lv_obj_t* tab);
void checkColorWheelEditor();
void createFxTab(lv_obj_t* tab);
void createSettingsTab(lv_obj_t* tab);
#if UNGLUED_REMOTE
void createMusicTab(lv_obj_t* tab);
// Immediate redraw of the music tab / home card when the loom state advanced;
// the 400 ms timer covers steady state, this covers tab switches.
void refreshMusicUiIfChanged();
#endif
void updateColorControlsFromModel();
void updateStatusFromModel();
void updateWledControlAvailability();
void rebuildPresetTab();
void refreshPresetSelection();
void rebuildFxTab();
void scheduleFxTabRebuild();
void revealSelectedEffect(bool animated, bool showAllIfFiltered = true);
void openTargetDialog(lv_event_t* event);
void refreshTargetDialog();
void updateFirmwareUpdateUi();

#if WLED_CYD_ENABLE_BATTERY
void createBatteryIndicator(lv_obj_t* parent);
#endif

#if WLED_TOUCH_SIMULATOR
// Test hooks: open the modals directly so automated sim tests don't depend on
// tap coordinates.
void simulatorOpenFxControls();
#if UNGLUED_REMOTE
void simulatorLoomPlayFirst();
#endif
enum class SimulatorDialog : uint8_t { kTargets, kWifi, kHotspot, kHelp, kPresetName, kFirmwareUpdate };
void simulatorOpenDialog(SimulatorDialog dialog);
#endif
