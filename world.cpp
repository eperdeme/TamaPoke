#include "world.h"
#include "pet.h"
#include "inventory.h"
#include "ckpt.h"
#include "noart.h"
#include <string.h>

WorldState gWorld;

static const uint16_t EXPED_SECS[EXPED_DURS] = { 15 * 60, 30 * 60, 60 * 60 };
static const uint16_t EXPED_COINS[EXPED_DURS] = { 15, 30, 55 };

static uint32_t xorshift32(uint32_t &s) {
  if (!s) s = 0x544F5752UL;
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return s;
}

static uint16_t speciesBst(int16_t d) {
  if (d < 1 || d > DEX_COUNT) return 0;
  const DexEntry &e = DEX_TBL[d];
  return (uint16_t)e.bHp + e.bAtk + e.bDef + e.bSpe + e.bSpA + e.bSpD;
}

static uint8_t cafeOwnerTag(const Pet &p) {
  return (uint8_t)((p.ivAtk * 3u + p.ivDef * 5u + p.ivSpe * 7u + p.ivHp * 11u) & 0xFFu);
}

void worldReset() {
  gWorld = WorldState();
}

uint16_t worldEncode(uint8_t *out, size_t cap) {
  static_assert(GYM_REGIONS == 9, "append new rematchMask entries past offset 64");
  if (!out || cap < WORLD_RECORD_BYTES) return 0;
  memset(out, 0, WORLD_RECORD_BYTES);
  ckptWr32(out + 0, WORLD_MAGIC);
  ckptWr16(out + 4, WORLD_PAYLOAD_BYTES);
  uint8_t *b = out + 6;
  ckptWr32(b + 0, gWorld.coins);
  ckptWr32(b + 4, gWorld.expedEndEpoch);
  ckptWr32(b + 8, gWorld.expedStartSteps);
  b[12] = gWorld.expedPlace;
  b[13] = gWorld.expedDurIdx;
  ckptWr16(b + 14, gWorld.expedRemSec);
  ckptWr16(b + 16, gWorld.towerStreak);
  ckptWr16(b + 18, gWorld.towerBest);
  ckptWr32(b + 20, gWorld.towerSeed ? gWorld.towerSeed : 0x544F5752UL);
  for (uint8_t r = 0; r < GYM_REGIONS; r++)
    ckptWr16(b + 24 + r * 2, gWorld.rematchMask[r]);
  ckptWr32(b + 42, gWorld.townDay);
  b[46] = gWorld.townJoyToday;
  b[47] = gWorld.townBondToday;
  b[48] = gWorld.townFlagsToday;
  b[49] = gWorld.cafeTriedMask;
  int16_t odex = gWorld.cafeOwnerDex;
  memcpy(b + 50, &odex, 2);
  b[52] = gWorld.cafeOwnerHash;
  ckptWr16(b + 53, gWorld.raidWins);
  ckptWr16(b + 55, gWorld.townVisits);
  ckptWr16(b + 57, gWorld.fishBest);
  b[59] = gWorld.expedActive;
  return WORLD_RECORD_BYTES;
}

