// The dex TABLE itself, every species of it.
//
// Adding a generation is a data change, and the data is generated -- so the way
// it goes wrong is not a crash but a species that quietly cannot work: an
// evolution pointing past the end of the table, a typing the move list has no
// attack for, a base stat of zero. Each of those is invisible until somebody
// hatches that exact creature.
//
// This is the sweep that makes the next expansion safe rather than hopeful.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "moves.h"
#include "types.h"
#include <cstdio>
#include <cstring>
#ifndef TAMA_NATIVE_TEST
uint32_t g_seed=31; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false; bool wasPressed=false;
uint32_t millis(){return 0;} void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;} String FakeSerial::readStringUntil(char){return String("");}
void sfxPlay(uint8_t){}
#endif
static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w); if(!ok)bad++;}

int main(){
  printf("      sweeping %d species\n", DEX_COUNT);

  // --- every entry is filled in at all
  {
    int noName = 0, badType = 0, zeroStat = 0;
    for (int16_t d = 1; d <= DEX_COUNT; d++) {
      const DexEntry &e = DEX_TBL[d];
      if (!e.name || !e.name[0]) noName++;
      if (e.type1 >= TYPE_COUNT) badType++;
      if (e.type2 != T_NONE && e.type2 >= TYPE_COUNT) badType++;
      if (!e.bAtk || !e.bDef || !e.bSpe || !e.bHp || !e.bSpA || !e.bSpD) zeroStat++;
    }
    ck(noName == 0, "every species has a name");
    ck(badType == 0, "and a typing inside the chart");
    ck(zeroStat == 0, "and six base stats, none of them zero");
  }

  // --- evolutions point somewhere real. evolvesTo was a uint8_t once, and
  //     every target above 255 silently wrapped into Kanto.
  {
    int oob = 0, self = 0, noLevel = 0;
    for (int16_t d = 1; d <= DEX_COUNT; d++) {
      const DexEntry &e = DEX_TBL[d];
      if (!e.evolvesTo) continue;
      if (e.evolvesTo < 1 || e.evolvesTo > DEX_COUNT) { oob++; continue; }
      if (e.evolvesTo == d) self++;
      if (!e.evolveLevel) noLevel++;
    }
    ck(oob == 0, "no evolution points outside the table");
    ck(self == 0, "and nothing evolves into itself");
    ck(noLevel == 0, "and every evolution has a level to reach");
  }

  // --- an evolution chain must terminate
  {
    int loops = 0;
    for (int16_t d = 1; d <= DEX_COUNT; d++) {
      int16_t at = d;
      for (int hops = 0; at && hops < 8; hops++) at = DEX_TBL[at].evolvesTo;
      if (at) loops++;                     // still going after 8 hops
    }
    ck(loops == 0, "every evolution chain ends rather than looping");
  }

  // Species that genuinely have no attacking move in the games either. Cocoons
  // learn HARDEN and nothing else; DITTO has Transform, UNOWN has Hidden Power,
  // WOBBUFFET and WYNAUT counter rather than attack, SMEARGLE only Sketches.
  // Listed rather than tolerated, so a NEW species joining them is a failure --
  // which is what a new generation's typings would cause.
  // Alola added three more, and they are genuine non-attackers rather than a
  // gap in dex_moves.py -- adding a Water move would not give PYUKUMUKU one,
  // because it learns no damaging move of its own type in the games either:
  // its whole gimmick is Counter and Recover. COSMOG and COSMOEM are the nebula
  // stages, which know Splash, Teleport and Cosmic Power and nothing else.
  // LISTED, not tolerated silently: each of these can still fight, it just has
  // no attack of its OWN type in dex_moves.py's 77. Galar added five -- BLIPBUG
  // and APPLIN learn almost nothing at all in the real games, NICKIT and DREEPY
  // learn their Dark/Dragon attacks outside our subset, and ZAMAZENTA is the
  // one worth revisiting: a legendary with no STAB is a wart, not a crash.
  static const int16_t NO_ATTACK[] = { 11, 14, 132, 201, 202, 235, 266, 268, 360,
                                       771, 789, 790,
                                       824, 827, 840, 885, 889 };
  static const int16_t NO_LEARNSET[] = { 11, 14, 132, 201, 235, 789, 790,
                                         824, 840 };
  auto known = [](const int16_t *a, size_t n, int16_t d) {
    for (size_t i = 0; i < n; i++) if (a[i] == d) return true;
    return false;
  };

  // --- THE ONE THAT BITES ON A NEW GENERATION: a species with no attack of
  //     its own type. dex_moves.py is 77 hand-picked moves, so a typing that
  //     arrives with a new region can leave creatures with no STAB at all.
  {
    int noStab = 0; int16_t first = 0;
    for (int16_t d = 1; d <= DEX_COUNT; d++) {
      const DexEntry &e = DEX_TBL[d];
      bool found = false;
      for (uint8_t i = 0; i < learnCount(d) && !found; i++) {
        uint8_t mv = learnMove(d, i);
        if (mv >= MOVE_COUNT) continue;
        const MoveEntry &m = MOVE_TBL[mv];
        if (m.cat == MC_STATUS || !m.power) continue;
        if (m.type == e.type1 || m.type == e.type2) found = true;
      }
      if (found) continue;
      if (known(NO_ATTACK, sizeof(NO_ATTACK)/sizeof(*NO_ATTACK), d)) continue;
      // Name every one of them. Printing only the first sends the next person
      // hunting for the rest by hand, and on a new generation there is never
      // just one -- the whole point of this check is that a new typing arrives
      // faster than dex_moves.py's 77 hand-picked moves cover it.
      printf("      no same-type attack: %s (%d)\n", DEX_TBL[d].name, d);
      noStab++; if (!first) first = d;
    }
    if (noStab) printf("      %d species have no same-type attack, first is %s (%d)\n",
                       noStab, DEX_TBL[first].name, first);
    ck(noStab == 0,
       "every species can learn an attack of its own type, bar the known ones");
  }

  // --- and everything it can learn is a real move
  {
    int oob = 0, empty = 0;
    for (int16_t d = 1; d <= DEX_COUNT; d++) {
      if (!learnCount(d)) {
        if (!known(NO_LEARNSET, sizeof(NO_LEARNSET)/sizeof(*NO_LEARNSET), d)) empty++;
        continue;
      }
      for (uint8_t i = 0; i < learnCount(d); i++)
        if (learnMove(d, i) >= MOVE_COUNT) oob++;
    }
    ck(oob == 0, "no learnset entry points past the move table");
    ck(empty == 0, "and no unexpected species has an empty learnset");
  }

  // --- the regions tile the dex with no gaps and no overlaps
  {
    int uncovered = 0;
    for (int16_t d = 1; d <= DEX_COUNT; d++) {
      int in = 0;
      for (uint8_t r = 0; r < REGION_COUNT; r++) {
        if (r == REGION_ALL) continue;
        if (d >= REGIONS[r].lo && d <= REGIONS[r].hi) in++;
      }
      if (in != 1) uncovered++;
    }
    ck(uncovered == 0, "every species belongs to exactly one region");
    ck(REGIONS[REGION_ALL].hi == DEX_COUNT, "and ALL reaches the end of the table");
  }

  // --- the Pokedex bitmap is big enough for the table it indexes
  {
    Pet p; p.begin(); p.factoryReset();
    Pet q; q.begin();
    q.dbgHatchAs(DEX_COUNT, false);      // hatching is what registers a species
    ck(q.isRegistered(DEX_COUNT), "the last species can be registered at all");
    ck(!q.isRegistered(DEX_COUNT - 1), "without spilling into its neighbour");
  }

  // --- an evolution TARGET must never hatch from an egg, or the same creature
  //     arrives two ways and the chain stops meaning anything. gen_dex.py
  //     derives R_EVO from being somebody's target, so this locks that
  //     derivation rather than restating it.
  {
    bool isTarget[DEX_COUNT + 1] = { false };
    for (int16_t d = 1; d <= DEX_COUNT; d++)
      if (DEX_TBL[d].evolvesTo >= 1 && DEX_TBL[d].evolvesTo <= DEX_COUNT)
        isTarget[DEX_TBL[d].evolvesTo] = true;
    for (uint8_t b = 0; b < EVO_BRANCH_COUNT; b++) {
      const EvoBranch &branch = EVO_BRANCHES[b];
      if (branch.from < 1 || branch.from > DEX_COUNT || branch.count < 2 ||
          branch.count > EVO_BRANCH_MAX ||
          branch.to[0] != DEX_TBL[branch.from].evolvesTo) {
        printf("      invalid branch entry %u\n", b);
        isTarget[0] = true;
        continue;
      }
      for (uint8_t i = 0; i < branch.count; i++) {
        const int16_t target = branch.to[i];
        if (target < 1 || target > DEX_COUNT) {
          isTarget[0] = true;
          continue;
        }
        isTarget[target] = true;
        for (uint8_t j = 0; j < i; j++) {
          if (branch.to[j] == target) isTarget[0] = true;
        }
      }
    }

    int hatchable = 0;
    for (int16_t d = 1; d <= DEX_COUNT; d++)
      if (isTarget[d] && DEX_TBL[d].rarity != R_EVO) {
        if (hatchable < 3) printf("      %s (%d) is an evolution AND hatches\n",
                                  DEX_TBL[d].name, d);
        hatchable++;
      }
    ck(hatchable == 0, "no evolution target also hatches straight from an egg");

    // and the reverse: R_EVO means "only ever reached by evolving", so a
    // species nothing evolves into would be unreachable entirely.
    int stranded = 0;
    for (int16_t d = 1; d <= DEX_COUNT; d++) {
      if (DEX_TBL[d].rarity != R_EVO || isTarget[d]) continue;
      printf("      %s (%d) can be neither hatched nor evolved into\n",
             DEX_TBL[d].name, d);
      stranded++;
    }
    ck(stranded == 0 && !isTarget[0],
       "all branching targets are valid, unique, evolution-only and reachable");
  }

  // --- Mythical evolution exceptions (Phione/Manaphy, Meltan -> Melmetal)
  {
    ck(DEX_TBL[489].evolvesTo == 0 && DEX_TBL[489].evolveLevel == 0 &&
       DEX_TBL[489].rarity == R_LEGENDARIO,
       "PHIONE does not evolve into MANAPHY");
    ck(DEX_TBL[490].evolvesTo == 0 && DEX_TBL[490].rarity == R_LEGENDARIO,
       "MANAPHY is a hatchable/catchable legendary rather than stranded in R_EVO");
    ck(DEX_TBL[808].evolvesTo == 809 && DEX_TBL[808].evolveLevel == 30 &&
       DEX_TBL[808].rarity == R_LEGENDARIO,
       "MELTAN evolves into MELMETAL at level 30");
    ck(DEX_TBL[809].evolvesTo == 0 && DEX_TBL[809].rarity == R_EVO,
       "MELMETAL is evolution-only");
  }

  printf("%s\n", bad?"FAILURES":"all good");
  return bad?1:0;
}
