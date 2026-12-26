// Host hardware shims for the desktop emulator.
// SD card access, sprite loading, thumbnails, cries, and USB PUT/SUM/PACK
// protocol now compile straight from the real sdmon.cpp via FS.h / SD_MMC.h.
#include "Arduino.h"
#include "SD_MMC.h"
#include "sdmon.h"
#include "rtcbat.h"
#include "audio.h"
#include "linknow.h"
#include <cstdio>
#include <cstring>
#include <string>

void emuSetSpriteDir(const char *d) {
  if (!d) return;
  emuSdMonsDir() = d;
  emuSdRootDir() = std::string(d) + "/..";
  emuSdMountable() = true;
  sdReady = true;  // sprite_test drives PmdMon / sdLoadCry without calling sdBegin()
}

void emuSetSdRoot(const char *root) {
  if (!root) return;
  emuSdRootDir() = root;
  emuSdMonsDir() = std::string(root) + "/mons";
}

void emuSetSdMountable(bool ok) {
  emuSdMountable() = ok;
  if (!ok) sdReady = false;
}

// --- RTC / battery / PMU ---
static uint32_t g_epoch = 0;
bool rtcBegin() { return true; }
uint32_t rtcEpoch() { return g_epoch + millis() / 1000; }
void rtcSetEpoch(uint32_t e) { g_epoch = e - millis() / 1000; }
bool batBegin() { return true; }
void pmuEnablePanel() {}
int batPercent() { return 87; }
bool batCharging() { return false; }
bool usbPresent() { return true; }
bool usbPresentNow() { return true; }
void cpuLightSleep(uint32_t) {}
bool batShouldShutdown() { return false; }
void batPowerOff() {}
void batSetPollMs(uint32_t) {}
void pwrSetup() {}
void pwrPoll() {}
bool pwrShortPressed() { return false; }
// There is no PMU here, so neither of these can ever fire. What the firmware
// does when they do is a hardware path -- see the flush in loop() -- and faking
// it from a stub would only prove the stub. powerloss_test drives the same
// flush through Pet directly instead.
bool pwrLongPressed() { return false; }
bool batLowWarning() { return false; }
uint32_t pmuReadErrors() { return 0; }

// --- IMU (stubbed; steps_test drives StepDetector directly) ---
#include "../../imu.h"
bool imuBegin() { return false; }
bool imuPresent() { return false; }
void imuSetEnabled(bool) {}
bool imuReadAccel(float &, float &, float &) { return false; }

// --- NVS headroom (nvsinfo.cpp on the board) ---
// The emulator's NVS is a std::map in Preferences.h: there is no partition to
// exhaust, so this reports a healthy, fixed figure rather than pretending to
// model page accounting it does not have.
bool nvsEntryStats(uint32_t *used, uint32_t *available, uint32_t *total) {
  if (used) *used = 0;
  if (available) *available = 630;   // ~5 pages of a stock 20 KB nvs
  if (total) *total = 630;
  return true;
}
bool nvsLowOnSpace() { return false; }
void nvsReport(const char *) {}

// --- audio (silent unless TAMA_REAL_AUDIO) ---
#ifndef TAMA_REAL_AUDIO
void audioBegin() {}
void sfxPlay(uint8_t) {}
int g_emuCryCount = 0;
int16_t g_emuCryDex = 0;
void audioCry(int16_t dex) { g_emuCryDex = dex; g_emuCryCount++; }
static uint8_t g_emuVol = 7, g_emuMusic = 0;
static bool g_emuSnd = true;
void audioMusic(uint8_t id) { g_emuMusic = id; }
#include "../../music.h"
void audioPlayTrack(uint8_t track) { g_emuMusic = (track < MUSIC_TRACKS) ? 16 + track : 0; }
uint8_t audioTrackCount() { return MUSIC_TRACKS; }
uint8_t audioCurrentTrack() {
  return (g_emuMusic >= 16 && g_emuMusic < 16 + MUSIC_TRACKS) ? (uint8_t)(g_emuMusic - 16) : 0xFF;
}
const char *audioTrackName(uint8_t track) {
  return (track < MUSIC_TRACKS) ? MUSIC_TBL[track].name : "";
}
void audioSetVolume(uint8_t v) { g_emuVol = v > 10 ? 10 : v; }
uint8_t audioVolume() { return g_emuVol; }
void audioSetEnabled(bool on) { g_emuSnd = on; }
bool audioEnabled() { return g_emuSnd; }
#endif

