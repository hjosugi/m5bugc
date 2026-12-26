#pragma once
#include <stdint.h>

namespace bug {
enum class Cmd : uint8_t { Idle, Forward, Back, Left, Right, SpinA, SpinB, Stop };
inline const char *name(Cmd c) {
  constexpr const char *list[]{"idle","forward","back","left","right","spin +","spin -","STOP"};
  return list[static_cast<uint8_t>(c)];
}
constexpr uint32_t Timeout = 200, Pulse = 250, Period = 50;
constexpr int8_t Speed = 40;
struct Motors { int8_t v[4]; };
inline Motors mix(Cmd c) {
  constexpr auto s = Speed;
  switch (c) {
    case Cmd::Forward: return {{s,-s,s,-s}};
    case Cmd::Back:    return {{-s,s,-s,s}};
    case Cmd::Left:    return {{-s,-s,s,s}};
    case Cmd::Right:   return {{s,s,-s,-s}};
    case Cmd::SpinA:   return {{s,s,s,s}};
    case Cmd::SpinB:   return {{-s,-s,-s,-s}};
    default:           return {{0,0,0,0}};
  }
}
inline Cmd axis(int x, int y) {
  const int ax = x < 0 ? -x : x;
  const int ay = y < 0 ? -y : y;
  if (ax < 900 && ay < 900) return Cmd::Idle;
  if (ax > ay) return x > 0 ? Cmd::Left : Cmd::Right;
  return y > 0 ? Cmd::Forward : Cmd::Back;
}
struct Packet {
  uint32_t tag, session, number;
  Cmd command;
  uint8_t reserved[3];
};
constexpr uint32_t Tag = 0x42474301;
static_assert(sizeof(Packet) == 16, "ESP-NOW packet length");
enum class Mode : uint8_t { Locked, Remote, Auto };
struct Feedback {
  uint32_t tag, session, number;
  Mode mode;
  Cmd output;
  uint8_t base, motors;
};
static_assert(sizeof(Feedback) == 16, "Feedback length");
class Drive {
  uint32_t session = 0, number = 0, heard = 0, start = 0;
  bool seen = false, needsIdle = false;
  Cmd request = Cmd::Idle;
 public:
  Mode mode = Mode::Locked;
  Cmd output = Cmd::Idle;
  bool fresh(uint32_t now) const { return seen && now - heard < Timeout; }
  bool ready(uint32_t now) const { return fresh(now) && request == Cmd::Idle; }
  void lock() {
    mode = Mode::Locked;
    output = Cmd::Idle;
    needsIdle = false;
    request = Cmd::Stop;
  }
  void tick(uint32_t now) {
    const uint32_t elapsed = now - start;
    if (seen && !fresh(now)) {
      seen = false;
      if (mode == Mode::Remote) lock();
    }
    if (mode == Mode::Auto) {
      // Never go directly from forward to spin after a delayed loop.
      if (elapsed >= 2 * Pulse + 350 ||
          (elapsed >= Pulse + 350 && output == Cmd::Forward)) lock();
      else if (elapsed >= Pulse + 350) output = Cmd::SpinA;
      else if (elapsed >= Pulse) output = Cmd::Idle;
    } else if (mode == Mode::Remote && output != Cmd::Idle && elapsed >= Pulse) {
      output = Cmd::Idle;
      needsIdle = true;
    }
  }
  // Validate age at receive time, including any time spent waiting in the queue.
  void input(const Packet& p, uint32_t at, uint32_t now) {
    tick(now);
    if (p.tag != Tag || p.command > Cmd::Stop || now - at >= Timeout) return;
    if (p.command == Cmd::Stop) lock();
    if (seen && p.session == session) {
      const uint32_t delta = p.number - number;
      if (delta == 0 || delta >= 0x80000000u) return;
    } else if (mode == Mode::Remote) {
      lock();
    }
    session = p.session;
    number = p.number;
    seen = true;
    heard = at;
    request = p.command;
    if (mode != Mode::Remote) return;
    if (request == Cmd::Idle) {
      output = Cmd::Idle;
      needsIdle = false;
    } else if (!needsIdle && output == Cmd::Idle) {
      output = request;
      start = now;
    } else if (output != request) {
      output = Cmd::Idle;
      needsIdle = true;
    }
  }
  // Only a local hold can start either mode.
  void arm(bool autonomous, uint32_t now) {
    if (mode != Mode::Locked) return;
    if (autonomous) {
      if (fresh(now) && request != Cmd::Idle) return;
      mode = Mode::Auto;
      start = now;
      output = Cmd::Forward;
    } else if (ready(now)) {
      mode = Mode::Remote;
    }
  }
};
}  // namespace bug