bool worldDecode(const uint8_t *in, size_t len) {
  if (!in || len < 59) return false;
  worldReset();
  gWorld.coins = ckptRd32(in + 0);
  if (gWorld.coins > WORLD_COINS_MAX) gWorld.coins = WORLD_COINS_MAX;
  gWorld.expedEndEpoch = ckptRd32(in + 4);
  gWorld.expedStartSteps = ckptRd32(in + 8);
  gWorld.expedPlace = in[12] < EXPED_PLACES ? in[12] : 0;
  gWorld.expedDurIdx = in[13] < EXPED_DURS ? in[13] : 0;
  gWorld.expedRemSec = ckptRd16(in + 14);
  gWorld.towerStreak = ckptRd16(in + 16);
  if (gWorld.towerStreak > TOWER_STREAK_MAX) gWorld.towerStreak = TOWER_STREAK_MAX;
  gWorld.towerBest = ckptRd16(in + 18);
  if (gWorld.towerBest < gWorld.towerStreak) gWorld.towerBest = gWorld.towerStreak;
  gWorld.towerSeed = ckptRd32(in + 20);
  if (!gWorld.towerSeed) gWorld.towerSeed = 0x544F5752UL;
  for (uint8_t r = 0; r < GYM_REGIONS; r++)
    gWorld.rematchMask[r] = ckptRd16(in + 24 + r * 2);
  gWorld.townDay = ckptRd32(in + 42);
  gWorld.townJoyToday = in[46] <= TOWN_JOY_DAY ? in[46] : TOWN_JOY_DAY;
  gWorld.townBondToday = in[47] <= TOWN_BOND_DAY ? in[47] : TOWN_BOND_DAY;
  gWorld.townFlagsToday = in[48];
  gWorld.cafeTriedMask = in[49] & 0x1F;
  memcpy(&gWorld.cafeOwnerDex, in + 50, 2);
  gWorld.cafeOwnerHash = in[52];
  gWorld.raidWins = ckptRd16(in + 53);
  gWorld.townVisits = ckptRd16(in + 55);
  gWorld.fishBest = ckptRd16(in + 57);
  if (len >= 60) gWorld.expedActive = in[59] ? 1 : 0;
  else gWorld.expedActive = (gWorld.expedEndEpoch || gWorld.expedRemSec) ? 1 : 0;
  return true;
}

uint32_t worldAddCoins(uint32_t amt) {
  uint32_t sum = gWorld.coins + amt;
  if (sum < gWorld.coins || sum > WORLD_COINS_MAX) sum = WORLD_COINS_MAX;
  gWorld.coins = sum;
  return gWorld.coins;
}

bool worldSpendCoins(uint32_t amt) {
  if (gWorld.coins < amt) return false;
  gWorld.coins -= amt;
  return true;
}

uint32_t worldEffectiveDay(const Pet &p) {
  uint32_t d = p.lastSeenEpoch ? (p.lastSeenEpoch / 86400UL) : 0;
  return d ? d : 1;
}

void worldSyncDay(uint32_t day) {
  if (!day) day = 1;
  if (gWorld.townDay != day) {
    gWorld.townDay = day;
    gWorld.townJoyToday = 0;
    gWorld.townBondToday = 0;
    gWorld.townFlagsToday = 0;
  }
}

uint16_t worldExpedDurationSec(uint8_t durIdx) {
  return durIdx < EXPED_DURS ? EXPED_SECS[durIdx] : EXPED_SECS[0];
}

bool worldExpedActive() {
  return gWorld.expedActive != 0;
}

bool worldCanStartExped(const Pet &p) {
  return !p.isEgg() && !p.sleeping && p.ceremony == CER_NONE && !worldExpedActive();
}

bool worldExpedStart(const Pet &p, uint8_t place, uint8_t durIdx,
                     uint32_t nowEpoch, uint32_t nowMs) {
  if (!worldCanStartExped(p) || place >= EXPED_PLACES || durIdx >= EXPED_DURS) return false;
  uint16_t durSec = EXPED_SECS[durIdx];
  gWorld.expedActive = 1;
  gWorld.expedPlace = place;
  gWorld.expedDurIdx = durIdx;
  gWorld.expedStartSteps = p.stepCount;
  gWorld.expedRemSec = durSec;
  gWorld.expedEndEpoch = nowEpoch ? (nowEpoch + durSec) : 0;
  gWorld.expedLastTickMs = nowMs;
  return true;
}

