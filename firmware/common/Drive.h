#pragma once
#include <stdint.h>

namespace bug {
enum class Cmd : uint8_t { Idle, Forward, Back, Left, Right, SpinA, SpinB, Stop };
inline const char *name(Cmd c) {
  constexpr const char *list[]{"idle","forward","back","left","right","spin +","spin -","STOP"};
  return list[static_cast<uint8_t>(c)];
}
constexpr uint32_t Timeout = 200, Pulse = 250, Period = 30;
constexpr uint32_t FadeAfter = 3*Period;
static_assert(FadeAfter < Timeout);
constexpr int8_t AutoPower = 40, DefaultPower = 30, MidPower = 40, HighPower = 50;
static_assert(0 < DefaultPower && DefaultPower < MidPower && MidPower < HighPower && HighPower <= 100);
struct Motors { int8_t v[4]; };
inline Motors mix(Cmd c, int8_t s) {
  if (s < 0 || s > 100) return {{0,0,0,0}};
  const int8_t r = -s;
  switch (c) {
    case Cmd::Forward: return {{s,r,s,r}};
    case Cmd::Back:    return {{r,s,r,s}};
    case Cmd::Left:    return {{r,r,s,s}};
    case Cmd::Right:   return {{s,s,r,r}};
    case Cmd::SpinA:   return {{s,s,s,s}};
    case Cmd::SpinB:   return {{r,r,r,r}};
    default:           return {{0,0,0,0}};
  }
}
inline int magnitude(int n) { return n < 0 ? -n : n; }
inline bool translation(Cmd c) { return c >= Cmd::Forward && c <= Cmd::Right; }

// The three formerly reserved bytes carry continuous manual input. A zero
// payload remains a bounded step for the camera guide and legacy senders.
struct Control {
  int8_t x, y; // right, forward in percent
  uint8_t held;
  Cmd direction() const {
    if (!x && !y) return Cmd::Idle;
    if (magnitude(x) > magnitude(y)) return x > 0 ? Cmd::Right : Cmd::Left;
    return y > 0 ? Cmd::Forward : Cmd::Back;
  }
  bool valid(Cmd c) const {
    if (!held) return !x && !y;
    if (held != 1 || magnitude(x)>100 || magnitude(y)>100) return false;
    return translation(c) ? c==direction() :
           (c==Cmd::SpinA || c==Cmd::SpinB) && !x && !y;
  }
};
inline Control digital(Cmd c) {
  switch (c) {
    case Cmd::Forward: return {0,100,1};
    case Cmd::Back: return {0,-100,1};
    case Cmd::Left: return {-100,0,1};
    case Cmd::Right: return {100,0,1};
    case Cmd::SpinA: case Cmd::SpinB: return {0,0,1};
    default: return {};
  }
}
inline int8_t scaleAxis(int value) {
  const int v = magnitude(value);
  if (v <= 650) return 0;
  const int scaled = v >= 4095 ? 100 : 1 + (v-650)*99/(4095-650);
  return value < 0 ? -scaled : scaled;
}
inline Control joystickInput(int x, int y) {
  Control c{scaleAxis(-x),scaleAxis(y),1};
  // Snap a small sideways error to the intended cardinal axis.
  if (magnitude(c.x)*5 < magnitude(c.y)) c.x=0;
  if (magnitude(c.y)*5 < magnitude(c.x)) c.y=0;
  if (!c.x && !c.y) c.held=0;
  return c;
}
struct Packet {
  uint32_t tag, session, number;
  Cmd command;
  Control control;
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
  int8_t remotePower = DefaultPower;
  bool seen = false, numbered = false, needsIdle = false;
  Cmd request = Cmd::Idle;
  Control axes{};
 public:
  Mode mode = Mode::Locked;
  Cmd output = Cmd::Idle;
  Control control() const { return axes; }
  uint32_t age(uint32_t now) const { return seen ? now - heard : Timeout; }
  bool fresh(uint32_t now) const { return age(now) < Timeout; }
  bool ready(uint32_t now) const { return fresh(now) && request == Cmd::Idle; }
  uint32_t elapsedMs(uint32_t now) const { return now - start; }
  int8_t power() const { return mode == Mode::Auto ? AutoPower : remotePower; }
  void cyclePower(uint32_t now) {
    // A short press only changes the next step, never an active motor output.
    if (mode != Mode::Remote || !ready(now) || output != Cmd::Idle) return;
    remotePower = remotePower == DefaultPower ? MidPower :
                  remotePower == MidPower ? HighPower : DefaultPower;
  }
  void lock() {
    mode = Mode::Locked;
    remotePower = DefaultPower;
    output = Cmd::Idle;
    needsIdle = false;
    request = Cmd::Stop;
    axes = {};
  }
  void tick(uint32_t now) {
    const uint32_t elapsed = now - start;
    if (seen && !fresh(now)) {
      seen = false;
      if (mode != Mode::Locked) lock();
    }
    if (mode == Mode::Auto) {
      // Never go directly from forward to spin after a delayed loop.
      if (elapsed >= 2 * Pulse + 350 ||
          (elapsed >= Pulse + 350 && output == Cmd::Forward)) lock();
      else if (elapsed >= Pulse + 350) output = Cmd::SpinA;
      else if (elapsed >= Pulse) output = Cmd::Idle;
    } else if (mode == Mode::Remote && output != Cmd::Idle && !axes.held && elapsed >= Pulse) {
      output = Cmd::Idle;
      needsIdle = true;
    }
  }
  // Validate age at receive time, including any time spent waiting in the queue.
  bool input(const Packet& p, uint32_t at, uint32_t now) {
    tick(now);
    if (p.tag != Tag || p.command > Cmd::Stop || now - at >= Timeout) return false;
    if (p.command == Cmd::Stop) lock();
    if (numbered && p.session == session) {
      const uint32_t delta = p.number - number;
      if (delta == 0 || delta >= 0x80000000u) return false;
    } else if (mode == Mode::Remote) {
      lock();
    }
    if (!p.control.valid(p.command)) { lock(); return false; }
    session = p.session;
    number = p.number;
    seen = numbered = true;
    heard = at;
    request = p.command;
    if (mode != Mode::Remote) return true;
    if (request == Cmd::Idle) {
      output = Cmd::Idle;
      needsIdle = false;
      axes = {};
    } else if (!needsIdle && output == Cmd::Idle) {
      output = request;
      axes = p.control;
      start = now;
    } else if (axes.held && p.control.held) {
      output = request;
      axes = p.control;
    } else if (output != request || axes.held != p.control.held) {
      output = Cmd::Idle;
      needsIdle = true;
    }
    return true;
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
