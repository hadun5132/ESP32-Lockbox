# 與 go-by-myself 外送網站整合計畫

> 目標：外送網站按下「開艙」時，密碼箱的鎖自動打開。
> 原則：不直接改原網站（ericchen2023/go-by-myself-website），之後複製一份到自己的 GitHub 再改。

## 整體概念（誰跟誰講話）

```
手機／網站（Supabase 雲端）
        │  ① 寄件人按「開艙」→ 網站產生 OPEN_COMPARTMENT 指令
        ▼
車上電腦（Jetson，跑 gateway/python_agent/agent.py）
        │  ② 車上程式定時去網站拿指令，拿到開艙指令
        │  ③ 透過 Wi-Fi 呼叫 ESP32：POST http://ESP32_IP/unlock?id=1
        ▼
ESP32 密碼箱 → 繼電器 → 電磁鎖開 3 秒後自動上鎖
        │  ④ ESP32 回「已開鎖」
        ▼
車上電腦回報網站：指令完成 → 網站流程往下走
```

- ESP32 **不直接連雲端**，只跟同一個網路裡的車上電腦講話，比較安全。
- 原網站已經有 `OPEN_COMPARTMENT` 指令，但資料庫目前把 GBM-01 設成 `has_compartment = false`（沒有艙門），所以現在是寄件人自己按「已放入」。裝上密碼箱後把它改成 `true`，流程就會改走開艙指令。

## ESP32 已經提供的介面（firmware 12）

| 網址 | 方法 | 用途 |
|---|---|---|
| `/unlock?id=1` 或 `id=2` | POST | 開鎖 3 秒，自動上鎖（有冷卻與次數保護） |
| `/status` | GET | 兩把鎖狀態、Wi-Fi、開機資訊（JSON） |
| `/log` | GET | 最近 30 筆操作紀錄（JSON） |
| `/log/download` | GET | 完整紀錄 CSV |

全部都要帳密（HTTP Basic，帳密放在 `secrets.h`）。

## 步驟

- [ ] 0. ESP32 自己連到網站（`firmware/13_cloud_ping`：首頁預期 200、車輛 API 不帶金鑰預期 401）
- [ ] 1. 用電腦 PowerShell 的 `curl.exe` 開鎖、讀狀態（模擬車上電腦，不需要網站程式）
- [ ] 2. 用 Python 小程式開鎖、讀狀態（之後直接搬進車上程式）
- [ ] 3. 把網站複製（Fork）到自己的 GitHub，下載到電腦，找到開艙指令的程式位置
- [ ] 4. 車上程式收到 `OPEN_COMPARTMENT` 時呼叫 ESP32，依結果回報完成或失敗
- [ ] 5. 在自己的副本上跑完整流程測試

## 注意

- 車上電腦的網站金鑰（`ROBOT_CLIENT_TOKEN`）跟 ESP32 帳密都**不能**放進 GitHub。
- 密碼箱會跟著車子震動：暫時用麵包板時要把杜邦線固定好，12V 線一律走螺絲端子。