void worldExpedTick(uint32_t nowEpoch, uint32_t nowMs) {
  if (!gWorld.expedActive) return;
  if (nowEpoch > 0 && gWorld.expedEndEpoch > 0) {
    if (nowEpoch >= gWorld.expedEndEpoch) {
      gWorld.expedRemSec = 0;
    } else {
      uint32_t rem = gWorld.expedEndEpoch - nowEpoch;
      gWorld.expedRemSec = rem > 65535UL ? 65535 : (uint16_t)rem;
    }
    gWorld.expedLastTickMs = nowMs;
    return;
  }
  if (!gWorld.expedLastTickMs) {
    gWorld.expedLastTickMs = nowMs;
    return;
  }
  uint32_t dt = nowMs - gWorld.expedLastTickMs;
  if (dt >= 1000UL) {
    uint32_t sec = dt / 1000UL;
    gWorld.expedLastTickMs += sec * 1000UL;
    gWorld.expedRemSec = (sec >= gWorld.expedRemSec) ? 0 : (uint16_t)(gWorld.expedRemSec - sec);
  }
}

uint16_t worldExpedRemainingSec(uint32_t nowEpoch, uint32_t nowMs) {
  worldExpedTick(nowEpoch, nowMs);
  return gWorld.expedActive ? gWorld.expedRemSec : 0;
}

bool worldExpedReady(uint32_t nowEpoch, uint32_t nowMs) {
  return gWorld.expedActive && worldExpedRemainingSec(nowEpoch, nowMs) == 0;
}

uint32_t worldExpedStepsWalked(const Pet &p) {
  if (!gWorld.expedActive) return 0;
  return p.stepCount >= gWorld.expedStartSteps ? (p.stepCount - gWorld.expedStartSteps) : p.stepCount;
}

bool worldExpedClaim(Pet &p, Inventory &inv, uint32_t nowEpoch, uint32_t nowMs,
                     ItemKey *outDrops, uint8_t *outDropN, uint32_t *outCoins) {
  if (!worldExpedReady(nowEpoch, nowMs)) return false;
  uint32_t walked = worldExpedStepsWalked(p);
  uint32_t seed = (uint32_t)(p.lastSeenEpoch ^ (uint32_t)p.speciesId * 2654435761UL ^ walked ^ nowMs);
  uint8_t dur = gWorld.expedDurIdx < EXPED_DURS ? gWorld.expedDurIdx : 0;
  uint8_t want = (dur == 0) ? (uint8_t)(xorshift32(seed) & 1u) : dur;
  if (walked >= EXPED_STEP_BONUS) want++;
  if (want > 4) want = 4;

  ItemKey got[4] = {};
  uint8_t gotN = 0;
  for (uint8_t i = 0; i < want; i++) {
    uint32_t r = xorshift32(seed);
    ItemKey k = inv.grantWeightedDrop(r, got, gotN);
    if (k != ITEM_NONE) got[gotN++] = k;
  }
  uint32_t coins = EXPED_COINS[gWorld.expedDurIdx < EXPED_DURS ? gWorld.expedDurIdx : 0] +
                   (walked >= EXPED_STEP_BONUS ? 10U : 0U);
  worldAddCoins(coins);

  p.joy = (uint8_t)(p.joy + 10 > 100 ? 100 : p.joy + 10);
  if (p.bond < 100) p.bond++;

  gWorld.expedActive = 0;
  gWorld.expedEndEpoch = 0;
  gWorld.expedRemSec = 0;
  gWorld.expedStartSteps = 0;

  if (outDrops) for (uint8_t i = 0; i < gotN; i++) outDrops[i] = got[i];
  if (outDropN) *outDropN = gotN;
  if (outCoins) *outCoins = coins;
  p.saveNow();
  inv.save();
  return true;
}

