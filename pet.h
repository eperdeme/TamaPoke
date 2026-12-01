#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include "dex.h"
#include "trainers.h"   // GYM_REGIONS sizes the badge masks
#include "party.h"
#include "save.h"
#include "music_ids.h"
#include "steps.h"
#include "items.h"

// 1 tick = 1 minuto de juego. Baja este valor para probar mas rapido
// (p. ej. 5000UL = las estadisticas caen 12x mas rapido).
#define PET_TICK_MS 60000UL
// Minutos de juego por nivel. Con 60, CHARMANDER evoluciona a las ~16 h
// de juego con cuidado perfecto.
// The three Pokedex views (see Pet::inDex).
#define DEXV_COMPLETE 0
#define DEXV_HATCHED  1
#define DEXV_CAUGHT   2
// Age is ALWAYS counted in game minutes at this rate, whatever the speed setting
// below: the setting only decides how many game minutes one real minute is worth.
// So switching speed never moves the current level, and saves mean the same thing.
#define MINUTES_PER_LEVEL 60   // first, so tools/gen_web_dex.py reads the real rate
#define MAX_LEVEL 100              // reached at 4d 3h; see level()
#define EAT_ANIM_MS 2500UL
#define HEART_MS 1500UL
#define EVOLVE_ANIM_MS 5200UL              // animacion de evolucion (mas larga = mas epica)
#define CEREMONY_MS 10000UL                // duracion de la despedida en pantalla
// Level speed, a player setting: real minutes per level, 1..60. 60 is the
// original game. ageMinutes stays GAME minutes at MINUTES_PER_LEVEL a level --
// level(), evolution and the farewell all read it unchanged -- and each real
// minute adds 60 / gLevelMins of them, exactly: Pet::growMinute() carries the
// remainder in growFrac, so a level takes exactly gLevelMins real minutes at
// any value, with no drift. Only growth speeds up -- needs, sleep, neglect,
// passive bond and the egg still run in real minutes. Persisted under "lvspd".
#define LEVEL_SPEED_MIN 1
#define LEVEL_SPEED_MAX 60
extern uint8_t gLevelMins;
void levelSpeedLoad();
void levelSpeedSet(int realMinsPerLevel);       // clamped to 1..60

// The farewell level, a player setting: 50..100, default 73 (the original game:
// 72 levels after hatching, three days at the normal speed). Offered only once
// the creature is ALSO in its final form and has not said farewell before.
// Persisted under "fwlv".
#define FAREWELL_LVL_MIN 50
// Jukebox listening reward: +LISTEN_JOY joy every LISTEN_EVERY awake minutes,
// capped at LISTEN_DAILY_MIN minutes per day.
#define LISTEN_EVERY 5
#define LISTEN_JOY 3
#define LISTEN_DAILY_MIN 30

// Unlock conditions for each song in music_ids.h.
enum TuneRuleKind : uint8_t {
  TRULE_FREE = 0, TRULE_BADGES, TRULE_HATCH, TRULE_GOODBYE, TRULE_STREAK, TRULE_CAUGHT
};
struct TuneRule { TuneRuleKind kind; uint16_t n; };
const TuneRule &tuneRule(uint8_t t);

// FAREWELL_LVL_MAX -> keep line below intact:
#define FAREWELL_LVL_MAX 100
#define FAREWELL_LVL_DEFAULT 73
extern uint8_t gFarewellLevel;
void farewellLevelLoad();
void farewellLevelSet(int level);               // clamped to 50..100

// The DEFAULT farewell, as an age: level 73. The live rule is gFarewellLevel
// above; this stays for code and tests that mean "the original game's".
#define FAREWELL_AGE_MIN ((uint32_t)(FAREWELL_LVL_DEFAULT - 1) * MINUTES_PER_LEVEL)
// Retiring a creature BEFORE it has earned its farewell costs the NEXT one a
// day's worth of evolution (24 levels = one day at the normal rate), so a
// faster level speed keeps the same rule.
#define EVO_PENALTY_LEVELS ((uint8_t)24)

// Eggs favour lines the player has not finished (the default, as the game has
// always done). Off: the rarity is rolled the same way, then ANY species of it
// may hatch, repeats included -- no skipping what is already registered and no
// dropping to a lower tier because this one is complete. Persisted under "eggnew".
extern bool gEggPreferNew;
void eggPreferNewLoad();
void eggPreferNewSet(bool on);
// Step counter (QMI8658 IMU + daily milestone rewards). Enabled by default;
// toggled in Settings -> GAME and persisted under "stepen".
extern bool gStepCounterEnabled;
void stepCounterLoad();
void stepCounterSet(bool on);
#define RUNAWAY_TICKS 60                   // se escapa tras 1 h con TODO a cero
// Night, by the RTC: midnight to 06:00. Auto-sleep needs BOTH: the screen off
// AND this window.
// The screen alone would pause the game every time you put the device in a
// pocket -- the creature is supposed to get hungry during the day. The hour
// alone would send it to bed while you were playing. Set the clock in SETTINGS
// or over the console with RTCSET; an unset board reads months out and simply
// never auto-sleeps, which fails in the safe direction (it still drains, and
// the light button still works by hand).
#define NIGHT_START 0
#define NIGHT_END 6
enum : uint8_t { SLEEP_NONE = 0, SLEEP_AUTO, SLEEP_PLAYER };
#define DEF_TRAIN_TICKS 60                 // minutos de bienestar por +1 de DEF
// Passive bond: +1 for every BOND_CALM_TICKS minutes (not necessarily in a row)
// the active creature spends with every need at or above BOND_CALM_MIN, awake
// or asleep, at most BOND_CALM_DAILY a day for the whole game. Separate from the
// allowance actions draw on. Needs drain 4x slower asleep and settle at 30-45
// overnight, so a creature cared for and put down earns through a nap, a night
// is worth about 1.5, and one left awake and ignored earns nothing.
#define BOND_CALM_MIN 50
#define BOND_CALM_TICKS 60
#define BOND_CALM_DAILY 10

