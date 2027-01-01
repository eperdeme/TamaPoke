// TamaPoke desktop emulator: runs the real sketch, draws the real framebuffer,
// and feeds mouse clicks in as touch events. Serial commands come from stdin.
#include <SDL.h>   // sdl2-config puts the SDL2 dir on the include path
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "battle.h"
#include "audio.h"
#include "i18n.h"
#include "world.h"
#include <strings.h>
void openJukebox();
extern uint8_t jukePage;
extern bool teamOpen, worldOpen, quickOpen, townOpen, arenaOpen, towerOpen, raidOpen, fishOpen, expedTab, menuOpen;
extern uint8_t townView, cafePage, menuPage, raidRegion, raidStage;
#include <chrono>
#include <string>
#include <deque>
#include <unistd.h>
#include <sys/select.h>

// --- Arduino runtime globals ---
uint32_t g_seed = 0xC0FFEE;
FakeSerial Serial;
FakeESP ESP;
FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0;
volatile bool g_touchDown = false;
static std::string g_savePath = "tamapoke.nvs";

void emuAdvanceMs(uint32_t ms);
void emuSetClockPaused(bool paused);
void emuSetSdRoot(const char *root);
void emuSetSdMountable(bool ok);

// millis() lives in clock.cpp so the headless tests share it
void FakeESP::restart() {
  emuRunShutdownHandlers();
  nvsSave(g_savePath.c_str());
  Serial.println("emu: ESP.restart() -> exiting");
  fflush(stdout);
  exit(0);
}

// --- binary-safe stdin-backed serial ---
static std::deque<uint8_t> g_rxBytes;
static bool g_stdinEof = false;

static void pumpStdin() {
  if (g_stdinEof) return;
  fd_set fds;
  FD_ZERO(&fds);
  FD_SET(0, &fds);
  struct timeval tv = { 0, 0 };
  while (select(1, &fds, nullptr, nullptr, &tv) > 0) {
    uint8_t buf[4096];
    ssize_t n = read(0, buf, sizeof(buf));
    if (n <= 0) { g_stdinEof = true; break; }
    for (ssize_t i = 0; i < n; i++) g_rxBytes.push_back(buf[i]);
    FD_ZERO(&fds); FD_SET(0, &fds); tv = { 0, 0 };
  }
}

static size_t emuReadSerialBytes(uint8_t *dst, size_t want, unsigned long timeoutMs) {
  size_t got = 0;
  auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
  while (got < want) {
    while (got < want && !g_rxBytes.empty()) {
      dst[got++] = g_rxBytes.front();
      g_rxBytes.pop_front();
    }
    if (got >= want || g_stdinEof) break;
    auto now = std::chrono::steady_clock::now();
    if (now >= deadline) break;
    auto remUs = std::chrono::duration_cast<std::chrono::microseconds>(deadline - now).count();
    if (remUs <= 0) break;
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(0, &fds);
    struct timeval tv;
    tv.tv_sec = (long)(remUs / 1000000);
    tv.tv_usec = (long)(remUs % 1000000);
    int r = select(1, &fds, nullptr, nullptr, &tv);
    if (r < 0) {
      if (errno == EINTR) continue;
      break;
    }
    if (r == 0) break;
    uint8_t buf[4096];
    size_t ask = want - got;
    if (ask > sizeof(buf)) ask = sizeof(buf);
    ssize_t n = read(0, buf, ask);
    if (n <= 0) { g_stdinEof = true; break; }
    memcpy(dst + got, buf, (size_t)n);
    got += (size_t)n;
  }
  return got;
}
// --- simulating a crash ---
//
// The board keeps its breadcrumb in RTC memory, which survives a panic but not
// a power cycle. A process has no such thing, so the emulator parks the crumb
// in a file beside the save and re-execs itself: the window closes and reopens
// reporting the crash, which is exactly what a player sees.
//
// PANIC is handled HERE and never reaches the firmware, because a serial
// command that fakes a crash has no business existing on real hardware.
static std::string g_crashFile;
void emuSetResetReason(int r);
extern uint32_t gCrumbMagic, gCrumbScreen, gCrumbHeap;
static char **g_argv = nullptr;

static void crashArmAndReexec(int reason) {
  FILE *f = fopen(g_crashFile.c_str(), "wb");
  if (f) {
    fprintf(f, "%d %u %u %u\n", reason, gCrumbMagic, gCrumbScreen, gCrumbHeap);
    fclose(f);
  }
  printf("\nemu: simulating a %s -- restarting the way the board would\n\n",
         reason == ESP_RST_PANIC ? "PANIC" : "TASK WATCHDOG");
  fflush(stdout);
  execv("/proc/self/exe", g_argv);      // linux
  execv(g_argv[0], g_argv);             // macos and anything else
  perror("emu: could not re-exec");
  exit(1);
}

