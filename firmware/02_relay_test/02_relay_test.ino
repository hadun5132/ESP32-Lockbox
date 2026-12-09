// 02 繼電器測試（第一路）＋ 同時監看 5V 電壓
// D26 → 繼電器 IN1（高電平觸發：HIGH = 繼電器動作）
// D34 → 分壓電阻（量降壓模組的 5V）

const int RELAY_PIN = 26;
const int RELAY_ON  = HIGH;
const int RELAY_OFF = LOW;

const int ADC_PIN = 34;
const float DIVIDER = 4.0;
const int SAMPLES = 64;

float readVoltage() {
  uint32_t sum = 0;
  for (int i = 0; i < SAMPLES; i++) {
    sum += analogReadMilliVolts(ADC_PIN);
    delay(2);
  }
  return (sum / (float)SAMPLES) / 1000.0 * DIVIDER;
}

void setup() {
  digitalWrite(RELAY_PIN, RELAY_OFF);  // 先設成關閉，再設為輸出，避免開機誤動作
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, RELAY_OFF);

  Serial.begin(115200);
  delay(500);
  analogReadResolution(12);
  analogSetPinAttenuation(ADC_PIN, ADC_11db);
  Serial.println("=== Relay Test Start ===");
}

void loop() {
  digitalWrite(RELAY_PIN, RELAY_ON);
  delay(300);
  Serial.print("Relay ON   | 5V rail: ");
  Serial.print(readVoltage(), 2);
  Serial.println(" V");
  delay(1700);

  digitalWrite(RELAY_PIN, RELAY_OFF);
  delay(300);
  Serial.print("Relay OFF  | 5V rail: ");
  Serial.print(readVoltage(), 2);
  Serial.println(" V");
  delay(1700);
}
