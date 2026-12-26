#include "sdmon.h"
#include "pin_config.h"
#include "pet.h"   // gRegionArt, REGIONS -- the mask this narrows
#include "crc32.h"
#include "adpcm.h"
#include <FS.h>
#include <SD_MMC.h>

bool sdReady = false;
bool sdDirty = false;
bool sdArtDirty = false;
bool sdThumbsDirty = false;
uint32_t sdTransferAt = 0;
uint16_t sdTransferFiles = 0;
SdThumbs thumbs;

bool PmdMon::load(int16_t dexNum, bool shiny) {
  // int16_t, NOT uint8_t. The dex reached 386 and this did not follow, so
  // everything from 256 up wrapped into Kanto: MARSHTOMP (258) opened
  // p002.bin and drew an IVYSAUR. Same trap that caught DexEntry::evolvesTo
  // and TrainerMon::dex when the expansion landed.
  // DEX_COUNT, not 999: the emulator's twin was fixed and this was not, so
  // dex 1000-1025 never loaded on a board.
  if (dexNum < 1 || dexNum > DEX_COUNT) return false;
  unload();
  if (!sdReady) return false;

  char path[28];
  snprintf(path, sizeof(path), "/mons/p%s%03u.bin", shiny ? "s" : "", (unsigned)dexNum);
  File f = SD_MMC.open(path, FILE_READ);
  if (!f && shiny) {  // sin shiny PMD: usa el normal
    snprintf(path, sizeof(path), "/mons/p%03u.bin", (unsigned)dexNum);
    f = SD_MMC.open(path, FILE_READ);
  }
  if (!f) return false;

  uint32_t size = f.size();
  if (size < 7 || size > 3UL * 1024 * 1024) { f.close(); return false; }
  blob = (uint8_t *)ps_malloc(size);
  if (!blob || f.read(blob, size) != size || memcmp(blob, "TPK2", 4) != 0) {
    if (blob) { free(blob); blob = nullptr; }
    f.close();
    return false;
  }
  f.close();

  dex = dexNum;                  // what is actually in here, for the tests
  uint8_t nActs = blob[4];
  memcpy(&palCount, blob + 5, 2);
  if (palCount > 256 || (uint32_t)7 + palCount * 2 > size) { unload(); return false; }
  memcpy(pal, blob + 7, palCount * 2);

  const uint8_t *p = blob + 7 + palCount * 2;
  const uint8_t *end = blob + size;
  for (uint8_t i = 0; i < nActs && p + 4 <= end; i++) {
    uint8_t id = p[0], w = p[1], h = p[2], nf = p[3];
    p += 4;
    if (id >= PMD_NACTS || nf > 24) { unload(); return false; }
    // valida que ms[] y los datos del frame caben en el blob (archivo truncado)
    uint32_t bytes = (uint32_t)nf * 2 + (uint32_t)w * h * nf;
    if (w == 0 || h == 0 || nf == 0 || p + bytes > end) { unload(); return false; }
    PmdAct &a = acts[id];
    a.w = w;
    a.h = h;
    a.frames = nf;
    for (uint8_t k = 0; k < nf; k++) {
      a.ms[k] = p[0] | (p[1] << 8);
      p += 2;
    }
    a.data = p;
    p += (uint32_t)w * h * nf;
    // fila mas baja con contenido en cualquier frame: anclar por los pies
    uint8_t base = 1;
    for (uint8_t f = 0; f < nf; f++) {
      const uint8_t *fr = a.data + (uint32_t)f * w * h;
      for (int r = h - 1; r >= 0; r--) {
        bool any = false;
        for (int c = 0; c < w && !any; c++)
          if (fr[r * w + c] != 0xFF) any = true;
        if (any) { if (r + 1 > base) base = r + 1; break; }
      }
    }
    a.base = base;
  }
  loaded = true;
  Serial.printf("cargado %s (%u KB)\n", path, size / 1024);
  return true;
}

void PmdMon::unload() {
  if (blob) {
    free(blob);
    blob = nullptr;
  }
  for (auto &a : acts) {
    a.w = a.h = a.frames = a.base = 0;
    a.data = nullptr;
  }
  loaded = false;
}

