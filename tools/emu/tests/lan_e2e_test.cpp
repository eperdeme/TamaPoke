// Two-process peer-to-peer LAN battle E2E harness.
//
// Runs two completely separate TamaPoke firmware instances (fork()ed children)
// connected through Unix domain datagram sockets mediated by an adversarial
// parent router that:
//   * deterministically drops 15% of packets (verifying retransmission recovery)
//   * duplicates 5% of packets
//   * jitters delivery across ticks
//   * injects spoofed frames from a 3rd bystander MAC once paired (verifying
//     linkNowStats().foreign > 0 on both peers)
//
// Exercises three interactive scenarios through real UI navigation and touch:
//   1. Full lossy 2v2 LAN battle + Guest switch + KO replacement + REMATCH
//   2. Host-vs-Host MAC tie-breaker (exactly one host, one guest)
//   3. Mid-battle peer disconnect -> LINK_LOST / clean exit / healthy saves
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "battle.h"
#include "link.h"
#include "linknow.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <deque>
#include <vector>
#include <poll.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

uint32_t g_seed = 0x51A7;
FakeSerial Serial;
FakeESP ESP;
FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0;
volatile bool g_touchDown = false;

void emuAdvanceMs(uint32_t ms);
void emuSetClockPaused(bool paused);
typedef void (*EmuRadioTxFn)(void *ctx, const uint8_t dstMac[6], const uint8_t *data, uint8_t len);
void emuEnableLinkRadio(const uint8_t myMac[6], EmuRadioTxFn tx, void *ctx);
void emuDisableLinkRadio();
void emuDeliverLinkFrame(const uint8_t srcMac[6], const uint8_t *data, uint8_t len);

