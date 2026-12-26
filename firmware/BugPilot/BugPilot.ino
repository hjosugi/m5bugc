#include <M5Unified.h>
#include "Motion.h"
#include "Radio.h"
#include "Robot.h"

namespace {
using namespace bug;
#if defined(ARDUINO_M5STACK_STICKC_PLUS2)
constexpr auto Board = m5::board_t::board_M5StickCPlus2;
constexpr const char *Model = "StickCPlus2";
#else
constexpr auto Board = m5::board_t::board_M5StickCPlus;
constexpr const char *Model = "StickC+";
#endif
constexpr uint8_t Base = 0x38;
constexpr uint32_t BusHz = 100000;
M5Canvas screen(&M5.Display);
bool buffered = false;
uint32_t packets = 0, lastAdc = 0;
int baseMv = 0;
Cmd incoming = Cmd::Idle;
struct Rx { Packet data; uint32_t at; };
QueueHandle_t events = nullptr;
Drive drive;
Motion motion;
Motors lastMotors{};
uint32_t lastGyro = 0;
bool autoSelected = false, linked = false, online = false, buttonsReady = false;
uint32_t lastDraw = 0, lastProbe = 0;
Cmd applied = Cmd::Stop;
uint32_t lastReport = 0;
char line[20];
size_t used = 0;

void report(uint32_t now) {
  Serial.printf("BUG version=Pilot1 board=%s online=%d motors=%d radio=%d link=%d neutral=%d armed=%d moving=%d output=%s input=%s rx=%lu base_mv=%d power=%d imu=%d bias_ok=%d spin=%d trim=%d age_ms=%lu\n",
      Model,online,MotorEnable,linked,drive.fresh(now),drive.ready(now),drive.mode!=Mode::Locked,
      MotorEnable && applied!=Cmd::Idle && applied!=Cmd::Stop,name(drive.output),name(incoming),(unsigned long)packets,baseMv,drive.power(),
      M5.Imu.isEnabled(),motion.heading.ready(now),motion.heading.sign(),motion.heading.correction(drive.output,now),(unsigned long)drive.age(now));
}

void usb(uint32_t now) {
  for (int n=0; n<32 && Serial.available(); ++n) {
    char c = Serial.read();
    if (c=='\r') continue;
    if (c!='\n') {
      if (used<sizeof(line)-1) line[used++] = c;
      else used = sizeof(line);
      continue;
    }
    if (used>=sizeof(line)) { used=0; continue; }
    line[used] = 0;
    used = 0;
    if (!strcmp(line,"stop")) {
      drive.lock();
      buttonsReady = false;
    } else if (drive.mode==Mode::Locked && !strcmp(line,"scan")) {
      Serial.printf("SCAN sda=%d scl=%d base=%d\n",digitalRead(0),digitalRead(26),
                    M5.Ex_I2C.scanID(Base,BusHz));
    } else if (!strcmp(line,"status")) report(now);
  }
}


void receivePacket(const esp_now_recv_info_t *info, const uint8_t *bytes, int size) {
  if (!info || size != sizeof(Packet) || memcmp(info->src_addr,Pad,6) ||
      memcmp(info->des_addr,Stick,6)) return;
  Rx r{};
  memcpy(&r.data,bytes,sizeof(Packet));
  r.at = millis();
  xQueueSend(events,&r,0);
}

bool writeDrive(Motors out) {
  if (!MotorEnable) return true;
  if (!M5.Ex_I2C.writeRegister(Base,0x00,reinterpret_cast<const uint8_t*>(out.v),4,BusHz))
    return false;
  lastMotors = out;
  return true;
}

void readGyro(uint32_t now) {
  if (!M5.Imu.isEnabled() || now-lastGyro < 10) return;
  lastGyro = now;
  if (M5.Imu.update() & m5::IMU_Class::sensor_mask_gyro) {
    const auto &data = M5.Imu.getImuData();
    motion.heading.sample(now,data.gyro.z,data.accel.z);
  }
}

void actuate(uint32_t now) {
  if (!MotorEnable) {
    if (now - lastProbe >= 500) {
      lastProbe = now;
      online = M5.Ex_I2C.scanID(Base,BusHz);
    }
    return;
  }
  if (!online) {
    drive.lock();
    if (now - lastProbe < 100) return;
    lastProbe = now;
    if (!M5.Ex_I2C.scanID(Base,BusHz) || !writeDrive({})) return;
    online = true;
    applied = Cmd::Idle;
  }
  const Motors next = motion.frame(drive,now);
  if (applied != drive.output || memcmp(next.v,lastMotors.v,sizeof(next.v)) != 0) {
    if (writeDrive(next)) {
      applied = drive.output;
      return;
    }
    // A failed transfer can leave the last PWM active. Keep trying zero.
    drive.lock();
    motion.reset(now);
    online = false;
    for (int attempt = 0; attempt < 3 && !writeDrive({}); ++attempt) delay(2);
    return;
  }
  if (applied == Cmd::Idle && now - lastProbe >= 150) {
    lastProbe = now;
    if (!M5.Ex_I2C.scanID(Base,BusHz)) {
      online = false;
      drive.lock();
    }
  }
}

void readBattery(uint32_t now) {
  if (!online) { baseMv = 0; return; }
  if (drive.output != Cmd::Idle || now-lastAdc < 1000) return;
  lastAdc = now;
  uint8_t raw[2]{};
  // K033-C P6: SDA=G0, SCL=G26. R10/R12 divide BAT by 151/51.
  if (!M5.Ex_I2C.readRegister(Base,0x30,raw,2,BusHz)) {
    baseMv = 0;
    return;
  }
  unsigned sample = raw[0] | (raw[1] << 8);
  baseMv = sample > 0 && sample <= 4095 ? (sample * 9771 + 2047) / 4095 : 0;
}

void displayState(uint32_t now) {
  // Draw a single frame offscreen so the controls and status change together.
  m5gfx::LovyanGFX &lcd = buffered ? static_cast<m5gfx::LovyanGFX&>(screen)
                                 : static_cast<m5gfx::LovyanGFX&>(M5.Display);
  const bool locked = drive.mode == Mode::Locked;
  const bool rx = drive.fresh(now);
  const bool stop = rx && incoming == Cmd::Stop;
  const bool fault = !online || stop || (!autoSelected && !rx);
  const uint16_t accent = fault ? 0xfba0 : locked ? 0x6e9f : 0x5f70;
  const char *headline = !online ? "NO BASE" : stop ? "STOP" :
      !locked ? (drive.output==Cmd::Idle ? "READY" : name(drive.output)) :
      !autoSelected && !rx ? "NO PAD" : "LOCKED";
  const char *hint = !online ? "台座の電源と接続を確認" :
      stop ? "スティックとキーを離す" :
      drive.mode == Mode::Remote && drive.ready(now) ? "A で出力変更  B で停止" :
      !locked ? "側面の B で停止" :
      !autoSelected && !rx ? "Cardputer を確認" :
      rx && !drive.ready(now) ? "スティックを中央に戻す" :
      autoSelected ? "A 短押しで手動に戻る" : "前面の A を 1 秒長押し";
  lcd.fillScreen(TFT_BLACK);
  lcd.setTextWrap(false);
  lcd.setTextColor(TFT_WHITE,TFT_BLACK);
  lcd.setTextSize(1);
  lcd.setFont(&fonts::lgfxJapanGothic_16);
  lcd.setCursor(7,5);
  lcd.print(MotorEnable ? RobotName : "確認版・出力なし");
  lcd.setFont(&fonts::Font0);
  lcd.setTextSize(2);
  lcd.setCursor(150,5);
  if (baseMv) lcd.printf("%d.%02d V",baseMv/1000,(baseMv%1000)/10);
  else lcd.print("--.-- V");
  lcd.drawFastHLine(6,26,228,0x528a);
  lcd.setTextColor(accent,TFT_BLACK);
  lcd.setTextSize(3);
  lcd.setCursor(7,36);
  lcd.print(headline);
  lcd.setTextColor(TFT_WHITE,TFT_BLACK);
  if (drive.mode == Mode::Remote) {
    lcd.setCursor(175,36);
    lcd.printf("P%d",drive.power());
  }
  lcd.setTextSize(2);
  lcd.setCursor(7,71);
  lcd.printf("%s  %s",autoSelected ? "Auto" : "Remote",
             !linked ? "RF error" : rx ? "Pad OK" : "No link");
  if (rx && linked && drive.mode==Mode::Remote) {
    lcd.setCursor(182,71);
    lcd.print(!motion.heading.ready(now) ? "--" : motion.heading.sign() ? "GYRO" : "Q/E");
  }
  lcd.drawFastHLine(6,96,228,0x528a);
  lcd.setTextSize(1);
  lcd.setFont(&fonts::lgfxJapanGothic_16);
  lcd.setCursor(7,107);
  lcd.print(hint);
  if (buffered) screen.pushSprite(0,0);
}
}
void setup() {
#if defined(ARDUINO_M5STACK_STICKC_PLUS2)
  pinMode(4, OUTPUT);
  digitalWrite(4, HIGH);  // Plus2 power hold when the USB cable is removed.
#endif
  auto cfg = M5.config();
  cfg.internal_mic = cfg.internal_spk = false;
  M5.begin(cfg);
  Serial.begin(115200);
  M5.Display.setRotation(1);
  M5.Display.setTextSize(2);
  M5.Display.setTextColor(TFT_WHITE,TFT_BLACK);
  M5.BtnA.setHoldThresh(1000);
  if (M5.getBoard() != Board ||
      !M5.Ex_I2C.begin(I2C_NUM_0,0,26)) {
    M5.Display.println("Check Stick/I2C");
    for (;;) delay(100);
  }
  if (MotorEnable) {
    for (int attempt = 0; attempt < 3 && !writeDrive({}); ++attempt) delay(2);
  }
  buffered = screen.createSprite(240,135) != nullptr;
  events = xQueueCreate(8,sizeof(Rx));
  linked = events && radio(Stick,Pad) && esp_now_register_recv_cb(receivePacket) == ESP_OK;
}
void loop() {
  M5.update();
  drive.tick(millis());
  Rx r{};
  Packet accepted{};
  bool received = false;
  for (int i = 0; i < 8 && linked && xQueueReceive(events,&r,0) == pdTRUE; ++i) {
    if (drive.input(r.data,r.at,millis())) {
      accepted = r.data;
      incoming = r.data.command;
      ++packets;
      received = true;
    }
  }
  const uint32_t now = millis();
  usb(now);
  if (M5.BtnB.isPressed()) {
    drive.lock();
    buttonsReady = false;
  } else if (!buttonsReady) {
    buttonsReady = M5.BtnA.isReleased();
  } else if (drive.mode == Mode::Remote) {
    if (M5.BtnA.wasClicked()) drive.cyclePower(now);
  } else if (drive.mode == Mode::Locked && (online || !MotorEnable)) {
    if (M5.BtnA.wasClicked()) autoSelected = !autoSelected;
    if (M5.BtnA.wasHold()) {
      drive.arm(autoSelected,now);
      buttonsReady = false;
    }
  }
  drive.tick(now);
  actuate(now);
  readGyro(now);
  readBattery(now);
  if (received) {
    const Feedback f{Tag,accepted.session,accepted.number,drive.mode,drive.output,online,MotorEnable};
    esp_now_send(Pad,reinterpret_cast<const uint8_t*>(&f),sizeof(f));
  }
  if (now-lastReport >= 1000 && drive.mode==Mode::Locked) {
    lastReport = now;
    report(now);
  }
  if (now - lastDraw >= 100) {
    lastDraw = now;
    displayState(now);
  }
  delay(3);
}