bool SdThumbs::load() {
  if (!sdReady) return false;
  File f = SD_MMC.open("/mons/thumbs.bin", FILE_READ);
  if (!f) {
    Serial.println("sin thumbs.bin (galeria sin miniaturas)");
    return false;
  }
  uint32_t size = f.size();
  // A fresh buffer, so a reload that fails keeps the thumbnails already on screen.
  uint8_t *next = size >= 6 ? (uint8_t *)ps_malloc(size) : nullptr;
  if (!next || f.read(next, size) != size || memcmp(next, "TPTH", 4) != 0) {
    Serial.println("thumbs.bin invalido");
    if (next) free(next);
    f.close();
    return false;
  }
  f.close();
  free(data);
  data = next;
  memcpy(&count, data + 4, 2);
  loaded = true;
  Serial.printf("miniaturas cargadas: %u (%u KB)\n", count, size / 1024);
  return true;
}

const uint8_t *SdThumbs::get(int16_t dex) const {
  if (!loaded || dex < 1 || dex > count) return nullptr;
  uint32_t off;
  memcpy(&off, data + 6 + 4 * (dex - 1), 4);
  return data + off;
}

// Which regions actually have their sprite pack on the card.
//
// Three probes per region, not one: the realistic failure is a half-finished
// copy of a 100 MB pack, and a single probe would call that region present.
// Start, middle and end, so a copy that stopped partway fails the check.
//
// This NARROWS gRegionArt, which starts as everything. A board with no SD is
// therefore untouched and keeps today's behaviour, which is the documented
// requirement -- an empty game would be a worse answer than a graceful one.
void sdScanRegionArt(bool verbose) {
  if (!sdReady) return;                 // no card: leave every region enabled
  uint16_t mask = 0;
  for (uint8_t r = 0; r < REGION_COUNT; r++) {
    if (r == REGION_ALL) continue;      // derived from the others, never probed
    const RegionInfo &rg = REGIONS[r];
    bool all = true;
    for (int i = 0; i < 3 && all; i++) {
      int16_t probe = regionArtProbe(r, (uint8_t)i);
      if (!probe) { all = false; break; }
      char path[28];
      snprintf(path, sizeof(path), "/mons/p%03u.bin", (unsigned)probe);
      File f = SD_MMC.open(path, FILE_READ);
      if (!f) all = false; else f.close();
    }
    if (all) mask |= (uint16_t)(1u << r);
    if (verbose)
      Serial.printf("art: %-6s %s\n", rg.name, all ? "si" : "NO (falta el pack)");
  }
  gRegionArt = mask;
}

bool sdBegin(bool formatIfUnreadable) {
#ifdef TAMA_ESP_EMU_BOARD
  (void)formatIfUnreadable;
  sdReady = false;
  Serial.println("SD: esp-emu virtual no-card mode");
  return false;
#endif
  SD_MMC.setPins(SDMMC_CLK, SDMMC_CMD, SDMMC_DATA);
  sdReady = SD_MMC.begin("/sdcard", true /* modo 1-bit */, formatIfUnreadable);
  if (sdReady) {
    Serial.printf("SD montada: %llu MB\n", SD_MMC.cardSize() / (1024ULL * 1024ULL));
    SD_MMC.mkdir("/mons");
    SD_MMC.mkdir("/cries");
    sdScanRegionArt();
  } else {
    Serial.println(formatIfUnreadable
                       ? "SD: no card, or it could not be formatted"
                       : "SD: no card, or one this board cannot read (SD MOUNT FORMAT)");
  }
  return sdReady;
}

