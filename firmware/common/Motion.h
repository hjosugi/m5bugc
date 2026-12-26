#pragma once
#include "Drive.h"

namespace bug {
// Z gyro rates in degrees/second. Learn the sign of a positive spin only
// from a deliberate manual turn, never by moving the robot on our own.
class Heading {
  uint32_t last = 0, changed = 0;
  Cmd active = Cmd::Idle;
  float bias = 0, sum = 0, angle = 0, travel = 0, filtered = 0;
  int8_t polarity = 0;
  uint8_t quiet = 0, samples = 0;
  bool biased = false, valid = false;

  static float absf(float v) { return v < 0 ? -v : v; }
  void clearStep() {
    angle = travel = filtered = 0;
    samples = 0;
  }

 public:
  void change(Cmd cmd, uint32_t now) {
    if (cmd == active) return;
    if (translation(active) && translation(cmd)) { active = cmd; return; }
    active = cmd;
    changed = now;
    clearStep();
    quiet = 0;
    sum = 0;
  }
  void sample(uint32_t now, float z, float az) {
    const uint32_t dt = now - last;
    last = now;
    if (!valid || dt > 40) {
      clearStep();
      quiet = 0;
      sum = 0;
    }
    // Reject tilt, clipping and non-finite samples. No stale correction.
    valid = absf(z) < 1500 && absf(az) > .55f && absf(az) < 1.55f;
    if (!valid) return;
    if (active == Cmd::Idle) {
      if (now - changed < 150 || absf(z) > 6 || absf(absf(az)-1) > .12f) {
        quiet = 0;
        sum = 0;
      } else {
        sum += z;
        if (++quiet == 32) {
          bias = sum / quiet;
          biased = true;
          quiet = 0;
          sum = 0;
        }
      }
      return;
    }
    if (!biased || !dt || dt > 40 || dt > now - changed) return;
    const float rate = z - bias;
    const float delta = rate * dt * .001f;
    angle += delta;
    if (translation(active)) angle = angle < -8 ? -8 : angle > 8 ? 8 : angle;
    travel += absf(delta);
    filtered += (rate - filtered) * .25f;
    if (samples < 255) ++samples;
    if ((active == Cmd::SpinA || active == Cmd::SpinB) && samples >= 7 &&
        now - changed >= 70 && absf(angle) >= 5 && absf(angle) >= .8f*travel) {
      polarity = (angle > 0) == (active == Cmd::SpinA) ? 1 : -1;
    }
  }
  bool ready(uint32_t now) const { return valid && biased && now - last <= 40; }
  int sign() const { return polarity; }
  int correction(Cmd cmd, uint32_t now) const {
    if (!translation(cmd) || cmd != active || !ready(now) || samples < 2 || !polarity)
      return 0;
    // Oppose yaw with a bounded component of the all-four-motors spin vector.
    const float v = -polarity * (angle * 1.15f + filtered * .065f);
    if (v > 5) return 5;
    if (v < -5) return -5;
    return int(v + (v >= 0 ? .5f : -.5f));
  }
};

// Mix both translations in the same basis as the four cardinal commands.
// Normalize before adding yaw so a corner never doubles the motor power.
inline Motors vectorMix(Control c, int speed, int trim) {
  const int span = magnitude(c.x) + magnitude(c.y);
  if (span == 0) return {};
  const int a = (c.y+c.x)*speed/span, b = (c.x-c.y)*speed/span;
  return {{int8_t(a+trim),int8_t(b+trim),int8_t(-b+trim),int8_t(-a+trim)}};
}

class Motion {
  Motors out{};
  uint32_t last = 0;
  bool running = false;
 public:
  Heading heading;
  void reset(uint32_t now) {
    running = false;
    out = {};
    heading.change(Cmd::Idle,now);
  }

  Motors frame(const Drive &drive, uint32_t now) {
    const auto command = drive.output;
    const auto control = drive.control();
    const bool manual = drive.mode == Mode::Remote;
    uint32_t ms = drive.elapsedMs(now);
    if (command == Cmd::Idle || command == Cmd::Stop || drive.mode == Mode::Locked ||
        (manual && (!drive.fresh(now) || (!control.held && ms >= Pulse)))) {
      reset(now);  // Release, B and radio loss must bypass all smoothing.
      return {};
    }
    if (!manual && command == Cmd::SpinA) ms -= Pulse + 350;
    if (!manual && ms >= Pulse) { reset(now); return {}; }
    heading.change(command,now);
    const uint32_t dt = running ? now-last : 10;
    if (dt < 10) return out;
    last = now;
    running = true;

    int speed = drive.power();
    if (manual && control.held && translation(command)) {
      const int ax = magnitude(control.x), ay = magnitude(control.y);
      const int strength = ax > ay ? ax : ay;
      // Leave enough duty near the centre to overcome friction. The stick
      // scales both the initial push and cruise, without on/off pulsing.
      speed = 12 + ((speed-12)*strength+50)/100;
      if (ms < 135) {
        const int extra = 5 + strength/10;
        speed += ms < 55 ? extra : extra * (135-ms)/80;
      }
    }
    if (!manual || !control.held) {
      const uint32_t duration = manual ? 120 : Pulse;
      if (ms >= duration) speed = 0;
      else if (ms+duration/3 > duration)
        speed = speed * (duration-ms)/(duration/3);
    }
    // Coast through short jitter. After three missed periods ramp to zero
    // using the age of the last accepted frame, never a duplicate's arrival.
    const uint32_t age = drive.age(now);
    if (age > FadeAfter && (manual || drive.fresh(now))) {
      speed = speed * (Timeout-age)/(Timeout-FadeAfter);
    }
    // Limit actuator changes on acceleration and direction changes. On a
    // reversal each motor passes through zero before changing polarity.
    const int trim = speed >= 10 ? heading.correction(command,now) : 0;
    const Control axes = control.held ? control : digital(command);
    const Motors target = translation(command) ? vectorMix(axes,speed,trim) :
                                                  mix(command,speed);
    const int limit = dt >= 20 ? 16 : int(dt)*8/10;
    for (int i=0; i<4; ++i) {
      const int old = out.v[i], wanted = target.v[i];
      const int delta = (old*wanted < 0 ? 0 : wanted)-old;
      out.v[i] += delta > limit ? limit : delta < -limit ? -limit : delta;
    }
    return out;
  }
};
}