// --- opt-in virtual ESP-NOW radio for dual-instance LAN E2E tests ---
typedef void (*EmuRadioTxFn)(void *ctx, const uint8_t dstMac[6], const uint8_t *data, uint8_t len);

#define EMU_RING_SLOTS 8
#define EMU_RING_SLOT_BYTES (sizeof(LinkMon) + 16)
struct EmuRingSlot { uint8_t len; uint8_t buf[EMU_RING_SLOT_BYTES]; };

static bool g_radioInstalled = false;
static uint8_t g_myMac[6] = {0};
static EmuRadioTxFn g_radioTx = nullptr;
static void *g_radioCtx = nullptr;

static Link *g_link = nullptr;
static bool g_linkUp = false;
static bool g_linkLocked = false;
static uint8_t g_peerMac[6] = {0};
static const uint8_t EMU_BROADCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static LinkNowStats g_linkStats{};
static EmuRingSlot g_ring[EMU_RING_SLOTS];
static uint8_t g_ringHead = 0, g_ringTail = 0;

static void emuRadioSend(void *, const uint8_t *buf, uint8_t len) {
  if (!g_linkUp || !g_radioTx) return;
  g_linkStats.tx++;
  g_radioTx(g_radioCtx, g_linkLocked ? g_peerMac : EMU_BROADCAST, buf, len);
}

void emuEnableLinkRadio(const uint8_t myMac[6], EmuRadioTxFn tx, void *ctx) {
  memcpy(g_myMac, myMac, 6);
  g_radioTx = tx;
  g_radioCtx = ctx;
  g_radioInstalled = (tx != nullptr);
}

void emuDisableLinkRadio() {
  linkNowEnd();
  g_radioInstalled = false;
  g_radioTx = nullptr;
  g_radioCtx = nullptr;
}

void emuDeliverLinkFrame(const uint8_t srcMac[6], const uint8_t *data, uint8_t len) {
  if (!g_linkUp || !data || len == 0 || len > EMU_RING_SLOT_BYTES) return;
  if (g_linkLocked && srcMac && memcmp(srcMac, g_peerMac, 6) != 0) {
    g_linkStats.foreign++;
    return;
  }
  uint8_t next = (uint8_t)((g_ringHead + 1) % EMU_RING_SLOTS);
  if (next == g_ringTail) {
    g_linkStats.overflow++;
    return;
  }
  g_ring[g_ringHead].len = len;
  memcpy(g_ring[g_ringHead].buf, data, len);
  if (!g_linkLocked && srcMac) {
    memcpy(g_peerMac, srcMac, 6);
    g_linkLocked = true;
  }
  g_ringHead = next;
  g_linkStats.rx++;
}

bool linkNowBegin(Link *l) {
  if (!g_radioInstalled || !l) return false;
  if (g_linkUp) return true;
  g_link = l;
  g_linkLocked = false;
  g_ringHead = g_ringTail = 0;
  g_linkStats = LinkNowStats{};
  l->id = (uint16_t)((g_myMac[4] << 8) | g_myMac[5]);
  l->send = emuRadioSend;
  l->ctx = nullptr;
  g_linkUp = true;
  return true;
}

void linkNowEnd() {
  g_linkUp = false;
  g_linkLocked = false;
  g_link = nullptr;
  g_ringHead = g_ringTail = 0;
}

bool linkNowUp() { return g_linkUp; }

void linkNowPoll() {
  if (!g_linkUp || !g_link) return;
  while (g_ringTail != g_ringHead) {
    EmuRingSlot &s = g_ring[g_ringTail];
    g_link->onPacket(s.buf, s.len);
    g_ringTail = (uint8_t)((g_ringTail + 1) % EMU_RING_SLOTS);
  }
}

const LinkNowStats &linkNowStats() { return g_linkStats; }

// Why the last run ended. The tests link this file but not main_sdl.cpp, so the
// state lives here and the GUI sets it after reading a simulated crash.
static int g_resetReason = ESP_RST_POWERON;
esp_reset_reason_t emuResetReason() { return g_resetReason; }
void emuSetResetReason(int r) { g_resetReason = r; }
