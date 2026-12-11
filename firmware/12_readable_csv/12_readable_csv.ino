// 12 雙鎖網頁控制 + 登入驗證 + 過熱保護 + 狀態資訊 + 操作紀錄（存快閃記憶體）+ 好讀的 CSV 下載
// 操作紀錄：
//   - 每一筆都寫進 ESP32 快閃記憶體（LittleFS）的 /log.csv，斷電重開也還在
//   - /log.csv 滿 2000 筆就改名成 /log_old.csv（舊的那份刪掉），所以最多保留約 4000 筆
//   - 記憶體裡另外放最近 30 筆，給網頁快速顯示
//   - /log 回傳最近 30 筆 JSON；/log/download 下載完整 CSV（時間轉成年月日、事件用中文，Excel 直接開）
// /status 回傳 JSON：每把鎖的狀態與開鎖次數、Wi-Fi 訊號、IP、開機時間（之後給車上電腦用）
// 過熱保護（三層）：
//   1. 每次開鎖後冷卻 10 秒
//   2. 每把鎖 5 分鐘內最多開 5 次
//   3. 看門狗：繼電器不管什麼原因通電超過 5 秒，強制斷電
// 打開網頁時要先輸入帳號密碼（HTTP Basic 驗證），通過後才能看狀態、開鎖
// Wi-Fi 與網頁帳密放在 secrets.h（不會上傳到 GitHub），範本見 secrets.example.h
// 鎖 1：D26 → 繼電器 IN1（COM1 / NO1）
// 鎖 2：D27 → 繼電器 IN2（COM2 / NO2）
// 繼電器為高電平觸發：HIGH = 開鎖

#include <WiFi.h>
#include <WebServer.h>
#include <time.h>
#include <LittleFS.h>
#include <Preferences.h>
#include "secrets.h"   // 定義 WIFI_SSID、WIFI_PASSWORD、WEB_USER、WEB_PASSWORD

const int RELAY_ON  = HIGH;
const int RELAY_OFF = LOW;

const unsigned long UNLOCK_MS   = 3000;  // 開鎖通電 3 秒
const unsigned long COOLDOWN_MS = 10000;  // 同一把鎖兩次開鎖至少間隔 10 秒
const unsigned long MAX_ON_MS   = 5000;   // 看門狗：通電超過 5 秒一定強制斷電
const int           MAX_UNLOCKS_IN_WINDOW = 5;        // 視窗內最多開鎖次數
const unsigned long WINDOW_MS   = 5UL * 60UL * 1000UL; // 視窗長度：5 分鐘

const int LOCK_COUNT = 2;

struct Lock {
  int pin;
  bool unlocked;
  bool hasUnlocked;
  unsigned long unlockStart;
  unsigned long lastUnlockEnd;
  unsigned long history[MAX_UNLOCKS_IN_WINDOW];  // 最近幾次開鎖的時間
  int historyCount;
  int historyNext;
  unsigned long totalUnlocks;   // 開機以來開鎖次數
};

Lock locks[LOCK_COUNT] = {
  {26, false, false, 0, 0, {0}, 0, 0, 0},   // 鎖 1
  {27, false, false, 0, 0, {0}, 0, 0, 0},   // 鎖 2
};

WebServer server(80);

// ===== 操作紀錄 =====
const int LOG_SIZE = 30;              // 記憶體裡保留最近 30 筆
const char* LOG_FILE = "/log.csv";
const char* LOG_OLD  = "/log_old.csv";
const int LOG_FILE_MAX_LINES = 2000;  // 一個檔案最多 2000 筆

struct LogEntry {
  unsigned long epoch;    // 網路時間（還沒校時成功時為 0）
  unsigned long boot;     // 第幾次開機
  unsigned long upSec;    // 開機後第幾秒
  int lock;               // 1、2；0 = 系統事件
  char event[16];         // 事件代碼
  char ip[16];            // 操作者的 IP
};

