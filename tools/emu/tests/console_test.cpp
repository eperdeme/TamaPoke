// EXPORT and IMPORT as a player would actually use them: the hex really goes
// out through the console and really comes back in through it. save_test covers
// the blob; this covers the glue around it, which is where a paste breaks.
//
// The point of the format is that EXPORT prints the exact commands that restore
// it, so this test does literally nothing clever -- it feeds the output back in
// line for line.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "save.h"
#include "collection_store.h"
#include <cstdio>
#include <string>
#include <vector>
#include <unistd.h>
#include <fcntl.h>
uint32_t g_seed=3; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false;

// scripted console input
static std::vector<std::string> gIn;
static size_t gAt = 0;
int FakeSerial::available(){ return gAt < gIn.size() ? 1 : 0; }
String FakeSerial::readStringUntil(char){
  if (gAt >= gIn.size()) return String("");
  return String(gIn[gAt++].c_str());
}
static bool gRestarted = false;
void FakeESP::restart(){ emuRunShutdownHandlers(); gRestarted = true; }   // not exit(): the test continues

void setup(); void render(); void handleSerial();
extern bool saveInhibited;
// The emulator-only command gate. Set by main_sdl.cpp on a real emulator run;
// this test drives BOTH states, because the off state is the one that protects a
// board and is therefore the one worth proving.
extern bool gEmuDebug;
extern Pet pet;

static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w); if(!ok)bad++;}

// Runs the queued lines through the console with stdout captured, and returns
// everything it printed.
static std::string runConsole(const std::vector<std::string> &lines){
  gIn = lines; gAt = 0;
  const std::string path = "console-capture-" + std::to_string(getpid()) + ".log";
  int fd = open(path.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600);
  if (fd < 0) return "";
  fflush(stdout);
  int saved = dup(fileno(stdout));
  dup2(fd, fileno(stdout));
  while (gAt < gIn.size()) handleSerial();
  fflush(stdout);
  dup2(saved, fileno(stdout));
  close(saved);
  lseek(fd, 0, SEEK_SET);
  std::string out;
  char b[4096]; ssize_t n;
  while ((n = read(fd, b, sizeof(b))) > 0) out.append(b, (size_t)n);
  close(fd);
  remove(path.c_str());
  return out;
}

