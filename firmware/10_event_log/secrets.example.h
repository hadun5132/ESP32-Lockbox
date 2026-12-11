// secrets.h 範本
// 使用方法：在 Arduino IDE 新增一個分頁，命名為 secrets.h，
// 把下面內容貼進去，再改成你自己的資料。
// secrets.h 已列在 .gitignore，不會被上傳到 GitHub。

#pragma once

// Wi-Fi（ESP32 只能連 2.4GHz）
#define WIFI_SSID      "你的WiFi名稱"
#define WIFI_PASSWORD  "你的WiFi密碼"

// 網頁登入帳號密碼（請自己取，不要和 Wi-Fi 密碼一樣）
#define WEB_USER       "admin"
#define WEB_PASSWORD   "請改成你自己的密碼"
