// Choosing which creature you raise.
//
// Driven through focusSwap() -- the thing the button actually calls -- not just
// Pet::switchTo() underneath it. CLAUDE.md is explicit about this: reverting the
// move picker to its own gate failed NOTHING until swipe_test was taught to
// drive learnableFor() itself, so a rule proven in isolation says nothing about
// the caller.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include <cstdio>
#include <cstring>
uint32_t g_seed=11; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false;
void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;}
String FakeSerial::readStringUntil(char){return String("");}
void setup(); void render();
extern Pet pet;
extern Party party;
bool focusSwap(uint8_t slot);
void focusRecover();
void loop();
extern bool focusBlocked;

static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w); if(!ok)bad++;}

int main(){
  setup();
  for (int i=0;i<4;i++) render();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(6,false);
  while (pet.hasLearnOffer()) pet.declineLearn();

  // A creature with a life behind it: the point of the swap is that none of
  // this is lost.
  pet.ageMinutes = 40UL*60;
  pet.fullness=41; pet.joy=37; pet.energy=52; pet.hygiene=63;
  pet.weight=18; pet.bond=44; pet.careMistakes=3; pet.poops=2;
  pet.berryKnown=true;
  pet.trAtk=30; pet.trDef=20; pet.trSpe=10;
  pet.ivAtk=29; pet.ivDef=11; pet.ivSpe=25; pet.ivHp=7;
  strcpy(pet.nick,"ZARD");
  int16_t liveDex = pet.speciesId;
  uint8_t liveLvl = pet.level();

  PartyMon m; m.dex=9; m.level=52; m.ivAtk=20; m.ivDef=20; m.ivSpe=20; m.ivHp=20;
  m.stateVersion=1;
  m.ageMinutes=(uint32_t)51*MINUTES_PER_LEVEL;
  m.fullness=12; m.joy=90; m.energy=5; m.hygiene=71;
  m.bond=66; m.careMistakes=1; m.weight=40; m.poops=1; m.berryKnown=1;
  strcpy(m.nick,"SHELL");
  party.replaceAt(2, m);

  focusSwap(2);
  ck(pet.speciesId==9, "the stored creature is now the one on screen");
  ck(!strcmp(pet.nick,"SHELL"), "with its nickname");
  ck(pet.level()==52, "and its level");
  ck(pet.fullness==12 && pet.joy==90 && pet.energy==5 && pet.hygiene==71,
     "and its care stats, not fresh ones");
  ck(pet.bond==66 && pet.careMistakes==1 && pet.weight==40 && pet.poops==1,
     "and its bond, mistakes, weight and poops");
  ck(pet.berryKnown, "and whether it had found its berry");
  // Frozen is the OLD revive. A swapped-in creature must age again, or the
  // feature is the thing it replaced wearing a different label.
  ck(!pet.frozen, "it is NOT frozen: it levels again");

  // The exchange half: the creature that was live took the slot.
  ck(party.slots[2].dex==liveDex, "the creature that was on screen took its slot");
  ck(party.slots[2].level==liveLvl, "at the level it had reached");
  ck(!strcmp(party.slots[2].nick,"ZARD"), "with its nickname");
  ck(party.slots[2].hasCareState(), "and a real care record, not a blank one");
  ck(party.slots[2].fullness==41 && party.slots[2].joy==37 &&
     party.slots[2].energy==52 && party.slots[2].hygiene==63,
     "carrying every care stat it had");
  ck(party.slots[2].trAtk==30 && party.slots[2].ivAtk==29,
     "and its training and IVs");
  ck(party.count()==1, "no slot was consumed or freed: it is an exchange");

  // Round trip. This is the whole promise: swapping away and back must return
  // the creature, not a reset copy of it.
  focusSwap(2);
  ck(pet.speciesId==liveDex && pet.level()==liveLvl,
     "swapping back returns the original creature");
  ck(pet.fullness==41 && pet.joy==37 && pet.energy==52 && pet.hygiene==63,
     "with the care state it left with");
  ck(pet.bond==44 && pet.careMistakes==3 && pet.weight==18 && pet.poops==2,
     "and its bond, mistakes, weight and poops");
  ck(pet.ivAtk==29 && pet.ivDef==11 && pet.ivSpe==25 && pet.ivHp==7,
     "and untouched IVs");
  ck(party.slots[2].dex==9 && party.slots[2].joy==90,
     "and the other one is back in the slot, still itself");

  // Negative check: with the care block ignored, the round trip would hand back
  // the default 80/80/80/100. Prove the assertion above can actually fail by
  // feeding it a record that genuinely has no care state.
  PartyMon old; old.dex=25; old.level=30;
  old.ivAtk=old.ivDef=old.ivSpe=old.ivHp=15;
  strcpy(old.nick,"PIKA");
  ck(!old.hasCareState(), "a default-constructed record reports NO care state");
  party.replaceAt(4, old);
  focusSwap(4);
  ck(pet.speciesId==25 && pet.level()==30,
     "a pre-care record still comes back at its banked level");
  ck(pet.fullness==80 && pet.joy==80 && pet.energy==80 && pet.hygiene==100,
     "and starts fresh rather than inventing a care history");
  ck(pet.bond==0 && pet.careMistakes==0,
     "with no bond or mistakes it never actually had");

  // The save has to agree with RAM, or the swap survives only until a reboot.
  pet.saveNow();
  party.save();
  Pet reloaded; reloaded.begin();
  ck(reloaded.speciesId==25 && reloaded.level()==30,
     "the swap survives a reload");
  Party reparty; reparty.begin();
  ck(reparty.slots[4].dex==liveDex,
     "and so does the creature it displaced");
  ck(reparty.slots[4].hasCareState() && reparty.slots[4].joy==37,
     "with its care state intact through NVS");

  // An empty slot must do nothing at all -- not blank the live creature.
  int16_t was = pet.speciesId;
  focusSwap(0);
  ck(pet.speciesId==was, "swapping with an empty slot changes nothing");
  focusSwap(PARTY_FOLLOWERS);
  ck(pet.speciesId==was, "and the 6th reserve slot is out of range for live focusSwap");
  focusSwap(PARTY_SLOTS + 3);
  ck(pet.speciesId==was, "and neither does an out-of-range slot");

  // ---- THE SWAP MUST NOT TEAR.
  //
  // It writes TWO checkpoint records -- the party/box pair and the pet's -- and
  // nothing can make those one commit. So the interesting question is not "does
  // it work", it is "what does an interrupted one leave behind", and the
  // assertion is an INVARIANT rather than a specific outcome: whichever side of
  // the swap the save settles on, each creature must appear EXACTLY ONCE across
  // the live pet and the party. A count of two means one was invented; a count
  // below one means one was lost. Both of those shipped before the journal.
  {
    PartyMon parked; parked.dex=135; parked.level=44;
    parked.ivAtk=parked.ivDef=parked.ivSpe=parked.ivHp=21;
    parked.stateVersion=1; parked.joy=51; parked.fullness=52;
    strcpy(parked.nick,"JOLT");
    const int16_t liveWas = 136, parkedWas = 135;

    // Cut the power mid-swap: one write lands and everything after it fails,
    // which is what losing power part way through actually looks like.
    for (int budget = 0; budget <= 4; budget++) {
      nvsResumeWrites();
      party.focusEnd();
      for (int i=0;i<PARTY_SLOTS;i++) party.releaseAt(i);
      pet.dbgHatchAs(liveWas,false);
      while (pet.hasLearnOffer()) pet.declineLearn();
      pet.ageMinutes = 50UL*60;
      party.replaceAt(2, parked);
      pet.saveNow();

      nvsFailWritesAfter(budget);
      bool committed = focusSwap(2);
      if (budget < 3) {
        ck(!committed, "a failed focus transaction does not report success");
        uint8_t s; PartyMon a,b; bool egg; uint32_t gen;
        if (budget > 0)
          ck(party.focusPending(&s,&a,&egg,&b,&gen),
             "an incomplete focus retains the recovery journal");
        else
          ck(pet.speciesId == liveWas && party.slots[2].dex == parkedWas,
             "a failed journal write leaves both creatures untouched");
      }
      nvsResumeWrites();

      // Reload from NVS ALONE -- RAM is what a power cut throws away -- and then
      // run the recovery the sketch runs at boot.
      party.~Party();
      new (&party) Party();
      party.begin();
      pet.begin();
      focusRecover();

      int seenLive = (pet.speciesId == liveWas) ? 1 : 0;
      int seenParked = (pet.speciesId == parkedWas) ? 1 : 0;
      for (int i = 0; i < PARTY_SLOTS; i++) {
        if (party.slots[i].dex == liveWas) seenLive++;
        if (party.slots[i].dex == parkedWas) seenParked++;
      }
      char m[120];
      snprintf(m, sizeof(m),
               "cut after %d write(s): each creature exists exactly once (live %d, parked %d)",
               budget, seenLive, seenParked);
      ck(seenLive == 1 && seenParked == 1, m);
    }
    nvsResumeWrites();
  }

  // ---- and a journal left over from a swap that FINISHED must not replay.
  //
  // Recovery FORCES the end state, so replaying a stale journal would silently
  // undo whatever was played after the swap. The pet checkpoint's generation is
  // what separates "never landed" from "landed, and the game moved on"; without
  // that check the fix introduces a worse bug than the one it closes.
  {
    party.focusEnd();
    for (int i=0;i<PARTY_SLOTS;i++) party.releaseAt(i);
    PartyMon parked; parked.dex=134; parked.level=40;
    parked.stateVersion=1; parked.joy=60;
    strcpy(parked.nick,"VAPOR");
    party.replaceAt(3, parked);
    pet.dbgHatchAs(6,false);
    while (pet.hasLearnOffer()) pet.declineLearn();
    pet.saveNow();

    focusSwap(3);                       // completes, and retracts its journal
    ck(pet.speciesId==134, "a completed swap put the banked creature in charge");
    // The player then plays on: the creature ages and the game saves.
    pet.ageMinutes += 5UL*60;
    pet.saveNow();
    const uint8_t lvlAfter = pet.level();
    // Forge a journal as if that swap had never been acknowledged, carrying a
    // generation from BEFORE it -- which is exactly what a cut before focusEnd()
    // leaves on the device.
    PartyMon bogus; bogus.dex=9; bogus.level=1;
    party.focusBegin(3, bogus, false, parked, 0);
    focusRecover();
    ck(pet.speciesId==134 && pet.level()==lvlAfter,
       "a stale journal is retracted, not replayed over real play");
    uint8_t slot; PartyMon a,b; bool egg; uint32_t gen;
    ck(!party.focusPending(&slot,&a,&egg,&b,&gen),
       "and it is gone, so it cannot fire again on the next boot");
  }

  {
    PartyMon outgoing = pet.toPartyMon(), invalid;
    invalid.dex = DEX_COUNT + 1;
    invalid.level = 20;
    party.focusBegin(0,outgoing,false,invalid,pet.petGeneration());
    const uint32_t gen = pet.petGeneration();
    focusRecover();
    uint8_t slot; PartyMon a,b; bool egg; uint32_t armed;
    ck(focusBlocked && party.focusPending(&slot,&a,&egg,&b,&armed),
       "an invalid focus record blocks ordinary play without retiring its journal");
    loop();
    ck(pet.petGeneration() == gen, "ordinary loop saving cannot overwrite an invalid focus intent");
    party.focusEnd();
    focusRecover();
  }

  // --- a farewell is said once. A capture already past the farewell age has
  // its farewell spent; made active it lives on, but never offers one.
  {
    extern int16_t wildDex; extern uint8_t wildLvl;
    PartyMon wildToPartyMon();
    wildDex = 6;                                   // CHARIZARD, final form
    wildLvl = (uint8_t)(FAREWELL_AGE_MIN / MINUTES_PER_LEVEL + 8);
    PartyMon old = wildToPartyMon();
    ck(old.farewellDone(), "a capture past the farewell age has its farewell spent");
    ck(!old.berryFound(), "and the flag does not read as a found berry");
    wildLvl = (uint8_t)(FAREWELL_AGE_MIN / MINUTES_PER_LEVEL);
    ck(!wildToPartyMon().farewellDone(), "a capture below the threshold still has its farewell ahead");
    wildLvl++;
    ck(wildToPartyMon().farewellDone(), "a capture at the threshold has its farewell spent");
    // Custom farewell level: lowering prevents catching past it for an instant farewell,
    // raising allows catching below the new threshold to still earn one.
    farewellLevelSet(50);
    wildLvl = 60;
    ck(wildToPartyMon().farewellDone(), "lowering farewell level marks captures at/above it as farewell-done");
    farewellLevelSet(90);
    wildLvl = 75;
    ck(!wildToPartyMon().farewellDone(), "raising farewell level lets captures below it still earn a farewell");
    farewellLevelSet(FAREWELL_LVL_DEFAULT);
    pet.dbgHatchAs(4, false);
    pet.fullness = pet.joy = pet.energy = pet.hygiene = 100;
    party.replaceAt(4, old);
    focusSwap(4);
    pet.fullness = pet.joy = pet.energy = pet.hygiene = 100; pet.sleeping = false;
    ck(pet.speciesId == 6 && pet.farewellDone, "made active, it keeps the flag");
    ck(!pet.canFarewellNow() && !pet.wantFarewellButton(),
       "so it is not offered a farewell, for all its age");
    ck(pet.retireIsFree(), "but retiring it again costs nothing");
    focusSwap(4);                                  // and back: the flag goes with it
    ck(party.slots[4].dex == 6 && party.slots[4].farewellDone(),
       "banked again, the flag is still on its record");
  }

  // --- interrupted pre-upgrade focusSwap(5) recovers safely before overflow migration
  {
    nvsResumeWrites();
    party.focusEnd();
    for (int i = 0; i < PARTY_SLOTS; i++) party.releaseAt(i);
    for (auto &m : party.box) m = PartyMon();
    party.boxSave();
    for (int i = 0; i < PARTY_FOLLOWERS; i++) {
      PartyMon f; f.dex = 10 + i; f.level = 30; f.stateVersion = 1;
      party.replaceAt(i, f);
    }
    PartyMon legacy5; legacy5.dex = 131; legacy5.level = 55; legacy5.stateVersion = 1;
    strcpy(legacy5.nick, "LEG5");
    party.replaceAt(PARTY_FOLLOWERS, legacy5);
    pet.dbgHatchAs(6, false);
    while (pet.hasLearnOffer()) pet.declineLearn();
    pet.ageMinutes = 40UL * 60;
    pet.saveNow();

    const PartyMon out = pet.toPartyMon();
    ck(party.focusBegin(PARTY_FOLLOWERS, out, false, legacy5, pet.petGeneration()),
       "simulated pre-upgrade focus journal on slot 5 persists");
    party.~Party();
    new (&party) Party();
    party.begin();
    pet.begin();
    focusRecover();
    ck(!focusBlocked, "focusRecover finishes pre-upgrade slot 5 swap cleanly");
    ck(party.reconcileOverflowSlot(), "overflow migration moves displaced slot 5 creature");
    ck(party.slots[PARTY_FOLLOWERS].empty(), "slot 5 is empty after migration");
    int seen6 = (pet.speciesId == 6) ? 1 : 0;
    int seen131 = (pet.speciesId == 131) ? 1 : 0;
    for (int i = 0; i < PARTY_FOLLOWERS; i++) {
      if (party.slots[i].dex == 6) seen6++;
      if (party.slots[i].dex == 131) seen131++;
    }
    for (const auto &b : party.box) {
      if (b.dex == 6) seen6++;
      if (b.dex == 131) seen131++;
    }
    ck(seen6 == 1 && seen131 == 1,
       "pre-upgrade interrupted slot-5 swap keeps both creatures exactly once");
  }

  printf(bad?"FAILED %d\n":"OK\n", bad);
  return bad?1:0;
}