uint8_t townLikeOf(const Pet &p, uint8_t place) {
  if (p.speciesId < 1 || p.speciesId > DEX_COUNT || place >= TOWN_PLACES) return TOWN_MEH;
  const DexEntry &d = DEX_TBL[p.speciesId];
  uint8_t fav = (uint8_t)(((uint16_t)p.speciesId + cafeOwnerTag(p)) % TOWN_PLACES);
  if (place == fav) return TOWN_LIKE;
  if (place == TOWN_CAFE && (d.type1 == T_FIRE || d.type1 == T_NORMAL || d.type2 == T_FIRE))
    return TOWN_LIKE;
  if (place == TOWN_PARK && (d.type1 == T_GRASS || d.type1 == T_BUG || d.type1 == T_FLYING))
    return TOWN_LIKE;
  if (place == TOWN_CENTER && (d.type1 == T_FAIRY || d.type1 == T_PSYCHIC || d.type1 == T_NORMAL))
    return TOWN_LIKE;
  if (place == TOWN_MART && (d.type1 == T_ELECTRIC || d.type1 == T_STEEL || d.type1 == T_DARK))
    return TOWN_LIKE;
  uint8_t meh = (uint8_t)((fav + 2) % TOWN_PLACES);
  return place == meh ? TOWN_DISLIKE : TOWN_MEH;
}

bool townCanGo(const Pet &p) {
  return !p.isEgg() && !p.sleeping && p.ceremony == CER_NONE &&
         !worldExpedActive() && p.energy >= TOWN_ENERGY_MIN;
}

bool townVisit(Pet &p, uint8_t place, uint8_t *outLike, uint8_t *outJoy, uint8_t *outBond) {
  if (!townCanGo(p) || place >= TOWN_PLACES) return false;
  worldSyncDay(worldEffectiveDay(p));
  uint8_t like = townLikeOf(p, place);
  uint8_t wantJoy = (like == TOWN_LIKE) ? 15 : (like == TOWN_MEH ? 8 : 4);
  uint8_t wantBond = (like == TOWN_LIKE) ? 2 : (like == TOWN_MEH ? 1 : 0);
  uint8_t roomJoy = gWorld.townJoyToday < TOWN_JOY_DAY ? (uint8_t)(TOWN_JOY_DAY - gWorld.townJoyToday) : 0;
  uint8_t giveJoy = wantJoy < roomJoy ? wantJoy : roomJoy;
  uint8_t roomBond = gWorld.townBondToday < TOWN_BOND_DAY ? (uint8_t)(TOWN_BOND_DAY - gWorld.townBondToday) : 0;
  uint8_t giveBond = wantBond < roomBond ? wantBond : roomBond;

  p.energy = p.energy > TOWN_ENERGY_COST ? (uint8_t)(p.energy - TOWN_ENERGY_COST) : 0;
  p.joy = (uint8_t)(p.joy + giveJoy > 100 ? 100 : p.joy + giveJoy);
  p.bond = (uint8_t)(p.bond + giveBond > 100 ? 100 : p.bond + giveBond);
  gWorld.townJoyToday = (uint8_t)(gWorld.townJoyToday + giveJoy);
  gWorld.townBondToday = (uint8_t)(gWorld.townBondToday + giveBond);
  if (gWorld.townVisits < 65535U) gWorld.townVisits++;

  if (outLike) *outLike = like;
  if (outJoy) *outJoy = giveJoy;
  if (outBond) *outBond = giveBond;
  p.saveNow();
  return true;
}

uint8_t martDealRow(uint32_t day) {
  return (uint8_t)((day ? day : 1) % MART_ROWS);
}

ItemKey martRowItem(uint8_t row, uint32_t day) {
  switch (row) {
    case 0: return IT_POKEBALL;
    case 1: return IT_GREATBALL;
    case 2: return IT_ULTRABALL;
    case 3: return (ItemKey)(IT_PROTEIN + ((day ? day : 1) % 3));
    default: return ITEM_NONE;
  }
}

uint16_t martRowBasePrice(uint8_t row) {
  static const uint16_t BASE[MART_ROWS] = { 25, 60, 120, 150 };
  return row < MART_ROWS ? BASE[row] : 0;
}

bool martRowOnDeal(uint8_t row, uint32_t day) {
  worldSyncDay(day);
  return row == martDealRow(day) && !(gWorld.townFlagsToday & WFLAG_MART_DEAL);
}

