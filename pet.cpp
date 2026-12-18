#include "pet.h"
#include "world.h"
#include "avatars.h"
#include "dex.h"
#include "moves.h"
#include "noart.h"   // speciesHasArt(): the egg pool skips what cannot be drawn
#include "audio.h"
#include "ckpt.h"   // the alternating CRC-checked record format, shared with party.cpp
#include <stddef.h>

// Reads a blob that may be LONGER than the array we are reading it into.
//
// Preferences::getBytes reads the stored length FIRST and, if it exceeds the
// caller's buffer, logs and returns 0 WITHOUT COPYING ANYTHING:
//
//     if (len > maxLen) { log_e("not enough space in buffer"); return 0; }
//
// Growing the dex was always safe -- a short blob lands in the front of a bigger
// array and the rest keeps its zero initialiser, which is what every migration
// here relies on. SHRINKING was not: flashing a build with a smaller DEX_COUNT,
// GYM_REGIONS or REGION_COUNT over a newer save left dexReg, dexShinyReg, the
// badge arrays and eggByRegion entirely ZERO. The creature survived, being all
// scalars, while the Pokedex and every badge past Kanto quietly vanished --
// which from the player's side is their game rolling back.
//
// The PREFIX is the right thing to keep: dex bit n means the same species
// whatever the table grew to afterwards, and region n is the same region.
// Only the tail we have no room for is dropped, which is data about content
// this build does not have anyway.
//
// The emulator's Preferences stub used to truncate rather than refuse, so no
// test could see any of this -- see tools/emu/Preferences.h.
static void loadBlob(Preferences &p, const char *key, void *dst, size_t n) {
  size_t have = p.getBytesLength(key);
  if (!have) return;                       // absent: keep the initialiser
  if (have <= n) { p.getBytes(key, dst, n); return; }
  uint8_t *tmp = (uint8_t *)malloc(have);
  if (!tmp) return;                        // rather no read than a half one
  if (p.getBytes(key, tmp, have) == have) memcpy(dst, tmp, n);
  free(tmp);
}


// --- the creature ----------------------------------------------------------
static constexpr uint32_t PET_CORE_MAGIC = 0x31504B54UL;  // "TKP1"
// v2 appended the pending party handover; v3 adds the action-bond day;
// v4 adds the tagged real-age/growth-fraction tail.
static constexpr uint16_t PET_CORE_VERSION = 4;
// Generous enough to read a record from a later build; see ckptRead().
static constexpr size_t PET_CORE_CAP = 192;

// The fixed part of the record: byte-for-byte the v1 body, which is why a
// checkpoint already on a device still validates. PetCoreSnapshot below is
// exactly this prefix, and only PET_FIXED bytes of it are ever copied -- the
// struct's own sizeof is rounded up by its 4-byte alignment and those trailing
// bytes are not part of the format.
static constexpr size_t PET_FIXED = 70;

struct PetCoreSnapshot {
  uint32_t magic;
  uint16_t version;
  uint16_t size;
  uint32_t generation;
  uint32_t ageMinutes;
  uint32_t lastSeenEpoch;
  int16_t speciesId;
  int16_t eggTarget;
  uint16_t medals;
  uint8_t fullness, joy, energy, hygiene, poops, weight;
  uint8_t ivAtk, ivDef, ivSpe, ivHp;
  uint8_t trAtk, trDef, trSpe;
  uint8_t moves[MOVE_SLOTS];
  uint8_t lastLearnLevel;
  uint8_t berryKnown, shiny, eggShiny, starterPick;
  uint8_t evoPen, sleepAuto, retirePending, eggTaps;
  uint8_t careMistakes, sleeping, lastEnd, frozen, bond;
  char nick[12];
  // v1 had one byte of tail padding here, before its trailing crc. It now holds
  // originKind (ORIGIN_EGG / ORIGIN_WILD; 0 = unknown). Every record written so
  // far zero-initialised it (`PetCoreSnapshot snapshot = {}`), so an existing
  // save reads 0 = unknown and PET_FIXED does not move.
  uint8_t originKind;
};
// EXACT, not "< 256". PET_FIXED is on-disk format -- it is what the crc covers
// and what a v1 blob's `size` implies -- so a field added above changes what
// every device already holds. Failing this assert is the reminder to read the
// append-only rule at the top of this section, then move the number
// deliberately and bump PET_CORE_VERSION.
static_assert(offsetof(PetCoreSnapshot, originKind) == PET_FIXED - 1,
              "pet checkpoint fixed layout changed");
static_assert(sizeof(PetCoreSnapshot) >= PET_FIXED, "PET_FIXED overruns the struct");

// The v2 tail: the creature a finished ceremony handed over, still waiting for a
// party slot.
//
// It lives INSIDE the creature's own record rather than under a key of its own,
// and that is the entire point. update() calls snapshotForParty() and then
// newEgg(), which saves the new egg immediately -- but the handover itself was
// only ever in RAM (Pet::endedMon), and the party write does not happen until
// the player accepts a slot, which may be a banner or a whole chooser screen
// later. Power off in between and the creature was gone, with the save that
// erased it already committed. A 4-second hold on the power key at exactly that
// moment is an ordinary thing for a player to do.
//
// Two keys with a generation threshold cannot fix that without a two-phase
// commit: whichever order they are written in, there is a window where the
// handover is durable but the egg is not, or the reverse, and the recovery rule
// then has to distinguish "the egg never landed" from "this was consumed ages
// ago" -- which it cannot do from a generation number alone without eventually
// resurrecting a creature that is still alive. Putting it in the same blob as
// the egg means they commit together or not at all, and there is no window and
// no rule to get wrong.
//
// The PartyMon goes LAST because it grows: it has gained moves[] and then a
// whole care block, and Party::begin() migrates the party blob by length for
// that reason. Its stored length travels with it so the same prefix rule
// applies here.
static constexpr size_t PET_TAIL_KIND = PET_FIXED;          // u8  ceremony kind
static constexpr size_t PET_TAIL_RSVD = PET_FIXED + 1;      // u8  reserved, 2-byte aligns the next
static constexpr size_t PET_TAIL_MONLEN = PET_FIXED + 2;    // u16 stored sizeof(PartyMon)
static constexpr size_t PET_TAIL_MON = PET_FIXED + 4;       // the record itself
static constexpr size_t PET_BODY = PET_TAIL_MON + sizeof(PartyMon);
static constexpr uint32_t PET_BOND_MAGIC = 0x59414442UL;    // "BDAY"
static constexpr size_t PET_BOND_BYTES = 8;                 // marker and day
// v4 appends real age (u32) + growth fraction (u8) behind its own magic AFTER
// PET_BOND_BYTES, so v4.3.1 saves ("BDAY" only) and older saves never collide.
static constexpr uint32_t PET_AGE_MAGIC = 0x45474152UL;     // "RAGE"
static constexpr size_t PET_AGE_BYTES = 9;                  // marker(4) + realAgeMin(4) + growFrac(1)
static_assert(PET_BODY + PET_BOND_BYTES + PET_AGE_BYTES + CKPT_CRC <= PET_CORE_CAP, "raise PET_CORE_CAP");

// Takes a validated blob and copies whatever body prefix the stored record and
// this build have in common. Anything this build has that the record did not
// keeps its zero initialiser, and anything the record has that this build does
// not is dropped -- the append-only rule is what makes both directions safe.
static void petCoreFromBytes(const uint8_t *buf, uint16_t n,
                             PetCoreSnapshot &snapshot) {
  size_t body = n - CKPT_CRC;
  if (body > PET_FIXED) body = PET_FIXED;
  snapshot = PetCoreSnapshot();
  memcpy(&snapshot, buf, body);
}

static bool readPetCore(Preferences &prefs, const char *key,
                        PetCoreSnapshot &snapshot) {
  uint8_t buf[PET_CORE_CAP];
  uint16_t n = ckptRead(prefs, key, PET_CORE_MAGIC, buf, sizeof(buf));
  if (!n) return false;
  petCoreFromBytes(buf, n, snapshot);
  return true;
}

// --- the player ------------------------------------------------------------
// Everything in a save that OUTLIVES the creature: the trainer, the Pokedex,
// the badges, the daily streak, the medal total and the minigame records. That
// was ~25 more keys written one after another, so a cut between them could
// leave a badge won without the dex entry that came with it, or a medal counted
// on the creature but not in the lifetime total. The same fault as issue #3,
// one layer out, and it survived the first fix because that fix only covered
// the creature.
//
// Unlike the creature's, this record CANNOT be a struct. dexReg is sized by
// DEX_COUNT, eggByRegion by REGION_COUNT and the badge arrays by GYM_REGIONS,
// and this project grows all three -- the dex has gone 151 -> 386 -> 1025. A
// struct would move every field after whichever array grew, and that is the one
// thing the append-only rule cannot absorb.
//
// So the DIMENSIONS TRAVEL IN THE HEADER and each array is copied by its own
// prefix rule: a stored array shorter than this build's lands at the front and
// the tail keeps its zero initialiser, a longer one is truncated. That is
// exactly what loadBlob() does per key -- dex bit n means the same species
// however big the table got -- applied inside one atomic blob instead of across
// twenty-five separate writes.
static constexpr uint32_t PLAYER_MAGIC = 0x31594B54UL;   // "TKY1"
static constexpr uint16_t PLAYER_VERSION = 6;
// Header + every scalar, before the arrays begin.
//
// THIS LENGTH NOW TRAVELS IN THE RECORD, at buf[19], for exactly the reason the
// array dimensions already do. Appending a scalar moves where the arrays start,
// and loadPlayerSnapshot() validates `need` against the stored body length -- so
// simply raising this number would make every EXISTING record fail that check and
// fall back to the legacy keys, which is the torn-write path the checkpoint exists
// to replace. A v1 record has a reserved ZERO there, which is the sentinel for
// "the fixed block was 42", so nothing already on a device needs to know.
//
// So a future scalar goes at the end of the block, this number moves, and both
// directions keep working. No magic bump, no version check.
static constexpr size_t PLAYER_FIXED_V1 = 42;
static constexpr size_t PLAYER_FIXED_V2 = 44;   // v2: + memoHi at offset 42
static constexpr size_t PLAYER_FIXED_V3 = 50;   // v3: + calmToday (44), reserved (45), calmDay (46)
static constexpr size_t PLAYER_FIXED_V4 = 52;   // v4: + quizHi at offset 50
static constexpr size_t PLAYER_FIXED_V5 = 60;   // v5: + tunes (52), listenMin (54), res (55), listenDay (56)
static constexpr size_t PLAYER_FIXED = 72;      // v6: + stepCount (60), stepDay (64), stepClaim (68), res (69..71)
static constexpr size_t PLAYER_CAP = 1024;   // 512 before the four origin dexes
static constexpr size_t PLAYER_DEX_BYTES = (DEX_COUNT + 7) / 8;
// DERIVED from the tables, never restated: CLAUDE.md § "sizeof(PartyMon) is
// load-bearing in four places" is what a literal here costs. Failing this is
// the signal to raise PLAYER_CAP, not to trim the record.
static constexpr size_t PLAYER_MAX =
    PLAYER_FIXED + 6 * PLAYER_DEX_BYTES + 4 * (GYM_REGIONS - 1) +
    2 * REGION_COUNT + 12 /* trainerName */ + WORLD_RECORD_BYTES + CKPT_CRC;
static_assert(PLAYER_MAX <= PLAYER_CAP, "raise PLAYER_CAP for the player record");

// A bounds-checked cursor over the variable tail of a blob. Overrunning sets
// `bad` rather than running off the end of the buffer.

bool Pet::savePlayerSnapshot() {
  const uint32_t nextGen = playerGeneration + 1;
  uint8_t *buf = static_cast<uint8_t *>(saveAlloc(PLAYER_CAP));
  if (!buf) {
    Serial.println("save: player checkpoint buffer allocation failed");
    return false;
  }
  memset(buf, 0, PLAYER_CAP);

  ckptWr16(buf + 12, (uint16_t)sizeof(dexReg));   // u16: a dex byte count outgrew 255 long ago
  buf[14] = REGION_COUNT;
  buf[15] = GYM_REGIONS - 1;                      // the length of badgesX / badgesHardX
  buf[16] = (uint8_t)sizeof(trainerName);
  buf[17] = avatar;
  buf[18] = region;
  // The length of the scalar block, i.e. where the arrays start. Was a reserved
  // zero, which is precisely what makes it usable: every record already written
  // reads 0 here and 0 means PLAYER_FIXED_V1.
  buf[19] = (uint8_t)PLAYER_FIXED;
  ckptWr16(buf + 20, badges);
  ckptWr16(buf + 22, badgesHard);
  ckptWr16(buf + 24, streak);
  ckptWr16(buf + 26, bestStreak);
  ckptWr32(buf + 28, lastCareDay);
  ckptWr16(buf + 32, totalMedals);
  ckptWr16(buf + 34, lastMilestone);
  ckptWr16(buf + 36, gameHi);
  ckptWr16(buf + 38, strHi);
  ckptWr16(buf + 40, spdHi);
  ckptWr16(buf + 42, memoHi);                     // v2
  buf[44] = calmToday;                            // v3
  buf[45] = 0;                                    // v3, reserved
  ckptWr32(buf + 46, calmDay);                    // v3
  ckptWr16(buf + 50, quizHi);                     // v4
  ckptWr16(buf + 52, tunes);                      // v5
  buf[54] = listenMin;                            // v5
  buf[55] = 0;                                    // v5, reserved
  ckptWr32(buf + 56, listenDay);                  // v5
  ckptWr32(buf + 60, stepCount);                  // v6
  ckptWr32(buf + 64, stepDay);                    // v6
  buf[68] = stepClaim;                            // v6
  buf[69] = buf[70] = buf[71] = 0;                // v6, reserved

  CkptCursor cur{ buf, PLAYER_FIXED, PLAYER_CAP - CKPT_CRC };
  cur.put(dexReg, sizeof(dexReg));
  cur.put(dexShinyReg, sizeof(dexShinyReg));
  cur.put(badgesX, sizeof(badgesX));
  cur.put(badgesHardX, sizeof(badgesHardX));
  cur.put(eggByRegion, sizeof(eggByRegion));
  cur.put(trainerName, sizeof(trainerName));
  // Appended after every array an older build knows, in PR #7's exact order,
  // so both older builds and PR #7 saves stay compatible.
  cur.put(dexHatched, sizeof(dexHatched));
  cur.put(dexShinyCaught, sizeof(dexShinyCaught));
  cur.put(dexCaught, sizeof(dexCaught));
  cur.put(dexHatchedShiny, sizeof(dexHatchedShiny));
  uint8_t worldBlk[WORLD_RECORD_BYTES];
  uint16_t worldBytes = worldEncode(worldBlk, sizeof(worldBlk));
  if (worldBytes) cur.put(worldBlk, worldBytes);
  if (cur.bad) {   // PLAYER_MAX static_asserts this cannot happen; say so if it does
    Serial.println("save: player record does not fit PLAYER_CAP");
    free(buf);
    return false;
  }

  uint16_t total = ckptSeal(buf, cur.at, PLAYER_MAGIC, PLAYER_VERSION, nextGen);
  const char *key = ckptSlot(nextGen, "plyA", "plyB");
  const size_t written = prefs.putBytes(key, buf, total);
  if (written != total) {
    Serial.printf("save: %s wrote %u/%u bytes\n", key, (unsigned)written, (unsigned)total);
    free(buf);
    return false;
  }
  // Read back into the same buffer and re-check, exactly as the creature's does.
  uint16_t n = ckptRead(prefs, key, PLAYER_MAGIC, buf, PLAYER_CAP);
  const bool ok = n == total && ckptRd32(buf + 8) == nextGen;
  free(buf);
  if (!ok) {
    Serial.printf("save: %s read-back failed (%u/%u bytes)\n", key, (unsigned)n, (unsigned)total);
    return false;
  }
  playerGeneration = nextGen;
  return true;
}

