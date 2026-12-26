#include "../firmware/common/Pad.h"
#include <initializer_list>
#include "../firmware/common/Drive.h"
#include <cassert>
#include <cstdio>
using namespace bug;
static Packet pkt(uint32_t n,Cmd c,uint32_t s=77) { return {Tag,s,n,c,{}}; }
void testStopGate() {
  StopGate gate;
  Drive receiver;
  Feedback ack{Tag,77,8,Mode::Locked,Cmd::Idle,1,1};
  receiver.input(pkt(8, Cmd::Idle),0,0);
  receiver.arm(false,1);
  assert(receiver.mode == Mode::Remote);
  gate.stop();
  gate.observe(ack,true,true,true);
  assert(gate.latched && !gate.confirmed);
  assert(gate.outgoing(Cmd::Idle,9)==Cmd::Stop);
  // An old locked reply cannot acknowledge our new stop.
  gate.observe(ack,true,true,true);
  assert(!gate.confirmed && gate.latched);
  receiver.input(pkt(9,Cmd::Stop),50,50);
  assert(receiver.mode == Mode::Locked);
  ack.number=9;
  gate.observe(ack,true,true,false);
  assert(gate.latched && gate.confirmed);
  for (uint32_t n=10; n<32; ++n) {
    Cmd command=gate.outgoing(Cmd::Idle,n);
    assert(command==Cmd::Idle);
    receiver.input(pkt(n,command),50*n,50*n);
    assert(receiver.mode == Mode::Locked && receiver.output==Cmd::Idle);
    ack.number=n;
    gate.observe(ack,true,true,false);
  }
  assert(gate.latched);
  // A deliberate physical A hold is required before any drive command.
  receiver.arm(false,1551);
  ack.mode=receiver.mode;
  gate.observe(ack,true,true,false);
  assert(ack.mode==Mode::Remote && !gate.latched);
  receiver.input(pkt(32,gate.outgoing(Cmd::Right,32)),1600,1600);
  assert(receiver.output==Cmd::Right);
  receiver.tick(1800);
  assert(receiver.mode==Mode::Locked && receiver.output==Cmd::Idle);
  gate.stop();
  assert(gate.outgoing(Cmd::Idle,33)==Cmd::Stop);
  ack.mode=Mode::Locked;
  ack.number=33;
  gate.observe(ack,true,true,false);
  assert(gate.confirmed);
  gate.observe(ack,false,true,true);
  assert(!gate.confirmed && gate.latched);
  assert(gate.outgoing(Cmd::Left,34)==Cmd::Stop);
  gate.observe(ack,true,false,false);
  assert(gate.outgoing(Cmd::Forward,35)==Cmd::Stop);
  ack.number=35;
  gate.observe(ack,true,true,true);
  assert(!gate.latched);
  gate.stop();
  assert(gate.outgoing(Cmd::Idle,0xffffffff)==Cmd::Stop);
  ack.number=0;
  gate.observe(ack,true,true,false);
  assert(gate.confirmed);
  assert(gate.outgoing(Cmd::Idle,1)==Cmd::Idle);
  gate.stop();
  assert(gate.outgoing(Cmd::Idle,2)==Cmd::Stop);
  ack.mode=Mode::Remote;
  ack.number=1;
  gate.observe(ack,true,true,false);
  assert(gate.latched && !gate.confirmed);
}

void testPower() {
  Drive d;
  d.input(pkt(1,Cmd::Idle),0,0);
  d.cyclePower(1);
  assert(d.power()==40 && d.mode==Mode::Locked);
  d.arm(false,2);
  for (int level : {50,75,40,50,75}) {
    d.cyclePower(3);
    assert(d.power()==level && d.output==Cmd::Idle);
  }
  d.input(pkt(2,Cmd::Forward),10,10);
  d.cyclePower(11);
  assert(d.power()==75 && d.output==Cmd::Forward);
  for (uint32_t n=3; n<=7; ++n) {
    uint32_t now=10+(n-2)*Period;
    d.input(pkt(n,Cmd::Forward),now,now);
  }
  d.cyclePower(261);  // Released by timeout, but the joystick is still held.
  assert(d.power()==75 && d.output==Cmd::Idle);
  d.input(pkt(8,Cmd::Idle),310,310);
  d.cyclePower(510);
  assert(d.power()==75);
  d.tick(510);
  assert(d.power()==40 && d.mode==Mode::Locked);
  d.input(pkt(9,Cmd::Idle),520,520);
  d.arm(false,521);
  d.cyclePower(522);
  d.input(pkt(10,Cmd::Stop),530,530);
  assert(d.power()==40 && d.mode==Mode::Locked);
  d.input(pkt(11,Cmd::Idle),540,540);
  d.arm(true,541);
  d.cyclePower(542);
  assert(d.power()==40 && d.output==Cmd::Forward);
  d.tick(791);
  assert(d.power()==40 && d.output==Cmd::Idle);
  d.tick(1141);
  assert(d.power()==40 && d.output==Cmd::SpinA);
  d.lock();
  assert(d.power()==40 && d.output==Cmd::Idle);
  constexpr int signs[][4] = {
    {0,0,0,0}, {1,-1,1,-1}, {-1,1,-1,1}, {-1,-1,1,1},
    {1,1,-1,-1}, {1,1,1,1}, {-1,-1,-1,-1}, {0,0,0,0}
  };
  for (int level : {-1,0,40,50,75,95,100,101}) {
    for (uint8_t n=0; n<=7; ++n) {
      auto m=mix(static_cast<Cmd>(n),level);
      const int expected = level<0 || level>100 ? 0 : level;
      for (int i=0; i<4; ++i) assert(m.v[i]==signs[n][i]*expected);
    }
  }
}