// ---------------------------------------------------------------------------
// WHAT A CLOCK READING IS WORTH.
//
// Offline progression multiplies whatever the RTC says by a whole life's worth
// of decay, so the reading is the single most load-bearing number in the save --
// and it comes off a physical part with its own battery that can read zero, come
// up unset, or be dragged anywhere by a host command. The old code trusted it
// three ways over: it adopted a ZERO as the new reference (destroying the only
// record of when the device was last seen, and turning the next good reading
// into a decades-long jump), it rebased silently onto a BACKWARD jump, and it
// CLAMPED a forward jump of any size to two weeks and then applied all of it --
// aging a creature fourteen days it never lived off a garbage reading, which can
// cross the farewell threshold and the level cap in one boot.
//
// So a reading is judged ONCE, here, and every caller asks. Nothing is ever
// clamped away: a rejected or rebased reading costs the player no progress at
// all, it only declines to invent any.
enum ClockVerdict : uint8_t {
  CLK_REJECT = 0,  // not a time at all: keep the reference we already had
  CLK_REBASE,      // a real time, but not a plausible amount of elapsed life
  CLK_APPLY,       // trustworthy: apply *minsOut minutes of offline progression
};
// Nothing before this is a real time: it is the epoch a virgin RTC is seeded
// with, so a reading below it predates the firmware that could have written it.
// The sketch seeds from this same constant rather than restating the number.
#define CLOCK_EPOCH_FLOOR 1767225600UL
// The most offline time that is worth applying. A genuine two-week absence is
// plausible; anything longer is a clock fault, not a holiday.
#define CLOCK_MAX_OFFLINE_MINS (14UL * 24 * 60)
// A reading may sit slightly behind the stored one without being a fault: the
// RTC and millis() drift apart, and the 30 s stamp in loop() can land either
// side of a second. Beyond this the clock genuinely went backwards.
#define CLOCK_BACK_SLACK_SECS 120UL

// THE single answer. `seen` is the stored reference (0 = never set), `now` the
// fresh reading. Writes the minutes to apply into *minsOut, which is 0 for
// anything but CLK_APPLY.
ClockVerdict clockVerdict(uint32_t seen, uint32_t now, uint32_t *minsOut);

// ceremonias de fin de ciclo
enum : uint8_t { CER_NONE = 0, CER_FAREWELL, CER_RUNAWAY, CER_RELEASE };

enum PetMood : uint8_t { MOOD_HAPPY, MOOD_SAD, MOOD_EATING, MOOD_SLEEPING };

// Derived from the IVs by Pet::personality(); see the essay there. The first four
// are IN THE SAME ORDER as the IVs they read (ATK, DEF, SPE, HP), which is what
// lets that function return the winning index directly instead of mapping it.
enum : uint8_t {
  PERS_BOLD = 0,   // strongest attack
  PERS_STURDY,     // strongest defence
  PERS_BRISK,      // fastest
  PERS_HARDY,      // toughest
  PERS_EAGER,      // no standout stat, but good all round
  PERS_CALM,       // no standout stat, and modest -- also what an egg reads as
};

// medallas del individuo (bitmask)
enum : uint16_t {
  MED_LV10 = 1 << 0, MED_LV25 = 1 << 1, MED_LV50 = 1 << 2,
  MED_BERRY = 1 << 3, MED_STREAK7 = 1 << 4, MED_BOND = 1 << 5,
  MED_FINAL = 1 << 6, MED_FIT = 1 << 7,
};
#define MED_COUNT 8

uint8_t moveUnlockLevel(int16_t dex, uint8_t idx);

// The forms `dex` evolves FROM, nearest first (Charizard: Charmeleon, then
// Charmander). The move picker offers their moves too, each behind the level
// that form learns it at, so a move the line skipped -- an evolution taken late,
// or a later form that dropped it -- can still be taught by hand.
#define PRE_EVO_MAX 4
uint8_t preEvolutions(int16_t dex, int16_t *out, uint8_t max);

// ---------------------------------------------------------------------------
// Which regions have their sprite pack on the microSD.
//
// One bit per region and THE DEFAULT IS ALL SET, which is doing two jobs: a
// board with no SD at all keeps today's behaviour rather than presenting an
// empty game, and pet.cpp stays free of any SD dependency. That second part is
// not tidiness -- pet.cpp is compiled into all 33 test binaries and none of
// them link sdmon.cpp, so a direct call would mean stubbing it 33 times. The
// firmware narrows the mask ONCE, after the card mounts. Same shape as
// link.cpp taking a transport pointer instead of calling ESP-NOW across a
// layer, and for the same reason: the tests can drive it.
//
// uint16_t, not uint8_t. REGION_COUNT is 5 today and this project has been
// bitten five separate times by a width chosen for the current size of the dex.
extern uint16_t gRegionArt;
static_assert(REGION_COUNT <= 16, "gRegionArt needs a bit per region");

// Is this region playable? REGION_ALL is available while ANY real region is --
// it is the mixed pool and must not vanish because one pack is missing.
bool regionAvailable(uint8_t r);

// Which region a dex number belongs to, or REGION_ALL if somehow none. The
// regions tile the dex exactly once (dexdata_test pins that), so this is a
// lookup rather than a judgement.
uint8_t regionOfDex(int16_t d);

// A drawable start/middle/end species for checking whether a region pack is
// present. Returns 0 for REGION_ALL or invalid input.
int16_t regionArtProbe(uint8_t region, uint8_t slot);

// The next region the player can actually choose, skipping any whose sprite
// pack is missing. The egg pill cycles with this rather than (region + 1) %
// REGION_COUNT, which would land on a locked region and silently do nothing.
uint8_t nextAvailableRegion(uint8_t from);

// Can this species be put on the panel at all: it has art somewhere, and the
// pack for its region is on the card. THE single answer, asked by the egg pool
// and by every evolution.
bool speciesShowable(int16_t d);