bool Pet::loadPlayerSnapshot() {
  uint8_t *buf = static_cast<uint8_t *>(saveAlloc(PLAYER_CAP));
  if (!buf) {
    Serial.println("save: player checkpoint read buffer allocation failed");
    return false;
  }
  uint16_t n = ckptReadNewest(prefs, "plyA", "plyB", PLAYER_MAGIC, buf, PLAYER_CAP);
  if (!n) { free(buf); return false; }

  const size_t dexBytes = ckptRd16(buf + 12);
  const size_t regionN = buf[14];
  const size_t badgeN = buf[15];
  const size_t nameN = buf[16];
  // Check the dimensions BEFORE copying a single byte. A record that disagrees
  // with its own length is rejected whole rather than half-applied over the
  // legacy values already loaded -- half-applied is the very mixture this
  // record exists to prevent. A body LONGER than the dimensions describe is
  // fine and ignored: that is a later build's appended field.
  const size_t body = n - CKPT_CRC;
  // Where the arrays start, according to the RECORD rather than this build. A
  // reserved zero means v1's 42; see the note above PLAYER_FIXED. Clamped, so a
  // corrupt byte here cannot walk the cursor off into the arrays.
  size_t fixed = buf[19] ? (size_t)buf[19] : PLAYER_FIXED_V1;
  if (fixed < PLAYER_FIXED_V1 || fixed > body) {
    Serial.println("save: player checkpoint scalar block length is not believable");
    free(buf);
    return false;
  }
  const size_t need = fixed + 2 * dexBytes + 4 * badgeN + 2 * regionN + nameN;
  if (!regionN || need > body) {
    Serial.println("save: player checkpoint dimensions do not match its length");
    free(buf);
    return false;
  }

  playerGeneration = ckptRd32(buf + 8);
  avatar = buf[17];
  region = buf[18];
  badges = ckptRd16(buf + 20);
  badgesHard = ckptRd16(buf + 22);
  streak = ckptRd16(buf + 24);
  bestStreak = ckptRd16(buf + 26);
  lastCareDay = ckptRd32(buf + 28);
  totalMedals = ckptRd16(buf + 32);
  lastMilestone = ckptRd16(buf + 34);
  gameHi = ckptRd16(buf + 36);
  strHi = ckptRd16(buf + 38);
  spdHi = ckptRd16(buf + 40);
  // Only if the record actually HAS it. A v1 record's offset 42 is the first byte
  // of the Pokedex bitmap, so reading it unconditionally would invent a memory
  // record out of dex bits.
  if (fixed >= PLAYER_FIXED_V2) memoHi = ckptRd16(buf + 42);
  // v3, the same way. calmDay 0 means "no clock when it was saved": nothing to
  // keep, so the allowance starts fresh as it would have.
  if (fixed >= PLAYER_FIXED_V3) {
    calmDay = ckptRd32(buf + 46);
    calmToday = calmDay ? buf[44] : 0;
  }
  if (fixed >= PLAYER_FIXED_V4) quizHi = ckptRd16(buf + 50);
  if (fixed >= PLAYER_FIXED_V5) {
    tunes = ckptRd16(buf + 52);
    listenDay = ckptRd32(buf + 56);
    listenMin = listenDay ? buf[54] : 0;
  }
  if (fixed >= PLAYER_FIXED) {
    stepCount = ckptRd32(buf + 60);
    if (stepCount > STEP_MAX) stepCount = STEP_MAX;
    stepDay = ckptRd32(buf + 64);
    stepClaim = buf[68] & (uint8_t)((1u << STEP_MS_COUNT) - 1);
  }

  CkptCursor cur{ buf, fixed, body };
  cur.take(dexReg, sizeof(dexReg), dexBytes);
  cur.take(dexShinyReg, sizeof(dexShinyReg), dexBytes);
  cur.take(badgesX, sizeof(badgesX), badgeN * 2);
  cur.take(badgesHardX, sizeof(badgesHardX), badgeN * 2);
  cur.take(eggByRegion, sizeof(eggByRegion), regionN * 2);
  cur.take(trainerName, sizeof(trainerName), nameN);
  trainerName[sizeof(trainerName) - 1] = 0;
  // Optional trailing origin bitmaps: absent in v4.3.1 and older saves, present
  // in this build and in PR #7 saves in this exact order.
  if (!cur.bad && cur.at + dexBytes <= body) cur.take(dexHatched, sizeof(dexHatched), dexBytes);
  if (!cur.bad && cur.at + dexBytes <= body) cur.take(dexShinyCaught, sizeof(dexShinyCaught), dexBytes);
  if (!cur.bad && cur.at + dexBytes <= body) cur.take(dexCaught, sizeof(dexCaught), dexBytes);
  if (!cur.bad && cur.at + dexBytes <= body) cur.take(dexHatchedShiny, sizeof(dexHatchedShiny), dexBytes);
  worldReset();
  if (!cur.bad && cur.at + 6 <= body && ckptRd32(buf + cur.at) == WORLD_MAGIC) {
    uint16_t wlen = ckptRd16(buf + cur.at + 4);
    cur.at += 6;
    if (cur.at + wlen <= body) {
      worldDecode(buf + cur.at, wlen);
      cur.at += wlen;
    }
  }
  free(buf);

  // REGION_ALL is the LAST entry of the table and is stored RAW, so a save from
  // a build with fewer regions has a number that now means somebody else --
  // with Galar and Paldea appended, ALL moved 7 -> 9 and a stored 7 became a
  // region with no sprite pack. The record carries the table size it was
  // written with so that cannot happen; this is the same rule as the "regn"
  // key, asked of the record that is actually being believed.
  if (regionN != REGION_COUNT && region >= (uint8_t)(regionN - 1)) region = REGION_ALL;
  if (region >= REGION_COUNT) region = REGION_ALL;
  if (avatar >= AVATAR_COUNT) avatar = 0;   // a save from when there were four
  return true;
}

void Pet::begin() {
  // CHECKED. This used to set opened = true regardless, so a namespace that
  // would not open left every write failing forever with nothing to show for it
  // -- getBool("init") returns its default, the player is handed a fresh egg,
  // and saving silently does nothing for as long as they keep playing. It is
  // still a fresh egg now, because there is nothing to load, but saveHealthy()
  // is false and the panel says so.
  opened = prefs.begin("tamapoke", false);
  if (!opened)
    Serial.println("save: NVS namespace would not open -- NOTHING WILL BE SAVED");
  saveGeneration = 0;
  playerGeneration = 0;
  worldReset();
  // Zeroed BEFORE the branch below, not inside load(): getBytes() leaves its
  // destination untouched when the key is missing, and the fresh-install path
  // returns without ever calling load(). Without this a begin() after a factory
  // reset keeps the old Pokedex alive in RAM -- the firmware reboots on WIPE so
  // it never showed there, but anything calling begin() twice would see it, and
  // Party::begin() already guards the same way for the same reason.
  memset(badgesX, 0, sizeof(badgesX));
  memset(badgesHardX, 0, sizeof(badgesHardX));
  memset(dexReg, 0, sizeof(dexReg));
  memset(dexShinyReg, 0, sizeof(dexShinyReg));
  memset(dexHatched, 0, sizeof(dexHatched));
  memset(dexShinyCaught, 0, sizeof(dexShinyCaught));
  memset(dexCaught, 0, sizeof(dexCaught));
  memset(dexHatchedShiny, 0, sizeof(dexHatchedShiny));
  originKind = ORIGIN_UNKNOWN;
  bondToday = 0;
  bondDay = 0;
  tunes = 0;
  listenMin = 0;
  listenDay = 0;
  stepCount = 0;
  stepDay = 0;
  stepClaim = 0;
  stepsUnsaved = 0;
  stepToastUntil = 0;
  stepToastSteps = 0;
  stepToastItem = ITEM_NONE;
  for (int i = 0; i < REGION_COUNT; i++) eggByRegion[i] = 0;
  if (!prefs.getBool("init", false)) {
    prefs.putBool("init", true);
    checkTunes(false);   // seed free starter track before initial newEgg() save
    newEgg();
  } else {
    load();
  }
  // Without a clock the allowance is per boot.
  if (bondDay == 0) bondToday = 0;
  lastTick = millis();
}

void Pet::newEgg() {
  ceremony = CER_NONE;
  neglectTicks = 0;
  weight = 0;
  speciesId = -1;
  prevSpeciesId = -1;
  for (int i = 0; i < REGION_COUNT; i++) eggByRegion[i] = 0;
  eggTarget = pickEggSpecies();  // especie oculta segun rareza y pokedex
  eggByRegion[region % REGION_COUNT] = eggTarget;
  starterPick = (registeredCount() == 0);  // primera partida: el jugador elige inicial
  // sorteo shiny: 1/48 base, mejor con despedida y con racha/vinculo altos
  int shinyBase = (lastEnd == CER_FAREWELL ? 24 : 48) - careBonus();
  if (shinyBase < 8) shinyBase = 8;
  eggShiny = (random(shinyBase) == 0);
  // The debt lands on the creature about to hatch, and is spent doing so --
  // it is a one-day penalty, not a running total that compounds each retire.
  evoPen = retirePending ? EVO_PENALTY_LEVELS : 0;
  retirePending = false;
  eggTaps = 0;
  fullness = 80;
  joy = 80;
  energy = 80;
  hygiene = 100;
  poops = 0;
  ageMinutes = 0;
  realAgeMin = 0;
  growFrac = 0;
  careMistakes = 0;
  mistakeCooldown = 0;
  sleeping = false;
  frozen = false;
  farewellDone = false;
  save();
}

// ---- level speed, farewell level and egg preference settings (see pet.h) ----
uint8_t gLevelMins = MINUTES_PER_LEVEL;
uint8_t gFarewellLevel = FAREWELL_LVL_DEFAULT;
bool gEggPreferNew = true;
bool gStepCounterEnabled = true;

static uint8_t clampU8(int v, int lo, int hi) {
  return (uint8_t)(v < lo ? lo : v > hi ? hi : v);
}

void levelSpeedLoad() {
  Preferences p;
  if (!p.begin("tamapoke", true)) return;
  uint8_t v = p.getUChar("lvspd", MINUTES_PER_LEVEL);
  p.end();
  gLevelMins = (v >= LEVEL_SPEED_MIN && v <= LEVEL_SPEED_MAX) ? v : MINUTES_PER_LEVEL;
}

void levelSpeedSet(int m) {
  gLevelMins = clampU8(m, LEVEL_SPEED_MIN, LEVEL_SPEED_MAX);
  Preferences p;
  if (!p.begin("tamapoke", false)) return;
  p.putUChar("lvspd", gLevelMins);
  p.end();
}

void farewellLevelLoad() {
  Preferences p;
  if (!p.begin("tamapoke", true)) return;
  uint8_t v = p.getUChar("fwlv", FAREWELL_LVL_DEFAULT);
  p.end();
  gFarewellLevel = (v >= FAREWELL_LVL_MIN && v <= FAREWELL_LVL_MAX) ? v : FAREWELL_LVL_DEFAULT;
}

void farewellLevelSet(int lv) {
  gFarewellLevel = clampU8(lv, FAREWELL_LVL_MIN, FAREWELL_LVL_MAX);
  Preferences p;
  if (!p.begin("tamapoke", false)) return;
  p.putUChar("fwlv", gFarewellLevel);
  p.end();
}

void eggPreferNewLoad() {
  Preferences p;
  if (!p.begin("tamapoke", true)) return;
  gEggPreferNew = p.getUChar("eggnew", 1) != 0;
  p.end();
}

void eggPreferNewSet(bool on) {
  gEggPreferNew = on;
  Preferences p;
  if (!p.begin("tamapoke", false)) return;
  p.putUChar("eggnew", on ? 1 : 0);
  p.end();
}

void stepCounterLoad() {
  Preferences p;
  if (!p.begin("tamapoke", true)) return;
  gStepCounterEnabled = p.getUChar("stepen", 1) != 0;
  p.end();
}

void stepCounterSet(bool on) {
  gStepCounterEnabled = on;
  Preferences p;
  if (!p.begin("tamapoke", false)) return;
  p.putUChar("stepen", on ? 1 : 0);
  p.end();
}

// Each real minute is worth MINUTES_PER_LEVEL "parts"; every gLevelMins parts
// make one game minute. Over gLevelMins real minutes that is exactly
// MINUTES_PER_LEVEL game minutes -- one level -- whatever the value, so there
// is no rounding to drift. A speed change keeps the parts already earned: they
// are simply spent at the new rate.
void Pet::growMinute() {
  const uint8_t m = gLevelMins ? gLevelMins : MINUTES_PER_LEVEL;
  uint16_t f = (uint16_t)growFrac + MINUTES_PER_LEVEL;
  while (f >= m) { f -= m; ageMinutes++; }
  growFrac = (uint8_t)f;
}

uint32_t Pet::realMinutesToNextLevel() const {
  const uint32_t m = gLevelMins ? gLevelMins : MINUTES_PER_LEVEL;
  const uint32_t gameLeft = MINUTES_PER_LEVEL - ageMinutes % MINUTES_PER_LEVEL;
  // parts still needed, then whole real minutes (each brings MINUTES_PER_LEVEL)
  const uint32_t frac = growFrac < m ? growFrac : 0;
  const uint32_t parts = gameLeft * m - frac;
  return (parts + MINUTES_PER_LEVEL - 1) / MINUTES_PER_LEVEL;
}

// progresion offline: el tiempo paso aunque estuviera apagado, pero con
// piedad — las barras bajan con suelo en 15 (vuelve hambriento, no muerto),
// sin descuidos ni escapadas en ausencia
static uint8_t dropTo(uint8_t v, uint8_t d, uint8_t fl) {
  if (v <= fl) return v;
  return (v - fl > d) ? v - d : fl;
}

