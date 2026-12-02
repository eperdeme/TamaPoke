// Deadlines across millis() wrapping (every 49.7 days of uptime).
//
// A board left running wraps millis(). With 32-bit deadlines compared as
// `millis() < until`, a deadline set just before the wrap ended at once, and
// every stale one read as pending again after it -- the heart from day one
// back on screen for a day. The obvious signed-subtraction fix fails sooner:
// an unset deadline (0) reads as pending from day 24.8. deadline.h keeps them
// 64-bit; this drives the test's own millis() across the wrap against the
// real Pet accessors and the helpers the sketch uses.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "deadline.h"
#include <cstdio>
static uint32_t g_ms = 0;
uint32_t g_seed = 23; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false; bool wasPressed = false;
uint32_t millis() { return g_ms; }
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; } String FakeSerial::readStringUntil(char) { return String(""); }
void sfxPlay(uint8_t) {}

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }

static const uint32_t HOUR = 3600UL * 1000UL;
// Move the clock forward an hour at a time, reading it as the render loop
// would, so millis64() sees every wrap (it must be called once per 49.7 days).
static void advance(uint64_t ms) {
  while (ms) {
    uint32_t step = ms > HOUR ? HOUR : (uint32_t)ms;
    g_ms += step;               // wraps exactly as the hardware counter does
    ms -= step;
    (void)millis64();
  }
}
static bool anyShowing(const Pet &p) {
  return p.eating() || p.showHeart() || p.evolving() || p.showMedal() ||
         p.showMilestone() || p.tuneToast() || p.stepToast();
}

int main() {
  Pet p; p.begin();
  if (p.awaitingStarter()) p.chooseStarter(4);
  if (p.isEgg()) p.dbgHatchAs(4, false);
  p.sleeping = false;

  // 1. A deadline never set stays off at every uptime, including the stretch
  //    from 24.8 days where (int32_t)(0 - now) turns positive.
  bool everOn = false;
  for (int day = 0; day < 120; day++) { advance(24ULL * HOUR); if (anyShowing(p)) everOn = true; }
  ck(!everOn, "unset deadlines never show, over 120 days of uptime (two wraps)");
  ck(millis64() >= 120ULL * 24 * HOUR, "millis64() counted past both wraps");

  // 2. A stale deadline (set long ago) never comes back.
  Pet &q = p;
  advance(HOUR);
  q.feedCandy();
  ck(q.eating(), "feeding starts the eating animation");
  advance(EAT_ANIM_MS + 1);
  ck(!q.eating(), "and it ends");
  bool staleOn = false;
  for (int day = 0; day < 60; day++) { advance(24ULL * HOUR); if (q.eating()) staleOn = true; }
  ck(!staleOn, "a deadline from day one never shows again, through the wrap at day 49.7");

  // 3. A deadline set just before the wrap runs its full length across it.
  uint64_t toWrap = (0x100000000ULL - g_ms) % 0x100000000ULL;
  advance(toWrap - 1000);          // 1 s before the counter wraps
  ck(g_ms == 0xFFFFFFFFu - 999, "clock parked 1 s before the wrap");
  q.feedCandy();
  ck(q.eating(), "eating, set 1 s before the wrap");
  advance(1500);                   // now 0.5 s past it
  ck(g_ms < 1000, "the 32-bit counter has wrapped");
  ck(q.eating(), "still eating after the counter wrapped");
  ck(q.eatLeftMs() == EAT_ANIM_MS - 1500, "with the right time left");
  advance(EAT_ANIM_MS);
  ck(!q.eating() && q.eatLeftMs() == 0, "and it ends on time");

  // 4. The helpers the sketch's own timers use, at the wrap.
  advance((0x100000000ULL - g_ms) - 200);
  uint64_t d = deadlineIn(500);
  ck(deadlinePending(d) && deadlineLeft(d) == 500, "a 500 ms deadline set 200 ms before the wrap");
  advance(300);
  ck(deadlinePending(d) && deadlineLeft(d) == 200, "has 200 ms left after it");
  advance(200);
  ck(!deadlinePending(d) && deadlineLeft(d) == 0, "and is over at 500 ms");
  ck(!deadlinePending(0) && deadlineLeft(0) == 0, "0 is never pending");

  printf("\n%s (%d failure%s)\n", bad ? "FAILED" : "ALL PASS", bad, bad == 1 ? "" : "s");
  return bad ? 1 : 0;
}