class Pet {
public:
  Pet() = default;
  Pet(const Pet &) = delete;
  Pet &operator=(const Pet &) = delete;

  // Estadisticas 0..100
  uint8_t fullness = 80;  // comida
  uint8_t joy = 80;       // felicidad
  uint8_t energy = 80;    // energia
  uint8_t hygiene = 100;  // limpieza
  uint8_t poops = 0;      // cacas en pantalla (max 3)
  uint8_t weight = 0;     // 0-100: las chuches engordan, el minijuego quema
  // IV (valores individuales 0-31, como en los juegos de 3a gen en adelante):
  // se tiran al eclosionar y no cambian nunca. Aportan IV x nivel / 100 al
  // stat Y ademas fijan el tope de entrenamiento (trMaxFor): un individuo
  // mediocre no solo empieza peor, es que no puede llegar tan lejos.
  uint8_t ivAtk = 16, ivDef = 16, ivSpe = 16, ivHp = 16;
  uint8_t trAtk = 0, trDef = 0, trSpe = 0;
  bool berryKnown = false;  // ya descubrio su baya favorita
  // This creature's farewell is spent: it already said it, or it was caught
  // past the farewell age. Making it active again lets it live on -- it just
  // never offers the farewell, and its blessed egg, a second time. Without
  // this a retired creature could be activated and say goodbye again every few
  // minutes, each time handing out a blessed egg nobody raised.
  bool farewellDone = false;
  bool shiny = false;       // variante de color rara (se sortea en el huevo)
  uint32_t ageMinutes = 0;
  // Real minutes alive and active, whatever the level speed (see PartyMon). The
  // card shows this; nothing in the game's rules reads it.
  uint32_t realAgeMin = 0;
  // The part of a game minute already earned at the current speed, in 1/60ths
  // of a real minute's worth (see growMinute()). Always below gLevelMins.
  uint8_t growFrac = 0;
  // One real minute of growth at the current speed.
  void growMinute();
  // Real minutes until the next level at the current speed, exact.
  uint32_t realMinutesToNextLevel() const;
  int16_t speciesId = -1;      // numero de Pokedex (1..DEX_COUNT), -1 = huevo
  int16_t prevSpeciesId = -1;  // para la animacion de evolucion
  uint8_t careMistakes = 0;   // descuidos: cada uno retrasa la evolucion 1 nivel
  bool sleeping = false;
  uint32_t lastSeenEpoch = 0;   // ultima hora RTC vista (para progresion offline)
  uint8_t ceremony = CER_NONE;  // despedida/escapada/liberacion en curso
  uint8_t lastEnd = CER_NONE;   // como acabo la anterior (afecta al huevo)
  // A finished ceremony hands the creature over here before newEgg() wipes the
  // live state. The UI drains it (endedKind back to CER_NONE) once the pet has
  // either taken a party slot or been let go. Only farewell and release fill
  // it; a runaway leaves endedKind at CER_NONE and the pet is simply gone.
  PartyMon endedMon;
  uint8_t endedKind = CER_NONE;
  // Pokedex bitmaps, one bit per species. Widening these is SAFE on an existing
  // save: getBytes() copies only what was stored, and the array is zeroed by its
  // initialiser, so a 19-byte blob from the Kanto-only build lands in the front
  // and bits 1-151 keep exactly their old meaning.
  uint8_t dexReg[(DEX_COUNT + 7) / 8] = { 0 };       // criados
  uint8_t dexShinyReg[(DEX_COUNT + 7) / 8] = { 0 };  // criados en version shiny
  // Separated Pokedexes by origin: COMPLETE is dexReg | dexHatched | dexCaught;
  // HATCHED follows your eggs and their evolutions; CAUGHT follows wild captures
  // and their evolutions. Each has a shiny twin, appended to the player record
  // in this exact order so older and PR #7 saves stay compatible.
  uint8_t dexHatched[(DEX_COUNT + 7) / 8] = { 0 };
  uint8_t dexShinyCaught[(DEX_COUNT + 7) / 8] = { 0 };
  uint8_t dexCaught[(DEX_COUNT + 7) / 8] = { 0 };
  uint8_t dexHatchedShiny[(DEX_COUNT + 7) / 8] = { 0 };
  // Origin of the live creature: ORIGIN_EGG / ORIGIN_WILD / ORIGIN_UNKNOWN.
  uint8_t originKind = ORIGIN_UNKNOWN;
  bool hatchedLine() const { return originKind == ORIGIN_EGG; }
  // racha de cuidado diario (del jugador: persiste entre crianzas)
  uint16_t streak = 0, bestStreak = 0;
  uint32_t lastCareDay = 0;
  // vinculo (del bicho: sube lento con cuidado, se resetea al nacer otro)
  uint8_t bond = 0;
  char nick[12] = "";    // apodo (vacio = nombre de especie)
  // medallas: del individuo + contador acumulado entre todas las crianzas
  uint16_t medals = 0, totalMedals = 0;
  uint16_t newMedal = 0;   // recien conseguida(s), para celebrar
  uint16_t lastMilestone = 0;  // hito de racha ya celebrado
  uint16_t gameHi = 0;     // record del minijuego (del jugador)
  uint16_t strHi = 0;      // record de golpes al saco

  void begin();                 // carga estado de NVS (o crea el primer huevo)
  void update(uint32_t nowMs);  // llamar en cada loop()

  // Acciones (botones tactiles)
  void feed();              // baya roja (compatibilidad)
  void feedBerry(uint8_t color);  // 0 roja, 1 azul, 2 verde
  void feedCandy();
  bool lovesBerry(uint8_t color) const {
    return !isEgg() && (speciesId % 3) == color;  // gusto oculto por especie
  }