// See the essay above ClockVerdict in pet.h for why each of these is a refusal
// rather than a clamp.
ClockVerdict clockVerdict(uint32_t seen, uint32_t now, uint32_t *minsOut) {
  if (minsOut) *minsOut = 0;
  // Not a time. The old code assigned this to lastSeenEpoch before testing it,
  // which is how an unreadable RTC permanently lost the reference.
  if (now == 0) return CLK_REJECT;
  if (now < CLOCK_EPOCH_FLOOR) return CLK_REJECT;
  if (!seen) return CLK_REBASE;                 // first ever reading: adopt it
  if (now + CLOCK_BACK_SLACK_SECS < seen) return CLK_REBASE;   // went backwards
  if (now <= seen) return CLK_REBASE;           // inside the drift slack
  const uint32_t mins = (now - seen) / 60;
  if (mins < 2) return CLK_REBASE;              // nothing worth applying
  if (mins > CLOCK_MAX_OFFLINE_MINS) return CLK_REBASE;   // a fault, not a holiday
  if (minsOut) *minsOut = mins;
  return CLK_APPLY;
}

// An explicit set: the player typing a time in SETTINGS, or a host sending TIME.
// It deliberately does NOT judge plausibility -- somebody said so on purpose --
// but it still will not adopt a non-time, because doing so is pure loss: the old
// reference is discarded and nothing is stored in its place.
void Pet::setClock(uint32_t nowEpoch) {
  if (!nowEpoch) return;
  lastSeenEpoch = nowEpoch;
  save();  // persiste ya: un corte de luz no pierde la referencia
}

void Pet::syncClock(uint32_t nowEpoch) {
  uint32_t mins = 0;
  const ClockVerdict verdict = clockVerdict(lastSeenEpoch, nowEpoch, &mins);
  if (verdict == CLK_REJECT) {
    // KEEP the reference. Nothing is written, so the next boot with a working
    // clock measures from when the device was really last seen.
    Serial.printf("clock: reading %u refused, keeping %u\n",
                  (unsigned)nowEpoch, (unsigned)lastSeenEpoch);
    return;
  }
  lastSeenEpoch = nowEpoch;
  if (verdict == CLK_REBASE) {
    // A real time, but not a measurable absence: adopt it and age NOTHING. This
    // is where an implausible jump lands, and it costs the player nothing -- age,
    // bond, training and medals are all untouched.
    if (mins == 0) Serial.printf("clock: rebased to %u\n", (unsigned)nowEpoch);
    save();
    return;
  }
  if (ceremony != CER_NONE || starterPick) {
    save();  // sin tiempo que aplicar o aun eligiendo inicial
    return;
  }

  for (uint32_t i = 0; i < mins; i++) {
    liveMinutes++;
    if (isEgg()) {
      ageMinutes++;                  // the egg keeps real minutes at any speed
      if (ageMinutes >= 3) hatch();  // eclosiona en tu ausencia
      continue;
    }
    if (!frozen) {
      growMinute();
      realAgeMin++;
    }
    if (sleeping) {  // descanso: baja lento y con suelo, igual que en vivo
      energy = clamp100(energy + 6);
      if (liveMinutes % 2 == 0) {
        fullness = dropTo(fullness, 1, 30);
        joy = dropTo(joy, 1, 35);
      }
      if (liveMinutes % 3 == 0) hygiene = dropTo(hygiene, 1, 45);
      continue;
    }
    fullness = dropTo(fullness, 2, 15);
    energy = dropTo(energy, 1, 15);
    hygiene = dropTo(hygiene, 1, 15);
    joy = dropTo(joy, 1, 15);
  }
  if (!isEgg()) {
    if (!sleeping) {  // durmiendo no ensucia
      uint8_t p = poops + mins / 240;
      poops = p > 3 ? 3 : p;
    }
    // la evolucion NO se aplica offline: queda lista y la dispara el usuario
    // tocando al bicho cuando vuelve (para que vea la transformacion)
  }
  Serial.printf("offline: %u min aplicados (nv.%u)\n", mins, level());
  save();
}

void Pet::update(uint32_t nowMs) {
  // fin de ceremonia: la criatura se va y queda un huevo nuevo
  if (ceremony != CER_NONE && !deadlinePending(ceremonyUntil)) {
    snapshotForParty();  // hand it over BEFORE newEgg() erases everything
    newEgg();
    return;
  }
  while (nowMs - lastTick >= PET_TICK_MS) {
    lastTick += PET_TICK_MS;
    tick();
  }
}

// Jukebox unlock rules, in TUNE_* order.
static const TuneRule TUNE_RULES[] = {
  { TRULE_BADGES, 1 },   // TUNE_GYM
  { TRULE_BADGES, 4 },   // TUNE_TRN
  { TRULE_BADGES, 8 },   // TUNE_WILD
  { TRULE_BADGES, 1 },   // TUNE_WIN
  { TRULE_FREE, 0 },     // TUNE_TITLE
  { TRULE_HATCH, 1 },    // TUNE_PALLET
  { TRULE_GOODBYE, 0 },  // TUNE_LAVENDER
  { TRULE_STREAK, 3 },   // TUNE_CENTER
  { TRULE_CAUGHT, 1 },   // TUNE_ROUTE1
};
static_assert(sizeof(TUNE_RULES) / sizeof(TUNE_RULES[0]) == TUNE_COUNT,
              "every song in music.h needs a rule in TUNE_RULES");

const TuneRule &tuneRule(uint8_t t) { return TUNE_RULES[t < TUNE_COUNT ? t : TUNE_TITLE]; }

bool Pet::tuneEarned(uint8_t t) const {
  if (t >= TUNE_COUNT) return false;
  const TuneRule &r = TUNE_RULES[t];
  switch (r.kind) {
    case TRULE_FREE:    return true;
    case TRULE_BADGES:  return badgeCount(false) + badgeCount(true) >= r.n;
    case TRULE_HATCH:   return registeredCount() >= r.n;
    case TRULE_GOODBYE: return lastEnd != CER_NONE;
    case TRULE_STREAK:  return bestStreak >= r.n;
    case TRULE_CAUGHT:  return dexCountIn(DEXV_CAUGHT, false, 1, DEX_COUNT) >= r.n;
  }
  return false;
}

uint16_t Pet::checkTunes(bool announce) {
  uint16_t fresh = 0;
  for (uint8_t t = 0; t < TUNE_COUNT; t++)
    if (!tuneUnlocked(t) && tuneEarned(t)) fresh |= (uint16_t)1 << t;
  if (!fresh) return 0;
  tunes |= fresh;
  if (announce) {
    pendingSave = true;
    for (uint8_t t = 0; t < TUNE_COUNT; t++)
      if ((fresh >> t) & 1) tuneToastId = t;
    tuneToastUntil = deadlineIn(4000);
  }
  return fresh;
}

void Pet::listenTick() {
  if (listenDay != today()) { listenDay = today(); listenMin = 0; }
  if (listenMin >= LISTEN_DAILY_MIN) return;
  listenMin++;
  if (listenMin % LISTEN_EVERY == 0) joy = clamp100(joy + LISTEN_JOY);
}

void Pet::addSteps(uint32_t n) {
  if (!n) return;
  uint32_t d = today();
  if (d != stepDay) {
    stepDay = d;
    stepCount = 0;
    stepClaim = 0;
    pendingSave = true;
  }
  stepCount += n;
  if (stepCount > STEP_MAX) stepCount = STEP_MAX;
  stepsUnsaved += (uint16_t)(n > 65535u ? 65535u : n);
  if (stepsUnsaved >= 20) {
    stepsUnsaved = 0;
    pendingSave = true;
  }
}

uint8_t Pet::claimSteps(StepDropFn dropFn) {
  if (!gStepCounterEnabled || isEgg() || ceremony != CER_NONE || stepDay != today()) return 0;
  uint8_t top = 0;
  ItemKey stepDrops[STEP_MS_COUNT] = {};
  uint8_t dropN = 0;
  ItemKey lastDrop = ITEM_NONE;
  for (uint8_t i = 0; i < STEP_MS_COUNT; i++) {
    if ((stepClaim & (1 << i)) || stepCount < STEP_MS[i]) continue;
    stepClaim |= (uint8_t)(1 << i);
    top = (uint8_t)(i + 1);
    if (i == 0) {
      fullness = clamp100(fullness + 15);
      joy = clamp100(joy + 10);
    } else if (i == 1) {
      joy = clamp100(joy + 20);
      energy = clamp100(energy + 10);
      addBond(3);
    } else {
      uint8_t which;
      rewardTraining(3, which);
      joy = clamp100(joy + 30);
      addBond(5);
    }
    if (dropFn) {
      ItemKey dropped = dropFn(stepDrops, dropN);
      if (dropped != ITEM_NONE) {
        stepDrops[dropN++] = dropped;
        lastDrop = dropped;
      }
    }
  }
  if (top) {
    heartUntil = deadlineIn(HEART_MS);
    stepToastUntil = deadlineIn((lastDrop != ITEM_NONE ? 6000UL : 5000UL));
    stepToastSteps = STEP_MS[top - 1];
    stepToastItem = lastDrop;
    save();
  }
  return top;
}

void Pet::setStepsToday(uint32_t n) {
  if (stepDay != today()) stepClaim = 0;
  stepDay = today();
  stepCount = n > STEP_MAX ? STEP_MAX : n;
  stepsUnsaved = 0;
}

void Pet::tick() {
  checkTunes();   // check before early ceremony return
  if (ceremony != CER_NONE) return;  // el tiempo se detiene en la despedida
  if (starterPick) return;  // la partida no empieza hasta elegir inicial: si el
                            // tiempo corriera aqui, el huevo eclosionaria solo a
                            // los 3 min con la especie sorteada y se perderia la
                            // eleccion del jugador
  liveMinutes++;
  const uint8_t lvlBefore = level();
  // a revived companion does not age; the egg keeps real minutes at any speed
  if (!frozen) {
    if (isEgg()) ageMinutes++;
    else growMinute();
  }

  if (isEgg()) {
    if (ageMinutes >= 3) hatch();  // si no lo tocas, eclosiona solo a los 3 min
    return;
  }
  if (!frozen) realAgeMin++;

  applyAutoSleep();   // put down at 21:00 still goes to bed at 22:00


  // el sueño es descanso: la energia se recupera y las necesidades bajan MUCHO
  // mas lento que despierto y con suelo (amanece pidiendo algo de mimo, no a
  // cero, sin descuidos ni escapadas). despierto: comida -2/min, hig/joy -1/min.
  // El peso aun se quema y el descanso cuenta para la DEF (ver defTick).
  if (sleeping) {
    energy = clamp100(energy + 6);
    if (weight > 0 && liveMinutes % 3 == 0) weight--;
    if (liveMinutes % 2 == 0) {                 // ~4x mas lento que despierto
      fullness = dropTo(fullness, 1, 30);
      joy = dropTo(joy, 1, 35);
    }
    if (liveMinutes % 3 == 0) hygiene = dropTo(hygiene, 1, 45);
    defTick(true);  // descansar tambien es bienestar: cuenta para la DEF
    calmBondTick();
    checkMedals();  // aun puede cruzar un nivel por edad mientras duerme
    if (++ticksSinceSave >= 5) pendingSave = true;
    return;
  }

  if (level() != lvlBefore) sfxPlay(SFX_LEVEL);  // subio de nivel (despierto)

  fullness = clamp100(fullness - 2);
  energy = clamp100(energy - 1);
  if (fullness > 40 && poops < 3 && random(100) < 15) poops++;

  hygiene = clamp100(hygiene - 1 - 4 * poops);
  // el sobrepeso da pereza: la energia cae el doble
  if (weight > 50) energy = clamp100(energy - 1);
  if (weight > 0 && liveMinutes % 3 == 0) weight--;

  defTick(false);  // la calma forja la defensa
  calmBondTick();
  if (musicOn) listenTick();   // awake only: sleeping returns before here

  int dJoy = -1;
  if (fullness < 30) dJoy -= 2;
  if (hygiene < 30) dJoy -= 2;
  joy = clamp100(joy + dJoy);

  // Descuido: dejar una estadistica por los suelos cuenta como error de
  // cuidado (con enfriamiento para no contar el mismo descuido cada minuto)
  if (mistakeCooldown > 0) mistakeCooldown--;
  if (lowestStat() <= 10 && mistakeCooldown == 0) {
    careMistakes++;
    mistakeCooldown = 60;
    if (bond > 1) bond--;  // el descuido enfria el vinculo, pero sin arrasarlo:
                           // a -3 cada 30 min se perdia mucho mas de lo que se
                           // podia ganar en todo un dia y el vinculo se atascaba
  }

  checkMedals();  // la evolucion la dispara el usuario (canEvolveNow + tap), no el tick
  checkLearnGates();

  // abandono total: con TODO a cero durante una hora queda lista para escaparse;
  // NO se va sola, la dispara el usuario con el boton (final triste, lo presencia)
  if (inTotalNeglect()) {
    if (neglectTicks < RUNAWAY_TICKS) neglectTicks++;
  } else {
    neglectTicks = 0;  // un solo cuidado la salva
  }

  // ciclo completo (forma final + 7 dias): la despedida NO salta sola; queda
  // lista (canFarewellNow) y la dispara el usuario con el boton, para que la vea

  // autoguardado periodico: NO escribir a flash aqui (corre dentro del loop,
  // mientras se anima); solo marcar y dejar que el loop lo vuelque al atenuar
  if (++ticksSinceSave >= 5) pendingSave = true;
}

// Copies the creature into endedMon so it can be offered a party slot, since
// newEgg() is about to wipe every field. Only the two endings the player CHOSE
// qualify: a runaway ran off after an hour of total neglect, and letting it
// come back on the team would remove the cost from the one ending that has any.
// Brings a banked creature back as the live pet, frozen.
void Pet::reviveFrom(const PartyMon &m) {
  if (m.empty()) return;
  calmTicks = 0;           // progress toward passive bond is per creature
  ceremony = CER_NONE;
  neglectTicks = 0;
  speciesId = m.dex;
  prevSpeciesId = -1;
  eggTaps = 0;
  starterPick = false;
  shiny = m.shiny != 0;
  ivAtk = m.ivAtk; ivDef = m.ivDef; ivSpe = m.ivSpe; ivHp = m.ivHp;
  trAtk = m.trAtk; trDef = m.trDef; trSpe = m.trSpe;
  for (int i = 0; i < MOVE_SLOTS; i++) moves[i] = m.moves[i];
  // its banked level expressed as an age, so level() needs no special case
  ageMinutes = (uint32_t)(m.level ? m.level - 1 : 0) * MINUTES_PER_LEVEL;
  // A record from before real age was kept: its game age is the best estimate,
  // and exact for every creature raised at the normal speed.
  realAgeMin = m.hasRealAge() ? m.realAgeMin : ageMinutes;
  growFrac = 0;
  lastLearnLevel = level();     // do not replay every gate it already passed
  learnQCount = 0;
  medals = m.medals;
  careMistakes = 0;
  mistakeCooldown = 0;
  sleeping = false;
  bond = 0;
  berryKnown = m.berryFound();
  farewellDone = m.farewellDone();
  weight = 0;
  fullness = joy = energy = 80;
  hygiene = 100;
  poops = 0;
  frozen = true;
  originKind = m.originKind();
  strncpy(nick, m.nick, sizeof(nick) - 1);
  nick[sizeof(nick) - 1] = 0;
  registerSpecies(speciesId);
  save();
}

