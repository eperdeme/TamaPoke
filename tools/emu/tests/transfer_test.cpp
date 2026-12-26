// A sprite pack streaming in over USB puts the board in TRANSFER MODE: the game
// stops drawing and taking taps so the board spends its time on the card. What
// is pinned here is what makes that safe to have:
//
//   * a tap that opens the menu does nothing while files arrive -- and the same
//     tap works once they stop, so the first check cannot pass on a dead tap
//   * the per-file sprite reload, region rescan and thumbnail reload wait for the
//     stream to end, and then happen by themselves
//   * a fight is never taken over, because its render path pumps the link
//   * the real sdmon.cpp USB serial protocol (PACKS / PACK BEGIN / PUT / SUM /
//     PACK COMMIT) transfers binary payloads containing 0x0A bytes verbatim
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "sdmon.h"
#include "crc32.h"
#include <cstdio>
#include <cstring>
#include <chrono>
#include <deque>
#include <string>
#include <thread>
#include <vector>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

uint32_t g_seed=77; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false;
static std::deque<uint8_t> g_serialIn;
static size_t readScriptedBytes(uint8_t *dst, size_t want, unsigned long) {
  size_t got = 0;
  while (got < want && !g_serialIn.empty()) {
    dst[got++] = g_serialIn.front();
    g_serialIn.pop_front();
  }
  return got;
}
void FakeESP::restart(){exit(0);}
int FakeSerial::available(){
  for (uint8_t b : g_serialIn) if (b == '\n') return 1;
  return 0;
}
String FakeSerial::readStringUntil(char term){
  std::string s;
  while (!g_serialIn.empty()) {
    uint8_t b = g_serialIn.front();
    g_serialIn.pop_front();
    if ((char)b == term) break;
    s.push_back((char)b);
  }
  return String(s);
}
void setup(); void loop(); void render(); void handleSerial();
uint8_t uiCurrentScreen();
bool transferMode();
void startBattle(int16_t dex, uint8_t lvl);
void emuAdvanceMs(uint32_t ms);
void emuSetSpriteDir(const char *d);
void emuSetSdRoot(const char *root);
void emuSetSdMountable(bool ok);
extern const char *const SCREEN_NAME[];
extern Pet pet;
extern bool menuOpen, battleOpen;

static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w); if(!ok)bad++;}
static bool on(const char *name){ return !strcmp(SCREEN_NAME[uiCurrentScreen()], name); }

static void pump(int n){ for(int i=0;i<n;i++){ std::this_thread::sleep_for(std::chrono::milliseconds(30)); loop(); } }
static void tap(int x,int y){
  g_touchX=x; g_touchY=y; g_touchDown=true; emuFireInterrupt();
  pump(5);
  g_touchDown=false; emuFireInterrupt(); pump(3);
}
static void fileArrived(){ sdTransferAt = millis(); }

static std::string runSerialCmd(const std::string &cmd, const std::vector<uint8_t> &payload = {}) {
  g_serialIn.clear();
  for (char c : cmd) g_serialIn.push_back((uint8_t)c);
  g_serialIn.push_back((uint8_t)'\n');
  for (uint8_t b : payload) g_serialIn.push_back(b);
  const std::string path = "transfer-cap-" + std::to_string(getpid()) + ".log";
  int fd = open(path.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600);
  if (fd < 0) return "";
  fflush(stdout);
  int saved = dup(fileno(stdout));
  dup2(fd, fileno(stdout));
  handleSerial();
  fflush(stdout);
  dup2(saved, fileno(stdout));
  close(saved);
  lseek(fd, 0, SEEK_SET);
  std::string out;
  char buf[4096];
  ssize_t n;
  while ((n = read(fd, buf, sizeof(buf))) > 0) out.append(buf, (size_t)n);
  close(fd);
  unlink(path.c_str());
  return out;
}

static std::vector<uint8_t> slurpFile(const std::string &path) {
  std::vector<uint8_t> out;
  FILE *f = fopen(path.c_str(), "rb");
  if (!f) return out;
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (sz > 0) {
    out.resize((size_t)sz);
    size_t got = fread(out.data(), 1, (size_t)sz, f);
    out.resize(got);
  }
  fclose(f);
  return out;
}

static void rmTree(const std::string &dir) {
  std::string cmd = "rm -rf '" + dir + "'";
  (void)system(cmd.c_str());
}