LogEntry logs[LOG_SIZE];
int logCount = 0;
int logNext = 0;

bool fsOk = false;
int fileLines = 0;
unsigned long bootNo = 0;

void copyStr(char* dst, const char* src, size_t n) {
  strncpy(dst, src, n - 1);
  dst[n - 1] = '\0';
}

// 放進記憶體的環狀紀錄
void ramAdd(unsigned long epoch, unsigned long boot, unsigned long up, int lock, const char* ev, const char* ip) {
  LogEntry& e = logs[logNext];
  e.epoch = epoch;
  e.boot = boot;
  e.upSec = up;
  e.lock = lock;
  copyStr(e.event, ev, sizeof(e.event));
  copyStr(e.ip, ip, sizeof(e.ip));
  logNext = (logNext + 1) % LOG_SIZE;
  if (logCount < LOG_SIZE) logCount++;
}

// 目前的檔案滿了：舊的刪掉，目前的改名成舊的
void rotateLogFile() {
  LittleFS.remove(LOG_OLD);
  LittleFS.rename(LOG_FILE, LOG_OLD);
  fileLines = 0;
  Serial.println("[LOG] log file rotated");
}

// 開機時：從快閃記憶體讀回紀錄，最新 30 筆放進記憶體
void loadLogs() {
  const char* files[2] = {LOG_OLD, LOG_FILE};
  for (int i = 0; i < 2; i++) {
    if (!LittleFS.exists(files[i])) continue;
    File f = LittleFS.open(files[i], "r");
    while (f.available()) {
      String line = f.readStringUntil('\n');
      unsigned long ep, bt, up;
      int lk;
      char ev[16], ip[16];
      if (sscanf(line.c_str(), "%lu,%lu,%lu,%d,%15[^,],%15s", &ep, &bt, &up, &lk, ev, ip) == 6) {
        ramAdd(ep, bt, up, lk, ev, ip);
        if (i == 1) fileLines++;
      }
    }
    f.close();
  }
  Serial.printf("[LOG] loaded, current file has %d lines\n", fileLines);
}

bool timeSynced() {
  return time(nullptr) > 1700000000;  // 2023 年之後才算校時成功
}

void addLog(int lock, const char* event, const String& ip) {
  unsigned long epoch = timeSynced() ? (unsigned long)time(nullptr) : 0;
  unsigned long up = millis() / 1000;
  ramAdd(epoch, bootNo, up, lock, event, ip.c_str());
  Serial.printf("[LOG] lock=%d event=%s ip=%s\n", lock, event, ip.c_str());

  if (!fsOk) return;
  File f = LittleFS.open(LOG_FILE, "a");
  if (!f) return;
  f.printf("%lu,%lu,%lu,%d,%s,%s\n", epoch, bootNo, up, lock, event, ip.c_str());
  f.close();
  fileLines++;
  if (fileLines >= LOG_FILE_MAX_LINES) rotateLogFile();
}

String clientIp() {
  return server.client().remoteIP().toString();
}