uint16_t martRowPrice(uint8_t row, uint32_t day) {
  uint16_t base = martRowBasePrice(row);
  if (!base) return 0;
  return martRowOnDeal(row, day) ? (uint16_t)(base * 70U / 100U) : base;
}

bool martBuyRow(Pet &p, Inventory &inv, uint8_t row, uint32_t day) {
  if (row >= MART_ROWS) return false;
  worldSyncDay(day);
  ItemKey k = martRowItem(row, day);
  if (!itemValid(k) || inv.count(k) >= BAG_STACK_MAX) return false;
  bool deal = martRowOnDeal(row, day);
  uint16_t price = martRowPrice(row, day);
  if (!worldSpendCoins(price)) return false;
  if (!inv.add(k, 1)) {
    worldAddCoins(price);
    return false;
  }
  if (deal) gWorld.townFlagsToday |= WFLAG_MART_DEAL;
  inv.save();
  p.saveNow();
  return true;
}

void cafeTasteOf(const Pet &p, uint8_t *outLiked, uint8_t *outDisliked) {
  uint16_t h = (uint16_t)cafeOwnerTag(p) + (uint16_t)(p.speciesId > 0 ? p.speciesId : 1);
  uint8_t liked = (uint8_t)(h % FLAVOR_COUNT);
  uint8_t disliked = (uint8_t)((liked + 1 + (h / FLAVOR_COUNT) % (FLAVOR_COUNT - 1)) % FLAVOR_COUNT);
  if (outLiked) *outLiked = liked;
  if (outDisliked) *outDisliked = disliked;
}

void cafeSyncOwner(const Pet &p) {
  uint8_t tag = cafeOwnerTag(p);
  if (gWorld.cafeOwnerDex != p.speciesId || gWorld.cafeOwnerHash != tag) {
    gWorld.cafeOwnerDex = p.speciesId;
    gWorld.cafeOwnerHash = tag;
    gWorld.cafeTriedMask = 0;
  }
}

bool cafeTried(const Pet &p, uint8_t flavor) {
  if (flavor >= FLAVOR_COUNT) return false;
  if (gWorld.cafeOwnerDex != p.speciesId || gWorld.cafeOwnerHash != cafeOwnerTag(p))
    return false;
  return (gWorld.cafeTriedMask & (uint8_t)(1u << flavor)) != 0;
}

int8_t cafeKnownFavorite(const Pet &p) {
  uint8_t liked = 0, disliked = 0;
  cafeTasteOf(p, &liked, &disliked);
  return cafeTried(p, liked) ? (int8_t)liked : -1;
}

bool cafeBuyTreat(Pet &p, uint8_t flavor, int8_t *outReaction) {
  if (p.isEgg() || p.sleeping || p.ceremony != CER_NONE || flavor >= FLAVOR_COUNT) return false;
  if (!worldSpendCoins(TOWN_CAFE_PRICE)) return false;
  cafeSyncOwner(p);
  uint8_t liked = 0, disliked = 0;
  cafeTasteOf(p, &liked, &disliked);
  int8_t react = (flavor == liked) ? 1 : (flavor == disliked ? -1 : 0);
  uint8_t addFood = react > 0 ? 35 : (react == 0 ? 25 : 15);
  uint8_t addJoy  = react > 0 ? 18 : (react == 0 ? 10 : 4);
  uint8_t addBond = react > 0 ? 2  : (react == 0 ? 1  : 0);
  p.fullness = (uint8_t)(p.fullness + addFood > 100 ? 100 : p.fullness + addFood);
  p.joy = (uint8_t)(p.joy + addJoy > 100 ? 100 : p.joy + addJoy);
  p.bond = (uint8_t)(p.bond + addBond > 100 ? 100 : p.bond + addBond);
  gWorld.cafeTriedMask |= (uint8_t)(1u << flavor);
  if (outReaction) *outReaction = react;
  p.saveNow();
  return true;
}

