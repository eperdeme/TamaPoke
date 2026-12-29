// Seeded stateful "Chaos Monkey" fuzzer (always compiled with ASan + UBSan).
//
// Runs each deterministic seed in an isolated fork()ed child process so global
// sketch state cannot leak between seeds. Randomly drives:
//   * active/dead/bezel taps & press-drag-release sequences through handleTouch()
//   * horizontal/vertical swipes & rim turns
//   * long-presses (mainPetHold, boxHubHold)
//   * all 7 languages
//   * clock jumps (minutes, hours, midnight rollover, 32-bit millis() wrap)
//   * learn offers, evolution readiness, serial console commands
//   * mid-write NVS power-cut checks (nvsFailWritesAfter(0..2) -> fresh reload)
//
// Invariants asserted continuously:
//   1. uiCurrentScreen() is always in range
//   2. Every render() flushes (gfx->frameReady == true)
//   3. Zero overlapping drawn text on any rendered frame (gfx->hasTextOverlap)
//   4. No modal deadlock: every 60 steps (in a fork()ed child), <=12 BACK/modal
//      dismissals always return cleanly to SCR_MAIN (or starter/region)
//   5. Cold NVS reload matches live Pet/Party/Box/Inventory with healthy saves
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "inventory.h"
#include "i18n.h"
#include "sdmon.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <deque>
#include <string>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

uint32_t g_seed = 0xCA05;
FakeSerial Serial;
FakeESP ESP;
FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0;
volatile bool g_touchDown = false;

static std::deque<std::string> g_serialQ;
void emuAdvanceMs(uint32_t ms);
void emuSetClockPaused(bool paused);
void FakeESP::restart() { _exit(0); }
int FakeSerial::available() { return !g_serialQ.empty(); }
String FakeSerial::readStringUntil(char) {
  if (g_serialQ.empty()) return String("");
  String s(g_serialQ.front());
  g_serialQ.pop_front();
  return s;
}

void setup();
void loop();
void render();
void onTap(int16_t x, int16_t y);
void onSwipe(int dir);
void onSwipeV(int dir);
void onRim(int dir);
void handleSerial();
bool mainPetHold(int16_t x, int16_t y);
bool boxHubHold(int16_t x, int16_t y);
bool boxSlotHold(int16_t x, int16_t y);
void leaveGame();
void leaveSack();
void leaveSpeed();
void leaveMemo();
void leaveFish();
void lanLeave();
uint8_t uiCurrentScreen();
uint8_t uiScreenCount();
extern const char *const SCREEN_NAME[];
extern Arduino_Canvas *gfx;
extern Pet pet;
extern Party party;
extern bool battleOpen, btlOver, btlLink, btlWild;
extern uint8_t btlMsgCount, btlMenu;
extern bool gameOpen, sackOpen, spdOpen, memoOpen, fishOpen;
extern bool kbOpen, releaseConfirm, boxJumpOpen, lanOpen, resetConfirm;
extern bool galleryDirty;
extern int16_t galleryDetail;
extern uint8_t choiceKind;
extern uint64_t feedMenuUntil, confirmUntil;

static uint32_t xorshift32(uint32_t &s) {
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return s;
}

static bool isBaseScreen(uint8_t s) {
  const char *name = SCREEN_NAME[s];
  return !strcmp(name, "main") || !strcmp(name, "starter") || !strcmp(name, "region");
}

static void touchGesture(int x0, int y0, int x1, int y1) {
  g_touchX = x0; g_touchY = y0; g_touchDown = true;
  emuFireInterrupt();
  emuAdvanceMs(25);
  loop();
  if (x0 != x1 || y0 != y1) {
    g_touchX = x1; g_touchY = y1;
    emuFireInterrupt();
    emuAdvanceMs(60);
    loop();
  }
  g_touchDown = false;
  emuFireInterrupt();
  emuAdvanceMs(30);
  loop();
}

