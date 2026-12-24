#pragma once
#include <stdint.h>
#include <stddef.h>
#include "dex.h"
#include "trainers.h"
#include "items.h"

class Pet;
class Inventory;

// Compact board-native state for Issue #48 features (Coins, Expeditions,
// Town, Battle Tower, Gym Rematches, Den Raid). Persisted as an optional
// magic-tagged "WRLD" tail inside Pet::savePlayerSnapshot() (plyA/plyB), so:
//   - 0 new NVS keys in the 20 KiB nvs partition
//   - tpstate stays untouched (reserved partition contract intact)
//   - .tpsave v3 backups carry all WorldState automatically
#define WORLD_MAGIC         0x444C5257UL  // "WRLD"
#define WORLD_PAYLOAD_BYTES 64
#define WORLD_RECORD_BYTES  (6 + WORLD_PAYLOAD_BYTES)

#define WORLD_COINS_MAX     99999UL

#define EXPED_PLACES        4
#define EXPED_DURS          3
#define EXPED_STEP_BONUS    200U

enum : uint8_t { TOWN_MART = 0, TOWN_CAFE, TOWN_PARK, TOWN_CENTER, TOWN_PLACES };
enum : uint8_t { TOWN_MEH = 0, TOWN_LIKE, TOWN_DISLIKE };
enum : uint8_t { FLAVOR_SPICY = 0, FLAVOR_DRY, FLAVOR_SWEET, FLAVOR_BITTER, FLAVOR_SOUR, FLAVOR_COUNT };

#define TOWN_JOY_DAY        40
#define TOWN_BOND_DAY       4
#define TOWN_ENERGY_MIN     10
#define TOWN_ENERGY_COST    5
#define TOWN_CAFE_PRICE     20
#define TOWN_CENTER_PRICE   30

#define MART_ROWS           4

#define TOWER_LEVEL         50
#define TOWER_TEAM_SIZE     3
#define TOWER_REWARD_EVERY  7
#define TOWER_STREAK_MAX    30000

#define RAID_STAGES         3
#define RAID_LEVEL          50

enum : uint8_t {
  WFLAG_MART_DEAL   = 0x01,
  WFLAG_CENTER_FREE = 0x02,
  WFLAG_FISH_ITEM   = 0x04,
  WFLAG_RAID_BONUS  = 0x08,
  WFLAG_PARK_GREET  = 0x10,
};

struct WorldState {
  uint32_t coins = 0;
  uint32_t expedEndEpoch = 0;
  uint32_t expedStartSteps = 0;
  uint8_t  expedPlace = 0;
  uint8_t  expedDurIdx = 0;
  uint16_t expedRemSec = 0;
  uint8_t  expedActive = 0;
  uint32_t expedLastTickMs = 0;

  uint16_t towerStreak = 0;
  uint16_t towerBest = 0;
  uint32_t towerSeed = 0x544F5752UL;

  uint16_t rematchMask[GYM_REGIONS] = {};

  uint32_t townDay = 0;
  uint8_t  townJoyToday = 0;
  uint8_t  townBondToday = 0;
  uint8_t  townFlagsToday = 0;

  uint8_t  cafeTriedMask = 0;
  int16_t  cafeOwnerDex = 0;
  uint8_t  cafeOwnerHash = 0;

  uint16_t raidWins = 0;
  uint16_t townVisits = 0;
  uint16_t fishBest = 0;
};

extern WorldState gWorld;

void worldReset();
uint16_t worldEncode(uint8_t *out, size_t cap);
bool worldDecode(const uint8_t *in, size_t len);

// Coins
uint32_t worldAddCoins(uint32_t amt);
bool worldSpendCoins(uint32_t amt);

// Daily sync
uint32_t worldEffectiveDay(const Pet &p);
void worldSyncDay(uint32_t day);

// Expeditions
uint16_t worldExpedDurationSec(uint8_t durIdx);
bool worldExpedActive();
bool worldCanStartExped(const Pet &p);
bool worldExpedStart(const Pet &p, uint8_t place, uint8_t durIdx,
                     uint32_t nowEpoch, uint32_t nowMs);
void worldExpedTick(uint32_t nowEpoch, uint32_t nowMs);
uint16_t worldExpedRemainingSec(uint32_t nowEpoch, uint32_t nowMs);
bool worldExpedReady(uint32_t nowEpoch, uint32_t nowMs);
uint32_t worldExpedStepsWalked(const Pet &p);
bool worldExpedClaim(Pet &p, Inventory &inv, uint32_t nowEpoch, uint32_t nowMs,
                     ItemKey *outDrops, uint8_t *outDropN, uint32_t *outCoins);

// Town: likes, outings, Mart, Cafe, Park, Center
uint8_t townLikeOf(const Pet &p, uint8_t place);
bool townCanGo(const Pet &p);
bool townVisit(Pet &p, uint8_t place, uint8_t *outLike, uint8_t *outJoy, uint8_t *outBond);

uint8_t martDealRow(uint32_t day);
ItemKey martRowItem(uint8_t row, uint32_t day);
uint16_t martRowBasePrice(uint8_t row);
uint16_t martRowPrice(uint8_t row, uint32_t day);
bool martRowOnDeal(uint8_t row, uint32_t day);
bool martBuyRow(Pet &p, Inventory &inv, uint8_t row, uint32_t day);

void cafeTasteOf(const Pet &p, uint8_t *outLiked, uint8_t *outDisliked);
void cafeSyncOwner(const Pet &p);
bool cafeTried(const Pet &p, uint8_t flavor);
int8_t cafeKnownFavorite(const Pet &p);
bool cafeBuyTreat(Pet &p, uint8_t flavor, int8_t *outReaction); // +1 liked, 0 meh, -1 disliked

int16_t parkVisitorSpecies(uint32_t day, uint8_t hour);
bool parkGreetedToday(const Pet &p);
bool parkGreetVisitor(Pet &p, uint32_t *outCoins, uint8_t *outJoy);
bool parkFishCatch(Pet &p, Inventory &inv, uint16_t streak,
                   uint32_t *outCoins, ItemKey *outItem);

bool centerNurseFreeAvailable(const Pet &p);
uint16_t centerNurseCost(const Pet &p);
bool centerNurseBoost(Pet &p);

// Gym Rematches & Battle Tower
bool rematchUnlocked(const Pet &p, uint8_t region);
bool rematchTrainerOpen(const Pet &p, uint8_t region, uint8_t idx);
bool rematchTrainerWon(uint8_t region, uint8_t idx);
uint8_t rematchLevel(uint8_t baseLvl);
int16_t worldEvolveForLevel(int16_t dex, uint8_t lvl);
uint8_t rematchBuildTeam(uint8_t region, uint8_t idx, TrainerMon out[TRAINER_TEAM_MAX]);
void rematchRecordWin(uint8_t region, uint8_t idx);

struct TowerTeam {
  TrainerMon mon[TOWER_TEAM_SIZE];
  uint8_t count;
  uint8_t iv;
  bool smart;
};

uint16_t towerFloor();
bool towerTeamFor(uint16_t floor, uint32_t seed, TowerTeam &out);
uint32_t towerNextSeed(uint32_t seed);
void towerOnWin(Pet &p, Inventory &inv, uint32_t *outCoins, ItemKey *outDrop);
void towerOnLoss();

// Den Raid (3-stage solo adventure)
bool raidBuildStageFoe(uint8_t region, uint8_t stage, uint32_t seed,
                       int16_t *outDex, uint8_t *outLvl, uint8_t *outHpPct);
void raidOnClear(Pet &p, Inventory &inv, uint32_t *outCoins, ItemKey *outDrop);
