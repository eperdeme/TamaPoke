// 7-language multi-screen visual invariant sweep.
//
// Renders key screens across all 7 languages (ES, EN, FR, DE, IT, PT, NL) and
// checks every rendered frame for:
//   1. gfx->frameReady == true (never forgets to flush)
//   2. !gfx->hasTextOverlap(&detail) (no colliding text boxes)
//   3. Round-bezel horizontal chord bounds for every drawn text run
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "i18n.h"
#include "world.h"
#include "items.h"
#include "deadline.h"
#include <cstdio>
#include <cstring>
#include <string>

uint32_t g_seed = 0x715A;
FakeSerial Serial;
FakeESP ESP;
FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0;
volatile bool g_touchDown = false;

void emuAdvanceMs(uint32_t ms);
void emuSetClockPaused(bool paused);
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup();
void render();
void ensureMon();
void openJukebox();
void openClock();
void startTrainerBattle(uint8_t idx, bool hard);
void startMemoGame();
void leaveMemo();
void startSack();
void pickDefault(uint8_t cap);
int uiSafeHalfWidth(int y);

extern Arduino_Canvas *gfx;
extern Pet pet;
extern Party party;
extern bool menuOpen, cardOpen, galleryOpen, galleryPick, galleryDirty, clockOpen, kbOpen;
extern bool partyOpen, partyPick, boxOpen, trainOpen, movePickOpen, evoPickOpen;
extern bool gymOpen, gymPick, playerOpen, medalsOpen, exploreOpen, expedTab;
extern bool teamOpen, worldOpen, quickOpen, townOpen, arenaOpen, towerOpen, raidOpen, fishOpen;
extern bool battleOpen, btlNewBadge, pickOpen, bagOpen, jukeOpen, memoOpen, lanOpen;
extern uint8_t menuPage, clockPage, cardPage, partyDetail, galleryFilter, galleryRegion;
extern uint16_t boxDetail, boxMoveFrom, movePickBox;
extern uint8_t townView, cafePage, playerPage, medalsPage, btlMenu, btlTrainGain, btlTrainWhich;
extern uint8_t pickTrainer, pickPage, raidRegion, raidStage;
extern uint16_t squadMask;
extern uint64_t btlWinUntil;
extern uint32_t btlWinCoins;
extern ItemKey btlWinItem;
extern bool pickHard;
extern bool sackOpen;
extern bool resetConfirm, releaseConfirm;
extern uint8_t choiceKind;
extern uint64_t choiceUntil, confirmUntil, partyBannerUntil;
extern char partyBannerName[20];
extern int16_t galleryDetail;

static void clearAll() {
  menuOpen = cardOpen = galleryOpen = galleryPick = clockOpen = kbOpen = false;
  partyOpen = partyPick = boxOpen = trainOpen = movePickOpen = evoPickOpen = false;
  gymOpen = gymPick = playerOpen = medalsOpen = exploreOpen = expedTab = false;
  teamOpen = worldOpen = quickOpen = townOpen = arenaOpen = towerOpen = raidOpen = fishOpen = false;
  battleOpen = pickOpen = bagOpen = jukeOpen = memoOpen = lanOpen = false;
  menuPage = clockPage = cardPage = partyDetail = 0;
  boxDetail = boxMoveFrom = movePickBox = 0;
  galleryFilter = galleryRegion = townView = cafePage = playerPage = medalsPage = btlMenu = 0;
  btlWinUntil = 0;
  sackOpen = false;
  resetConfirm = releaseConfirm = false;
  choiceKind = 0; choiceUntil = 0; confirmUntil = 0; partyBannerUntil = 0;
  pet.nick[0] = 0;
  setEnglishSpeciesNames(false);
}

struct ScreenCase {
  const char *name;
  void (*enter)();
};

