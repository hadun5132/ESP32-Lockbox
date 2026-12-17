// 13 連線測試：ESP32 能不能連到外送網站（go-by-myself）
// 這是「只測連線」的小程式，不會開鎖：開機一定讓兩路繼電器保持斷電（上鎖）。
// 測試內容：
//   1. 連上 Wi-Fi
//   2. 用 HTTPS 打開網站首頁（Vercel staging）→ 預期 200
//   3. 用 HTTPS 呼叫車輛 API（Supabase robot-api），故意不帶金鑰 → 預期 401
//      401 代表「連到了，但對方說你沒登入」，這正是我們要的：網路是通的。
// 序列埠輸入 p 可以再測一次。
// 注意：這版為了先測通，用 setInsecure() 跳過憑證檢查；正式版會改成驗證憑證。
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include "secrets.h"   // 只用到 WIFI_SSID、WIFI_PASSWORD

const int RELAY_PINS[2] = {26, 27};

const char* SITE_URL = "https://go-by-myself-website-git-staging-hsuanisgay.vercel.app/";
const char* API_URL  = "https://aiuajbflpwdzkaeeocab.supabase.co/functions/v1/robot-api";

void testUrl(const char* name, const char* url) {
  WiFiClientSecure client;
  client.setInsecure();          // 只測連線用，之後要改成驗證憑證
  HTTPClient http;
  http.setTimeout(10000);

  Serial.printf("\n[%s]\n  %s\n", name, url);
  unsigned long t0 = millis();
  if (!http.begin(client, url)) {
    Serial.println("  ❌ 無法建立連線");
    return;
  }
  int code = http.GET();
  unsigned long ms = millis() - t0;

  if (code > 0) {
    Serial.printf("  HTTP 狀態碼：%d（花了 %lu ms）\n", code, ms);
    if (code == 200)      Serial.println("  ✅ 連到了，網站正常回應");
    else if (code == 401) Serial.println("  ✅ 連到了（401 = 沒帶金鑰被拒，這是預期的）");
    else                  Serial.println("  ⚠️ 有連到，但狀態碼不是預期的，請截圖給我");
  } else {
    Serial.printf("  ❌ 連線失敗：%s\n", http.errorToString(code).c_str());
  }
  http.end();
}

void runTests() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Wi-Fi 沒連上，無法測試");
    return;
  }
  Serial.printf("\nIP：%s  訊號：%d dBm\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
  testUrl("1. 網站首頁", SITE_URL);
  testUrl("2. 車輛 API", API_URL);
  Serial.println("\n測試結束。輸入 p 再測一次。");
}

void setup() {
  // 開機先確保兩把都上鎖：先寫 LOW 再設成輸出
  for (int i = 0; i < 2; i++) {
    digitalWrite(RELAY_PINS[i], LOW);
    pinMode(RELAY_PINS[i], OUTPUT);
    digitalWrite(RELAY_PINS[i], LOW);
  }

  Serial.begin(115200);
  delay(500);
  Serial.println();
  Serial.println("=== Lockbox 13: cloud ping ===");

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Connecting");
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();
  runTests();
}

void loop() {
  if (Serial.available()) {
    char c = Serial.read();
    if (c == 'p' || c == 'P') runTests();
  }
}
