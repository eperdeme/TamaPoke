#include "Arduino.h"
#include "Preferences.h"
// linked against the same core as every other suite, so it needs the same
// hardware stubs even though it only exercises the string and font tables
#ifndef TAMA_NATIVE_TEST
uint32_t g_seed = 1;
FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0;
volatile bool g_touchDown = false;
bool wasPressed = false;
uint32_t millis() { return 0; }
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }
void sfxPlay(uint8_t) {}
#endif
#include "i18n.h"
#include "moves.h"
#include "uifont.h"
#include <cstdio>
#include <cstring>

static int bad = 0;
static void ck(bool ok, const char *w) {
  printf("%s  %s\n", ok ? "PASS" : "FAIL", w);
  if (!ok) bad++;
}

int main() {
  // 1. Every generated Fredoka tier must reach full 4-bit coverage (15) in
  // stroke centers so exact-colour pixel checks and high-contrast ink work.
  int weakGlyphs = 0;
  for (uint8_t t = 0; t < UIT_COUNT; t++) {
    const UiFont &f = uiFontForTier(t);
    for (const char *p = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"; *p; p++) {
      const UiGlyph &g = f.g[*p - 32];
      uint8_t mx = 0;
      const int pxCount = (int)g.w * g.h;
      for (int i = 0; i < pxCount; i++) {
        uint8_t a = (f.bits[g.off + (i >> 1)] >> ((i & 1) ? 0 : 4)) & 15;
        if (a > mx) mx = a;
      }
      if (mx < 15) weakGlyphs++;
    }
  }
  ck(weakGlyphs == 0, "all 6 Fredoka font tiers reach full alpha=15 on A-Z and 0-9");

  // 2. Stat card labels must stay clear of the bar starting at x=132 in all 7 languages.
  const StrId ids[] = { S_VIN, S_STAT_ATK, S_STAT_DEF, S_STAT_SPE, S_STAT_VIT, S_STAT_WGT };
  const char *ln[] = { "ES", "EN", "FR", "DE", "IT", "PT", "NL" };
  int worst = 0, collisions = 0;
  for (int l = 0; l < LANG_COUNT; l++) {
    setLang((Lang)l);
    for (auto id : ids) {
      int w = 70 + uiTextWidth(UIT_TINY, T(id));
      if (w > 126) {
        printf("COLLIDES %s \"%s\" ends at x=%d (bar starts 132)\n", ln[l], T(id), w);
        collisions++;
      }
      if (w > worst) worst = w;
    }
  }
  printf("widest stat label ends at x=%d (UIT_TINY)\n", worst);
  ck(collisions == 0, "stat card labels clear the stat bar (x<=126) in all 7 languages");

  // 3. Battle move 2x2 grid (140 px inner width): 100% of English moves stay at UIT_TINY.
  int enBattleNonUniform = 0;
  for (int m = 1; m < MOVE_COUNT; m++) {
    if (uiPickTierToFit(UIT_TINY, UIT_MICRO, MOVE_TBL[m].name, 140) != UIT_TINY) {
      printf("BTL NON-UNIFORM EN move #%d \"%s\" width=%d\n",
             m, MOVE_TBL[m].name, uiTextWidth(UIT_TINY, MOVE_TBL[m].name));
      enBattleNonUniform++;
    }
  }
  ck(enBattleNonUniform == 0, "100% of English moves fit Battle 2x2 cells uniformly at UIT_TINY");

  // 4. Full-width Moves card & Move Picker rows (296 px inner width):
  // every English move stays at UIT_SMALL, and all 7 languages stay >= UIT_TINY.
  int enRowNonUniform = 0, i18nRowTooSmall = 0;
  for (int m = 1; m < MOVE_COUNT; m++) {
    if (uiPickTierToFit(UIT_SMALL, UIT_TINY, MOVE_TBL[m].name, 296) != UIT_SMALL)
      enRowNonUniform++;
  }
  for (int l = 0; l < LANG_COUNT; l++) {
    setLang((Lang)l);
    for (int m = 1; m < MOVE_COUNT; m++) {
      if (uiTextWidth(UIT_TINY, moveName((uint8_t)m)) > 296)
        i18nRowTooSmall++;
    }
  }
  setLang(LANG_EN);
  ck(enRowNonUniform == 0, "100% of English moves fit Moves/Picker rows uniformly at UIT_SMALL");
  ck(i18nRowTooSmall == 0, "all 7 languages x all moves fit Moves/Picker rows at >= UIT_TINY");

  return bad ? 1 : 0;
}
