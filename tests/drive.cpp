#include "../firmware/common/Pad.h"
#include <initializer_list>
#include "../firmware/common/Motion.h"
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
  assert(d.power()==30 && d.mode==Mode::Locked);
  d.arm(false,2);
  for (int level : {40,50,30,40,50}) {
    d.cyclePower(3);
    assert(d.power()==level && d.output==Cmd::Idle);
  }
  d.input(pkt(2,Cmd::Forward),10,10);
  d.cyclePower(11);
  assert(d.power()==50 && d.output==Cmd::Forward);
  for (uint32_t n=3; n<=7; ++n) {
    uint32_t now=10+(n-2)*50;
    d.input(pkt(n,Cmd::Forward),now,now);
  }
  d.cyclePower(261);  // Released by timeout, but the joystick is still held.
  assert(d.power()==50 && d.output==Cmd::Idle);
  d.input(pkt(8,Cmd::Idle),310,310);
  d.cyclePower(510);
  assert(d.power()==50);
  d.tick(510);
  assert(d.power()==30 && d.mode==Mode::Locked);
  d.input(pkt(9,Cmd::Idle),520,520);
  d.arm(false,521);
  d.cyclePower(522);
  d.input(pkt(10,Cmd::Stop),530,530);
  assert(d.power()==30 && d.mode==Mode::Locked);
  d.input(pkt(11,Cmd::Idle),540,540);
  d.arm(true,541);
  d.cyclePower(542);
  assert(d.power()==40 && d.output==Cmd::Forward);
  d.input(pkt(12,Cmd::Idle),690,690);
  d.tick(791);
  assert(d.power()==40 && d.output==Cmd::Idle);
  d.input(pkt(13,Cmd::Idle),850,850);
  d.input(pkt(14,Cmd::Idle),1010,1010);
  d.tick(1141);
  assert(d.power()==40 && d.output==Cmd::SpinA);
  d.lock();
  assert(d.power()==30 && d.output==Cmd::Idle);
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

static void testContinuous() {
  const Control forward = digital(Cmd::Forward);
  assert(joystickInput(0,651).y==1 && joystickInput(-4095,0).x==100);
  assert(joystickInput(4095,0).x==-100 && joystickInput(900,4000).x==0);
  assert(joystickInput(0,2000).y>25 && joystickInput(0,2000).y<50);
  int previous=0;
  for (int i=0;i<=4095;++i) {
    int y=joystickInput(0,i).y;
    assert(y>=previous && y<=previous+1);
    previous=y;
  }
  for (int x=-100; x<=100; ++x) for (int y=-100; y<=100; ++y) {
    Control c{int8_t(x),int8_t(y),1};
    Motors m=vectorMix(c,50,0);
    for (int v:m.v) assert(magnitude(v)<=50);
    assert(m.v[0]==-m.v[3] && m.v[1]==-m.v[2]);
  }
  const auto diagonal=vectorMix({100,100,1},30,0);
  assert(diagonal.v[0]==30 && !diagonal.v[1] && !diagonal.v[2] && diagonal.v[3]==-30);

  for (uint32_t t:{0u,0xfffffff0u}) {
    Drive d;
    Motion motion;
    d.input(pkt(1,Cmd::Idle),t,t);
    d.arm(false,t);
    uint32_t seq=1;
    Motors m{};
    for (uint32_t dt=0;dt<3000;dt+=10) {
      if (dt%Period==0) d.input({Tag,77,++seq,Cmd::Forward,forward},t+dt,t+dt);
      d.tick(t+dt);
      m=motion.frame(d,t+dt);
      assert(d.output==Cmd::Forward && m.v[0]>0 && m.v[0]<=45);
      if (dt==50) assert(m.v[0]>30);
      if (dt>160) assert(m.v[0]==30);
    }
    for (int dt=3000;dt<=3100;dt+=10) {
      if (dt%Period==0) d.input({Tag,77,++seq,Cmd::Back,digital(Cmd::Back)},t+dt,t+dt);
      const auto next=motion.frame(d,t+dt);
      assert(next.v[0]*m.v[0]>=0 && magnitude(next.v[0]-m.v[0])<=8);
      m=next;
    }
    assert(m.v[0]==-30);
    d.input(pkt(++seq,Cmd::Idle),t+3101,t+3101);
    for (auto v:motion.frame(d,t+3101).v) assert(v==0);
    d.input({Tag,77,++seq,Cmd::Forward,{0,40,1}},t+3120,t+3120);
    for (int dt=0;dt<=160;dt+=10) {
      if (dt && dt%Period==0) d.input({Tag,77,++seq,Cmd::Forward,{0,40,1}},t+3120+dt,t+3120+dt);
      m=motion.frame(d,t+3120+dt);
    }
    assert(m.v[0]>12 && m.v[0]<30);
    d.tick(t+3470);
    assert(d.mode==Mode::Locked);
    for (auto v:motion.frame(d,t+3470).v) assert(v==0);
    d.input(pkt(++seq,Cmd::Idle),t+3480,t+3480);
    d.arm(false,t+3480);
    d.input({Tag,77,++seq,Cmd::Forward,{0,-100,1}},t+3490,t+3490);
    assert(d.mode==Mode::Locked);
  }
  Guide guide;
  guide.enabled=true;
  for (uint32_t now=100;now<900;now+=80) {
    assert(guide.offer(now,123)==123);
    assert(guide.accept("hold 0000007b F",now));
    assert(!guide.accept("hold 0000007b F",now));
    assert(guide.command(now+75)==Cmd::Forward);
  }
  assert(guide.command(1020)==Cmd::Stop);
  guide.release();
  assert(guide.command(1021)==Cmd::Idle && !guide.holding);
  assert(!guide.accept("hold 0000007b F",1021));
}