bool SdMon::load(int16_t dexNum, bool shiny) {
  if (dexNum < 1 || dexNum > DEX_COUNT) return false;
  unload();
  if (!sdReady) return false;

  char path[24];
  snprintf(path, sizeof(path), "/mons/%s%03u.bin", shiny ? "s" : "", (unsigned)dexNum);
  File f = SD_MMC.open(path, FILE_READ);
  if (!f && shiny) {  // sin variante shiny: usa la normal
    snprintf(path, sizeof(path), "/mons/%03u.bin", (unsigned)dexNum);
    f = SD_MMC.open(path, FILE_READ);
  }
  if (!f) {
    Serial.printf("no existe %s\n", path);
    return false;
  }

  char magic[4];
  uint16_t header[4];
  if (f.read((uint8_t *)magic, 4) != 4 || memcmp(magic, "TPK1", 4) != 0 ||
      f.read((uint8_t *)header, 8) != 8) {
    f.close();
    return false;
  }
  w = header[0];
  h = header[1];
  frames = header[2];
  frameMs = header[3];
  // acota dimensiones: evita size desbordado o absurdo con archivo corrupto
  if (f.read((uint8_t *)&palCount, 2) != 2 || palCount > 256 ||
      w == 0 || w > 256 || h == 0 || h > 256 || frames == 0 || frames > 64) {
    f.close();
    return false;
  }
  if (f.read((uint8_t *)pal, palCount * 2) != palCount * 2) {
    f.close();
    return false;
  }

  uint32_t size = (uint32_t)w * h * frames;
  data = (uint8_t *)ps_malloc(size);
  if (!data) {
    Serial.println("sin PSRAM para el sprite");
    f.close();
    return false;
  }
  uint32_t got = f.read(data, size);
  f.close();
  if (got != size) {
    Serial.printf("%s truncado (%u de %u)\n", path, got, size);
    unload();
    return false;
  }

  // zoom entero para que el bicho mida ~200 px de alto en pantalla
  scale = 200 / h;
  if (scale < 2) scale = 2;
  if (scale > 5) scale = 5;

  Serial.printf("cargado %s: %ux%u x%u frames @%ums, escala %u\n",
                path, w, h, frames, frameMs, scale);
  loaded = true;
  return true;
}

void SdMon::unload() {
  if (data) {
    free(data);
    data = nullptr;
  }
  loaded = false;
}

// ---------------------------------------------------------------------------
// Protocolo de carga por USB (para llenar la SD sin sacarla de la placa):
//   PUT <ruta> <bytes>\n  + datos crudos   -> "OK" ... "DONE"
//   SUM <ruta>\n                           -> "SUM <crc32> <bytes>" DONE, of the stored file
//   LS\n                                   -> listado de /mons
//   PACKS\n                                -> report each pack's state/version
//   PACK BEGIN <region>\n                  -> invalidate before copying
//   PACK COMMIT <region> <crc32>\n         -> record version after copying
//   SD MOUNT [FORMAT]\n                    -> mount a card; FORMAT one it cannot read
// Usar con tools/send_sd.py
// ---------------------------------------------------------------------------

static void packMarkerPath(uint8_t region, char *path, size_t cap) {
  if (region == PACK_CRIES_INDEX) snprintf(path, cap, "/cries/.pack-cries");
  else snprintf(path, cap, "/mons/.pack-%u", (unsigned)region);
}

static bool validPackRegion(int region) {
  return (region >= 0 && region < REGION_COUNT && region != REGION_ALL) ||
         region == PACK_CRIES_INDEX;
}

static bool anyCryOnCard() {
  if (SD_MMC.exists("/cries/c001.adp") || SD_MMC.exists("/cries/c025.adp")) return true;
  File dir = SD_MMC.open("/cries");
  if (!dir || !dir.isDirectory()) { if (dir) dir.close(); return false; }
  bool found = false;
  File e;
  while ((e = dir.openNextFile())) {
    const char *n = e.name();
    size_t nl = n ? strlen(n) : 0;
    bool isAdp = nl > 4 && !strcmp(n + nl - 4, ".adp");
    e.close();
    if (isAdp) { found = true; break; }
  }
  dir.close();
  return found;
}

static int8_t activePackRegion = -1;

static void invalidatePackMarker(uint8_t region) {
  // PACK BEGIN already removed the active region's marker, and only COMMIT recreates it.
  if (!validPackRegion(region) || region == activePackRegion) return;
  char marker[28];
  packMarkerPath(region, marker, sizeof(marker));
  SD_MMC.remove(marker);
}

static void invalidatePackForPath(const String &path) {
  const char *base = strrchr(path.c_str(), '/');
  base = base ? base + 1 : path.c_str();
  if (!strcmp(base, "thumbs.bin")) {
    if (validPackRegion(activePackRegion)) {
      invalidatePackMarker((uint8_t)activePackRegion);
    } else {
      for (uint8_t r = 0; r < REGION_COUNT; r++) invalidatePackMarker(r);
    }
    return;
  }
  if (*base == 'p') base += base[1] == 's' ? 2 : 1;
  int dex = 0;
  if (sscanf(base, "%4d", &dex) == 1 && dex > 0)
    invalidatePackMarker(regionOfDex((int16_t)dex));
}

