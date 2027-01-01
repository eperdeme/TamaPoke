// THE VIEW LAYER: the Pokedex filter, and the box's on-screen order.
//
// Both share one shape and one risk. Neither touches the save -- they change what
// is DRAWN, not what is stored -- so the thing that can go wrong is not data loss
// but a MISMATCH: the grid drawn from one calculation and the tap resolved from
// another, which puts the finger on a different creature than the eye. That
// shipped in this project before, which is why gymRowRect() and partySlotAt()
// exist as single answers, and it is what these assertions are pinning.
//
// The box sort has a second, sharper failure available to it: if boxSlotFor() is
// not a BIJECTION, two visual cells resolve to the same real slot and a swap
// overwrites a creature. That is asserted for every mode.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "dex.h"
#include "i18n.h"
#include "audio.h"
#include <cstdio>
#include <cmath>
#include <cstring>
#include <set>
#include <vector>

uint32_t g_seed=17; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false;
void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;}
String FakeSerial::readStringUntil(char){return String("");}
void setup(); void render();
extern Pet pet;
extern Party party;

// the view state and the firmware's own answers about it
extern uint8_t galleryRegion, galleryPage, galleryFilter, boxSort, boxSwapFrom;
extern int16_t galleryDetail;
bool galleryPass(int16_t dex);
uint16_t galleryCount();
int16_t galleryAt(uint16_t visual);
uint8_t galleryPages();
void galleryClampPage();
uint16_t boxSlotFor(uint16_t visual);
uint8_t boxPages();
const char *personalityName();
int uiGoalCount();
bool uiGoalMet(int i);
int uiGoalsMet();
// the type quiz, driven as the panel drives it
extern bool memoOpen, memoOver, quizFlashing;
extern uint8_t memoBest, quizDef, quizOpt[], quizAns, quizLives;
void startMemoGame();
void memoTap(int16_t x, int16_t y);
void leaveMemo();
void quizNextQuestion();
void quizOptRect(int i, int *x, int *y, int *w, int *h);
void renderMemo();
int uiQuizOpts();
struct PetBeh { uint8_t mode; uint8_t act; uint32_t t0; uint64_t until; float x, targetX; };
extern PetBeh beh; extern bool galleryOpen;
bool mainPetHold(int16_t x, int16_t y); void drawPetPMD();
// The emulator's clock, nudged deterministically so the sequence can be walked
// forward without the test sleeping for seconds. See clock.cpp.
void emuAdvanceMs(uint32_t ms);
void emuSetClockPaused(bool paused);
// The cry hook, counted by the emulator's audio stub rather than sounded. See
// host_impl.cpp: the emulator structurally cannot judge audio, but it can prove
// the game asked for the right cry at the right moment.
extern int g_emuCryCount;
extern int16_t g_emuCryDex;
void ensureMon();
void galleryTap(int16_t x, int16_t y);
// The COUNTS come from the firmware, not from a copy kept here: a filter or an
// order added to the sketch and not to this list would otherwise go untested in
// silence. The names below are asserted against them below, which is the cheap
// half of the same guarantee -- the sketch's enums are file-scope in the .ino and
// cannot be included.
uint8_t galleryFilterCount();
uint8_t boxSortCount();
bool galleryMember(int16_t dex);
enum : uint8_t { GFILT_ALL = 0, GFILT_HATCHED, GFILT_CAUGHT, GFILT_SHINY };
enum : uint8_t { BSORT_SLOT = 0, BSORT_DEX, BSORT_LEVEL };

static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w); if(!ok)bad++;}

// What the GRID would draw across every page, resolved exactly as renderGallery()
// and galleryTap() resolve it. If these two ever stop agreeing, this is the test
// that says so.
static std::set<int16_t> drawnAcrossPages() {
  std::set<int16_t> seen;
  const uint8_t pages = galleryPages();
  for (uint8_t pg = 0; pg < pages; pg++)
    for (int cell = 0; cell < 16; cell++) {
      const int16_t d = galleryAt((uint16_t)pg * 16 + cell);
      if (d) seen.insert(d);
    }
  return seen;
}

static std::set<int16_t> passingInRegion() {
  std::set<int16_t> want;
  const RegionInfo &rg = REGIONS[galleryRegion % (REGION_COUNT - 1)];
  for (int16_t d = rg.lo; d <= (int16_t)rg.hi && d <= DEX_COUNT; d++)
    if (galleryPass(d)) want.insert(d);
  return want;
}