int16_t parkVisitorSpecies(uint32_t day, uint8_t hour) {
  uint32_t seed = (day ? day : 1) * 1103515245UL + (uint32_t)hour * 12345UL + 77UL;
  for (int tries = 0; tries < 64; tries++) {
    int16_t d = (int16_t)(1 + (xorshift32(seed) % DEX_COUNT));
    if (speciesShowable(d)) return d;
  }
  return 25;
}

bool parkGreetedToday(const Pet &p) {
  uint32_t day = worldEffectiveDay(p);
  if (gWorld.townDay != day) return false;
  return (gWorld.townFlagsToday & WFLAG_PARK_GREET) != 0;
}

bool parkGreetVisitor(Pet &p, uint32_t *outCoins, uint8_t *outJoy) {
  if (outCoins) *outCoins = 0;
  if (outJoy) *outJoy = 0;
  if (p.isEgg() || p.sleeping || p.ceremony != CER_NONE) return false;
  uint32_t day = worldEffectiveDay(p);
  worldSyncDay(day);
  if (gWorld.townFlagsToday & WFLAG_PARK_GREET) return false;
  gWorld.townFlagsToday |= WFLAG_PARK_GREET;
  worldAddCoins(10U);
  uint8_t beforeJoy = p.joy;
  p.joy = (uint8_t)(p.joy + 10 > 100 ? 100 : p.joy + 10);
  if (p.bond < 100) p.bond++;
  if (outCoins) *outCoins = 10U;
  if (outJoy) *outJoy = (uint8_t)(p.joy - beforeJoy);
  p.saveNow();
  return true;
}

bool parkFishCatch(Pet &p, Inventory &inv, uint16_t streak,
                   uint32_t *outCoins, ItemKey *outItem) {
  if (p.isEgg() || p.sleeping || p.ceremony != CER_NONE) return false;
  uint32_t day = worldEffectiveDay(p);
  worldSyncDay(day);
  if (streak > gWorld.fishBest) gWorld.fishBest = streak;
  uint32_t coins = 5U + (streak >= 3 ? 5U : 0U);
  ItemKey item = ITEM_NONE;
  if (!(gWorld.townFlagsToday & WFLAG_FISH_ITEM)) {
    gWorld.townFlagsToday |= WFLAG_FISH_ITEM;
    uint32_t roll = (uint32_t)(day * 131U + streak * 17U + p.speciesId);
    item = inv.grantWeightedDrop(roll);
    coins += 10U;
    inv.save();
  }
  worldAddCoins(coins);
  p.joy = (uint8_t)(p.joy + 6 > 100 ? 100 : p.joy + 6);
  if (outCoins) *outCoins = coins;
  if (outItem) *outItem = item;
  p.saveNow();
  return true;
}

bool centerNurseFreeAvailable(const Pet &p) {
  uint32_t day = worldEffectiveDay(p);
  if (gWorld.townDay != day) return true;
  return (gWorld.townFlagsToday & WFLAG_CENTER_FREE) == 0;
}

uint16_t centerNurseCost(const Pet &p) {
  return centerNurseFreeAvailable(p) ? 0 : TOWN_CENTER_PRICE;
}

bool centerNurseBoost(Pet &p) {
  if (p.isEgg() || p.ceremony != CER_NONE) return false;
  uint32_t day = worldEffectiveDay(p);
  worldSyncDay(day);
  uint16_t cost = centerNurseCost(p);
  if (cost && !worldSpendCoins(cost)) return false;
  if (!cost) gWorld.townFlagsToday |= WFLAG_CENTER_FREE;
  p.energy = 100;
  p.hygiene = 100;
  p.poops = 0;
  p.joy = (uint8_t)(p.joy + 15 > 100 ? 100 : p.joy + 15);
  p.saveNow();
  return true;
}

bool rematchUnlocked(const Pet &p, uint8_t region) {
  return region < GYM_REGIONS && p.hasBadge(region, TRAINER_COUNT - 1, false);
}