// THE single place a live pet becomes a stored record. The farewell, a focus
// swap and a wild capture all end up here; three callers each keeping their own
// copy of this is the exact shape of CLAUDE.md § "A rule enforced in one path
// but not its twin", and a field forgotten in one of them would silently blank
// that field for whichever creature took that route.
PartyMon Pet::toPartyMon() const {
  PartyMon m;
  m.dex = speciesId;
  m.level = level();
  m.medals = medals;
  m.ivAtk = ivAtk;
  m.ivDef = ivDef;
  m.ivSpe = ivSpe;
  m.ivHp = ivHp;
  m.trAtk = trAtk;
  m.trDef = trDef;
  m.trSpe = trSpe;
  m.shiny = shiny ? 1 : 0;
  for (int i = 0; i < MOVE_SLOTS; i++) m.moves[i] = moves[i];
  strncpy(m.nick, nick, sizeof(m.nick) - 1);
  m.nick[sizeof(m.nick) - 1] = 0;
  m.stateVersion = PARTYMON_STATE_VERSION;
  m.fullness = fullness;
  m.joy = joy;
  m.energy = energy;
  m.hygiene = hygiene;
  m.poops = poops;
  m.weight = weight;
  m.bond = bond;
  m.berryKnown = (berryKnown ? PM_BERRY : 0) | (farewellDone ? PM_FAREWELL : 0);
  m.careMistakes = careMistakes;
  m.evoDeclinedLv = evoDeclinedLv;
  m.lastLearnLevel = lastLearnLevel;
  m.ageMinutes = ageMinutes;
  m.realAgeMin = realAgeMin;
  m.setOrigin(originKind);
  return m;
}

// Make a stored creature the focused one. reviveFrom()'s twin, and the two are
// deliberately different: that one hands back a frozen companion, this one
// hands back a creature that carries on living.
void Pet::switchTo(const PartyMon &m) {
  if (m.empty()) return;
  calmTicks = 0;           // progress toward passive bond is per creature
  ceremony = CER_NONE;
  neglectTicks = 0;
  speciesId = m.dex;
  prevSpeciesId = -1;
  eggTaps = 0;
  starterPick = false;
  shiny = m.shiny != 0;
  ivAtk = m.ivAtk; ivDef = m.ivDef; ivSpe = m.ivSpe; ivHp = m.ivHp;
  trAtk = m.trAtk; trDef = m.trDef; trSpe = m.trSpe;
  for (int i = 0; i < MOVE_SLOTS; i++) moves[i] = m.moves[i];
  medals = m.medals;
  farewellDone = m.farewellDone();   // a spent farewell stays spent
  mistakeCooldown = 0;
  sleeping = false;
  sleepAuto = SLEEP_NONE;
  // bondToday is NOT cleared: the daily bond allowance is shared by every
  // creature, so swapping cannot refill it (it used to: A -> B -> A was a fresh
  // 20 for A, as often as you liked).
  learnQCount = 0;
  frozen = false;          // the whole point: it ages and levels again
  if (m.hasCareState()) {
    ageMinutes = m.ageMinutes;
    fullness = m.fullness;
    joy = m.joy;
    energy = m.energy;
    hygiene = m.hygiene;
    poops = m.poops;
    weight = m.weight;
    bond = m.bond;
    berryKnown = m.berryFound();
    careMistakes = m.careMistakes;
    evoDeclinedLv = m.evoDeclinedLv;
    lastLearnLevel = m.lastLearnLevel;
  } else {
    // Banked before care state was stored, so its banked level is all there is.
    // Starting it fresh is the only honest reading -- inventing a care history
    // would be worse than admitting the save never had one.
    ageMinutes = (uint32_t)(m.level ? m.level - 1 : 0) * MINUTES_PER_LEVEL;
    fullness = joy = energy = 80;
    hygiene = 100;
    poops = 0;
    weight = 0;
    bond = 0;
    berryKnown = false;
    careMistakes = 0;
    evoDeclinedLv = 0;
    lastLearnLevel = level();   // do not replay every gate it already passed
  }
  // Set after ageMinutes on both paths above: the estimate for an older record
  // is the game age it was given there.
  realAgeMin = m.hasRealAge() ? m.realAgeMin : ageMinutes;
  growFrac = 0;
  originKind = m.originKind();   // a capture stays a capture, whoever raises it
  strncpy(nick, m.nick, sizeof(nick) - 1);
  nick[sizeof(nick) - 1] = 0;
  registerSpecies(speciesId);
  save();
}

void Pet::snapshotForParty() {
  endedKind = CER_NONE;
  if (isEgg()) return;
  if (ceremony != CER_FAREWELL && ceremony != CER_RELEASE) return;
  // An EARLY retire gives the creature up for good -- it is not banked at all.
  // Retiring one that has EARNED its farewell still banks it, because that is
  // simply the farewell reached by another button. retirePending is still set
  // here: update() snapshots before newEgg() spends it, and that ordering is
  // what this depends on, so retire_test drives the real update() rather than
  // calling the two halves by hand.
  if (retireIsEarly()) return;
  endedMon = toPartyMon();
  if (ceremony == CER_FAREWELL && lastEnd == CER_FAREWELL)
    endedMon.berryKnown |= PM_FAREWELL;
  endedKind = ceremony;
  // Deliberately NOT saved here. update() calls this and then newEgg(), whose
  // save() writes the handover into the same checkpoint blob as the new egg --
  // so the creature being banked and the creature replacing it commit together.
  // Saving here as well would only add a write that could tear against that one.
}

// vuelca el guardado periodico pendiente (lo llama el loop en un momento sin
// animacion para que el paron de la escritura a flash no se vea)
void Pet::saveNow() { save(); }

void Pet::flushSave() {
  if (pendingSave) save();
}

// La calma forja la defensa: cada hora de bienestar (descansando, o despierto
// con todo >= 40) da +1 de DEF, hasta el tope que permita el IV.
//
// Antes pedia 12 h SEGUIDAS y CUALQUIER desliz ponia el contador a cero, ademas
// de no contar el sueno. Simulando una vida entera (3 dias) eso daba 1 punto al
// jugador teoricamente perfecto (uno que actue cada minuto durante 72 h) y 0 a
// todos los demas, incluido uno que atienda cada 15 min: la comida cae 2/min,
// asi que quien no pase por el bicho cada media hora esta SIEMPRE por debajo de
// 40 y el contador no arrancaba nunca. La DEF era, en la practica, inentrenable.
// Ahora acumula en vez de resetear: un descuido cuesta los minutos malos, no
// todo el progreso.
void Pet::defTick(bool resting) {
  if (!resting && lowestStat() < 40) return;
  if (++goodTicks < DEF_TRAIN_TICKS) return;
  goodTicks = 0;
  if (trDef < trMaxDef()) trDef++;
}

// Passive bond (see BOND_CALM_MIN). Not saved, like goodTicks: a reboot costs
// at most the minutes toward one point.
void Pet::calmBondTick() {
  if (frozen || lowestStat() < BOND_CALM_MIN) return;
  // A new calendar day refills the allowance. Checked here rather than in
  // registerCare(): a creature asleep past midnight earns before anyone cares.
  // Without a clock today() is 0 throughout, so the day never turns and the
  // allowance is per boot (calmDay 0 is not restored on load).
  const uint32_t d = today();
  if (d != calmDay) { calmDay = d; calmToday = 0; }
  if (calmToday >= BOND_CALM_DAILY || bond >= 100) {
    calmTicks = 0;
    return;
  }
  if (++calmTicks < BOND_CALM_TICKS) return;
  calmTicks = 0;
  calmToday++;
  bond = clamp100(bond + 1);
  pendingSave = true;
}

// quedan miembros sin registrar en la linea evolutiva de esta base?
static bool lineHasUnregisteredFrom(const Pet &pet, int16_t species, uint8_t depth) {
  if (species < 1 || species > DEX_COUNT || depth >= 6) return false;
  if (!pet.isRegistered(species)) return true;

  int16_t options[EVO_BRANCH_MAX];
  uint8_t n = pet.evoOptions(species, options);
  if (n > 1) {
    for (uint8_t i = 0; i < n; i++)
      if (lineHasUnregisteredFrom(pet, options[i], depth + 1)) return true;
    return false;
  }
  return n == 1 && lineHasUnregisteredFrom(pet, options[0], depth + 1);
}

bool Pet::lineHasUnregistered(int16_t base) const {
  return lineHasUnregisteredFrom(*this, base, 0);
}

uint8_t Pet::eeveeOptions(int16_t *out) const {
  return evoOptions(DEX_EEVEE, out);
}

uint8_t Pet::evoOptions(int16_t species, int16_t *out) const {
  if (!out || species < 1 || species > DEX_COUNT) return 0;

  const int16_t *targets = nullptr;
  uint8_t targetCount = 0;
  for (uint8_t i = 0; i < EVO_BRANCH_COUNT; i++) {
    if (EVO_BRANCHES[i].from == species) {
      targets = EVO_BRANCHES[i].to;
      targetCount = EVO_BRANCHES[i].count;
      break;
    }
  }

  const int16_t singleTarget = (int16_t)DEX_TBL[species].evolvesTo;
  if (!targets) {
    if (!singleTarget) return 0;
    targets = &singleTarget;
    targetCount = 1;
  }

  uint8_t count = 0;
  for (uint8_t i = 0; i < targetCount && count < EVO_BRANCH_MAX; i++) {
    int16_t target = targets[i];
    if (target >= 1 && target <= DEX_COUNT && speciesShowable(target))
      out[count++] = target;
  }
  return count;
}

uint8_t Pet::eggRarity() const {
  return (eggTarget >= 1 && eggTarget <= DEX_COUNT) ? DEX_TBL[eggTarget].rarity : R_COMUN;
}

// elige la especie del huevo: tirada de rareza (mejorada por una despedida
// completa, castigada por una escapada) y sesgo hacia lineas incompletas
// Room for the candidate list. A whole rarity tier of a 386-species dex is far
// more than the 80 the Kanto-only build needed.
#define CAND_MAX 260

uint16_t gRegionArt = 0xFFFF;   // everything, until the SD narrows it

bool regionAvailable(uint8_t r) {
  if (r >= REGION_COUNT) return false;
  if (r == REGION_ALL) {                       // the mixed pool: any pack will do
    for (uint8_t i = 0; i < REGION_COUNT; i++)
      if (i != REGION_ALL && (gRegionArt & (uint16_t)(1u << i))) return true;
    return false;
  }
  return (gRegionArt & (uint16_t)(1u << r)) != 0;
}

// THE single answer to "can this player be shown this species". The egg pool
// and every evolution ask it; having two opinions is how EEVEE's branch was
// filtered for years while the linear path was not.
bool speciesShowable(int16_t d) {
  return d >= 1 && d <= DEX_COUNT && speciesHasArt(d) &&
         regionAvailable(regionOfDex(d));
}

uint8_t regionOfDex(int16_t d) {
  for (uint8_t i = 0; i < REGION_COUNT; i++) {
    if (i == REGION_ALL) continue;
    if (d >= REGIONS[i].lo && d <= REGIONS[i].hi) return i;
  }
  return REGION_ALL;
}

int16_t regionArtProbe(uint8_t region, uint8_t slot) {
  if (region >= REGION_COUNT || region == REGION_ALL || slot > 2) return 0;
  const RegionInfo &info = REGIONS[region];
  int16_t target = slot == 0 ? info.lo : slot == 1 ? (int16_t)((info.lo + info.hi) / 2)
                                                   : info.hi;
  int16_t span = info.hi - info.lo;
  for (int16_t distance = 0; distance <= span; distance++) {
    int16_t lower = target - distance;
    if (lower >= info.lo && speciesHasArt(lower)) return lower;
    int16_t upper = target + distance;
    if (distance && upper <= info.hi && speciesHasArt(upper)) return upper;
  }
  return 0;
}

uint8_t nextAvailableRegion(uint8_t from) {
  for (uint8_t i = 1; i <= REGION_COUNT; i++) {
    uint8_t r = (uint8_t)((from + i) % REGION_COUNT);
    if (regionAvailable(r)) return r;
  }
  return from;                      // nothing available anywhere: stay put
}

// The region to actually hatch from. Normally the player's own, but a card can
// be swapped under a save: rather than rewrite their choice (which would lose
// it silently the moment they put the right card back), the CHOICE is kept and
// only the roll falls through to somewhere playable.
static uint8_t eggRegionFallback(uint8_t want) {
  if (regionAvailable(want)) return want;
  for (uint8_t i = 0; i < REGION_COUNT; i++)
    if (i != REGION_ALL && regionAvailable(i)) return i;
  return want;                      // no art anywhere: behave as we always did
}

int16_t Pet::pickEggSpecies() {
  const uint8_t use = eggRegionFallback(region % REGION_COUNT);
  const RegionInfo &rg = REGIONS[use];
  // primera partida: inicial clasico -- del region elegida, so a Johto run
  // starts with a Johto starter rather than a Kanto one
  if (registeredCount() == 0) {
    return rg.starters[random(rg.starterCount)];
  }

  uint8_t tier = R_COMUN;
  if (lastEnd != CER_RUNAWAY) {
    bool blessed = (lastEnd == CER_FAREWELL);
    int rare = (blessed ? 45 : 27) + careBonus();
    int leg = (registeredCount() >= 25) ? (blessed ? 10 : 3) + careBonus() / 3 : 0;
    int r = random(100);
    if (r < leg) tier = R_LEGENDARIO;
    else if (r < leg + rare) tier = R_RARO;
  }

  // candidatos del tier con linea incompleta; si no hay, baja de tier;
  // si la pokedex del tier esta completa, vale cualquiera del tier.
  // With gEggPreferNew off only the second pass runs: any species of the rolled
  // tier, finished or not. It still steps down a tier if the region has NONE of
  // that tier at all, which is a hole in the data, not a completed Pokedex.
  for (int pass = gEggPreferNew ? 0 : 1; pass < 2; pass++) {
    for (int t = tier; t >= R_COMUN; t--) {
      int16_t cand[CAND_MAX];
      int n = 0;
      for (int16_t d = rg.lo; d <= rg.hi && n < CAND_MAX; d++) {
        if (DEX_TBL[d].rarity != t) continue;
        if (pass == 0 && !lineHasUnregistered(d)) continue;
        // ALL spans every region, so filter per species: a missing Sinnoh pack
        // must not put a Sinnoh creature in a mixed egg.
        if (!regionAvailable(regionOfDex(d))) continue;
        // And a species with no art ANYWHERE never hatches, pack or no pack --
        // it would be a creature that can only ever draw as a number. It keeps
        // its dex slot; it is simply not something an egg can contain.
        if (!speciesHasArt(d)) continue;
        cand[n++] = d;
      }
      if (n > 0) return cand[random(n)];
    }
  }
  return rg.starters[random(rg.starterCount)];  // inalcanzable, por si acaso
}

