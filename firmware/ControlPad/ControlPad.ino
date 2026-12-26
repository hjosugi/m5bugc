#include <M5Cardputer.h>
#include "Pad.h"
#include "Radio.h"

namespace {
using namespace bug;
bool connected = false, joystick = false, halted = false, heldG = false;
bool centered = false, heard = false;
uint32_t lastTx = 0, lastDraw = 0, sessionId = 0, counter = 0, lastAck = 0;
int16_t xy[2]{};
Guide guide;
Feedback feedback{};
QueueHandle_t replies;
char line[48];
size_t used = 0;

void receivePacket(const esp_now_recv_info_t *info, const uint8_t *bytes, int size) {
  if (!info || size != sizeof(Feedback) || memcmp(info->src_addr, Stick, 6) ||
      memcmp(info->des_addr, Pad, 6)) return;
  Feedback f;
  memcpy(&f, bytes, sizeof(f));
  if (f.tag == Tag && f.session == sessionId && f.output <= Cmd::Stop &&
      f.mode <= Mode::Auto) xQueueOverwrite(replies, &f);
}

bool linked(uint32_t now) { return heard && now-lastAck < Timeout; }

Cmd keyCommand() {
  auto &kb = M5Cardputer.Keyboard;
  if (kb.isKeyPressed(' ') || kb.isKeyPressed('x')) return Cmd::Stop;
  if (kb.isPressed() != 1) return Cmd::Idle;
  if (kb.isKeyPressed('w')) return Cmd::Forward;
  if (kb.isKeyPressed('s')) return Cmd::Back;
  if (kb.isKeyPressed('a')) return Cmd::Left;
  if (kb.isKeyPressed('d')) return Cmd::Right;
  if (kb.isKeyPressed('q')) return Cmd::SpinA;
  if (kb.isKeyPressed('e')) return Cmd::SpinB;
  return Cmd::Idle;
}

Cmd controls() {
  const Cmd key = keyCommand();
  if (key == Cmd::Stop || M5.BtnA.isPressed()) return Cmd::Stop;
  if (!joystick) return key;
  uint8_t button = 1;
  if (!M5.Ex_I2C.readRegister(0x63,0x50,reinterpret_cast<uint8_t*>(xy),4,100000) ||
      !M5.Ex_I2C.readRegister(0x63,0x20,&button,1,100000) || button == 0) return Cmd::Stop;
  Cmd stick = axis(xy[0],xy[1]);
  if (M5Cardputer.Keyboard.isPressed()) return stick == Cmd::Idle ? key : Cmd::Stop;
  return stick;
}

void stopPad() {
  guide.cancel();
  halted = true;
  centered = false;
}

void usb(uint32_t now, Cmd manual) {
  for (int i=0; i<48 && Serial.available(); ++i) {
    char c = Serial.read();
    if (c == '\r') continue;
    if (c != '\n') {
      if (used < sizeof(line)-1) line[used++] = c;
      else used = sizeof(line);
      continue;
    }
    if (used >= sizeof(line)) { used = 0; continue; }
    line[used] = 0;
    used = 0;
    const bool live = linked(now);
    if (!strcmp(line,"stop")) {
      stopPad();
      Serial.println("PAD stopped");
    } else if (!strcmp(line,"status")) {
      Serial.printf("PAD v=1 radio=%d joy=%d x=%d y=%d input=%s stop=%d guide=%d link=%d base=%d motors=%d remote=%d output=%s ticket=%08lx\n",
          connected,joystick,-int(xy[0]),int(xy[1]),name(manual),halted,guide.enabled,live,
          live && feedback.base,live && feedback.motors,live && feedback.mode==Mode::Remote,
          live ? name(feedback.output) : "unknown",(unsigned long)guide.offer(now,esp_random()));
    } else if (!strncmp(line,"step ",5)) {
      if (live && feedback.mode==Mode::Remote && feedback.output==Cmd::Idle &&
          !halted && manual==Cmd::Idle && guide.accept(line,now)) Serial.println("PAD accepted");
      else { stopPad(); Serial.println("PAD refused"); }
    }
  }
}

void displayState(Cmd c, uint32_t now) {
  auto &lcd = M5.Display;
  lcd.setCursor(0,0);
  lcd.printf("BugC  %-13s\n", !connected ? "Radio error" : !linked(now) ? "No Stick" :
             !feedback.motors ? "Preview" : !feedback.base ? "No base" :
             feedback.mode==Mode::Locked ? "Locked" : feedback.mode==Mode::Auto ? "Auto" : "Ready");
  lcd.printf("%-10s %-8s\n", joystick ? "Joystick2" : "Keys", guide.enabled ? "Guide" : "Manual");
  lcd.printf("Input  %-12s\n", name(c));
  lcd.printf("Stick  %-12s\n", !linked(now) ? "--" : feedback.mode==Mode::Locked ? "Locked" : name(feedback.output));
  lcd.println("WASD move  QE spin");
  lcd.println("G guide Space stop");
  lcd.printf("%-19s\n", halted ? "R reset at neutral" : "Press stick to stop");
}
}

void setup() {
  auto cfg = M5.config();
  cfg.internal_mic = cfg.internal_spk = false;
  M5Cardputer.begin(cfg, true);
  Serial.begin(115200);
  M5.Display.setRotation(1);
  M5.Display.setTextSize(2);
  M5.Display.setTextColor(TFT_WHITE,TFT_BLACK);
  M5.Ex_I2C.begin(I2C_NUM_0,2,1);
  delay(100);
  joystick = M5.Ex_I2C.scanID(0x63,100000);
  sessionId = esp_random();
  replies = xQueueCreate(1,sizeof(Feedback));
  connected = replies && M5.getBoard() == m5::board_t::board_M5CardputerADV &&
              radio(Pad,Stick) && esp_now_register_recv_cb(receivePacket)==ESP_OK;
}

void loop() {
  M5Cardputer.update();
  const Cmd manual = controls();
  const uint32_t now = millis();
  Feedback f;
  if (connected && xQueueReceive(replies,&f,0)==pdTRUE && counter-f.number < Timeout/Period &&
      (!heard || (f.number != feedback.number && f.number-feedback.number < 0x80000000u))) {
    feedback = f;
    lastAck = now;
    heard = true;
  }
  auto &kb = M5Cardputer.Keyboard;
  const bool g = kb.isPressed()==1 && kb.isKeyPressed('g');
  if (manual == Cmd::Stop || (guide.enabled && (!linked(now) ||
      feedback.mode!=Mode::Remote || manual!=Cmd::Idle || (kb.isPressed() && !g)))) stopPad();
  if (manual == Cmd::Idle) {
    centered = true;
    if (kb.isKeyPressed('r') && kb.isPressed()==1) halted = false;
    if (g && !heldG && !halted && linked(now) && feedback.mode==Mode::Remote) {
      if (guide.enabled) stopPad();
      else guide.enabled = true;
    }
  }
  heldG = g;
  usb(now,manual);
  Cmd cmd = halted || !centered ? Cmd::Stop : guide.enabled ? guide.command(now) : manual;
  if (connected && now-lastTx >= Period) {
    lastTx = now;
    const Packet p{Tag,sessionId,++counter,cmd,{}};
    esp_now_send(Stick,reinterpret_cast<const uint8_t*>(&p),sizeof(p));
  }
  if (now-lastDraw >= 120) {
    lastDraw = now;
    displayState(cmd,now);
  }
  delay(5);
}