// Reads back what the "crash" left behind, so the firmware's bootReport() sees
// exactly the state a real panic would have left in RTC memory.
static void crashRestore() {
  FILE *f = fopen(g_crashFile.c_str(), "rb");
  if (!f) return;
  unsigned magic = 0, screen = 0, heap = 0; int reason = 0;
  if (fscanf(f, "%d %u %u %u", &reason, &magic, &screen, &heap) == 4) {
    emuSetResetReason(reason);
    gCrumbMagic = magic; gCrumbScreen = screen; gCrumbHeap = heap;
  }
  fclose(f);
  remove(g_crashFile.c_str());
}

static std::string peekLine(size_t *lineEndOut) {
  auto it = std::find(g_rxBytes.begin(), g_rxBytes.end(), (uint8_t)'\n');
  if (it == g_rxBytes.end()) return "";
  size_t len = (size_t)(it - g_rxBytes.begin());
  if (lineEndOut) *lineEndOut = len;
  std::string s;
  s.reserve(len);
  for (size_t i = 0; i < len; i++) {
    char c = (char)g_rxBytes[i];
    if (c != '\r') s.push_back(c);
  }
  return s;
}

int FakeSerial::available() {
  pumpStdin();
  // intercept the emulator-only commands before the firmware ever sees them
  for (;;) {
    size_t nl = 0;
    auto it = std::find(g_rxBytes.begin(), g_rxBytes.end(), (uint8_t)'\n');
    if (it == g_rxBytes.end()) break;
    std::string l = peekLine(&nl);
    if (l == "PANIC") {
      for (size_t i = 0; i <= nl; i++) g_rxBytes.pop_front();
      crashArmAndReexec(ESP_RST_PANIC);
    } else if (l == "WDT") {
      for (size_t i = 0; i <= nl; i++) g_rxBytes.pop_front();
      crashArmAndReexec(ESP_RST_TASK_WDT);
    } else break;
  }
  if (std::find(g_rxBytes.begin(), g_rxBytes.end(), (uint8_t)'\n') != g_rxBytes.end()) return 1;
  return (g_stdinEof && !g_rxBytes.empty()) ? 1 : 0;
}
String FakeSerial::readStringUntil(char term) {
  std::string s;
  while (!g_rxBytes.empty()) {
    uint8_t b = g_rxBytes.front();
    g_rxBytes.pop_front();
    if ((char)b == term) break;
    s.push_back((char)b);
  }
  return String(s);
}

// the sketch
void emuSetSpriteDir(const char *);
void startBattle(int16_t dex, uint8_t lvl);
extern Combatant btlYou, btlFoe;
extern uint64_t btlLungeUntil[2], btlHitUntil[2];
extern uint8_t btlMenu;
void startTrainerBattle(uint8_t idx, bool hard);
uint8_t currentExploreRegion();
bool startWildBattle(uint8_t region, bool hard);
void onTap(int16_t x, int16_t y);   // the first-boot shots tap their way in
extern bool exploreOpen, gymOpen, playerOpen, medalsOpen;
extern bool galleryDirty;
extern uint8_t galleryRegion;
extern uint8_t gymRegion;
extern bool gymPick, galleryPick;
int wavMain(const char *path, const char *demo);
extern bool lanOpen;
extern uint8_t btlMyAct;
extern uint8_t btlTrainGain, btlTrainWhich;
extern bool lanWantHost;
extern bool gShowAllAvatars;
// Unlocks the emulator-only console commands (MAX). The firmware compiles them
// and never sets this; see the note beside it in TamaPoke.ino.
extern bool gEmuDebug;
#define PICK_LAN 0xFF
uint8_t squadCap(uint8_t, bool);
#include "link.h"
extern Link lan;
void startLinkBattle();
extern uint8_t playerPage, medalsPage;
extern bool gymHard, pickOpen;
extern uint8_t partyDetail;
extern bool boxOpen; extern uint8_t boxSwapFrom;
extern uint16_t boxDetail, boxMoveFrom;
extern bool btlNewBadge; extern uint64_t btlWinUntil;
extern uint8_t pickTrainer, pickPage;
void pickDefault(uint8_t cap);
extern bool pickHard;
void startSpeedGame();
void startMemoGame();
void setup();
void loop();
void render();
extern Arduino_Canvas *gfx;
extern Pet pet;
extern bool cardOpen, galleryOpen, clockOpen, kbOpen, menuOpen, partyOpen, partyPick, trainOpen, movePickOpen;
extern bool evoPickOpen;
extern uint8_t cardPage;