int main() {
  testPower();
  testStopGate();
  Guide guide;
  assert(!guide.offer(10,2));
  guide.enabled = true;
  assert(guide.offer(100,0xabcd)==0xabcd);
  assert(!guide.accept("step 0000abcd F",300));
  guide.offer(301,123);
  assert(!guide.accept("step 00000070 F",302));
  assert(guide.accept("step 0000007b F",302));
  assert(!guide.accept("step 0000007b F",303));
  assert(guide.command(421)==Cmd::Forward && guide.command(422)==Cmd::Idle);
  guide.offer(500,10);
  guide.cancel();
  assert(!guide.accept("step 0000000a R",501));
  assert(axis(-900,0)==Cmd::Right && axis(900,0)==Cmd::Left);
  Drive d;
  d.arm(false,0);
  d.input(pkt(1,Cmd::Forward),10,10);
  d.arm(false,10);
  assert(d.mode == Mode::Locked && d.output == Cmd::Idle);
  d.input(pkt(2,Cmd::Idle),50,50);
  d.arm(false,51);
  assert(d.mode == Mode::Remote && d.output == Cmd::Idle);
  d.input(pkt(3,Cmd::Left),100,101);
  assert(d.output == Cmd::Left);
  d.input(pkt(3,Cmd::Right),150,150);
  d.input(pkt(1,Cmd::Back),190,190);
  d.tick(299);
  assert(d.output == Cmd::Left);
  d.tick(300);
  assert(d.mode == Mode::Locked && d.output == Cmd::Idle);
  d.input(pkt(4,Cmd::Forward),310,310);
  assert(d.output == Cmd::Idle);
  d.input(pkt(5,Cmd::Idle),320,320);
  d.arm(false,330);
  for (uint32_t i=0; i<12; ++i) {
    uint32_t now = 350+i*Period;
    d.input(pkt(6+i,Cmd::Forward),now,now);
    assert(d.output == (now < 600 ? Cmd::Forward : Cmd::Idle));
  }
  d.input(pkt(18,Cmd::Idle),950,950);
  d.input(pkt(19,Cmd::Back),1000,1000);
  assert(d.output == Cmd::Back);
  d.input(pkt(20,Cmd::Forward),1050,1050);
  d.input(pkt(21,Cmd::Forward),1100,1100);
  assert(d.output == Cmd::Idle);
  d.input(pkt(22,Cmd::Idle),1150,1150);
  d.input(pkt(23,Cmd::SpinA),1200,1200);
  d.input(pkt(24,Cmd::Stop),1250,1250);
  assert(d.output == Cmd::Idle && d.mode == Mode::Locked);
  d.arm(true,1251);
  assert(d.mode == Mode::Locked);
  d.input(pkt(25,Cmd::Idle),1300,1300);
  d.arm(false,1310);
  d.input(pkt(1,Cmd::Forward,90),1320,1320);
  assert(d.output == Cmd::Idle && d.mode == Mode::Locked);
  d.input(pkt(2,Cmd::Idle,90),1330,1600);
  assert(!d.ready(1600));
  d.arm(true,1601);
  assert(d.output == Cmd::Forward);
  d.lock();  // Stick B
  assert(d.output == Cmd::Idle && d.mode == Mode::Locked);
  d.arm(true,1700);
  d.input(pkt(1,Cmd::Stop,80),1710,1710);
  assert(d.output == Cmd::Idle && d.mode == Mode::Locked);
  Drive slow;
  slow.arm(true,100);
  slow.tick(750);
  assert(slow.output == Cmd::Idle && slow.mode == Mode::Locked);
  for (uint32_t start: {0u,0xffffffc0u}) {
    Drive a;
    a.arm(true,start);
    for (uint32_t i=0; i<2000; ++i) {
      a.tick(start+i);
      assert(a.output == (i < 250 ? Cmd::Forward : i>=600 && i<850 ? Cmd::SpinA : Cmd::Idle));
    }
    assert(a.mode == Mode::Locked);
    Drive b;
    b.input(pkt(0xffffffffu,Cmd::Idle),start,start);
    b.arm(false,start);
    b.input(pkt(0,Cmd::Right),start+50,start+50);
    assert(b.output == Cmd::Right);
    b.tick(start+250);
    assert(b.mode == Mode::Locked && b.output == Cmd::Idle);
  }
  assert(axis(0, 0)==Cmd::Idle && axis(899,-899)==Cmd::Idle);
  assert(axis(-2000,300)==Cmd::Right && axis(2500,0)==Cmd::Left);
  assert(axis(-10,-2000)==Cmd::Back && axis(0,1200)==Cmd::Forward);
  std::puts("OK: arming, packet age/order, radio loss, timeout, release, stop, sender reboot, auto, wrap, inputs, motor directions and power");
}
