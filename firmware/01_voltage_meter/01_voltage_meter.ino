// 01 ESP32 簡易電壓計
// 4 顆 330Ω 串聯分壓，D34 量最下面一顆的電壓（總電壓的 1/4）
// 用途：沒有三用電表時，用來把 LM2596HV 調到 5V

const int ADC_PIN = 34;      // D34：只能當輸入，適合量電壓
const float DIVIDER = 4.0;   // 4 顆相同電阻 → 乘以 4 還原
const int SAMPLES = 64;      // 取 64 次平均

void setup() {
  Serial.begin(115200);
  delay(500);
  analogReadResolution(12);
  analogSetPinAttenuation(ADC_PIN, ADC_11db);  // 量測範圍約 0～3.1V
  Serial.println("=== ESP32 Voltage Meter Start ===");
}

void loop() {
  uint32_t sum = 0;
  for (int i = 0; i < SAMPLES; i++) {
    sum += analogReadMilliVolts(ADC_PIN);
    delay(2);
  }
  float pinV = (sum / (float)SAMPLES) / 1000.0;
  float inV  = pinV * DIVIDER;

  Serial.print("D34 pin: ");
  Serial.print(pinV, 3);
  Serial.print(" V   |   Measured: ");
  Serial.print(inV, 2);
  Serial.println(" V");

  delay(500);
}
