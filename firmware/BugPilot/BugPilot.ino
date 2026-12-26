#include <M5Unified.h>
#include "Drive.h"
#include "Radio.h"

namespace {
using namespace bug;
struct Rx { Packet data; uint32_t at; };
QueueHandle_t events = nullptr;
Drive drive;
bool autoSelected = false, linked = false, online = false, buttonsReady = false;
uint32_t lastDraw = 0, lastProbe = 0;
Cmd applied = Cmd::Stop;
uint32_t lastReport = 0;
char line[20];
size_t used = 0;

void report(uint32_t now) {
  Serial.printf("BUG version=Pilot1 board=StickC+ online=%d motors=%d radio=%d link=%d neutral=%d armed=%d moving=%d output=%s\n",
      online,MotorEnable,linked,drive.fresh(now),drive.ready(now),drive.mode!=Mode::Locked,
      MotorEnable && applied!=Cmd::Idle && applied!=Cmd::Stop,name(drive.output));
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
                    M5.Ex_I2C.scanID(0x38,100000));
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

bool writeDrive(Cmd cmd) {
  if (!MotorEnable) return true;
  const Motors out = mix(cmd);
  return M5.Ex_I2C.writeRegister(0x38,0x00,reinterpret_cast<const uint8_t*>(out.v),4,100000);
}

void actuate(uint32_t now) {
  if (!MotorEnable) {
    if (now - lastProbe >= 500) {
      lastProbe = now;
      online = M5.Ex_I2C.scanID(0x38,100000);
    }
    return;
  }
  if (!online) {
    drive.lock();
    if (now - lastProbe < 100) return;
    lastProbe = now;
    if (!M5.Ex_I2C.scanID(0x38,100000) || !writeDrive(Cmd::Idle)) return;
    online = true;
    applied = Cmd::Idle;
  }
  if (applied != drive.output) {
    if (writeDrive(drive.output)) {
      applied = drive.output;
      return;
    }
    // A failed transfer can leave the last PWM active. Keep trying zero.
    drive.lock();
    online = false;
    for (int attempt = 0; attempt < 3 && !writeDrive(Cmd::Idle); ++attempt) delay(2);
    return;
  }
  if (applied == Cmd::Idle && now - lastProbe >= 150) {
    lastProbe = now;
    if (!M5.Ex_I2C.scanID(0x38,100000)) {
      online = false;
      drive.lock();
    }
  }
}

void displayState(uint32_t now) {
  auto &lcd = M5.Display;
  lcd.setCursor(0,0);
  lcd.printf("%-18s\n", MotorEnable ? "Motors enabled" : "Preview only");
  lcd.printf("Base  %-12s\n", online ? "0x38 OK" : "NO ACK");
  lcd.printf("Radio %-12s\n", !linked ? "No peer" :
            drive.ready(now) ? "Neutral" : drive.fresh(now) ? "Input" : "No data");
  lcd.printf("%-7s %-10s\n", autoSelected ? "Auto" : "Remote",
            drive.mode == Mode::Locked ? "locked" : name(drive.output));
  lcd.println("Tap A select");
  lcd.println("Hold A run  B stop");
  lcd.println("USB stop / status");
}
}
void setup() {
  auto cfg = M5.config();
  cfg.internal_mic = cfg.internal_spk = false;
  M5.begin(cfg);
  Serial.begin(115200);
  M5.Display.setRotation(1);
  M5.Display.setTextSize(2);
  M5.Display.setTextColor(TFT_WHITE,TFT_BLACK);
  M5.BtnA.setHoldThresh(1000);
  if (M5.getBoard() != m5::board_t::board_M5StickCPlus ||
      !M5.Ex_I2C.begin(I2C_NUM_0,0,26)) {
    M5.Display.println("Check Stick/I2C");
    for (;;) delay(100);
  }
  if (MotorEnable) {
    for (int attempt = 0; attempt < 3 && !writeDrive(Cmd::Idle); ++attempt) delay(2);
  }
  events = xQueueCreate(8,sizeof(Rx));
  linked = events && radio(Stick,Pad) && esp_now_register_recv_cb(receivePacket) == ESP_OK;
}
void loop() {
  M5.update();
  drive.tick(millis());
  Rx r{};
  bool received = false;
  for (int i = 0; i < 8 && linked && xQueueReceive(events,&r,0) == pdTRUE; ++i) {
    drive.input(r.data,r.at,millis());
    received = true;
  }
  const uint32_t now = millis();
  usb(now);
  if (M5.BtnB.isPressed()) {
    drive.lock();
    buttonsReady = false;
  } else if (!buttonsReady) {
    buttonsReady = M5.BtnA.isReleased();
  } else if (drive.mode == Mode::Locked && (online || !MotorEnable)) {
    if (M5.BtnA.wasClicked()) autoSelected = !autoSelected;
    if (M5.BtnA.wasHold()) {
      drive.arm(autoSelected,now);
      buttonsReady = false;
    }
  }
  drive.tick(now);
  actuate(now);
  if (received && r.data.tag==Tag) {
    const Feedback f{Tag,r.data.session,r.data.number,drive.mode,drive.output,online,MotorEnable};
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