int main(){
  Serial.onReadBytes = readScriptedBytes;
  setup();
  for(int i=0;i<4;i++) render();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(6,false);
  pet.ageMinutes = 60UL*40;
  while (pet.hasLearnOffer()) pet.declineLearn();
  pump(2);
  ck(!transferMode() && on("main"), "no transfer, no transfer screen");

  // ---- taps
  fileArrived();
  ck(transferMode() && on("transfer"), "a file arriving puts the transfer screen up");
  tap(233, 60);                                   // the name band opens the menu
  ck(!menuOpen, "a tap mid-transfer does nothing");
  sdTransferAt = 0;
  tap(233, 60);
  ck(menuOpen, "the same tap opens the menu once the transfer is over");
  menuOpen = false;
  pump(2);

  // ---- the work it defers
  const uint8_t *thumbsBefore = thumbs.data;
  fileArrived();
  sdDirty = sdArtDirty = sdThumbsDirty = true;
  pump(3);
  ck(sdDirty && sdArtDirty && sdThumbsDirty,
     "the sprite reload, region rescan and thumbnail reload wait while files arrive");
  emuAdvanceMs(SD_TRANSFER_IDLE_MS);
  pump(2);
  ck(!transferMode() && on("main"), "the mode ends by itself once the stream goes quiet");
  ck(!sdDirty && !sdArtDirty && !sdThumbsDirty, "and the reload, rescan and thumbnails it deferred run then");
  if (thumbsBefore) {
    ck(thumbs.loaded && thumbs.data != thumbsBefore, "the thumbnails really were read again");
    const uint8_t *kept = thumbs.data;
    emuSetSpriteDir("/nonexistent-tamapoke-sprites");
    ck(!thumbs.load() && thumbs.loaded && thumbs.data == kept,
       "and a reload that cannot read the file keeps the thumbnails already there");
    emuSetSpriteDir(SPRITE_DIR);
  } else {
    printf("      (no thumbs.bin in the sprite dir, so the reload had nothing to read)\n");
  }

  // ---- never over a fight
  startBattle(9, 50);
  fileArrived();
  ck(!transferMode() && on("battle"), "a fight is never taken over by a transfer");
  battleOpen = false;
  sdTransferAt = 0;

  // ---- real sdmon.cpp USB serial protocol (PACKS / PACK BEGIN / PUT / SUM / PACK COMMIT)
  {
    char tmpl[] = "/tmp/tamapoke-sdproto-XXXXXX";
    char *root = mkdtemp(tmpl);
    ck(root != nullptr, "created temp SD directory for sdmon protocol test");
    if (root) {
      std::string sdRoot = root;
      emuSetSdMountable(true);
      emuSetSdRoot(sdRoot.c_str());
      sdBegin(false);
      std::string packs0 = runSerialCmd("PACKS");
      ck(packs0.find("PACK 0 missing") != std::string::npos &&
         packs0.find("DONE") != std::string::npos,
         "PACKS reports Kanto missing on an empty SD card");

      std::string beginOut = runSerialCmd("PACK BEGIN 0");
      ck(beginOut.find("DONE") != std::string::npos, "PACK BEGIN 0 accepted");

      // Send the real 3 Kanto probe sprites + thumbs.bin; real TPK2 blobs contain 0x0A bytes.
      const char *kantoFiles[4] = { "p001.bin", "p076.bin", "p151.bin", "thumbs.bin" };
      bool allPutOk = true, sawNewline = false;
      std::string p001CrcExpected;
      size_t p001Size = 0;
      for (const char *name : kantoFiles) {
        std::vector<uint8_t> data = slurpFile(std::string(SPRITE_DIR) + "/" + name);
        if (data.empty()) { allPutOk = false; break; }
        for (uint8_t b : data) if (b == 0x0A) { sawNewline = true; break; }
        std::string cmd = std::string("PUT mons/") + name + " " + std::to_string(data.size());
        std::string res = runSerialCmd(cmd, data);
        if (res.find("OK") == std::string::npos ||
            res.find("#") == std::string::npos ||
            res.find("DONE") == std::string::npos) {
          allPutOk = false;
          printf("      PUT %s failed: %s\n", name, res.c_str());
        }
        if (!strcmp(name, "p001.bin")) {
          char crcBuf[16];
          snprintf(crcBuf, sizeof(crcBuf), "%08lx",
                   (unsigned long)crc32Update(0, data.data(), data.size()));
          p001CrcExpected = crcBuf;
          p001Size = data.size();
        }
      }
      ck(sawNewline && allPutOk, "PUT transfers real binary sprites (including 0x0A bytes) with OK/# acks/DONE");
      ck(transferMode(), "PUT engages transferMode() on the running firmware");

      char sumWant[64];
      snprintf(sumWant, sizeof(sumWant), "SUM %s %zu", p001CrcExpected.c_str(), p001Size);
      std::string sumOut = runSerialCmd("SUM mons/p001.bin");
      ck(sumOut.find(sumWant) != std::string::npos && sumOut.find("DONE") != std::string::npos,
         "SUM reads back the exact CRC-32 and byte length from the real SD file");

      std::string commitOut = runSerialCmd("PACK COMMIT 0 aabbccdd");
      ck(commitOut.find("DONE") != std::string::npos, "PACK COMMIT validates probes and records marker");
      std::string packs1 = runSerialCmd("PACKS");
      ck(packs1.find("PACK 0 aabbccdd") != std::string::npos,
         "PACKS reads back the committed Kanto marker");

      emuSetSpriteDir(SPRITE_DIR);
      rmTree(sdRoot);
    }
  }

  printf("%s\n", bad ? "FAILURES" : "transfer mode stands aside, and comes back");
  return bad ? 1 : 0;
}
