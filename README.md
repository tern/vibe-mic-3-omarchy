# Vibe Mic 3 for Omarchy Linux

> **參考來源**：本專案參考並移植自 **Vibe Mic 3**（[JosssphZhou/dji-vibe-mic](https://github.com/JosssphZhou/dji-vibe-mic)，MIT 授權），並沿用其上游 [Misakago/dji-vibe-mic](https://github.com/Misakago/dji-vibe-mic) 與 [SanMurakami/mic3-bridge](https://github.com/SanMurakami/mic3-bridge) 的協定解析與安全保護邏輯。

這是 Vibe Mic 3 的輕量 C++17 Omarchy Linux 移植版，支援 **DJI Mic 3 接收器（`2ca3:4015`）** 的兩顆發射器按鍵：

| 發射器動作 | 預設行為 | 運作方式 |
| --- | --- | --- |
| **配對鍵單擊** | 切換 Omarchy 內建聽寫 | `evdev` 獨佔監聽 `KEY_VOLUMEUP`/`KEY_VOLUMEDOWN`（`EVIOCGRAB`）→ 呼叫 `omarchy-dictation toggle`（若無則回退 `voxtype record toggle`） |
| **電源鍵單擊** | `Return`（回車） | `libusb` 偵測開始內錄 → 送出停錄並等待確認 → 呼叫 `wtype -k Return` |
| **電源鍵雙擊** | `Ctrl + Z`（復原） | `libusb` 偵測降噪切換 → 還原原降噪狀態並等待確認 → 呼叫 `wtype -M ctrl -k z -m ctrl` |

> **安全提醒**：要保留正常內錄時，請先執行 `vibe-mic-3 pause`。電源鍵單擊會送出回車，可能直接送出聊天訊息；單擊也可能留下短錄音檔，本程式不會刪除錄音。

## 1. 在 Omarchy Linux 安裝

將整個 `vibe-mic-3-omarchy` 資料夾複製到 Omarchy 機器後執行：

```bash
cd vibe-mic-3-omarchy
chmod +x install-omarchy.sh uninstall-omarchy.sh test.sh
./install-omarchy.sh
```

安裝腳本會自動：
1. 用 `pacman --needed` 安裝缺少的 `libusb`、`wtype`、`base-devel`、`pkgconf`。
2. 跑離線單元測試 `./test.sh` 並編譯 `vibe-mic-3`。
3. 安裝執行檔到 `~/.local/bin/vibe-mic-3`。
4. 複製預設設定到 `~/.config/vibe-mic-3/config`（若已存在則保留）。
5. 安裝 udev 規則 `/etc/udev/rules.d/99-dji-mic3.rules`（讓目前登入使用者免 `sudo` 存取 USB 與 `event*`）。
6. 安裝並啟用 `systemd --user` 服務 `vibe-mic-3.service`（預設啟動後**保持暫停監聽**）。

如果剛裝完還沒抓到權限，請拔插一次 DJI Mic 3 USB 接收器。

## 2. 使用前：確認接收器設定

要啟用電源鍵映射，請在 DJI Mic 3 接收器螢幕的「發射器設定」確認：
- **開啟**：按鍵內錄生效、按鍵降噪生效
- **關閉**：循環內錄、開機自動內錄、低電量自動內錄
- 確認發射器仍有剩餘內錄空間，且**目前不在內錄中**

如果只想用配對鍵控制語音聽寫，請編輯 `~/.config/vibe-mic-3/config` 把 `ENABLE_POWER_TAP=0` 與 `ENABLE_POWER_DOUBLE=0`，然後執行 `systemctl --user restart vibe-mic-3.service`。

## 3. 常用指令

```bash
vibe-mic-3 status      # 查看 JSON 狀態
vibe-mic-3 resume      # 開始監聽
vibe-mic-3 pause       # 暫停監聽
vibe-mic-3 toggle      # 切換暫停／監聽
vibe-mic-3 waybar      # 輸出 Waybar JSON
vibe-mic-3 reset-usb   # 若控制介面卡在 alt=1，手動重設為 alt=0
vibe-mic-3 self-test   # 離線自我測試
```

## 4. Hyprland 快捷鍵範例

在你的 Hyprland 設定中加入（可一鍵暫停／恢復監聽）：

```lua
-- ~/.config/hypr/bindings.lua（新版 Omarchy）
o.bind("SUPER + ALT + M", "Toggle Vibe Mic 3", "vibe-mic-3 toggle")
```

或舊版 `.conf`：

```ini
bindd = SUPER ALT, M, Toggle Vibe Mic 3, exec, vibe-mic-3 toggle
```

## 5. Waybar 模組範例

```jsonc
"custom/vibe-mic-3": {
  "exec": "vibe-mic-3 waybar",
  "interval": 2,
  "return-type": "json",
  "on-click": "vibe-mic-3 toggle"
}
```

回傳 `class` 包含：`paused`、`waiting`、`connected`、`warning`、`error`。

## 6. `wtype` 與 `ydotool` 說明

預設使用 Omarchy 內建預裝的 `wtype` 送出 `Return` 與 `Ctrl+Z`。如果某些 Electron／XWayland 應用程式不吃 `wtype`，可自行安裝 `ydotool` 並把 `~/.config/vibe-mic-3/config` 改為：

```bash
POWER_TAP_CMD="ydotool key 28:1 28:0"
POWER_DOUBLE_CMD="ydotool key 29:1 44:1 44:0 29:0"
```

## 7. 排錯

- **一直顯示 `waiting_for_transmitter`**：可能是上次異常中斷導致 USB Interface 4 卡在 `alt=1`。先執行 `vibe-mic-3 reset-usb` 或重新插拔 USB 接收器。
- **顯示 `permission_denied`**：重新插拔接收器讓 udev 規則生效，或確認 `loginctl` 顯示目前為活躍本地 session（`uaccess`）。
- **顯示 `unsafe_settings`**：代表接收器尚未關閉循環／開機／低電量自動內錄，或尚未開啟按鍵內錄／降噪。
- **顯示 `restore_failed`**：程式會自動暫停並發送通知。請手動檢查發射器錄音紅燈與降噪狀態。
- **確認系統log**：`journalctl --user -u vibe-mic-3.service -n 50`

## 8. 移除

```bash
./uninstall-omarchy.sh          # 保留設定檔
./uninstall-omarchy.sh --purge  # 連設定檔一起刪除
```

## 9. 參考與致謝

- **Vibe Mic 3**（[JosssphZhou/dji-vibe-mic](https://github.com/JosssphZhou/dji-vibe-mic)，MIT）：本專案的 USB 電源鍵橋接邏輯、去抖動演算法與安全保護設計皆參考並移植自 Vibe Mic 3。
- **[Misakago/dji-vibe-mic](https://github.com/Misakago/dji-vibe-mic)**（MIT，© 2026 Misakago）：原始配對鍵輸入與點擊去抖動邏輯。
- **[SanMurakami/mic3-bridge](https://github.com/SanMurakami/mic3-bridge)**（MIT，© 2026 MurakamiSan）：`src/bridge/` 標頭檔的 DJI Mic 3 狀態與按鍵設定解析器。
- **[libusb](https://github.com/libusb/libusb)**（LGPL 2.1+）：透過系統動態函式庫存取 USB 控制介面。

## 授權

本專案採 MIT 授權，見 [LICENSE](LICENSE) 與 [NOTICE.md](NOTICE.md)。
