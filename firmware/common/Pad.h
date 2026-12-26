#pragma once
#include "Drive.h"
#include <stdio.h>
#include <string.h>

namespace bug {
// STOP must be acknowledged by a locked receiver before neutral can be sent.
// Only the Stick's physical A button can subsequently put it in Remote.
class StopGate {
  uint32_t firstStop = 0, firstIdle = 0;
  bool sentStop = false, sentIdle = false;
  static bool atOrAfter(uint32_t n, uint32_t start) {
    return n - start < 0x80000000u;
  }
 public:
  bool latched = false, confirmed = false;
  void stop() {
    latched = true;
    sentStop = sentIdle = confirmed = false;
  }
  void observe(const Feedback &f, bool live, bool neutral, bool reset) {
    if (!latched) return;
    if (!live || !neutral) {
      stop();
      return;
    }
    if (f.mode == Mode::Locked && f.output == Cmd::Idle &&
        sentStop && atOrAfter(f.number, firstStop)) {
      confirmed = true;
      if (reset) latched = false;
    } else if (f.mode == Mode::Remote && f.output == Cmd::Idle &&
               confirmed && sentIdle && atOrAfter(f.number, firstIdle)) {
      latched = false;
    } else if (f.mode != Mode::Locked && (confirmed || f.mode == Mode::Auto)) {
      stop();
    }
  }
  Cmd outgoing(Cmd requested, uint32_t number) {
    if (!latched) return requested;
    if (confirmed && requested == Cmd::Idle) {
      if (!sentIdle) firstIdle = number;
      sentIdle = true;
      return Cmd::Idle;
    }
    if (!sentStop) firstStop = number;
    sentStop = true;
    return Cmd::Stop;
  }
};

// A ticket authorizes at most one short step, only while the pad is in Guide.
class Guide {
  uint32_t ticket = 0, issued = 0, started = 0;
  Cmd step = Cmd::Idle;
 public:
  bool enabled = false, holding = false;
  void release() {
    ticket = 0;
    step = Cmd::Idle;
    holding = false;
  }
  bool expired(uint32_t now) const { return holding && now-started >= Timeout; }
  void cancel() {
    release();
    enabled = false;
  }
  uint32_t offer(uint32_t now, uint32_t random) {
    ticket = enabled && (step == Cmd::Idle || holding) ? random : 0;
    issued = now;
    return ticket;
  }
  bool accept(const char *line, uint32_t now) {
    const bool hold = strncmp(line,"hold ",5)==0;
    if (!enabled || !ticket || now-issued >= Timeout || expired(now) ||
        (step != Cmd::Idle && !(holding && hold))) return false;
    char prefix[16];
    snprintf(prefix, sizeof(prefix), "%s %08lx ", hold ? "hold" : "step", (unsigned long)ticket);
    const size_t len = strlen(prefix);
    if (strncmp(line, prefix, len) != 0 || strlen(line+len) != 1) return false;
    ticket = 0;
    switch (line[len]) {
      case 'F': step = Cmd::Forward; break;
      case 'B': step = Cmd::Back; break;
      case 'L': step = Cmd::Left; break;
      case 'R': step = Cmd::Right; break;
      case 'Q': step = Cmd::SpinA; break;
      case 'E': step = Cmd::SpinB; break;
      default: return false;
    }
    holding = hold;
    started = now;
    return true;
  }
  Cmd command(uint32_t now) {
    if (expired(now)) return Cmd::Stop;
    if (!holding && now-started >= 120) step = Cmd::Idle;
    return enabled ? step : Cmd::Idle;
  }
};
}