// Rolls a species of a GIVEN tier inside a region. Used when the player changes
// region while an egg is waiting: the rarity they were granted is kept and only
// the region changes, so switching cannot be farmed for a legendary.
int16_t Pet::rollInRegion(uint8_t r, uint8_t tier) {
  const RegionInfo &rg = REGIONS[eggRegionFallback(r % REGION_COUNT)];
  for (int t = tier; t >= R_COMUN; t--) {
    int16_t cand[CAND_MAX];
    int n = 0;
    for (int16_t d = rg.lo; d <= rg.hi && n < CAND_MAX; d++)
      if (DEX_TBL[d].rarity == t && regionAvailable(regionOfDex(d)) &&
          speciesHasArt(d)) cand[n++] = d;
    if (n) return cand[random(n)];
  }
  return rg.starters[0];      // a region with nothing in it cannot happen
}

// Changing region swaps the WAITING egg to that region's creature.
//
// Without this the setting would look broken: you would pick Johto and still
// hatch a Rattata, because the species is rolled when the egg appears and not
// when it cracks. Two rules stop it becoming a re-roll button:
//
//   1. The rarity tier is kept. Only which species of that tier changes, so
//      toggling can never be farmed for a legendary.
//   2. Each region's answer is REMEMBERED for this egg. Switching back shows
//      the same creature again, so there is nothing to gain by flipping.
//
// A hatched creature is untouched -- this only ever moves an egg.
void Pet::setRegion(uint8_t r) {
  r %= REGION_COUNT;
  // The sprite pack is a real gate, not a hint: without it the region is not
  // selectable at all. The chooser still SHOWS it, greyed and with a reason --
  // hiding it outright is how Johto and Hoenn once came to look absent when
  // they were built and reachable all along.
  if (!regionAvailable(r)) return;
  if (r == region) return;
  uint8_t old = region;
  region = r;
  if (isEgg() && eggTarget >= 1) {
    if (old < REGION_COUNT) eggByRegion[old] = eggTarget;
    int16_t known = eggByRegion[r];
    const uint8_t tier = eggRarity();
    // A cached candidate can change tiers when the dex data is updated.
    eggTarget = known >= 1 && known <= DEX_COUNT && DEX_TBL[known].rarity == tier
                  ? known : rollInRegion(r, tier);
    eggByRegion[r] = eggTarget;
  }
  save();
}

void Pet::registerSpecies(int16_t dex) {
  if (dex < 1 || dex > DEX_COUNT) return;
  dexReg[(dex - 1) >> 3] |= (1 << ((dex - 1) & 7));
  if (shiny) dexShinyReg[(dex - 1) >> 3] |= (1 << ((dex - 1) & 7));
  if (originKind == ORIGIN_EGG) {
    setBit(dexHatched, dex);
    if (shiny) setBit(dexHatchedShiny, dex);
  } else if (originKind == ORIGIN_WILD) {
    setBit(dexCaught, dex);
    if (shiny) setBit(dexShinyCaught, dex);
  }
}

// la racha y el vinculo mejoran el sorteo del huevo (0..~14)
int Pet::careBonus() const {
  int s = streak > 30 ? 30 : streak;
  return s / 3 + bond / 25;
}

// primer cuidado del dia: avanza la racha y afianza el vinculo
void Pet::registerCare() {
  if (isEgg() || ceremony != CER_NONE) return;
  uint32_t d = today();
  if (d == 0 || d == lastCareDay) return;  // sin reloj, o ya conto hoy
  if (lastCareDay == 0 || d == lastCareDay + 1) {
    streak++;
  } else {
    streak = 1;        // hubo un hueco de dias
    lastMilestone = 0;
  }
  lastCareDay = d;
  if (streak > bestStreak) bestStreak = streak;
  bond = clamp100(bond + 4);
  uint16_t ms = (streak >= 100) ? 100 : (streak >= 30) ? 30
              : (streak >= 7)   ? 7   : (streak >= 3)  ? 3 : 0;
  if (ms > lastMilestone) {
    lastMilestone = ms;
    milestoneUntil = deadlineIn(4500);
  }
  checkMedals();
  save();
}

void Pet::addBond(uint8_t amt) {
  const uint32_t d = today();
  if (d != bondDay) { bondDay = d; bondToday = 0; }
  registerCare();
  if (bondToday >= 20 || bond >= 100) return;
  if (amt > 20 - bondToday) amt = 20 - bondToday;
  if (amt > 100 - bond) amt = 100 - bond;
  bond += amt;
  bondToday += amt;
}

void Pet::checkMedals() {
  if (isEgg()) return;
  uint16_t before = medals;
  if (level() >= 10) medals |= MED_LV10;
  if (level() >= 25) medals |= MED_LV25;
  if (level() >= 50) medals |= MED_LV50;
  if (berryKnown) medals |= MED_BERRY;
  if (streak >= 7) medals |= MED_STREAK7;
  if (bond >= 100) medals |= MED_BOND;
  if (DEX_TBL[speciesId].evolvesTo == 0) medals |= MED_FINAL;
  if (weight == 0 && level() >= 5 && careMistakes == 0) medals |= MED_FIT;
  uint16_t gained = medals & ~before;
  if (gained) {
    for (uint16_t m = gained; m; m &= (m - 1)) totalMedals++;
    newMedal = gained;
    medalUntil = deadlineIn(4000);
    if (!sleeping) sfxPlay(SFX_MEDAL);
    save();
  }
}

void Pet::rename(const char *name) {
  strncpy(nick, name, sizeof(nick) - 1);
  nick[sizeof(nick) - 1] = 0;
  save();
}

// La aportacion del IV (IV x nivel / 100) es exactamente la de los juegos de
// 3a generacion en adelante: un IV perfecto vale +31 a nivel 100. El resto de
// la formula es la de TamaPoke (base plana + nivel) y no la de los juegos: con
// el x nivel/100 canonico sobre la base, un bicho recien nacido mostraria
// stats de un solo digito, que en una pantalla de mascota parece un error.
static uint16_t calcStat(uint8_t base, uint8_t iv, uint8_t lvl, uint8_t tr) {
  return (uint16_t)base + lvl + (uint16_t)iv * lvl / 100 + tr;
}

uint16_t Pet::atkStat() const {
  return isEgg() ? 0 : calcStat(DEX_TBL[speciesId].bAtk, ivAtk, level(), trAtk);
}
uint16_t Pet::defStat() const {
  return isEgg() ? 0 : calcStat(DEX_TBL[speciesId].bDef, ivDef, level(), trDef);
}
uint16_t Pet::speStat() const {
  return isEgg() ? 0 : calcStat(DEX_TBL[speciesId].bSpe, ivSpe, level(), trSpe);
}
// la vitalidad no se entrena (no hay nada que la suba), asi que lleva un +10
// fijo en lugar del entrenamiento, igual que el +Nivel+10 del HP en los juegos
uint16_t Pet::vitStat() const {
  return isEgg() ? 0 : calcStat(DEX_TBL[speciesId].bHp, ivHp, level(), 10);
}
// Special reuses the physical IV and training against the species' special base
// stat, which is what keeps Alakazam (50 Atk / 135 SpA) a real attacker without
// adding IVs or migrating saves.
uint16_t Pet::spaStat() const {
  return isEgg() ? 0 : calcStat(DEX_TBL[speciesId].bSpA, ivAtk, level(), trAtk);
}
uint16_t Pet::spdStat() const {
  return isEgg() ? 0 : calcStat(DEX_TBL[speciesId].bSpD, ivDef, level(), trDef);
}

// ---------- moves ----------

uint8_t Pet::moveCount() const {
  uint8_t n = 0;
  for (int i = 0; i < MOVE_SLOTS; i++)
    if (moves[i]) n++;
  return n;
}

bool Pet::knowsMove(uint8_t mv) const {
  if (!mv) return false;
  for (int i = 0; i < MOVE_SLOTS; i++)
    if (moves[i] == mv) return true;
  return false;
}

// Picks a sensible default set, best first.
//
// NOT "the newest four": 1907 of the 2281 learnset entries sit at level 0 and
// another 237 at level 1, so for most species level orders nothing and taking
// the last four in table order is arbitrary -- it handed a level 100 Charizard
// GROWL and LEER. So score instead: attacks over status, stronger over weaker,
// STAB ahead of equal power, and a bonus for the handful of moves that really
// are gated behind a level, since those are meant to be upgrades.
// TMs unlock at one level, for everything.
//
// This replaced a power/2 curve, which was impossible for a player to predict
// (SURF at 45, ROCK SLIDE at 37) and dribbled unlocks out one at a time so none
// of them felt like anything. A single number is explainable in one sentence and
// lands on a seam the game already has: the first five leaders sit at 14-43, so
// you fight the early ladder on what your species actually learns, and TMs
// arrive as you enter the back half. A creature retires at 73 and caps at 100.
//
// It only works because dex_moves.py now carries the cheap early attacks --
// SCRATCH, PECK, POISON STING, BUBBLE and the rest. Without those, gating TMs
// this hard would leave young creatures with nothing at all, which is exactly
// what the power/2 version was papering over.
#define TM_LEVEL 40

static uint8_t tmLevelFor(const MoveEntry &m) {
  (void)m;
  return TM_LEVEL;
}

static int16_t moveDamageScore(const MoveEntry &m, uint8_t level) {
  if (m.effect == EF_FIXED) return m.param > 0 ? m.param : 1;
  if (m.effect == EF_FIXED_LVL) return level ? level : 1;
  return m.power;
}

// THE single answer, used by relearnFromLevel(), by the STAB fallback and by
// the move picker in the sketch. Three call sites once had three opinions.
uint8_t moveUnlockLevel(int16_t dex, uint8_t idx) {
  uint8_t at = learnLevel(dex, idx);
  if (at > 0) return at;                 // a real level-up move
  uint8_t mv = learnMove(dex, idx);
  if (!mv || mv >= MOVE_COUNT) return 255;
  return tmLevelFor(MOVE_TBL[mv]);       // a TM: no natural level, so the gate
}

// One step back: the species whose evolution lands on `dex`, or 0. The table
// only stores the forward link, and a branch target (every Eevee form; with the
// branch table, Gallade and the rest) is not the evolvesTo of anything, so the
// branch lists are searched too.
static int16_t preEvolutionOf(int16_t dex) {
  for (int16_t d = 1; d <= DEX_COUNT; d++)
    if (DEX_TBL[d].evolvesTo == dex) return d;
  for (uint8_t i = 0; i < EEVEE_EVO_COUNT; i++)
    if (EEVEE_EVOS[i] == dex) return 133;
#ifdef EVO_BRANCH_COUNT
  for (uint8_t i = 0; i < EVO_BRANCH_COUNT; i++)
    for (uint8_t k = 0; k < EVO_BRANCHES[i].count; k++)
      if (EVO_BRANCHES[i].to[k] == dex) return EVO_BRANCHES[i].from;
#endif
  return 0;
}

uint8_t preEvolutions(int16_t dex, int16_t *out, uint8_t max) {
  uint8_t n = 0;
  int16_t cur = dex;
  // bounded: a cycle in the data must not hang the picker
  while (n < max) {
    const int16_t p = preEvolutionOf(cur);
    if (p <= 0 || p == dex) break;
    out[n++] = p;
    cur = p;
  }
  return n;
}

void Pet::relearnFromLevel() {
  for (int i = 0; i < MOVE_SLOTS; i++) moves[i] = 0;
  if (isEgg()) return;
  const DexEntry &d = DEX_TBL[speciesId];
  uint8_t lvl = level(), n = learnCount(speciesId);
  int16_t score[MOVE_SLOTS] = { 0, 0, 0, 0 };
  // Two passes. Level-up moves (level >= 1) are what a creature grows into, so
  // they fill the set first; TMs (level 0, no gate) only top up the slots left
  // over. Without this a just-hatched pet opens with FIRE BLAST and SOLAR BEAM,
  // because every TM is legal at level 1.
  for (int pass = 0; pass < 2; pass++) {
  bool tmPass = (pass == 1);
  for (uint8_t i = 0; i < n; i++) {
    uint8_t at = learnLevel(speciesId, i);
    if (at > lvl) continue;
    if (tmPass != (at == 0)) continue;
    uint8_t mv = learnMove(speciesId, i);
    if (!mv || mv >= MOVE_COUNT || knowsMove(mv)) continue;
    const MoveEntry &m = MOVE_TBL[mv];
    // A TM carries no level requirement in the data, which is true of the games
    // but wrong here: with only one or two level-up moves early on, the spare
    // slots were filled with the strongest TMs in the table and a NEWBORN opened
    // with SURF, BLIZZARD and OUTRAGE. That, not the damage formula, is why a
    // level 1 Squirtle could beat Brock.
    //
    // So a TM is gated by its own power: roughly power/2, which puts the 40s
    // around level 20 and the 110s out past 50 where a creature is genuinely
    // built. Level-up moves are untouched -- they already have real gates.
    if (tmPass && lvl < tmLevelFor(m)) continue;
    int16_t sc = (m.cat == MC_STATUS) ? 10 : (int16_t)m.power + 20;
    // STAB outweighs raw power, or every species defaults to the same two
    // generic sledgehammers and the roster loses its identity.
    if (m.cat != MC_STATUS && (m.type == d.type1 || m.type == d.type2)) sc += 40;
    if (m.effect == EF_RECHARGE) sc -= 35;   // a free turn for the opponent
    if (m.effect == EF_RECOIL) sc -= 20;
    sc += at;
    if (sc < 1) sc = 1;
    int slot = -1;
    for (int s = 0; s < MOVE_SLOTS; s++)
      if (sc > score[s]) { slot = s; break; }
    if (slot < 0) continue;
    for (int s = MOVE_SLOTS - 1; s > slot; s--) {
      score[s] = score[s - 1];
      moves[s] = moves[s - 1];
    }
    score[slot] = sc;
    moves[slot] = mv;
  }
  if (moveCount() >= MOVE_SLOTS) break;   // level-up moves already filled it
  }
  // Guarantee one same-type move. Machamp's only Fighting options are weak or
  // recoil-laden, so pure scoring left it with four generic attacks and nothing
  // that reads as a Machamp. If the set came out with no STAB, the weakest slot
  // gives way to the best same-type attack the species can actually learn.
  bool hasStab = false;
  for (int i = 0; i < MOVE_SLOTS; i++) {
    if (!moves[i]) continue;
    const MoveEntry &m = MOVE_TBL[moves[i]];
    if (m.cat != MC_STATUS && (m.type == d.type1 || m.type == d.type2)) hasStab = true;
  }
  if (hasStab) { ensureCoverage(); return; }
  uint8_t best = 0;
  int16_t bestSc = 0;
  for (uint8_t i = 0; i < n; i++) {
    uint8_t at = learnLevel(speciesId, i);
    if (at > lvl) continue;
    uint8_t mv = learnMove(speciesId, i);
    if (!mv || mv >= MOVE_COUNT) continue;
    const MoveEntry &m = MOVE_TBL[mv];
    if (m.cat == MC_STATUS || (m.type != d.type1 && m.type != d.type2)) continue;
    // The same TM gate as above. This fallback used to ignore it, which is how
    // a level 1 Squirtle ended up holding SURF: it had no Water move, so the
    // guarantee reached past every check and handed it the best one in the
    // table. A creature with no STAB it can legally use simply has none yet.
    if (at == 0 && lvl < tmLevelFor(m)) continue;
    int16_t sc = moveDamageScore(m, lvl);
    if (m.effect == EF_RECHARGE) sc -= 35;
    if (m.effect == EF_RECOIL) sc -= 20;
    if (sc > bestSc) { bestSc = sc; best = mv; }
  }
  if (best) moves[MOVE_SLOTS - 1] = best;
  ensureCoverage();
}

