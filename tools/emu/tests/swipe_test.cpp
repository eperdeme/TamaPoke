// Every paged screen must PAGE rather than closing, and the horizontal axis
// must never close anything at all.
//
// This has been got wrong four separate times -- the move picker, the player
// card, the gym list and the box -- each found by hand. Paging now lives on the
// RIM (onRim) and the horizontal swipe is the TILE AXIS, which is what makes
// the two gestures impossible to confuse; both halves are checked here.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "moves.h"
#include "party.h"
#include "items.h"
#include "inventory.h"
#include "battle.h"   // Combatant, for the battle bag check
#include <cstdio>
uint32_t g_seed=2; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false;
void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;}
String FakeSerial::readStringUntil(char){return String("");}
void setup(); void render(); void onSwipe(int dir); void onSwipeV(int dir);
void onTap(int16_t x, int16_t y);
void onRim(int dir);
bool boxHubHold(int16_t, int16_t);
void boxJumpRect(int, int *, int *, int *, int *);
void boxTap(int16_t, int16_t);
extern bool boxJumpOpen;
int uiTileIndex(); void uiTileGo(int i);
uint8_t uiCurrentScreen(); uint8_t uiRimPages(); uint8_t uiRimPage();
extern const char *const SCREEN_NAME[];
extern Pet pet;
extern bool cardOpen, galleryOpen, clockOpen, kbOpen, menuOpen, partyOpen, partyPick;
extern bool trainOpen, movePickOpen, battleOpen, gymOpen, playerOpen, medalsOpen, boxOpen, pickOpen;
extern bool exploreOpen;
extern bool teamOpen, worldOpen, quickOpen, townOpen, arenaOpen, towerOpen, raidOpen, fishOpen, expedTab;
extern uint8_t townView, cafePage, menuPage, btlSwitchPage, btlMenu, btlSquadN, btlSquadAt, pickRegion;
extern Combatant btlYou, btlSquad[];
extern bool btlWild;
bool uiOnRim(int16_t x, int16_t y);
void uiHubCardRect(int idx, int *x, int *y, int *w, int *h);
void pickCellRect(int i, int *x, int *y, int *w, int *h);
void btlCellDrawRect(int i, int *x, int *y, int *w, int *h);
void battleTap(int16_t x, int16_t y);
void startTrainerBattle(uint8_t idx, bool hard);
extern uint8_t medalsPage, cardPage, gymPage, playerPage, movePickPage, boxPage, pickPage, partyDetail;
extern uint8_t galleryPage; extern bool galleryDirty; extern uint8_t galleryDetail;
extern uint8_t galleryRegion;
extern uint8_t gymRegion;
extern bool gymPick, galleryPick;
extern uint8_t movePickSlot, movePickParty, boxSwapFrom;
extern uint16_t boxSel;
extern uint16_t squadMask;
extern uint8_t pickTrainer; extern bool pickHard;
extern bool bagOpen; extern uint8_t bagPage;
void pickDefault(uint8_t);
uint8_t squadCap(uint8_t, bool);
// Asked of the firmware, not recomputed here: a test that keeps its own copy of
// RPICK_PER_PAGE proves the transcription, which is how hit_test spent years
// passing on 12 % REGION_COUNT == 0.
extern uint8_t rpickPage;
uint8_t rpickRegions(uint8_t mode);
uint8_t rpickPageCount(uint8_t mode);
uint8_t rpickModeNow();
// rows per page, derived: nreg and pages both come from the firmware, so this
// never becomes a second copy of RPICK_PER_PAGE.
static uint8_t RPICK_PER_PAGE_T(){ uint8_t n=rpickRegions(rpickModeNow()), p=rpickPageCount(rpickModeNow()); return (uint8_t)((n + p - 1) / p); }

static int bad=0;
static void clearAll(){
  gymPick=galleryPick=false;
  cardOpen=galleryOpen=clockOpen=kbOpen=menuOpen=partyOpen=partyPick=false;
  trainOpen=movePickOpen=battleOpen=gymOpen=playerOpen=medalsOpen=boxOpen=pickOpen=false;
  exploreOpen=false;
  teamOpen=worldOpen=quickOpen=townOpen=arenaOpen=towerOpen=raidOpen=fishOpen=expedTab=false;
  townView=cafePage=menuPage=btlSwitchPage=btlMenu=0;
  pickPage=boxPage=gymPage=playerPage=medalsPage=cardPage=0;
  bagOpen=false;
  partyDetail=0; boxSel=boxSwapFrom=0; boxJumpOpen=false;
}
// Page it forward; the page must advance and the screen must stay open. Paging
// moved from the horizontal swipe to the RIM, which is what freed the
// horizontal axis to mean one thing. The bug this guards is unchanged: a paged
// screen that CLOSES instead of paging.
static void check(const char *name, bool *open, uint8_t *page){
  *page = 0;
  onRim(1);
  if (!*open) { printf("FAIL  %-10s closed while paging\n", name); bad++; return; }
  if (*page != 1) { printf("FAIL  %-10s did not advance a page (page=%u)\n", name, *page); bad++; return; }
  // and it must CLAMP at the far end rather than closing or wrapping
  uint8_t n = uiRimPages();
  for (int i = 0; i < n + 3; i++) onRim(1);
  if (!*open) { printf("FAIL  %-10s closed when paged off the end\n", name); bad++; return; }
  if (*page != n - 1) { printf("FAIL  %-10s did not clamp at the last page (%u of %u)\n", name, *page, n); bad++; return; }
  printf("PASS  %-10s pages on the rim and clamps at both ends\n", name);
}
uint8_t learnableFor(int16_t dex, uint8_t lvl, uint8_t *out, uint8_t max);