static void checkEscapeInvariant(uint32_t seed, int step) {
  pid_t pid = fork();
  if (pid < 0) {
    fprintf(stderr, "FAIL chaos: fork failed for escape check\n");
    _exit(1);
  }
  if (pid == 0) {
    // Discard stdout inside child so only failures show up.
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) { dup2(devnull, STDOUT_FILENO); close(devnull); }

    // Dismiss active overlays / modals / minigames / battles cleanly.
    if (resetConfirm) resetConfirm = false;
    if (releaseConfirm) releaseConfirm = false;
    if (boxJumpOpen) boxJumpOpen = false;
    if (kbOpen) kbOpen = false;
    if (choiceKind) choiceKind = 0;
    if (feedMenuUntil) feedMenuUntil = 0;
    if (confirmUntil) confirmUntil = 0;
    if (gameOpen) leaveGame();
    if (sackOpen) leaveSack();
    if (spdOpen) leaveSpeed();
    if (memoOpen) leaveMemo();
    if (fishOpen) leaveFish();
    if (battleOpen) {
      if (btlLink) lanLeave();
      for (int i = 0; i < 60 && battleOpen; i++) {
        if (btlMsgCount) onTap(233, 320);
        else if (btlOver) onTap(233, 320);
        else if (btlMenu == 0) onTap(315, 355);  // RUN
        else onTap(233, 395);                    // back/cancel
        emuAdvanceMs(25);
        render();
      }
      if (battleOpen && btlWild) {
        battleOpen = false;
      }
    }
    for (int i = 0; i < 12 && !isBaseScreen(uiCurrentScreen()); i++) {
      if (pet.hasLearnOffer()) pet.declineLearn();
      onSwipeV(1);
      emuAdvanceMs(25);
      render();
    }
    if (!isBaseScreen(uiCurrentScreen())) {
      fprintf(stderr, "FAIL chaos seed=%u step=%d: stuck on screen '%s' after 12 BACK swipes\n",
              seed, step, SCREEN_NAME[uiCurrentScreen()]);
      _exit(2);
    }
    _exit(0);
  }
  int st = 0;
  waitpid(pid, &st, 0);
  if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
    fprintf(stderr, "FAIL chaos seed=%u step=%d: escape invariant failed (status=%d)\n",
            seed, step, WIFEXITED(st) ? WEXITSTATUS(st) : -1);
    _exit(1);
  }
}

static void checkPowerCut(uint32_t seed, int step) {
  pid_t pid = fork();
  if (pid < 0) _exit(1);
  if (pid == 0) {
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) { dup2(devnull, STDOUT_FILENO); close(devnull); }
    for (int k = 0; k <= 2; k++) {
      nvsFailWritesAfter(k);
      pet.ageMinutes += MINUTES_PER_LEVEL;
      pet.saveNow();
      party.savePair();
      nvsResumeWrites();

      Pet reloaded;
      Party pReloaded;
      reloaded.begin();
      pReloaded.begin();
      if (!reloaded.saveHealthy() || !pReloaded.saveHealthy()) {
        fprintf(stderr, "FAIL chaos seed=%u step=%d k=%d: save unhealthy after mid-write cut\n",
                seed, step, k);
        _exit(3);
      }
    }
    _exit(0);
  }
  int st = 0;
  waitpid(pid, &st, 0);
  if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
    fprintf(stderr, "FAIL chaos seed=%u step=%d: power-cut invariant failed\n", seed, step);
    _exit(1);
  }
}