bool sdLoadCry(int16_t dexNum, uint8_t **outBuf, uint32_t *outLen) {
  if (!sdReady || !outBuf || !outLen || dexNum < 1 || dexNum > DEX_COUNT) return false;
  char path[28];
  snprintf(path, sizeof(path), "/cries/c%03u.adp", (unsigned)dexNum);
  File f = SD_MMC.open(path, FILE_READ);
  if (!f) return false;
  uint32_t size = f.size();
  if (size < CRY_ADPCM_HDR || size > CRY_ADPCM_MAX) { f.close(); return false; }
  uint8_t *buf = (uint8_t *)ps_malloc(size);
  if (!buf) buf = (uint8_t *)malloc(size);
  if (!buf) { f.close(); return false; }
  size_t rd = f.read(buf, size);
  f.close();
  if (rd != size || !adpcmValidHeader(buf, size)) {
    free(buf);
    return false;
  }
  *outBuf = buf;
  *outLen = size;
  return true;
}

bool sdSerialCommand(const String &line) {
  if (line.startsWith("PUT ")) {
    int sp = line.lastIndexOf(' ');
    String path = line.substring(4, sp);
    uint32_t size = line.substring(sp + 1).toInt();
    if (!sdReady || size == 0 || size > 4 * 1024 * 1024) {
      Serial.println("ERR");
      return true;
    }
    if (!path.startsWith("/")) path = "/" + path;
    if (!sdTransferAt || millis() - sdTransferAt >= SD_TRANSFER_IDLE_MS) sdTransferFiles = 0;
    const bool isCry = path.startsWith("/cries/");
    if (isCry) {
      SD_MMC.mkdir("/cries");
      if (activePackRegion != PACK_CRIES_INDEX && SD_MMC.exists("/cries/.pack-cries"))
        SD_MMC.remove("/cries/.pack-cries");
    } else {
      invalidatePackForPath(path);
    }
    File f = SD_MMC.open(path, FILE_WRITE);
    if (!f) {
      Serial.println("ERR");
      return true;
    }
    Serial.println("OK");
    static uint8_t buf[2048];
    uint32_t remaining = size;
    Serial.setTimeout(5000);
    while (remaining > 0) {
      size_t want = remaining > sizeof(buf) ? sizeof(buf) : remaining;
      size_t n = Serial.readBytes(buf, want);
      if (n == 0) break;  // timeout
      if (f.write(buf, n) != n) break;
      remaining -= n;
      Serial.println("#");  // ack: listo para el siguiente bloque
    }
    f.close();
    Serial.setTimeout(1000);
    // Set, never cleared: during a transfer the reload waits, and a later failed PUT
    // must not cancel it.
    if (remaining == 0) {
      if (!isCry) {
        sdDirty = true;
        sdArtDirty = true;
      }
      sdTransferFiles++;
      if (path == "/mons/thumbs.bin") sdThumbsDirty = true;
    }
    sdTransferAt = millis();
    Serial.println(remaining == 0 ? "DONE" : "ERR");
    return true;
  } else if (line.startsWith("SUM ")) {
    // Read back off the card, so the installer can say what is ON it -- a failing or
    // counterfeit card accepts every write -- and skip a file that is already right.
    String path = line.substring(4);
    path.trim();
    if (!path.startsWith("/")) path = "/" + path;
    File f;
    if (sdReady) f = SD_MMC.open(path, FILE_READ);
    if (!f || f.isDirectory()) {
      if (f) f.close();
      Serial.println("ERR");
      return true;
    }
    static uint8_t buf[4096];
    uint32_t crc = 0, total = 0;
    size_t n;
    while ((n = f.read(buf, sizeof(buf))) > 0) {
      crc = crc32Update(crc, buf, n);
      total += n;
    }
    f.close();
    sdTransferAt = millis();   // checking the card is part of the transfer
    Serial.printf("SUM %08lx %lu\n", (unsigned long)crc, (unsigned long)total);
    Serial.println("DONE");
    return true;
  } else if (line == "SD MOUNT" || line == "SD MOUNT FORMAT") {
    // A card inserted after boot, or one that needs formatting. FORMAT never erases a
    // card that mounts; the installer sends it only once the player has agreed.
    SD_MMC.end();
    bool ok = sdBegin(line.endsWith(" FORMAT"));
    if (ok) {
      thumbs.load();
      sdDirty = true;
    }
    Serial.println(ok ? "DONE" : "ERR");
    return true;
  } else if (line == "PACKS") {
    activePackRegion = -1;
    if (!sdReady) {
      Serial.println("ERR");
      return true;
    }
    sdScanRegionArt(false);
    for (uint8_t r = 0; r < REGION_COUNT; r++) {
      if (r == REGION_ALL) continue;
      char path[28], crc[9] = {0};
      packMarkerPath(r, path, sizeof(path));
      File f = SD_MMC.open(path, FILE_READ);
      bool marked = f && f.size() == 8 && f.read((uint8_t *)crc, 8) == 8;
      if (f) f.close();
      const char *state = marked ? crc : ((gRegionArt & (1u << r)) ? "legacy" : "missing");
      Serial.printf("PACK %u %s\n", (unsigned)r, state);
    }
    {
      char path[28], crc[9] = {0};
      packMarkerPath(PACK_CRIES_INDEX, path, sizeof(path));
      File f = SD_MMC.open(path, FILE_READ);
      bool marked = f && f.size() == 8 && f.read((uint8_t *)crc, 8) == 8;
      if (f) f.close();
      const char *state = marked ? crc : (anyCryOnCard() ? "legacy" : "missing");
      Serial.printf("PACK %u %s\n", (unsigned)PACK_CRIES_INDEX, state);
    }
    Serial.println("DONE");
    return true;
  } else if (line.startsWith("PACK BEGIN ")) {
    int region = line.substring(11).toInt();
    if (!sdReady || !validPackRegion(region)) {
      Serial.println("ERR");
      return true;
    }
    if (region == PACK_CRIES_INDEX) SD_MMC.mkdir("/cries");
    char path[28];
    packMarkerPath((uint8_t)region, path, sizeof(path));
    if (SD_MMC.exists(path) && !SD_MMC.remove(path)) {
      Serial.println("ERR");
      return true;
    }
    activePackRegion = (int8_t)region;
    Serial.println("DONE");
    return true;
  } else if (line.startsWith("PACK COMMIT ")) {
    sdTransferAt = 0;   // the stream this pack arrived in is over, whatever happens next
    int region = -1;
    char crc[9] = {0}, extra = 0;
    int fields = sscanf(line.c_str() + 12, "%d %8s %c", &region, crc, &extra);
    bool validCrc = fields == 2 && strlen(crc) == 8;
    for (int i = 0; i < 8 && validCrc; i++) {
      char c = crc[i];
      validCrc = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                 (c >= 'A' && c <= 'F');
      if (c >= 'A' && c <= 'F') crc[i] = (char)(c - 'A' + 'a');
    }
    if (!sdReady || !validPackRegion(region) || !validCrc || activePackRegion != region) {
      Serial.println("ERR");
      return true;
    }
    bool present = false;
    if (region == PACK_CRIES_INDEX) {
      present = anyCryOnCard();
    } else {
      sdScanRegionArt(false);
      present = (gRegionArt & (1u << region)) != 0;
    }
    if (!present) {
      activePackRegion = -1;
      Serial.println("ERR");
      return true;
    }
    char path[28];
    packMarkerPath((uint8_t)region, path, sizeof(path));
    SD_MMC.remove(path);
    File f = SD_MMC.open(path, FILE_WRITE);
    bool written = f && f.write((const uint8_t *)crc, 8) == 8;
    if (f) f.close();
    activePackRegion = -1;
    Serial.println(written ? "DONE" : "ERR");
    return true;
  } else if (line == "LS") {
    File dir = SD_MMC.open("/mons");
    if (dir) {
      File e;
      while ((e = dir.openNextFile())) {
        Serial.printf("%s %u\n", e.name(), (uint32_t)e.size());
        e.close();
      }
      dir.close();
    }
    Serial.println("DONE");
    return true;
  }
  return false;
}
