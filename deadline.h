#pragma once
// Deadlines that survive millis() wrapping.
//
// millis() is 32 bits and wraps after 49.7 days of uptime. A deadline stored
// as `millis() + N` and tested with `millis() < until` is wrong after that: a
// deadline set just before the wrap is "passed" at once, and every old one
// (the heart from day one, the win screen's) reads as pending again until
// the clock catches back up to it -- an animation stuck on screen for days.
//
// The usual fix, `(int32_t)(until - millis()) > 0`, only holds within 24.8
// days of the deadline. An unset deadline (0) and any stale one read as
// pending again from day 24.8 on, which is SOONER than the bug it replaces.
//
// So deadlines are 64-bit and never wrap. Every *Until is a uint64_t, set
// with deadlineIn() and read only through deadlinePending() / deadlineLeft().
// Do not compare one against a 32-bit `now`: that mixes the two clocks and
// breaks after a wrap.
// Durations measured from a 32-bit start (`millis() - downAt`) are already
// wrap-safe and stay as they are.
#include <Arduino.h>

// millis() widened to 64 bits by counting its wraps. Correct as long as it is
// called at least once every 49.7 days -- the render loop calls it every frame.
// One instance across translation units (inline, not static), so every caller
// shares the same wrap count.
inline uint64_t millis64() {
  static uint32_t last = 0;
  static uint64_t high = 0;
  uint32_t now = millis();
  if (now < last) high += (uint64_t)1 << 32;
  last = now;
  return high | now;
}

// A deadline `ms` from now.
inline uint64_t deadlineIn(uint32_t ms) { return millis64() + ms; }

// True until the deadline is reached. 0 (never set) is never pending.
inline bool deadlinePending(uint64_t until) { return millis64() < until; }

// Milliseconds left before the deadline, 0 once it has passed.
inline uint32_t deadlineLeft(uint64_t until) {
  uint64_t now = millis64();
  if (until <= now) return 0;
  uint64_t left = until - now;
  return left > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)left;
}