  // ---------------------------------------------------------------------------
  // PERSONALITY: flavour, DERIVED, never stored.
  //
  // No new save field, and none is needed: the IVs are rolled once at hatch and
  // never change again, and they are already persisted -- so anything computed
  // from them is stable across reboots for free. Same trick as lovesBerry()
  // above, which hides a per-species taste inside speciesId.
  //
  // Deliberately NOT derived from speciesId: that changes when the creature
  // evolves, and a companion whose temperament resets the moment it grows up is
  // worse than having none at all.
  //
  // And deliberately NOT a hash of the IVs. A hash is stable but arbitrary --
  // it tells the player nothing and cannot be wrong, which also means it cannot
  // be interesting. This READS THE STATS: the standout IV names the trait, so a
  // BRISK creature really is the fast one, and a player who checks its speed
  // finds the description was true. A creature with no standout stat is
  // described by its overall quality instead, which is the honest reading of a
  // spread with nothing to single out.
  static const uint8_t PERSONALITY_COUNT = 6;
  uint8_t personality() const {
    if (isEgg()) return PERS_CALM;
    const uint8_t v[4] = { ivAtk, ivDef, ivSpe, ivHp };
    uint8_t hi = 0, lo = 0;
    for (uint8_t i = 1; i < 4; i++) {
      if (v[i] > v[hi]) hi = i;      // ties keep the FIRST, so ATK/DEF/SPE/HP is
      if (v[i] < v[lo]) lo = i;      // the tie-break order and it is deterministic
    }
    if ((uint8_t)(v[hi] - v[lo]) <= 4) {
      const uint16_t sum = (uint16_t)ivAtk + ivDef + ivSpe + ivHp;
      return sum >= 4 * 20 ? PERS_EAGER : PERS_CALM;
    }
    // PERS_BOLD/STURDY/BRISK/HARDY are in the same order as v[] above, so the
    // winning index IS the trait. One correspondence rather than a switch that
    // could disagree with the array.
    return hi;
  }
  // The ball game: happiness AND defence training. Returns the DEF gained.
  uint8_t playResult(uint8_t score);
  uint8_t trainStrength(uint16_t hits);  // saco de entrenamiento (entrena FUE)
  // Reaction test: its own trainer, so the ball game can go back to being purely
  // about joy instead of doubling as a stat grind.
  uint8_t trainSpeed(uint16_t hits);
  // What beating a gym leader is worth. Random WHICH stat, but only among the
  // ones with room left -- a random grant that landed on an already-capped stat
  // would silently evaporate, which reads as a bug rather than as luck. Writes
  // the stat into `which` (0 ATK, 1 DEF, 2 SPE) and returns what was actually
  // gained; 0 means every stat is at its ceiling. Costs nothing: the fight
  // already spent the energy, and that is what rate-limits rematching.
  uint8_t rewardTraining(uint8_t amount, uint8_t &which);
  uint16_t spdHi = 0;    // best reaction-test score
  // The old memory record remains in the checkpoint for save compatibility.
  uint16_t memoHi = 0;
  uint16_t quizHi = 0;    // player-wide type-quiz record
  // The type quiz's reward. Deliberately joy and bond rather than a stat: all
  // three trainable stats already have a game (the bag trains ATK, the reaction
  // test SPE, the ball DEF), so a fourth would be another grind rather than
  // another thing to do. Returns the joy actually gained.
  uint8_t playQuiz(uint16_t best);

  // stats de combate: base real de gen 1 + nivel + IV + entrenamiento
  uint16_t atkStat() const;
  uint16_t defStat() const;
  uint16_t speStat() const;
  uint16_t vitStat() const;  // vitalidad (bHp): no se entrena, solo IV y nivel
  // The physical/special split lives on the species (bSpA/bSpD), not the
  // individual: special attack reuses ivAtk/trAtk and special defence reuses
  // ivDef/trDef, so no extra IVs and no save migration. See fetch_pokeapi.py.
  uint16_t spaStat() const;
  uint16_t spdStat() const;

  // The four known moves (indices into MOVE_TBL; 0 = empty slot). Player-chosen
  // once the learn/forget prompt exists -- until then, and for saves made before
  // moves were stored at all, relearnFromLevel() fills them in.
  uint8_t moves[MOVE_SLOTS] = { 0, 0, 0, 0 };
  uint8_t moveCount() const;
  bool knowsMove(uint8_t mv) const;
  // The newest MOVE_SLOTS moves this species has learned by its current level,
  // newest last. Used on hatch, on a fresh save, and to backfill empty slots.
  void relearnFromLevel();
  void ensureCoverage();   // relearnFromLevel(): a second attacking type when one exists
  // The level at which `dex` may legally use learnset entry `i`. A level-up
  // move carries its own; a level-0 entry is a TM/tutor/egg move, which the
  // data gives no level at all, and those unlock together at TM_LEVEL.
  //
  // It is a free function, not a Pet method, because the move PICKER needs the
  // identical answer for a banked party member. Having its own gate is what let
  // a level 22 Charmeleon be offered FIRE BLAST.

  // Moves reachable at this level that are not already known, for the learn
  // prompt. Returns how many were written into out (at most max).
  uint8_t pendingLearnables(uint8_t *out, uint8_t max) const;

  // Player-wide, like the streak and the Pokedex: badges outlive the creature
  // that earned them, so newEgg() must never clear this.
  // A creature brought back out of the party or box. It is FROZEN: it does not
  // age, cannot evolve, and cannot be lost -- a companion rather than a
  // contender. The cost is that its level never rises again, so it stops
  // improving; ageMinutes is simply set to match its banked level, which keeps
  // level() working untouched rather than needing a second source of truth.
  bool frozen = false;
  void reviveFrom(const PartyMon &m);

  // The live creature as a storable record. THE single place a pet becomes a
  // PartyMon: the farewell, a swap and a wild capture all go through it, and
  // CLAUDE.md § "A rule enforced in one path but not its twin" is a list of what
  // happens when three callers each keep their own copy of that.
  PartyMon toPartyMon() const;
  // Make a stored creature the focused one -- the one that ages, levels,
  // evolves and is cared for. Unlike reviveFrom() it is NOT frozen: it picks up
  // its own care state and carries on. A record from before care state existed
  // (stateVersion 0) starts from its banked level with fresh stats, which is
  // the only honest reading of a save that never held them.
  //
  // It does NOT bank whatever is currently live -- the caller owns that, since
  // only it knows whether there is a slot free. Calling this without storing
  // the previous pet first destroys it.
  void switchTo(const PartyMon &m);