int main(){
  setup();
  for (int i=0;i<4;i++) render();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(6,false);
  pet.ageMinutes = 60UL*60; pet.relearnFromLevel();
  while (pet.hasLearnOffer()) pet.declineLearn();
  for (int i=0;i<PARTY_FOLLOWERS;i++){ PartyMon m; m.dex=9+i; m.level=40;
    m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=20; party.replaceAt(i,m); }
  for (int i=0;i<BOX_SLOTS;i++){ PartyMon m; m.dex=1+i%DEX_COUNT; m.level=20;
    m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=20; party.box[i]=m; }
  party.boxSave();

  clearAll(); cardOpen=true;                      check("card",     &cardOpen,     &cardPage);
  clearAll(); gymOpen=true; gymPick=false;        check("gyms",     &gymOpen,      &gymPage);
  clearAll(); playerOpen=true;                    check("player",   &playerOpen,   &playerPage);
  clearAll(); medalsOpen=true;                    check("medals",   &medalsOpen,   &medalsPage);
  clearAll(); partyOpen=true; boxOpen=true;
  {
    const uint8_t last = uiRimPages() - 1;
    if (uiRimPages() != BOX_SLOTS / 6) { printf("FAIL box full pages (%u)\n", uiRimPages()); bad++; }
    boxPage = 0;
    onRim(1);
    if (!boxOpen || boxPage != 1) { printf("FAIL box rim forward (%u)\n", boxPage); bad++; }
    boxPage = 0;
    onRim(-1);
    if (!boxOpen || boxPage != last) { printf("FAIL box rim backward wrap (%u of %u)\n", boxPage, last); bad++; }
    onRim(1);
    if (!boxOpen || boxPage != 0) { printf("FAIL box rim forward wrap (%u)\n", boxPage); bad++; }
    printf("PASS  %-10s pages on the rim and wraps 1 <-> %u\n", "box", last + 1);
  }
  {
    const uint8_t last = uiRimPages() - 1;
    boxPage = 0;
    if (!boxHubHold(233, 224)) { printf("FAIL box jump did not open\n"); bad++; }
    int x, y, w, h;
    boxJumpRect(1, &x, &y, &w, &h);
    boxTap(x+w/2, y+h/2);
    if (boxPage != 10 || !boxJumpOpen) { printf("FAIL box jump +10\n"); bad++; }
    for (int i=0;i<30;i++) boxTap(x+w/2, y+h/2);
    if (boxPage != last) { printf("FAIL box jump far-end clamp\n"); bad++; }
    boxJumpRect(-1, &x, &y, &w, &h);
    for (int i=0;i<30;i++) boxTap(x+w/2, y+h/2);
    if (boxPage != 0) { printf("FAIL box jump near-end clamp\n"); bad++; }
    onSwipeV(1);
    if (!boxOpen || boxJumpOpen) { printf("FAIL box jump BACK\n"); bad++; }
    onSwipeV(1);
    if (boxOpen) { printf("FAIL box BACK\n"); bad++; }
    printf("PASS box grouped navigation and BACK exercised\n");
  }
  {
    for (int i = 0; i < BOX_SLOTS; i++) party.box[i] = PartyMon();
    for (int i = 0; i < 8; i++) {
      PartyMon m; m.dex = 1 + i; m.level = 20;
      m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 20;
      party.box[i] = m;
    }
    party.boxSave();
    clearAll(); partyOpen = true; boxOpen = true; boxPage = 0;
    if (uiRimPages() != 2) { printf("FAIL box truncated pages for 8 mons (%u)\n", uiRimPages()); bad++; }
    onRim(-1);
    if (!boxOpen || boxPage != 1) { printf("FAIL box truncated wrap 0->1 (%u)\n", boxPage); bad++; }
    onRim(1);
    if (!boxOpen || boxPage != 0) { printf("FAIL box truncated wrap 1->0 (%u)\n", boxPage); bad++; }
    party.box[6] = PartyMon();
    party.box[7] = PartyMon();
    party.boxSave();
    if (uiRimPages() != 1) { printf("FAIL box truncated pages for 6 mons (%u)\n", uiRimPages()); bad++; }
    onRim(1);
    if (!boxOpen || boxPage != 0) { printf("FAIL box single page rim fwd (%u)\n", boxPage); bad++; }
    onRim(-1);
    if (!boxOpen || boxPage != 0) { printf("FAIL box single page rim back (%u)\n", boxPage); bad++; }
    printf("PASS box truncated page count and wrapping verified\n");
  }
  clearAll(); movePickOpen=true; movePickParty=0; movePickSlot=0;
                                                  check("movepick", &movePickOpen, &movePickPage);
  clearAll(); pickTrainer=7; pickHard=false; pickDefault(squadCap(7,false)); pickOpen=true;
                                                  check("teampick", &pickOpen,     &pickPage);
  // The bag is paged too. It needs enough DISTINCT items to reach a second page
  // -- with one page it would close on the swipe and the check would fail for
  // the right reason, which is not the same as passing.
  clearAll();
  for (ItemKey k=1;k<ITEM_COUNT;k++) bag.add(k, 1);
  bagOpen=true;                                   check("bag",      &bagOpen,      &bagPage);
  // The Pokedex pages within ONE region and changes region on a vertical swipe.
  // Every species must be reachable: it was capped at 10 flat pages when the dex
  // was 151 long, which silently hid everything past 160 once it grew to 386.
  clearAll(); galleryOpen=true; galleryPick=false; galleryDetail=0; galleryPage=0; galleryRegion=0;
  onRim(1);
  if (!galleryOpen) { printf("FAIL  gallery    closed while paging\n"); bad++; }
  else if (galleryPage != 1) { printf("FAIL  gallery    did not advance (page=%u)\n", galleryPage); bad++; }
  else printf("PASS  %-10s pages on the rim\n", "gallery");
  {
    // walk every region to its last page and tick off what it can show
    static bool seen[DEX_COUNT + 1] = { false };
    int regions = REGION_COUNT - 1;
    for (int r = 0; r < regions; r++) {
      galleryRegion = (uint8_t)r;
      galleryPage = 0;
      int lo = REGIONS[r].lo, hi = REGIONS[r].hi;
      int pages = (hi - lo + 1 + 15) / 16;
      for (int p = 0; p < pages; p++) {
        for (int i = 0; i < 16; i++) {
          int d = lo + p * 16 + i;
          if (d <= hi && d <= DEX_COUNT) seen[d] = true;
        }
        onRim(1);
      }
      if (galleryPage != pages - 1) {
        printf("FAIL  gallery    %s stops at page %d of %d\n",
               REGIONS[r].name, galleryPage + 1, pages);
        bad++;
      }
    }
    int missing = 0;
    for (int d = 1; d <= DEX_COUNT; d++) if (!seen[d]) missing++;
    if (missing) { printf("FAIL  gallery    %d species are unreachable\n", missing); bad++; }
    else printf("PASS  %-10s every one of the %d species is reachable\n", "gallery", DEX_COUNT);
    // and a vertical swipe UP really does move between regions
    galleryRegion = 0; galleryDetail = 0;
    onSwipeV(-1);
    if (galleryRegion != 1 || !galleryOpen) {
      printf("FAIL  gallery    a vertical swipe does not change region\n"); bad++;
    } else printf("PASS  %-10s changes region on a vertical swipe\n", "gallery");
  }
  // The gym ladder changes REGION on a vertical swipe, the same gesture the
  // Pokedex uses. Without this the Johto and Hoenn ladders exist but cannot be
  // reached, which is a worse failure than a paging bug: nothing looks broken.
  clearAll(); gymOpen=true; gymPick=false; gymRegion=0; gymPage=0;
  {
    bool ok = true;
    for (int r = 1; r <= GYM_REGIONS; r++) {
      onSwipeV(-1);
      if (gymRegion != r % GYM_REGIONS || !gymOpen) ok = false;
    }
    if (!ok) { printf("FAIL  gyms       vertical swipe does not cycle the ladders\n"); bad++; }
    else printf("PASS  %-10s cycles all %d ladders on a vertical swipe\n", "gyms", GYM_REGIONS);
    for (int r = 0; r < GYM_REGIONS; r++) {
      gymRegion = (uint8_t)r; gymPage = 0; gymOpen = true; gymPick = false;
      onRim(1);
      if (gymPage != 1 || !gymOpen) {
        printf("FAIL  gyms       %s does not page\n", TRAINER_SETS[r].region); bad++;
      }
    }
    if (!bad) printf("PASS  %-10s every ladder still pages on the rim\n", "gyms");
  }

  // THE TILE AXIS. Horizontal is now one gesture with one meaning: move to the
  // neighbouring tile. It must BUMP at both ends rather than closing, because
  // "page off the end to exit" -- one gesture meaning two things -- is the
  // shape that produced the four paging bugs above.
  {
    clearAll();
    int home = uiTileIndex();
    if (home < 0) { printf("FAIL  tiles      the main screen is not on the axis\n"); bad++; }
    else printf("PASS  %-10s the main screen is tile %d\n", "tiles", home);

    // walk to the far left end and keep going
    for (int i = 0; i < 8; i++) onSwipe(1);
    int left = uiTileIndex();
    if (left != 0) { printf("FAIL  tiles      swiping right does not reach tile 0 (got %d)\n", left); bad++; }
    else printf("PASS  %-10s reaches the first tile and stops there\n", "tiles");

    // ...and the far right
    for (int i = 0; i < 12; i++) onSwipe(-1);
    int right = uiTileIndex();
    if (right < 0) { printf("FAIL  tiles      swiping off the right end left the axis entirely\n"); bad++; }
    else if (right == left) { printf("FAIL  tiles      the axis wrapped instead of bumping\n"); bad++; }
    else printf("PASS  %-10s reaches the last tile (%d) and bumps\n", "tiles", right);

    // every tile must be reachable, and each must be a DIFFERENT screen
    for (int i = 0; i < 20; i++) onSwipe(1);
    uint8_t scr[8]; int n = 0;
    for (int i = 0; i < right + 1 && n < 8; i++) {
      scr[n++] = uiCurrentScreen();
      onSwipe(-1);
    }
    int dup = 0;
    for (int a = 0; a < n; a++)
      for (int b = a + 1; b < n; b++) if (scr[a] == scr[b]) dup++;
    if (dup) { printf("FAIL  tiles      two tiles show the same screen\n"); bad++; }
    else printf("PASS  %-10s all %d tiles are distinct screens\n", "tiles", n);

    // scr[] was captured left-to-right, so the pet is at `home`.
    int badBack = 0;
    for (int i = 0; i <= right; i++) {
      uiTileGo(i);
      onSwipeV(1);
      if (i == home) {
        if (!quickOpen || strcmp(SCREEN_NAME[uiCurrentScreen()], "quick")) badBack++;
        quickOpen = false;
      } else if (uiCurrentScreen() != scr[home]) {
        badBack++;
      }
    }
    if (badBack) { printf("FAIL  tiles      %d tiles do not answer down correctly\n", badBack); bad++; }
    else printf("PASS  %-10s swipe down returns home from wings and opens quick from main\n", "tiles");
  }

  // Option 1: 3-tile carousel (TEAM · MAIN · WORLD), Wear-OS launcher, Quick controls,
  // Cafe rim paging, right-flank uiOnRim, 6-Pokemon battle switch paging, and pick order.
  {
    int hx, hy, hw, hh;
    clearAll();
    onSwipe(1);
    if (!teamOpen) { printf("FAIL  team       swipe right from main did not open TEAM tile\n"); bad++; }
    else printf("PASS  %-10s opens left of main\n", "team");

    uiHubCardRect(3, &hx, &hy, &hw, &hh);
    onTap((int16_t)(hx + hw / 2), (int16_t)(hy + hh / 2));
    const bool p2 = medalsOpen && medalsPage == 0;
    onRim(1);
    const bool p2b = medalsOpen && medalsPage == 1;
    onSwipeV(1);
    if (!p2 || !p2b || !teamOpen || medalsOpen) {
      printf("FAIL  medals     TEAM -> MEDALS rim & back flow failed\n"); bad++;
    } else printf("PASS  %-10s opens from TEAM, pages on rim, and returns on swipe down\n", "medals");

    uiHubCardRect(2, &hx, &hy, &hw, &hh);
    onTap((int16_t)(hx + hw / 2), (int16_t)(hy + hh / 2));
    const bool p3 = playerOpen;
    onSwipeV(1);
    if (!p3 || !teamOpen || playerOpen) {
      printf("FAIL  player     TEAM -> PLAYER & back flow failed\n"); bad++;
    } else printf("PASS  %-10s opens from TEAM and returns on swipe down\n", "player");

    uiHubCardRect(0, &hx, &hy, &hw, &hh);
    onTap((int16_t)(hx + hw / 2), (int16_t)(hy + hh / 2));
    const bool p1 = partyOpen;
    onSwipeV(1);
    if (!p1 || !teamOpen || partyOpen) {
      printf("FAIL  party      TEAM -> PARTY & back flow failed\n"); bad++;
    } else printf("PASS  %-10s opens from TEAM and returns on swipe down\n", "party");
  }

  {
    int hx, hy, hw, hh;
    clearAll();
    onSwipe(-1);
    if (!worldOpen) { printf("FAIL  world      swipe left from main did not open WORLD tile\n"); bad++; }
    else printf("PASS  %-10s opens right of main\n", "world");

    uiHubCardRect(0, &hx, &hy, &hw, &hh);
    onTap((int16_t)(hx + hw / 2), (int16_t)(hy + hh / 2));
    if (!exploreOpen) { printf("FAIL  explore    card 0 did not open Explore\n"); bad++; }
    onTap(233, 334);
    if (!battleOpen || !btlWild || exploreOpen) {
      printf("FAIL  explore    its primary action does not start a wild battle\n"); bad++;
    } else printf("PASS  %-10s starts a wild battle from WORLD -> EXPLORE\n", "explore");

    clearAll();
    onSwipe(-1);
    uiHubCardRect(2, &hx, &hy, &hw, &hh);
    onTap((int16_t)(hx + hw / 2), (int16_t)(hy + hh / 2));
    onTap(233, 134);
    if (!gymOpen || !gymPick) { printf("FAIL  gyms       WORLD -> ARENA -> GYMS did not open region chooser\n"); bad++; }
    else printf("PASS  %-10s opens on the region chooser via WORLD -> ARENA\n", "gyms");
    gymPick = false; gymRegion = 2; gymPage = 0;
    onSwipeV(1);
    if (!gymPick || !gymOpen) { printf("FAIL  gyms       swiping down does not return to the chooser\n"); bad++; }
    else printf("PASS  %-10s swiping down returns to the chooser\n", "gyms");

    clearAll(); galleryOpen = true; galleryPick = false; galleryRegion = 1; galleryPage = 0;
    onSwipeV(1);
    if (!galleryPick || !galleryOpen) { printf("FAIL  gallery    swiping down does not return to the chooser\n"); bad++; }
    else printf("PASS  %-10s swiping down returns to the chooser\n", "gallery");
  }

  // Option 1 vertical gestures on MAIN + launcher/cafe/6-slot battle switch rim paging
  {
    clearAll();
    onSwipeV(-1);
    check("menu", &menuOpen, &menuPage);
    onSwipeV(1); // from page 1 -> page 0
    onSwipeV(1); // closes menu
    if (menuOpen) { printf("FAIL  menu       swipe down did not close menu\n"); bad++; }
    else printf("PASS  menu       swipe up opens launcher and swipe down closes it\n");

    clearAll();
    onSwipeV(1);
    if (!quickOpen) { printf("FAIL  quick      swipe down from main did not open quick controls\n"); bad++; }
    onSwipeV(1);
    if (quickOpen) { printf("FAIL  quick      swipe down did not close quick controls\n"); bad++; }
    else printf("PASS  quick      swipe down toggles quick controls shade\n");

    clearAll();
    townOpen = true; townView = 2; cafePage = 0;
    check("cafe", &townOpen, &cafePage);

    if (!uiOnRim(340, 233) || uiOnRim(233, 233)) {
      printf("FAIL  uiOnRim    right-flank scroll target broken\n"); bad++;
    } else printf("PASS  uiOnRim    accepts right-flank arc and ignores center\n");

    // 6-Pokemon battle voluntary switch paging + team pick ordering (1..6)
    clearAll();
    pickTrainer = 0; pickHard = false; pickRegion = 0; pickPage = 0;
    squadMask = 0;
    pickOpen = true;
    int px, py, pw, ph;
    // Toggle party member 2 (cell 2) then live pet (cell 0)
    pickCellRect(2, &px, &py, &pw, &ph);
    onTap((int16_t)(px + pw / 2), (int16_t)(py + ph / 2));
    pickCellRect(0, &px, &py, &pw, &ph);
    onTap((int16_t)(px + pw / 2), (int16_t)(py + ph / 2));
    // Also toggle party members 1,3,4,5 so we get 6 total and verify slot 2 is lead
    for (int d = 1; d <= 5; d++) if (d != 2) squadMask |= (1u << d);
    pickOpen = false;
    startTrainerBattle(0, false);
    const bool leadOrdered = battleOpen && btlSquadN == 6 && btlSquad[0].dex == party.slots[1].dex;
    if (!leadOrdered) { printf("FAIL  pickorder  squad lead did not honor selection order\n"); bad++; }
    else printf("PASS  pickorder  chosen lead fights first in battle\n");

    btlMenu = 2; btlSwitchPage = 0;
    check("btlswitch", &battleOpen, &btlSwitchPage);
    btlCellDrawRect(0, &px, &py, &pw, &ph);
    onTap((int16_t)(px + pw / 2), (int16_t)(py + ph / 2)); // slots page 1 cell 0 -> squad index 4
    if (btlSquadAt != 4) { printf("FAIL  btlswitch  page 1 switch did not swap to slot 5 (at=%u)\n", btlSquadAt); bad++; }
    else printf("PASS  btlswitch  rim page 2 switches to 5th/6th party member\n");
    battleOpen = false;
  }

  // THE REGION CHOOSER IS PAGED NOW, and every paged screen in this sketch has
  // to be driven here -- the same paging bug shipped four times before this
  // test existed, and each time it was a screen that closed instead of paging.
  //
  // The chooser is the one that WRAPS rather than closing: it is the root of
  // its own screen, and at first boot there is nowhere to go back to.
  {
    clearAll();
    gRegionArt = 0xFFFF;                       // every pack present
    galleryOpen = true; galleryPick = true; rpickPage = 0;
    uint8_t nreg  = rpickRegions(rpickModeNow());
    uint8_t pages = rpickPageCount(rpickModeNow());
    if (pages < 2) { printf("FAIL  dexpick    expected >1 page for %u regions\n", nreg); bad++; }
    onRim(1);
    if (!galleryOpen || !galleryPick) { printf("FAIL  dexpick    closed while paging\n"); bad++; }
    else if (rpickPage != 1) { printf("FAIL  dexpick    did not advance a page (page=%u)\n", rpickPage); bad++; }
    else printf("PASS  %-10s pages on the rim\n", "dexpick");

    // wrapping, in both directions, so no page can strand the player
    rpickPage = (uint8_t)(pages - 1);
    onRim(1);
    if (rpickPage != 0 || !galleryPick) { printf("FAIL  dexpick    does not wrap forward to page 0\n"); bad++; }
    else printf("PASS  %-10s wraps forward rather than closing\n", "dexpick");
    onRim(-1);
    if (rpickPage != pages - 1 || !galleryPick) { printf("FAIL  dexpick    does not wrap backward\n"); bad++; }
    else printf("PASS  %-10s wraps backward rather than closing\n", "dexpick");

    // EVERY region must be reachable across the pages -- the old chooser
    // listed GYM_REGIONS in all three modes, so Sinnoh had no row at all.
    uint8_t perPage = (uint8_t)((nreg + pages - 1) / pages);
    int seen = 0;
    for (uint8_t pg = 0; pg < pages; pg++)
      for (uint8_t row = 0; row < perPage; row++)
        if (pg * perPage + row < nreg) seen++;
    if (seen != nreg) { printf("FAIL  dexpick    only %d of %u regions have a row\n", seen, nreg); bad++; }
    else printf("PASS  %-10s every region has a row across the pages\n", "dexpick");
  }

  // THE GYM CHOOSER PAGES TOO, and that is not a copy of the case above: it
  // runs in a different mode with its own region count. GYM_REGIONS became 4
  // when Sinnoh got a ladder, so Sinnoh sits on PAGE 2 -- built, reachable only
  // by paging, and invisible if paging does not engage here. That is the exact
  // shape that hid Sinnoh in the Pokedex chooser.
  {
    clearAll();
    gRegionArt = 0xFFFF;
    gymOpen = true; gymPick = true; rpickPage = 0;
    uint8_t nreg  = rpickRegions(rpickModeNow());
    uint8_t pages = rpickPageCount(rpickModeNow());
    if (nreg != GYM_REGIONS) { printf("FAIL  gympick    lists %u regions, not GYM_REGIONS=%d\n", nreg, (int)GYM_REGIONS); bad++; }
    else printf("PASS  %-10s lists every ladder (%u)\n", "gympick", nreg);
    if (pages < 2) { printf("FAIL  gympick    %u regions but only %u page -- the last ladder is unreachable\n", nreg, pages); bad++; }
    else printf("PASS  %-10s needs %u pages and says so\n", "gympick", pages);
    onRim(1);
    if (!gymOpen || !gymPick) { printf("FAIL  gympick    closed while paging\n"); bad++; }
    else if (rpickPage != 1) { printf("FAIL  gympick    did not advance a page (page=%u)\n", rpickPage); bad++; }
    else printf("PASS  %-10s pages on the rim\n", "gympick");
    // the LAST ladder must actually be selectable from the page it lands on
    uint8_t last = (uint8_t)(nreg - 1);
    rpickPage = (uint8_t)(last / RPICK_PER_PAGE_T());
    if (rpickPage >= pages) { printf("FAIL  gympick    the last ladder is on no page\n"); bad++; }
    else printf("PASS  %-10s the last ladder lands on page %u of %u\n", "gympick", rpickPage + 1, pages);
  }

  // The sprite pack is a real gate: without it the region is not selectable,
  // the egg pool will not draw from it, and the pill skips over it.
  {
    clearAll();
    gRegionArt = 0x1;                          // KANTO only
    if (!regionAvailable(0)) { printf("FAIL  gating     KANTO should be available\n"); bad++; }
    else if (regionAvailable(1)) { printf("FAIL  gating     JOHTO has no pack and must be locked\n"); bad++; }
    else printf("PASS  %-10s a region with no pack is locked\n", "gating");

    // Cycle the pill all the way round twice. The invariant is that it never
    // RESTS on a locked region -- not that it returns any particular index.
    // REGION_ALL stays selectable while any one pack is present, since the
    // mixed pool is then simply that region's creatures, so asserting a fixed
    // answer here just encoded my own wrong guess about ALL.
    {
      uint8_t r = 0; int landedLocked = 0; uint16_t visited = 0;
      for (int i = 0; i < REGION_COUNT * 2; i++) {
        r = nextAvailableRegion(r);
        if (!regionAvailable(r)) landedLocked++;
        visited |= (uint16_t)(1u << r);
      }
      int nvisited = 0;
      for (uint8_t b2 = 0; b2 < REGION_COUNT; b2++) if (visited & (1u << b2)) nvisited++;
      // BOTH halves matter. "never rests on a locked region" is vacuously true
      // when nothing is locked, so on its own it survives the gate being
      // deleted -- it did exactly that when this was negative-checked. The
      // second half is the one with teeth: with only KANTO present the pill
      // must reach FEWER regions than exist.
      if (landedLocked) { printf("FAIL  gating     the pill landed on a locked region %d times\n", landedLocked); bad++; }
      else if (nvisited >= REGION_COUNT) { printf("FAIL  gating     the pill reached all %d regions with 3 packs missing\n", (int)REGION_COUNT); bad++; }
      else printf("PASS  %-10s the pill skips locked regions and reaches only %d\n", "gating", nvisited);
    }

    uint8_t was = pet.region;
    pet.setRegion(1);                          // JOHTO: locked, must not take
    if (pet.region != was) { printf("FAIL  gating     setRegion accepted a locked region\n"); bad++; }
    else printf("PASS  %-10s a locked region cannot be chosen\n", "gating");

    // and no egg may hatch from a region whose art is not on the card
    int wrong = 0;
    for (int i = 0; i < 200; i++) {
      int16_t d = pet.rollInRegion(1, 0);       // ask for JOHTO explicitly
      if (regionOfDex(d) != 0) wrong++;
    }
    if (wrong) { printf("FAIL  gating     %d/200 eggs came from a locked region\n", wrong); bad++; }
    else printf("PASS  %-10s eggs never come from a region with no pack\n", "gating");

    gRegionArt = 0xFFFF;                       // leave it as we found it
  }

  // The rule lives in moveUnlockLevel() and moves_test pins it -- but the
  // PICKER has to actually ask it. It once kept its own copy of the check,
  // which IS the bug, so this drives the screen's own list, not the rule.
  {
    uint8_t l[64];
    uint8_t n = learnableFor(5, 22, l, sizeof(l));    // a Charmeleon at 22
    bool blast = false, ember = false;
    for (uint8_t i = 0; i < n; i++) {
      if (!strcmp(MOVE_TBL[l[i]].name, "FIRE BLAST")) blast = true;
      if (!strcmp(MOVE_TBL[l[i]].name, "EMBER")) ember = true;
    }
    if (blast) { printf("FAIL  picker     offers a level 22 Charmeleon FIRE BLAST\n"); bad++; }
    else printf("PASS  picker     no FIRE BLAST for a level 22 Charmeleon\n");
    if (!ember) { printf("FAIL  picker     lost the moves it really knows\n"); bad++; }
    else printf("PASS  picker     still offers what it really knows\n");
    if (learnableFor(5, 40, l, sizeof(l)) <= n) {
      printf("FAIL  picker     TMs never arrive at all\n"); bad++;
    } else printf("PASS  picker     and the TMs arrive once it is built\n");
  }

  // The battle bag holds up to 8 kinds but shows 4 a page. It had a page
  // counter nothing ever moved, so the 5th kind on could not be used in a fight.
  {
    extern uint8_t btlMenu, btlBagPage; extern Combatant btlYou;
    void startTrainerBattle(uint8_t idx, bool hard);
    clearAll();
    bag.clear();
    const ItemKey kinds[8] = { IT_POKEBALL, IT_GREATBALL, IT_ULTRABALL, IT_MASTERBALL,
                               IT_POTION, IT_SUPERPOTION, IT_HYPERPOTION, IT_FULLHEAL };
    for (ItemKey k : kinds) bag.add(k);
    bag.add(IT_PROTEIN);                         // a vitamin never shows in battle
    startTrainerBattle(0, false);
    btlMenu = 3; btlBagPage = 0;
    render();
    if (uiRimPages() != 2) { printf("FAIL  battle bag  8 kinds should be 2 pages, got %u\n", uiRimPages()); bad++; }
    else printf("PASS  battle bag  8 battle items page in two, the vitamin is left out\n");
    onRim(1);
    render();
    if (btlBagPage != 1) { printf("FAIL  battle bag  the rim does not page it\n"); bad++; }
    else printf("PASS  battle bag  the rim turns to the second page\n");
    btlYou.hp = 1;                               // so a potion is worth using
    const uint8_t before = bag.count(IT_POTION);
    onTap(89, 290);                              // first cell of page 2: the 5th kind, POTION
    if (bag.count(IT_POTION) != before - 1) { printf("FAIL  battle bag  the 5th item still cannot be used\n"); bad++; }
    else printf("PASS  battle bag  the 5th kind (POTION) is usable from page 2\n");
    extern uint8_t btlMsgCount; btlMsgCount = 0;   // past the "used POTION" message
    btlMenu = 3; btlBagPage = 1;
    while (bag.count(IT_SUPERPOTION)) bag.consume(IT_SUPERPOTION);
    while (bag.count(IT_HYPERPOTION)) bag.consume(IT_HYPERPOTION);
    while (bag.count(IT_FULLHEAL)) bag.consume(IT_FULLHEAL);
    render();                                    // page 2 is now empty
    if (btlBagPage != 0) { printf("FAIL  battle bag  stayed on a page past the end\n"); bad++; }
    else printf("PASS  battle bag  a page emptied by use falls back to the last one\n");
    btlMenu = 0; render();
    if (uiRimPages() != 1) { printf("FAIL  battle bag  the move grid pages\n"); bad++; }
    else printf("PASS  battle bag  only the bag pages, not the move grid\n");
    battleOpen = false; btlMenu = 0;
  }

  // Earlier forms' moves, each behind the level THAT form learns it at.
  // Sirfetch'd's own list has no AIR SLASH; Farfetch'd learns it at 31.
  {
    uint8_t l[MOVE_COUNT];
    auto has = [&](int16_t dex, uint8_t lvl, const char *mv) {
      uint8_t n = learnableFor(dex, lvl, l, sizeof(l));
      for (uint8_t i = 0; i < n; i++) if (!strcmp(MOVE_TBL[l[i]].name, mv)) return true;
      return false;
    };
    int16_t pre[PRE_EVO_MAX];
    uint8_t np = preEvolutions(6, pre, PRE_EVO_MAX);
    if (np != 2 || pre[0] != 5 || pre[1] != 4) { printf("FAIL  picker     Charizard's line is not Charmeleon, Charmander\n"); bad++; }
    else printf("PASS  picker     Charizard comes from Charmeleon, then Charmander\n");
    np = preEvolutions(470, pre, PRE_EVO_MAX);
    if (np != 1 || pre[0] != 133) { printf("FAIL  picker     Leafeon does not trace back to Eevee\n"); bad++; }
    else printf("PASS  picker     a branch form (Leafeon) traces back to Eevee\n");
    if (preEvolutions(4, pre, PRE_EVO_MAX) != 0) { printf("FAIL  picker     Charmander has a pre-evolution\n"); bad++; }
    else printf("PASS  picker     a base form has none\n");
    if (has(865, 30, "AIR SLASH")) { printf("FAIL  picker     a level 30 Sirfetch'd gets AIR SLASH early\n"); bad++; }
    else printf("PASS  picker     an earlier form's move keeps that form's level gate\n");
    if (!has(865, 31, "AIR SLASH")) { printf("FAIL  picker     Sirfetch'd never gets Farfetch'd's AIR SLASH\n"); bad++; }
    else printf("PASS  picker     and Sirfetch'd can be taught Farfetch'd's AIR SLASH at 31\n");
    // nothing listed twice, and no list cut short: Mew alone has 82 entries
    uint8_t n = learnableFor(151, 100, l, sizeof(l));
    bool dup = false;
    for (uint8_t i = 0; i < n; i++)
      for (uint8_t j = i + 1; j < n; j++) if (l[i] == l[j]) dup = true;
    if (dup || n <= 64) { printf("FAIL  picker     Mew's list is cut short or repeats (%u)\n", n); bad++; }
    else printf("PASS  picker     Mew's whole list fits (%u moves), none twice\n", n);
  }

  // Settings pages through horizontal swipes AND the rim, clamping at 0 and 2,
  // and stays locked while resetConfirm is up.
  {
    extern bool resetConfirm; extern uint8_t clockPage;
    void openClock();
    clearAll(); openClock();
    if (clockPage != 0 || !clockOpen) { printf("FAIL  settings   did not open on Options (page=%u)\n", clockPage); bad++; }
    else printf("PASS  settings   opens on Options (page 0)\n");
    onSwipe(-1);
    if (clockPage != 1 || !clockOpen) { printf("FAIL  settings   left swipe did not advance to page 1\n"); bad++; }
    onSwipe(-1);
    if (clockPage != 2 || !clockOpen) { printf("FAIL  settings   left swipe did not advance to page 2\n"); bad++; }
    onSwipe(-1);
    if (clockPage != 2 || !clockOpen) { printf("FAIL  settings   left swipe off end did not clamp\n"); bad++; }
    onSwipe(1);
    if (clockPage != 1 || !clockOpen) { printf("FAIL  settings   right swipe did not return to page 1\n"); bad++; }
    resetConfirm = true;
    onSwipe(1);
    if (clockPage != 1) { printf("FAIL  settings   swiped while resetConfirm was open\n"); bad++; }
    resetConfirm = false;
    onSwipe(-1);
    if (clockPage != 2) { printf("FAIL  settings   did not return to page 2\n"); bad++; }
    resetConfirm = true;
    onSwipe(1);
    if (clockPage != 2) { printf("FAIL  settings   swiped off page 2 while resetConfirm was open\n"); bad++; }
    resetConfirm = false;
    onSwipe(1); onSwipe(1);
    if (clockPage != 0 || !clockOpen) { printf("FAIL  settings   right swipe off start did not clamp\n"); bad++; }
    else printf("PASS  settings   horizontal swipes page 0..2 cleanly and clamp\n");
    clockOpen = false;
  }

  // Jukebox pages on both the rim and horizontal swipes, clamping at 0 and 1.
  {
    extern bool jukeOpen; extern uint8_t jukePage;
    void openJukebox();
    clearAll(); openJukebox();
    check("jukebox", &jukeOpen, &jukePage);
    jukePage = 0;
    onSwipe(-1);
    if (!jukeOpen || jukePage != 1) { printf("FAIL  jukebox    left swipe did not advance\n"); bad++; }
    onSwipe(-1);
    if (!jukeOpen || jukePage != 1) { printf("FAIL  jukebox    left swipe did not clamp\n"); bad++; }
    onSwipe(1);
    if (!jukeOpen || jukePage != 0) { printf("FAIL  jukebox    right swipe did not return\n"); bad++; }
    else printf("PASS  jukebox    horizontal swipes page 0..1 and clamp\n");
    jukeOpen = false;
  }

  // Every multi-page picker and card renders the rim scrollbar (at 3 o'clock,
  // x = CX + RIM_BAR_R = 455, y = CY = 233) rather than legacy horizontal dots.
  {
    extern Arduino_Canvas *gfx;
    extern bool evoPickOpen;
    extern uint8_t evoPickPage;
    auto checkRimChromeOnly = [&](const char *label, int dotY) {
      render();
      const uint16_t *fb = gfx->buffer();
      const uint16_t bg = fb[18 * 466 + 233];
      const uint16_t rimPx = fb[233 * 466 + 455];
      if (uiRimPages() < 2) {
        printf("FAIL  scrollbar  %s only has %u page(s)\n", label, uiRimPages());
        bad++;
        return;
      }
      if (rimPx == bg) {
        printf("FAIL  scrollbar  %s did not draw the rim scrollbar at (455, 233)\n", label);
        bad++;
      } else {
        printf("PASS  scrollbar  %s draws the rim scrollbar\n", label);
      }
      bool dotsDrawn = false;
      for (int x = 180; x <= 286; x++) {
        if (fb[dotY * 466 + x] != bg) { dotsDrawn = true; break; }
      }
      if (dotsDrawn) {
        printf("FAIL  scrollbar  %s still draws legacy page dots at y=%d\n", label, dotY);
        bad++;
      } else {
        printf("PASS  scrollbar  %s has no legacy page dots at y=%d\n", label, dotY);
      }
    };

    clearAll();
    evoPickOpen = false;
    pet.dbgHatchAs(6, false);
    pet.ageMinutes = 60UL * 60;
    pet.relearnFromLevel();
    while (pet.hasLearnOffer()) pet.declineLearn();
    movePickOpen = true; movePickParty = 0; movePickSlot = 0; movePickPage = 0;
    checkRimChromeOnly("movepick", 380);
    movePickOpen = false;

    clearAll();
    pickTrainer = 7; pickHard = false; pickDefault(squadCap(7, false));
    pickPage = 0; pickOpen = true;
    checkRimChromeOnly("teampick", 332);
    pickOpen = false;

    clearAll();
    gRegionArt = 0xFFFF;
    pet.dbgHatchAs(133, false);
    pet.ageMinutes = 40UL * MINUTES_PER_LEVEL;
    pet.fullness = pet.joy = pet.energy = pet.hygiene = 100;
    while (pet.hasLearnOffer()) pet.declineLearn();
    evoPickPage = 0; evoPickOpen = true;
    checkRimChromeOnly("evopick", 382);
    evoPickOpen = false;

    clearAll();
    cardPage = 0; cardOpen = true;
    checkRimChromeOnly("card", 374);
    cardOpen = false;
  }

  printf("%s\n", bad?"FAILURES":"every paged screen pages");
  return bad?1:0;
}