bool rematchTrainerWon(uint8_t region, uint8_t idx) {
  return region < GYM_REGIONS && idx < TRAINER_COUNT &&
         (gWorld.rematchMask[region] & (uint16_t)(1u << idx)) != 0;
}

bool rematchTrainerOpen(const Pet &p, uint8_t region, uint8_t idx) {
  if (!rematchUnlocked(p, region) || idx >= TRAINER_COUNT) return false;
  return idx == 0 || rematchTrainerWon(region, (uint8_t)(idx - 1));
}

uint8_t rematchLevel(uint8_t baseLvl) {
  uint16_t lv = (uint16_t)baseLvl * 5U / 4U + 10U;
  return lv > MAX_TRAINER_LEVEL ? MAX_TRAINER_LEVEL : (uint8_t)lv;
}

int16_t worldEvolveForLevel(int16_t dex, uint8_t lvl) {
  for (int hop = 0; hop < 4; hop++) {
    if (dex < 1 || dex > DEX_COUNT) break;
    int16_t nxt = (int16_t)DEX_TBL[dex].evolvesTo;
    uint8_t gate = DEX_TBL[dex].evolveLevel;
    if (!nxt || !gate || lvl < gate || !speciesShowable(nxt)) break;
    dex = nxt;
  }
  return dex;
}

uint8_t rematchBuildTeam(uint8_t region, uint8_t idx, TrainerMon out[TRAINER_TEAM_MAX]) {
  if (region >= GYM_REGIONS || idx >= TRAINER_COUNT || !out) return 0;
  const Trainer &src = TRAINER_SETS[region].list[idx];
  uint8_t n = src.count;
  if (n > TRAINER_TEAM_MAX) n = TRAINER_TEAM_MAX;
  for (uint8_t i = 0; i < n; i++) {
    uint8_t lv = rematchLevel(src.team[i].level);
    out[i].dex = worldEvolveForLevel(src.team[i].dex, lv);
    out[i].level = lv;
  }
  return n;
}

void rematchRecordWin(uint8_t region, uint8_t idx) {
  if (region < GYM_REGIONS && idx < TRAINER_COUNT)
    gWorld.rematchMask[region] |= (uint16_t)(1u << idx);
}

uint16_t towerFloor() {
  return (uint16_t)(gWorld.towerStreak + 1);
}

uint32_t towerNextSeed(uint32_t seed) {
  uint32_t s = seed ? seed : 0x544F5752UL;
  xorshift32(s);
  return s ? s : 0x544F5752UL;
}

bool towerTeamFor(uint16_t floor, uint32_t seed, TowerTeam &out) {
  if (!floor) floor = 1;
  uint32_t s = seed ^ ((uint32_t)floor * 0x9E3779B9UL);
  if (!s) s = 0x544F5752UL;

  uint16_t center = (uint16_t)(360 + (floor > 25 ? 240 : (floor - 1) * 10));
  if (center > 600) center = 600;
  uint16_t half = 75;

  int16_t pool[256];
  uint16_t count = 0;
  for (int pass = 0; pass < 3 && count < TOWER_TEAM_SIZE; pass++) {
    count = 0;
    uint16_t lo = (center > half + pass * 90) ? (uint16_t)(center - half - pass * 90) : 0;
    uint16_t hi = (uint16_t)(center + half + pass * 90);
    if (pass == 2) { lo = 0; hi = 2000; }
    for (int16_t d = 1; d <= DEX_COUNT && count < 256; d++) {
      if (!speciesShowable(d)) continue;
      if (floor < 15 && DEX_TBL[d].rarity == R_LEGENDARIO) continue;
      uint16_t bst = speciesBst(d);
      if (bst < lo || bst > hi) continue;
      pool[count++] = d;
    }
  }
  if (!count) return false;

  out.count = TOWER_TEAM_SIZE;
  out.iv = (uint8_t)(14 + (floor > 17 ? 17 : floor));
  if (out.iv > 31) out.iv = 31;
  out.smart = (floor >= 5);

  for (uint8_t i = 0; i < TOWER_TEAM_SIZE; i++) {
    int16_t pick = pool[xorshift32(s) % count];
    for (int retries = 0; retries < 12 && count > TOWER_TEAM_SIZE; retries++) {
      bool dup = false;
      for (uint8_t j = 0; j < i; j++)
        if (out.mon[j].dex == pick) { dup = true; break; }
      if (!dup) break;
      pick = pool[xorshift32(s) % count];
    }
    out.mon[i].dex = pick;
    out.mon[i].level = TOWER_LEVEL;
  }
  return true;
}

