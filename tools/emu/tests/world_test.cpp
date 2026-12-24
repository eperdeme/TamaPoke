// World systems tests: WorldState serialization + .tpsave backup round-trip,
// Coins, Wild Expeditions, Town (Mart deal, Cafe taste, Park/Fishing, Center),
// Gym Rematches, Battle Tower, and 3-stage Den Raid.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "inventory.h"
#include "save.h"
#include "world.h"
#include "noart.h"
#include <cstdio>
#include <vector>
#ifndef TAMA_NATIVE_TEST
uint32_t g_seed = 48;
FakeSerial Serial;
FakeESP ESP;
FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0;
volatile bool g_touchDown = false;
bool wasPressed = false;
uint32_t millis() { return 0; }
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }
void sfxPlay(uint8_t) {}
#endif

static int bad = 0;
static void ck(bool ok, const char *what) {
  printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
  if (!ok) bad++;
}

static void wipeAllNvs() {
  Preferences p;
  if (p.begin("tamapoke", false)) { p.clear(); p.end(); }
  Preferences col;
  if (col.begin("tpcol", false)) { col.clear(); col.end(); }
  worldReset();
}

int main() {
  wipeAllNvs();
  gRegionArt = 0xFFFF;

  // ---- 1. WorldState binary encode / decode --------------------------------
  worldReset();
  gWorld.coins = 4321;
  gWorld.expedActive = 1;
  gWorld.expedPlace = 2;
  gWorld.expedDurIdx = 1;
  gWorld.expedRemSec = 900;
  gWorld.expedStartSteps = 120;
  gWorld.towerStreak = 14;
  gWorld.towerBest = 21;
  gWorld.rematchMask[0] = 0x001F;
  gWorld.rematchMask[GYM_REGIONS - 1] = 0x00FF;
  gWorld.cafeTriedMask = 0x05;
  gWorld.cafeOwnerDex = 25;
  gWorld.cafeOwnerHash = 0x3A;
  gWorld.raidWins = 7;
  gWorld.townVisits = 12;
  gWorld.fishBest = 5;

  uint8_t rec[WORLD_RECORD_BYTES] = {};
  ck(worldEncode(rec, sizeof(rec)) == WORLD_RECORD_BYTES, "worldEncode writes 70B tagged record");
  worldReset();
  ck(!worldDecode(rec + 6, 40), "short WRLD payload is rejected");
  ck(worldDecode(rec + 6, WORLD_PAYLOAD_BYTES), "valid WRLD payload decodes cleanly");
  ck(gWorld.coins == 4321 && gWorld.expedActive == 1 && gWorld.expedPlace == 2 &&
     gWorld.towerStreak == 14 && gWorld.towerBest == 21 &&
     gWorld.rematchMask[0] == 0x001F && gWorld.rematchMask[GYM_REGIONS - 1] == 0x00FF &&
     gWorld.raidWins == 7 && gWorld.fishBest == 5,
     "worldDecode restores every persisted field");

  // ---- 2. Pet + .tpsave backup / restore persistence & legacy reset --------
  wipeAllNvs();
  {
    Pet p; p.begin();
    Party col; col.begin();
    p.dbgHatchAs(25, false);
    p.saveNow();

    gWorld.coins = 777;
    gWorld.towerStreak = 4;
    gWorld.towerBest = 9;
    gWorld.rematchMask[0] = 0x0007;
    gWorld.raidWins = 3;
    p.saveNow();

    std::vector<uint8_t> blob(SAVE_TRANSFER_MAX);
    size_t sz = saveExport(blob.data(), blob.size());
    ck(sz > 0, "saveExport succeeds with WRLD state");

    wipeAllNvs();
    gWorld.coins = 99999; // poison RAM before restore
    ck(saveImport(blob.data(), sz), "saveImport restores WRLD backup");
    Pet p2; p2.begin();
    ck(gWorld.coins == 777 && gWorld.towerStreak == 4 && gWorld.towerBest == 9 &&
       gWorld.rematchMask[0] == 0x0007 && gWorld.raidWins == 3,
       "Pet::begin + saveImport preserve full WorldState across reboot");

    // Loading a clean new save without WRLD tail resets stale RAM state
    wipeAllNvs();
    gWorld.coins = 888;
    Pet legacy; legacy.begin();
    ck(gWorld.coins == 0 && gWorld.raidWins == 0 && gWorld.towerBest == 0,
       "fresh save resets WorldState instead of keeping stale RAM");
  }

  // ---- 3. Coins clamp / spend ----------------------------------------------
  worldReset();
  ck(worldAddCoins(50) == 50 && !worldSpendCoins(60) && gWorld.coins == 50,
     "worldSpendCoins refuses overdraft without mutating balance");
  ck(worldSpendCoins(20) && gWorld.coins == 30, "worldSpendCoins deducts exact price");
  worldAddCoins(WORLD_COINS_MAX + 500);
  ck(gWorld.coins == WORLD_COINS_MAX, "worldAddCoins clamps at WORLD_COINS_MAX");

  // ---- 4. Expeditions: RTC + millis fallback + 200-step bonus --------------
  wipeAllNvs();
  {
    Pet p; p.begin();
    p.dbgHatchAs(6, false);
    p.stepCount = 100;
    Inventory inv; inv.begin();

    ck(worldCanStartExped(p), "live awake pet can start expedition");
    ck(worldExpedStart(p, 1, 0, 1000, 5000), "expedition starts with RTC epoch");
    ck(!worldCanStartExped(p), "second expedition blocked while active");

    ItemKey drops[4] = {};
    uint8_t dropN = 0;
    uint32_t coins = 0;
    ck(!worldExpedReady(1400, 6000) && !worldExpedClaim(p, inv, 1400, 6000, drops, &dropN, &coins),
       "early expedition cannot be claimed");

    // Advance steps past EXPED_STEP_BONUS (200) and advance epoch to completion
    p.stepCount = 100 + EXPED_STEP_BONUS;
    ck(worldExpedReady(1900, 9000), "expedition ready at exact end epoch");
    ck(worldExpedClaim(p, inv, 1900, 9000, drops, &dropN, &coins),
       "ready expedition claims cleanly");
    ck(dropN >= 1 && dropN <= 2 && coins == 25,
       "15m + 200 steps grants 1-2 drops and +10 bonus Coins (15 + 10)");

    // 30m expedition (durIdx = 1) + 200 steps grants exactly 2 drops (1 base + 1 bonus) and 40C (30 + 10)
    ck(worldExpedStart(p, 1, 1, 2000, 10000), "30m expedition starts");
    p.stepCount = 100 + EXPED_STEP_BONUS * 2;
    ck(worldExpedClaim(p, inv, 3800, 11000, drops, &dropN, &coins), "30m expedition claims");
    ck(dropN == 2 && coins == 40, "30m + 200 steps grants 2 drops and 40 Coins");

    // Millis fallback when epoch is 0
    ck(worldExpedStart(p, 0, 0, 0, 1000), "expedition starts without RTC using millis fallback");
    worldExpedTick(0, 1000 + 899000UL);
    ck(!worldExpedReady(0, 1000 + 899000UL), "millis fallback waits full 900s");
    worldExpedTick(0, 1000 + 900000UL);
    ck(worldExpedReady(0, 1000 + 900000UL), "millis fallback completes at 900s");
  }

  // ---- 5. Town: Mart -30% deal, Cafe taste + owner change, Park, Center ----
  wipeAllNvs();
  {
    Pet p; p.begin();
    p.dbgHatchAs(25, false);
    p.ivAtk = 11; p.ivDef = 17; p.ivSpe = 23; p.ivHp = 29;
    p.energy = 30; p.hygiene = 20; p.joy = 30;
    Inventory inv; inv.begin();
    worldAddCoins(500);

    const uint32_t day = 4;
    const uint8_t dealRow = martDealRow(day);
    const uint16_t base = martRowBasePrice(dealRow);
    const uint16_t dealPrice = martRowPrice(dealRow, day);
    ck(dealPrice == (uint16_t)(base * 70U / 100U) && martRowOnDeal(dealRow, day),
       "mart daily deal discounts by 30%");
    const uint32_t beforeCoins = gWorld.coins;
    ck(martBuyRow(p, inv, dealRow, day), "buying mart deal item succeeds");
    ck(beforeCoins - gWorld.coins == dealPrice && !martRowOnDeal(dealRow, day) &&
       martRowPrice(dealRow, day) == base,
       "daily -30% deal is single-use per day");

    // Cafe: deterministic liked/disliked taste + owner switch resets cafeTriedMask
    uint8_t liked = 0, disliked = 0;
    cafeTasteOf(p, &liked, &disliked);
    ck(liked < FLAVOR_COUNT && disliked < FLAVOR_COUNT && liked != disliked,
       "cafe computes distinct liked and disliked flavors");
    int8_t react = 0;
    ck(cafeBuyTreat(p, liked, &react) && react == 1 && cafeTried(p, liked),
       "cafe favorite flavor gives +1 reaction and marks tried");
    p.dbgHatchAs(133, false);
    cafeSyncOwner(p);
    ck(!cafeTried(p, liked) && cafeKnownFavorite(p) == -1,
       "switching active companion resets cafeTriedMask");

    // Park: visitor + daily greet + first daily fishing bonus
    int16_t vis = parkVisitorSpecies(day, 14);
    ck(vis >= 1 && vis <= DEX_COUNT && speciesShowable(vis), "park visitor is showable species");
    p.lastSeenEpoch = day * 86400UL + 12 * 3600UL;
    uint32_t gCoins = 0; uint8_t gJoy = 0;
    const uint32_t beforeGreet = gWorld.coins;
    ck(!parkGreetedToday(p) && parkGreetVisitor(p, &gCoins, &gJoy) &&
       gCoins == 10 && gWorld.coins == beforeGreet + 10 && parkGreetedToday(p),
       "first daily park visitor greet pays +10C and marks greeted");
    ck(!parkGreetVisitor(p, &gCoins, &gJoy) && gWorld.coins == beforeGreet + 10,
       "second same-day park visitor greet does not double-pay");
    p.lastSeenEpoch = (day + 1) * 86400UL + 12 * 3600UL;
    ck(!parkGreetedToday(p), "park visitor greet resets on the next day");
    p.lastSeenEpoch = day * 86400UL + 12 * 3600UL;
    uint32_t fCoins = 0; ItemKey fItem = ITEM_NONE;
    ck(parkFishCatch(p, inv, 1, &fCoins, &fItem) && fCoins == 15 && fItem != ITEM_NONE,
       "first daily catch pays item + bonus Coins");
    uint32_t fCoins2 = 0; ItemKey fItem2 = ITEM_NONE;
    ck(parkFishCatch(p, inv, 3, &fCoins2, &fItem2) && fCoins2 == 10 && fItem2 == ITEM_NONE,
       "subsequent same-day catches keep coin streak without duplicating daily item");

    // Center: first visit free, second paid (20C), fails when coins < 20
    p.energy = 10; p.hygiene = 10;
    ck(centerNurseFreeAvailable(p) && centerNurseCost(p) == 0 && centerNurseBoost(p),
       "center first daily heal is free and restores energy/hygiene");
    ck(!centerNurseFreeAvailable(p) && centerNurseCost(p) == TOWN_CENTER_PRICE,
       "second same-day center heal charges TOWN_CENTER_PRICE");
    gWorld.coins = TOWN_CENTER_PRICE - 1;
    ck(!centerNurseBoost(p), "center paid heal fails with insufficient Coins");
  }

  // ---- 6. Gym Rematches, Battle Tower & Den Raid ---------------------------
  wipeAllNvs();
  {
    Pet p; p.begin();
    p.dbgHatchAs(149, false);
    Inventory inv; inv.begin();

    ck(!rematchUnlocked(p, 0), "gym rematch locked before beating region champion");
    p.winBadge(0, TRAINER_COUNT - 1, false);
    ck(rematchUnlocked(p, 0) && rematchTrainerOpen(p, 0, 0) && !rematchTrainerOpen(p, 0, 1),
       "rematch unlocks sequentially starting at leader 0 once champion defeated");
    TrainerMon rteam[TRAINER_TEAM_MAX] = {};
    uint8_t rn = rematchBuildTeam(0, 0, rteam);
    ck(rn > 0 && rteam[0].level == rematchLevel(TRAINER_SETS[0].list[0].team[0].level),
       "rematch builds scaled and evolved leader team");
    rematchRecordWin(0, 0);
    ck(rematchTrainerWon(0, 0) && rematchTrainerOpen(p, 0, 1),
       "recording rematch win unlocks next leader");

    // Tower
    TowerTeam tt = {};
    ck(towerFloor() == 1 && towerTeamFor(1, gWorld.towerSeed, tt) &&
       tt.count == TOWER_TEAM_SIZE && tt.mon[0].level == TOWER_LEVEL,
       "tower generates valid Lv.50 3v3 team on floor 1");
    for (int w = 0; w < TOWER_REWARD_EVERY; w++) {
      uint32_t wc = 0; ItemKey wd = ITEM_NONE;
      towerOnWin(p, inv, &wc, &wd);
      if (w == TOWER_REWARD_EVERY - 1) ck(wd != ITEM_NONE, "7th tower win awards item drop");
    }
    ck(gWorld.towerStreak == TOWER_REWARD_EVERY && gWorld.towerBest == TOWER_REWARD_EVERY,
       "tower tracks streak and best");
    towerOnLoss();
    ck(gWorld.towerStreak == 0 && gWorld.towerBest == TOWER_REWARD_EVERY,
       "tower loss resets streak while preserving best");

    // Den Raid
    int16_t d0 = 0, d2 = 0; uint8_t l0 = 0, l2 = 0, hp0 = 0, hp2 = 0;
    ck(raidBuildStageFoe(0, 0, 12345UL, &d0, &l0, &hp0) &&
       raidBuildStageFoe(0, 2, 12345UL, &d2, &l2, &hp2) &&
       speciesShowable(d0) && speciesShowable(d2) && l2 > l0 && hp2 > hp0,
       "raid scales boss level and HP% cleanly from stage 1 to stage 3");
    uint32_t rc = 0; ItemKey rdrop = ITEM_NONE;
    raidOnClear(p, inv, &rc, &rdrop);
    ck(gWorld.raidWins == 1 && rc == 50, "raid clear increments wins and awards 50 Coins");
  }

  printf("%s\n", bad ? "FAILURES" : "all good");
  return bad ? 1 : 0;
}