// Guarantee a second attacking TYPE, when the species has one to offer. The
// scoring above favours STAB, which used to be harmless with one or two
// same-type moves per species; with SLASH, HEADBUTT, TAKE DOWN and GIGA IMPACT
// in the list, a Normal type came out with four Normal attacks and nothing at
// all to throw at a Ghost. If every attack in the set shares a type, the
// weakest attack gives way to the best one of another type the species can
// legally use at this level -- the same gates as everything above.
void Pet::ensureCoverage() {
  const DexEntry &d = DEX_TBL[speciesId];
  const uint8_t lvl = level(), n = learnCount(speciesId);
  int8_t type = -1;
  int weakest = -1;
  int16_t weakestPow = 0x7FFF;
  for (int i = 0; i < MOVE_SLOTS; i++) {
    if (!moves[i]) continue;
    const MoveEntry &m = MOVE_TBL[moves[i]];
    if (m.cat == MC_STATUS) continue;
    if (type < 0) type = (int8_t)m.type;
    else if (m.type != (uint8_t)type) return;     // already covers two types
    const int16_t power = moveDamageScore(m, lvl);
    if (power < weakestPow) { weakestPow = power; weakest = i; }
  }
  if (type < 0 || weakest < 0) return;
  // only when the set is full of attacks: a free slot is the player's to fill
  for (int i = 0; i < MOVE_SLOTS; i++) if (!moves[i]) return;
  uint8_t best = 0;
  int16_t bestSc = 0;
  for (uint8_t i = 0; i < n; i++) {
    uint8_t at = learnLevel(speciesId, i);
    if (at > lvl) continue;
    uint8_t mv = learnMove(speciesId, i);
    if (!mv || mv >= MOVE_COUNT || knowsMove(mv)) continue;
    const MoveEntry &m = MOVE_TBL[mv];
    if (m.cat == MC_STATUS || m.type == (uint8_t)type) continue;
    if (at == 0 && lvl < tmLevelFor(m)) continue;
    int16_t sc = (int16_t)m.power;
    if (m.type == d.type1 || m.type == d.type2) sc += 40;
    if (m.effect == EF_RECHARGE) sc -= 35;
    if (m.effect == EF_RECOIL) sc -= 20;
    if (sc > bestSc) { bestSc = sc; best = mv; }
  }
  if (best) moves[weakest] = best;
}

// Queues every level-up move unlocked since the last check. A free slot is
// filled silently -- the games do not ask when there is room either -- and only
// a full moveset produces an offer the player has to answer.
void Pet::checkLearnGates() {
  if (isEgg() || ceremony != CER_NONE) return;
  uint8_t lvl = level();
  if (lvl <= lastLearnLevel) return;
  uint8_t n = learnCount(speciesId);
  for (uint8_t i = 0; i < n; i++) {
    uint8_t at = learnLevel(speciesId, i);
    if (at == 0 || at <= lastLearnLevel || at > lvl) continue;  // 0 = TM, no gate
    uint8_t mv = learnMove(speciesId, i);
    if (!mv || mv >= MOVE_COUNT || knowsMove(mv)) continue;
    int freeSlot = -1;
    for (int s = 0; s < MOVE_SLOTS; s++)
      if (!moves[s]) { freeSlot = s; break; }
    if (freeSlot >= 0) { moves[freeSlot] = mv; continue; }
    if (learnQCount >= sizeof(learnQueue)) continue;
    bool dup = false;
    for (uint8_t q = 0; q < learnQCount; q++)
      if (learnQueue[q] == mv) dup = true;
    if (!dup) learnQueue[learnQCount++] = mv;
  }
  lastLearnLevel = lvl;
  pendingSave = true;
}

static void popLearn(uint8_t *q, uint8_t &n) {
  if (!n) return;
  for (uint8_t i = 0; i + 1 < n; i++) q[i] = q[i + 1];
  q[--n] = 0;
}

void Pet::acceptLearn(uint8_t slot) {
  if (!learnQCount || slot >= MOVE_SLOTS) return;
  moves[slot] = learnQueue[0];
  popLearn(learnQueue, learnQCount);
  save();
}

void Pet::declineLearn() {
  popLearn(learnQueue, learnQCount);
  save();
}

uint8_t Pet::pendingLearnables(uint8_t *out, uint8_t max) const {
  if (isEgg() || !out || !max) return 0;
  uint8_t lvl = level(), n = learnCount(speciesId), w = 0;
  for (uint8_t i = 0; i < n && w < max; i++) {
    if (learnLevel(speciesId, i) > lvl) break;
    uint8_t mv = learnMove(speciesId, i);
    if (knowsMove(mv)) continue;
    bool dup = false;                     // do not offer the same move twice
    for (uint8_t j = 0; j < w; j++)
      if (out[j] == mv) { dup = true; break; }
    if (!dup) out[w++] = mv;
  }
  return w;
}

// Tirada de un IV: 8-31. El suelo en 8 es deliberado — en los juegos un 0 es
// posible porque puedes criar cientos de huevos, aqui cada crianza dura 3 dias
// y un individuo de desecho seria un castigo desproporcionado. La racha y el
// vinculo del bicho ANTERIOR empujan la tirada: cuidar bien mejora la camada.
uint8_t Pet::rollIV(int bonus) const {
  int v = 8 + (int)random(24) + bonus / 2;  // bonus 0..14 -> +0..7
  return (uint8_t)(v > 31 ? 31 : v);
}

// Guardados con el sistema viejo de genes (90-110%): se convierten al rango de
// IV que se sortea hoy (8-31) para que nadie salga perdiendo con la
// actualizacion. gene 0 = mascota anterior incluso a los genes.
uint8_t Pet::ivFromGene(uint8_t gene) const {
  if (gene == 0) return rollIV(0);
  if (gene < 90) gene = 90;
  if (gene > 110) gene = 110;
  return 8 + (uint8_t)(((uint16_t)(gene - 90) * 23) / 20);
}

void Pet::rollIVs() {
  int bonus = careBonus();
  ivAtk = rollIV(bonus);
  ivDef = rollIV(bonus);
  ivSpe = rollIV(bonus);
  ivHp = rollIV(bonus);
  // los legendarios nacen con 3 de 4 IV perfectos, como en los juegos
  if (speciesId >= 1 && speciesId <= DEX_COUNT && DEX_TBL[speciesId].rarity == R_LEGENDARIO) {
    uint8_t *p[4] = { &ivAtk, &ivDef, &ivSpe, &ivHp };
    for (int k = 3; k > 0; k--) {  // baraja para elegir cuales 3
      int j = random(k + 1);
      uint8_t *t = p[k]; p[k] = p[j]; p[j] = t;
    }
    for (int k = 0; k < 3; k++) *p[k] = 31;
  }
  // en la 2a generacion el shiny ERA un patron de DV concreto: un shiny nunca
  // era mediocre. Aqui se traduce como un suelo de 20 en todos los IV.
  if (shiny) {
    if (ivAtk < 20) ivAtk = 20;
    if (ivDef < 20) ivDef = 20;
    if (ivSpe < 20) ivSpe = 20;
    if (ivHp < 20) ivHp = 20;
  }
}

uint16_t Pet::registeredCount() const {
  uint16_t n = 0;
  for (int i = 1; i <= DEX_COUNT; i++)
    if (isRegistered(i)) n++;
  return n;
}

// forma final que ya cumplio su ciclo (7 dias): lista para despedirse. La
// despedida la dispara el usuario con el boton (no salta sola, para que la vea)
bool Pet::canFarewellNow() const {
  if (frozen) return false;     // a companion cannot be lost; that is the point
  return !isEgg() && !sleeping && ceremony == CER_NONE &&
         DEX_TBL[speciesId].evolvesTo == 0 && level() >= gFarewellLevel &&
         !farewellDone;           // a life is said goodbye to once
}

// abandono total durante 1h: lista para escaparse. La dispara el usuario con el
// boton (final triste); cuidarla un solo tick la salva (neglectTicks se resetea)
bool Pet::canRunawayNow() const {
  if (frozen) return false;
  // inTotalNeglect() as well as the counter, and NOT just the counter. The
  // sleeping branch of tick() returns before the neglect block, so neglectTicks
  // is frozen rather than cleared for the whole night: a creature that went to
  // bed at zero woke with energy back at 100 and was still one tap from
  // leaving, until the next tick 60 s later cleared it. That tap is a caress --
  // the button is drawn over the creature -- so the window really was reachable
  // and it cost somebody a DRAGONAIR.
  return !isEgg() && !sleeping && ceremony == CER_NONE &&
         neglectTicks >= RUNAWAY_TICKS && inTotalNeglect();
}

bool Pet::canRetireNow() const {
  if (frozen) return false;     // a companion is never given up
  return !isEgg() && !sleeping && ceremony == CER_NONE && !starterPick;
}

// The ceremony is the same one; only the debt differs. Marked BEFORE the
// ceremony starts and spent by newEgg(), so a reset mid-ceremony loses the
// penalty rather than applying it to a creature that never got retired.
void Pet::startRetire() {
  if (!canRetireNow()) return;
  const bool earned = canFarewellNow();
  // Early = gives the creature up and costs the next one a day. A creature whose
  // farewell is already spent is neither: it is banked again, for free.
  retirePending = !earned && !farewellDone;
  save();
  startFarewell();
  // An early retire is NOT the good ending and must not pay like one.
  // startFarewell() sets lastEnd = CER_FAREWELL, which blesses the next egg --
  // rare 27% -> 45%, legendary 3% -> 10%, shiny 1/48 -> 1/24. Combined with the
  // creature no longer being banked, that made retiring early a pure SHINY FARM:
  // retire, check the egg, retire again, with nothing accumulating to regret.
  // Neutral instead, exactly like a release. The ceremony on screen is still the
  // farewell -- this was a choice the player made, not a neglected creature
  // walking out -- but the reward is not. The same goes for a creature whose
  // farewell was already spent: banking it again is free, blessing an egg is not.
  if (!earned) {
    lastEnd = CER_RELEASE;
    save();
  }
}

void Pet::startFarewell() {
  if (isEgg() || ceremony != CER_NONE) return;
  lastEnd = CER_FAREWELL;
  ceremony = CER_FAREWELL;
  ceremonyUntil = deadlineIn(CEREMONY_MS);
  heartUntil = ceremonyUntil;  // corazones durante toda la despedida
  sfxPlay(SFX_BYE);
  save();
}

void Pet::startRunaway() {
  if (isEgg() || ceremony != CER_NONE) return;
  lastEnd = CER_RUNAWAY;
  ceremony = CER_RUNAWAY;
  ceremonyUntil = deadlineIn(CEREMONY_MS);
  sfxPlay(SFX_BYE);
  save();
}

void Pet::release() {
  if (isEgg() || ceremony != CER_NONE) return;
  lastEnd = CER_RELEASE;
  ceremony = CER_RELEASE;
  ceremonyUntil = deadlineIn(CEREMONY_MS);
  heartUntil = ceremonyUntil;
  sfxPlay(SFX_BYE);
  save();
}

void Pet::hatch() {
  realAgeMin = 0;      // its real age starts now, not with the egg
  growFrac = 0;
  speciesId = eggTarget;
  shiny = eggShiny;
  // IV del individuo (cada crianza es unica). Se tiran ANTES de resetear el
  // vinculo a proposito: el careBonus que los empuja es el del bicho anterior.
  rollIVs();
  trAtk = trDef = trSpe = 0;
  goodTicks = 0;
  calmTicks = 0;
  berryKnown = false;
  farewellDone = false;
  bond = 0;          // vinculo, medallas y nombre son del individuo
  medals = 0;
  newMedal = 0;
  nick[0] = 0;
  originKind = ORIGIN_EGG;     // out of the player's own egg
  registerSpecies(speciesId);  // criado = registrado en la pokedex
  // Start empty: checkLearnGates() fills the level-1 moves. Seeding from TMs
  // instead would hand a newborn FIRE BLAST, which no level 1 creature knows.
  for (int i = 0; i < MOVE_SLOTS; i++) moves[i] = 0;
  learnQCount = 0;
  lastLearnLevel = 0;
  checkLearnGates();
  checkMedals();     // por si nace ya en forma final (legendario)
  sfxPlay(SFX_HATCH);
  save();
}

// ¿se dan ya las condiciones para evolucionar? Cada descuido retrasa la
// evolucion 1 nivel, y ademas tiene que estar bien cuidado en ese momento
// (ninguna estadistica por debajo de 40). NO evoluciona sola: la dispara el
// usuario tocando al bicho (evolve()), para que vea la transformacion.
bool Pet::canEvolveNow() const {
  if (frozen) return false;     // frozen at the form it was banked in
  if (isEgg() || sleeping || ceremony != CER_NONE) return false;
  const DexEntry &d = DEX_TBL[speciesId];
  if (d.evolvesTo == 0) return false;
  // The TARGET has to be drawable, not merely present in the table. Evolution
  // is one-way, so evolving into a species with no art or no pack on the card
  // hands the player a dex number forever -- exactly what eeveeOptions()
  // already prevents for the branch. The linear path never had the same guard,
  // and evolution targets routinely reach OUT of the installed region: STEELIX
  // and BLISSEY always did, and Gen 8/9 added nine more (GIRAFARIG ->
  // FARIGIRAF, LINOONE -> OBSTAGOON and the rest) that land in Galar and
  // Paldea. One rule for both paths, stated as what is ALLOWED.
  if (!evoTargetShowable()) return false;
  // evoPen is the day owed for retiring the PREVIOUS creature early. It rides
  // on the same threshold careMistakes already moves, so there is one rule for
  // "this creature evolves later" rather than two that can disagree.
  return level() >= (uint16_t)(d.evolveLevel + careMistakes + evoPen) &&
         lowestStat() >= 40;
}

// Is there any form this creature could evolve INTO that this player could
// actually be shown? For EEVEE that is the filtered branch; for everything else
// it is the single target in the table.
bool Pet::evoTargetShowable() const {
  int16_t options[EVO_BRANCH_MAX];
  return evoOptions(speciesId, options) > 0;
}

void Pet::evolve() {
  if (!canEvolveNow()) return;
  int16_t options[EVO_BRANCH_MAX];
  uint8_t n = evoOptions(speciesId, options);
  if (!n) return;
  int16_t fresh[EVO_BRANCH_MAX];
  uint8_t freshCount = 0;
  for (uint8_t i = 0; i < n; i++)
    if (!isRegistered(options[i])) fresh[freshCount++] = options[i];
  int16_t next = freshCount ? fresh[random(freshCount)] : options[random(n)];
  prevSpeciesId = speciesId;
  applyEvolution(next);
}