  // The player's own name, alongside the badges and the streak: it belongs to
  // whoever is playing, not to the creature, so newEgg() must never clear it.
  char trainerName[12] = "";
  void renameTrainer(const char *n) {
    strncpy(trainerName, n, sizeof(trainerName) - 1);
    trainerName[sizeof(trainerName) - 1] = 0;
    save();
  }

  // Which generation eggs come from. Player-wide, like the badges: it outlives
  // every creature, so newEgg() must never reset it.
  uint8_t region = REGION_ALL;
  // The species this egg would be in each region. Filled in as the player
  // looks, cleared by newEgg(). It exists so that switching region and back
  // shows the SAME creature rather than rolling a fresh one -- without it,
  // toggling would be a re-roll button.
  int16_t eggByRegion[REGION_COUNT] = { 0 };
  void setRegion(uint8_t r);
  const char *regionName() const { return REGIONS[region % REGION_COUNT].name; }
  // How much of one region's dex is filled in, for the Pokedex header.
  uint16_t registeredCountIn(uint16_t lo, uint16_t hi) const {
    uint16_t n = 0;
    for (uint16_t d = lo; d <= hi && d <= DEX_COUNT; d++) if (isRegistered(d)) n++;
    return n;
  }

  uint8_t avatar = 0;       // which player sprite, 0..3
  // Kanto's ladder, under the keys it has always used. Johto and Hoenn live in
  // a SEPARATE array under new keys rather than widening these -- purely
  // additive, so an existing save cannot be misread, exactly the reasoning that
  // put the box under its own key instead of growing the party blob.
  uint16_t badges = 0;      // bit n = trainer n beaten on easy
  uint16_t badgesHard = 0;  // ... and on hard
  uint16_t badgesX[GYM_REGIONS - 1] = { 0 };
  uint16_t badgesHardX[GYM_REGIONS - 1] = { 0 };

  uint16_t badgeMask(uint8_t rg, bool hard) const {
    if (rg == 0) return hard ? badgesHard : badges;
    if (rg >= GYM_REGIONS) return 0;
    return hard ? badgesHardX[rg - 1] : badgesX[rg - 1];
  }
  bool hasBadge(uint8_t rg, uint8_t i, bool hard) const {
    return (badgeMask(rg, hard) >> i) & 1;
  }
  void winBadge(uint8_t rg, uint8_t i, bool hard) {
    if (rg >= GYM_REGIONS) return;
    uint16_t bit = (uint16_t)1 << i;
    if (rg == 0) { if (hard) badgesHard |= bit; else badges |= bit; }
    else if (hard) badgesHardX[rg - 1] |= bit;
    else badgesX[rg - 1] |= bit;
    save();
  }
  uint8_t badgeCountIn(uint8_t rg, bool hard) const {
    uint16_t v = badgeMask(rg, hard);
    uint8_t n = 0;
    while (v) { n += v & 1; v >>= 1; }
    return n;
  }
  // Every region's badges together, for the player card's running total.
  uint8_t badgeCount(bool hard) const {
    uint8_t n = 0;
    for (uint8_t r = 0; r < GYM_REGIONS; r++) n += badgeCountIn(r, hard);
    return n;
  }

