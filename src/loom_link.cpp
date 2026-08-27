#include "loom_link.h"

#if UNGLUED_REMOTE

#include "display.h"
#include "wled_api.h"
#include "wifi_link.h"

#if !WLED_TOUCH_SIMULATOR
#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <mdns.h>
#include <cstring>
#else
#include <Arduino.h>
#include <cstring>
#endif

namespace loom {
namespace {

constexpr uint32_t kForegroundPollMs = 2000;
constexpr uint32_t kBackgroundPollMs = 10000;
constexpr uint32_t kHttpTimeoutMs = 1500;
constexpr uint8_t kFailuresBeforeLost = 4;

// ── Idle reset ────────────────────────────────────────────────────────────────
// After 10 min without a touch, or 2 min of confirmed "nothing playing" with
// no touch in that window, every online WLED gets preset 1 so the tent
// returns to its resting look. Fires once, then re-arms on a touch or on
// playback. If loom is unreachable we cannot confirm "not playing", so only
// the touch rule applies — better to leave the lights than to guess.
constexpr uint32_t kIdleTouchResetMs = 10UL * 60UL * 1000UL;
constexpr uint32_t kIdleQuietResetMs = 2UL * 60UL * 1000UL;
constexpr uint8_t kResetPresetId = 1;

void copyString(char* dst, size_t dstSize, const char* src) {
  if (!src) src = "";
  snprintf(dst, dstSize, "%s", src);
}

State g_state;
uint32_t g_generation = 1;
bool g_foreground = false;
uint32_t g_serverIp = 0;      // 0 = unknown
uint16_t g_serverPort = 8080;
uint8_t g_failures = 0;
uint32_t g_lastPollAt = 0;
uint32_t g_notPlayingSince = 0;  // 0 = playing (or unknown)
bool g_resetArmed = true;
uint32_t g_resetFiredAt = 0;

#if !WLED_TOUCH_SIMULATOR

enum class Op : uint8_t { kPoll, kPlay, kResume, kPause, kPalette, kNext, kGlow, kPulse };
struct Job {
  Op op;
  uint8_t index;
  bool clearPalette;
  bool needPalettes;  // worker also fetches /api/palettes once per connection
  char name[kNameLength + 1];
  uint32_t ipv4;
  uint16_t port;
};
struct Result {
  bool success;
  uint32_t ipv4;
  State state;
};

QueueHandle_t g_jobs = nullptr;
QueueHandle_t g_results = nullptr;
bool g_inFlight = false;
mdns_browse_t* g_browse = nullptr;
uint32_t g_nextBrowseAttempt = 0;
QueueHandle_t g_discovered = nullptr;  // uint32_t ipv4 (port fixed at 8080 today)

void onLoomBrowseResult(mdns_result_t* result) {
  if (!result || !result->ttl || !g_discovered) return;
  for (mdns_ip_addr_t* address = result->addr; address; address = address->next) {
    if (address->addr.type != ESP_IPADDR_TYPE_V4) continue;
    uint32_t ipv4 = address->addr.u_addr.ip4.addr;
    xQueueSend(g_discovered, &ipv4, 0);
    return;
  }
}

// Parses a /api/remote/* response body into a State. tracks/palettes are
// capped at the struct sizes; anything longer is truncated, never overrun.
bool parseState(Stream& body, State& out) {
  JsonDocument doc;
  if (deserializeJson(doc, body) || !doc["ok"].as<bool>()) return false;
  out.valid = true;
  out.playing = doc["playing"].as<bool>();
  out.pos = doc["pos"].is<int>() ? doc["pos"].as<int>() : 0;
  out.dur = doc["dur"].is<int>() ? doc["dur"].as<int>() : 0;
  copyString(out.track, sizeof(out.track), doc["track"].as<const char*>());
  copyString(out.palette, sizeof(out.palette), doc["palette"].as<const char*>());
  copyString(out.status, sizeof(out.status), doc["status"].as<const char*>());
  out.trackCount = 0;
  for (JsonObjectConst t : doc["tracks"].as<JsonArrayConst>()) {
    if (out.trackCount >= kMaxTracks) break;
    copyString(out.tracks[out.trackCount], sizeof(out.tracks[0]), t["name"].as<const char*>());
    ++out.trackCount;
  }
  const int glow = doc["glow"].is<int>() ? doc["glow"].as<int>() : 80;
  out.glow = uint8_t(glow < 0 ? 0 : glow > 100 ? 100 : glow);
  out.laneCount = 0;
  for (JsonObjectConst lane : doc["lanes"].as<JsonArrayConst>()) {
    if (out.laneCount >= kMaxLanes) break;
    Lane& slot = out.lanes[out.laneCount];
    copyString(slot.id, sizeof(slot.id), lane["id"].as<const char*>());
    copyString(slot.name, sizeof(slot.name), lane["name"].as<const char*>());
    slot.hot = lane["hot"].as<int>() != 0;
    ++out.laneCount;
  }
  return true;
}

bool fetchPalettes(uint32_t ipv4, uint16_t port, State& out) {
  HTTPClient http;
  if (!http.begin(IPAddress(ipv4).toString(), port, "/api/palettes")) return false;
  http.setConnectTimeout(kHttpTimeoutMs);
  http.setTimeout(kHttpTimeoutMs);
  bool ok = http.GET() == HTTP_CODE_OK;
  if (ok) {
    JsonDocument doc;
    ok = !deserializeJson(doc, http.getStream());
    if (ok) {
      out.paletteCount = 0;
      for (JsonVariantConst n : doc["names"].as<JsonArrayConst>()) {
        if (out.paletteCount >= kMaxPalettes) break;
        copyString(out.palettes[out.paletteCount], sizeof(out.palettes[0]), n.as<const char*>());
        ++out.paletteCount;
      }
    }
  }
  http.end();
  return ok;
}

void workerTask(void*) {
  Job job;
  for (;;) {
    if (xQueueReceive(g_jobs, &job, portMAX_DELAY) != pdTRUE) continue;
    Result result{};
    result.ipv4 = job.ipv4;

    HTTPClient http;
    const String host = IPAddress(job.ipv4).toString();
    const char* path = "/api/remote/state";
    char body[80] = {};
    bool post = job.op != Op::kPoll;
    switch (job.op) {
      case Op::kPoll: break;
      case Op::kPlay:
        path = "/api/remote/play";
        snprintf(body, sizeof(body), "{\"i\":%u}", unsigned(job.index));
        break;
      case Op::kResume: path = "/api/remote/play"; break;
      case Op::kPause: path = "/api/remote/pause"; break;
      case Op::kNext: path = "/api/remote/next"; break;
      case Op::kGlow:
        path = "/api/remote/glow";
        snprintf(body, sizeof(body), "{\"v\":%u}", unsigned(job.index));
        break;
      case Op::kPulse:
        path = "/api/remote/pulse";
        snprintf(body, sizeof(body), "{\"id\":\"%s\"}", job.name);
        break;
      case Op::kPalette:
        path = "/api/remote/palette";
        if (job.clearPalette) snprintf(body, sizeof(body), "{\"name\":null}");
        else {
          // The name came from loom's own palette list, but escape-free JSON
          // embedding still deserves a guard: names are alphanumeric today.
          snprintf(body, sizeof(body), "{\"name\":\"%s\"}", job.name);
        }
        break;
    }

    if (http.begin(host, job.port, path)) {
      http.setConnectTimeout(kHttpTimeoutMs);
      http.setTimeout(kHttpTimeoutMs);
      int code;
      if (post) {
        http.addHeader("Content-Type", "application/json");
        code = http.POST(reinterpret_cast<uint8_t*>(body), strlen(body));
      } else {
        code = http.GET();
      }
      if (code == HTTP_CODE_OK) result.success = parseState(http.getStream(), result.state);
      http.end();
    }
    // The palette list is separate and never changes (it is compiled into
    // loom); the pump asks for it until one fetch lands.
    if (result.success && job.needPalettes) fetchPalettes(job.ipv4, job.port, result.state);
    xQueueSend(g_results, &result, portMAX_DELAY);
  }
}

bool enqueue(const Job& job) {
  if (!g_jobs || g_inFlight || !g_serverIp) return false;
  if (xQueueSend(g_jobs, &job, 0) != pdTRUE) return false;
  g_inFlight = true;
  return true;
}

Job makeJob(Op op) {
  Job job{};
  job.op = op;
  job.ipv4 = g_serverIp;
  job.port = g_serverPort;
  job.needPalettes = g_state.paletteCount == 0;
  return job;
}

void rememberServer(uint32_t ipv4) {
  Preferences prefs;
  if (prefs.begin(kPrefsNamespace, false)) {
    if (prefs.getUInt("loomIp", 0) != ipv4) prefs.putUInt("loomIp", ipv4);
    prefs.end();
  }
}

void pumpDiscovery(uint32_t now) {
  if (!wifilink::connected()) return;
  if (!g_discovered) g_discovered = xQueueCreate(4, sizeof(uint32_t));
  if (!g_browse && g_discovered && int32_t(now - g_nextBrowseAttempt) >= 0) {
    // wled_api owns mdns_init(); until it has run this returns null and we
    // simply retry. A second browse on the same daemon is supported.
    g_browse = mdns_browse_new("_loom", "_tcp", onLoomBrowseResult);
    g_nextBrowseAttempt = now + 5000;
    if (g_browse) Serial.println("[LOOM] mDNS browse started");
  }
  uint32_t ipv4 = 0;
  while (g_discovered && xQueueReceive(g_discovered, &ipv4, 0) == pdTRUE) {
    if (!ipv4 || ipv4 == g_serverIp) continue;
    Serial.printf("[LOOM] discovered server at %s\n", IPAddress(ipv4).toString().c_str());
    g_serverIp = ipv4;
    g_failures = 0;
    rememberServer(ipv4);
  }
}

void pumpResults() {
  if (!g_results) return;
  Result result;
  while (xQueueReceive(g_results, &result, 0) == pdTRUE) {
    g_inFlight = false;
    if (result.ipv4 != g_serverIp) continue;  // stale: server moved mid-flight
    if (!result.success) {
      if (g_failures < 255) ++g_failures;
      if (g_failures == kFailuresBeforeLost) {
        Serial.println("[LOOM] server stopped answering");
        g_state = State{};
        ++g_generation;
      }
      continue;
    }
    g_failures = 0;
    if (result.state.paletteCount == 0 && g_state.paletteCount != 0) {
      result.state.paletteCount = g_state.paletteCount;
      memcpy(result.state.palettes, g_state.palettes, sizeof(result.state.palettes));
    }
    g_state = result.state;
    ++g_generation;
  }
}

#endif  // !WLED_TOUCH_SIMULATOR

void pumpIdleReset(uint32_t now) {
  const uint32_t lastTouch = displayLastTouchMs();

  // Track the "confirmed not playing" window. Only a valid poll counts.
  if (g_state.valid && !g_state.playing) {
    if (!g_notPlayingSince) g_notPlayingSince = now ? now : 1;
  } else {
    g_notPlayingSince = 0;
  }

  // Re-arm once something happens after the last fire.
  if (!g_resetArmed &&
      (int32_t(lastTouch - g_resetFiredAt) > 0 || (g_state.valid && g_state.playing))) {
    g_resetArmed = true;
  }
  if (!g_resetArmed) return;

  const bool touchIdle = now - lastTouch >= kIdleTouchResetMs;
  const bool quietIdle = g_notPlayingSince &&
                         now - g_notPlayingSince >= kIdleQuietResetMs &&
                         now - lastTouch >= kIdleQuietResetMs;
  if (!touchIdle && !quietIdle) return;

  Serial.printf("[LOOM] idle (%s); resetting all controllers to preset %u\n",
                touchIdle ? "no touch 10 min" : "nothing playing 2 min", kResetPresetId);
  wled::resetAllToPreset(kResetPresetId);
  g_resetArmed = false;
  g_resetFiredAt = now;
}

}  // namespace

#if WLED_TOUCH_SIMULATOR

// ── Simulator backend ─────────────────────────────────────────────────────────
// The sim has no sockets; it plays a canned loom so the music tab can be
// exercised (and screenshotted) with no server. Play/pause/palette behave.
namespace {
uint32_t g_simStartedAt = 0;

void simFill() {
  static const char* kTracks[] = {"Sascha Funke - MZ", "Istanbul", "Night Web", "Slow Bloom"};
  static const char* kPalettes[] = {"ember", "ocean", "aurora", "violet", "gold", "mint", "rose"};
  g_state.valid = true;
  g_state.trackCount = 4;
  for (uint8_t i = 0; i < 4; ++i) copyString(g_state.tracks[i], sizeof(g_state.tracks[0]), kTracks[i]);
  g_state.paletteCount = 7;
  for (uint8_t i = 0; i < 7; ++i) copyString(g_state.palettes[i], sizeof(g_state.palettes[0]), kPalettes[i]);
  if (!g_state.palette[0]) copyString(g_state.palette, sizeof(g_state.palette), "own");
  copyString(g_state.status, sizeof(g_state.status), "8 lights connected · all good");
  g_state.dur = 421;
  static const char* kLanes[] = {"moments", "kick", "snare", "bass", "hats"};
  g_state.laneCount = 5;
  for (uint8_t i = 0; i < 5; ++i) {
    copyString(g_state.lanes[i].id, sizeof(g_state.lanes[0].id), kLanes[i]);
    copyString(g_state.lanes[i].name, sizeof(g_state.lanes[0].name), kLanes[i]);
  }
  g_state.glow = 80;
}

}  // namespace

void begin() { simFill(); ++g_generation; }

void pump(uint32_t now) {
  if (g_state.playing) {
    const int32_t pos = int32_t((now - g_simStartedAt) / 1000);
    if (pos != g_state.pos) { g_state.pos = pos > g_state.dur ? g_state.dur : pos; ++g_generation; }
    if (pos > g_state.dur) { g_state.playing = false; g_state.track[0] = 0; ++g_generation; }
  }
  pumpIdleReset(now);
}

bool serverKnown() { return true; }
void requestPlay(uint8_t index) {
  if (index >= g_state.trackCount) return;
  copyString(g_state.track, sizeof(g_state.track), g_state.tracks[index]);
  g_state.playing = true;
  g_simStartedAt = millis();
  g_state.pos = 0;
  ++g_generation;
}
void requestResume() { if (g_state.track[0]) { g_state.playing = true; ++g_generation; } else requestPlay(0); }
void requestPause() { g_state.playing = false; ++g_generation; }
void requestPalette(const char* name) {
  copyString(g_state.palette, sizeof(g_state.palette), name ? name : "own");
  ++g_generation;
}
void requestNext() {
  if (!g_state.trackCount) return;
  uint8_t current = 0;
  for (uint8_t i = 0; i < g_state.trackCount; ++i) {
    if (!strcmp(g_state.track, g_state.tracks[i])) { current = i; break; }
  }
  requestPlay(uint8_t((current + 1) % g_state.trackCount));
}
void requestGlow(uint8_t value) { g_state.glow = value > 100 ? 100 : value; ++g_generation; }
void requestPulse(const char* laneId) {
  for (uint8_t i = 0; i < g_state.laneCount; ++i) {
    if (!strcmp(g_state.lanes[i].id, laneId)) { g_state.lanes[i].hot = true; ++g_generation; }
  }
}

#else  // device

void begin() {
  Preferences prefs;
  if (prefs.begin(kPrefsNamespace, true)) {
    g_serverIp = prefs.getUInt("loomIp", 0);
    prefs.end();
  }
  g_jobs = xQueueCreate(2, sizeof(Job));
  g_results = xQueueCreate(2, sizeof(Result));
  if (!g_jobs || !g_results ||
      xTaskCreate(workerTask, "loomHttp", 8192, nullptr, 1, nullptr) != pdPASS) {
    if (g_jobs) { vQueueDelete(g_jobs); g_jobs = nullptr; }
    if (g_results) { vQueueDelete(g_results); g_results = nullptr; }
    Serial.println("[LOOM] worker unavailable; music tab disabled");
  }
}

void pump(uint32_t now) {
  pumpDiscovery(now);
  pumpResults();
  const uint32_t interval = g_foreground ? kForegroundPollMs : kBackgroundPollMs;
  if (g_serverIp && !g_inFlight && now - g_lastPollAt >= interval) {
    if (enqueue(makeJob(Op::kPoll))) g_lastPollAt = now;
  }
  pumpIdleReset(now);
}

bool serverKnown() { return g_serverIp != 0; }
void requestPlay(uint8_t index) { Job j = makeJob(Op::kPlay); j.index = index; enqueue(j); }
void requestResume() { enqueue(makeJob(Op::kResume)); }
void requestPause() { enqueue(makeJob(Op::kPause)); }
void requestPalette(const char* name) {
  Job j = makeJob(Op::kPalette);
  j.clearPalette = name == nullptr;
  if (name) snprintf(j.name, sizeof(j.name), "%s", name);
  enqueue(j);
}
void requestNext() { enqueue(makeJob(Op::kNext)); }
void requestGlow(uint8_t value) { Job j = makeJob(Op::kGlow); j.index = value > 100 ? 100 : value; enqueue(j); }
void requestPulse(const char* laneId) {
  if (!laneId || !laneId[0]) return;
  Job j = makeJob(Op::kPulse);
  snprintf(j.name, sizeof(j.name), "%s", laneId);
  enqueue(j);
}

#endif

const State& state() { return g_state; }
uint32_t generation() { return g_generation; }
void setForeground(bool visible) { g_foreground = visible; }

}  // namespace loom

#endif  // UNGLUED_REMOTE
