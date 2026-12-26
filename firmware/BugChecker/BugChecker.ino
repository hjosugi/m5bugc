// BugChecker: BugC / BugC2 と M5StickC 系の接続を確認する。
//
// 起動しただけでは脚は動かない。動かすのは次のどちらかだけ。
//   - ボタン A を 1 秒長押し: 4 つのモーターを 1 つずつ短く動かす
//   - USB シリアル (115200) で "arm" を送ってから 10 秒以内に動作コマンドを送る
// モーターは kPulseMs で必ず止まる。ボタン B と "stop" でもすぐ止まる。

#include <M5Unified.h>

namespace {

constexpr const char *kVersion = "1.0.0";

// StickC 系の HAT 端子: G0 = SDA、G26 = SCL
constexpr int kSda = 0;
constexpr int kScl = 26;
constexpr uint32_t kI2cFreq = 100000;

constexpr uint8_t kBugAddr = 0x38;
// BugC のレジスター。M5Hat-BugC の公開ヘッダーと同じ値。
constexpr uint8_t kRegMotor = 0x00;
constexpr uint8_t kRegLed = 0x10;
constexpr uint8_t kRegAdc12 = 0x30;

constexpr int8_t kSpeed = 40;
constexpr uint32_t kPulseMs = 250;
constexpr uint32_t kPauseMs = 350;
constexpr uint32_t kArmMs = 10000;

M5Canvas canvas(&M5.Display);
bool online = false;
float batteryVolts = 0;
uint32_t armedUntil = 0;
uint32_t lastPoll = 0;
uint32_t lastReport = 0;
String command;

struct Step {
  int8_t speed[4];
  const char *name;
};
Step queue[8];
int queueLength = 0;
int queueIndex = 0;
uint32_t stepStarted = 0;
bool stepMoving = false;
const char *status = "停止中";

const char *boardName() {
  switch (M5.getBoard()) {
    case m5::board_t::board_M5StickC: return "StickC";
    case m5::board_t::board_M5StickCPlus: return "StickC Plus";
    case m5::board_t::board_M5StickCPlus2: return "StickC Plus2";
    default: return "unknown";
  }
}

bool writeMotors(const int8_t (&speed)[4]) {
  return M5.Ex_I2C.writeRegister(kBugAddr, kRegMotor, reinterpret_cast<const uint8_t *>(speed), 4, kI2cFreq);
}

void writeLed(uint8_t index, uint8_t red, uint8_t green, uint8_t blue) {
  const uint8_t data[4] = {index, red, green, blue};
  M5.Ex_I2C.writeRegister(kBugAddr, kRegLed, data, sizeof(data), kI2cFreq);
}

void stopMotors() {
  const int8_t zero[4] = {0, 0, 0, 0};
  // 停止は届くまで繰り返す。
  for (int attempt = 0; attempt < 3 && !writeMotors(zero); ++attempt) {
    delay(2);
  }
  queueLength = queueIndex = 0;
  stepMoving = false;
  status = "停止中";
}

void poll() {
  const bool found = M5.Ex_I2C.scanID(kBugAddr, kI2cFreq);
  if (found && !online) {
    stopMotors();
    writeLed(0, 0, 24, 0);
    delay(10);
    writeLed(1, 0, 24, 0);
  }
  online = found;
  uint8_t raw[2] = {0, 0};
  if (online && M5.Ex_I2C.readRegister(kBugAddr, kRegAdc12, raw, sizeof(raw), kI2cFreq)) {
    // 分圧比は公式サンプルの値。電圧を返すのは BugC2 だけ。
    batteryVolts = (raw[0] | (raw[1] << 8)) / 4095.0f * 3.3f * 2.960784f;
  }
}

void report() {
  Serial.printf("BUG version=%s board=%s online=%d battery=%.2fV stick=%dmV armed=%d moving=%d\n", kVersion,
                boardName(), online, batteryVolts, static_cast<int>(M5.Power.getBatteryVoltage()),
                static_cast<int32_t>(armedUntil - millis()) > 0, stepMoving);
}

void addStep(int8_t a, int8_t b, int8_t c, int8_t d, const char *name) {
  if (queueLength < 8) {
    queue[queueLength++] = Step{{a, b, c, d}, name};
  }
}

void startQueue() {
  queueIndex = 0;
  stepMoving = false;
  stepStarted = millis() - kPauseMs;
}

void startMotorTest() {
  stopMotors();
  addStep(kSpeed, 0, 0, 0, "モーター 1");
  addStep(0, kSpeed, 0, 0, "モーター 2");
  addStep(0, 0, kSpeed, 0, "モーター 3");
  addStep(0, 0, 0, kSpeed, "モーター 4");
  startQueue();
}

void tickMotors(uint32_t now) {
  if (queueIndex >= queueLength) {
    return;
  }
  const uint32_t elapsed = now - stepStarted;
  if (stepMoving && elapsed >= kPulseMs) {
    const int8_t zero[4] = {0, 0, 0, 0};
    writeMotors(zero);
    stepMoving = false;
    stepStarted = now;
    if (++queueIndex >= queueLength) {
      stopMotors();
      Serial.println("DONE");
    }
  } else if (!stepMoving && elapsed >= kPauseMs) {
    status = queue[queueIndex].name;
    stepMoving = writeMotors(queue[queueIndex].speed);
    stepStarted = now;
    Serial.printf("STEP %d ok=%d\n", queueIndex + 1, stepMoving);
    if (!stepMoving) {
      stopMotors();
    }
  }
}

void draw() {
  canvas.fillSprite(TFT_BLACK);
  canvas.setFont(&fonts::lgfxJapanGothic_16);
  canvas.setTextColor(TFT_WHITE, TFT_BLACK);
  canvas.setCursor(0, 2);
  canvas.printf("%s\n", boardName());
  canvas.setTextColor(online ? TFT_GREEN : TFT_YELLOW, TFT_BLACK);
  canvas.println(online ? "BugC 接続" : "BugC なし");
  canvas.setTextColor(TFT_WHITE, TFT_BLACK);
  if (online) {
    canvas.printf("電池 %.2fV\n", batteryVolts);
  }
  canvas.println(status);
  if (canvas.height() > 160) {
    canvas.println();
    canvas.println("A 長押し:");
    canvas.println(" 脚を順に動かす");
    canvas.println("B: 停止");
  }
  canvas.pushSprite(0, 0);
}

// 接続の切り分け用。線を内部プルダウンで読んだ値と、応答したアドレスを出す。
void scan() {
  stopMotors();
  M5.Ex_I2C.release();
  pinMode(kSda, INPUT_PULLDOWN);
  pinMode(kScl, INPUT_PULLDOWN);
  delay(5);
  const int sda = digitalRead(kSda);
  const int scl = digitalRead(kScl);
  M5.Ex_I2C.begin(I2C_NUM_0, kSda, kScl);
  bool found[120] = {};
  M5.Ex_I2C.scanID(found, kI2cFreq);
  Serial.printf("SCAN sda=%d scl=%d", sda, scl);
  for (int address = 8; address < 0x78; ++address) {
    if (found[address]) {
      Serial.printf(" 0x%02X", address);
    }
  }
  Serial.println();
}

void handleCommand(const String &text) {
  const bool armed = static_cast<int32_t>(armedUntil - millis()) > 0;
  const int8_t s = kSpeed;
  if (text == "stop") {
    stopMotors();
    armedUntil = millis();
    Serial.println("STOPPED");
  } else if (text == "status") {
    poll();
    report();
  } else if (text == "scan") {
    scan();
  } else if (text == "arm") {
    armedUntil = millis() + kArmMs;
    Serial.println("ARMED 10s");
  } else if (text == "motors" || text == "forward" || text == "back" || text == "left" || text == "right") {
    if (!armed || !online) {
      Serial.println(online ? "REFUSED send arm first" : "REFUSED BugC not found");
      return;
    }
    if (text == "motors") {
      startMotorTest();
      return;
    }
    stopMotors();
    if (text == "forward") addStep(s, -s, s, -s, "前へ");
    if (text == "back") addStep(-s, s, -s, s, "後ろへ");
    if (text == "left") addStep(-s, -s, s, s, "左へ");
    if (text == "right") addStep(s, s, -s, -s, "右へ");
    startQueue();
  } else if (text.length()) {
    Serial.println("COMMANDS status scan arm motors forward back left right stop");
  }
}

}  // namespace

void setup() {
  auto config = M5.config();
  config.internal_spk = false;
  config.internal_mic = false;
  M5.begin(config);
  M5.BtnA.setHoldThresh(1000);
  Serial.begin(115200);
  M5.Ex_I2C.begin(I2C_NUM_0, kSda, kScl);
  stopMotors();
  canvas.createSprite(M5.Display.width(), M5.Display.height());
  poll();
  report();
  draw();
}

void loop() {
  M5.update();
  const uint32_t now = millis();
  if (M5.BtnB.wasPressed()) {
    stopMotors();
    Serial.println("STOPPED button");
  } else if (M5.BtnA.wasHold() && online) {
    startMotorTest();
  }
  while (Serial.available()) {
    const char character = static_cast<char>(Serial.read());
    if (character == '\n' || character == '\r') {
      handleCommand(command);
      command = "";
    } else if (command.length() < 16) {
      command += character;
    }
  }
  tickMotors(now);
  if (now - lastPoll >= 500 && !stepMoving) {
    lastPoll = now;
    poll();
    draw();
  }
  if (now - lastReport >= 2000) {
    lastReport = now;
    report();
  }
  delay(5);
}