bool Pet::evolveTo(int16_t target) {
  if (!canEvolveNow()) return false;
  int16_t options[EVO_BRANCH_MAX];
  uint8_t n = evoOptions(speciesId, options);
  for (uint8_t i = 0; i < n; i++) {
    if (options[i] != target) continue;
    prevSpeciesId = speciesId;
    applyEvolution(target);
    return true;
  }
  return false;
}

void Pet::applyEvolution(int16_t next) {
  speciesId = next;
  registerSpecies(speciesId);
  checkLearnGates();   // the new form may gate a move at this very level
  sfxPlay(SFX_EVOLVE);
  evolveUntil = deadlineIn(EVOLVE_ANIM_MS);
  save();
}

void Pet::feed() {
  feedBerry(0);
}

void Pet::feedBerry(uint8_t color) {
  if (ceremony != CER_NONE) return;
  if (isEgg() || sleeping) return;
  if (lovesBerry(color)) {
    fullness = clamp100(fullness + 35);
    joy = clamp100(joy + 10);
    heartUntil = deadlineIn(HEART_MS);  // "le encanta!"
    berryKnown = true;                 // descubierto: se muestra en la ficha
    addBond(2);
  } else {
    fullness = clamp100(fullness + 25);
  }
  eatUntil = deadlineIn(EAT_ANIM_MS);
  registerCare();
  save();
}

void Pet::feedCandy() {
  if (ceremony != CER_NONE) return;
  if (isEgg() || sleeping) return;
  fullness = clamp100(fullness + 10);
  joy = clamp100(joy + 12);
  weight = clamp100(weight + 12);  // las chuches pasan factura
  eatUntil = deadlineIn(EAT_ANIM_MS);
  registerCare();
  save();
}

uint8_t Pet::playResult(uint8_t score) {
  if (ceremony != CER_NONE || isEgg()) return 0;
  // The ball game is DEFENCE's trainer now. It used to train SPEED, which was
  // moved to its own reaction test to stop playing being a stat grind -- and
  // that left DEF with no active trainer at all, only the slow passive tick.
  // Keeping the ball on the defensive stat fits it: you are stopping something
  // from getting past you.
  uint8_t before = trDef;
  uint8_t gain = score / 2;
  if (gain > 18) gain = 18;          // the same per-session ceiling as the bag
  uint16_t v = (uint16_t)trDef + gain;
  trDef = v > trMaxDef() ? trMaxDef() : (uint8_t)v;
  gain = trDef - before;
  joy = clamp100(joy + 5 + (score > 15 ? 30 : score * 2));
  energy = dropTo(energy, 10 + score / 2, 5);
  fullness = dropTo(fullness, 5, 5);
  int burn = (int)weight - score * 2;  // el ejercicio quema peso
  weight = burn > 0 ? burn : 0;
  if (score >= 5) heartUntil = deadlineIn(HEART_MS);
  if (score > gameHi) gameHi = score;  // nuevo record
  // Training bonds, and it scales with the session: a token effort is worth the
  // base, a full one is worth more. The daily cap in addBond() still stops it
  // being farmed -- this changes how fast a good session gets there, not the
  // ceiling.
  addBond((uint8_t)(2 + gain / 6));
  registerCare();
  save();
  return gain;
}

// saco de entrenamiento: los golpes entrenan la fuerza. Devuelve la subida.
uint8_t Pet::rewardTraining(uint8_t amount, uint8_t &which) {
  which = 0;
  if (ceremony != CER_NONE || isEgg() || !amount) return 0;
  // Only the stats with headroom are candidates.
  uint8_t room[3], n = 0;
  if (trAtk < trMaxAtk()) room[n++] = 0;
  if (trDef < trMaxDef()) room[n++] = 1;
  if (trSpe < trMaxSpe()) room[n++] = 2;
  if (!n) return 0;                     // nothing left to train
  which = room[random(n)];
  uint8_t before, capped;
  switch (which) {
    case 0: before = trAtk; capped = trMaxAtk(); trAtk = (uint8_t)min<uint16_t>(before + amount, capped); amount = trAtk - before; break;
    case 1: before = trDef; capped = trMaxDef(); trDef = (uint8_t)min<uint16_t>(before + amount, capped); amount = trDef - before; break;
    default: before = trSpe; capped = trMaxSpe(); trSpe = (uint8_t)min<uint16_t>(before + amount, capped); amount = trSpe - before; break;
  }
  // The IV-bound ceiling is never crossed: a mediocre individual not reaching
  // as far is the whole point of trMaxFor().
  save();
  return amount;
}

uint8_t Pet::trainSpeed(uint16_t hits) {
  if (ceremony != CER_NONE || isEgg()) return 0;
  uint8_t gain = hits / 2;          // ~2 reactions = 1 point
  if (gain > 18) gain = 18;         // same per-session ceiling as the bag
  uint8_t before = trSpe;
  uint8_t v = trSpe + gain;
  trSpe = v > trMaxSpe() ? trMaxSpe() : v;   // el IV pone el techo
  gain = trSpe - before;
  energy = dropTo(energy, 10, 5);
  fullness = dropTo(fullness, 4, 5);
  int burn = (int)weight - hits / 2;
  weight = burn > 0 ? burn : 0;
  joy = clamp100(joy + 4);
  if (hits > spdHi) spdHi = hits;
  // Training bonds, and it scales with the session: a token effort is worth the
  // base, a full one is worth more. The daily cap in addBond() still stops it
  // being farmed -- this changes how fast a good session gets there, not the
  // ceiling.
  addBond((uint8_t)(2 + gain / 6));
  registerCare();
  save();
  return gain;
}

uint8_t Pet::trainStrength(uint16_t hits) {
  if (ceremony != CER_NONE || isEgg()) return 0;
  uint8_t gain = hits / 4;          // ~4 golpes = 1 punto de entrenamiento
  if (gain > 18) gain = 18;         // tope por sesion: la FUE se forja a fuego lento
  uint8_t before = trAtk;
  uint8_t v = trAtk + gain;
  trAtk = v > trMaxAtk() ? trMaxAtk() : v;  // el IV pone el techo
  gain = trAtk - before;            // lo que de verdad subio (puede topar)
  energy = dropTo(energy, 12, 5);   // cansa
  fullness = dropTo(fullness, 5, 5);
  int burn = (int)weight - hits / 3;  // tambien quema peso
  weight = burn > 0 ? burn : 0;
  joy = clamp100(joy + 6);
  if (hits >= 20) heartUntil = deadlineIn(HEART_MS);
  if (hits > strHi) strHi = hits;   // record de golpes
  // Training bonds, and it scales with the session: a token effort is worth the
  // base, a full one is worth more. The daily cap in addBond() still stops it
  // being farmed -- this changes how fast a good session gets there, not the
  // ceiling.
  addBond((uint8_t)(2 + gain / 6));
  registerCare();
  save();
  return gain;
}

// The type quiz. JOY AND BOND, no stat -- see the note in pet.h. Modelled on
// play() rather than on the three trainers, and it obeys the same contract they
// all do: nothing while an egg or a ceremony is in progress, the daily bond cap
// still applies, the day is registered, and it saves.
uint8_t Pet::playQuiz(uint16_t best) {
  if (ceremony != CER_NONE || isEgg()) return 0;
  // More correct answers are worth more, up to the existing reward ceiling.
  uint8_t gain = (uint8_t)(best * 4);
  if (gain > 40) gain = 40;
  const uint8_t before = joy;
  joy = clamp100(joy + gain);
  gain = joy - before;
  // Concentration is tiring but not physical -- it costs less than the bag and
  // burns no weight, which is what keeps this the game you play when the creature
  // is too worn out for the others.
  energy = dropTo(energy, 4, 5);
  fullness = dropTo(fullness, 2, 5);
  if (best >= 4) heartUntil = deadlineIn(HEART_MS);
  if (best > quizHi) quizHi = best;
  addBond((uint8_t)(2 + best / 3));
  registerCare();
  save();
  return gain;
}

void Pet::play() {
  if (ceremony != CER_NONE) return;
  if (isEgg() || sleeping) return;
  joy = clamp100(joy + 25);
  energy = clamp100(energy - 10);
  fullness = clamp100(fullness - 5);
  heartUntil = deadlineIn(HEART_MS);
  addBond(2);
  registerCare();
  save();
}

// The hour off the RTC, the same source the scene uses. With no clock at all
// there is no night, so a board that has never been set never auto-sleeps.
bool Pet::isNightHour() const {
  if (!lastSeenEpoch) return false;
  int h = (int)((lastSeenEpoch / 3600) % 24);
  // The window may or may not cross midnight, and it must keep working either
  // way: with NIGHT_START 0 the old `h >= START || h < END` was true for every
  // hour of the day, which put the creature to sleep the moment the screen went
  // off at noon. sleep_test catches it, and did.
  if (NIGHT_START < NIGHT_END) return h >= NIGHT_START && h < NIGHT_END;
  return h >= NIGHT_START || h < NIGHT_END;
}

// Auto-sleep needs the screen off AND the night hours, and is re-checked every
// tick rather than only on the button, so a device put down at 21:00 nods off
// at 22:00 and gets up at 06:00 without anyone touching it.
//
// Both halves earn their place. Screen-off alone paused the game whenever you
// put the device down, and the creature is meant to get hungry during the day.
// The hour alone sent it to bed while you were still playing with it.
//
// Only what this put to sleep is woken by it: a creature the player sent to bed
// with the light button stays there until the player says otherwise.
void Pet::applyAutoSleep() {
  if (isEgg() || ceremony != CER_NONE) return;
  bool night = isNightHour();
  if (screenIsOff && night && !sleeping && sleepAuto != SLEEP_PLAYER) {
    sleeping = true;
    sleepAuto = SLEEP_AUTO;
    pendingSave = true;
  }
  // NOTHING wakes it here, and that is the whole point. Waking at 06:00 would
  // reopen the hole this exists to close: from the sleep floors, food is empty
  // by 06:15 and every stat by 07:40, so anyone who sleeps past eight would
  // find the creature ready to run away again. It sleeps until YOU are up,
  // which is the screen coming back on.
  if (!night && sleepAuto == SLEEP_PLAYER) sleepAuto = SLEEP_NONE;  // a new day
}

void Pet::setScreenOff(bool off) {
  screenIsOff = off;
  // Coming back to the device is what wakes it -- only if the device is what
  // put it to sleep. A creature sent to bed with the light stays there.
  if (!off && sleeping && sleepAuto == SLEEP_AUTO) {
    sleeping = false;
    sleepAuto = SLEEP_NONE;
  }
  applyAutoSleep();
  save();
}

void Pet::toggleLight() {
  if (ceremony != CER_NONE) return;
  if (isEgg()) return;
  sleeping = !sleeping;
  // The player's hand beats the clock until morning: waking it at 23:00 must
  // not be undone a minute later by the auto-sleep, and neither must putting
  // it to bed early.
  sleepAuto = SLEEP_PLAYER;
  save();
}

void Pet::clean() {
  if (ceremony != CER_NONE) return;
  poops = 0;
  hygiene = 100;
  addBond(1);
  registerCare();
  save();
}

void Pet::affection(uint8_t joyGain, uint32_t heartMs, uint8_t bondGain) {
  if (ceremony != CER_NONE) return;
  if (isEgg() || sleeping) return;
  joy = clamp100(joy + joyGain);
  heartUntil = deadlineIn(heartMs);
  const uint8_t oldBond = bond, oldCount = bondToday;
  const uint32_t oldDay = bondDay;
  addBond(bondGain);
  if (bond != oldBond || bondToday != oldCount || bondDay != oldDay) save();
}

void Pet::caress() {
  affection(5, HEART_MS, 1);
}

void Pet::cuddle() {
  affection(10, 2500UL, 2);
}

void Pet::eggTap() {
  if (!isEgg()) return;
  if (++eggTaps >= 3) hatch();
  else save();
}

PetMood Pet::mood() const {
  if (sleeping) return MOOD_SLEEPING;
  if (eating()) return MOOD_EATING;
  if (lowestStat() < 25) return MOOD_SAD;
  return MOOD_HAPPY;
}

bool Pet::saveCoreSnapshot() {
  const uint32_t nextGen = saveGeneration + 1;
  PetCoreSnapshot snapshot = {};
  snapshot.ageMinutes = ageMinutes;
  snapshot.lastSeenEpoch = lastSeenEpoch;
  snapshot.speciesId = speciesId;
  snapshot.eggTarget = eggTarget;
  snapshot.medals = medals;
  snapshot.fullness = fullness; snapshot.joy = joy;
  snapshot.energy = energy; snapshot.hygiene = hygiene;
  snapshot.poops = poops; snapshot.weight = weight;
  snapshot.ivAtk = ivAtk; snapshot.ivDef = ivDef;
  snapshot.ivSpe = ivSpe; snapshot.ivHp = ivHp;
  snapshot.trAtk = trAtk; snapshot.trDef = trDef; snapshot.trSpe = trSpe;
  memcpy(snapshot.moves, moves, sizeof(moves));
  snapshot.lastLearnLevel = lastLearnLevel;
  snapshot.berryKnown = (berryKnown ? PM_BERRY : 0) | (farewellDone ? PM_FAREWELL : 0);
  snapshot.shiny = shiny;
  snapshot.eggShiny = eggShiny; snapshot.starterPick = starterPick;
  snapshot.evoPen = evoPen; snapshot.sleepAuto = sleepAuto;
  snapshot.retirePending = retirePending; snapshot.eggTaps = eggTaps;
  snapshot.careMistakes = careMistakes; snapshot.sleeping = sleeping;
  snapshot.lastEnd = lastEnd; snapshot.frozen = frozen; snapshot.bond = bond;
  snapshot.originKind = originKind;
  strncpy(snapshot.nick, nick, sizeof(snapshot.nick) - 1);

  uint8_t buf[PET_CORE_CAP] = {};
  memcpy(buf, &snapshot, PET_FIXED);
  // The pending handover rides along, so the new egg and the creature it
  // replaced commit in the same write.
  buf[PET_TAIL_KIND] = endedKind;
  // The count and its day must commit in the same checkpoint.
  buf[PET_TAIL_RSVD] = bondToday;
  ckptWr16(buf + PET_TAIL_MONLEN, (uint16_t)sizeof(PartyMon));
  memcpy(buf + PET_TAIL_MON, &endedMon, sizeof(PartyMon));
  ckptWr32(buf + PET_BODY, PET_BOND_MAGIC);
  ckptWr32(buf + PET_BODY + 4, bondDay);
  const size_t ageOff = PET_BODY + PET_BOND_BYTES;
  ckptWr32(buf + ageOff, PET_AGE_MAGIC);
  ckptWr32(buf + ageOff + 4, realAgeMin);
  buf[ageOff + 8] = growFrac;

  uint16_t total = ckptSeal(buf, ageOff + PET_AGE_BYTES, PET_CORE_MAGIC, PET_CORE_VERSION, nextGen);
  const char *key = ckptSlot(nextGen, "petA", "petB");
  const size_t writtenBytes = prefs.putBytes(key, buf, total);
  if (writtenBytes != total) {
    Serial.printf("save: %s wrote %u/%u bytes\n", key, (unsigned)writtenBytes, (unsigned)total);
    return false;
  }
  // Read it back and re-check the CRC before believing it. This catches a
  // rejected or short write, which is what a full or failing NVS looks like
  // from up here -- it cannot catch a marginal cell that reads correctly now
  // and decays later, which is what the second slot is for.
  PetCoreSnapshot written;
  if (!readPetCore(prefs, key, written) || written.generation != nextGen) {
    Serial.printf("save: %s read-back failed\n", key);
    return false;
  }
  saveGeneration = nextGen;
  return true;
}