int main(){
  setup();
  for (int i=0;i<4;i++) render();
  // The names above are this file's, the counts are the firmware's. If they ever
  // disagree, every loop below is silently skipping a mode.
  ck(galleryFilterCount() == GFILT_SHINY + 1,
     "this test knows about every Pokedex filter the firmware has");
  ck(boxSortCount() == BSORT_LEVEL + 1,
     "and about every box order");
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(6,false);
  while (pet.hasLearnOffer()) pet.declineLearn();

  // ---------------------------------------------------------------- the filter
  galleryRegion = 0;            // Kanto: 1..151
  galleryPage = 0;

  // A known dex state. CHARIZARD is live and therefore registered; MEW is
  // registered and shiny; LAPRAS is in the BOX and was NEVER registered, which is
  // the case that makes RAISED and CAUGHT different questions rather than two
  // names for one bit -- registerSpecies() only ever fires for the live creature,
  // so a wild capture sitting in the box is absent from the dex.
  pet.dexReg[(151-1)>>3] |= 1 << ((151-1)&7);        // MEW raised
  pet.dexShinyReg[(151-1)>>3] |= 1 << ((151-1)&7);   // ...and shiny
  {
    PartyMon lap; lap.dex=131; lap.level=40;
    party.box[0] = lap;
    party.boxSave();
  }
  ck(!pet.isRegistered(131), "a box-only creature is genuinely NOT in the dex");

  // CHARIZARD hatched (egg); MEW hand-registered and shiny (origin unknown);
  // LAPRAS caught and sitting in the box, never raised.
  pet.noteCaught(131, false);
  galleryFilter = GFILT_ALL;
  ck(galleryCount() == 151, "ALL shows the whole region");
  ck(galleryPages() == 10, "across ten pages of sixteen");
  ck(galleryAt(0) == 1 && galleryAt(150) == 151,
     "and the grid runs from the first species to the last");
  ck(galleryAt(151) == 0, "with nothing past the end");
  ck(galleryMember(6) && galleryMember(151) && galleryMember(131),
     "ALL holds the hatched, the hand-registered and the caught one");

  galleryFilter = GFILT_HATCHED;
  ck(galleryCount() == 151 && galleryPages() == 10, "HATCHED shows the full region classic-style");
  ck(galleryMember(6) && !galleryMember(151) && !galleryMember(131),
     "HATCHED colours only the egg's CHARIZARD");

  galleryFilter = GFILT_CAUGHT;
  ck(galleryCount() == 151 && galleryPages() == 10, "CAUGHT shows the full region classic-style");
  ck(galleryMember(131) && !galleryMember(6) && !galleryMember(151),
     "CAUGHT colours only the box LAPRAS");

  galleryFilter = GFILT_SHINY;
  ck(galleryCount() == 1 && galleryAt(0) == 151, "SHINY stays compact and shows only shiny records");
  ck(galleryPages() == 1, "on a single page");
  ck(galleryMember(151) && !galleryMember(6) && !galleryMember(131),
     "and includes only the shiny MEW");

  // THE MISMATCH CHECK. Every filter, and for each one the set the grid would
  // draw must be exactly the set the filter admits -- no cell drawn that the tap
  // path cannot resolve, and nothing admitted that never gets drawn.
  for (uint8_t f = 0; f < galleryFilterCount(); f++) {
    galleryFilter = f;
    galleryPage = 0;
    const std::set<int16_t> drawn = drawnAcrossPages(), want = passingInRegion();
    char m[120];
    snprintf(m, sizeof(m),
             "filter %u: the grid draws exactly what the filter admits (%u of %u)",
             f, (unsigned)drawn.size(), (unsigned)want.size());
    ck(drawn == want, m);
    ck(drawn.size() == galleryCount(), "and the count agrees with the grid");
  }

  // THE FOUR VIEW BUTTONS under the title: ALL / HATCHED / CAUGHT / SHINY.
  // Sized to their labels, so check ALL SEVEN languages fit inside the round panel.
  {
    void galleryViewRect(uint8_t i, int *x, int *w);
    bool fits = true;
    for (int l = 0; l < LANG_COUNT; l++) {
      setLang((Lang)l);
      int x0, w0, x3, w3; galleryViewRect(0, &x0, &w0); galleryViewRect(3, &x3, &w3);
      const int half = (int)sqrtf(231.f * 231.f - (233.f - 61.f) * (233.f - 61.f));
      if (x0 < 233 - half || x3 + w3 > 233 + half) {
        fits = false;
        printf("      lang %d: %d..%d (allowed %d..%d)\n", l, x0, x3 + w3, 233 - half, 233 + half);
      }
    }
    setLang(LANG_EN);
    ck(fits, "the four view buttons fit the round panel in all seven languages");
  }
  {
    extern bool galleryOpen, galleryPick, galleryDirty;
    void onTap(int16_t x, int16_t y);
    int8_t galleryViewAt(int16_t x, int16_t y);
    galleryOpen = true; galleryPick = false; galleryDetail = 0; galleryDirty = true;
    galleryFilter = GFILT_ALL;
    render();
    const char *nm[4] = { "ALL", "HATCHED", "CAUGHT", "SHINY" };
    for (int b = 3; b >= 0; b--) {
      int cx = -1;
      for (int x = 0; x < 466 && cx < 0; x++) if (galleryViewAt(x, 71) == b) cx = x + 28;
      onTap(cx, 71);
      render();
      char m[80]; snprintf(m, sizeof(m), "the %s button picks its view", nm[b]);
      ck(cx > 0 && galleryFilter == b && galleryOpen, m);
    }
    onTap(233, 40);
    ck(galleryViewAt(233, 40) < 0 && galleryOpen,
       "the title above them is not a button and no longer exits on a mis-tap (#24)");
    galleryOpen = false;
    galleryFilter = GFILT_ALL;
  }

  // An EMPTY result still has a page, or the screen draws nothing at all and
  // reads as a crash rather than as an empty filter.
  {
    galleryFilter = GFILT_SHINY;
    memset(pet.dexShinyReg, 0, sizeof(pet.dexShinyReg));
    ck(galleryCount() == 0, "a filter can legitimately match nothing");
    ck(galleryPages() == 1, "and still has one page to say so on");
    ck(galleryAt(0) == 0, "with no cell to tap");
  }

  // Cycling a filter must not leave the page past the end of a shorter result.
  {
    galleryFilter = GFILT_ALL;
    galleryPage = 9;                     // the last page of 151
    galleryFilter = GFILT_SHINY;         // now one page
    galleryClampPage();
    ck(galleryPage == 0, "narrowing the filter pulls the page back into range");
  }

  // Every region, so a filter cannot be valid in Kanto and broken in Paldea.
  {
    galleryFilter = GFILT_ALL;
    int wrong = 0;
    for (uint8_t r = 0; r < REGION_COUNT - 1; r++) {
      galleryRegion = r;
      galleryPage = 0;
      const RegionInfo &rg = REGIONS[r];
      const uint16_t span = (uint16_t)(rg.hi - rg.lo + 1);
      if (galleryCount() != span) wrong++;
      if (galleryAt(0) != (int16_t)rg.lo) wrong++;
      if (galleryAt(span - 1) != (int16_t)rg.hi) wrong++;
    }
    ck(wrong == 0, "every region's grid spans exactly that region");
    galleryRegion = 0;
  }

  // ------------------------------------------------------------- the box order
  // A box with holes in it and deliberately unsorted contents.
  for (int i = 0; i < BOX_SLOTS; i++) party.box[i] = PartyMon();
  struct { int slot, dex, lvl; } seed[] = {
    { 0, 149, 55 }, { 1,   6, 90 }, { 3,  25, 12 },
    { 4, 131, 40 }, { 9,   9, 90 }, { BOX_SLOTS - 1, 3, 71 },
  };
  for (auto &s : seed) {
    PartyMon m; m.dex = s.dex; m.level = s.lvl;
    m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 20;
    party.box[s.slot] = m;
  }
  party.boxSave();

  // A copy, to prove the sort never touches the data.
  std::vector<PartyMon> before(party.box.begin(), party.box.end());

  for (uint8_t mode = 0; mode < boxSortCount(); mode++) {
    boxSort = mode;
    // BIJECTION: every visual position maps to a distinct real slot, and every
    // real slot is reachable. Anything less means two cells share a creature.
    std::set<int> hit;
    bool inRange = true;
    for (uint16_t v = 0; v < BOX_SLOTS; v++) {
      const uint16_t s = boxSlotFor(v);
      if (s >= BOX_SLOTS) inRange = false;
      hit.insert(s);
    }
    char m[110];
    snprintf(m, sizeof(m), "order %u: every visual cell maps to its own real slot",
             mode);
    ck(inRange && hit.size() == BOX_SLOTS, m);

    // and the creatures on screen are the creatures in the box, once each
    std::set<int> shown;
    int nonEmpty = 0;
    for (uint16_t v = 0; v < BOX_SLOTS; v++) {
      const PartyMon &mm = party.box[boxSlotFor(v)];
      if (!mm.empty()) { nonEmpty++; shown.insert(boxSlotFor(v)); }
    }
    snprintf(m, sizeof(m), "order %u: shows all six creatures and invents none",
             mode);
    ck(nonEmpty == 6 && shown.size() == 6, m);

    // EMPTY SLOTS LAST, so the grid reads full-first rather than gap-toothed.
    bool sawEmpty = false, gapAfter = false;
    for (uint16_t v = 0; v < BOX_SLOTS; v++) {
      if (party.box[boxSlotFor(v)].empty()) sawEmpty = true;
      else if (sawEmpty) gapAfter = true;
    }
    snprintf(m, sizeof(m), "order %u: the empty slots are all at the end", mode);
    ck(!gapAfter, m);

    snprintf(m, sizeof(m), "order %u: sorting the VIEW left the box untouched", mode);
    ck(memcmp(before.data(), party.box.data(), before.size() * sizeof(PartyMon)) == 0, m);
  }

  boxSort = BSORT_SLOT;
  {
    const uint16_t wantOcc[6] = { 0, 1, 3, 4, 9, BOX_SLOTS - 1 };
    bool ok = true;
    for (uint16_t v = 0; v < 6; v++) if (boxSlotFor(v) != wantOcc[v]) ok = false;
    uint16_t prevEmpty = 0;
    for (uint16_t v = 6; v < BOX_SLOTS; v++) {
      uint16_t s = boxSlotFor(v);
      if (!party.box[s].empty()) ok = false;
      if (v > 6 && s <= prevEmpty) ok = false;
      prevEmpty = s;
    }
    ck(ok, "SLOT order compacts occupied slots in relative order, empties at tail");
  }

  boxSort = BSORT_DEX;
  {
    // 3, 6, 9, 25, 131, 149 -- ascending, then the holes
    const int want[6] = { 3, 6, 9, 25, 131, 149 };
    bool ok = true;
    for (int i = 0; i < 6; i++)
      if (party.box[boxSlotFor((uint16_t)i)].dex != want[i]) ok = false;
    ck(ok, "by NUMBER runs up the dex");
    ck(boxSlotFor(0) == BOX_SLOTS - 1,
       "a creature beyond byte-sized indices sorts into the first cell");
    PartyMon replacement = party.box[BOX_SLOTS - 1];
    replacement.dex = 151;
    party.box[BOX_SLOTS - 1] = replacement;
    party.boxSave();
    ck(party.box[boxSlotFor(0)].dex == 6,
       "a committed mutation refreshes the cached order without changing mode");
    replacement.dex = 3;
    party.box[BOX_SLOTS - 1] = replacement;
    party.boxSave();
  }

  boxSort = BSORT_LEVEL;
  {
    // 90, 90, 71, 55, 40, 12 -- strongest first, and the two 90s keep slot order
    const int wantLvl[6] = { 90, 90, 71, 55, 40, 12 };
    bool ok = true;
    for (int i = 0; i < 6; i++)
      if (party.box[boxSlotFor((uint16_t)i)].level != wantLvl[i]) ok = false;
    ck(ok, "by LEVEL puts the strongest first");
    ck(party.box[boxSlotFor(0)].dex == 6 && party.box[boxSlotFor(1)].dex == 9,
       "and equal levels stay in slot order, so the order is stable");
  }

  // A box that is entirely empty must not confuse the permutation.
  {
    for (int i = 0; i < BOX_SLOTS; i++) party.box[i] = PartyMon();
    party.boxSave();
    int wrong = 0;
    for (uint8_t mode = 0; mode < boxSortCount(); mode++) {
      boxSort = mode;
      std::set<int> hit;
      for (uint16_t v = 0; v < BOX_SLOTS; v++) hit.insert(boxSlotFor(v));
      if (hit.size() != BOX_SLOTS) wrong++;
    }
    ck(wrong == 0, "an empty box is still a clean permutation in every order");
    boxSort = BSORT_SLOT;
  }

  // boxPages() truncates empty trailing pages while preserving a deposit slot.
  {
    boxSwapFrom = 0;
    party.releaseAt(0);
    for (int i = 0; i < BOX_SLOTS; i++) party.box[i] = PartyMon();
    party.boxSave();
    ck(boxPages() == 1, "an empty box has 1 page");

    const uint16_t scattered[6] = { 0, 1, 3, 4, 9, BOX_SLOTS - 1 };
    for (uint16_t s : scattered) {
      PartyMon m; m.dex = 25; m.level = 10; m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 20;
      party.box[s] = m;
    }
    party.boxSave();
    ck(boxPages() == 1, "6 scattered creatures browse on 1 page with no blank tail");

    PartyMon pm; pm.dex = 4; pm.level = 15; pm.ivAtk = pm.ivDef = pm.ivSpe = pm.ivHp = 20;
    party.replaceAt(0, pm);
    boxSwapFrom = 1;
    ck(boxPages() == 2 && party.box[boxSlotFor(6)].empty(),
       "arming TO BOX with 6 stored creatures exposes a trailing deposit page");
    boxSwapFrom = 0;
    party.releaseAt(0);

    party.box[2] = pm;
    party.boxSave();
    ck(boxPages() == 2, "7 stored creatures expand browsing to 2 pages");

    for (int i = 0; i < BOX_SLOTS; i++) party.box[i] = pm;
    party.boxSave();
    boxSwapFrom = 1;
    party.replaceAt(0, pm);
    ck(boxPages() == BOX_SLOTS / 6, "a full box caps at BOX_SLOTS / 6 pages");
    boxSwapFrom = 0;
    party.releaseAt(0);

    for (int i = 0; i < BOX_SLOTS; i++) party.box[i] = PartyMon();
    party.boxSave();
  }

  // -------------------------------------------------------- derived personality
  //
  // The point of deriving it is that it costs the save nothing AND is stable. So
  // the assertions are: it survives a reload, it survives EVOLVING, it actually
  // reads the stats it claims to, and every trait is reachable.
  {
    pet.dbgHatchAs(4, false);            // CHARMANDER, so there is room to evolve
    while (pet.hasLearnOffer()) pet.declineLearn();

    pet.ivAtk = 31; pet.ivDef = 10; pet.ivSpe = 12; pet.ivHp = 11;
    ck(pet.personality() == PERS_BOLD, "the strongest attacker reads as BOLD");
    pet.ivAtk = 9; pet.ivDef = 30; pet.ivSpe = 12; pet.ivHp = 11;
    ck(pet.personality() == PERS_STURDY, "the best defence reads as STURDY");
    pet.ivAtk = 9; pet.ivDef = 10; pet.ivSpe = 29; pet.ivHp = 11;
    ck(pet.personality() == PERS_BRISK, "the fastest reads as BRISK");
    pet.ivAtk = 9; pet.ivDef = 10; pet.ivSpe = 12; pet.ivHp = 31;
    ck(pet.personality() == PERS_HARDY, "the toughest reads as HARDY");
    // No standout stat: described by overall quality instead, which is the only
    // honest reading of a flat spread.
    pet.ivAtk = pet.ivDef = pet.ivSpe = pet.ivHp = 28;
    ck(pet.personality() == PERS_EAGER, "a flat, strong spread reads as EAGER");
    pet.ivAtk = pet.ivDef = pet.ivSpe = pet.ivHp = 9;
    ck(pet.personality() == PERS_CALM, "and a flat, modest one as CALM");

    // STABILITY, which is what makes it usable as flavour at all.
    pet.ivAtk = 31; pet.ivDef = 10; pet.ivSpe = 12; pet.ivHp = 11;
    const uint8_t was = pet.personality();
    pet.saveNow();
    { Pet r; r.begin(); ck(r.personality() == was, "it survives a reload"); }
    const int16_t before = pet.speciesId;
    pet.ageMinutes = 30UL * MINUTES_PER_LEVEL;
    if (pet.canEvolveNow()) pet.evolve();
    ck(pet.speciesId != before ? pet.personality() == was : true,
       "and EVOLVING, because it reads the IVs rather than the species");

    // Every trait must be reachable from a real IV roll, or one of the six is
    // decoration. IVs run 8..31, so the sweep covers the whole legal range.
    bool seen[Pet::PERSONALITY_COUNT] = { false };
    for (int a = 8; a <= 31; a += 3)
      for (int d = 8; d <= 31; d += 3)
        for (int s = 8; s <= 31; s += 3)
          for (int h = 8; h <= 31; h += 3) {
            pet.ivAtk = a; pet.ivDef = d; pet.ivSpe = s; pet.ivHp = h;
            const uint8_t p = pet.personality();
            if (p < Pet::PERSONALITY_COUNT) seen[p] = true;
          }
    int reachable = 0;
    for (uint8_t i = 0; i < Pet::PERSONALITY_COUNT; i++) if (seen[i]) reachable++;
    char m[90];
    snprintf(m, sizeof(m), "all %u traits are reachable from a real IV roll (%d)",
             (unsigned)Pet::PERSONALITY_COUNT, reachable);
    ck(reachable == (int)Pet::PERSONALITY_COUNT, m);

    // An egg has no IVs worth reading, and must not index off the end.
    { Pet e; e.begin(); if (!e.isEgg()) e.newEgg();
      ck(e.personality() < Pet::PERSONALITY_COUNT,
         "an egg still answers with a valid trait rather than reading past the list"); }
  }

  // ------------------------------------------------------- today's care goals
  //
  // NON-DESTRUCTIVE is the requirement, so that is the first thing asserted:
  // reading the checklist must not write anything, and it must not invent a
  // reward to claim. Everything else is that each line really tracks the state it
  // names.
  {
    pet.dbgHatchAs(1, false);
    while (pet.hasLearnOffer()) pet.declineLearn();
    ck(uiGoalCount() == 5, "there are five things to do in a day");

    // all failing
    pet.fullness = 10; pet.joy = 10; pet.energy = 10; pet.hygiene = 10; pet.poops = 3;
    pet.lastCareDay = 0;
    ck(uiGoalsMet() == 0, "a neglected creature meets none of them");

    // and each one, one at a time, so no line is standing in for another
    pet.fullness = 70;
    ck(uiGoalMet(1) && uiGoalsMet() == 1, "feeding it ticks exactly one line");
    pet.poops = 0; pet.hygiene = 70;
    ck(uiGoalMet(2) && uiGoalsMet() == 2, "cleaning up ticks the next");
    pet.joy = 70;
    ck(uiGoalMet(3) && uiGoalsMet() == 3, "and playing with it another");
    pet.energy = 70;
    ck(uiGoalMet(4) && uiGoalsMet() == 4, "and letting it rest another");

    // The care line reads the SAME clock the streak does, rather than the UI
    // keeping its own idea of when a day turns over.
    pet.dbgSetSeen(CLOCK_EPOCH_FLOOR + 500UL * 86400);
    ck(!uiGoalMet(0), "with no care registered today the first line is open");
    pet.caress();
    ck(pet.caredToday() && uiGoalMet(0), "caring for it closes that line");
    ck(uiGoalsMet() == 5, "and the day can genuinely be completed");

    // NOTHING IS WRITTEN BY LOOKING. A checklist that saved on read would put a
    // flash write behind every frame of the screen it lives on.
    {
      const size_t keysBefore = nvs().size();
      pet.flushSave();
      const uint32_t genBefore = pet.petGeneration();
      for (int i = 0; i < 20; i++) { uiGoalsMet(); uiGoalMet(i % 5); }
      ck(pet.petGeneration() == genBefore && nvs().size() == keysBefore,
         "reading the checklist writes nothing at all");
      ck(!pet.savePending(), "and marks nothing dirty");
    }

    // A NEW DAY REOPENS IT, with no stored flag to reset -- which is the whole
    // reason it is computed.
    pet.dbgSetSeen(CLOCK_EPOCH_FLOOR + 501UL * 86400);
    ck(!uiGoalMet(0), "tomorrow the care line is open again, with nothing to clear");
  }

  // ------------------------------------------------------------ the type quiz
  //
  // Driven through the real thing -- startMemoGame(), memoTap() and render() --
  // rather than through pet.playQuiz() alone: the questions, the clock, the
  // lives and the reward being applied exactly once all live in the caller.
  {
    // Every question is answerable: one super effective option, the others not,
    // across many questions so every defending type comes up.
    {
      int bad = 0, repeats = 0, impossible = 0;
      std::set<int> seen;
      for (int d = 0; d < TYPE_COUNT; d++) {
        int good = 0;
        for (int a = 0; a < TYPE_COUNT; a++)
          if (TYPE_FX[a][d] > 10) good++;
        if (good < 1 || TYPE_COUNT - good < 2) impossible++;
      }
      startMemoGame();
      uint8_t prev = quizDef;
      for (int q = 0; q < 2000; q++) {
        quizNextQuestion();
        seen.insert(quizDef);
        if (q && quizDef == prev) repeats++;
        prev = quizDef;
        int good = 0;
        for (int i = 0; i < uiQuizOpts(); i++)
          if (TYPE_FX[quizOpt[i]][quizDef] > 10) good++;
        if (good != 1 || TYPE_FX[quizOpt[quizAns]][quizDef] <= 10) bad++;
        if (quizOpt[0] == quizOpt[1] || quizOpt[0] == quizOpt[2] || quizOpt[1] == quizOpt[2]) bad++;
      }
      leaveMemo();
      ck(impossible == 0, "every defending type has a correct answer and two distractors");
      ck(seen.size() == TYPE_COUNT, "every one of the 18 types comes up as the question");
      ck(bad == 0, "each question has exactly one super effective answer, all three different");
      ck(repeats == 0, "and the same type is never asked twice in a row");
    }

    pet.dbgHatchAs(6, false);
    while (pet.hasLearnOffer()) pet.declineLearn();
    pet.joy = 40; pet.energy = 80; pet.fullness = 80;
    pet.memoHi = 9;
    pet.quizHi = 0;
    pet.saveNow();

    auto tapOpt = [](int i) {
      int x, y, w, h; quizOptRect(i, &x, &y, &w, &h);
      memoTap((int16_t)(x + w / 2), (int16_t)(y + h / 2));
    };
    auto settle = []() { while (quizFlashing && !memoOver) { emuAdvanceMs(50); render(); } };

    startMemoGame();
    ck(memoOpen && quizLives == 3 && memoBest == 0, "the quiz opens with three lives and no score");
    tapOpt(quizAns);
    const uint8_t afterOne = memoBest;
    tapOpt(quizAns);   // while the answer is still showing: ignored
    ck(afterOne == 1 && memoBest == 1, "a right answer scores, and a second tap while it shows does nothing");
    settle();
    for (int i = 0; i < 4; i++) { tapOpt(quizAns); settle(); }
    ck(memoBest == 5 && quizLives == 3 && !memoOver, "right answers keep scoring without costing lives");
    tapOpt((quizAns + 1) % uiQuizOpts()); settle();
    ck(quizLives == 2 && memoBest == 5 && !memoOver, "a wrong answer costs a life, not the score");
    tapOpt((quizAns + 1) % uiQuizOpts()); settle();
    const uint8_t joyWas = pet.joy;
    tapOpt((quizAns + 2) % uiQuizOpts()); settle();
    ck(memoOver && quizLives == 0, "the third mistake ends it");
    ck(pet.joy > joyWas, "which pays out in JOY");
    ck(pet.quizHi == 5 && pet.memoHi == 9, "and records the score without changing the old memory record");
    const uint8_t joyAfter = pet.joy;
    const uint16_t hiAfter = pet.quizHi;
    for (int i = 0; i < 10; i++) render();
    ck(pet.joy == joyAfter && pet.quizHi == hiAfter,
       "and holding the results screen does not pay twice");
    leaveMemo();
    ck(pet.joy == joyAfter, "nor does leaving it");
    ck(!memoOpen, "and the game is closed");

    // The clock: 20 seconds for the whole game, then it ends by itself and pays.
    {
      pet.joy = 40; pet.energy = 80; pet.fullness = 80;
      startMemoGame();
      tapOpt(quizAns); settle();
      const uint8_t j = pet.joy;
      for (int t = 0; t < 21000 / 100 && !memoOver; t++) { emuAdvanceMs(100); render(); }
      ck(memoOver && quizLives == 3, "the 20-second clock ends it with lives to spare");
      ck(pet.joy > j, "and still pays what was earned");
      ck(pet.quizHi == hiAfter, "a lower score leaves the record alone");
      leaveMemo();
    }

    // Both touch and render enforce the same deadline, including an answer flash.
    {
      emuSetClockPaused(true);
      startMemoGame();
      emuAdvanceMs(19999);
      tapOpt(quizAns);
      ck(memoBest == 1 && !memoOver, "an answer just before the deadline counts");
      emuAdvanceMs(1);
      render();
      ck(memoOver && memoBest == 1, "the deadline ends the game even during an answer flash");
      leaveMemo();

      startMemoGame();
      emuAdvanceMs(20000);
      tapOpt(quizAns);
      ck(memoOver && memoBest == 0, "a tap at the deadline cannot earn an extra answer");
      leaveMemo();
      emuSetClockPaused(false);
    }

    // The records are independent and player-wide.
    { Pet r; r.begin();
      ck(r.quizHi == hiAfter && r.memoHi == 9,
         "both the quiz and old memory records survive a reload"); }

    // It pays in joy and bond, and trains NO stat: all three trainable stats
    // already have a game, and a fourth grind is not what this is for.
    {
      pet.dbgHatchAs(1, false);
      while (pet.hasLearnOffer()) pet.declineLearn();
      pet.trAtk = 20; pet.trDef = 21; pet.trSpe = 22;
      pet.joy = 10; pet.bond = 10;
      const uint8_t a = pet.trAtk, d = pet.trDef, sp = pet.trSpe;
      pet.playQuiz(6);
      ck(pet.trAtk == a && pet.trDef == d && pet.trSpe == sp,
         "it trains no stat at all");
      ck(pet.joy > 10 && pet.bond > 10, "but it does raise joy and bond");
      ck(pet.caredToday() || pet.lastCareDay == 0,
         "and it counts as caring for the creature");
    }
    // An egg cannot play, and a ceremony must not be interrupted.
    {
      Pet e; e.begin(); e.newEgg();
      const uint16_t recWas = e.quizHi;
      ck(e.playQuiz(5) == 0, "an egg cannot play");
      ck(e.quizHi == recWas, "and cannot set a record either");
    }
  }

  // ------------------------------------------- the game ASKS for a cry, and when
  //
  // How a cry sounds cannot be judged here -- cry_test covers everything about it
  // that is not taste. Whether the game requests one, and at which moments, is
  // ordinary logic and belongs under test: the hook lives in ensureMon(), so a
  // refactor there could silence the whole feature without any test noticing.
  {
    // Boot must be SILENT. monFor starts at the -2 "nothing loaded" sentinel, and a
    // device that shouts when you switch it on is a bug, not a greeting.
    g_emuCryCount = 0;
    ensureMon();
    ck(g_emuCryCount == 0, "the first sprite load after boot does not cry");

    // A new creature on the panel speaks. One hook covers hatching, evolving and
    // swapping the focused creature, because all three arrive through here.
    pet.dbgHatchAs(4, false);
    while (pet.hasLearnOffer()) pet.declineLearn();
    g_emuCryCount = 0;
    ensureMon();
    ck(g_emuCryCount == 1 && g_emuCryDex == 4,
       "a newly hatched creature cries, with its own dex number");

    // ...and not again while it just stands there.
    g_emuCryCount = 0;
    for (int i = 0; i < 5; i++) ensureMon();
    ck(g_emuCryCount == 0, "but not once per frame after that");

    // An EGG has no voice.
    { Pet e; e.begin(); e.newEgg(); }
    pet.newEgg();
    g_emuCryCount = 0;
    ensureMon();
    ck(g_emuCryCount == 0, "an egg does not cry");

    // The Pokedex speaks -- but only for an entry actually filled in. Playing the
    // cry of a silhouette hands over the one thing the "???" is withholding.
    galleryRegion = 0;
    galleryFilter = GFILT_ALL;
    galleryPage = 0;
    galleryDetail = 0;
    pet.dexReg[(6 - 1) >> 3] |= 1 << ((6 - 1) & 7);       // CHARIZARD registered
    const int16_t unknown = 13;                            // and this one is not
    pet.dexReg[(unknown - 1) >> 3] &= (uint8_t)~(1 << ((unknown - 1) & 7));
    ck(pet.isRegistered(6) && !pet.isRegistered(unknown),
       "(one registered species and one silhouette to compare)");

    // Tap the cell each one occupies, resolved the way the grid draws it.
    auto tapDex = [&](int16_t want) {
      for (uint16_t v = 0; v < 16; v++) {
        if (galleryAt(v) != want) continue;
        galleryDetail = 0;
        galleryTap((int16_t)(73 + (v % 4) * 80 + 40),
                   (int16_t)(84 + (v / 4) * 80 + 40));
        return true;
      }
      return false;
    };
    g_emuCryCount = 0;
    ck(tapDex(6) && galleryDetail == 6, "opening a registered dex entry");
    ck(g_emuCryCount == 1 && g_emuCryDex == 6, "plays that species' cry");
    galleryDetail = 0;
    g_emuCryCount = 0;
    ck(tapDex(unknown) && galleryDetail == unknown, "opening an UNregistered one");
    ck(g_emuCryCount == 0, "stays silent, so the cry cannot leak the species");
    galleryDetail = 0;
  }

  // The board's millisecond counter wraps after about 50 days.
  {
    pet.dbgHatchAs(6, false);
    pet.sleeping = false;
    emuSetClockPaused(true);
    emuAdvanceMs(UINT32_MAX - 100U - millis());
    auto tapOpt = [](int i) {
      int x, y, w, h; quizOptRect(i, &x, &y, &w, &h);
      memoTap((int16_t)(x + w / 2), (int16_t)(y + h / 2));
    };
    startMemoGame();
    renderMemo();
    ck(!memoOver, "a quiz started before millis wraps does not end immediately");
    emuAdvanceMs(101);
    renderMemo();
    tapOpt(quizAns);
    ck(!memoOver && memoBest == 1, "an answer after millis wraps still counts");
    emuAdvanceMs(450);
    renderMemo();
    ck(!memoOver && !quizFlashing, "the answer flash also finishes across the wrap");
    emuAdvanceMs(20000 - 101 - 450);
    tapOpt(quizAns);
    ck(memoOver && memoBest == 1, "the same deadline is enforced across the wrap");
    leaveMemo();

    // Companion behavior deadlines (beh.until) must also survive millis() wrapping.
    galleryOpen = false;
    pet.dbgHatchAs(4, false);
    while (pet.hasLearnOffer()) pet.declineLearn();
    pet.fullness = pet.joy = pet.energy = pet.hygiene = 100;
    pet.poops = 0; pet.sleeping = false; pet.musicOn = false;
    ensureMon();
    emuAdvanceMs(UINT32_MAX - 200U - millis());
    (void)millis64();
    ck(mainPetHold(233, 250) && beh.mode == 2, "cuddle pose starts just before millis wraps");
    const uint32_t poseT0 = beh.t0;
    emuAdvanceMs(100);
    drawPetPMD();
    ck(beh.mode == 2 && beh.t0 == poseT0 && deadlinePending(beh.until),
       "cuddle pose set before wrap does not expire on the next pre-wrap frame");

    emuAdvanceMs(100);                 // cross that wrap cleanly first
    (void)millis64();
    emuAdvanceMs(UINT32_MAX - 25000U - millis());
    (void)millis64();
    beh.until = 0;
    drawPetPMD();                      // behNext() schedules a 2..15 s deadline before the wrap
    const uint64_t preSleepUntil = beh.until;
    pet.sleeping = true;
    emuAdvanceMs(30000);               // wrap while asleep; preSleepUntil is now in the past
    (void)millis64();
    pet.sleeping = false;
    drawPetPMD();
    ck(beh.until != preSleepUntil && deadlinePending(beh.until),
       "companion behavior scheduler resumes after wrapping while asleep");

    emuSetClockPaused(false);
  }

  // --- Settings: opens on Options (0), footer < BACK >, direct bar taps, and Set Time OK ---
  {
    extern bool clockOpen; extern uint8_t clockPage; extern uint8_t gBrightLevel;
    void openClock();
    void brightSetLevel(uint8_t level);
    int uiBrightMax(); int uiBrightDefault();
    void setRowRect(int i, int *x, int *y, int *w, int *h);
    void setNavRect(int which, int *x, int *y, int *w, int *h);
    void onTap(int16_t x, int16_t y);
    while (pet.hasLearnOffer()) pet.declineLearn();
    openClock();
    render();
    ck(clockOpen && clockPage == 0, "openClock() opens directly on Audio & Display (page 0)");

    int nx, ny, nw, nh;
    setNavRect(1, &nx, &ny, &nw, &nh);
    onTap(nx + nw / 2, ny + nh / 2);
    ck(clockOpen && clockPage == 1, "footer > advances to Set Time (page 1)");
    onTap(nx + nw / 2, ny + nh / 2);
    ck(clockOpen && clockPage == 2, "footer > advances to Game (page 2)");
    setNavRect(-1, &nx, &ny, &nw, &nh);
    onTap(nx + nw / 2, ny + nh / 2);
    onTap(nx + nw / 2, ny + nh / 2);
    ck(clockOpen && clockPage == 0, "footer < returns to Options (page 0)");

    // Direct bar tap on Volume (row 1) and Brightness (row 2)
    int rx, ry, rw, rh;
    setRowRect(1, &rx, &ry, &rw, &rh);
    const int volBarX0 = rx + 54 + 12, volBarW = rw - 54 * 2 - 24;
    onTap(volBarX0, ry + rh / 2);
    ck(audioVolume() == 0, "tapping left end of Volume bar sets 0");
    onTap(volBarX0 + volBarW, ry + rh / 2);
    ck(audioVolume() == 10, "tapping right end of Volume bar sets 10");
    onTap(volBarX0 + volBarW / 2, ry + rh / 2);
    ck(audioVolume() == 5, "tapping middle of Volume bar sets 5");

    setRowRect(2, &rx, &ry, &rw, &rh);
    const int brBarX0 = rx + 54 + 12, brBarW = rw - 54 * 2 - 24;
    onTap(brBarX0, ry + rh / 2);
    ck(gBrightLevel == 1, "tapping left end of Brightness bar clamps at 1 (never black)");
    onTap(brBarX0 + brBarW, ry + rh / 2);
    ck(gBrightLevel == uiBrightMax(), "tapping right end of Brightness bar sets max");

    // Step counter toggle lives on Settings Page 0 (row 4)
    stepCounterSet(true);
    int uiSettingsRowCenterY(int i);
    onTap(233, uiSettingsRowCenterY(4));
    ck(!gStepCounterEnabled, "Settings page 0 row 4 toggles step counter off");
    onTap(233, uiSettingsRowCenterY(4));
    ck(gStepCounterEnabled, "and tapping again toggles step counter back on");

    // Language + optional English Pokemon species names split row (row 3)
    {
      void setLangRowRects(int *lx, int *lw, int *px, int *pw, int *ry, int *rh);
      int uiSettingsLangCenterX();
      int uiSettingsPkmnCenterX();
      int uiSafeHalfWidth(int y);
      int lx, lw, px, pw, ry, rh;
      setLangRowRects(&lx, &lw, &px, &pw, &ry, &rh);
      const int hwTop = uiSafeHalfWidth(ry), hwBot = uiSafeHalfWidth(ry + rh);
      ck(rh >= 44 && lw >= 94 && pw >= 94 && lx + lw < px &&
         lx >= 233 - hwTop && px + pw <= 233 + hwTop &&
         lx >= 233 - hwBot && px + pw <= 233 + hwBot,
         "Language and PKMN pills meet finger bounds, never overlap, and stay inside the bezel");
      setLang(LANG_FR);
      setEnglishSpeciesNames(false);
      render();
      onTap(uiSettingsPkmnCenterX(), uiSettingsRowCenterY(3));
      ck(gEnglishSpeciesNames && gLang == LANG_FR && !strcmp(speciesName(6), "CHARIZARD"),
         "PKMN pill forces English species names while keeping UI in French");
      gEnglishSpeciesNames = false;
      loadSpeciesLang();
      ck(gEnglishSpeciesNames, "pknen=1 reloads cleanly from NVS");
      onTap(uiSettingsLangCenterX(), uiSettingsRowCenterY(3));
      ck(gLang == LANG_DE && gEnglishSpeciesNames,
         "Language pill cycles UI language without clearing PKMN EN");
      onTap(uiSettingsPkmnCenterX(), uiSettingsRowCenterY(3));
      ck(!gEnglishSpeciesNames && !strcmp(speciesName(6), "GLURAK"),
         "tapping PKMN pill again restores localized species names");
      gEnglishSpeciesNames = true;
      loadSpeciesLang();
      ck(!gEnglishSpeciesNames, "pknen=0 reloads cleanly from NVS");
      setLang(LANG_EN);
      setEnglishSpeciesNames(false);
    }

    // Set Time OK closes Settings
    setNavRect(1, &nx, &ny, &nw, &nh);
    onTap(nx + nw / 2, ny + nh / 2);
    render();
    onTap(233, 334);
    ck(!clockOpen, "OK on Set Time applies clock and closes Settings");

    openClock();
    setNavRect(0, &nx, &ny, &nw, &nh);
    onTap(nx + nw / 2, ny + nh / 2);
    ck(!clockOpen, "footer BACK closes Settings");
    audioSetVolume(7);
    brightSetLevel((uint8_t)uiBrightDefault());
  }

  // --- the GAME settings page: four buttons a row, stopping at the ends ---
  {
    extern bool clockOpen, resetConfirm; extern uint8_t clockPage;
    void onTap(int16_t x, int16_t y);
    uint8_t uiCurrentScreen();
    extern const char *const SCREEN_NAME[];
    int uiGameRowY(int r); int uiGameBtnX(int step); int uiGameEggY(); int uiGameResetY();
    void uiConfirmRects(int *b1Top, int *b1Bot, int *b2Top, int *b2Bot);
    while (pet.hasLearnOffer()) pet.declineLearn();
    clockOpen = true; clockPage = 2;
    levelSpeedSet(60); farewellLevelSet(73); eggPreferNewSet(true); stepCounterSet(true);
    render();
    ck(!strcmp(SCREEN_NAME[uiCurrentScreen()], "clock"), "the settings screen is up on its third page");
    onTap(uiGameBtnX(-1), uiGameRowY(0));
    ck(gLevelMins == 59, "< lowers the minutes per level by one");
    onTap(uiGameBtnX(-10), uiGameRowY(0));
    ck(gLevelMins == 49, "<< by ten");
    onTap(uiGameBtnX(10), uiGameRowY(0)); onTap(uiGameBtnX(10), uiGameRowY(0));
    ck(gLevelMins == 60, ">> stops at 60 instead of wrapping");
    onTap(uiGameBtnX(1), uiGameRowY(0));
    ck(gLevelMins == 60, "and > at 60 does nothing");
    onTap(uiGameBtnX(-10), uiGameRowY(1)); onTap(uiGameBtnX(-10), uiGameRowY(1));
    onTap(uiGameBtnX(-10), uiGameRowY(1));
    ck(gFarewellLevel == 50, "the farewell level goes down by ten and stops at 50");
    onTap(uiGameBtnX(1), uiGameRowY(1));
    ck(gFarewellLevel == 51, "and up by one");
    onTap(233, uiGameEggY());
    ck(!gEggPreferNew, "the egg button turns prefer-new off");
    render();
    onTap(233, uiGameEggY());
    ck(gEggPreferNew, "and back on");
    onTap(233, uiGameResetY());
    ck(resetConfirm, "RESET GAME on the GAME page arms the confirmation dialog");
    render();
    int c1t, c1b, c2t, c2b;
    uiConfirmRects(&c1t, &c1b, &c2t, &c2b);
    onTap(233, (c2t + c2b) / 2);
    ck(!resetConfirm && clockOpen, "tapping NO dismisses RESET GAME without wiping");
    render();
    clockOpen = false; clockPage = 0;
    levelSpeedSet(60); farewellLevelSet(73); eggPreferNewSet(true); stepCounterSet(true);
  }

  // --- Farewell dialog: tapping outside, timing out, or swiping down snoozes
  {
    extern uint8_t choiceKind;
    extern bool cardOpen;
    void onTap(int16_t x, int16_t y);
    void onSwipeV(int dir);
    uint8_t uiCurrentScreen();
    extern const char *const SCREEN_NAME[];
    void uiConfirmRects(int *b1Top, int *b1Bot, int *b2Top, int *b2Bot);
    void uiFarewellBtnRect(int *x, int *y, int *w, int *h);

    uint32_t baseAge = FAREWELL_AGE_MIN + 60;
    auto setupFarewellReady = [&]() {
      if (pet.ageMinutes + 1440 > baseAge) baseAge = pet.ageMinutes + 1440;
      pet.dbgHatchAs(6, false);
      pet.ageMinutes = baseAge;
      pet.farewellDone = false;
      pet.sleeping = false;
      pet.ceremony = CER_NONE;
      pet.fullness = pet.joy = pet.energy = pet.hygiene = 100;
      while (pet.hasLearnOffer()) pet.declineLearn();
      choiceKind = 0;
      cardOpen = false;
      render();
    };

    setupFarewellReady();
    ck(!strcmp(SCREEN_NAME[uiCurrentScreen()], "main"), "main screen active before farewell test");
    int fx, fy, fw, fh, c1t, c1b, c2t, c2b;
    uiFarewellBtnRect(&fx, &fy, &fw, &fh);
    uiConfirmRects(&c1t, &c1b, &c2t, &c2b);
    const int fcx = fx + fw / 2, fcy = fy + fh / 2;

    // Case A: outside tap snoozes farewell for 1 day (1440 min)
    onTap(fcx, fcy);
    ck(choiceKind == 2, "tapping farewell CTA opens choice dialog");
    onTap(233, 120);
    ck(choiceKind == 0 && pet.ceremony == CER_NONE && !pet.wantFarewellButton(),
       "tapping outside farewell dialog closes it and snoozes the CTA");
    pet.ageMinutes += 1440;
    ck(pet.wantFarewellButton(), "and re-offers farewell after one day");

    // Case B: 12 s timeout snoozes farewell instead of leaving the gold CTA up
    setupFarewellReady();
    onTap(fcx, fcy);
    ck(choiceKind == 2, "farewell dialog reopened for timeout check");
    emuAdvanceMs(13000);
    render();
    ck(choiceKind == 0 && pet.ceremony == CER_NONE && !pet.wantFarewellButton(),
       "farewell dialog timeout closes dialog and snoozes farewell");
    pet.ageMinutes += 1439;
    ck(!pet.wantFarewellButton(), "still snoozed at 1439 minutes");
    pet.ageMinutes += 1;
    ck(pet.wantFarewellButton(), "and re-offered at 1440 minutes (one day)");

    // Case C: swipe-up stays locked while modal open; swipe-down dismisses & snoozes
    setupFarewellReady();
    onTap(fcx, fcy);
    onSwipeV(-1);
    ck(choiceKind == 2 && !cardOpen,
       "swipe-up does not open detail card while farewell dialog is open");
    onSwipeV(1);
    ck(choiceKind == 0 && !pet.wantFarewellButton(),
       "swipe-down dismisses farewell dialog and snoozes the CTA");

    // Case D: explicit Stay together (b2) and Say goodbye (b1) still work
    setupFarewellReady();
    onTap(fcx, fcy);
    onTap(233, (c2t + c2b) / 2);
    ck(choiceKind == 0 && pet.ceremony == CER_NONE && !pet.wantFarewellButton(),
       "tapping Stay together dismisses and snoozes farewell");

    setupFarewellReady();
    onTap(fcx, fcy);
    onTap(233, (c1t + c1b) / 2);
    ck(choiceKind == 0 && pet.ceremony == CER_FAREWELL,
       "tapping Say goodbye starts the farewell ceremony");
    emuAdvanceMs(CEREMONY_MS + 1000);
    pet.update(millis());
  }

  printf("%s\n", bad?"FAILURES":"all good");
  return bad?1:0;
}