#define PANEL 466

// Headless capture, so the layout can be checked without a display. Writes a
// PPM (no image library needed); convert with `sips -s format png`.
static void writePPM(const char *path) {
  const uint16_t *fb = gfx->buffer();
  FILE *f = fopen(path, "wb");
  if (!f) { fprintf(stderr, "cannot write %s\n", path); return; }
  fprintf(f, "P6\n%d %d\n255\n", PANEL, PANEL);
  for (int i = 0; i < PANEL * PANEL; i++) {
    uint16_t c = fb[i];
    int x = i % PANEL, y = i / PANEL, dx = x - 233, dy = y - 233;
    uint8_t r = ((c >> 11) & 31) * 255 / 31;
    uint8_t g = ((c >> 5) & 63) * 255 / 63;
    uint8_t b = (c & 31) * 255 / 31;
    if (dx * dx + dy * dy > 233 * 233) { r /= 4; g /= 4; b /= 4; }  // off-panel
    fputc(r, f); fputc(g, f); fputc(b, f);
  }
  fclose(f);
  printf("wrote %s\n", path);
}

static int parseLangArg(const char *s) {
  static const char *const CODES[LANG_COUNT] = { "es", "en", "fr", "de", "it", "pt", "nl" };
  for (int i = 0; i < LANG_COUNT; i++) {
    if (!strcasecmp(s, CODES[i])) return i;
  }
  return -1;
}