static const ScreenCase SCREENS[] = {
  { "main", []() {} },
  { "egg", []() { pet.newEgg(); pet.chooseStarter(150); } },
  { "menu0", []() { menuOpen = true; menuPage = 0; } },
  { "menu1", []() { menuOpen = true; menuPage = 1; } },
  { "settings", []() { openClock(); clockPage = 0; } },
  { "settings_pkmn_en", []() { openClock(); clockPage = 0; setEnglishSpeciesNames(true); } },
  { "clock", []() { openClock(); clockPage = 1; } },
  { "game", []() { openClock(); clockPage = 2; } },
  { "card0", []() { cardOpen = true; cardPage = 0; } },
  { "card1", []() { cardOpen = true; cardPage = 1; } },
  { "card2", []() { cardOpen = true; cardPage = 2; } },
  { "card3", []() { cardOpen = true; cardPage = 3; } },
  { "movepick", []() { movePickOpen = true; } },
  { "evopick", []() {
      pet.dbgHatchAs(133, false);
      pet.ageMinutes = 40UL * MINUTES_PER_LEVEL;
      while (pet.hasLearnOffer()) pet.declineLearn();
      evoPickOpen = true;
  } },
  { "party", []() { partyOpen = true; } },
  { "partysheet", []() { partyOpen = true; partyDetail = 1; } },
  { "box", []() { partyOpen = true; boxOpen = true; } },
  { "boxswap", []() { partyOpen = true; boxOpen = true; boxMoveFrom = 1; } },
  { "boxsheet", []() { partyOpen = true; boxOpen = true; boxDetail = 1; } },
  { "boxmovepick", []() { partyOpen = true; boxOpen = true; boxDetail = 1; movePickBox = 1; movePickOpen = true; } },
  { "gallery_all", []() { galleryOpen = true; galleryDirty = true; galleryFilter = 0; } },
  { "gallery_hatched", []() { galleryOpen = true; galleryDirty = true; galleryFilter = 1; } },
  { "gallery_caught", []() { galleryOpen = true; galleryDirty = true; galleryFilter = 2; } },
  { "gallery_shiny", []() { galleryOpen = true; galleryDirty = true; galleryFilter = 3; } },
  { "player", []() { playerOpen = true; playerPage = 0; } },
  { "today", []() { medalsOpen = true; medalsPage = 0; } },
  { "medals", []() { medalsOpen = true; medalsPage = 1; } },
  { "train", []() { trainOpen = true; } },
  { "jukebox", []() { openJukebox(); } },
  { "team", []() { teamOpen = true; } },
  { "world", []() { worldOpen = true; } },
  { "quick", []() { quickOpen = true; } },
  { "explore", []() { exploreOpen = true; expedTab = false; } },
  { "exped", []() { exploreOpen = true; expedTab = true; } },
  { "town0", []() { townOpen = true; townView = 0; } },
  { "town1", []() { townOpen = true; townView = 1; } },
  { "town2", []() { townOpen = true; townView = 2; } },
  { "town3", []() { townOpen = true; townView = 3; } },
  { "town4", []() { townOpen = true; townView = 4; } },
  { "arena", []() { arenaOpen = true; } },
  { "gympick", []() { gymOpen = true; gymPick = true; } },
  { "gyms", []() { gymOpen = true; gymPick = false; } },
  { "pick", []() { pickTrainer = 2; pickHard = false; pickPage = 0; pickDefault(4); pickOpen = true; } },
  { "pick_box1", []() {
      PartyMon b{};
      b.dex = 3; b.level = 100; b.shiny = 1;
      b.ivAtk = b.ivDef = b.ivSpe = b.ivHp = 31;
      party.box[0] = b;
      party.boxSave();
      pickTrainer = 2; pickHard = false;
      pickDefault(5);
      squadMask |= (uint16_t)(1u << (1 + PARTY_FOLLOWERS));
      pickPage = 1;
      pickOpen = true;
  } },
  { "tower", []() { towerOpen = true; } },
  { "raid", []() { raidRegion = 0; raidStage = 1; raidOpen = true; } },
  { "btlmenu", []() { startTrainerBattle(3, false); btlMenu = 0; } },
  { "btlmoves", []() { startTrainerBattle(3, false); btlMenu = 1; } },
  { "win", []() {
      startTrainerBattle(2, true);
      btlNewBadge = true; btlWinUntil = deadlineIn(60000);
      btlTrainGain = 8; btlTrainWhich = 2; btlWinItem = IT_ULTRABALL; btlWinCoins = 90;
  } },
  { "quiz", []() { startMemoGame(); } },
  // The nightly chaos fuzz found both of these: the early-retire question and
  // its two cost lines collided, and the punching bag's hit counter reached
  // into its own prompt.
  { "retire_early", []() { choiceKind = 3; choiceUntil = deadlineIn(12000); } },
  { "retire_over_farewell", []() {
      // the widest CTA (an 11-char nickname) under the dialog that covers it
      snprintf(pet.nick, sizeof(pet.nick), "%s", "WWWWWWWWWWW");
      pet.ageMinutes = (uint32_t)gFarewellLevel * MINUTES_PER_LEVEL;
      pet.fullness = pet.joy = pet.energy = pet.hygiene = 100;
      while (pet.hasLearnOffer()) pet.declineLearn();
      choiceKind = 3; choiceUntil = deadlineIn(12000);
  } },
  { "party_banner_over_farewell", []() {
      snprintf(pet.nick, sizeof(pet.nick), "%s", "WWWWWWWWWWW");
      pet.ageMinutes = (uint32_t)gFarewellLevel * MINUTES_PER_LEVEL;
      pet.fullness = pet.joy = pet.energy = pet.hygiene = 100;
      while (pet.hasLearnOffer()) pet.declineLearn();
      snprintf(partyBannerName, sizeof(partyBannerName), "%s", "WWWWWWWWWWW");
      partyBannerUntil = deadlineIn(3500);
  } },
  { "sack", []() { startSack(); } },
  { "settings_reset_confirm", []() { openClock(); clockPage = 2; resetConfirm = true; } },
  { "box_release_confirm", []() { partyOpen = true; boxOpen = true; boxDetail = 1; releaseConfirm = true; } },
  { "main_long_species", []() {
      pet.dbgHatchAs(1006, true);
      pet.ageMinutes = 99UL * MINUTES_PER_LEVEL;
      while (pet.hasLearnOffer()) pet.declineLearn();
  } },
  { "card0_nick_sub", []() {
      pet.dbgHatchAs(1006, true);
      snprintf(pet.nick, sizeof(pet.nick), "%s", "MYBUDDY");
      cardOpen = true; cardPage = 0;
  } },
  { "card1_wide_types", []() {
      pet.dbgHatchAs(596, false);
      cardOpen = true; cardPage = 1;
  } },
  { "gallery_detail_long", []() {
      pet.dbgHatchAs(1006, true);
      galleryOpen = true; galleryDetail = 1006;
  } },
  { "farewell_long_species", []() {
      pet.dbgHatchAs(985, false);
      pet.ageMinutes = (uint32_t)gFarewellLevel * MINUTES_PER_LEVEL;
      pet.fullness = pet.joy = pet.energy = pet.hygiene = 100;
      while (pet.hasLearnOffer()) pet.declineLearn();
  } },
};

