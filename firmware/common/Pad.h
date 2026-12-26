#pragma once
#include "Drive.h"
#include <stdio.h>
#include <string.h>

namespace bug {
// A ticket authorizes at most one short step, only while the pad is in Guide.
class Guide {
  uint32_t ticket = 0, issued = 0, started = 0;
  Cmd step = Cmd::Idle;
 public:
  bool enabled = false;
  void cancel() {
    ticket = 0;
    step = Cmd::Idle;
    enabled = false;
  }
  uint32_t offer(uint32_t now, uint32_t random) {
    ticket = enabled && step == Cmd::Idle ? random : 0;
    issued = now;
    return ticket;
  }
  bool accept(const char *line, uint32_t now) {
    if (!enabled || !ticket || now-issued >= Timeout || step != Cmd::Idle) return false;
    char prefix[16];
    snprintf(prefix, sizeof(prefix), "step %08lx ", (unsigned long)ticket);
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
    started = now;
    return true;
  }
  Cmd command(uint32_t now) {
    if (now-started >= 120) step = Cmd::Idle;
    return enabled ? step : Cmd::Idle;
  }
};
}