static int shotMode(const char *screen, const char *out, int lvl, int iv, int dex, int cliLang) {
  emuSetClockPaused(true);
  setup();
  if (cliLang >= 0) setLang((Lang)cliLang);
  for (int i = 0; i < 4; i++) { emuAdvanceMs(25); loop(); }          // let the sketch settle
  bool firstBoot = !strcmp(screen, "starter") || !strcmp(screen, "starterj") ||
                   !strcmp(screen, "region");
  if (pet.awaitingStarter() && !firstBoot) pet.chooseStarter(4);
  if (!strcmp(screen, "egg")) {
    // a few species registered, so the lottery is past the starter case and the
    // region pill has something to switch between
    for (int d = 1; d <= 40; d++) pet.dbgHatchAs(d, false);
    pet.newEgg();
  }
  // dbgHatchAs() clears starterPick, so hatching here would skip the very
  // screen the first-boot shots are trying to photograph.
  if (pet.isEgg() && !firstBoot && strcmp(screen, "egg")) pet.dbgHatchAs(dex, false);
  if (lvl > 0) pet.ageMinutes = (uint32_t)(lvl - 1) * MINUTES_PER_LEVEL;
  if (iv >= 0) {
    pet.ivAtk = pet.ivDef = pet.ivSpe = pet.ivHp = iv;
    pet.trAtk = pet.trMaxAtk(); pet.trDef = pet.trMaxDef(); pet.trSpe = pet.trMaxSpe();
  }
  // The learn prompt is modal and would cover whatever screen was asked for.
  // It started firing for every shot once dex_moves.py gained the cheap early
  // attacks, because a creature now genuinely has moves waiting.
  while (pet.hasLearnOffer()) pet.declineLearn();
  pet.lastSeenEpoch = 1767225600 + 13 * 3600;   // 13:00 daylight for screenshots
  // "region" is step one of the first boot and "starter" is step two, so the
  // second one gets there the way a player does: by tapping a region.
  if (!strcmp(screen, "starter")) onTap(233, 108 + 30);        // KANTO
  if (!strcmp(screen, "starterj")) onTap(233, 108 + 72 + 30);  // JOHTO
  for (int i = 0; i < 2; i++) { emuAdvanceMs(25); loop(); }          // pick up the sprite for the new species
  if (!strcmp(screen, "main") || !strncmp(screen, "eat", 3) || !strcmp(screen, "dance") ||
      !strcmp(screen, "steps") || !strcmp(screen, "stepsoff")) {   // let the hatch/level medal toast expire
    emuAdvanceMs(4500);
  }
  cardOpen = galleryOpen = clockOpen = kbOpen = false;
  menuOpen = partyOpen = partyPick = trainOpen = movePickOpen = false;
  if (!strcmp(screen, "battle"))      { cardOpen = true; cardPage = 1; }
  else if (!strcmp(screen, "profile")){ cardOpen = true; cardPage = 0; }
  else if (!strcmp(screen, "today"))  { medalsOpen = true; medalsPage = 0; }
  else if (!strcmp(screen, "medals") || !strcmp(screen, "medals2")) {
    pet.medals = 0x5B; pet.totalMedals = 12; medalsOpen = true; medalsPage = 1;
  }
  else if (!strcmp(screen, "progress")){cardOpen = true; cardPage = 4; }
  else if (!strcmp(screen, "gallery")) {
    // The grid is static and guarded by galleryDirty, so setting galleryOpen
    // alone leaves the screenshot black -- the real UI sets both.
    galleryOpen = true;
    galleryDirty = true;
    for (int d = 1; d <= 200; d++) pet.dbgHatchAs(d, false);
  }
  else if (!strcmp(screen, "gallery2")) {   // the second region
    galleryOpen = true;
    galleryDirty = true;
    galleryRegion = 1;
    for (int d = 1; d <= 200; d++) pet.dbgHatchAs(d, false);
  }
  else if (!strcmp(screen, "settings")) {
    extern uint8_t clockPage;
    clockOpen = true; clockPage = 0;
  }
  else if (!strcmp(screen, "clock")) {
    extern uint8_t clockPage;
    clockOpen = true; clockPage = 1;
  }
  else if (!strcmp(screen, "game")) {
    extern uint8_t clockPage;
    clockOpen = true; clockPage = 2; levelSpeedSet(20); farewellLevelSet(60);
  }
  else if (!strcmp(screen, "menu")) { gWorld.coins = 285; menuOpen = true; menuPage = 0; }
  else if (!strcmp(screen, "jukebox")) {
    pet.tunes = (uint16_t)((1u << TUNE_COUNT) - 1) & ~(1u << TUNE_ROUTE1) & ~(1u << TUNE_WILD);
    openJukebox();
    audioPlayTrack(TUNE_PALLET);
  }
  else if (!strcmp(screen, "jukebox2")) {
    pet.tunes = (uint16_t)((1u << TUNE_COUNT) - 1) & ~(1u << TUNE_WILD);
    openJukebox();
    jukePage = 1;
  }
  else if (!strcmp(screen, "dance")) {
    audioPlayTrack(TUNE_PALLET);
    pet.musicOn = true;
  }
  else if (!strcmp(screen, "steps")) {
    stepCounterSet(true);
    pet.setStepsToday(4321);
  }
  else if (!strcmp(screen, "stepsoff")) {
    stepCounterSet(false);
    pet.setStepsToday(4321);
  }
  else if (!strcmp(screen, "train"))   trainOpen = true;
  else if (!strcmp(screen, "moves"))   { cardOpen = true; cardPage = 2; }
  else if (!strcmp(screen, "movepick")) {
    if (lvl <= 1) pet.ageMinutes = 49UL * MINUTES_PER_LEVEL;
    while (pet.hasLearnOffer()) pet.declineLearn();
    movePickOpen = true;
  }
  else if (!strcmp(screen, "evopick")) {
    pet.dbgHatchAs(133, false);
    pet.ageMinutes = 40UL * MINUTES_PER_LEVEL;
    pet.fullness = pet.joy = pet.energy = pet.hygiene = 100;
    evoPickOpen = true;
  }
  else if (!strcmp(screen, "battle2")) { startBattle(9, 50); }
  else if (!strcmp(screen, "wild")) { startWildBattle(currentExploreRegion(), false); }
  else if (!strcmp(screen, "btlmenu")) { startTrainerBattle(3, false); }
  else if (!strcmp(screen, "btlswitch")) { startTrainerBattle(3, false); btlMenu = 2; }
  else if (!strcmp(screen, "btlmoves")) { startTrainerBattle(3, false); btlMenu = 1; }
  else if (!strcmp(screen, "battleanim")) {
    startBattle(9, 50);
    btlFoe.hp = btlFoe.maxHp / 3;      // bar mid-drain
    btlLungeUntil[0] = deadlineIn(130); // you mid-lunge
    btlHitUntil[1] = deadlineIn(300);  // foe flinching
  }
  else if (!strncmp(screen, "eat", 3) && screen[3] >= '0' && screen[3] <= '3') {   // eatN_MS: item N, MS in
    onTap(92, 352);                               // open the picker...
    onTap(101 + (screen[3] - '0') * 66 + 30, 268); // ...and pick the item (FEED_MENU_Y=236..300)
    emuAdvanceMs((uint32_t)(screen[4] == '_' ? atoi(screen + 5) : 0));
  }
  else if (!strcmp(screen, "explore")) exploreOpen = true;
  else if (!strcmp(screen, "gyms")) { gymOpen = true; }
  else if (!strcmp(screen, "gympick")) { gymOpen = true; gymPick = true; }
  else if (!strcmp(screen, "dexpick")) {
    for (int d = 1; d <= 200; d++) pet.dbgHatchAs(d, false);
    galleryOpen = true; galleryPick = true;
  }
  else if (!strcmp(screen, "gymsj")) { gymOpen = true; gymRegion = 1; }
  else if (!strcmp(screen, "gymsh")) { gymOpen = true; gymRegion = 2; }
  else if (!strcmp(screen, "lan")) { lanOpen = true; lan.state = LINK_OFF; }
  else if (!strcmp(screen, "lanpick")) {
    static const int f[]={9,25,143,94,131,3};
    for(int i=0;i<6;i++){ PartyMon m; m.dex=f[i]; m.level=40+i*5;
      m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=25; party.replaceAt(i,m); }
    lanWantHost = true;
    pickTrainer = PICK_LAN; pickHard = false; pickPage = 0;
    pickDefault(squadCap(PICK_LAN, false));
    pickOpen = true;
  }
  else if (!strcmp(screen, "lanlost")) { lanOpen = true; lan.begin(true,"D"); lan.state = LINK_LOST; }
  else if (!strcmp(screen, "lanready") || !strcmp(screen, "lanbattle") ||
           !strcmp(screen, "landone") || !strcmp(screen, "lanwait")) {
    // No radio here, so the pairing is faked at the point the radio would have
    // finished it: both squads present, state READY. Everything past this --
    // layout, the battle screen, the guest's restrictions -- is the real code.
    pet.renameTrainer("DYLAN");
    lan.begin(true, "DYLAN");
    snprintf(lan.peerName, sizeof(lan.peerName), "%s", "MISTY");
    static const int mineDex[] = {9, 25, 143}, theirDex[] = {6, 65, 131};
    for (int i = 0; i < 3; i++) {
      Pet t; t.dbgHatchAs(mineDex[i], false);
      t.ivAtk = t.ivDef = t.ivSpe = t.ivHp = 25;
      t.ageMinutes = 49UL * MINUTES_PER_LEVEL; t.relearnFromLevel();
      PartyMon m; m.dex = mineDex[i]; m.level = 50;
      m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 25;
      for (int k = 0; k < MOVE_SLOTS; k++) m.moves[k] = t.moves[k];
      party.replaceAt(i, m);
      Combatant mc; combatantFromParty(mc, m);
      LinkMon mine; linkMonFrom(mine, mc); lan.addMon(mine);

      Pet u; u.dbgHatchAs(theirDex[i], false);
      u.ivAtk = u.ivDef = u.ivSpe = u.ivHp = 25;
      u.ageMinutes = 49UL * MINUTES_PER_LEVEL; u.relearnFromLevel();
      Combatant c; combatantFromPet(c, u);
      LinkMon lm; linkMonFrom(lm, c);
      lan.theirs[i] = lm;
    }
    lan.theirsN = 3;
    lan.state = LINK_READY;
    if (!strcmp(screen, "lanbattle")) { startLinkBattle(); }
    else if (!strcmp(screen, "landone")) { lan.state = LINK_DONE; lan.youWon = true; lanOpen = true; }
    else if (!strcmp(screen, "lanwait")) {
      startLinkBattle();
      btlMyAct = LINK_ACT_MOVE(0);      // tapped, rival has not chosen yet
    }
    else lanOpen = true;
  }
  else if (!strcmp(screen, "box")) {
    static const int f[]={9,25,143,94,131,3};
    for(int i=0;i<6;i++){ PartyMon m; m.dex=f[i]; m.level=40+i*5;
      m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=25; party.replaceAt(i,m); }
    static const int b[]={6,65,68,143,12,131,94,25};
    for(int i=0;i<8;i++){ PartyMon m; m.dex=b[i]; m.level=30+i*4;
      m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=20; m.shiny=(i==3);
      party.box[i]=m; }
    party.boxSave();
    partyOpen=true; boxOpen=true; boxSwapFrom=1;
  }
  else if (!strcmp(screen, "boxswap")) {
    static const int b[]={6,65,68,143,12,131,94,25};
    for(int i=0;i<8;i++){ PartyMon m; m.dex=b[i]; m.level=30+i*4;
      m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=20; m.shiny=(i==3);
      party.box[i]=m; }
    party.boxSave();
    partyOpen=true; boxOpen=true; boxSwapFrom=0; boxMoveFrom=4;
  }
  else if (!strcmp(screen, "boxsheet")) {
    Pet t; t.dbgHatchAs(445,false); t.ivAtk=31; t.ivDef=27; t.ivSpe=31; t.ivHp=29;
    t.ageMinutes=57UL*MINUTES_PER_LEVEL; t.relearnFromLevel();
    PartyMon m; m.dex=445; m.level=58;
    m.ivAtk=31; m.ivDef=27; m.ivSpe=31; m.ivHp=29;
    m.trAtk=64; m.trDef=80; m.trSpe=100;
    for(int k=0;k<MOVE_SLOTS;k++) m.moves[k]=t.moves[k];
    party.box[0]=m;
    party.boxSave();
    partyOpen=true; boxOpen=true; boxDetail=1;
  }
  else if (!strcmp(screen, "win")) {
    extern ItemKey btlWinItem;
    extern uint32_t btlWinCoins;
    startTrainerBattle(2, true);
    btlNewBadge = true; btlWinUntil = deadlineIn(60000); pet.badgesHard = 0x07;
    btlTrainGain = 8; btlTrainWhich = 2; btlWinItem = IT_ULTRABALL;
    btlWinCoins = 90;
  }
  else if (!strcmp(screen, "pmon")) {
    Pet t; t.dbgHatchAs(131,false); t.ivAtk=t.ivDef=t.ivSpe=t.ivHp=27;
    t.ageMinutes=53UL*MINUTES_PER_LEVEL; t.relearnFromLevel();
    PartyMon m; m.dex=131; m.level=54; m.shiny=1;
    m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=27; m.trAtk=m.trDef=m.trSpe=40;
    for(int k=0;k<MOVE_SLOTS;k++) m.moves[k]=t.moves[k];
    snprintf(m.nick,sizeof(m.nick),"NESSIE");
    party.replaceAt(0,m);
    partyOpen = true; partyDetail = 1;
  }
  else if (!strcmp(screen, "pick")) {
    static const int fill5[] = { 9, 25, 143, 94, 131 };
    for (int i = 0; i < PARTY_FOLLOWERS; i++) {
      PartyMon m; m.dex = fill5[i]; m.level = 40 + i * 6;
      m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 25;
      party.replaceAt(i, m);
    }
    static const int box3[] = { 3, 65, 149 };
    for (int i = 0; i < 3; i++) {
      PartyMon m; m.dex = box3[i]; m.level = 55 + i * 5;
      m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 25;
      party.box[i] = m;
    }
    party.boxSave();
    pickTrainer = 7; pickHard = false; pickPage = 0;
    pickDefault(6); pickOpen = true;
  }
  else if (!strcmp(screen, "gymshard")) { gymOpen = true; gymHard = true; pet.badgesHard = 0x03; }
  else if (!strcmp(screen, "speed")) { startSpeedGame(); }
  else if (!strcmp(screen, "quiz")) { startMemoGame(); }
  else if (!strcmp(screen, "avatars")) {
    pet.renameTrainer("DYLAN");
    playerOpen = true;
    gShowAllAvatars = true;
  }
  else if (!strcmp(screen, "player")) { pet.renameTrainer("DYLAN"); pet.badges = 0xBF; pet.badgesHard = 0x0A; pet.streak = 5; playerOpen = true; }
  else if (!strcmp(screen, "player2")) {
    pet.renameTrainer("DYLAN");
    pet.badgesX[0] = 0x3F; pet.badgesHardX[0] = 0x05;   // Johto
    playerOpen = true; playerPage = 1;
  }
  else if (!strcmp(screen, "gymfight")) { startTrainerBattle(0, false); }
  else if (!strcmp(screen, "learn")) {
    // fill the four slots, then cross a gate so the offer has to be answered
    pet.relearnFromLevel();
    pet.lastLearnLevel = 0;
    pet.checkLearnGates();
  }
  else if (!strcmp(screen, "party") || !strcmp(screen, "partyfull")) {
    partyOpen = true;
    static const int fill[] = { 25, 149, 94, 143, 131 };
    static const char *nk[] = { "SPARK", "", "SPOOK", "", "" };
    int n = !strcmp(screen, "partyfull") ? PARTY_FOLLOWERS : 3;
    for (int i = 0; i < n; i++) {
      PartyMon m;
      m.dex = fill[i]; m.level = 40 + i * 7; m.shiny = (i == 1);
      m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 25;
      snprintf(m.nick, sizeof(m.nick), "%s", nk[i]);
      party.replaceAt(i, m);
    }
    if (!strcmp(screen, "partyfull")) partyPick = true;
  }
  else if (!strcmp(screen, "team")) {
    gWorld.coins = 285;
    pet.badges = 0x7F; pet.streak = 5;
    static const int f[] = { 9, 25, 143, 94 };
    for (int i = 0; i < 4; i++) {
      PartyMon m; m.dex = f[i]; m.level = 42 + i * 3;
      m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 25;
      party.replaceAt(i, m);
    }
    teamOpen = true;
  }
  else if (!strcmp(screen, "world")) {
    gWorld.coins = 285;
    gWorld.raidWins = 3;
    gWorld.expedActive = 1; gWorld.expedPlace = 1; gWorld.expedDurIdx = 1;
    gWorld.expedRemSec = 842; gWorld.expedEndEpoch = pet.lastSeenEpoch + 842;
    worldOpen = true;
  }
  else if (!strcmp(screen, "quick")) {
    gWorld.coins = 285;
    pet.stepCount = 4321;
    quickOpen = true;
  }
  else if (!strcmp(screen, "exped")) {
    gWorld.coins = 285;
    pet.stepCount = 540;
    gWorld.expedActive = 1; gWorld.expedPlace = 1; gWorld.expedDurIdx = 1;
    gWorld.expedRemSec = 842; gWorld.expedEndEpoch = pet.lastSeenEpoch + 842;
    gWorld.expedStartSteps = 400;
    exploreOpen = true; expedTab = true;
  }
  else if (!strcmp(screen, "town")) {
    gWorld.coins = 285;
    townOpen = true; townView = 0;
  }
  else if (!strcmp(screen, "mart")) {
    gWorld.coins = 285;
    townOpen = true; townView = 1;
  }
  else if (!strcmp(screen, "cafe")) {
    gWorld.coins = 285;
    cafeSyncOwner(pet);
    uint8_t lk = 0, dl = 0;
    cafeTasteOf(pet, &lk, &dl);
    gWorld.cafeTriedMask = (uint8_t)((1u << lk) | (1u << dl));
    townOpen = true; townView = 2; cafePage = 0;
  }
  else if (!strcmp(screen, "park")) {
    gWorld.coins = 285;
    townOpen = true; townView = 3;
  }
  else if (!strcmp(screen, "center")) {
    gWorld.coins = 285;
    cafeSyncOwner(pet);
    uint8_t lk = 0, dl = 0;
    cafeTasteOf(pet, &lk, &dl);
    gWorld.cafeTriedMask = (uint8_t)(1u << lk);
    pet.energy = 85; pet.fullness = 90; pet.joy = 92; pet.hygiene = 88;
    townOpen = true; townView = 4;
  }
  else if (!strcmp(screen, "arena")) {
    gWorld.coins = 285;
    pet.badges = 0x3F;
    gWorld.towerBest = 11;
    arenaOpen = true;
  }
  else if (!strcmp(screen, "tower")) {
    gWorld.coins = 285;
    gWorld.towerStreak = 4; gWorld.towerBest = 11;
    towerOpen = true;
  }
  else if (!strcmp(screen, "raid")) {
    gWorld.coins = 285;
    raidRegion = 0; raidStage = 1; gWorld.raidWins = 3;
    raidOpen = true;
  }
  else if (!strcmp(screen, "retire")) {
    extern uint8_t choiceKind;
    extern uint64_t choiceUntil;
    choiceKind = 3;
    choiceUntil = deadlineIn(12000);
  }
  else if (!strcmp(screen, "sack")) {
    void startSack();
    extern uint16_t sackHits;
    startSack();
    sackHits = 24;
  }
  else if (strcmp(screen, "main") && strcmp(screen, "region") &&
           strcmp(screen, "starter") && strcmp(screen, "starterj") && strcmp(screen, "egg")) {
    fprintf(stderr, "unknown screenshot: %s\n", screen);
    return 1;
  }
  render();
  writePPM(out);
  return 0;
}

