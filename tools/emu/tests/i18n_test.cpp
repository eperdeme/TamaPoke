// Checks the positional STRINGS table: a language row with too few entries is
// zero-padded by the compiler with no diagnostic, which silently shifts every
// string after the gap. Also enforces the ASCII-only rule (the bitmap font has
// no glyphs for accents).
#include "Arduino.h"
#include "Preferences.h"
// linked against the same core as every other suite, so it needs the same
// hardware stubs even though it only exercises the string table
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
#include "dex.h"
#include "types.h"
#include "items.h"
#include <cstdio>
#include <cstring>

// STRINGS is file-static, so go through the same accessor the firmware uses.
static const char *LANG[] = { "ES", "EN", "FR", "DE", "IT", "PT", "NL" };

int main() {
  int bad = 0;
  for (int l = 0; l < LANG_COUNT; l++)
    for (int s = 0; s < STR_COUNT; s++) {
      setLang((Lang)l);
      const char *v = T((StrId)s);
      if (!v) { printf("NULL  %s index %d\n", LANG[l], s); bad++; continue; }
      for (const unsigned char *p = (const unsigned char *)v; *p; p++)
        if (*p > 0x7F) { printf("NON-ASCII  %s index %d: \"%s\"\n", LANG[l], s, v); bad++; break; }
    }
  for (int l = 0; l < LANG_COUNT; l++) {
    int translated = 0;
    setLang((Lang)l);
    for (int move = 0; move < MOVE_COUNT; move++) {
      const char *value = moveName((uint8_t)move);
      if (!value) { printf("NULL MOVE  %s index %d\n", LANG[l], move); bad++; continue; }
      for (const unsigned char *p = (const unsigned char *)value; *p; p++)
        if (*p > 0x7F) { printf("NON-ASCII MOVE  %s index %d: \"%s\"\n", LANG[l], move, value); bad++; break; }
      if (move && strcmp(value, MOVE_TBL[move].name)) translated++;
      if (strlen(value) > 23) { printf("LONG MOVE  %s index %d: \"%s\"\n", LANG[l], move, value); bad++; }
    }
    if (l == LANG_EN && translated) { printf("EN move names drifted from MOVE_TBL\n"); bad++; }
    if (l != LANG_EN && !translated) { printf("%s move table silently fell back to English\n", LANG[l]); bad++; }
  }
  static const char *EMBER[LANG_COUNT] = {
    "ASCUAS", "EMBER", "FLAMMECHE", "GLUT", "BRACIERE", "BRASA", "GLOEDVONK"
  };
  for (int l = 0; l < LANG_COUNT; l++) {
    setLang((Lang)l);
    if (strcmp(moveName(MV_EMBER), EMBER[l])) {
      printf("MOVE ORDER  %s expected %s, got %s\n", LANG[l], EMBER[l], moveName(MV_EMBER));
      bad++;
    }
  }
  // Species names: all 7 languages x (DEX_COUNT + 1) entries
  for (int l = 0; l < LANG_COUNT; l++) {
    int diffs = 0;
    setLang((Lang)l);
    for (int d = 0; d <= DEX_COUNT; d++) {
      const char *value = speciesName((int16_t)d);
      if (!value || !value[0]) { printf("EMPTY SPECIES  %s dex %d\n", LANG[l], d); bad++; continue; }
      for (const unsigned char *p = (const unsigned char *)value; *p; p++)
        if (*p < 0x20 || *p > 0x7E) { printf("NON-ASCII SPECIES  %s dex %d: \"%s\"\n", LANG[l], d, value); bad++; break; }
      if (strlen(value) > 19) { printf("LONG SPECIES  %s dex %d: \"%s\"\n", LANG[l], d, value); bad++; }
      if (d >= 1 && strcmp(value, DEX_TBL[d].name)) diffs++;
    }
    if (l == LANG_EN && diffs) { printf("EN species names drifted from DEX_TBL (%d)\n", diffs); bad++; }
    if ((l == LANG_FR || l == LANG_DE) && diffs < 800) {
      printf("%s species table has too few localized names (%d)\n", LANG[l], diffs); bad++;
    }
    if ((l == LANG_ES || l == LANG_IT) && diffs < 15) {
      printf("%s species table missing Paradox/Type:Null names (%d)\n", LANG[l], diffs); bad++;
    }
  }
  struct SpeciesCheck { int16_t dex; Lang lang; const char *want; };
  static const SpeciesCheck SP_CHECKS[] = {
    { 1, LANG_FR, "BULBIZARRE" }, { 1, LANG_DE, "BISASAM" },
    { 4, LANG_FR, "SALAMECHE" },  { 4, LANG_DE, "GLUMANDA" },
    { 6, LANG_FR, "DRACAUFEU" },  { 6, LANG_DE, "GLURAK" },
    { 29, LANG_ES, "NIDORAN H" }, { 29, LANG_FR, "NIDORAN F" }, { 29, LANG_DE, "NIDORAN W" },
    { 133, LANG_FR, "EVOLI" },    { 133, LANG_DE, "EVOLI" },
    { 772, LANG_ES, "CODIGO CERO" }, { 772, LANG_FR, "TYPE:0" },
    { 772, LANG_IT, "TIPO ZERO" },   { 772, LANG_PT, "TIPO ZERO" },
  };
  for (const auto &sc : SP_CHECKS) {
    setLang(sc.lang);
    const char *got = speciesName(sc.dex);
    if (strcmp(got, sc.want)) {
      printf("SPECIES CHECK  %s #%d expected %s, got %s\n", LANG[sc.lang], sc.dex, sc.want, got);
      bad++;
    }
  }
  setLang(LANG_FR);
  if (strcmp(speciesName(0), "?") || strcmp(speciesName(-1), "?") || strcmp(speciesName(DEX_COUNT + 1), "?")) {
    printf("SPECIES BOUNDS check failed\n"); bad++;
  }
  if (strcmp(petDisplayName("COCO", 4), "COCO") || strcmp(petDisplayName("", 4), speciesName(4))) {
    printf("petDisplayName check failed\n"); bad++;
  }
  setLang(LANG_FR);
  setEnglishSpeciesNames(true);
  if (strcmp(speciesName(1), "BULBASAUR") || strcmp(speciesName(6), "CHARIZARD") ||
      strcmp(moveName(MV_EMBER), "FLAMMECHE") || strcmp(T(S_SETTINGS), "REGLAGES")) {
    printf("ENGLISH SPECIES OVERRIDE check failed: #1=%s #6=%s move=%s ui=%s\n",
           speciesName(1), speciesName(6), moveName(MV_EMBER), T(S_SETTINGS));
    bad++;
  }
  setEnglishSpeciesNames(false);
  if (strcmp(speciesName(1), "BULBIZARRE") || strcmp(speciesName(6), "DRACAUFEU")) {
    printf("ENGLISH SPECIES RESTORE check failed: #1=%s #6=%s\n", speciesName(1), speciesName(6));
    bad++;
  }

  // Type names: all 7 languages x TYPE_COUNT
  static const char *const EN_TYPES[TYPE_COUNT] = {
    "NORMAL", "FIRE", "WATER", "ELECTRIC", "GRASS", "ICE", "FIGHTING",
    "POISON", "GROUND", "FLYING", "PSYCHIC", "BUG", "ROCK", "GHOST",
    "DRAGON", "DARK", "STEEL", "FAIRY",
  };
  for (int l = 0; l < LANG_COUNT; l++) {
    int diffs = 0;
    setLang((Lang)l);
    for (int t = 0; t < TYPE_COUNT; t++) {
      const char *value = typeName((uint8_t)t);
      if (!value || !value[0]) { printf("EMPTY TYPE  %s index %d\n", LANG[l], t); bad++; continue; }
      for (const unsigned char *p = (const unsigned char *)value; *p; p++)
        if (*p < 0x20 || *p > 0x7E) { printf("NON-ASCII TYPE  %s index %d: \"%s\"\n", LANG[l], t, value); bad++; break; }
      if (strlen(value) > 12) { printf("LONG TYPE  %s index %d: \"%s\"\n", LANG[l], t, value); bad++; }
      if (strcmp(value, EN_TYPES[t])) diffs++;
    }
    if (l == LANG_EN && diffs) { printf("EN type names drifted (%d)\n", diffs); bad++; }
    if (l != LANG_EN && diffs < 8) { printf("%s type table has too few localized names (%d)\n", LANG[l], diffs); bad++; }
  }
  if (strcmp(typeName(T_NONE), "?")) { printf("TYPE BOUNDS check failed\n"); bad++; }

  // Item names: all 7 languages x ITEM_COUNT
  for (int l = 0; l < LANG_COUNT; l++) {
    int diffs = 0;
    setLang((Lang)l);
    for (int k = 0; k < ITEM_COUNT; k++) {
      const char *value = itemName((uint8_t)k);
      if (!value || !value[0]) { printf("EMPTY ITEM  %s index %d\n", LANG[l], k); bad++; continue; }
      for (const unsigned char *p = (const unsigned char *)value; *p; p++)
        if (*p < 0x20 || *p > 0x7E) { printf("NON-ASCII ITEM  %s index %d: \"%s\"\n", LANG[l], k, value); bad++; break; }
      if (strlen(value) > 14) { printf("LONG ITEM  %s index %d: \"%s\"\n", LANG[l], k, value); bad++; }
      if (k > ITEM_NONE && strcmp(value, ITEM_TBL[k].name)) diffs++;
    }
    if (l == LANG_EN && diffs) { printf("EN item names drifted from ITEM_TBL (%d)\n", diffs); bad++; }
    if (l != LANG_EN && diffs < 4) { printf("%s item table has too few localized names (%d)\n", LANG[l], diffs); bad++; }
  }
  if (strcmp(itemName(ITEM_NONE), "-") || strcmp(itemName(255), "-")) {
    printf("ITEM BOUNDS check failed\n"); bad++;
  }

  printf("%s: %d languages x %d strings + %d x %d move names + %d x %d species + %d x %d types + %d x %d items\n",
         bad ? "FAIL" : "PASS", LANG_COUNT, STR_COUNT, LANG_COUNT, MOVE_COUNT,
         LANG_COUNT, DEX_COUNT + 1, LANG_COUNT, TYPE_COUNT, LANG_COUNT, ITEM_COUNT);
  return bad ? 1 : 0;
}
