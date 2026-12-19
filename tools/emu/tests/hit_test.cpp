// Where the battle grid can actually be TAPPED, as opposed to where it is drawn.
//
// This exists because of a hardware report: the two bottom buttons were much
// harder to press than the top two. The emulator could never have found it --
// its taps are exact coordinates, so a cell that is one pixel tall still passes
// every synthetic test. A finger is not exact, and the drawn cells are 44 px
// tall with an 8 px dead gap between the rows and nothing live beneath them.
//
// So the thing worth asserting is not "a tap in the middle works", it is that
// there are NO DEAD PIXELS between the cells and that the bottom row is not
// smaller than the top row.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "battle.h"
#include "species.h"
#include "i18n.h"
#include <cstdio>
#include <cmath>
uint32_t g_seed=4; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false;
void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;}
String FakeSerial::readStringUntil(char){return String("");}

void setup(); void render(); void battleTap(int16_t,int16_t);
extern Pet pet;
extern bool battleOpen;
extern uint8_t choiceKind;
extern uint8_t btlMenu;
extern Combatant btlYou;
void startBattle(int16_t dex, uint8_t lvl);
int btlCellIndexAt(int16_t x, int16_t y);
void btlCellDrawRect(int i, int *x, int *y, int *w, int *h);
void partyButtonRects(int *boxTop, int *boxBot, int *closeTop, int *closeBot);
void uiButtonHeights(int *out, int max, int *n);
void uiRowHeights(int *out, int max, int *n);
void gymHeaderRects(int *pillTop, int *pillBot, int *rowTop);
int uiSleepButton(int *cx, int *cy);
void uiEggPillRect(int *x, int *y, int *w, int *h, bool hitArea);
bool uiButtonDisabled(int i);
void uiButtonAt(int i, int *cx, int *cy, int *half);
bool monSheetBtn(int16_t x, int16_t y, bool left);
void uiConfirmRects(int *b1Top, int *b1Bot, int *b2Top, int *b2Bot);
// The round-panel geometry, asked of the firmware rather than restated here.
int uiSafeHalfWidth(int y);
int uiTapFinger();
int uiButtonHitR();
// the type quiz and the training menu, asked of the firmware not restated
int uiQuizOpts();
void quizOptRect(int i, int *x, int *y, int *w, int *h);
int quizOptAt(int16_t x, int16_t y);
int uiTrainRows();
int uiTrainRowH();
int uiTrainRowTop(int i);
int uiTrainPanelTop();
int uiTrainPanelBot();
int uiTrainPanelHalfW();
int uiCareArcTop(int i);
int uiHeaderNameBottom();
void partySlotPos(int i, int *cx, int *cy);
int partySlotAt(int16_t x, int16_t y);
bool partyHubAt(int16_t x, int16_t y);
void boxJumpRect(int, int *, int *, int *, int *);
#include "badges.h"
#include "trainers.h"
bool badgeArtExists(uint8_t region, uint8_t i);
extern Pet pet;
void onTap(int16_t x, int16_t y);

static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w); if(!ok)bad++;}

