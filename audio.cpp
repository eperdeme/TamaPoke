#include "audio.h"
#include "gbsynth.h"
#include "music.h"
#include "cry.h"   // per-species chirps, synthesised rather than sampled
#include "adpcm.h" // sampled microSD cry decoder (TCRY 16 kHz IMA-ADPCM)
#include "cry_gb.h" // Gen 1-2 authentic Game Boy cries (cries.h)
#include "sdmon.h"
#include "pin_config.h"
#include <Arduino.h>
#include <Wire.h>
#include <ESP_I2S.h>
#include <Preferences.h>

// ---------------------------------------------------------------------------
// Audio del TamaPoke: códec ES8311 (DAC -> amplificador PA -> altavoz) por I2S.
// Init del ES8311 portado del driver oficial de Espressif (esp-bsp), fijado a
// MCLK=4.096MHz (256*fs), 16kHz, 16-bit, esclavo I2S. Los efectos son tonos
// cuadrados (estilo Game Boy) sintetizados en una tarea aparte para no
// bloquear el loop de juego.
// ---------------------------------------------------------------------------

#define ES8311_ADDR 0x18
#define SAMPLE_RATE 16000

static I2SClass i2s;
static bool gReady = false;
static bool gOn = true;
static QueueHandle_t gQ = nullptr;

// WHAT GOES ON THE EFFECT QUEUE.
//
// It used to be a bare uint8_t, which is exactly one byte too few to say WHICH
// species is speaking -- so a per-species chirp had nowhere to put its dex number.
// Widening the element is private to this file: sfxPlay() keeps its signature and
// every one of its ~200 call sites is untouched.
//
// `dex` is meaningless unless kind == AUD_CRY, and the task never reads it
// otherwise. A struct rather than two queues, so an effect and a cry cannot
// overtake one another -- they are the same kind of interruption and belong in
// one ordered line.
enum : uint8_t { AUD_SFX = 0, AUD_CRY };
struct AudioReq {
  uint8_t kind;
  uint8_t sfx;
  int16_t dex;
  uint8_t *pcm;
  uint32_t pcmLen;
};

// ---- I2C del códec ----
static bool esW(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(ES8311_ADDR);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}
static uint8_t esR(uint8_t reg) {
  Wire.beginTransmission(ES8311_ADDR);
  Wire.write(reg);
  Wire.endTransmission(false);
  Wire.requestFrom(ES8311_ADDR, 1);
  return Wire.available() ? Wire.read() : 0;
}

// Secuencia de init VERIFICADA EN ESTA PLACA (proyecto PlaneRadar2.0, misma
// Waveshare 1.75). Clave: reloj DERIVADO DEL BCLK (reg01=0xBF, sin MCLK externo)
// y referencia interna que alimenta el DAC (reg44=0x58); sin esos dos el codec
// respondia por I2C pero no salia audio. 16kHz, 16-bit, esclavo I2S.
static bool es8311Init() {
  Wire.beginTransmission(ES8311_ADDR);
  if (Wire.endTransmission() != 0) return false;

  // open()
  esW(0x0D, 0xFA); esW(0x44, 0x08); esW(0x44, 0x08);  // power up + quirk de 1a escritura
  esW(0x01, 0x30); esW(0x02, 0x00); esW(0x03, 0x10); esW(0x16, 0x24);
  esW(0x04, 0x10); esW(0x05, 0x00); esW(0x0B, 0x00); esW(0x0C, 0x00);
  esW(0x10, 0x1F); esW(0x11, 0x7F);
  esW(0x00, 0x80); esW(0x00, 0x80);                   // reset clock, esclavo
  esW(0x01, 0xBF);                                    // clk src = BCLK (sin MCLK externo)
  { uint8_t r = esR(0x06); r &= ~0x20; esW(0x06, r); }  // SCLK no invertido
  esW(0x13, 0x10); esW(0x1B, 0x0A); esW(0x1C, 0x6A);
  esW(0x44, 0x58);                                    // referencia interna -> alimenta el DAC

  // config_sample(): BCLK*8 = DIG_MCLK
  esW(0x02, 0x18); esW(0x05, 0x00); esW(0x03, 0x10); esW(0x04, 0x20);
  { uint8_t r = esR(0x07); r &= 0xC0; esW(0x07, r); }
  esW(0x08, 0xFF);
  { uint8_t r = esR(0x06); r &= 0xE0; r |= 0x03; esW(0x06, r); }  // bclk_div=4

  // formato I2S 16-bit
  esW(0x09, 0x0C); esW(0x0A, 0x0C);

  // start() DAC esclavo
  esW(0x00, 0x80); esW(0x01, 0xBF); esW(0x09, 0x0C); esW(0x0A, 0x0C);
  esW(0x17, 0xBF); esW(0x0E, 0x02); esW(0x12, 0x00); esW(0x14, 0x1A);
  esW(0x0D, 0x01); esW(0x15, 0x40); esW(0x37, 0x08); esW(0x45, 0x00);

  // volumen + unmute
  esW(0x32, 0xBF);                                    // volumen DAC ~0 dB
  { uint8_t r = esR(0x31); r &= 0x9F; esW(0x31, r); }  // unmute
  return true;
}