int main(){
  setup();
  for (int i=0;i<4;i++) render();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(59,false);
  pet.ageMinutes = 61UL*MINUTES_PER_LEVEL;
  pet.ivAtk=29; pet.ivHp=13;
  pet.badges = 0x0055;
  pet.streak = 8;
  for (int i=0;i<3;i++){ PartyMon m; m.dex=100+i; m.level=44+i;
    m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=17; party.replaceAt(i,m); }
  PartyMon last;
  last.dex = 1025; last.level = 88;
  party.box[BOX_SLOTS-1] = last;
  party.boxSave();
  pet.tunes |= (uint16_t)((1u << TUNE_PALLET) | (1u << TUNE_GYM));
  pet.setClock(1767225600UL + 3600);
  pet.setStepsToday(3456);
  runConsole({"STEPS OFF"});
  pet.renameTrainer("ASH");        // persists everything above

  // Model an append-only PartyMon growth without changing today's firmware
  // struct. The console must carry each >64 KB snapshot, not merely a transfer
  // whose two individually narrow fields happen to add up to more than 64 KB.
  {
    Preferences collection;
    bool expanded = collectionOpen(collection);
    for (const char *key : {"cbA", "cbB"}) {
      if (!expanded) break;
      std::vector<uint8_t> original(collection.getBytesLength(key));
      CollectionLayout layout;
      expanded = collection.getBytes(key, original.data(), original.size()) == original.size() &&
        collectionInspect(original.data(), original.size(), layout, PARTY_SLOTS, BOX_SLOTS, DEX_COUNT) &&
        layout.stride <= 56;
      if (!expanded) break;
      const size_t records = layout.partyCount + layout.boxCount;
      std::vector<uint8_t> future(COLLECTION_FIXED + 56 * records + CKPT_CRC, 0xA5);
      for (size_t i = 0; i < records; i++)
        memcpy(future.data() + COLLECTION_FIXED + 56 * i,
               original.data() + layout.offset + layout.stride * i, layout.stride);
      expanded = future.size() > UINT16_MAX &&
        collectionSeal(future.data(), future.size() - CKPT_CRC, 56, layout.partyCount,
                       layout.boxCount, layout.generation) == future.size() &&
        collection.putBytes(key, future.data(), future.size()) == future.size();
    }
    ck(expanded, "the console fixture contains individual future-stride checkpoints above 65535 bytes");
  }

  std::string out = runConsole({"EXPORT"});
  ck(out.find("# TamaPoke save") != std::string::npos, "EXPORT says what it is");
  // Optional cross-language evidence: this is the REAL console output, with
  // slot 1199 populated and >64 KB fields, not another backup implementation.
  if (const char *fixture = getenv("TAMA_SAVE_FIXTURE")) {
    FILE *file = fopen(fixture, "wb");
    bool written = file && fwrite(out.data(), 1, out.size(), file) == out.size();
    if (file) written = fclose(file) == 0 && written;
    ck(written, "the firmware-emitted expanded fixture was written for the browser test");
  }

  // every IMPORT line it printed, in order
  std::vector<std::string> back;
  size_t at = 0;
  while (at < out.size()) {
    size_t nl = out.find('\n', at);
    if (nl == std::string::npos) nl = out.size();
    std::string ln = out.substr(at, nl - at);
    if (ln.rfind("IMPORT", 0) == 0) back.push_back(ln);
    at = nl + 1;
  }
  ck(back.size() > 2, "and prints the save as a block of IMPORT commands");
  ck(back.back() == "IMPORT", "the last of which commits");
  printf("      (%u lines)\n", (unsigned)back.size());

  // --- wipe, then paste the block straight back
  pet.factoryReset();
  Pet gone; gone.begin();
  ck(strcmp(gone.trainerName,"ASH") != 0, "the wipe really took the save");

  gRestarted = false;
  saveInhibited = false;
  std::string res = runConsole(back);
    ck(res.find("IMPORT MORE") != std::string::npos,
      "each import chunk acknowledges browser flow control");
  ck(res.find("IMPORT OK") != std::string::npos, "pasting the block back is accepted");
  ck(gRestarted, "and it reboots, as a restore has to");
  saveInhibited = false;

  Pet p2; Party q2;
  p2.begin(); q2.begin();
  p2.setClock(1767225600UL + 7200);
  stepCounterLoad();
  ck(!strcmp(p2.trainerName,"ASH"), "the trainer name came back");
  ck(p2.speciesId==59 && p2.ageMinutes==61UL*MINUTES_PER_LEVEL,
     "so did the creature and its age");
  ck(p2.ivAtk==29 && p2.ivHp==13 && p2.badges==0x0055 && p2.streak==8,
     "and the IVs, badges and streak");
  ck(p2.tuneUnlocked(TUNE_PALLET) && p2.tuneUnlocked(TUNE_GYM),
     "and the jukebox unlocks survived EXPORT -> IMPORT");
  ck(p2.stepsToday() == 3456 && !gStepCounterEnabled,
     "and today's step count and stepen=0 setting survived EXPORT -> IMPORT");
  ck(q2.count()==3 && q2.slots[1].dex==101 && q2.slots[1].level==45,
     "and the party");
  ck(q2.box[BOX_SLOTS-1].dex == 1025 && q2.box[BOX_SLOTS-1].level == 88,
     "and the highest collection slot survives the real serial round trip");

  // --- dirty RAM must NOT overwrite a freshly imported backup via shutdown handler
  {
    pet.speciesId = 129;
    snprintf(pet.nick, sizeof(pet.nick), "%s", "STALE");
    pet.ageMinutes = 99UL * MINUTES_PER_LEVEL;
    pet.addSteps(25);  // marks pendingSave = true through public API
    ck(pet.savePending(), "dirty-RAM fixture actually has a pending save");
    saveInhibited = false;
    gRestarted = false;
    std::string rDirty = runConsole(back);
    ck(rDirty.find("IMPORT OK") != std::string::npos && gRestarted,
       "dirty-RAM IMPORT accepts backup and triggers restart");
    saveInhibited = false;
    Pet pDirty;
    pDirty.begin();
    ck(pDirty.speciesId == 59 && strcmp(pDirty.nick, "STALE") != 0 &&
       pDirty.ageMinutes == 61UL * MINUTES_PER_LEVEL,
       "shutdown handler does not overwrite freshly imported backup with stale RAM");
  }

  // --- a mistyped paste must not be applied
  {
    std::vector<std::string> mangled = back;
    // corrupt one hex digit in the middle of the block
    std::string &ln = mangled[mangled.size()/2];
    size_t k = ln.size()/2;
    ln[k] = (ln[k] == 'A') ? 'B' : 'A';
    gRestarted = false;
    std::string r2 = runConsole(mangled);
    ck(r2.find("IMPORT REJECTED") != std::string::npos,
       "a single mistyped digit is rejected");
    ck(!gRestarted, "and nothing reboots on a rejection");
    Pet p3; p3.begin();
    ck(!strcmp(p3.trainerName,"ASH"), "the save it was pasted over is untouched");
  }
  {
    // an odd number of digits is a truncated paste, not a valid blob
    gRestarted = false;
    std::string r3 = runConsole({"IMPORT 544B5053AB", "IMPORT 1", "IMPORT"});
    ck(r3.find("IMPORT ODD") != std::string::npos, "a half-copied line is caught");
    ck(!gRestarted, "and does not reboot either");
  }
  {
    // non-hex rubbish
    std::string r4 = runConsole({"IMPORT zzzz", "IMPORT"});
    ck(r4.find("IMPORT BAD") != std::string::npos, "so is a line that is not hex");
  }
  {
    std::string r5 = runConsole({"IMPORT"});
    ck(r5.find("IMPORT EMPTY") != std::string::npos,
       "committing nothing says so rather than wiping the save");
    Pet p4; p4.begin();
    ck(!strcmp(p4.trainerName,"ASH"), "and the save is still there");
  }

  // TR sets the training, and is bounded by the same IV ceiling the game is --
  // a debug command that could exceed trMaxFor() would let a test (or a curious
  // player) build a creature the balance table says cannot exist.
  {
    pet.ivAtk = 31; pet.ivDef = 8; pet.ivSpe = 31;
    pet.trAtk = pet.trDef = pet.trSpe = 0;
    std::string out = runConsole({"TR 100 100 100"});
    ck(pet.trAtk == pet.trMaxAtk(), "TR fills the training to the cap");
    ck(pet.trDef == pet.trMaxDef() && pet.trDef < 100,
       "and a low IV still gets its lower ceiling, not 100");
    ck(out.find("tr=") != std::string::npos, "and it reports what it set");
    runConsole({"TR 0"});
    ck(pet.trAtk == 0 && pet.trDef == 0 && pet.trSpe == 0,
       "one argument sets all three, so TR 0 clears them");
    Pet again; again.begin();
    ck(again.trAtk == 0, "and the change is persisted rather than lost on reload");

    // These used flushSave(), which is `if (pendingSave) save()` -- a no-op
    // unless the GAME had already marked itself dirty, so a console command
    // could set a value, print it back, and write nothing at all. IV never
    // even called that. Reload after each one, from a clean pendingSave.
    pet.flushSave();                       // make sure nothing is pending
    runConsole({"IV 31 31 31 31"});
    { Pet r; r.begin();
      ck(r.ivAtk == 31 && r.ivHp == 31, "IV survives a reload"); }
    pet.flushSave();
    runConsole({"TR 40 40 40"});
    { Pet r; r.begin();
      ck(r.trAtk == 40 && r.trSpe == 40, "TR survives a reload"); }
    pet.flushSave();
    runConsole({"MISS 3"});
    { Pet r; r.begin(); ck(r.careMistakes == 3, "MISS survives a reload"); }
    pet.flushSave();
    runConsole({"LVL 25"});
    { Pet r; r.begin(); ck(r.level() == 25, "LVL survives a reload"); }
    runConsole({"TR -5 999 20"});
    ck(pet.trAtk == 0 && pet.trDef == pet.trMaxDef() && pet.trSpe == 20,
       "nonsense arguments clamp instead of wrapping");
  }

  // The web installer labels a board from STATS and matches each line WHOLE, so
  // fw= has to stay off the board= line or every page already out there loses it.
  {
    std::string out = runConsole({"STATS"});
    bool board = false, fw = false;
    size_t at = 0;
    while (at < out.size()) {
      size_t nl = out.find('\n', at);
      if (nl == std::string::npos) nl = out.size();
      std::string ln = out.substr(at, nl - at);
      if (ln.rfind("board=", 0) == 0)
        board = ln.size() == 18 && ln.find_first_not_of("0123456789ABCDEF", 6) == std::string::npos;
      if (ln.rfind("fw=", 0) == 0)
        fw = ln.size() > 3 && ln.find_first_not_of("0123456789.", 3) == std::string::npos;
      at = nl + 1;
    }
    ck(board, "STATS prints board=<12 hex digits> on a line of its own");
    ck(fw, "and fw=<version> on another, for the installer's update check");
  }

  // ---- MAX: the fully-raised creature in one command, EMULATOR ONLY.
  //
  // Two halves matter equally. That it works, and that it is INERT when
  // gEmuDebug is false -- because the firmware compiles this branch (a runtime
  // flag, not a #ifdef, so both builds compile the same sources) and a board
  // must never honour it. A guard that is never tested in its OFF state is a
  // guard nobody has checked.
  {
    pet.flushSave();
    gEmuDebug = false;
    runConsole({"IV 8 8 8 8", "TR 0 0 0", "LVL 5"});
    const uint8_t lvlWas = pet.level();
    std::string off = runConsole({"MAX"});
    ck(pet.ivAtk == 8 && pet.level() == lvlWas,
       "MAX does nothing at all on a board, where gEmuDebug is false");
    ck(off.find("lvl=") == std::string::npos,
       "and prints nothing, so it cannot look like it worked");

    gEmuDebug = true;
    std::string on = runConsole({"MAX"});
    ck(pet.ivAtk == 31 && pet.ivDef == 31 && pet.ivSpe == 31 && pet.ivHp == 31,
       "in the emulator it rolls every IV to the ceiling");
    ck(pet.level() == MAX_LEVEL, "and takes the creature to the level cap");
    // The ORDER is the point: training is capped by trMaxFor(iv), so raising the
    // IVs has to happen first or the ceiling is computed against the old ones.
    ck(pet.trAtk == pet.trMaxAtk() && pet.trDef == pet.trMaxDef() &&
       pet.trSpe == pet.trMaxSpe(),
       "with training at the ceiling those IVs actually allow");
    ck(pet.careMistakes == 0, "and no care mistakes holding evolution back");
    ck(pet.moveCount() > 0, "it knows moves, rather than walking in empty-handed");
    ck(on.find("lvl=100") != std::string::npos, "and it reports what it did");
    // Same rule as its siblings above: a console command that changed something
    // must have WRITTEN it.
    { Pet r; r.begin();
      ck(r.ivAtk == 31 && r.level() == MAX_LEVEL, "MAX survives a reload"); }
  }

  // ---- Serial STEPS, MUSIC, TUNES commands
  {
    runConsole({"STEPS ON"});
    stepCounterLoad();
    ck(gStepCounterEnabled, "STEPS ON enables and persists stepen=1");

    pet.setClock(1767225600UL + 7200);
    std::string sout = runConsole({"STEPS 1234", "STEPS"});
    ck(sout.find("steps=1234") != std::string::npos && sout.find("enabled=1") != std::string::npos,
       "STEPS <n> and STEPS report updated step state");
    { Pet r; r.begin(); r.setClock(1767225600UL + 7200);
      ck(r.stepsToday() == 1234, "STEPS <n> persists across reload"); }

    std::string mout = runConsole({"MUSIC", "MUSIC 0", "MUSIC OFF"});
    ck(mout.find("playing ") != std::string::npos, "MUSIC 0 starts track playback");

    std::string tout = runConsole({"TUNES ALL", "TUNES"});
    ck(tout.find("OPEN") != std::string::npos && tout.find("locked") == std::string::npos,
       "TUNES ALL unlocks every jukebox track");
    { Pet r; r.begin();
      ck(r.tuneUnlocked(TUNE_PALLET) && r.tuneUnlocked(TUNE_ROUTE1),
         "TUNES ALL persists across reload"); }
  }

  printf("%s\n", bad?"FAILURES":"all good");
  return bad?1:0;
}