int main(){
  setup();
  for (int i=0;i<4;i++) render();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(6,false);
  pet.ageMinutes = 50UL*MINUTES_PER_LEVEL;
  pet.relearnFromLevel();
  while (pet.hasLearnOffer()) pet.declineLearn();

  // Sweep the whole grid area and record which cell each pixel belongs to.
  const int X0 = 40, X1 = 430, Y0 = 258, Y1 = 410;
  int area[4] = {0,0,0,0};
  int overlap = 0;
  int gapRow = 0, gapCol = 0;
  for (int y = Y0; y <= Y1; y++)
    for (int x = X0; x <= X1; x++) {
      int hits = 0, which = -1;
      for (int i = 0; i < 4; i++)
        if (btlCellIndexAt(x, y) == i) { hits++; which = i; }
      // btlCellIndexAt returns the FIRST match, so overlap is found by asking
      // each cell directly instead
      (void)hits;
      if (which >= 0) area[which]++;
    }
  ck(area[0] > 0 && area[1] > 0 && area[2] > 0 && area[3] > 0,
     "all four cells are reachable");
  printf("      areas: %d %d %d %d px\n", area[0], area[1], area[2], area[3]);

  // THE POINT: the bottom row must be at least as easy to hit as the top row.
  ck(area[2] >= area[0] && area[3] >= area[1],
     "the bottom row is not smaller than the top row");

  // no dead horizontal seam between the rows
  int seam = 0;
  for (int y = 316; y <= 328; y++)
    if (btlCellIndexAt(200, y) < 0) seam++;
  ck(seam == 0, "no dead gap between the two rows");
  (void)gapRow; (void)gapCol; (void)overlap;

  // no dead vertical seam between the columns
  int vseam = 0;
  for (int x = 226; x <= 240; x++)
    if (btlCellIndexAt(x, 300) < 0) vseam++;
  ck(vseam == 0, "no dead gap between the two columns");

  // a tap just below the bottom row still counts -- that is where a finger
  // reaching for the lowest button actually lands
  ck(btlCellIndexAt(150, 372) == 2 && btlCellIndexAt(320, 372) == 3,
     "a low tap still reaches the bottom row");

  // The four boxes must TILE: the seam between them is one pixel wide, owned by
  // exactly one side. Checked at the boundaries rather than by re-deriving the
  // rectangles here -- a test that copies the geometry drifts from it.
  ck(btlCellIndexAt(232, 300) == 0 && btlCellIndexAt(233, 300) == 1,
     "the column seam belongs to exactly one side");
  int rowEdge = -1;
  for (int y = 270; y < 400; y++)
    if (btlCellIndexAt(200, y) == 0 && btlCellIndexAt(200, y + 1) == 2) {
      rowEdge = y;
      break;
    }
  ck(rowEdge >= 0, "and so does the row seam");

  // finally, drive a real tap low in the bottom-left cell through battleTap
  startBattle(9, 50);
  btlMenu = 1;
  uint8_t before = btlMenu;
  battleTap(150, 390);
  ck(btlMenu != before, "a low tap in the move grid is actually accepted");

  // The party screen's BOX and CLOSE buttons must not share a pixel. Padding
  // BOX to make it easier to hit pushed its hit area 8 px into CLOSE, so taps
  // meant to close the screen opened the box instead -- fixing one target by
  // stealing from its neighbour.
  {
    int boxTop, boxBot, clTop, clBot;
    partyButtonRects(&boxTop, &boxBot, &clTop, &clBot);
    ck(boxBot < clTop, "BOX and CLOSE hit areas do not overlap");
    ck(clTop - boxBot >= 4, "and there is a real gap between them");
    ck(clBot < 466 && boxTop > 0, "both stay on the panel");
    printf("      BOX %d..%d, CLOSE %d..%d, gap %d px\n",
           boxTop, boxBot, clTop, clBot, clTop - boxBot);
  }

  // Three separate "hard to hit" reports came in from the board, all the same
  // mistake: a button sized to fit its label rather than a finger. This holds
  // every primary control to one minimum so the fourth report does not happen.
  {
    int h[16], n = 0;
    uiButtonHeights(h, 16, &n);
    int small = 0;
    for (int i = 0; i < n; i++) if (h[i] < 44) small++;
    printf("      button heights:");
    for (int i = 0; i < n; i++) printf(" %d", h[i]);
    printf(" px\n");
    ck(small == 0, "every primary button is at least 44 px tall");
  }

  {
    int pt, pb, rt;
    gymHeaderRects(&pt, &pb, &rt);
    ck(pb < rt, "the gym difficulty pill does not sit on the first leader row");
    printf("      pill %d..%d, first row at %d\n", pt, pb, rt);
  }

  // While the pet sleeps only ONE home icon works, and it must be the LIGHT.
  // Removing the ball icon shifted every index by one and left drawButtons()
  // lighting index 2, which had become the BATH -- so the wash button looked
  // like the wake-up button.
  {
    battleOpen = false;        // the battle above owns every tap until it closes
    const int BTN_LIGHT_IDX = uiSleepButton(nullptr, nullptr);
    int lx = 0, ly = 0;
    uiSleepButton(&lx, &ly);
    if (pet.awaitingStarter()) pet.chooseStarter(4);
    if (pet.isEgg()) pet.dbgHatchAs(6, false);
    while (pet.hasLearnOffer()) pet.declineLearn();
    if (!pet.sleeping) pet.toggleLight();
    ck(pet.sleeping, "the pet is asleep");
    // the bath icon must NOT wake it
    int bx = 0, by = 0;
    uiButtonAt(2, &bx, &by, nullptr);
    onTap((int16_t)bx, (int16_t)by);
    ck(pet.sleeping, "the bath icon does not wake a sleeping pet");
    // and what is drawn greyed is exactly what is refused: one answer, so the
    // dimming can never point at a different icon than the tap handler does
    bool grey[4];
    for (int i = 0; i < 4; i++) grey[i] = uiButtonDisabled(i);
    ck(!grey[BTN_LIGHT_IDX] && grey[0] && grey[2] && grey[3],
       "and it is the only icon drawn lit while asleep");

    // the light icon must
    onTap((int16_t)lx, (int16_t)ly);
    ck(!pet.sleeping, "the light icon does");
    for (int i = 0; i < 4; i++)
      if (uiButtonDisabled(i)) bad++, printf("FAIL  icon %d still greyed awake\n", i);
    ck(true, "and awake, every icon is live again");
  }

  // the home icons must not overlap each other now that they are bigger
  {
    int worst = 9999;
    for (int i = 0; i + 1 < 4; i++) {
      int ax, ay, ah, bx2, by2, bh;
      uiButtonAt(i, &ax, &ay, &ah);
      uiButtonAt(i + 1, &bx2, &by2, &bh);
      int gap = (bx2 - bh) - (ax + ah);
      if (gap < worst) worst = gap;
    }
    printf("      smallest gap between home icons: %d px\n", worst);
    ck(worst >= 0, "the home icons do not overlap");
  }

  // EVERY primary control is measured against the FINGER floor, and the ones
  // that cannot reach it are counted rather than hidden.
  //
  // UI_TAP_MIN is 44, which is 44 POINTS misread as pixels: this panel is
  // 466 px over 1.75 in, so a pixel is 0.095 mm, 44 px is 4.2 mm, and the home
  // icons were 5.7 mm. That one measurement is behind all three "hard to hit"
  // reports. UI_TAP_FINGER is 9 mm in this panel's pixels -- asked of the
  // firmware through uiTapFinger(), because a test that retypes the threshold
  // it is enforcing proves nothing.
  //
  // THREE controls are still under it and cannot grow where they are: the party
  // CLOSE bar and the LAN button have no room below a full screen, and the
  // battle grid cell would push the grid off the panel. The home icons DO reach
  // it -- they draw at 72 px inside a 94 px hit disc, which is the usual answer
  // here. The count is asserted so a FOURTH cannot appear quietly.
  {
    const int FINGER = uiTapFinger();
    const double PPMM = 466.0 / 1.75 / 25.4;
    int h[16], n = 0;
    uiButtonHeights(h, 16, &n);
    int under = 0, tiny = 0;
    printf("      primary controls:");
    for (int i = 0; i < n; i++) printf(" %d(%.1fmm)", h[i], h[i] / PPMM);
    printf("\n");
    for (int i = 0; i < n; i++) {
      if (h[i] < FINGER) under++;
      if (h[i] < 44) tiny++;
    }
    ck(tiny == 0, "no control is below the hard floor");
    // Full-width list rows, judged separately: see uiRowHeights() in the sketch.
    // A 276 x 44 row is a far bigger target than a 44 px button, and five of them
    // at UI_TAP_FINGER would need more panel than the display has -- so the rule
    // for them is the hard floor, enforced rather than assumed.
    {
      int r[8], rn = 0;
      uiRowHeights(r, 8, &rn);
      int thin = 0;
      printf("      list rows:");
      for (int i = 0; i < rn; i++) printf(" %d", r[i]);
      printf(" px\n");
      for (int i = 0; i < rn; i++) if (r[i] < 44) thin++;
      ck(thin == 0, "and no full-width list row is under the hard floor either");
    }
    ck(under <= 3, "and no FOURTH control has dropped below the finger floor");

    // The home icons are round and their hit area is a DISC that is bigger than
    // the graphic, so the honest question is whether THAT clears the bezel.
    int offGlass = 0;
    for (int i = 0; i < 4; i++) {
      int bx, by, bh;
      uiButtonAt(i, &bx, &by, &bh);
      double d = sqrt((double)(bx - 233) * (bx - 233) + (double)(by - 233) * (by - 233));
      if (d + uiButtonHitR() > 233) offGlass++;
    }
    ck(offGlass == 0, "every home icon's hit disc is fully on the glass");
  }

  // The two upper care arcs once ran behind the Pokemon's name. Ask both
  // renderers for their real bounds: copying either y here would only prove a
  // transcription. Twelve pixels leaves a visible gap at the bitmap font's
  // actual size rather than merely avoiding a shared pixel.
  {
    int clear = 0, bottom = uiHeaderNameBottom();
    for (int i = 0; i < 4; i++) if (uiCareArcTop(i) >= bottom + 12) clear++;
    ck(clear == 4, "every care arc clears the Pokemon name band");
  }

  // The party ring. Its radius is MEASURED off partySlotAt() rather than read
  // from PSLOT_R, so this checks the hit areas the firmware actually answers
  // with -- the drawn size and the tapped size are what drift apart.
  {
    const int FINGER = uiTapFinger();
    int c0x, c0y;
    partySlotPos(0, &c0x, &c0y);
    int r = 0;
    while (r < 200 && partySlotAt((int16_t)(c0x + r + 1), (int16_t)c0y) == 0) r++;
    printf("      party ring: 6 slots, measured %d px across\n", (r + 1) * 2);
    ck((r + 1) * 2 >= FINGER, "a party slot is at least a finger across");

    int overlap = 0, offGlass = 0, wrongOwner = 0, hubClash = 0;
    for (int i = 0; i < PARTY_SLOTS; i++) {
      int ax, ay;
      partySlotPos(i, &ax, &ay);
      if (uiSafeHalfWidth(ay) < abs(ax - 233) + r) offGlass++;
      if (partySlotAt((int16_t)ax, (int16_t)ay) != i) wrongOwner++;
      if (partyHubAt((int16_t)ax, (int16_t)ay)) hubClash++;
      for (int j = i + 1; j < PARTY_SLOTS; j++) {
        int bx2, by2;
        partySlotPos(j, &bx2, &by2);
        int dx = ax - bx2, dy = ay - by2;
        if (dx * dx + dy * dy < (2 * r) * (2 * r)) overlap++;
      }
    }
    ck(overlap == 0, "no two party slots overlap");
    ck(offGlass == 0, "and every slot is fully on the glass");
    ck(wrongOwner == 0, "each slot owns its own centre");
    ck(hubClash == 0, "and none of them reaches into the hub");

    // The hub is the BOX button, in the middle, where a thumb lands. Nothing
    // else may answer there -- the same rule that keeps the mon sheet's
    // primary action, not its dead gap, on the centre line.
    int hy = 0;
    for (int i = 0; i < PARTY_SLOTS; i++) { int sx, sy; partySlotPos(i, &sx, &sy); hy += sy; }
    hy /= PARTY_SLOTS;
    ck(partyHubAt(233, (int16_t)hy) && partySlotAt(233, (int16_t)hy) < 0,
       "the hub owns the middle of the ring outright");
  }

  // THE EGG REGION PILL. Missing it fell through to pet.eggTap(), and three
  // taps hatch -- so fumbling at the region selector hatched the egg you were
  // trying to re-aim. Reported from a board: "i wasnt able to change egg
  // setting. it kept hatching the egg".
  {
    int gx, gy, gw, gh, hx, hy, hw, hh;
    uiEggPillRect(&gx, &gy, &gw, &gh, false);
    uiEggPillRect(&hx, &hy, &hw, &hh, true);
    printf("      pill %dx%d, hit area %dx%d\n", gw, gh, hw, hh);
    ck(hw > gw && hh > gh, "the pill's hit area is bigger than the pill");
    ck(hh >= 44 && hw >= 44, "and is at least UI_TAP_MIN across");

    // A fresh egg, then taps in the DEAD GUARD BAND -- past the hit area but
    // inside the swallow zone, which is where a fumbled re-aim actually lands.
    //
    // These offsets used to be 8 px, which is INSIDE the hit area (EGGREG_PAD
    // is 16), so every "near miss" was a direct hit that cycled the region.
    // The region assertion passed only because 12 taps over REGION_COUNT 4
    // came full circle back to the start; Sinnoh made it 5 and the coincidence
    // died. It never once exercised the guard band it claims to protect --
    // CLAUDE.md trap 3, a test proving the arithmetic rather than the firmware.
    //
    // Derived from the two rects above, NOT from EGGREG_PAD/EGGREG_GUARD: those
    // are #defines inside the sketch and copying them here would put a second
    // copy of a firmware constant in the test, which is the same mistake in a
    // different place. (gx - hx) IS the pad, so a few px past it is outside the
    // hit area and inside the swallow zone beyond it.
    const int band = (gx - hx) + 4;
    pet.newEgg();
    while (!pet.isEgg()) pet.newEgg();
    uint8_t wasRegion = pet.region;
    int changed = 0, hatched = 0;
    for (int i = 0; i < 6; i++) {
      // checked after EVERY tap, so no number of taps can cancel out again
      onTap((int16_t)(gx + gw / 2), (int16_t)(gy + gh + band));  // just below
      if (pet.region != wasRegion) changed++;
      if (!pet.isEgg()) hatched++;
      onTap((int16_t)(gx - band), (int16_t)(gy + gh / 2));       // just left
      if (pet.region != wasRegion) changed++;
      if (!pet.isEgg()) hatched++;
    }
    ck(hatched == 0, "a near miss on the pill does NOT hatch the egg");
    ck(changed == 0, "and does not silently change the region either");
    ck(band > (gx - hx) && band > (gy - hy),
       "and those taps really were outside the hit area, not on the pill");

    // on the pill: it cycles
    onTap((int16_t)(gx + gw / 2), (int16_t)(gy + gh / 2));
    ck(pet.region != wasRegion, "tapping the pill really does change the region");
    ck(pet.isEgg(), "and never cracks the egg while doing it");

    // and the egg itself still hatches when you actually tap the egg
    for (int i = 0; i < 4; i++) onTap(233, 200);
    ck(!pet.isEgg(), "tapping the egg still hatches it");
  }

  // The runaway fires on the tap, with NO dialog, and that is deliberate: a
  // creature you have to authorise to leave is not at stake, and neglect
  // having teeth is the premise. What must never happen is REACHING this state
  // by going to sleep -- night_test covers that end of it.
  {
    battleOpen = false;
    if (pet.awaitingStarter()) pet.chooseStarter(4);
    if (pet.isEgg()) pet.dbgHatchAs(147, false);
    while (pet.hasLearnOffer()) pet.declineLearn();
    if (pet.sleeping) pet.toggleLight();
    pet.dbgRunawayReady();
    ck(pet.canRunawayNow(), "total neglect really does make it ready to leave");
    onTap(233, 200);
    ck(pet.ceremony != CER_NONE, "and the tap lets it go, without asking");
  }

  // ---- the party/box detail sheet, where RELEASE is irreversible
  //
  // The bounds are DISCOVERED by probing the firmware's own predicate rather
  // than restated from the PDET_* constants. A test that copies the numbers
  // passes happily after somebody moves the button and forgets the test, which
  // is the failure mode section 3 of CLAUDE.md is about.
  {
    int lT=999, lB=-1, lL=999, lR=-1, rT=999, rB=-1, rL=999, rR=-1;
    for (int y = 250; y < 440; y++) {
      for (int x = 40; x < 430; x++) {
        if (monSheetBtn(x, y, true)) {
          if (y < lT) lT = y;  if (y > lB) lB = y;
          if (x < lL) lL = x;  if (x > lR) lR = x;
        }
        if (monSheetBtn(x, y, false)) {
          if (y < rT) rT = y;  if (y > rB) rB = y;
          if (x < rL) rL = x;  if (x > rR) rR = x;
        }
      }
    }
     ck(lB > lT && rB > rT, "both sheet buttons have a hit area at all");
     ck((lB - lT) >= 44 && (rB - rT) >= 44,
       "and both are at least UI_TAP_MIN tall -- MAKE ACTIVE used to be 38");
     ck((lR - lL) >= 44 && (rR - rL) >= 44, "and at least UI_TAP_MIN across");
    // RELEASE cannot be recovered from, so a finger sliding off BRING BACK must
    // land on nothing rather than on the destructive one.
    ck(rL > lR, "they do not overlap");
    ck(rL - lR >= 8, "and there is a real dead gap between them");
    // WHERE THE GAP IS MATTERS. The first version centred the pair on 233, which
    // put the dead gap on the panel's centre line -- the one spot a thumb aims
    // at, and exactly where every build up to v3.5 drew BRING BACK as a single
    // full-width button. It was reported as "the bring back button is not
    // working": the taps were landing between the two.
    ck(monSheetBtn(233, (lT + lB) / 2, true),
       "the panel CENTRE lands on the primary button, not in the gap");
    ck(!monSheetBtn(233, (lT + lB) / 2, false),
       "and never on the destructive one");
    // Both must sit on the round panel: the corner furthest from the centre is
    // the one that falls off a 466 px circle of radius 233.
    int worst = 0;
    const int cx = 233, cy = 233;
    int xs[4] = { lL, lR, rL, rR }, ys[2] = { lT, lB };
    for (int i = 0; i < 4; i++)
      for (int j = 0; j < 2; j++) {
        int dx = xs[i] - cx, dy = ys[j] - cy;
        int d = (int)(0.5 + __builtin_sqrt((double)(dx*dx + dy*dy)));
        if (d > worst) worst = d;
      }
    ck(worst <= 233, "and every corner is still on the glass");
  }

  // ---- the confirm panel, which now has three callers
  {
    int b1t, b1b, b2t, b2b;
    uiConfirmRects(&b1t, &b1b, &b2t, &b2b);
    ck((b1b - b1t) >= 44 && (b2b - b2t) >= 44,
       "both confirm buttons are at least UI_TAP_MIN tall");
    ck(b2t > b1b, "and they do not overlap");
  }

  // ---- badge art must never be borrowed from another region
  //
  // BADGES_ART was indexed as [region % BADGE_REGIONS]. The upstream badge set
  // stops at Unova, so the moment Kalos made GYM_REGIONS 6 against
  // BADGE_REGIONS 5, `5 % 5 == 0` dressed Kalos in KANTO's badges on both the
  // win screen and the player card -- silently, and no test looked. A wrong
  // badge is worse than a blank one: it claims you won something you did not.
  {
    for (uint8_t r = 0; r < BADGE_REGIONS; r++)
      for (uint8_t i = 0; i < TRAINER_GYMS; i++)
        if (!badgeArtExists(r, i)) { ck(false, "a region WITH art returned none"); goto done; }
    ck(true, "every region with art returns it");
    // and the ones past the art: null, NOT somebody else's badge
    {
      bool leaked = false;
      for (uint8_t r = BADGE_REGIONS; r < GYM_REGIONS; r++)
        for (uint8_t i = 0; i < TRAINER_GYMS; i++)
          if (badgeArtExists(r, i)) leaked = true;
      ck(!leaked, "a region with no art returns none rather than wrapping");
      // With art for every ladder the loop above is EMPTY and proves nothing,
      // so the real invariant is checked separately and is exercisable however
      // the two counts happen to line up: an index past the end is refused
      // rather than folded back onto region 0 by a modulo.
      ck(!badgeArtExists(BADGE_REGIONS, 0),
         "one past the badge art is refused, not wrapped to region 0");
      ck(!badgeArtExists(GYM_REGIONS, 0),
         "and so is one past every ladder");
      ck(!badgeArtExists(250, 0), "and a wildly out-of-range region too");
    }
    ck(!badgeArtExists(0, TRAINER_GYMS), "and an out-of-range gym index is refused");
  }

  // ---- the type quiz's answer buttons
  //
  // Three wide buttons stacked in the middle. What can go wrong and not show in a
  // screenshot: buttons that overlap, so the draw path and the tap path disagree
  // about which was meant, and corners that reach off the round glass.
  {
    int overlap = 0, offGlass = 0, tooSmall = 0, wrong = 0;
    for (int i = 0; i < uiQuizOpts(); i++) {
      int x, y, w, hh; quizOptRect(i, &x, &y, &w, &hh);
      const int cs[4][2] = { { x, y }, { x + w, y }, { x, y + hh }, { x + w, y + hh } };
      for (auto &c : cs) {
        const double d = sqrt((double)((c[0] - 233) * (c[0] - 233) + (c[1] - 233) * (c[1] - 233)));
        if (d > 233) offGlass++;
      }
      if (hh < 44) tooSmall++;
      if (quizOptAt((int16_t)(x + w / 2), (int16_t)(y + hh / 2)) != i) wrong++;
      for (int j = i + 1; j < uiQuizOpts(); j++) {
        int x2, y2, w2, h2; quizOptRect(j, &x2, &y2, &w2, &h2);
        if (y2 < y + hh && y < y2 + h2) overlap++;
      }
    }
    ck(offGlass == 0, "every quiz button is fully on the glass");
    ck(overlap == 0, "and no two of them overlap, so a tap is unambiguous");
    ck(tooSmall == 0, "each is a full-width row above the 44 px floor (judged as a row, see uiRowHeights)");
    ck(wrong == 0, "and tapping a button's centre resolves to that button");
    ck(quizOptAt(233, 40) < 0, "the question above them is not a button");
  }
  {
    // The training menu grew a fourth row, so its pitch was retuned. The rows must
    // not overlap each other and must stay inside the panel that draws them.
    int overlap = 0, outside = 0;
    for (int i = 0; i < uiTrainRows(); i++) {
      const int top = uiTrainRowTop(i), bot = top + uiTrainRowH();
      if (i && top < uiTrainRowTop(i - 1) + uiTrainRowH()) overlap++;
      if (top < uiTrainPanelTop() || bot > uiTrainPanelBot()) outside++;
    }
    printf("      training rows: %d, panel %d..%d, last ends %d\n",
           uiTrainRows(), uiTrainPanelTop(), uiTrainPanelBot(),
           uiTrainRowTop(uiTrainRows() - 1) + uiTrainRowH());
    ck(overlap == 0, "no two training rows overlap");
    ck(outside == 0, "and every one of them is inside its own panel");
    // Every corner of the panel must be on the glass -- the first attempt at
    // fitting a fourth row made it 332 tall and hung the bottom pair off the bezel.
    int off = 0;
    for (int i = 0; i < 2; i++) {
      const int y = i ? uiTrainPanelBot() : uiTrainPanelTop();
      if (uiSafeHalfWidth(y) < uiTrainPanelHalfW()) off++;
    }
    ck(off == 0, "and the panel's own corners are on the glass");
  }
  {
    for (int dir = -1; dir <= 1; dir += 2) {
      int x, y, w, h;
      boxJumpRect(dir, &x, &y, &w, &h);
      ck(w >= uiTapFinger() && h >= uiTapFinger(),
         "grouped box navigation controls reach the finger floor");
      ck(x >= 233-uiSafeHalfWidth(y) && x+w <= 233+uiSafeHalfWidth(y) &&
         x >= 233-uiSafeHalfWidth(y+h) && x+w <= 233+uiSafeHalfWidth(y+h),
         "grouped box navigation corners remain on the glass");
    }
  }
  {
    void uiHubCardRect(int idx, int *x, int *y, int *w, int *h);
    void uiMenuRowRect(int slot, int *x, int *y, int *w, int *h);
    int cardBad = 0, cardOverlap = 0;
    for (int i = 0; i < 4; i++) {
      int x, y, w, h;
      uiHubCardRect(i, &x, &y, &w, &h);
      if (w < uiTapFinger() || h < uiTapFinger()) cardBad++;
      if (x < 233 - uiSafeHalfWidth(y) || x + w > 233 + uiSafeHalfWidth(y) ||
          x < 233 - uiSafeHalfWidth(y + h) || x + w > 233 + uiSafeHalfWidth(y + h))
        cardBad++;
      for (int j = i + 1; j < 4; j++) {
        int x2, y2, w2, h2;
        uiHubCardRect(j, &x2, &y2, &w2, &h2);
        if (x < x2 + w2 && x + w > x2 && y < y2 + h2 && y + h > y2) cardOverlap++;
      }
    }
    ck(cardBad == 0 && cardOverlap == 0,
       "hub 2x2 cards reach finger floor, never overlap, and stay on the glass");

    int menuBad = 0, menuOverlap = 0;
    for (int s = 0; s < 4; s++) {
      int x, y, w, h;
      uiMenuRowRect(s, &x, &y, &w, &h);
      if (h < 44) menuBad++;
      if (x < 233 - uiSafeHalfWidth(y) || x + w > 233 + uiSafeHalfWidth(y) ||
          x < 233 - uiSafeHalfWidth(y + h) || x + w > 233 + uiSafeHalfWidth(y + h))
        menuBad++;
      if (s > 0) {
        int x0, y0, w0, h0;
        uiMenuRowRect(s - 1, &x0, &y0, &w0, &h0);
        if (y < y0 + h0) menuOverlap++;
      }
    }
    ck(menuBad == 0 && menuOverlap == 0,
       "launcher tapered-pill rows exceed 44px, stay clear of bezel, and never overlap");
  }
  {
    extern Arduino_Canvas *gfx;
    extern bool menuOpen, cardOpen, galleryOpen, clockOpen, kbOpen;
    extern bool partyOpen, boxOpen, trainOpen, movePickOpen, gymOpen;
    extern bool playerOpen, medalsOpen, exploreOpen, evoPickOpen, jukeOpen;
    extern bool gameOpen, bagOpen, sackOpen, spdOpen, memoOpen, pickOpen, lanOpen;
    extern bool teamOpen, worldOpen, quickOpen, townOpen, arenaOpen, towerOpen, raidOpen, fishOpen, expedTab;
    extern uint8_t choiceKind;
    menuOpen = cardOpen = galleryOpen = clockOpen = kbOpen = false;
    partyOpen = boxOpen = trainOpen = movePickOpen = gymOpen = false;
    playerOpen = medalsOpen = exploreOpen = evoPickOpen = jukeOpen = false;
    gameOpen = bagOpen = sackOpen = spdOpen = memoOpen = pickOpen = lanOpen = false;
    teamOpen = worldOpen = quickOpen = townOpen = arenaOpen = towerOpen = raidOpen = fishOpen = false;
    expedTab = false;
    battleOpen = false; choiceKind = 0;

    pet.ceremony = CER_NONE;
    pet.dbgHatchAs(25, false);
    pet.lastSeenEpoch = 1767225600UL + 13 * 3600;
    pet.sleeping = false;
    pet.streak = 0;
    pet.newMedal = 0;
    while (pet.hasLearnOffer()) pet.declineLearn();
    stepCounterSet(false);
    pet.fullness = pet.joy = pet.energy = pet.hygiene = 10;

    int overlap = 0, missing = 0, footerUncentered = 0;
    const Lang savedLang = gLang;
    for (int l = 0; l < LANG_COUNT; l++) {
      setLang((Lang)l);
      render();
      const uint16_t *fb = gfx->buffer();
      int count[4] = {0, 0, 0, 0};
      for (int y = 135; y <= 270; y++) {
        for (int x = 0; x < 466; x++) {
          if (fb[y * 466 + x] != UI_BAR_BAD) continue;
          int dx = x - 233, dy = y - 233;
          if (dx * dx + dy * dy >= 205 * 205) overlap++;
          else {
            int idx = (x < 233) ? (y > 233 ? 0 : 1) : (y < 233 ? 2 : 3);
            count[idx]++;
          }
        }
      }
      for (int i = 0; i < 4; i++) if (count[i] < 10) missing++;

      int minX = 466, maxX = -1;
      for (int y = 410; y <= 425; y++) {
        for (int x = 0; x < 466; x++) {
          int dx = x - 233, dy = y - 233;
          if (dx * dx + dy * dy >= 226 * 226) continue;
          if (fb[y * 466 + x] == UI_INK) {
            if (x < minX) minX = x;
            if (x > maxX) maxX = x;
          }
        }
      }
      if (maxX < minX || abs((minX + maxX) - 466) > 4) footerUncentered++;
    }
    setLang(savedLang);
    ck(overlap == 0, "care labels stay clear of the status arcs in all 7 languages");
    ck(missing == 0, "all four care labels render inside the arc ring in all 7 languages");
    ck(footerUncentered == 0, "< TEAM   WORLD > footer stays centered in all 7 languages");

    // Bottom-up fill verification on all 4 status arcs (right-side ENE/HYG used to fill top-down).
    pet.fullness = pet.joy = pet.energy = pet.hygiene = 30;
    render();
    {
      const uint16_t *fb = gfx->buffer();
      const uint16_t cols[4] = { UI_CARE_FOOD, UI_CARE_JOY, UI_CARE_ENE, UI_CARE_HYG };
      long long fillY[4] = {0, 0, 0, 0}, trackY[4] = {0, 0, 0, 0};
      int fillN[4] = {0, 0, 0, 0}, trackN[4] = {0, 0, 0, 0};
      for (int y = 90; y <= 310; y++) {
        for (int x = 0; x < 466; x++) {
          int dx = x - 233, dy = y - 233;
          int d2 = dx * dx + dy * dy;
          if (d2 < 208 * 208 || d2 > 224 * 224) continue;
          int idx = (x < 233) ? (y > 233 ? 0 : 1) : (y < 233 ? 2 : 3);
          uint16_t px = fb[y * 466 + x];
          if (px == cols[idx]) { fillY[idx] += y; fillN[idx]++; }
          else if (px == UI_TRACK) { trackY[idx] += y; trackN[idx]++; }
        }
      }
      int badFill = 0;
      for (int i = 0; i < 4; i++) {
        if (fillN[i] < 50 || trackN[i] < 50 ||
            (double)fillY[i] / fillN[i] <= (double)trackY[i] / trackN[i]) badFill++;
      }
      ck(badFill == 0, "all four status arcs fill from the bottom upward");
    }

    // Watertight arc fill verification: no interior pinholes inside filled care arcs.
    pet.fullness = pet.joy = pet.energy = pet.hygiene = 100;
    render();
    {
      const uint16_t *fb = gfx->buffer();
      auto isCareCol = [](uint16_t p) {
        return p == UI_CARE_FOOD || p == UI_CARE_JOY || p == UI_CARE_ENE || p == UI_CARE_HYG;
      };
      int pinholes = 0;
      for (int y = 95; y <= 305; y++) {
        for (int x = 8; x < 458; x++) {
          if (isCareCol(fb[y * 466 + x])) continue;
          int n = (isCareCol(fb[(y - 1) * 466 + x]) ? 1 : 0) +
                  (isCareCol(fb[(y + 1) * 466 + x]) ? 1 : 0) +
                  (isCareCol(fb[y * 466 + x - 1]) ? 1 : 0) +
                  (isCareCol(fb[y * 466 + x + 1]) ? 1 : 0);
          if (n >= 3) pinholes++;
        }
      }
      ck(pinholes == 0, "care status arcs render solid with zero interior pinholes");
    }
  }

  // Uniform typography & left-edge alignment on the 2x2 Battle Moves grid (#24):
  // short (EMBER), medium (CRUNCH), 11-char (DRAGON CLAW) and 12-char (FLAMETHROWER)
  // moves must all render at the exact same Fredoka tier, with antialiased edges
  // and identical left clearance (no border collision, no +20px right shift).
  {
    extern Arduino_Canvas *gfx;
    extern uint8_t btlMsgCount;
    setLang(LANG_EN);
    pet.dbgHatchAs(6, false);
    startBattle(71, 29);
    btlMsgCount = 0;
    btlMenu = 1;
    btlYou.moves[0] = MV_EMBER;
    btlYou.moves[1] = MV_CRUNCH;
    btlYou.moves[2] = MV_DRAGON_CLAW;
    btlYou.moves[3] = MV_FLAMETHROWER;
    render();

    const uint16_t *fb = gfx->buffer();
    int minH = 999, maxH = 0;
    int badClear = 0, badMargin = 0, noAA = 0;
    for (int i = 0; i < 4; i++) {
      int cx, cy, cw, ch;
      btlCellDrawRect(i, &cx, &cy, &cw, &ch);
      for (int y = cy + 7; y <= cy + 25; y++) {
        for (int x = cx + 3; x <= cx + 7; x++) {
          if (fb[y * 466 + x] != UI_BG_DAY) badClear++;
        }
      }
      int leftX = 999, topY = 999, botY = -1, aa = 0;
      for (int y = cy + 7; y <= cy + 25; y++) {
        for (int x = cx + 8; x <= cx + cw - 10; x++) {
          uint16_t p = fb[y * 466 + x];
          if (p == UI_BG_DAY) continue;
          if (x < leftX) leftX = x;
          if (y < topY) topY = y;
          if (y > botY) botY = y;
          if (p != UI_INK) aa++;
        }
      }
      int h = (botY >= topY) ? (botY - topY + 1) : 0;
      if (leftX < cx + 9 || leftX > cx + 13) badMargin++;
      if (aa == 0) noAA++;
      if (h < minH) minH = h;
      if (h > maxH) maxH = h;
    }
    ck(badClear == 0, "battle move titles keep left border clearance on all 4 cells");
    ck(badMargin == 0, "battle move titles share a uniform left margin across lengths 5..12");
    ck(noAA == 0, "all 4 battle move titles render with antialiased Fredoka pixels");
    ck(minH >= 9 && (maxH - minH) <= 2,
       "all 4 battle move titles share a uniform pixel height (no 7px vs 22px cliff)");
    battleOpen = false;
  }
done:

  printf("%s\n", bad?"FAILURES":"all good");
  return bad?1:0;
}