// ---- sintetizador de tono cuadrado ----
struct Note { uint16_t f, ms; };

static const Note N_TAP[]    = {{880, 35}};
static const Note N_EAT[]    = {{660, 45}, {0, 12}, {660, 45}};
static const Note N_PLAY[]   = {{784, 45}, {988, 60}};
static const Note N_HEART[]  = {{1047, 55}, {1319, 90}};
static const Note N_HATCH[]  = {{523, 80}, {659, 80}, {784, 110}, {1047, 170}};
static const Note N_EVOLVE[] = {{523, 80}, {659, 80}, {784, 80}, {1047, 90}, {1319, 230}};
static const Note N_MEDAL[]  = {{784, 70}, {0, 25}, {784, 70}, {0, 25}, {1047, 200}};
static const Note N_DENY[]   = {{300, 110}, {200, 170}};
static const Note N_BYE[]    = {{784, 150}, {659, 150}, {523, 280}};
static const Note N_LEVEL[]  = {{784, 70}, {1047, 130}};

struct SfxDef { const Note *n; uint8_t len; };
// battle cues, deliberately short: they land between turns, not over them
static const Note N_HIT[]    = { {180, 40}, {120, 50} };
static const Note N_BEAM[]   = { {880, 30}, {1180, 30}, {1560, 60} };
static const Note N_STATUS[] = { {440, 60}, {370, 60}, {330, 90} };
static const Note N_SUPER[]  = { {1200, 40}, {1600, 40}, {2000, 80} };
static const Note N_FAINT[]  = { {520, 90}, {400, 110}, {300, 140}, {200, 200} };
static const Note N_VICTORY[] = { {784, 120}, {784, 120}, {784, 120}, {1047, 320},
                                  {880, 140}, {1047, 420} };

static const SfxDef SFX[SFX_COUNT] = {
  {N_TAP, 1}, {N_EAT, 3}, {N_PLAY, 2}, {N_HEART, 2}, {N_HATCH, 4},
  {N_EVOLVE, 5}, {N_MEDAL, 5}, {N_DENY, 2}, {N_BYE, 3}, {N_LEVEL, 2},
  {N_HIT, 2}, {N_BEAM, 3}, {N_STATUS, 3}, {N_SUPER, 3}, {N_FAINT, 4},
  {N_VICTORY, 6},
};

// A loop, not a one-shot: the task walks it and starts over.
static const Note M_BATTLE[] = {
  {392, 150}, {523, 150}, {659, 150}, {523, 150},
  {440, 150}, {587, 150}, {698, 150}, {587, 150},
  {392, 150}, {523, 150}, {659, 200}, {0, 100},
  {659, 120}, {587, 120}, {523, 120}, {440, 240}, {0, 160},
};
static const Note M_VICTORY[] = {
  {784, 140}, {880, 140}, {988, 140}, {1047, 420}, {0, 200},
};
struct TuneDef { const Note *n; uint8_t len; bool loop; };
static const TuneDef MUSIC[] = {
  { nullptr, 0, false },
  { M_BATTLE, 17, true },
  { M_VICTORY, 5, false },
};
static volatile uint8_t gMusic = MUS_NONE;
// gMusic values from here up are MUSIC_TBL[gMusic - MUS_TRACK0]
static const uint8_t MUS_TRACK0 = 16;
static volatile uint8_t gVol = 7;

