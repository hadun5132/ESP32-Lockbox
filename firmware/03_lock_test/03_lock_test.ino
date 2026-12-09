// 03 電磁鎖開鎖測試
// 在序列埠監控視窗輸入 u 並按 Enter → 開鎖 3 秒 → 自動上鎖
// D26 → 繼電器 IN1（高電平觸發）
// D34 → 分壓電阻（監看 5V）

const int RELAY_PIN = 26;
const int RELAY_ON  = HIGH;
const int RELAY_OFF = LOW;

const unsigned long UNLOCK_MS   = 3000;  // 每次開鎖通電 3 秒
const unsigned long COOLDOWN_MS = 5000;  // 兩次開鎖之間至少休息 5 秒

const int ADC_PIN = 34;
const float DIVIDER = 4.0;
const int SAMPLES = 64;

unsigned long lastUnlockEnd = 0;
bool hasUnlocked = false;

float readVoltage() {
  uint32_t sum = 0;
  for (int i = 0; i < SAMPLES; i++) {
    sum += analogReadMilliVolts(ADC_PIN);
    delay(2);
  }
  return (sum / (float)SAMPLES) / 1000.0 * DIVIDER;
}

void unlockOnce() {
  if (hasUnlocked && millis() - lastUnlockEnd < COOLDOWN_MS) {
    Serial.println("Please wait, lock is cooling down...");
    return;
  }
  Serial.println(">>> UNLOCK (relay ON)");
  digitalWrite(RELAY_PIN, RELAY_ON);
  delay(500);
  Serial.print("    5V rail while unlocked: ");
  Serial.print(readVoltage(), 2);
  Serial.println(" V");
  delay(UNLOCK_MS - 500);
  digitalWrite(RELAY_PIN, RELAY_OFF);
  lastUnlockEnd = millis();
  hasUnlocked = true;
  Serial.println("<<< LOCKED (relay OFF)");
  Serial.println("Type u + Enter to unlock again.");
}

void setup() {
  digitalWrite(RELAY_PIN, RELAY_OFF);  // 開機先確保上鎖
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, RELAY_OFF);

  Serial.begin(115200);
  delay(500);
  analogReadResolution(12);
  analogSetPinAttenuation(ADC_PIN, ADC_11db);

  Serial.println("=== Lock Test Start ===");
  Serial.print("5V rail: ");
  Serial.print(readVoltage(), 2);
  Serial.println(" V");
  Serial.println("Type u + Enter to unlock for 3 seconds.");
}

void loop() {
  if (Serial.available()) {
    char c = Serial.read();
    if (c == 'u' || c == 'U') {
      unlockOnce();
    }
  }
}
