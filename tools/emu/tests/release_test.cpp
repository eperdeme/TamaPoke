// Moving a party creature into the box, and letting a boxed creature go for good.
//
// This is an IRREVERSIBLE action reached by a tap on a round panel, which is the
// exact shape CLAUDE.md section 4 warns about, so what is pinned here is not
// "does release work" but the things that make it safe:
//
//   * RELEASE never acts on the first tap -- it arms a confirm
//   * NO really cancels, and the creature is still there afterwards
//   * the confirm is MODAL: a tap that would otherwise hit a move row underneath
//     it does nothing, rather than falling through to the picker
//   * TO BOX never arms the destructive confirmation
//   * a released creature is gone from BOTH the party and the box
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "inventory.h"
#include <cstdio>
#include <cstring>
#include <chrono>
#include <thread>
uint32_t g_seed=1234; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false;
void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;}
String FakeSerial::readStringUntil(char){return String("");}
void setup(); void loop(); void render();
void partyTap(int16_t,int16_t); void boxTap(int16_t,int16_t);
void onTap(int16_t,int16_t);
void onRim(int);
uint8_t boxPages();
void drawSaveWarning();
bool startWildBattle(uint8_t, bool);
void battleTap(int16_t,int16_t);
int btlCellIndexAt(int16_t,int16_t);
extern bool battleOpen, btlOver, wildCaught;
extern uint8_t btlMenu, btlBagPage, btlMsgCount;
uint8_t learnableList(uint8_t *, uint8_t);
extern Arduino_Canvas *gfx;
extern bool gNvsLow;
extern uint8_t movePickParty, movePickSlot, movePickPage;
uint8_t uiCurrentScreen();
extern const char *const SCREEN_NAME[];
extern uint64_t confirmUntil;
extern uint8_t dimStage;
extern bool holdFired;
extern Pet pet;
extern bool partyOpen, boxOpen, movePickOpen, releaseConfirm, medalsOpen, evoPickOpen, cardOpen;
extern uint8_t cardPage;
extern uint8_t partyDetail, boxSwapFrom;
extern uint16_t boxDetail, boxSel, boxMoveFrom, movePickBox;
int pickBox1Slot(uint8_t k);
extern uint8_t boxPage, boxSort;
extern bool partyPick, handoverStored, boxJumpOpen;

static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w); if(!ok)bad++;}

// Geometry taken from the sketch's own constants rather than copied as numbers:
// a test that restates the layout drifts from it and then proves nothing. This
// file used to do exactly that -- PCELL_X/Y were the 2x3 grid's literals, so
// every party tap missed once the slots became a ring.
void partySlotPos(int i, int *cx, int *cy);
static int SLOT_X(int i){ int x, y; partySlotPos(i, &x, &y); return x; }
static int SLOT_Y(int i){ int x, y; partySlotPos(i, &x, &y); return y; }
bool monSheetBtn(int16_t,int16_t,bool);
#define CONF_YES_Y (206 + 52/2)
#define CONF_NO_Y  (268 + 52/2)
#define CONF_X 233

static void sheetButtonCenter(bool primary, int &cx, int &cy) {
  int left=466, right=-1, top=466, bottom=-1;
  for (int y=0;y<466;y++) for (int x=0;x<466;x++)
    if (monSheetBtn(x,y,primary)) {
      if (x<left) left=x; if (x>right) right=x;
      if (y<top) top=y; if (y>bottom) bottom=y;
    }
  cx=(left+right)/2; cy=(top+bottom)/2;
}

// handleTouch() self-gates to 50 Hz off millis(), so real time has to pass
// between polls; a tight spin is swallowed by that gate.
static void pump(int n){ for(int i=0;i<n;i++){ std::this_thread::sleep_for(std::chrono::milliseconds(30)); loop(); } }
static void tap(int x,int y){
  g_touchX=x; g_touchY=y; g_touchDown=true; emuFireInterrupt();
  pump(5);
  g_touchDown=false; emuFireInterrupt(); pump(3);
}
static void hold(int x,int y,int ms){
  g_touchX=x; g_touchY=y; g_touchDown=true; emuFireInterrupt();
  pump(ms/30);
  g_touchDown=false; emuFireInterrupt(); pump(3);
}

