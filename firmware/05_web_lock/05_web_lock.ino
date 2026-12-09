// 步驟 5b：網頁按鈕控制電磁鎖
// 手機或電腦連同一個 Wi-Fi，打開 ESP32 的 IP，按按鈕開鎖 3 秒後自動上鎖
// D26 → 繼電器 IN1（高電平觸發：HIGH = 開鎖）

#include <WiFi.h>
#include <WebServer.h>

const char* WIFI_SSID     = "你的WiFi名稱";
const char* WIFI_PASSWORD = "你的WiFi密碼";

const int RELAY_PIN = 26;
const int RELAY_ON  = HIGH;
const int RELAY_OFF = LOW;

const unsigned long UNLOCK_MS   = 3000;  // 開鎖通電 3 秒
const unsigned long COOLDOWN_MS = 5000;  // 兩次開鎖至少間隔 5 秒

WebServer server(80);

bool unlocked = false;
bool hasUnlocked = false;
unsigned long unlockStart = 0;
unsigned long lastUnlockEnd = 0;

const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="zh-Hant">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>密碼箱控制</title>
<style>
  body{font-family:sans-serif;text-align:center;padding:24px;background:#f4f4f4}
  h1{font-size:24px}
  #status{font-size:30px;margin:28px 0;font-weight:bold}
  .locked{color:#c0392b}
  .unlocked{color:#27ae60}
  button{font-size:24px;padding:16px 40px;border:none;border-radius:12px;background:#2c7be5;color:#fff}
  button:disabled{background:#999}
  #msg{margin-top:16px;color:#555;min-height:1.5em}
</style>
</head>
<body>
<h1>ESP32 密碼箱</h1>
<div id="status">讀取中...</div>
<button id="btn" onclick="unlock()">開鎖 3 秒</button>
<div id="msg"></div>
<script>
async function refresh(){
  try{
    const r = await fetch('/status');
    const s = await r.json();
    const st = document.getElementById('status');
    if (s.unlocked) { st.textContent = '🔓 開鎖中'; st.className = 'unlocked'; }
    else            { st.textContent = '🔒 已上鎖'; st.className = 'locked'; }
    document.getElementById('btn').disabled = s.unlocked || s.cooldown > 0;
    if (s.cooldown > 0) {
      document.getElementById('msg').textContent = '冷卻中，' + Math.ceil(s.cooldown / 1000) + ' 秒後可再開鎖';
    } else if (!s.unlocked) {
      document.getElementById('msg').textContent = '';
    }
  } catch(e) {
    document.getElementById('status').textContent = '⚠️ 連線中斷';
    document.getElementById('status').className = '';
  }
}
async function unlock(){
  document.getElementById('btn').disabled = true;
  const r = await fetch('/unlock', {method:'POST'});
  document.getElementById('msg').textContent = await r.text();
  refresh();
}
setInterval(refresh, 1000);
refresh();
</script>
</body>
</html>
)rawliteral";

unsigned long cooldownLeft() {
  if (!hasUnlocked) return 0;
  unsigned long passed = millis() - lastUnlockEnd;
  return passed < COOLDOWN_MS ? COOLDOWN_MS - passed : 0;
}

void handleRoot() {
  server.send_P(200, "text/html; charset=utf-8", PAGE);
}

void handleStatus() {
  String json = "{\"unlocked\":";
  json += unlocked ? "true" : "false";
  json += ",\"cooldown\":";
  json += String(cooldownLeft());
  json += "}";
  server.send(200, "application/json", json);
}

void handleUnlock() {
  if (unlocked) {
    server.send(409, "text/plain; charset=utf-8", "已經在開鎖中");
    return;
  }
  if (cooldownLeft() > 0) {
    server.send(429, "text/plain; charset=utf-8", "冷卻中，請稍等");
    return;
  }
  digitalWrite(RELAY_PIN, RELAY_ON);
  unlocked = true;
  unlockStart = millis();
  Serial.println(">>> UNLOCK (from web)");
  server.send(200, "text/plain; charset=utf-8", "已開鎖，3 秒後自動上鎖");
}

void setup() {
  digitalWrite(RELAY_PIN, RELAY_OFF);  // 開機先確保上鎖
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, RELAY_OFF);

  Serial.begin(115200);
  delay(500);
  Serial.println();
  Serial.println("=== Web Lock Start ===");

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Connecting");
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("Open this in your browser: http://");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("WiFi FAILED");
  }

  server.on("/", HTTP_GET, handleRoot);
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/unlock", HTTP_POST, handleUnlock);
  server.begin();
}

void loop() {
  server.handleClient();

  // 時間到自動上鎖（不用 delay，網頁才不會卡住）
  if (unlocked && millis() - unlockStart >= UNLOCK_MS) {
    digitalWrite(RELAY_PIN, RELAY_OFF);
    unlocked = false;
    hasUnlocked = true;
    lastUnlockEnd = millis();
    Serial.println("<<< LOCKED (auto)");
  }
}
