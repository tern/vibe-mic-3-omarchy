#!/usr/bin/env bash
set -euo pipefail

PURGE=0
if [[ "${1:-}" == "--purge" ]]; then
  PURGE=1
fi

if command -v systemctl >/dev/null 2>&1; then
  systemctl --user disable --now vibe-mic-3.service 2>/dev/null || true
fi

rm -f "${XDG_CONFIG_HOME:-$HOME/.config}/systemd/user/vibe-mic-3.service"
rm -f "$HOME/.local/bin/vibe-mic-3"

if [[ -f /etc/udev/rules.d/99-dji-mic3.rules ]]; then
  sudo rm -f /etc/udev/rules.d/99-dji-mic3.rules
  sudo udevadm control --reload-rules
fi

if command -v systemctl >/dev/null 2>&1; then
  systemctl --user daemon-reload 2>/dev/null || true
fi

if ((PURGE == 1)); then
  rm -rf "${XDG_CONFIG_HOME:-$HOME/.config}/vibe-mic-3"
  echo "Removed vibe-mic-3, udev rules, service, and config."
else
  echo "Removed vibe-mic-3, udev rules, and service (kept ~/.config/vibe-mic-3)."
fi