const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="zh-Hant">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>密碼箱控制</title>
<style>
  body{font-family:sans-serif;text-align:center;padding:20px;background:#f4f4f4;margin:0}
  h1{font-size:24px}
  .card{background:#fff;border-radius:16px;padding:20px;margin:16px auto;max-width:360px;box-shadow:0 2px 6px rgba(0,0,0,.1)}
  .name{font-size:20px;font-weight:bold}
  .status{font-size:26px;margin:16px 0;font-weight:bold}
  .locked{color:#c0392b}
  .unlocked{color:#27ae60}
  button{font-size:22px;padding:14px 36px;border:none;border-radius:12px;background:#2c7be5;color:#fff}
  button:disabled{background:#999}
  .msg{margin-top:12px;color:#555;min-height:1.4em}
  #net{color:#c0392b;min-height:1.4em}
  .count{color:#888;font-size:14px;margin-top:8px}
  .info{font-size:14px;color:#555;text-align:left;line-height:1.8}
  table{width:100%;border-collapse:collapse;font-size:13px}
  td{padding:4px 2px;border-bottom:1px solid #eee;text-align:left}
</style>
</head>
<body>
<h1>ESP32 密碼箱</h1>
<div id="net"></div>
<div class="card">
  <div class="name">鎖 1</div>
  <div class="status" id="s1">讀取中...</div>
  <button id="b1" onclick="unlock(1)">開鎖 3 秒</button>
  <div class="msg" id="m1"></div>
  <div class="count" id="c1"></div>
</div>
<div class="card">
  <div class="name">鎖 2</div>
  <div class="status" id="s2">讀取中...</div>
  <button id="b2" onclick="unlock(2)">開鎖 3 秒</button>
  <div class="msg" id="m2"></div>
  <div class="count" id="c2"></div>
</div>
<div class="card info">
  <div class="name">系統資訊</div>
  <div>開機時間：<span id="up">-</span></div>
  <div>Wi-Fi 訊號：<span id="rssi">-</span></div>
  <div>IP：<span id="ip">-</span></div>
  <div>開機次數：<span id="boot">-</span></div>
  <div>紀錄空間：<span id="storage">-</span></div>
</div>
<div class="card info">
  <div class="name">操作紀錄（最近 10 筆）</div>
  <table id="log"></table>
  <div style="margin-top:10px"><a href="/log/download">⬇️ 下載完整紀錄（CSV）</a></div>
</div>
<script>
function show(i, s){
  const st = document.getElementById('s'+i);
  if (s.unlocked) { st.textContent = '🔓 開鎖中'; st.className = 'status unlocked'; }
  else            { st.textContent = '🔒 已上鎖'; st.className = 'status locked'; }
  document.getElementById('b'+i).disabled = s.unlocked || s.cooldown > 0;
  const m = document.getElementById('m'+i);
  if (s.cooldown > 0) m.textContent = '保護中，' + Math.ceil(s.cooldown/1000) + ' 秒後可再開鎖';
  else if (!s.unlocked) m.textContent = '';
  document.getElementById('c'+i).textContent = '開機以來開鎖 ' + s.totalUnlocks + ' 次';
}
function fmtUptime(sec){
  const h = Math.floor(sec/3600), m = Math.floor(sec%3600/60), s = sec%60;
  return (h ? h + ' 小時 ' : '') + (h || m ? m + ' 分 ' : '') + s + ' 秒';
}
function fmtRssi(r){
  const q = r >= -60 ? '很好' : r >= -70 ? '良好' : r >= -80 ? '普通' : '很弱';
  return r + ' dBm（' + q + '）';
}
async function refresh(){
  try{
    const r = await fetch('/status');
    const d = await r.json();
    document.getElementById('net').textContent = '';
    show(1, d.locks[0]);
    show(2, d.locks[1]);
    document.getElementById('up').textContent = fmtUptime(d.uptimeSec);
    document.getElementById('rssi').textContent = fmtRssi(d.wifi.rssi);
    document.getElementById('ip').textContent = d.wifi.ip;
    document.getElementById('boot').textContent = '第 ' + d.boot + ' 次';
    document.getElementById('storage').textContent = d.storage.ok
      ? d.storage.usedKB + ' / ' + d.storage.totalKB + ' KB' : '⚠️ 無法使用';
  } catch(e) {
    document.getElementById('net').textContent = '⚠️ 連線中斷';
  }
}
async function unlock(i){
  document.getElementById('b'+i).disabled = true;
  const r = await fetch('/unlock?id='+i, {method:'POST'});
  document.getElementById('m'+i).textContent = await r.text();
  refresh();
}
const EV = {
  BOOT: '系統開機', UNLOCK: '開鎖', AUTO_LOCK: '自動上鎖',
  WATCHDOG: '⚠️ 看門狗強制上鎖', DENY_COOLDOWN: '拒絕（冷卻中）', DENY_LIMIT: '拒絕（次數上限）'
};
function fmtTime(e){
  if (e.t > 0) return new Date(e.t * 1000).toLocaleString('zh-TW', {hour12:false});
  return '第 ' + e.boot + ' 次開機後 ' + e.up + ' 秒';
}
async function refreshLog(){
  try{
    const r = await fetch('/log');
    const d = await r.json();
    const rows = d.logs.slice(0, 10).map(e =>
      '<tr><td>' + fmtTime(e) + '</td><td>' + (e.lock ? '鎖 ' + e.lock : '系統') +
      '</td><td>' + (EV[e.ev] || e.ev) + '</td><td>' + (e.ip === '-' ? '' : e.ip) + '</td></tr>');
    document.getElementById('log').innerHTML = rows.join('') || '<tr><td>目前沒有紀錄</td></tr>';
  } catch(e) {}
}
setInterval(refreshLog, 3000);
refreshLog();
setInterval(refresh, 1000);
refresh();
</script>
</body>
</html>
)rawliteral";

unsigned long cooldownLeft(const Lock& l) {
  if (!l.hasUnlocked) return 0;
  unsigned long passed = millis() - l.lastUnlockEnd;
  return passed < COOLDOWN_MS ? COOLDOWN_MS - passed : 0;
}

// 5 分鐘內開滿 5 次時，要等最早那次超過 5 分鐘才能再開
unsigned long rateLimitLeft(const Lock& l) {
  if (l.historyCount < MAX_UNLOCKS_IN_WINDOW) return 0;
  unsigned long oldest = l.history[l.historyNext];  // 環狀陣列中最舊的一筆
  unsigned long passed = millis() - oldest;
  return passed < WINDOW_MS ? WINDOW_MS - passed : 0;
}

// 還要等多久才能開鎖（取冷卻和次數限制中較久的）
unsigned long waitLeft(const Lock& l) {
  unsigned long a = cooldownLeft(l);
  unsigned long b = rateLimitLeft(l);
  return a > b ? a : b;
}

void recordUnlock(Lock& l) {
  l.history[l.historyNext] = millis();
  l.historyNext = (l.historyNext + 1) % MAX_UNLOCKS_IN_WINDOW;
  if (l.historyCount < MAX_UNLOCKS_IN_WINDOW) l.historyCount++;
}

void forceLock(Lock& l, int id, const char* reason, const char* logEvent) {
  digitalWrite(l.pin, RELAY_OFF);
  l.unlocked = false;
  l.hasUnlocked = true;
  l.lastUnlockEnd = millis();
  Serial.printf("<<< Lock %d LOCKED (%s)\n", id, reason);
  addLog(id, logEvent, "-");
}

// 檢查登入；沒登入就讓瀏覽器跳出帳密視窗，回傳 false
bool checkAuth() {
  if (server.authenticate(WEB_USER, WEB_PASSWORD)) return true;
  server.requestAuthentication(BASIC_AUTH, "Lockbox", "需要登入");
  return false;
}

void handleRoot() {
  if (!checkAuth()) return;
  server.send_P(200, "text/html; charset=utf-8", PAGE);
}

void handleStatus() {
  if (!checkAuth()) return;
  String json = "{\"uptimeSec\":";
  json += String(millis() / 1000);
  json += ",\"wifi\":{\"connected\":";
  json += (WiFi.status() == WL_CONNECTED) ? "true" : "false";
  json += ",\"rssi\":";
  json += String((long)WiFi.RSSI());
  json += ",\"ip\":\"";
  json += WiFi.localIP().toString();
  json += "\"},\"boot\":";
  json += String(bootNo);
  json += ",\"storage\":{\"ok\":";
  json += fsOk ? "true" : "false";
  json += ",\"usedKB\":";
  json += String((unsigned long)(fsOk ? LittleFS.usedBytes() / 1024 : 0));
  json += ",\"totalKB\":";
  json += String((unsigned long)(fsOk ? LittleFS.totalBytes() / 1024 : 0));
  json += "},\"locks\":[";
  for (int i = 0; i < LOCK_COUNT; i++) {
    if (i > 0) json += ",";
    json += "{\"unlocked\":";
    json += locks[i].unlocked ? "true" : "false";
    json += ",\"cooldown\":";
    json += String(waitLeft(locks[i]));
    json += ",\"totalUnlocks\":";
    json += String(locks[i].totalUnlocks);
    json += "}";
  }
  json += "]}";
  server.send(200, "application/json", json);
}

void handleUnlock() {
  if (!checkAuth()) return;
  int id = server.arg("id").toInt();          // 1 或 2
  if (id < 1 || id > LOCK_COUNT) {
    server.send(400, "text/plain; charset=utf-8", "鎖的編號錯誤");
    return;
  }
  Lock& l = locks[id - 1];
  if (l.unlocked) {
    server.send(409, "text/plain; charset=utf-8", "已經在開鎖中");
    return;
  }
  if (rateLimitLeft(l) > 0) {
    addLog(id, "DENY_LIMIT", clientIp());
    server.send(429, "text/plain; charset=utf-8", "5 分鐘內開太多次，保護電磁鎖中");
    return;
  }
  if (cooldownLeft(l) > 0) {
    addLog(id, "DENY_COOLDOWN", clientIp());
    server.send(429, "text/plain; charset=utf-8", "冷卻中，請稍等");
    return;
  }
  digitalWrite(l.pin, RELAY_ON);
  l.unlocked = true;
  l.unlockStart = millis();
  recordUnlock(l);
  l.totalUnlocks++;
  addLog(id, "UNLOCK", clientIp());
  Serial.printf(">>> Lock %d UNLOCK (from web)\n", id);
  server.send(200, "text/plain; charset=utf-8", "已開鎖，3 秒後自動上鎖");
}

void handleLog() {
  if (!checkAuth()) return;
  String json = "{\"timeSynced\":";
  json += timeSynced() ? "true" : "false";
  json += ",\"logs\":[";
  for (int k = 0; k < logCount; k++) {
    // 從最新的一筆往回讀
    int idx = (logNext - 1 - k + LOG_SIZE) % LOG_SIZE;
    LogEntry& e = logs[idx];
    if (k > 0) json += ",";
    json += "{\"t\":";
    json += String(e.epoch);
    json += ",\"boot\":";
    json += String(e.boot);
    json += ",\"up\":";
    json += String(e.upSec);
    json += ",\"lock\":";
    json += String((unsigned long)e.lock);
    json += ",\"ev\":\"";
    json += e.event;
    json += "\",\"ip\":\"";
    json += e.ip;
    json += "\"}";
  }
  json += "]}";
  server.send(200, "application/json", json);
}

// 下載完整紀錄（CSV，Excel 可開）
// 第 12 版：一行一行讀出來，轉成好讀的時間和中文事件名稱再送出
const char* eventZh(const char* ev) {
  if (!strcmp(ev, "BOOT"))          return "系統開機";
  if (!strcmp(ev, "UNLOCK"))        return "開鎖";
  if (!strcmp(ev, "AUTO_LOCK"))     return "自動上鎖";
  if (!strcmp(ev, "WATCHDOG"))      return "看門狗強制上鎖";
  if (!strcmp(ev, "DENY_COOLDOWN")) return "拒絕（冷卻中）";
  if (!strcmp(ev, "DENY_LIMIT"))    return "拒絕（次數上限）";
  return ev;
}

void sendFile(const char* path) {
  if (!LittleFS.exists(path)) return;
  File f = LittleFS.open(path, "r");
  while (f.available()) {
    String line = f.readStringUntil('\n');
    unsigned long epoch, boot, up;
    int lock;
    char ev[16], ip[16];
    if (sscanf(line.c_str(), "%lu,%lu,%lu,%d,%15[^,],%15s",
               &epoch, &boot, &up, &lock, ev, ip) != 6) continue;

    // 時間：有對到網路時間就轉成「2026-12-12 03:20:05」，沒有就留空
    char timeStr[24] = "";
    if (epoch > 0) {
      time_t t = (time_t)epoch;
      struct tm tmv;
      localtime_r(&t, &tmv);
      strftime(timeStr, sizeof(timeStr), "%Y-%m-%d %H:%M:%S", &tmv);
    }

    char out[160];
    snprintf(out, sizeof(out), "%s,%lu,%lu,%s,%s,%s\n",
             timeStr, boot, up,
             lock ? (lock == 1 ? "鎖 1" : "鎖 2") : "系統",
             eventZh(ev),
             strcmp(ip, "-") ? ip : "");
    server.sendContent(out);
  }
  f.close();
}

void handleLogDownload() {
  if (!checkAuth()) return;
  if (!fsOk) {
    server.send(500, "text/plain; charset=utf-8", "快閃記憶體無法使用");
    return;
  }
  server.sendHeader("Content-Disposition", "attachment; filename=lockbox_log.csv");
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "text/csv; charset=utf-8", "");
  // 開頭加 BOM，Excel 才知道是 UTF-8，中文不會變亂碼
  server.sendContent("\xEF\xBB\xBF");
  server.sendContent("時間,開機次數,開機後秒數,對象,事件,來源IP\n");
  sendFile(LOG_OLD);
  sendFile(LOG_FILE);
  server.sendContent("");
}

void setup() {
  // 開機先確保兩把都上鎖：先寫 LOW 再設成輸出
  for (int i = 0; i < LOCK_COUNT; i++) {
    digitalWrite(locks[i].pin, RELAY_OFF);
    pinMode(locks[i].pin, OUTPUT);
    digitalWrite(locks[i].pin, RELAY_OFF);
  }

  Serial.begin(115200);
  delay(500);

  // 開機次數（存在快閃記憶體，每次開機 +1）
  Preferences prefs;
  prefs.begin("lockbox", false);
  bootNo = prefs.getULong("boot", 0) + 1;
  prefs.putULong("boot", bootNo);
  prefs.end();

  // 快閃記憶體檔案系統；第一次使用會自動格式化
  fsOk = LittleFS.begin(true);
  if (fsOk) loadLogs();
  else Serial.println("[LOG] LittleFS FAILED, logs will not be saved");
  Serial.println();
  Serial.println("=== Lockbox 12: readable CSV ===");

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
    configTzTime("CST-8", "pool.ntp.org", "time.google.com");  // 台灣時間 UTC+8
    Serial.print("Open this in your browser: http://");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("WiFi FAILED");
  }

  server.on("/", HTTP_GET, handleRoot);
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/unlock", HTTP_POST, handleUnlock);
  server.on("/log", HTTP_GET, handleLog);
  server.on("/log/download", HTTP_GET, handleLogDownload);
  server.begin();
  addLog(0, "BOOT", "-");
}

void loop() {
  server.handleClient();

  // 每把鎖各自計時，時間到自動上鎖
  for (int i = 0; i < LOCK_COUNT; i++) {
    Lock& l = locks[i];
    if (l.unlocked && millis() - l.unlockStart >= UNLOCK_MS) {
      forceLock(l, i + 1, "auto", "AUTO_LOCK");
    }
    // 看門狗：不管程式哪裡出錯，腳位是 HIGH 超過 MAX_ON_MS 就強制斷電
    if (digitalRead(l.pin) == RELAY_ON && millis() - l.unlockStart >= MAX_ON_MS) {
      forceLock(l, i + 1, "WATCHDOG", "WATCHDOG");
    }
  }
}