bool Pet::loadCoreSnapshot() {
  uint8_t buf[PET_CORE_CAP];
  uint16_t n = ckptReadNewest(prefs, "petA", "petB", PET_CORE_MAGIC, buf, sizeof(buf));
  if (!n) return false;
  PetCoreSnapshot snapshot;
  petCoreFromBytes(buf, n, snapshot);

  // The v2 tail, if this record has one. A v1 blob stops at PET_FIXED and both
  // fields keep their initialisers, which reads as "nothing waiting for a slot".
  const size_t body = n - CKPT_CRC;
  endedKind = CER_NONE;
  endedMon = PartyMon();
  bondToday = 0;
  bondDay = 0;
  bool haveLive = false;
  growFrac = 0;
  uint32_t live = 0;
  if (body >= PET_TAIL_MON) {
    size_t monLen = ckptRd16(buf + PET_TAIL_MONLEN);
    if (monLen && PET_TAIL_MON + monLen <= body) {
      // Prefix rule again: a record from before PartyMon grew lands in the front
      // and the care block keeps its initialisers, which stateVersion 0 already
      // means "predates care state". A longer one is truncated.
      memcpy(&endedMon, buf + PET_TAIL_MON,
             monLen < sizeof(PartyMon) ? monLen : sizeof(PartyMon));
      uint8_t kind = buf[PET_TAIL_KIND];
      // Only the two endings that actually bank a creature, and only if there
      // is one: a junk kind must not park an empty record in the chooser.
      if ((kind == CER_FAREWELL || kind == CER_RELEASE) && !endedMon.empty())
        endedKind = kind;
      else
        endedMon = PartyMon();
      const size_t tailOffset = PET_TAIL_MON + monLen;
      if (body >= tailOffset + PET_BOND_BYTES &&
          ckptRd32(buf + tailOffset) == PET_BOND_MAGIC) {
        bondToday = buf[PET_TAIL_RSVD];
        bondDay = ckptRd32(buf + tailOffset + 4);
        const size_t ageOffset = tailOffset + PET_BOND_BYTES;
        if (body >= ageOffset + PET_AGE_BYTES &&
            ckptRd32(buf + ageOffset) == PET_AGE_MAGIC) {
          live = ckptRd32(buf + ageOffset + 4);
          growFrac = buf[ageOffset + 8];
          haveLive = true;
        }
      } else if (body == tailOffset + 5) {
        // Untagged 5-byte realAgeMin + growFrac tail from pre-merge PR #7 builds
        // (distinct from v4.3.1's 8-byte "BDAY" block and older 0-byte tails).
        live = ckptRd32(buf + tailOffset);
        growFrac = buf[tailOffset + 4];
        haveLive = true;
      }
    }
  }

  saveGeneration = snapshot.generation;
  ageMinutes = snapshot.ageMinutes;
  // No real age stored (a save from before it existed): its game age, which is
  // exact for everything raised at the normal speed.
  realAgeMin = haveLive ? live : ageMinutes;
  lastSeenEpoch = snapshot.lastSeenEpoch;
  speciesId = snapshot.speciesId;
  eggTarget = snapshot.eggTarget;
  medals = snapshot.medals;
  fullness = snapshot.fullness; joy = snapshot.joy;
  energy = snapshot.energy; hygiene = snapshot.hygiene;
  poops = snapshot.poops; weight = snapshot.weight;
  ivAtk = snapshot.ivAtk; ivDef = snapshot.ivDef;
  ivSpe = snapshot.ivSpe; ivHp = snapshot.ivHp;
  trAtk = snapshot.trAtk; trDef = snapshot.trDef; trSpe = snapshot.trSpe;
  memcpy(moves, snapshot.moves, sizeof(moves));
  lastLearnLevel = snapshot.lastLearnLevel;
  berryKnown = (snapshot.berryKnown & PM_BERRY) != 0;
  farewellDone = (snapshot.berryKnown & PM_FAREWELL) != 0;
  shiny = snapshot.shiny != 0;
  eggShiny = snapshot.eggShiny != 0; starterPick = snapshot.starterPick != 0;
  evoPen = snapshot.evoPen; sleepAuto = snapshot.sleepAuto;
  retirePending = snapshot.retirePending != 0; eggTaps = snapshot.eggTaps;
  careMistakes = snapshot.careMistakes; sleeping = snapshot.sleeping != 0;
  lastEnd = snapshot.lastEnd; frozen = snapshot.frozen != 0; bond = snapshot.bond;
  originKind = snapshot.originKind <= ORIGIN_WILD ? snapshot.originKind : ORIGIN_UNKNOWN;
  memcpy(nick, snapshot.nick, sizeof(nick));
  nick[sizeof(nick) - 1] = 0;
  return true;
}

// LEGACY_SYNC_MS used to throttle a second write pass over ~40 scalar keys
// here; that pass is gone entirely now (see the comment beside lastTick in
// pet.h) rather than merely throttled. save() writes the checkpoint only.
void Pet::save() {
  if (!opened) return;
  // A failure returns before anything else runs, so a rejected write leaves
  // the previous checkpoint exactly as it was rather than half-updating it.
  if (!saveCoreSnapshot()) {
    pendingSave = true;
    if (saveFailures < 255) saveFailures++;
    Serial.println("save: pet checkpoint failed");
    return;
  }
  if (!savePlayerSnapshot()) {
    pendingSave = true;
    if (saveFailures < 255) saveFailures++;
    Serial.println("save: player checkpoint failed");
    return;
  }
  ticksSinceSave = 0;
  pendingSave = false;
  saveFailures = 0;
}

void Pet::load() {
  fullness = prefs.getUChar("full", 80);
  joy = prefs.getUChar("joy", 80);
  energy = prefs.getUChar("ene", 80);
  hygiene = prefs.getUChar("hyg", 100);
  poops = prefs.getUChar("poop", 0);
  weight = prefs.getUChar("wgt", 0);
  if (prefs.isKey("ivat")) {
    ivAtk = prefs.getUChar("ivat", 16);
    ivDef = prefs.getUChar("ivdf", 16);
    ivSpe = prefs.getUChar("ivsp", 16);
    ivHp = prefs.getUChar("ivhp", 16);
  } else {
    // migracion desde los genes (90-110%) a IV (8-31) conservando la calidad
    // relativa: quien tenia un gen top mantiene un IV top. El IV de vitalidad
    // no existia, se tira ahora.
    ivAtk = ivFromGene(prefs.getUChar("gatk", 0));
    ivDef = ivFromGene(prefs.getUChar("gdef", 0));
    ivSpe = ivFromGene(prefs.getUChar("gspe", 0));
    ivHp = rollIV(0);
  }
  trAtk = prefs.getUChar("tatk", 0);
  trDef = prefs.getUChar("tdef", 0);
  trSpe = prefs.getUChar("tspe", 0);
  // un guardado antiguo puede traer entrenamiento por encima del nuevo tope
  if (trAtk > trMaxAtk()) trAtk = trMaxAtk();
  if (trDef > trMaxDef()) trDef = trMaxDef();
  if (trSpe > trMaxSpe()) trSpe = trMaxSpe();
  berryKnown = prefs.getBool("bk", false);
  shiny = prefs.getBool("shy", false);
  eggShiny = prefs.getBool("eshy", false);
  starterPick = prefs.getBool("stpk", false);
  evoPen = prefs.getUChar("evop", 0);
  sleepAuto = prefs.getUChar("slpa", SLEEP_NONE);
  retirePending = prefs.getBool("rtpn", false);
  loadBlob(prefs, "dexsh", dexShinyReg, sizeof(dexShinyReg));
  lastSeenEpoch = prefs.getUInt("seen", 0);
  ageMinutes = prefs.getUInt("age", 0);
  realAgeMin = ageMinutes;    // the legacy keys predate the speed setting
  growFrac = 0;
  if (prefs.isKey("dexn")) {
    speciesId = prefs.getShort("dexn", -1);
    eggTarget = prefs.getShort("eggT2", 4);
  } else {
    // migracion desde la version con indices de flash (0-8)
    static const uint8_t OLD2DEX[9] = { 4, 5, 6, 1, 2, 3, 7, 8, 9 };
    int8_t old = prefs.getChar("spec", -1);
    speciesId = (old >= 0 && old < 9) ? OLD2DEX[old] : -1;
    int8_t oldT = prefs.getChar("eggT", 0);
    eggTarget = (oldT >= 0 && oldT < 9) ? OLD2DEX[oldT] : 4;
  }
  eggTaps = prefs.getUChar("crack", 0);
  careMistakes = prefs.getUChar("mist", 0);
  sleeping = prefs.getBool("sleep", false);
  lastEnd = prefs.getUChar("lend", CER_NONE);
  loadBlob(prefs, "dexreg", dexReg, sizeof(dexReg));
  streak = prefs.getUShort("strk", 0);
  bestStreak = prefs.getUShort("bstrk", 0);
  lastCareDay = prefs.getUInt("cday", 0);
  bond = prefs.getUChar("bond", 0);
  medals = prefs.getUShort("medal", 0);
  totalMedals = prefs.getUShort("tmedal", 0);
  lastMilestone = prefs.getUShort("mstone", 0);
  gameHi = prefs.getUShort("ghi", 0);
  strHi = prefs.getUShort("shi", 0);
  spdHi = prefs.getUShort("qhi", 0);
  memoHi = prefs.getUShort("mhi", 0);   // absent on an older save: no record yet
  quizHi = 0;
  prefs.getString("nick", nick, sizeof(nick));
  // Moves load last: relearnFromLevel() needs speciesId and ageMinutes, both of
  // which are read above. A save from before moves existed has no "mvs" key and
  // leaves the array zeroed, so an established pet is handed the moveset it
  // should already have rather than walking into a battle knowing nothing.
  loadBlob(prefs, "mvs", moves, sizeof(moves));
  for (int i = 0; i < MOVE_SLOTS; i++)
    if (moves[i] >= MOVE_COUNT) moves[i] = 0;   // never index MOVE_TBL with junk
  lastLearnLevel = prefs.getUChar("mvlv", 0);
  frozen = prefs.getBool("froz", false);
  avatar = prefs.getUChar("avtr", 0);
  // Absent on a Kanto-only save, which leaves both arrays zeroed -- exactly
  // "no Johto or Hoenn badges yet".
  loadBlob(prefs, "badgX", badgesX, sizeof(badgesX));
  loadBlob(prefs, "badhX", badgesHardX, sizeof(badgesHardX));
  region = prefs.getUChar("reg", REGION_ALL);
  if (region >= REGION_COUNT) region = REGION_ALL;
  // REGION_ALL is the LAST entry of the table and is persisted RAW, so growing
  // the table silently renames whatever the player had chosen: with Galar and
  // Paldea appended, ALL moved 7 -> 9 and a stored 7 became GALAR -- a region
  // with no sprite pack, which would have emptied the egg pool of every save
  // still on the default. "regn" records the table size the save was written
  // with so that cannot happen again; its absence means the last build that
  // had none, which had 8 entries and ALL at 7.
  uint8_t storedRegions = prefs.getUChar("regn", 0);
  if (storedRegions != REGION_COUNT) {
    if (!storedRegions) storedRegions = 8;
    if (region >= (uint8_t)(storedRegions - 1)) region = REGION_ALL;
  }
  // A save from the Kanto-only build has neither key; getBytes leaves the
  // array at its zeroed initialiser, which is exactly "nothing remembered".
  loadBlob(prefs, "eggR", eggByRegion, sizeof(eggByRegion));
  prefs.getString("tnam", trainerName, sizeof(trainerName));
  if (avatar >= AVATAR_COUNT) avatar = 0;   // a save from when there were four
  badges = prefs.getUShort("badg", 0);
  badgesHard = prefs.getUShort("badh", 0);
  // The player's progress, on the same terms as the creature's below: if the
  // record is there it is what the firmware believes, and the legacy keys read
  // above were only the migration path.
  const bool playerCkptLoaded = loadPlayerSnapshot();
  if (!playerCkptLoaded && (prefs.isKey("plyA") || prefs.isKey("plyB")))
    Serial.println("save: BOTH player checkpoints failed; using legacy keys");

  // The checkpoint is the truth about the creature; the legacy reads above are
  // what a save from before it existed has, and what a backup restores. Both
  // clamps have to be re-applied, because the checkpoint bypassed the ones the
  // legacy path already did.
  const bool petCkptLoaded = loadCoreSnapshot();
  if (petCkptLoaded) {
    if (trAtk > trMaxAtk()) trAtk = trMaxAtk();
    if (trDef > trMaxDef()) trDef = trMaxDef();
    if (trSpe > trMaxSpe()) trSpe = trMaxSpe();
    for (int i = 0; i < MOVE_SLOTS; i++)
      if (moves[i] >= MOVE_COUNT) moves[i] = 0;
  } else if (prefs.isKey("petA") || prefs.isKey("petB")) {
    // There ARE checkpoints and neither one could be read. Louder than the
    // upgrade case below, because it means both slots were lost at once and the
    // creature now standing on the panel came from the legacy keys instead --
    // which is the torn-write path, so it may be a mixture of two lives.
    Serial.println("save: BOTH pet checkpoints failed; using legacy keys");
  } else if (prefs.isKey("dexn")) {
    // Normal exactly once per device: a save written by a build from before the
    // checkpoints existed.
    Serial.println("save: no pet checkpoint yet, migrating from legacy keys");
  }
  if (!isEgg() && moveCount() == 0 && lastLearnLevel == 0) {
    // save from before moves existed: hand it the set it should already have
    // rather than a queue of every gate it ever passed
    relearnFromLevel();
    lastLearnLevel = level();
  }
  learnQCount = 0;      // rebuilt from lastLearnLevel by the next tick
  checkLearnGates();
  // siembra: la mascota actual cuenta como criada (guardados antiguos)
  if (speciesId >= 1) registerSpecies(speciesId);
  checkTunes(false);   // older saves earn qualified tunes before the migration save
  // Now that the legacy keys are the ONLY migration path and are never
  // rewritten, a checkpoint missing here would otherwise wait for "the next
  // save" to exist at all -- and EXPORT, or a crash, between boot and whatever
  // incidentally triggers one would see an incomplete record. Create it now,
  // once, so the checkpoint is authoritative the moment begin() returns.
  if (!petCkptLoaded || !playerCkptLoaded) save();
}
