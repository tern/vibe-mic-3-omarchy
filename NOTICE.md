# 來源與授權

`vibe-mic-3-omarchy` 是針對 Omarchy Linux（Arch + Hyprland/Wayland）移植的輕量 C++17 背景服務版本，保留上游 MIT 授權與版權聲明。

- [JosssphZhou/dji-vibe-mic](https://github.com/JosssphZhou/dji-vibe-mic)（MIT）：移植 `Sources/Bridge/usb.hpp`、`Sources/Bridge/power.cpp`、`Sources/Bridge/api.h`、`Sources/Core/Pulse.swift` 以及 `PowerLoop` 的安全保護邏輯。
- [Misakago/dji-vibe-mic v0.3.3](https://github.com/Misakago/dji-vibe-mic/tree/6e6e709974ea10b351b5349d309ed8d8cd697956)（MIT，© 2026 Misakago）：原始 USB 接收器配對鍵點擊去抖動邏輯。
- [SanMurakami/mic3-bridge](https://github.com/SanMurakami/mic3-bridge/tree/92840a2e407423caa55e0fd7dde7e0a392fea68a)（MIT，© 2026 MurakamiSan）：`src/bridge/` 目錄內的三個標頭檔（`DeviceSettings.hpp`、`MicIdentity.hpp`、`MicTelemetry.hpp`）負責識別與解析 DJI Mic 3 狀態及按鍵設定。授權見 [src/bridge/LICENSE](src/bridge/LICENSE)。
- [libusb](https://github.com/libusb/libusb)（LGPL 2.1+）：透過系統動態函式庫（`-lusb-1.0`）存取 USB 控制介面。

本專案與 DJI 無官方關聯。程式碼授權不授予任何商標權。