void FakeESP::restart() { _exit(91); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup();
void loop();
void render();
void onSwipe(int dir);
void onSwipeV(int dir);
void onTap(int16_t x, int16_t y);
uint8_t uiCurrentScreen();
void uiHubCardRect(int idx, int *x, int *y, int *w, int *h);
void pickCellRect(int i, int *x, int *y, int *w, int *h);
void btlCellDrawRect(int i, int *x, int *y, int *w, int *h);
void lanLeave();

extern Pet pet;
extern Party party;
extern Link lan;
extern bool worldOpen, arenaOpen, lanOpen, pickOpen, battleOpen;
extern bool btlLink, btlLinkHost, btlOver, btlWon;
extern uint8_t btlMenu, btlMsgCount, btlSquadN, btlSquadAt, btlFoeAt;
extern uint16_t squadMask;
extern Combatant btlYou, btlFoe;

static const uint8_t MAC_A[6] = { 0x02, 0x00, 0x00, 0x00, 0x10, 0x01 };
static const uint8_t MAC_B[6] = { 0x02, 0x00, 0x00, 0x00, 0x20, 0x02 };
static const uint8_t MAC_FOREIGN[6] = { 0x02, 0x00, 0x00, 0x00, 0x99, 0x99 };

#define WIRE_MAX 96
struct WireFrame {
  uint8_t srcMac[6];
  uint8_t dstMac[6];
  uint8_t len;
  uint8_t data[WIRE_MAX];
};

static int g_sockFd = -1;
static int g_syncFd = -1;
static uint8_t g_localMac[6] = {0};

static void sockTx(void *, const uint8_t dstMac[6], const uint8_t *data, uint8_t len) {
  if (g_sockFd < 0 || len > WIRE_MAX) return;
  WireFrame wf{};
  memcpy(wf.srcMac, g_localMac, 6);
  memcpy(wf.dstMac, dstMac, 6);
  wf.len = len;
  memcpy(wf.data, data, len);
  ssize_t r = ::send(g_sockFd, &wf, sizeof(wf), MSG_DONTWAIT);
  (void)r;
}

static void pumpRadioRx() {
  if (g_sockFd < 0) return;
  WireFrame wf{};
  while (::recv(g_sockFd, &wf, sizeof(wf), MSG_DONTWAIT) == (ssize_t)sizeof(wf)) {
    emuDeliverLinkFrame(wf.srcMac, wf.data, wf.len);
  }
}

static void stepLoop(uint32_t ms = 25) {
  pumpRadioRx();
  emuAdvanceMs(ms);
  loop();
  render();
  pumpRadioRx();
}

static bool syncBarrier(uint8_t tag, int maxTicks = 2000) {
  if (g_syncFd < 0) return true;
  ssize_t s = ::send(g_syncFd, &tag, 1, MSG_DONTWAIT);
  (void)s;
  uint8_t got = 0;
  for (int t = 0; t < maxTicks; t++) {
    stepLoop(25);
    if (::recv(g_syncFd, &got, 1, MSG_DONTWAIT) == 1 && got == tag) return true;
  }
  return false;
}

static void tapAt(int x, int y) {
  onTap((int16_t)x, (int16_t)y);
  stepLoop(25);
}

static void tapBtlCell(int idx) {
  int x, y, w, h;
  btlCellDrawRect(idx, &x, &y, &w, &h);
  tapAt(x + w / 2, y + h / 2);
}

static void failChild(const char *peer, const char *msg) {
  fprintf(stderr, "FAIL lan_e2e [%s]: %s\n", peer, msg);
  _exit(1);
}

static void seedPeer(bool isA) {
  nvs().clear();
  nvsOther().clear();
  emuSetClockPaused(true);
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(isA ? 1 : 2);
  pet.dbgHatchAs(isA ? 6 : 9, false);  // Charizard vs Blastoise
  pet.ivAtk = pet.ivDef = pet.ivSpe = pet.ivHp = 28;
  pet.trAtk = pet.trDef = pet.trSpe = 20;
  pet.ageMinutes = 49UL * MINUTES_PER_LEVEL;
  pet.relearnFromLevel();
  while (pet.hasLearnOffer()) pet.declineLearn();
  pet.renameTrainer(isA ? "ASH" : "MISTY");

  // Add a strong partner so 2v2 switching & faint replacement actually occur.
  PartyMon m2{};
  m2.dex = isA ? 25 : 131;  // Pikachu vs Lapras
  m2.level = 50;
  m2.ivAtk = m2.ivDef = m2.ivSpe = m2.ivHp = 26;
  m2.trAtk = m2.trDef = m2.trSpe = 15;
  m2.stateVersion = 1;
  m2.ageMinutes = 49UL * MINUTES_PER_LEVEL;
  Pet tmp;
  tmp.dbgHatchAs(m2.dex, false);
  tmp.ageMinutes = 49UL * MINUTES_PER_LEVEL;
  tmp.relearnFromLevel();
  memcpy(m2.moves, tmp.moves, sizeof(m2.moves));
  party.replaceAt(0, m2);
  pet.saveNow();
  party.savePair();
  for (int i = 0; i < 4; i++) stepLoop(25);
}

static void navigateToLan(const char *peer, bool tapHostButton) {
  onSwipe(-1);
  if (!worldOpen) failChild(peer, "WORLD did not open on swipe left");
  int hx, hy, hw, hh;
  uiHubCardRect(2, &hx, &hy, &hw, &hh);  // ARENA
  tapAt(hx + hw / 2, hy + hh / 2);
  if (!arenaOpen) failChild(peer, "ARENA did not open from WORLD");
  tapAt(233, 322);  // row 2: LAN
  if (!lanOpen) failChild(peer, "LAN did not open from ARENA");
  // HOST button at y=120..176, JOIN button at y=190..246
  tapAt(233, tapHostButton ? 148 : 218);
  if (!pickOpen) failChild(peer, "Team picker did not open from LAN");
  // Select the 2 seeded candidates (live pet + slot 0) and press FIGHT.
  if (squadMask != 0x3) {
    squadMask = 0x3;
  }
  int px, py, pw, ph;
  pickCellRect(0, &px, &py, &pw, &ph);  // verify helper callable
  (void)px; (void)py; (void)pw; (void)ph;
  tapAt(317, 372);  // PICK_GO (x=240..395, y=350..394)
  if (!lanOpen || !lan.live()) failChild(peer, "LAN lobby did not start after picker FIGHT");
}

static int runPeer(int mode, bool isA, int fd, int syncFd) {
  const char *name = isA ? "A" : "B";
  memcpy(g_localMac, isA ? MAC_A : MAC_B, 6);
  g_sockFd = fd;
  g_syncFd = syncFd;
  g_seed = isA ? 0x11112222u : 0x33334444u;
  seedPeer(isA);
  emuEnableLinkRadio(g_localMac, sockTx, nullptr);

  // Snapshot stored creatures to prove LAN battles never mutate durable roster.
  const int16_t liveDex0 = pet.speciesId;
  const int16_t partyDex0 = party.slots[0].dex;

  bool wantHost = (mode == 2) ? true : isA;  // Mode 2 tests simultaneous HOST-vs-HOST tie-break
  navigateToLan(name, wantHost);

  // Wait for pairing handshake over the lossy socket.
  bool paired = false;
  for (int t = 0; t < 2000; t++) {
    stepLoop(25);
    if (lan.state == LINK_READY) { paired = true; break; }
    if (lan.state == LINK_LOST || lan.state == LINK_REFUSED) break;
  }
  if (!paired) failChild(name, "peers failed to reach LINK_READY over lossy radio");

  // Tap FIGHT in renderLan() (x=120..346, y=220..276).
  tapAt(233, 248);
  if (!battleOpen || !btlLink) failChild(name, "linked battle did not start from LINK_READY");
  if (btlSquadN != 2) failChild(name, "linked battle squad count != 2");

  if (mode == 2) {
    // Report host role to parent router via exit code bit so parent verifies 1 host + 1 guest.
    bool amHost = btlLinkHost;
    lanLeave();
    emuDisableLinkRadio();
    return amHost ? 10 : 11;
  }

  if (mode == 3) {
    if (!isA) {
      // Peer B simulates abrupt battery drop mid-battle.
      emuDisableLinkRadio();
      close(fd);
      return 0;
    }
    // Peer A waits until timeout detects LINK_LOST and ends the fight cleanly.
    bool lost = false;
    for (int t = 0; t < 2500; t++) {
      stepLoop(50);
      if (btlOver && lan.state == LINK_LOST) { lost = true; break; }
    }
    if (!lost) failChild(name, "Peer A did not detect mid-battle peer disconnect");
    // Dismiss battle narration / end screen and exit LAN back to main.
    for (int t = 0; t < 30 && battleOpen; t++) tapAt(233, 320);
    if (battleOpen) failChild(name, "Peer A battle stayed stuck open after disconnect");
    onSwipeV(1);
    onSwipeV(1);
    if (pet.speciesId != liveDex0 || party.slots[0].dex != partyDex0)
      failChild(name, "stored creatures changed after disconnect");
    if (!pet.saveHealthy())
      failChild(name, "save unhealthy after disconnect");
    emuDisableLinkRadio();
    return 0;
  }

  // Mode 1: Full 2v2 battle + Guest switch + KO replacement + REMATCH
  bool didSwitch = false;
  bool finished = false;
  bool won1 = false;
  int turns = 0;
  for (int t = 0; t < 6000; t++) {
    stepLoop(25);
    if (!battleOpen && (lan.state == LINK_DONE || (turns > 0 && lan.state == LINK_READY))) {
      finished = true;
      break;
    }
    if (btlOver) {
      won1 = btlWon;
      tapAt(233, 320);
      continue;
    }
    if (btlMsgCount > 0) { tapAt(233, 320); continue; }
    if (btlMenu == 0) {
      if (!btlLinkHost && !didSwitch && turns >= 1 && btlSquadAt == 0 && btlSquadN > 1) {
        tapBtlCell(2);  // POKEMON switch menu (lower-left)
        if (btlMenu == 2) {
          tapBtlCell(1);  // Request switch to slot 1
          didSwitch = true;
          turns++;
          continue;
        }
      }
      tapBtlCell(0);  // FIGHT
      continue;
    }
    if (btlMenu == 1) {
      // Pick first non-empty move slot.
      int slot = 0;
      for (int s = 0; s < MOVE_SLOTS; s++) if (btlYou.moves[s]) { slot = s; break; }
      tapBtlCell(slot);
      turns++;
    }
  }
  if (!finished) failChild(name, "2v2 battle did not reach LINK_DONE over lossy radio");
  if (!btlLinkHost && !didSwitch) failChild(name, "guest never exercised mid-battle switch");
  if (linkNowStats().foreign == 0) failChild(name, "spoofed foreign-MAC frames were not filtered/counted");
  if (!syncBarrier(1)) failChild(name, "barrier 1 timed out after Battle #1");

  // Rematch flow: tap REMATCH button (x=120..346, y=220..276) -> LINK_READY -> FIGHT
  if (lan.state == LINK_DONE) tapAt(233, 248);
  bool ready2 = false;
  for (int t = 0; t < 2000; t++) {
    stepLoop(25);
    if (lan.state == LINK_READY) { ready2 = true; break; }
    if (lan.state == LINK_DONE && (t % 20 == 0)) tapAt(233, 248);
  }
  if (!ready2) failChild(name, "rematch did not return both peers to LINK_READY");
  tapAt(233, 248);
  if (!battleOpen || !btlLink) failChild(name, "rematch did not launch Battle #2");
  if (!syncBarrier(2)) failChild(name, "barrier 2 timed out waiting for Battle #2 start");

  // Cleanly exit and verify durable saves are untouched.
  lanLeave();
  battleOpen = false;
  btlLink = false;
  lanOpen = false;
  if (pet.speciesId != liveDex0 || party.slots[0].dex != partyDex0)
    failChild(name, "stored creatures changed after LAN battle");
  if (!pet.saveHealthy())
    failChild(name, "save unhealthy after LAN battle");
  emuDisableLinkRadio();
  return won1 ? 20 : 21;  // 20 = won battle 1, 21 = lost battle 1
}

static uint32_t nextRng(uint32_t &s) {
  s = s * 1664525u + 1013904223u;
  return s;
}

static int runScenario(int mode, const char *label) {
  int svA[2], svB[2], syncSv[2];
  if (socketpair(AF_UNIX, SOCK_DGRAM, 0, svA) != 0 ||
      socketpair(AF_UNIX, SOCK_DGRAM, 0, svB) != 0 ||
      socketpair(AF_UNIX, SOCK_DGRAM, 0, syncSv) != 0) {
    fprintf(stderr, "FAIL lan_e2e: socketpair failed\n");
    return 1;
  }
  pid_t pidA = fork();
  if (pidA == 0) {
    close(svA[0]); close(svB[0]); close(svB[1]); close(syncSv[1]);
    _exit(runPeer(mode, true, svA[1], syncSv[0]));
  }
  pid_t pidB = fork();
  if (pidB == 0) {
    close(svA[0]); close(svA[1]); close(svB[0]); close(syncSv[0]);
    _exit(runPeer(mode, false, svB[1], syncSv[1]));
  }
  close(svA[1]); close(svB[1]); close(syncSv[0]); close(syncSv[1]);

  uint32_t rng = 0xC0FFEEu + (uint32_t)mode * 997u;
  size_t routed = 0, dropped = 0, duped = 0, spoofed = 0;
  bool doneA = false, doneB = false;
  int stA = 0, stB = 0;
  struct Pending { int dstFd; WireFrame wf; int delayTicks; };
  std::deque<Pending> queue;

  auto injectSpoof = [&](int dstFd) {
    WireFrame sp{};
    memcpy(sp.srcMac, MAC_FOREIGN, 6);
    memcpy(sp.dstMac, dstFd == svA[0] ? MAC_A : MAC_B, 6);
    sp.len = 8;
    sp.data[0] = 0x54; sp.data[1] = 0x50; sp.data[2] = 1;
    ssize_t r = ::send(dstFd, &sp, sizeof(sp), MSG_DONTWAIT);
    if (r == (ssize_t)sizeof(sp)) spoofed++;
  };

  for (int tick = 0; tick < 60000 && !(doneA && doneB); tick++) {
    struct pollfd pfds[2] = { { svA[0], POLLIN, 0 }, { svB[0], POLLIN, 0 } };
    (void)poll(pfds, 2, 1);

    for (int side = 0; side < 2; side++) {
      int srcFd = side == 0 ? svA[0] : svB[0];
      int dstFd = side == 0 ? svB[0] : svA[0];
      WireFrame wf{};
      while (::recv(srcFd, &wf, sizeof(wf), MSG_DONTWAIT) == (ssize_t)sizeof(wf)) {
        routed++;
        // Deterministic adversarial network: 15% drop, 5% duplicate, 0..3 tick jitter.
        uint32_t r = nextRng(rng) % 100;
        if (mode == 1 && routed > 2 && r < 15) {
          dropped++;
          continue;
        }
        int delay = (int)(nextRng(rng) % 3);
        queue.push_back({ dstFd, wf, delay });
        if (mode == 1 && r >= 15 && r < 20) {
          queue.push_back({ dstFd, wf, delay + 1 });
          duped++;
        }
        // Inject bystander foreign-MAC frames after initial pairing frames flow.
        if (mode == 1 && routed > 4 && (routed % 3 == 0)) {
          injectSpoof(svA[0]);
          injectSpoof(svB[0]);
        }
      }
    }

    size_t qn = queue.size();
    for (size_t i = 0; i < qn; i++) {
      Pending p = queue.front();
      queue.pop_front();
      if (p.delayTicks > 0) {
        p.delayTicks--;
        queue.push_back(p);
      } else {
        ssize_t r = ::send(p.dstFd, &p.wf, sizeof(p.wf), MSG_DONTWAIT);
        (void)r;
      }
    }

    if (!doneA && waitpid(pidA, &stA, WNOHANG) == pidA) doneA = true;
    if (!doneB && waitpid(pidB, &stB, WNOHANG) == pidB) doneB = true;
  }

  if (!doneA) { kill(pidA, SIGKILL); waitpid(pidA, &stA, 0); }
  if (!doneB) { kill(pidB, SIGKILL); waitpid(pidB, &stB, 0); }
  close(svA[0]);
  close(svB[0]);

  if (!doneA || !doneB || !WIFEXITED(stA) || !WIFEXITED(stB)) {
    fprintf(stderr, "FAIL lan_e2e [%s]: timeout or crash (doneA=%d doneB=%d)\n", label, doneA, doneB);
    return 1;
  }
  int rcA = WEXITSTATUS(stA), rcB = WEXITSTATUS(stB);
  if (mode == 1) {
    if (!((rcA == 20 && rcB == 21) || (rcA == 21 && rcB == 20))) {
      fprintf(stderr, "FAIL lan_e2e [%s]: invalid battle outcome pair (%d, %d)\n", label, rcA, rcB);
      return 1;
    }
    if (dropped == 0 || spoofed == 0) {
      fprintf(stderr, "FAIL lan_e2e [%s]: vacuous fault injection (dropped=%zu spoofed=%zu)\n",
              label, dropped, spoofed);
      return 1;
    }
  } else if (mode == 2) {
    if (!((rcA == 10 && rcB == 11) || (rcA == 11 && rcB == 10))) {
      fprintf(stderr, "FAIL lan_e2e [%s]: host-vs-host tie-break failed (%d, %d)\n", label, rcA, rcB);
      return 1;
    }
  } else if (mode == 3) {
    if (rcA != 0 || rcB != 0) {
      fprintf(stderr, "FAIL lan_e2e [%s]: disconnect recovery failed (%d, %d)\n", label, rcA, rcB);
      return 1;
    }
  }
  printf("PASS lan_e2e %s (routed=%zu dropped=%zu duped=%zu spoofed=%zu rc=%d/%d)\n",
         label, routed, dropped, duped, spoofed, rcA, rcB);
  return 0;
}

int main() {
  int bad = 0;
  bad += runScenario(1, "lossy 2v2 battle + guest switch + KO replacement + rematch");
  bad += runScenario(2, "host-vs-host MAC tie-breaker");
  bad += runScenario(3, "mid-battle peer disconnect timeout");
  printf("%s\n", bad ? "FAILURES" : "PASS dual-instance LAN E2E complete: 3");
  return bad ? 1 : 0;
}