void towerOnWin(Pet &p, Inventory &inv, uint32_t *outCoins, ItemKey *outDrop) {
  if (gWorld.towerStreak < TOWER_STREAK_MAX) gWorld.towerStreak++;
  if (gWorld.towerStreak > gWorld.towerBest) gWorld.towerBest = gWorld.towerStreak;
  uint32_t coins = 15U + (gWorld.towerStreak > 25U ? 25U : gWorld.towerStreak);
  worldAddCoins(coins);
  ItemKey drop = ITEM_NONE;
  if ((gWorld.towerStreak % TOWER_REWARD_EVERY) == 0) {
    uint32_t r = gWorld.towerSeed ^ ((uint32_t)gWorld.towerStreak * 7919UL);
    drop = inv.grantWeightedDrop(r);
    if (drop != ITEM_NONE) inv.save();
  }
  if (outCoins) *outCoins = coins;
  if (outDrop) *outDrop = drop;
  p.saveNow();
}

void towerOnLoss() {
  gWorld.towerStreak = 0;
  gWorld.towerSeed = towerNextSeed(gWorld.towerSeed);
}

bool raidBuildStageFoe(uint8_t region, uint8_t stage, uint32_t seed,
                       int16_t *outDex, uint8_t *outLvl, uint8_t *outHpPct) {
  if (stage >= RAID_STAGES) return false;
  if (region >= REGION_COUNT || !regionAvailable(region)) region = REGION_ALL;
  const RegionInfo &info = REGIONS[region];
  uint32_t s = seed ^ ((uint32_t)stage * 0x85EBCA6BUL + 0xC2B2AE35UL);
  if (!s) s = 0x52414944UL;

  uint8_t wantRar = (stage == 0) ? R_COMUN : (stage == 1 ? R_EVO : R_LEGENDARIO);
  int16_t cand[192];
  uint16_t n = 0;
  for (int pass = 0; pass < 3 && !n; pass++) {
    for (int16_t d = info.lo; d <= info.hi && n < 192; d++) {
      if (!speciesShowable(d)) continue;
      uint8_t r = DEX_TBL[d].rarity;
      if (pass == 0 && r != wantRar) continue;
      if (pass == 1 && stage == 2 && r != R_RARO && r != R_LEGENDARIO) continue;
      if (pass == 1 && stage == 1 && r != R_EVO && r != R_RARO) continue;
      cand[n++] = d;
    }
  }
  if (!n) return false;
  if (outDex) *outDex = cand[xorshift32(s) % n];
  if (outLvl) *outLvl = (uint8_t)(42 + stage * 4);
  if (outHpPct) *outHpPct = (uint8_t)(stage == 0 ? 100 : (stage == 1 ? 115 : 150));
  return true;
}

void raidOnClear(Pet &p, Inventory &inv, uint32_t *outCoins, ItemKey *outDrop) {
  if (gWorld.raidWins < 65535U) gWorld.raidWins++;
  uint32_t coins = 50U;
  worldAddCoins(coins);
  uint32_t r = (uint32_t)(p.lastSeenEpoch ^ ((uint32_t)gWorld.raidWins * 2654435761UL));
  ItemKey drop = inv.grantWeightedDrop(r);
  if (drop != ITEM_NONE) inv.save();
  if (outCoins) *outCoins = coins;
  if (outDrop) *outDrop = drop;
  p.saveNow();
}