static int16_t buf[256 * 2];  // estéreo intercalado (L=R)
static int16_t mono[256];
static GbSynth gSyn;
#ifdef TAMA_ESP_EMU_BOARD
static volatile uint32_t gEmuAudioSamples = 0;
uint32_t emuBoardAudioSamples() { return gEmuAudioSamples; }
#endif

// The SFX tables are written in Hz; the synth speaks the Game Boy's frequency
// register. Converting here means the cues did not have to be rewritten.
static uint16_t hzToGb(uint16_t hz) {
  if (!hz) return 0;
  int32_t f = 2048 - (int32_t)(131072u / hz);
  return (f < 0 || f > 2047) ? 0 : (uint16_t)f;
}

// reproduce un tono (o silencio si f==0) con rampa de ataque/caida anti-click
static void playTone(uint16_t f, uint16_t ms) {
  if (!gVol) { delay(ms); return; }   // muted: keep the timing, make no sound
  int total = SAMPLE_RATE * ms / 1000;
  int half = f ? (SAMPLE_RATE / (2 * f)) : 0;  // medio periodo en muestras
  const int16_t amp = (int16_t)(500 * (gVol > 10 ? 10 : gVol));  // 0..5000
  int phase = 0, done = 0;
  bool high = true;
  while (done < total) {
    int n = total - done; if (n > 256) n = 256;
    for (int i = 0; i < n; i++) {
      int16_t s = 0;
      if (f) {
        s = high ? amp : -amp;
        int idx = done + i;
        if (idx < 64) s = (int16_t)(s * idx / 64);                 // ataque
        else if (idx > total - 96) s = (int16_t)(s * (total - idx) / 96);  // caida
        if (++phase >= half) { phase = 0; high = !high; }
      }
      buf[i * 2] = s; buf[i * 2 + 1] = s;
    }
#ifdef TAMA_ESP_EMU_BOARD
    gEmuAudioSamples += (uint32_t)n;
#else
    i2s.write((uint8_t *)buf, n * 4);
#endif
    done += n;
  }
#ifdef TAMA_ESP_EMU_BOARD
  vTaskDelay(pdMS_TO_TICKS(ms ? ms : 1));
#endif
}

// Renders `ms` of audio and pushes it to the codec. Everything sounds through
// here now -- there is no separate "play a tone" path any more, which is what
// lets music keep going while an effect cuts across it.
static void pump(uint32_t ms) {
  uint32_t left = (uint32_t)((uint64_t)ms * GB_RATE / 1000);
  while (left) {
    size_t n = left > 256 ? 256 : left;
    gSyn.render(mono, n, gVol);
    for (size_t i = 0; i < n; i++) { buf[i * 2] = mono[i]; buf[i * 2 + 1] = mono[i]; }
#ifdef TAMA_ESP_EMU_BOARD
    gEmuAudioSamples += (uint32_t)n;
#else
    i2s.write((uint8_t *)buf, n * 4);
#endif
    left -= n;
  }
#ifdef TAMA_ESP_EMU_BOARD
  vTaskDelay(pdMS_TO_TICKS(ms ? ms : 1));
#endif
}