  // Level-up learning. lastLearnLevel is the highest level whose gates have
  // been handled, so a move declined once is not offered forever, and the
  // offline catch-up -- which can cross a dozen levels in one go -- queues its
  // offers instead of firing a dozen dialogs at boot.
  uint8_t lastLearnLevel = 0;
  uint8_t learnQueue[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
  uint8_t learnQCount = 0;
  void checkLearnGates();
  bool hasLearnOffer() const { return learnQCount > 0; }
  uint8_t learnOffer() const { return learnQCount ? learnQueue[0] : 0; }
  void acceptLearn(uint8_t slot);   // put the pending move into slot 0..3
  void declineLearn();
  // tope de entrenamiento que permite un IV: 77 (IV 8) .. 100 (IV 31)
  static uint8_t trMaxFor(uint8_t iv) { return 70 + (30 * (uint16_t)iv) / 31; }
  uint8_t trMaxAtk() const { return trMaxFor(ivAtk); }
  uint8_t trMaxDef() const { return trMaxFor(ivDef); }
  uint8_t trMaxSpe() const { return trMaxFor(ivSpe); }
  void play();
  void toggleLight();
  bool isNightHour() const;
  void setScreenOff(bool off);  // the sketch reports the PWR button
  bool screenIsOff = false;
  void dbgTick() { tick(); }   // tests drive minutes directly; tick() is private
  // Keep the legacy key in step too, so tests also cover migration saves.
  void dbgSetSeen(uint32_t e) { lastSeenEpoch = e; prefs.putUInt("seen", e); }
  uint8_t sleepAuto = SLEEP_NONE;   // who decided the current sleep state  // dormir / despertar
  void clean();
  void caress();  // tocar al bicho
  void cuddle();  // pulsacion larga sobre el bicho: mas alegria y grito en el sketch
  void eggTap();  // tocar el huevo: 3 toques y eclosiona
  void newEgg();   // empezar de cero con un inicial aleatorio
  void release();  // soltar (pulsacion larga + confirmar)
  void syncClock(uint32_t nowEpoch);  // aplica el tiempo transcurrido apagado
  void setClock(uint32_t nowEpoch);   // fija la hora sin aplicar progresion
  void startFarewell();  // tambien usable desde la consola serie (BYE)
  // Retire on demand. An early retire gives the creature up and delays the next
  // creature's evolutions; an earned or previously spent farewell banks it.
  void startRetire();
  bool canRetireNow() const;
  // Free when the farewell is earned now, or was already spent: retiring a
  // creature that has had its farewell banks it again at no cost (the egg is
  // neutral; see startRetire()). Without the second half the old companion
  // would be retired "early" -- and an early retire gives it up for good.
  bool retireIsFree() const { return canFarewellNow() || farewellDone; }
  // Was the retire NOW IN PROGRESS an early one? THE single answer, asked by
  // snapshotForParty() and by the tests. Distinct from retireIsFree(), which asks
  // whether a retire started right now WOULD be free: this one remembers what the
  // retire that is already running actually was, and outlives the moment it began.
  bool retireIsEarly() const { return retirePending; }
  uint8_t evoPenalty() const { return evoPen; }
  void startRunaway();   // tambien usable desde la consola serie (RUN)

  bool isEgg() const { return speciesId < 0; }
  uint8_t eggCracks() const { return eggTaps; }
  bool eating() const { return millis() < eatUntil; }
  uint32_t eatLeftMs() const { uint32_t n = millis(); return (int32_t)(eatUntil - n) > 0 ? eatUntil - n : 0; }
  bool showHeart() const { return millis() < heartUntil; }
  bool evolving() const { return millis() < evolveUntil; }
  float evolveT() const {     // progreso de la animacion de evolucion 0..1
    uint32_t n = millis();
    uint32_t left = evolveUntil > n ? evolveUntil - n : 0;
    return 1.0f - (float)left / (float)EVOLVE_ANIM_MS;
  }
  bool canEvolveNow() const;  // condiciones de evolucion cumplidas (lista)
  void evolve();              // dispara la transformacion (la llama un toque del usuario)
  bool evolveTo(int16_t target);
  bool canFarewellNow() const;  // forma final + 7 dias: lista para despedirse (boton)
  // Total neglect RIGHT NOW. THE single answer: tick() counts against it and
  // canRunawayNow() re-checks it, because neglectTicks is frozen (neither
  // counted nor cleared) while asleep and so can outlive the state that
  // earned it -- see sleep_test.
  bool inTotalNeglect() const { return !fullness && !joy && !energy && !hygiene; }
  bool canRunawayNow() const;   // abandono total 1h: lista para escaparse (boton triste)
  // Is there a form this creature could evolve into that this player could be
  // SHOWN? Public so a test can drive it without reconstructing canEvolveNow().
  bool evoTargetShowable() const;
  // el usuario decide en un dialogo; "mantener/quedaros" pospone y re-ofrece luego
  bool wantEvolveButton() const { return canEvolveNow() && level() > evoDeclinedLv; }
  bool wantFarewellButton() const { return canFarewellNow() && ageMinutes >= farDeclinedAge; }
  void declineEvolve() { evoDeclinedLv = level(); }              // re-ofrece al subir de nivel
  void declineFarewell() { farDeclinedAge = ageMinutes + 1440; } // re-ofrece dentro de 1 dia
  // primera partida: el jugador elige inicial (Bulbasaur/Charmander/Squirtle)
  bool awaitingStarter() const { return starterPick; }
  void chooseStarter(int16_t dex) { eggTarget = dex; starterPick = false; save(); }
  // Empties NVS; the caller restarts into a new game (serial command WIPE).
  // BOTH generation counters go back to zero with it, or the next save would
  // write a record numbered above the empty slots and the parity invariant in
  // ckptSlot() would no longer hold.
  //
  // It does NOT stop later saves. Keeping the in-RAM creature from being written
  // back over the wipe is the job of saveInhibited in the sketch, next to the
  // flush hooks that are the actual risk -- one guard, where the callers are.
  bool factoryReset() {
    resetArm();
    if (!resetArmed() || !resetRecover()) {
      saveFailures = 3;
      Serial.println("save: factory reset incomplete; recovery required");
      return false;
    }
    saveGeneration = 0;
    playerGeneration = 0;
    saveFailures = 0;
    pendingSave = false;
    return true;
  }
  void dbgRunawayReady() { fullness = joy = energy = hygiene = 0; neglectTicks = RUNAWAY_TICKS; }  // test
  // test: force what the egg holds and hatch it now (serial command EGG).
  // The legendary/shiny IV guarantees only fire inside hatch(), so without
  // this there is no way to exercise them from outside the class.
  void dbgHatchAs(int16_t dex, bool wantShiny) {
    if (dex < 1 || dex > DEX_COUNT) return;
    eggTarget = dex;
    eggShiny = wantShiny;
    starterPick = false;
    speciesId = -1;
    eggTaps = 0;
    hatch();
  }
  // Capped at 100, the series' own ceiling. The cap is not cosmetic: ageMinutes
  // is never clamped, so without it 1 + ageMinutes/60 overflows this uint8_t
  // past ~10.6 days -- and the RTC catches up to 2 weeks offline, which lands on
  // level 337 and wraps to 81. Reached at 4d 3h; farewell is merely *offered* at
  // 3 days (level 73), so declining it to raise a stronger battler is a real
  // choice rather than an accident.
  uint8_t level() const {
    uint32_t l = 1 + ageMinutes / MINUTES_PER_LEVEL;
    return l > MAX_LEVEL ? MAX_LEVEL : (uint8_t)l;
  }
  bool isRegistered(int16_t dex) const {
    return dex >= 1 && dex <= DEX_COUNT && (dexReg[(dex - 1) >> 3] & (1 << ((dex - 1) & 7)));
  }
  static bool bitOf(const uint8_t *m, int16_t dex) {
    return dex >= 1 && dex <= DEX_COUNT && (m[(dex - 1) >> 3] & (1 << ((dex - 1) & 7)));
  }
  static void setBit(uint8_t *m, int16_t dex) {
    if (dex >= 1 && dex <= DEX_COUNT) m[(dex - 1) >> 3] |= (1 << ((dex - 1) & 7));
  }
  bool isHatchedRegistered(int16_t dex) const { return bitOf(dexHatched, dex); }
  bool isCaughtRegistered(int16_t dex) const { return bitOf(dexCaught, dex); }
  // which: DEXV_COMPLETE / DEXV_HATCHED / DEXV_CAUGHT; shiny: only shinies.
  bool inDex(uint8_t which, bool wantShiny, int16_t dex) const {
    switch (which) {
      case DEXV_HATCHED: return bitOf(wantShiny ? dexHatchedShiny : dexHatched, dex);
      case DEXV_CAUGHT:  return bitOf(wantShiny ? dexShinyCaught : dexCaught, dex);
      default:
        return wantShiny
                 ? (bitOf(dexShinyReg, dex) || bitOf(dexShinyCaught, dex) || bitOf(dexHatchedShiny, dex))
                 : (bitOf(dexReg, dex) || bitOf(dexCaught, dex) || bitOf(dexHatched, dex));
    }
  }
  uint16_t dexCountIn(uint8_t which, bool wantShiny, uint16_t lo, uint16_t hi) const {
    uint16_t n = 0;
    for (uint16_t d = lo; d <= hi && d <= DEX_COUNT; d++) if (inDex(which, wantShiny, d)) n++;
    return n;
  }
  // A wild capture: CAUGHT (and its shiny twin) at once, raised or not.
  // Caller saves after durable party/box storage succeeds.
  void noteCaught(int16_t dex, bool wantShiny) {
    setBit(dexCaught, dex);
    if (wantShiny) setBit(dexShinyCaught, dex);
  }
  bool isShinyRegistered(int16_t dex) const {
    return dex >= 1 && dex <= DEX_COUNT && (dexShinyReg[(dex - 1) >> 3] & (1 << ((dex - 1) & 7)));
  }
  uint16_t registeredCount() const;
  bool lineHasUnregistered(int16_t base) const;
  uint8_t eggRarity() const;       // rareza del huevo actual (sin revelar especie)
  int16_t pickEggSpecies();        // publica para poder simular tiradas (EGGS)
  // What the waiting egg would hatch into. Hidden from the PLAYER, not from the
  // code: the serial console already simulates rolls, and the region tests have
  // to see which creature a switch landed on.
  int16_t eggPeek() const { return eggTarget; }
  int16_t rollInRegion(uint8_t r, uint8_t tier);
  // Which of EEVEE's branches this player can actually be handed right now.
  // THE single answer: evolve() picks from it and lineHasUnregistered() asks it
  // whether the line is finished, and those two having their own opinions is how
  // the branch stayed at 134-136 while five more Eeveelutions sat in the dex.
  //
  // Filtered by the sprite pack AND by whether the species has art at all --
  // evolving into something that can only draw as a dex number is the same fault
  // just removed from the gym rosters, and here it would be permanent. `out`
  // must hold EEVEE_EVO_COUNT; returns how many were written.
  uint8_t eeveeOptions(int16_t *out) const;
  uint8_t evoOptions(int16_t species, int16_t *out) const;
  uint8_t lowestStat() const { return min(min(fullness, joy), min(energy, hygiene)); }
  PetMood mood() const;
  // progreso de la ceremonia de despedida/escapada, 0..1 (para animarla)
  float ceremonyT() const {
    if (ceremony == CER_NONE) return 0.0f;
    uint32_t n = millis();
    uint32_t left = ceremonyUntil > n ? ceremonyUntil - n : 0;
    return 1.0f - (float)left / (float)CEREMONY_MS;
  }

  // racha / vinculo / medallas / nombre
  void rename(const char *name);
  bool hasMedal(uint16_t m) const { return medals & m; }
  bool showMedal() const { return millis() < medalUntil; }
  bool showMilestone() const { return millis() < milestoneUntil; }
  int careBonus() const;  // mejora del huevo por racha + vinculo
  // Has today's care already been registered? THE single answer, so the UI does
  // not keep its own idea of when a day turns over: registerCare() decides that,
  // off the same clock, and a checklist disagreeing with the streak it is meant
  // to describe would be worse than not showing one.
  bool caredToday() const { return lastCareDay != 0 && lastCareDay == today(); }

  // guardado periodico diferido: tick() marca pendiente y el loop lo vuelca
  // cuando la pantalla esta atenuada/apagada (la escritura a flash congela
  // ~1s ambos cores: asi no se ve ni corta el tactil)
  // The handover has been resolved: the creature took a party or box slot, or
  // the player let it go. Persisted straight away, because it now lives in the
  // pet checkpoint -- clearing it only in RAM would re-offer the same creature
  // on the next boot, which is the mirror of the bug that made it durable.
  void clearEnded() {
    if (endedKind == CER_NONE) return;
    endedKind = CER_NONE;
    endedMon = PartyMon();
    saveNow();
  }
  // A creature is waiting for a slot. Used in place of reaching for endedKind so
  // there is one answer, and so the durable copy cannot be set without being
  // written -- see CLAUDE.md § "A rule enforced in one path but not its twin".
  void setEnded(const PartyMon &m, uint8_t kind) {
    endedMon = m;
    endedKind = kind;
    saveNow();
  }
  bool savePending() const { return pendingSave; }
  // Which generation the creature's checkpoint is on. Exposed READ-ONLY, and for
  // one purpose: the focus swap's journal (Party::focusBegin) records this before
  // it starts, so recovery at boot can tell "the pet half never landed" from "it
  // landed and the game carried on for an hour" WITHOUT comparing creature
  // records -- a PartyMon has no identity, so two legitimately identical
  // creatures are indistinguishable from one duplicated by a torn write. The
  // counter is the identity the records lack.
  uint32_t petGeneration() const { return saveGeneration; }
  // Is persistence actually WORKING? False means the creature on the panel is
  // not being written anywhere -- NVS would not open, or it is refusing writes
  // because it is full or failing. The firmware used to be unable to tell: the
  // only symptom was a line on a serial port no player has attached, so hours
  // of play could be lost with nothing on screen to suggest it. The sketch
  // draws a warning when this goes false, because a player who KNOWS saving is
  // broken can EXPORT, and one who does not cannot.
  //
  // Three consecutive failures rather than one: a single short write can be a
  // transient, three in a row is not coming back on its own.
  bool saveHealthy() const { return opened && saveFailures < 3; }
  void flushSave();
  // Writes NOW, whatever pendingSave says. flushSave() is `if (pendingSave)
  // save()`, so a console command that changed something the game had not
  // already marked dirty wrote nothing at all and quietly depended on the next
  // autosave to notice. Defined out of line: save() is private and declared
  // further down.
  void saveNow();

  // Jukebox unlocks (bitmask over TUNE_*) and daily listening allowance.
  uint16_t tunes = 0;
  bool tuneUnlocked(uint8_t t) const { return t < TUNE_COUNT && ((tunes >> t) & 1); }
  bool tuneEarned(uint8_t t) const;
  uint16_t checkTunes(bool announce = true);
  uint8_t tuneToastId = 0;
  uint32_t tuneToastUntil = 0;
  bool tuneToast() const { return millis() < tuneToastUntil; }
  bool musicOn = false;
  uint8_t listenMin = 0;
  uint32_t listenDay = 0;
  uint8_t listenToday() const { return listenDay == today() ? listenMin : 0; }

  // Step counter (player-wide, persisted inside plyA/plyB checkpoint).
  uint32_t stepCount = 0;
  uint32_t stepDay = 0;
  uint8_t stepClaim = 0;
  uint32_t stepToastUntil = 0;
  uint16_t stepToastSteps = 0;
  ItemKey stepToastItem = ITEM_NONE;
  bool stepToast() const { return millis() < stepToastUntil; }
  uint32_t stepsToday() const { return stepDay == today() ? stepCount : 0; }
  void addSteps(uint32_t n);
  using StepDropFn = ItemKey (*)(const ItemKey *exclude, uint8_t excludeCount);
  uint8_t claimSteps(StepDropFn dropFn = nullptr);
  void setStepsToday(uint32_t n);

private:
  void applyEvolution(int16_t next);
  Preferences prefs;
  // Scratch pets used for opponents share the player's NVS namespace. Only a
  // Pet explicitly opened with begin() owns that persistent state.
  bool opened = false;
  // Consecutive failed checkpoint writes. Reset by the first success, so it
  // measures "is saving broken NOW" rather than counting a lifetime.
  uint8_t saveFailures = 0;
  // ONE COUNTER PER RECORD, not one shared between them. If the creature's
  // checkpoint succeeded and the player's did not, a shared counter would
  // advance anyway -- and the next player write, one higher again, would land
  // back on the slot holding the only complete player copy and overwrite the
  // very fallback the pair exists to provide. Each record's next generation has
  // to be its OWN last plus one for the parity invariant in ckptSlot() to hold.
  uint32_t saveGeneration = 0;
  uint32_t playerGeneration = 0;
  // Legacy keys are migration-only; save() writes the checkpoints.
  uint32_t lastTick = 0;
  // Real minutes ticked since boot. Drives the every-2/3-minute needs, which used
  // to read ageMinutes and would misfire once age moves faster than 1 min/min.
  uint32_t liveMinutes = 0;
  uint32_t eatUntil = 0;
  uint32_t heartUntil = 0;
  uint32_t evolveUntil = 0;
  int16_t eggTarget = 1;       // dex oculto que saldra del huevo
  bool eggShiny = false;       // sorpresa sorteada al crear el huevo
  uint8_t eggTaps = 0;
  uint8_t mistakeCooldown = 0;
  uint8_t ticksSinceSave = 0;
  bool pendingSave = false;     // guardado periodico pendiente de volcar
  uint8_t evoDeclinedLv = 0;    // "mantener forma": no ofrecer evolucion hasta subir de nivel
  uint32_t farDeclinedAge = 0;  // "quedaros juntos": no ofrecer despedida hasta esta edad
  bool starterPick = false;     // primera partida: esperando que el jugador elija inicial
  uint8_t evoPen = 0;           // levels added to this creature's evolution gate
  bool retirePending = false;   // an early retire is under way; newEgg() spends it
  uint8_t neglectTicks = 0;
  uint16_t goodTicks = 0;  // racha bien cuidado: forja la DEF
  uint8_t calmTicks = 0;   // minutes toward the next passive bond point (per creature)
  // Passive points given today, and the day they belong to. Player-wide: a
  // swap does not refill the day's BOND_CALM_DAILY. Saved in the player record.
  uint8_t calmToday = 0;
  uint32_t calmDay = 0;
  void calmBondTick();
  uint32_t ceremonyUntil = 0;
  // Player-wide action allowance and its day, stored together in the pet checkpoint.
  uint8_t bondToday = 0;
  uint32_t bondDay = 0;
  uint32_t medalUntil = 0;     // celebracion de medalla en pantalla
  uint32_t milestoneUntil = 0; // celebracion de hito de racha

  uint32_t today() const { return lastSeenEpoch ? lastSeenEpoch / 86400 : 0; }
  void registerCare();   // primer cuidado del dia: racha + vinculo
  void listenTick();     // one awake minute with a song on
  uint16_t stepsUnsaved = 0;
  void addBond(uint8_t amt);
  void affection(uint8_t joyGain, uint32_t heartMs, uint8_t bondGain);
  uint8_t rollIV(int bonus) const;  // una tirada 8-31 empujada por el cuidado
  void rollIVs();                   // los 4, con las garantias de legendario/shiny
  uint8_t ivFromGene(uint8_t gene) const;  // migracion de guardados con genes
  void defTick(bool resting);       // la calma forja la defensa (ver pet.cpp)
  void snapshotForParty();          // copy into endedMon before newEgg() wipes it
  void checkMedals();
  void tick();
  void applyAutoSleep();
  void hatch();
  void registerSpecies(int16_t dex);
  bool saveCoreSnapshot();
  bool loadCoreSnapshot();
  bool savePlayerSnapshot();
  bool loadPlayerSnapshot();
  void save();
  void load();
  static uint8_t clamp100(int v) { return v < 0 ? 0 : (v > 100 ? 100 : v); }
};