int main() {
  emuSetClockPaused(true);
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(1);
  pet.dbgHatchAs(6, false);
  pet.ageMinutes = 50UL * MINUTES_PER_LEVEL;
  pet.ivAtk = pet.ivDef = pet.ivSpe = pet.ivHp = 28;
  pet.trAtk = pet.trDef = pet.trSpe = 30;
  pet.relearnFromLevel();
  while (pet.hasLearnOffer()) pet.declineLearn();
  pet.renameTrainer("ASH");
  pet.lastSeenEpoch = 1767225600UL + 13 * 3600;
  pet.badges = 0x3F;
  pet.badgesHard = 0x07;
  pet.medals = 0x5B;
  pet.totalMedals = 12;
  pet.tunes = (uint16_t)((1u << TUNE_COUNT) - 1);
  gWorld.coins = 285;
  gWorld.towerBest = 11;
  gWorld.towerStreak = 4;
  gWorld.raidWins = 3;
  gWorld.expedActive = 1;
  gWorld.expedPlace = 1;
  gWorld.expedRemSec = 842;
  gWorld.expedEndEpoch = pet.lastSeenEpoch + 842;
  const int16_t teamDex[4] = { 9, 25, 143, 94 };
  for (int i = 0; i < 4; i++) {
    PartyMon m{};
    m.dex = teamDex[i];
    m.level = 42 + i * 3;
    m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 25;
    m.stateVersion = 1;
    party.replaceAt(i, m);
  }
  party.box[0] = party.slots[0];
  party.boxSave();

  int checks = 0;
  int overlaps = 0;
  int clips = 0;
  int missingFlush = 0;
  const int nScreens = (int)(sizeof(SCREENS) / sizeof(SCREENS[0]));
  for (int s = 0; s < nScreens; s++) {
    for (int l = 0; l < LANG_COUNT; l++) {
      clearAll();
      if (memoOpen) leaveMemo();
      setLang((Lang)l);
      // Restore Charizard after evopick mutated speciesId to Eevee.
      pet.dbgHatchAs(6, false);
      pet.ageMinutes = 50UL * MINUTES_PER_LEVEL;
      while (pet.hasLearnOffer()) pet.declineLearn();
      SCREENS[s].enter();
      ensureMon();

      gfx->frameReady = false;
      render();
      checks++;
      if (!gfx->frameReady) {
        printf("FAIL  visual flush: %s lang=%d did not flush\n", SCREENS[s].name, l);
        missingFlush++;
      }
      std::string detail;
      if (gfx->hasTextOverlap(&detail)) {
        printf("WARN  visual overlap: %s lang=%d: %s\n", SCREENS[s].name, l, detail.c_str());
        overlaps++;
      }
      for (const auto &t : gfx->drawnTexts) {
        int midY = t.y + t.h / 2;
        if (midY < 10) midY = 10;
        if (midY > 456) midY = 456;
        int half = uiSafeHalfWidth(midY) + 6;
        if (t.x < 233 - half || t.x + t.w > 233 + half) {
          printf("WARN  visual bezel: %s lang=%d \"%s\" x=%d..%d outside [%d..%d] at y=%d\n",
                 SCREENS[s].name, l, t.text.c_str(), t.x, t.x + t.w, 233 - half, 233 + half, midY);
          clips++;
        }
      }
    }
  }
  printf("INFO  visual sweep: %d frames (%d screens x %d langs), flush_fail=%d overlap=%d bezel_warn=%d\n",
         checks, nScreens, LANG_COUNT, missingFlush, overlaps, clips);
  if (missingFlush > 0 || overlaps > 0 || clips > 0) {
    printf("FAILURES\n");
    return 1;
  }
  printf("PASS 7-language visual sweep: %d frames clean (flush, zero overlap, bezel bounds)\n", checks);
  return 0;
}
