#pragma once

#include "app_state.h"

#if UNGLUED_REMOTE

#include <cstdint>

// Client for the loom-player handheld API (loom docs:
// 2026-08-23-loom-remote-design.md).  One GET /api/remote/state poll carries
// the whole UI; writes return the fresh state so the UI redraws from the
// response.  All HTTP runs on a worker task; the main loop only exchanges
// plain structs through queues, so nothing here can stall LVGL.
namespace loom {

constexpr uint8_t kMaxTracks = 12;    // server caps the setlist at 12
constexpr uint8_t kMaxPalettes = 16;
constexpr uint8_t kNameLength = 48;   // display strings are truncated to fit

constexpr uint8_t kMaxLanes = 8;

struct Lane {
  char id[20] = {};
  char name[20] = {};
  bool hot = false;  // fired within loom's 2 s window
};

struct State {
  bool valid = false;      // a poll has succeeded since the last connection loss
  bool playing = false;
  int32_t pos = 0;         // integer seconds
  int32_t dur = 0;
  char track[kNameLength + 1] = {};    // current track display name, "" = none
  char palette[kNameLength + 1] = {};  // active override, "own" = track's colors
  char status[96] = {};                // loom's one-sentence status line
  uint8_t trackCount = 0;
  char tracks[kMaxTracks][kNameLength + 1] = {};
  uint8_t paletteCount = 0;
  char palettes[kMaxPalettes][kNameLength + 1] = {};
  uint8_t glow = 80;  // engine brightness 0-100
  uint8_t laneCount = 0;
  Lane lanes[kMaxLanes];
};

void begin();
void pump(uint32_t now);

// Snapshot for the UI. generation() changes whenever the snapshot did; the
// music tab redraws only on a change instead of diffing fields.
const State& state();
uint32_t generation();
bool serverKnown();  // an address is known (discovered or remembered)

// Poll every 2 s while the music tab is visible, every 10 s otherwise (the
// idle reset still needs `playing` when nobody is looking at the tab).
void setForeground(bool visible);

// Commands. Fire-and-forget: the response refreshes state() and bumps
// generation(). Dropped silently when no server is known or one is in flight
// (the UI shows loom's status line, not a spinner per tap).
void requestPlay(uint8_t index);
void requestResume();
void requestPause();
void requestPalette(const char* name);  // nullptr = "own" (clear the override)
void requestNext();
void requestGlow(uint8_t value);        // 0-100, eased server-side
void requestPulse(const char* laneId);  // fire that instrument's light once

}  // namespace loom

#endif  // UNGLUED_REMOTE