static void testHeading() {
  for (int sign : {-1,1}) {
    Heading h;
    for (int t=0;t<=500;t+=10) h.sample(t,1.0f,1.0f);
    assert(h.ready(500) && !h.sign());
    h.change(Cmd::SpinA,510);
    for (int t=520;t<=660;t+=10) h.sample(t,1.0f+100*sign,1.0f);
    assert(h.sign()==sign && h.correction(Cmd::SpinA,660)==0);
    h.change(Cmd::Forward,670);
    for (int t=680;t<=780;t+=10) h.sample(t,31,1);
    int correction=h.correction(Cmd::Forward,780);
    assert(correction==-5*sign);
    assert(h.correction(Cmd::Forward,825)==0);
    h.sample(830,1600,1);
    assert(!h.ready(830) && h.correction(Cmd::Forward,830)==0);
    h.change(Cmd::Idle,840);
    assert(!h.correction(Cmd::Idle,840));
  }
  Drive d;
  Motion motion;
  d.arm(true,0);
  for (uint32_t now=0;now<=860;now+=10) {
    d.tick(now);
    const int speed=motion.frame(d,now).v[0];
    if (now==0 || now==600) assert(speed>0 && speed<40);
    if (now==100 || now==700) assert(speed==40);
    if (now==230 || now==830) assert(speed>0 && speed<20);
    if ((now>=250 && now<600) || now>=850) assert(!speed);
  }
}

static void testRadioGaps() {
  for (uint32_t start : {0u,0xfffffe80u}) {
    Drive d;
    Motion motion;
    d.input(pkt(1,Cmd::Idle),start,start);
    d.arm(false,start);
    Packet held{Tag,77,1,Cmd::Forward,digital(Cmd::Forward)};
    for (uint32_t t=0;t<=300;t+=10) {
      if (t%Period==0) {
        ++held.number;
        assert(d.input(held,start+t,start+t));
      }
      motion.frame(d,start+t);
    }
    int prev=30;
    for (uint32_t gap=10;gap<=200;gap+=10) {
      const uint32_t now=start+300+gap;
      assert(!d.input(held,now,now));  // A duplicate cannot keep the motor alive.
      const auto m=motion.frame(d,now);
      if (gap<=90) assert(m.v[0]==30);
      else assert(m.v[0]<prev);
      if (gap==200) assert(!m.v[0] && d.mode==Mode::Locked);
      prev=m.v[0];
    }
    ++held.number;
    d.input(held,start+510,start+510);
    assert(d.mode==Mode::Locked && d.output==Cmd::Idle);
    d.arm(false,start+520);
    assert(d.mode==Mode::Locked);
    d.input(pkt(++held.number,Cmd::Idle),start+530,start+530);
    d.arm(true,start+535);
    assert(d.mode==Mode::Auto);
    d.tick(start+730);
    assert(d.mode==Mode::Locked && d.output==Cmd::Idle);
  }
}

int main() {
  testRadioGaps();
  testContinuous();
  testHeading();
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
  assert(joystickInput(-900,0).direction()==Cmd::Right && joystickInput(900,0).direction()==Cmd::Left);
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
    uint32_t now = 350+i*50;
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
  assert(joystickInput(0, 0).direction()==Cmd::Idle && joystickInput(650,-650).direction()==Cmd::Idle);
  assert(joystickInput(-2000,300).direction()==Cmd::Right && joystickInput(2500,0).direction()==Cmd::Left);
  assert(joystickInput(-10,-2000).direction()==Cmd::Back && joystickInput(0,1200).direction()==Cmd::Forward);
  std::puts("OK: arming, packet age/order, radio loss, timeout, release, stop, sender reboot, auto, wrap, inputs, motor directions and power");
}