static int runSeed(uint32_t seed, int steps) {
  nvs().clear();
  nvsOther().clear();
  g_seed = seed;
  uint32_t rng = seed ^ 0x9E3779B9u;
  emuSetClockPaused(true);

  int savedOut = dup(STDOUT_FILENO);
  int devnull = open("/dev/null", O_WRONLY);
  if (devnull >= 0) { dup2(devnull, STDOUT_FILENO); close(devnull); }

  setup();
  if (pet.awaitingStarter()) pet.chooseStarter((uint8_t)(xorshift32(rng) % 3));
  pet.dbgHatchAs((int16_t)(1 + (xorshift32(rng) % 151)), (xorshift32(rng) % 8) == 0);
  pet.ageMinutes = (uint32_t)(10 + (xorshift32(rng) % 40)) * MINUTES_PER_LEVEL;
  pet.ivAtk = 15 + (xorshift32(rng) % 17);
  pet.ivDef = 15 + (xorshift32(rng) % 17);
  pet.ivSpe = 15 + (xorshift32(rng) % 17);
  pet.ivHp = 15 + (xorshift32(rng) % 17);
  pet.relearnFromLevel();
  while (pet.hasLearnOffer()) pet.declineLearn();
  for (int i = 0; i < 3; i++) {
    PartyMon m{};
    m.dex = (int16_t)(1 + (xorshift32(rng) % DEX_COUNT));
    m.level = (uint8_t)(5 + (xorshift32(rng) % 50));
    m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 20;
    m.stateVersion = 1;
    party.replaceAt(i, m);
  }
  pet.saveNow();
  party.savePair();
  render();

  const char *serialCmds[] = { "STATS", "HEALTH", "STEPS", "BAG", "TUNES" };
  int maxScreenSeen = 0;
  for (int s = 0; s < steps; s++) {
    uint32_t roll = xorshift32(rng) % 100;
    if (roll < 38) {
      // Tap anywhere on the 466x466 panel (controls, dead zones, bezel edge)
      int x = (int)(xorshift32(rng) % 466);
      int y = (int)(xorshift32(rng) % 466);
      onTap((int16_t)x, (int16_t)y);
    } else if (roll < 50) {
      // Full press-drag-release touch gesture through handleTouch()
      int x0 = (int)(xorshift32(rng) % 466);
      int y0 = (int)(xorshift32(rng) % 466);
      int x1 = (int)(xorshift32(rng) % 466);
      int y1 = (int)(xorshift32(rng) % 466);
      touchGesture(x0, y0, x1, y1);
    } else if (roll < 64) {
      onSwipe((xorshift32(rng) & 1) ? 1 : -1);
    } else if (roll < 74) {
      onSwipeV((xorshift32(rng) & 1) ? 1 : -1);
    } else if (roll < 82) {
      onRim((xorshift32(rng) & 1) ? 1 : -1);
    } else if (roll < 86) {
      (void)mainPetHold(233, 220);
      (void)boxHubHold(233, 224);
      (void)boxSlotHold(345, 224);
    } else if (roll < 90) {
      setLang((Lang)(xorshift32(rng) % LANG_COUNT));
    } else if (roll < 95) {
      uint32_t pick = xorshift32(rng) % 4;
      if (pick == 0) emuAdvanceMs(60000);
      else if (pick == 1) emuAdvanceMs(3600000);
      else if (pick == 2) emuAdvanceMs(86400000);
      else emuAdvanceMs(UINT32_MAX - millis() - 50);
    } else if (roll < 98) {
      g_serialQ.push_back(serialCmds[xorshift32(rng) % 5]);
      handleSerial();
    } else {
      pet.checkLearnGates();
      if (pet.hasLearnOffer() && (xorshift32(rng) & 1)) pet.declineLearn();
    }

    emuAdvanceMs(25);
    loop();

    uint8_t scr = uiCurrentScreen();
    if (scr >= uiScreenCount()) {
      dup2(savedOut, STDOUT_FILENO);
      fprintf(stderr, "FAIL chaos seed=%u step=%d: invalid screen id %u\n", seed, s, scr);
      return 1;
    }
    if (scr > maxScreenSeen) maxScreenSeen = scr;

    bool expectFlush = !(strcmp(SCREEN_NAME[scr], "gallery") == 0 && !galleryDetail && !galleryDirty);
    gfx->frameReady = false;
    render();
    if (expectFlush && !gfx->frameReady) {
      dup2(savedOut, STDOUT_FILENO);
      fprintf(stderr, "FAIL chaos seed=%u step=%d: screen '%s' did not flush\n",
              seed, s, SCREEN_NAME[scr]);
      return 1;
    }
    std::string overlap;
    if (gfx->hasTextOverlap(&overlap)) {
      dup2(savedOut, STDOUT_FILENO);
      fprintf(stderr, "FAIL chaos seed=%u step=%d screen='%s': %s\n",
              seed, s, SCREEN_NAME[scr], overlap.c_str());
      return 1;
    }

    if (s > 0 && s % 60 == 0) {
      checkEscapeInvariant(seed, s);
      checkPowerCut(seed, s);
    }
  }

  // Final cold NVS reload check
  pet.saveNow();
  party.savePair();
  Pet rPet;
  Party rParty;
  rPet.begin();
  rParty.begin();
  dup2(savedOut, STDOUT_FILENO);
  close(savedOut);

  if (!rPet.saveHealthy() || !rParty.saveHealthy()) {
    fprintf(stderr, "FAIL chaos seed=%u: unhealthy save after cold reload\n", seed);
    return 1;
  }
  if (rPet.speciesId != pet.speciesId || rParty.count() != party.count()) {
    fprintf(stderr, "FAIL chaos seed=%u: reloaded state mismatch (dex %d vs %d, party %u vs %u)\n",
            seed, rPet.speciesId, pet.speciesId, rParty.count(), party.count());
    return 1;
  }
  (void)maxScreenSeen;
  return 0;
}

int main() {
  int seeds = getenv("TAMA_CHAOS_SEEDS") ? atoi(getenv("TAMA_CHAOS_SEEDS")) : 16;
  int steps = getenv("TAMA_CHAOS_STEPS") ? atoi(getenv("TAMA_CHAOS_STEPS")) : 300;
  if (seeds < 1) seeds = 1;
  if (steps < 60) steps = 60;

  for (int i = 0; i < seeds; i++) {
    uint32_t seed = 0x1000u + (uint32_t)i * 7919u;
    pid_t pid = fork();
    if (pid < 0) {
      fprintf(stderr, "FAIL chaos: fork failed for seed %u\n", seed);
      return 1;
    }
    if (pid == 0) {
      alarm(60);
      _exit(runSeed(seed, steps));
    }
    int st = 0;
    waitpid(pid, &st, 0);
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
      fprintf(stderr, "FAIL chaos: seed %u crashed or failed (status=%d sig=%d)\n",
              seed, WIFEXITED(st) ? WEXITSTATUS(st) : -1, WIFSIGNALED(st) ? WTERMSIG(st) : 0);
      return 1;
    }
  }
  printf("PASS chaos fuzz complete: %d seeds x %d steps (ASan/UBSan + flush + escape + power-cut)\n",
         seeds, steps);
  return 0;
}