static void audioTask(void *) {
  AudioReq req;
  // where each music channel has got to, and when its current note ends
  uint16_t mi1 = 0, mi2 = 0;
  uint32_t at1 = 0, at2 = 0, clock = 0;
  uint8_t playing = MUS_NONE;
  bool ampOn = false;
  // GPIO-only PA gating on Core 0 (never touch Wire/I2C from audioTask): keep the
  // amp off at master volume 0 even while pumping silent timing samples.
  auto syncAmp = [&](bool active) {
    bool want = active && gOn && gReady && gVol > 0;
    if (want && !ampOn) { digitalWrite(PA, HIGH); delay(6); ampOn = true; }
    else if (!want && ampOn) { digitalWrite(PA, LOW); ampOn = false; }
  };

  for (;;) {
    uint8_t m = gMusic;
    bool wantAudio = (m != MUS_NONE) || gSyn.busy();
    if (!gOn || !gReady) { gSyn.allOff(); m = MUS_NONE; wantAudio = false; }
    if (!wantAudio) syncAmp(false);

    // An effect always wins the melody voice. With three voices a cue that
    // mixed politely underneath would just be mud; cutting through is both
    // simpler and the right priority.
    if (xQueueReceive(gQ, &req, wantAudio ? 0 : pdMS_TO_TICKS(40)) == pdTRUE) {
      if (gOn && gReady && req.kind == AUD_CRY) {
        if (req.pcm && req.pcmLen >= CRY_ADPCM_HDR) {
          AdpcmDec dec;
          if (dec.init(req.pcm, req.pcmLen)) {
            syncAmp(true);
            while (gOn && !dec.done()) {
              size_t n = dec.decode(mono, 256, gVol);
              if (!n) break;
              for (size_t i = 0; i < n; i++) { buf[i * 2] = mono[i]; buf[i * 2 + 1] = mono[i]; }
#ifdef TAMA_ESP_EMU_BOARD
              gEmuAudioSamples += (uint32_t)n;
              vTaskDelay(pdMS_TO_TICKS(8));
#else
              i2s.write((uint8_t *)buf, n * 4);
#endif
            }
          }
          free(req.pcm);
        } else {
          if (req.pcm) free(req.pcm);
          if (gbCryHas(req.dex)) {
            gSyn.allOff();
            GbCryPlayer gb;
            if (gb.begin(req.dex)) {
              syncAmp(true);
              uint32_t ms;
              while (gOn && (ms = gb.step(gSyn)) != 0) {
                while (gOn && ms) {
                  uint32_t chunk = ms > 60 ? 60 : ms;
                  syncAmp(true);
                  pump(chunk);
                  ms -= chunk;
                }
              }
            }
            gSyn.allOff();
          } else {
            // Procedural chirp fallback from DEX_TBL (see cry.h).
            CryNote cn[CRY_NOTES];
            const uint8_t n = crySynth(req.dex, cn);
            if (n) {
              syncAmp(true);
              for (uint8_t i = 0; i < n; i++) {
                syncAmp(true);
                if (cn[i].noise)
                  gSyn.noise(cn[i].vol, cn[i].envDir, cn[i].envPeriod, cn[i].ms,
                             cn[i].noisePeriod);
                else
                  gSyn.note(0, cn[i].gbFreq, cn[i].duty, cn[i].vol, cn[i].envDir,
                            cn[i].envPeriod, cn[i].ms);
                pump(cn[i].ms);
              }
            }
          }
        }
      } else {
        if (req.pcm) free(req.pcm);
        if (gOn && gReady && req.kind == AUD_SFX && req.sfx < SFX_COUNT) {
          syncAmp(true);
          const SfxDef &d = SFX[req.sfx];
          for (uint8_t i = 0; i < d.len; i++) {
            syncAmp(true);
            uint16_t f = hzToGb(d.n[i].f);
            // percussion for the impact cues, a pulse for everything else
            if (req.sfx == SFX_HIT || req.sfx == SFX_FAINT)
              gSyn.noise(13, -1, 2, d.n[i].ms, (uint16_t)(4 + i * 4));
            else if (f)
              gSyn.note(0, f, 1, 14, -1, 4, d.n[i].ms);
            else
              gSyn.silence(0);
            pump(d.n[i].ms);
          }
        }
      }
      continue;
    }

    if (m == MUS_NONE) {
      gSyn.allOff();
      if (ampOn && !gSyn.busy()) { digitalWrite(PA, LOW); ampOn = false; }
      playing = MUS_NONE; mi1 = mi2 = 0; at1 = at2 = clock = 0;
      continue;
    }

    if (m != playing) { playing = m; mi1 = mi2 = 0; at1 = at2 = clock = 0; }
    syncAmp(true);

    // 0 = the gym leader battle, 3 = the victory fanfare. Anything from
    // MUS_TRACK0 up is a jukebox track.
    const MusicTrack &t = MUSIC_TBL[(m >= MUS_TRACK0) ? (m - MUS_TRACK0)
                                    : (m == MUS_VICTORY) ? 3 : 0];
    // start whichever channel is due; each loops back past its own intro
    if (clock >= at1) {
      if (mi1 >= t.n1) {                       // loop, or stop a one-shot
        if (m == MUS_VICTORY) { gMusic = MUS_NONE; continue; }
        mi1 = t.loop1; at1 = clock;
      }
      const MusicNote &n = t.ch1[mi1++];
      if (n.freq) gSyn.note(0, n.freq, n.duty, n.vol, n.envDir, n.envPeriod, n.ms);
      else gSyn.silence(0);
      at1 = clock + n.ms;
    }
    if (clock >= at2) {
      if (mi2 >= t.n2) { mi2 = t.loop2; at2 = clock; }
      const MusicNote &n = t.ch2[mi2++];
      if (n.freq) gSyn.note(1, n.freq, n.duty, n.vol, n.envDir, n.envPeriod, n.ms);
      else gSyn.silence(1);
      at2 = clock + n.ms;
    }
    uint32_t next = (at1 < at2) ? at1 : at2;
    if (next <= clock) next = clock + 5;
    uint32_t step = next - clock;
    if (step > 60) step = 60;                  // stay responsive to an effect
    pump(step);
    clock += step;
  }
}