static PartyMon mon(int16_t dex, uint16_t lvl, const char *nick){
  PartyMon m; m.dex=dex; m.level=lvl; m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=20;
  snprintf(m.nick,sizeof(m.nick),"%s",nick);
  return m;
}
static void clearAll(){
  for(int i=0;i<PARTY_SLOTS;i++) party.releaseAt(i);
  for(auto &m : party.box) m = PartyMon();
  party.boxSave();
  partyOpen=boxOpen=movePickOpen=releaseConfirm=medalsOpen=evoPickOpen=false;
  partyPick=handoverStored=boxJumpOpen=false;
  boxPage=boxSort=0;
  partyDetail=boxDetail=boxSwapFrom=boxSel=boxMoveFrom=movePickBox=0;
}

int main(){
  setup();
  for(int i=0;i<4;i++) render();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(6,false);
  pet.ageMinutes = 60UL*40;
  while (pet.hasLearnOffer()) pet.declineLearn();
  int primaryX, primaryY, secondaryX, secondaryY;
  sheetButtonCenter(true, primaryX, primaryY);
  sheetButtonCenter(false, secondaryX, secondaryY);

  // ---- PARTY -> BOX is an explicit, non-destructive action on the sheet
  {
    clearAll();
    party.slots[0]=mon(25,30,"PIKA");
    party.save();
    partyOpen=true;
    partyTap(SLOT_X(1), SLOT_Y(1));      // open follower 0 sheet (ring 0 is active pet)
    ck(partyDetail==1, "tapping a party slot opens its sheet");
    ck(!releaseConfirm, "with no confirm up yet");
    partyTap(secondaryX, secondaryY);             // TO BOX
    ck(!releaseConfirm, "TO BOX does not arm a destructive confirmation");
    ck(boxOpen && !partyDetail, "TO BOX opens storage directly");
    ck(boxSwapFrom==1, "and keeps that party member selected for deposit");
    boxTap(SLOT_X(0), SLOT_Y(0));                // first empty box slot
    ck(party.count()==0 && party.boxCount()==1,
       "tapping a box slot moves the selected creature into storage");
    ck(party.box[0].dex==25, "without releasing it");
  }

  // ---- Ring 0 is the active companion/egg in the party of 6
  {
    clearAll();
    cardOpen = false; cardPage = 2;
    party.slots[0] = mon(25, 30, "PIKA");
    party.save();
    if (pet.isEgg()) pet.dbgHatchAs(6, false);
    partyOpen = true;
    partyTap(SLOT_X(0), SLOT_Y(0));
    ck(!partyOpen && cardOpen && cardPage == 0,
       "tapping active slot (ring 0) opens the active companion's stats card");
    cardOpen = false;

    pet.newEgg();
    partyOpen = true;
    partyTap(SLOT_X(0), SLOT_Y(0));
    ck(!partyOpen && !cardOpen, "tapping egg slot (ring 0) returns to main screen without stats card");

    partyOpen = true; boxSel = 1;
    partyTap(SLOT_X(0), SLOT_Y(0));
    ck(partyOpen && boxSel == 1, "active slot (ring 0) refuses box replacement swap");
    boxSel = 0;

    partyPick = true;
    partyTap(SLOT_X(0), SLOT_Y(0));
    ck(partyOpen && partyPick, "active slot (ring 0) refuses full-collection handover overwrite");
    partyPick = false;
    pet.dbgHatchAs(6, false);
  }

  // ---- Zero-data-loss overflow migration (legacy slots[5] -> gap / box / 1207-mon hold)
  {
    clearAll();
    party.slots[1] = mon(25, 30, "F1");
    party.slots[PARTY_FOLLOWERS] = mon(131, 45, "OLD5");
    party.save();
    ck(party.reconcileOverflowSlot(), "reconcileOverflowSlot compacts into open follower gap");
    ck(party.slots[0].dex == 131 && party.slots[PARTY_FOLLOWERS].empty(),
       "legacy slots[5] moves into slots[0] when a follower slot is open");

    clearAll();
    for (int i = 0; i < PARTY_FOLLOWERS; i++) party.slots[i] = mon(10 + i, 30, "FOL");
    party.slots[PARTY_FOLLOWERS] = mon(143, 50, "OLD5B");
    party.save();
    ck(party.reconcileOverflowSlot(), "reconcileOverflowSlot moves slots[5] into box when followers are full");
    ck(party.followerCount() == PARTY_FOLLOWERS && party.slots[PARTY_FOLLOWERS].empty() &&
       party.box[0].dex == 143,
       "legacy slots[5] lands safely in box[0] with all 5 followers intact");

    clearAll();
    for (int i = 0; i < PARTY_FOLLOWERS; i++) party.slots[i] = mon(10 + i, 30, "FOL");
    for (int i = 0; i < BOX_SLOTS; i++) party.box[i] = mon(1 + (i % 150), 20, "FULL");
    party.slots[PARTY_FOLLOWERS] = mon(150, 70, "HOLD");
    party.savePair();
    ck(party.reconcileOverflowSlot(), "reconcileOverflowSlot holds slots[5] when all 1207 slots are full");
    ck(party.slots[PARTY_FOLLOWERS].dex == 150 && party.boxCount() == BOX_SLOTS,
       "extreme 1207-mon save loses zero creatures");
    ck(party.boxReleaseAt(10), "releasing one box slot creates room");
    ck(party.reconcileOverflowSlot(), "reconcileOverflowSlot retries once a box slot opens");
    ck(party.slots[PARTY_FOLLOWERS].empty() && party.box[10].dex == 150,
       "held slots[5] creature moves into freed box[10] with zero loss");
  }

  // ---- the box sheet
  {
    clearAll();
    party.box[0]=mon(133,25,"EEVEE");
    party.boxSave();
    partyOpen=true; boxOpen=true;
    boxTap(SLOT_X(0), SLOT_Y(0));
    ck(boxDetail==1, "tapping a box slot opens its sheet");
    ck(party.count()==0, "rather than moving the creature on one tap");

    boxTap(secondaryX, secondaryY);               // RELEASE
    ck(releaseConfirm, "RELEASE arms a confirm on the box sheet");
    movePickOpen=false;
    boxTap(233, 170);                             // over a move row beneath it
    ck(!movePickOpen, "the confirm is modal: the sheet underneath is inert");
    ck(party.boxCount()==1, "and the creature is still there before confirmation");
    boxTap(CONF_X, CONF_NO_Y);
    ck(party.boxCount()==1, "NO keeps it");

    boxTap(secondaryX, secondaryY);
    boxTap(CONF_X, CONF_YES_Y);
    ck(party.boxCount()==0, "the confirmed RELEASE lets a boxed creature go");
    ck(party.count()==0, "and it is not pushed into the party instead");
    Party q; q.begin();
    ck(q.boxCount()==0, "the release is persisted, not only in RAM");
  }

  // ---- TO PARTY still works, since the sheet replaced a direct tap
  {
    clearAll();
    party.box[0]=mon(143,40,"SNORLAX");
    party.boxSave();
    partyOpen=true; boxOpen=true;
    boxTap(SLOT_X(0), SLOT_Y(0));
    boxTap(primaryX, primaryY);                   // TO PARTY
    ck(party.count()==1 && party.slots[0].dex==143, "TO PARTY withdraws it");
    ck(party.boxCount()==0, "and the box slot is freed");
  }

  // ---- a full party still opens the box sheet before asking who steps out
  {
    clearAll();
    for (int i=0;i<PARTY_FOLLOWERS;i++) party.slots[i]=mon(10+i,30+i,"PARTY");
    party.box[0]=mon(143,40,"SNORLAX");
    party.save();
    party.boxSave();
    partyOpen=true; boxOpen=true;
    boxTap(SLOT_X(0), SLOT_Y(0));
    ck(boxDetail==1 && boxOpen, "a full party still opens the boxed creature's sheet");
    ck(boxSel==0, "and does not ask for a replacement before TO PARTY is pressed");
    boxTap(primaryX, primaryY);                   // TO PARTY
    ck(!boxOpen && boxDetail==0 && boxSel==1,
       "TO PARTY then opens the party replacement picker");
    int16_t oldPartyDex=party.slots[2].dex;
    partyTap(SLOT_X(3), SLOT_Y(3));
    ck(party.slots[2].dex==143 && party.box[0].dex==oldPartyDex,
       "choosing a party slot exchanges the two creatures");
    ck(boxSel==0, "and clears the pending replacement");
  }

  // ---- MAKE ACTIVE, tapped where a thumb actually lands
  {
    clearAll();
    const uint16_t last = BOX_SLOTS - 1;
    party.box[last] = mon(143,40,"LAST");
    party.boxSave();
    partyOpen=boxOpen=true;
    boxPage=BOX_SLOTS/6-1;
    boxTap(SLOT_X(0), SLOT_Y(0));
    ck(boxPage == 0 && boxDetail == BOX_SLOTS, "compacted high-index slot clamps stale page and opens the last real box slot");
    nvsFailWritesAfter(0);
    boxTap(primaryX, primaryY);
    ck(boxDetail == BOX_SLOTS && party.count() == 0 && party.box[last].dex == 143,
       "failed withdrawal retains its sheet and does not announce a move");
    nvsResumeWrites();
    boxTap(secondaryX, secondaryY);
    nvsFailWritesAfter(0);
    boxTap(CONF_X, CONF_YES_Y);
    ck(releaseConfirm && boxDetail == BOX_SLOTS && party.box[last].dex == 143,
       "failed release keeps the creature and its confirmation");
    nvsResumeWrites();
    boxTap(CONF_X, CONF_NO_Y);
    boxTap(primaryX, primaryY);
    ck(!boxDetail && party.slots[0].dex == 143 && party.box[last].empty(),
       "retry withdraws the same high-index creature");

    clearAll();
    for (int i=0;i<PARTY_FOLLOWERS;i++) party.slots[i]=mon(10+i,30,"PARTY");
    party.box[last]=mon(143,40,"LAST");
    party.save();
    party.boxSave();
    partyOpen=boxOpen=true; boxPage=BOX_SLOTS/6-1;
    boxTap(SLOT_X(0), SLOT_Y(0));
    boxTap(primaryX, primaryY);
    ck(boxPage == 0 && boxSel == BOX_SLOTS, "the replacement picker retains a high box index");
    nvsFailWritesAfter(0);
    partyTap(SLOT_X(3), SLOT_Y(3));
    ck(boxSel == BOX_SLOTS && party.slots[2].dex == 12 && party.box[last].dex == 143,
       "failed replacement leaves both creatures and the pending selection");
    nvsResumeWrites();
    partyTap(SLOT_X(3), SLOT_Y(3));
    ck(!boxSel && party.slots[2].dex == 143 && party.box[last].dex == 12,
       "retry exchanges the selected high-index creature");
  }

  // ---- exact multiple of 6: TO BOX exposes trailing deposit page, withdraw clamps back
  {
    clearAll();
    party.slots[0] = mon(25, 30, "PIKA");
    for (int i = 0; i < 6; i++) party.box[i] = mon(10 + i, 20 + i, "BOX");
    party.save();
    party.boxSave();
    partyOpen = true; boxOpen = true;
    ck(boxPages() == 1, "6 stored creatures browse on 1 page");
    boxOpen = false;
    partyTap(SLOT_X(1), SLOT_Y(1));
    partyTap(secondaryX, secondaryY);          // TO BOX
    ck(boxOpen && boxSwapFrom == 1 && boxPages() == 2,
       "TO BOX with 6 stored creatures opens a trailing deposit page");
    onRim(-1);
    ck(boxPage == 1, "backward wrap from page 1 lands straight on the deposit page");
    boxTap(SLOT_X(0), SLOT_Y(0));
    ck(party.count() == 0 && party.boxCount() == 7 && boxPages() == 2 && boxPage == 1,
       "depositing on page 2 stores the 7th creature and stays on page 2");
    boxTap(SLOT_X(0), SLOT_Y(0));
    boxTap(primaryX, primaryY);                // TO PARTY
    ck(party.count() == 1 && party.boxCount() == 6 && boxPages() == 1 && boxPage == 0,
       "withdrawing back to 6 clamps boxPage to page 1 automatically");
  }

  // ---- a failed handover is neither a full collection nor permission to drop it
  {
    clearAll();
    pet.setEnded(mon(25,30,"WAIT"), CER_RELEASE);
    nvsFailWritesAfter(0);
    loop();
    ck(pet.endedKind != CER_NONE && !partyPick && party.count() == 0,
       "failed automatic add preserves the handover without an overwrite prompt");
    nvsResumeWrites();
    loop();
    ck(pet.endedKind == CER_NONE && party.count() == 1 && party.slots[0].dex == 25,
       "retry persists the handover before consuming it");
    clearAll();
    pet.setEnded(mon(133,30,"ACK"), CER_RELEASE);
    nvsFailWritesAfter(1);
    loop();
    ck(handoverStored && pet.endedKind != CER_NONE && party.count() == 1,
       "a failed pet acknowledgement retains the pending handover");
    nvsResumeWrites();
    loop();
    ck(!handoverStored && pet.endedKind == CER_NONE && party.count() == 1,
       "acknowledgement retry does not bank the same creature twice");
  }

  {
    clearAll();
    party.slots[0]=mon(6,100,"MOVES");
    party.save();
    partyOpen=true; movePickOpen=true;
    movePickParty=1; movePickSlot=0; movePickPage=0;
    uint8_t choices[64];
    ck(learnableList(choices,sizeof(choices)) > 1, "the party move picker has real choices");
    party.slots[0].moves[0]=choices[1];
    party.save();
    uint8_t before[MOVE_SLOTS];
    memcpy(before,party.slots[0].moves,sizeof(before));
    nvsFailWritesAfter(0);
    onTap(233,90);
    ck(movePickOpen && !memcmp(before,party.slots[0].moves,sizeof(before)),
       "failed party move edit restores the old moves and leaves the picker open");
    gfx->fillScreen(RGB565_BLACK);
    gNvsLow=false;
    drawSaveWarning();
    bool warning=false;
    for (auto pixel : gfx->fb) if (pixel != RGB565_BLACK) warning=true;
    ck(pet.saveHealthy() && !party.saveHealthy() && warning,
       "a collection failure alone draws the real save warning");
    nvsResumeWrites();
    onTap(233,90);
    ck(!movePickOpen && party.slots[0].moves[0] == choices[0],
       "retry commits the party move edit before closing the picker");
    movePickParty=0;
  }

  {
    clearAll();
    partyOpen=false;
    bag.clear();
    bag.add(IT_MASTERBALL,2);
    gRegionArt=0xFFFF;
    if (pet.isEgg()) pet.dbgHatchAs(6,false);
    ck(startWildBattle(0,false), "a real wild encounter is available for the storage-failure check");
    btlMsgCount=0; btlMenu=3; btlBagPage=0;
    int left=466,right=0,top=466,bottom=0;
    for (int y=0;y<466;y++) for (int x=0;x<466;x++)
      if (btlCellIndexAt(x,y)==0) {
        if(x<left)left=x; if(x>right)right=x;
        if(y<top)top=y; if(y>bottom)bottom=y;
      }
    // The ball decrement commits first; collection persistence then fails.
    nvsFailWritesAfter(1);
    battleTap((left+right)/2,(top+bottom)/2);
    ck(battleOpen && !btlOver && !wildCaught && party.count()==0 &&
       pet.endedKind==CER_NONE,
       "failed capture persistence retains the encounter without claiming a catch or replacement prompt");
    nvsResumeWrites();
    btlMsgCount=0; btlMenu=3;
    battleTap((left+right)/2,(top+bottom)/2);
    ck(btlOver && wildCaught && party.count()==1,
       "retry catches and banks the same encounter after storage recovers");
    battleOpen=false;
  }

  // ---- MAKE ACTIVE, tapped where a thumb actually lands
  //
  // With an egg waiting it must work, AND it must work from the panel's centre
  // line, which is where the old action was drawn full-width and where a thumb
  // goes by default.
  {
    clearAll();
    party.slots[0] = mon(3, 100, "");
    party.save();
    if (!pet.isEgg()) { pet.newEgg(); }
    if (pet.awaitingStarter()) pet.chooseStarter(4);
    partyOpen = true;
    partyTap(SLOT_X(1), SLOT_Y(1));
    ck(partyDetail == 1, "the sheet opens with an egg waiting");
    partyTap(primaryX, primaryY);                // centre primary action
    ck(pet.speciesId == 3, "MAKE ACTIVE works when tapped at the panel centre");
    ck(party.count() == 0, "and the creature leaves the party to become the pet");
  }

  // ---- the 3 s hold, and WHERE it is allowed to fire
  //
  // The hold opens "release the live pet?" -- unconfirmed, irreversible, and
  // drawn over the creature. It used to be gated by a hand-kept list of screens
  // to EXCLUDE (gallery, card, keyboard, clock), which left it live on the party
  // screen, whose grid overlaps inPetZone. Worse, that dialog's YES box lands on
  // top of party slot 4: hold a slot, tap where you think a creature is, and
  // lose the one you are actually raising.
  //
  // BOTH halves are asserted. "It never fires on the party screen" is vacuously
  // true if the hold has stopped working everywhere, which would delete a real
  // feature and still pass -- and an earlier version of this check did exactly
  // that, silently, until the old gate was put back and it stayed green.
  {
    clearAll();
    partyOpen=boxOpen=true;
    tap(440,440);  // wake without hitting a control
    boxOpen=true;
    uint8_t oldSort=boxSort;
    tap(233,224);
    ck(boxSort != oldSort && !boxJumpOpen, "a hub tap still changes the box order");
    hold(233,224,1200);
    ck(boxJumpOpen && boxSort != oldSort, "a one-second hub hold opens grouped pages without sorting again");
    boxJumpOpen=false;

    clearAll();
    party.slots[0]=mon(25,30,"PIKA");
    party.save();
    if (pet.isEgg()) pet.dbgHatchAs(6,false);
    while (pet.hasLearnOffer()) pet.declineLearn();
    if (pet.sleeping) pet.toggleLight();

    // Wake first: swallowGesture is (dimStage > 0 || screenOff), sampled when the
    // finger goes down, so a dimmed panel eats the hold before the gate is even
    // consulted. (440,440) is off every control on both screens.
    partyOpen=true;
    tap(440,440);
    ck(dimStage==0, "the panel is awake, so the gate is what is being tested");
    ck(!strcmp(SCREEN_NAME[uiCurrentScreen()],"party"), "and the party screen is up");
    confirmUntil=0; holdFired=false;
    hold(SLOT_X(1), SLOT_Y(1), 3400);       // dead centre of follower slot 0
    ck(confirmUntil==0, "holding a party slot does NOT open the release dialog");
    ck(partyDetail==0 || !holdFired, "and it was a hold, not a tap that opened a sheet");

    partyOpen=false;
    medalsOpen=true;
    ck(!strcmp(SCREEN_NAME[uiCurrentScreen()],"medals"), "the medals screen is up");
    confirmUntil=0; holdFired=false;
    hold(233,200,3400);
    ck(confirmUntil==0, "holding the medals screen does NOT offer to release the pet");

    partyOpen=false;
    evoPickOpen=true;
    ck(!strcmp(SCREEN_NAME[uiCurrentScreen()],"evopick"), "the evolution choice screen is up");
    confirmUntil=0; holdFired=false;
    hold(233,200,3400);
    ck(confirmUntil==0, "holding the evolution choice screen does NOT offer to release the pet");

    clearAll();
    tap(440,440);
    ck(dimStage==0, "still awake for the companion check");
    ck(!strcmp(SCREEN_NAME[uiCurrentScreen()],"main"),
       "and back on the main screen, or the check below proves nothing");
    confirmUntil=0; holdFired=false;
    extern int g_emuCryCount; extern int16_t g_emuCryDex;
    pet.joy = 50;
    int criesBefore = g_emuCryCount;
    hold(233,200,1200);                     // the creature itself: cuddle + cry
    ck(confirmUntil==0, "holding the creature on the main screen no longer offers to release it (issue #24)");
    ck(g_emuCryCount == criesBefore + 1 && g_emuCryDex == pet.speciesId,
       "holding the creature on the main screen plays its species cry");
    ck(pet.joy == 60, "and gives extra joy (+10)");
    pet.toggleLight();
    hold(233,200,1200);
    ck(g_emuCryCount == criesBefore + 1 && pet.sleeping,
       "holding a sleeping creature neither wakes it nor plays its cry");
    pet.toggleLight();
    confirmUntil=0;

    // MENU -> RETIRE opens the retire dialog (choiceKind 3), which states the
    // cost and goes through startRetire(). It regressed to the old release
    // prompt (confirmUntil), which banked an early retire for nothing.
    {
      extern bool menuOpen; extern uint8_t menuPage, choiceKind;
      void uiMenuRowRect(int slot, int *x, int *y, int *w, int *h);
      clearAll();
      choiceKind = 0; confirmUntil = 0;
      ck(pet.canRetireNow(), "the companion can be retired, so the row is live");
      menuOpen = true; menuPage = 1;
      int rx, ry, rw, rh;
      uiMenuRowRect(3, &rx, &ry, &rw, &rh);      // MENU_RETIRE: page 1, slot 3
      onTap(rx + rw / 2, ry + rh / 2);
      ck(choiceKind == 3 && confirmUntil == 0,
         "MENU -> RETIRE opens the retire dialog, not the old release prompt");
      choiceKind = 0;
    }

    // A slight mis-tap in dead space must not close the box or a detail sheet (#24).
    partyOpen=boxOpen=true;
    boxTap(233, 40);
    ck(boxOpen, "tapping the top dead space in the box no longer closes it (#24)");
    boxTap(233, 402);
    ck(!boxOpen, "tapping the bottom BACK label still closes the box");
  }

  // ---- Box long-press swap (including Slot 2 under uiOnRim right flank on multi-page Box)
  {
    clearAll();
    for (int i = 0; i < 12; i++) {
      party.box[i] = mon((int16_t)(10 + i), (uint16_t)(20 + i), i == 8 ? "FIGHTER" : "MON");
    }
    party.boxSave();
    partyOpen = boxOpen = true;
    tap(440, 440);
    boxOpen = true;
    boxPage = 0;
    onRim(1);
    ck(boxPage == 1, "multi-page Box advances to page 2 via rim");

    // Slot 2's outer half sits inside uiOnRim()'s right flank (x - CX >= 145),
    // where rimActive stays true until moved; hold must still fire!
    hold(SLOT_X(2) + 38, SLOT_Y(2), 900);
    ck(boxMoveFrom == 9 && boxDetail == 0 && boxOpen,
       "long-pressing Slot 2 (outer right flank) on Box page 2 arms that creature for box swap");

    // Holding the same slot again cancels.
    hold(SLOT_X(2), SLOT_Y(2), 900);
    ck(boxMoveFrom == 0, "long-pressing the armed box slot cancels the move");

    // Re-arm page 2 slot 8 (visual slot 2), return to page 1 (Battle Box).
    hold(SLOT_X(2), SLOT_Y(2), 900);
    ck(boxMoveFrom == 9, "re-arming Slot 2 succeeds");
    onRim(-1);
    ck(boxPage == 0, "rim returns to Box page 1 while swap is armed");

    // Failed write must preserve both slots and keep boxMoveFrom armed.
    nvsFailWritesAfter(0);
    hold(SLOT_X(1), SLOT_Y(1), 900);
    nvsResumeWrites();
    ck(boxMoveFrom == 9 && party.box[1].dex == 11 && party.box[8].dex == 18,
       "failed box-to-box swap preserves both creatures and keeps source armed");

    // Retry succeeds via long-press -> long-press, updating Battle Box (pickBox1Slot).
    hold(SLOT_X(1), SLOT_Y(1), 900);
    ck(boxMoveFrom == 0 && party.box[1].dex == 18 && party.box[8].dex == 11,
       "long-press destination completes atomic swap between page 2 and Battle Box slot 1");
    ck(pickBox1Slot(1) == 1 && party.box[pickBox1Slot(1)].dex == 18,
       "Battle Box picker immediately sees the swapped-in fighter");

    // Also test BSORT_LEVEL reset to BSORT_SLOT + single-tap completion + BACK cancel.
    boxSort = 2;  // BSORT_LEVEL
    hold(SLOT_X(0), SLOT_Y(0), 900);
    ck(boxMoveFrom != 0, "long-press arms a slot while view is sorted");
    if (boxMoveFrom > 0 && boxMoveFrom <= BOX_SLOTS) {
      uint16_t srcIdx = (uint16_t)(boxMoveFrom - 1);
      int16_t srcDex = party.box[srcIdx].dex;
      boxTap(SLOT_X(2), SLOT_Y(2));
      ck(boxMoveFrom == 0 && boxSort == 0,
         "single-tap completes armed box swap and resets view sort to SLOT order");
      bool landed = false;
      for (int i = 0; i < 12; i++) if (party.box[i].dex == srcDex && i != (int)srcIdx) landed = true;
      ck(landed, "swapped creature moved to its new box slot");
    }

    hold(SLOT_X(0), SLOT_Y(0), 900);
    ck(boxMoveFrom != 0, "re-arm for BACK cancel check");
    boxTap(233, 402);
    ck(boxMoveFrom == 0 && boxOpen, "first BACK tap disarms box swap without closing Box");
    boxTap(233, 402);
    ck(!boxOpen, "second BACK tap closes Box");
  }

  // ---- Detail sheet training levels (TR) and direct Box move editing
  {
    clearAll();
    Pet t; t.dbgHatchAs(6, false);
    t.ageMinutes = 59UL * MINUTES_PER_LEVEL;
    t.relearnFromLevel();
    PartyMon b = mon(6, 60, "BLAZE");
    b.ivAtk = b.ivDef = b.ivSpe = b.ivHp = 31;
    b.trAtk = 45; b.trDef = 60; b.trSpe = 85;
    for (int k = 0; k < MOVE_SLOTS; k++) b.moves[k] = t.moves[k];
    party.box[0] = b;
    party.boxSave();

    partyOpen = boxOpen = true;
    boxTap(SLOT_X(0), SLOT_Y(0));
    ck(boxDetail == 1, "tapping boxed creature opens detail sheet");
    render();
    ck(gfx->hasDrawnText("TR") && gfx->hasDrawnText("45/100") && gfx->hasDrawnText("85/100"),
       "detail sheet displays training levels against IV-capped ceilings");

    onTap(233, 95);   // move row 0
    ck(movePickOpen && movePickBox == 1 && movePickParty == 0,
       "tapping a move row on the box sheet opens the box move picker");
    uint8_t choices[64];
    uint8_t nCh = learnableList(choices, sizeof(choices));
    ck(nCh > 1, "box move picker offers learnable moves for the boxed creature");
    party.box[0].moves[0] = choices[1];
    party.boxSave();
    uint8_t before[MOVE_SLOTS];
    memcpy(before, party.box[0].moves, sizeof(before));

    nvsFailWritesAfter(0);
    onTap(233, 90);
    ck(movePickOpen && movePickBox == 1 && !memcmp(before, party.box[0].moves, sizeof(before)),
       "failed box move edit rolls back RAM and keeps picker open");

    nvsResumeWrites();
    onTap(233, 90);
    ck(!movePickOpen && movePickBox == 0 && boxDetail == 1 && party.box[0].moves[0] == choices[0],
       "retry commits box move edit and returns cleanly to box detail sheet");

    Party reloaded;
    reloaded.begin();
    ck(reloaded.box[0].moves[0] == choices[0], "box move edit persists across a cold reload");
  }

  printf("%s\n", bad?"FAILURES":"all good");
  return bad?1:0;
}
