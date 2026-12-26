#include <M5Cardputer.h>
#include "Pad.h"
#include "Radio.h"
#include "Robot.h"

namespace {
using namespace bug;
bool connected = false, joystick = false, heldG = false;
bool centered = false, heard = false;
uint32_t lastTx = 0, lastDraw = 0, sessionId = 0, counter = 0, lastAck = 0;
int16_t xy[2]{};
Control manualAxes{};
Guide guide;
StopGate gate;
M5Canvas screen(&M5.Display);
bool buffered = false;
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
  if (kb.isKeyPressed(' ') || kb.isKeyPressed('x') || kb.isKeyPressed('X')) return Cmd::Stop;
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
  manualAxes = digital(key);
  if (key == Cmd::Stop || M5.BtnA.isPressed()) return Cmd::Stop;
  if (!joystick) return key;
  uint8_t button = 1;
  if (!M5.Ex_I2C.readRegister(0x63,0x50,reinterpret_cast<uint8_t*>(xy),4,100000) ||
      !M5.Ex_I2C.readRegister(0x63,0x20,&button,1,100000) || button == 0) return Cmd::Stop;
  if (magnitude(xy[0])>4095 || magnitude(xy[1])>4095) return Cmd::Stop;
  const Control stick = joystickInput(xy[0],xy[1]);
  if (M5Cardputer.Keyboard.isPressed()) return stick.held ? Cmd::Stop : key;
  manualAxes = stick;
  return stick.direction();
}

void stopPad() {
  guide.cancel();
  gate.stop();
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
    } else if (!strcmp(line,"release")) {
      guide.release();
      Serial.println("PAD released");
    } else if (!strcmp(line,"status")) {
      Serial.printf("PAD v=1 radio=%d joy=%d x=%d y=%d input=%s stop=%d lock_ack=%d guide=%d link=%d base=%d motors=%d remote=%d output=%s dx=%d dy=%d continuous=1 hold=%d ticket=%08lx\n",
          connected,joystick,-int(xy[0]),int(xy[1]),name(manual),gate.latched,gate.latched && gate.confirmed,guide.enabled,live,
          live && feedback.base,live && feedback.motors,live && feedback.mode==Mode::Remote,
          live ? name(feedback.output) : "unknown",manualAxes.x,manualAxes.y,guide.holding,(unsigned long)guide.offer(now,esp_random()));
    } else if (!strncmp(line,"step ",5) || !strncmp(line,"hold ",5)) {
      if (live && feedback.mode==Mode::Remote && feedback.base && feedback.motors &&
          (feedback.output==Cmd::Idle || guide.holding) &&
          !gate.latched && manual==Cmd::Idle && guide.accept(line,now)) Serial.println("PAD accepted");
      else { stopPad(); Serial.println("PAD refused"); }
    }
  }
}

void displayState(Cmd manual, uint32_t now) {
  m5gfx::LovyanGFX &lcd = buffered ? static_cast<m5gfx::LovyanGFX&>(screen)
                                 : static_cast<m5gfx::LovyanGFX&>(M5.Display);
  const bool live = linked(now);
  const bool ready = live && feedback.mode == Mode::Remote && !gate.latched;
  const char *title, *hint, *extra;
  if (!connected || !live) {
    title = "NO LINK";
    hint = "Stick の電源を確認";
    extra = "BugPilot を起動";
  } else if (!feedback.base) {
    title = "NO BASE";
    hint = "台座の電源と接続を確認";
    extra = "Stick の差し込みを確認";
  } else if (gate.latched && (!gate.confirmed || manual != Cmd::Idle)) {
    title = "STOP";
    hint = "スティックを中央に戻す";
    extra = "キーとボタンを離す";
  } else if (feedback.mode == Mode::Locked || gate.latched) {
    title = "LOCKED";
    hint = manual == Cmd::Idle ? "Stick で Remote を確認" : "スティックを中央に戻す";
    extra = "Stick の A を 1 秒長押し";
  } else if (feedback.mode == Mode::Auto) {
    title = "AUTO";
    hint = "本体の B で停止";
    extra = "自動テスト中";
  } else {
    title = feedback.motors ? (guide.enabled ? "GUIDE" : "READY") : "PREVIEW";
    hint = !feedback.motors ? "確認版：モーター無効" :
           guide.enabled ? "PC からの操作中" : "倒す量で速度を調整";
    extra = "押し込みか本体 B で停止";
  }
  lcd.fillScreen(TFT_BLACK);
  lcd.setTextWrap(false);
  lcd.setFont(&fonts::Font0);
  lcd.setTextSize(3);
  lcd.setTextColor(ready ? 0x5f70 : live && feedback.base ? 0x6e9f : 0xfba0);
  lcd.setCursor(6,5);
  lcd.print(title);
  lcd.setTextColor(TFT_WHITE);
  lcd.setTextSize(2);
  lcd.setCursor(7,39);
  if (translation(manual)) lcd.printf("X%+4d  Y%+4d",manualAxes.x,manualAxes.y);
  else lcd.printf("Input  %s", name(manual));
  lcd.setCursor(7,59);
  lcd.printf("Stick  %s", !live ? "--" : feedback.mode==Mode::Locked ? "locked" : name(feedback.output));
  lcd.drawFastHLine(6,81,228,0x528a);
  lcd.setTextSize(1);
  lcd.setFont(&fonts::lgfxJapanGothic_16);
  lcd.setCursor(154,8);
  lcd.print(RobotName);
  lcd.setCursor(6,88);
  lcd.print(hint);
  lcd.setCursor(6,110);
  lcd.print(extra);
  if (buffered) screen.pushSprite(0,0);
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
  screen.setColorDepth(8);
  buffered = screen.createSprite(240,135) != nullptr;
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
  if (manual == Cmd::Stop || guide.expired(now) ||
      (!gate.latched && heard && feedback.mode==Mode::Remote && !linked(now)) ||
      (guide.enabled && (!linked(now) ||
      feedback.mode!=Mode::Remote || manual!=Cmd::Idle || (kb.isPressed() && !g)))) stopPad();
  const bool reset = kb.isPressed()==1 && (kb.isKeyPressed('r') || kb.isKeyPressed('R'));
  gate.observe(feedback, linked(now), manual == Cmd::Idle, reset);
  if (manual == Cmd::Idle) {
    centered = true;
    if (g && !heldG && !gate.latched && linked(now) && feedback.mode==Mode::Remote) {
      if (guide.enabled) stopPad();
      else guide.enabled = true;
    }
  }
  heldG = g;
  usb(now,manual);
  const Cmd requested = !centered ? Cmd::Stop : guide.enabled ? guide.command(now) : manual;
  if (connected && now-lastTx >= Period) {
    lastTx = now;
    const Cmd cmd = gate.outgoing(requested, counter + 1);
    Control axes{};
    if (cmd != Cmd::Idle && cmd != Cmd::Stop) {
      if (!guide.enabled) axes = manualAxes;
      else if (guide.holding) axes = digital(cmd);
    }
    const Packet p{Tag,sessionId,++counter,cmd,axes};
    esp_now_send(Stick,reinterpret_cast<const uint8_t*>(&p),sizeof(p));
  }
  if (now-lastDraw >= 120) {
    lastDraw = now;
    displayState(manual,now);
  }
  delay(5);
}