void audioMusic(uint8_t id) { gMusic = (id < 3) ? id : MUS_NONE; }

void audioPlayTrack(uint8_t track) {
  gMusic = (track < MUSIC_TRACKS) ? (uint8_t)(MUS_TRACK0 + track) : MUS_NONE;
}
uint8_t audioTrackCount() { return MUSIC_TRACKS; }
uint8_t audioCurrentTrack() {
  uint8_t m = gMusic;
  return (m >= MUS_TRACK0 && m < MUS_TRACK0 + MUSIC_TRACKS) ? (uint8_t)(m - MUS_TRACK0) : 0xFF;
}
const char *audioTrackName(uint8_t track) {
  return (track < MUSIC_TRACKS) ? MUSIC_TBL[track].name : "";
}

void audioSetVolume(uint8_t v) {
  gVol = v > 10 ? 10 : v;
  Preferences p;
  p.begin("tamapoke", false);
  p.putUChar("vol", gVol);
  p.end();
}
uint8_t audioVolume() { return gVol; }

void audioBegin() {
  // I2S primero: arranca el MCLK que necesita el códec para engancharse
  pinMode(PA, OUTPUT);
  digitalWrite(PA, LOW);   // amp apagado; la tarea lo enciende al reproducir

#ifndef TAMA_ESP_EMU_BOARD
  i2s.setPins(I2S_BCK_IO, I2S_WS_IO, I2S_DO_IO, I2S_DI_IO, I2S_MCK_IO);
  if (!i2s.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT,
                 I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH)) {
    Serial.println("I2S begin fallo");
    return;
  }
  if (!es8311Init()) { Serial.println("ES8311 no responde (audio off)"); return; }
#endif

  Preferences p;
  p.begin("tamapoke", true);
  gOn = p.getBool("snd", true);
  gVol = p.getUChar("vol", 7);
  if (gVol > 10) gVol = 7;
  p.end();

  gReady = true;
  gQ = xQueueCreate(8, sizeof(AudioReq));
  xTaskCreatePinnedToCore(audioTask, "audio", 4096, nullptr, 1, nullptr, 0);
  sfxPlay(SFX_HATCH);  // jingle de arranque (confirma que suena)
}

void sfxPlay(uint8_t id) {
  if (!gReady || !gOn || !gQ) return;
  if (id == SFX_TAP && audioCurrentTrack() != 0xFF) return;
  AudioReq r = { AUD_SFX, id, 0, nullptr, 0 };
  xQueueSend(gQ, &r, 0);  // descarta si la cola esta llena
}

void audioCry(int16_t dex) {
  if (!gReady || !gOn || !gQ) return;
  if (dex < 1 || dex > DEX_COUNT) return;   // never queue a cry nothing can build
  uint8_t *pcm = nullptr;
  uint32_t pcmLen = 0;
  if (!sdTransferAt || millis() - sdTransferAt >= SD_TRANSFER_IDLE_MS)
    sdLoadCry(dex, &pcm, &pcmLen);
  AudioReq r = { AUD_CRY, 0, dex, pcm, pcmLen };
  if (xQueueSend(gQ, &r, 0) != pdTRUE && pcm) free(pcm);
}

void audioSetEnabled(bool on) {
  gOn = on;
  Preferences p;
  p.begin("tamapoke", false);
  p.putBool("snd", on);
  p.end();
}
bool audioEnabled() { return gOn; }