int main(int argc, char **argv) {
  int scale = 2;
  g_argv = argv;
  const char *save = "tamapoke.nvs";
  const char *shot = nullptr, *shotOut = "shot.ppm";
  const char *wav = nullptr, *demo = nullptr;
  const char *sdDir = nullptr;
  bool sdUnmounted = false;
  bool headless = false;
  int shotLvl = 0, shotIv = -1, shotDex = 6, cliLang = -1;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--scale") && i + 1 < argc) scale = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--fast") && i + 1 < argc) emuSetTimeScale(atoi(argv[++i]));
    else if (!strcmp(argv[i], "--save") && i + 1 < argc) save = argv[++i];
    else if (!strcmp(argv[i], "--wav") && i + 1 < argc) wav = argv[++i];
    else if (!strcmp(argv[i], "--demo") && i + 1 < argc) demo = argv[++i];
    else if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
    else if (!strcmp(argv[i], "--out") && i + 1 < argc) shotOut = argv[++i];
    else if (!strcmp(argv[i], "--lvl") && i + 1 < argc) shotLvl = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--iv") && i + 1 < argc) shotIv = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--dex") && i + 1 < argc) shotDex = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--lang") && i + 1 < argc) {
      cliLang = parseLangArg(argv[++i]);
      if (cliLang < 0) {
        fprintf(stderr, "unknown language: %s (expected es|en|fr|de|it|pt|nl)\n", argv[i]);
        return 2;
      }
    }
    else if (!strcmp(argv[i], "--biome") && i + 1 < argc) { extern int8_t gBiomeOverride; gBiomeOverride = (int8_t)atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--sprites") && i + 1 < argc) emuSetSpriteDir(argv[++i]);
    else if (!strcmp(argv[i], "--sd-dir") && i + 1 < argc) sdDir = argv[++i];
    else if (!strcmp(argv[i], "--sd-unmounted")) sdUnmounted = true;
    else if (!strcmp(argv[i], "--headless")) headless = true;
    else if (!strcmp(argv[i], "--wipe")) { remove(save); }
  }
  g_savePath = save;
  Serial.onReadBytes = emuReadSerialBytes;
  if (sdDir) emuSetSdRoot(sdDir);
  if (sdUnmounted) emuSetSdMountable(false);
  // This is the emulator, so the emulator-only console commands are available.
  // Set HERE and nowhere else -- the firmware compiles them and leaves the flag
  // false, which is what keeps both builds compiling the same sources.
  gEmuDebug = true;
  // Audio preview: no SDL, no board -- just a file you can listen to.
  if (wav) return wavMain(wav, demo);
  if (shot) return shotMode(shot, shotOut, shotLvl, shotIv, shotDex, cliLang);   // headless: no SDL at all
  g_crashFile = std::string(save) + ".crash";
  crashRestore();     // a simulated panic left its breadcrumb here
  nvsLoad(save);

  if (headless) {
    setup();
    if (cliLang >= 0) setLang((Lang)cliLang);
    while (!g_stdinEof || !g_rxBytes.empty()) {
      pumpStdin();
      loop();
      emuAdvanceMs(5);
      usleep(1000);
    }
    nvsSave(save);
    return 0;
  }

  if (SDL_Init(SDL_INIT_VIDEO) != 0) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
  SDL_Window *win = SDL_CreateWindow("TamaPoke (emulator)", SDL_WINDOWPOS_CENTERED,
                                     SDL_WINDOWPOS_CENTERED, PANEL * scale, PANEL * scale,
                                     SDL_WINDOW_ALLOW_HIGHDPI);
  SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
  SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB888,
                                       SDL_TEXTUREACCESS_STREAMING, PANEL, PANEL);

  printf("TamaPoke emulator — click to touch, drag to swipe, hold 3s to release.\n");
  printf("Type serial commands here (STATS, IV 31 31 31 31, EGG 150 1, LVL 73, WIPE...)\n");
  printf("Time scale x%u (suspended while you touch). Ctrl-C or close the window to quit.\n\n",
         emuTimeScale());

  setup();
  if (cliLang >= 0) setLang((Lang)cliLang);

  bool run = true;
  std::vector<uint32_t> px(PANEL * PANEL);
  while (run) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) run = false;
      // Every mouse event pulses the touch INT, the way the CST9217 does on the
      // board. The sketch ignores the panel entirely until that fires.
      else if (e.type == SDL_MOUSEBUTTONDOWN) {
        g_touchX = e.button.x / scale; g_touchY = e.button.y / scale; g_touchDown = true;
        emuFireInterrupt();
      } else if (e.type == SDL_MOUSEBUTTONUP) {
        g_touchDown = false;
        emuFireInterrupt();
      } else if (e.type == SDL_MOUSEMOTION && g_touchDown) {
        g_touchX = e.motion.x / scale; g_touchY = e.motion.y / scale;
        emuFireInterrupt();
      } else if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) run = false;
    }
    pumpStdin();
    loop();

    if (gfx && gfx->frameReady) {
      gfx->frameReady = false;
      const uint16_t *fb = gfx->buffer();
      for (int y = 0; y < PANEL; y++)
        for (int x = 0; x < PANEL; x++) {
          uint16_t c = fb[y * PANEL + x];
          uint32_t r = ((c >> 11) & 31) * 255 / 31;
          uint32_t g = ((c >> 5) & 63) * 255 / 63;
          uint32_t b = (c & 31) * 255 / 31;
          // dim what falls outside the round panel: those pixels exist in the
          // framebuffer but are not visible on the real hardware
          int dx = x - 233, dy = y - 233;
          if (dx * dx + dy * dy > 233 * 233) { r /= 4; g /= 4; b /= 4; }
          px[y * PANEL + x] = (r << 16) | (g << 8) | b;
        }
      SDL_UpdateTexture(tex, nullptr, px.data(), PANEL * 4);
      SDL_RenderCopy(ren, tex, nullptr, nullptr);
      SDL_RenderPresent(ren);
    }
    SDL_Delay(5);
  }

  nvsSave(save);
  printf("\nemu: state saved to %s\n", save);
  SDL_DestroyTexture(tex);
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
