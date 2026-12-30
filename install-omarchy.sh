#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

if ! command -v pacman >/dev/null 2>&1; then
  echo "ERROR: install-omarchy.sh expects Arch/Omarchy Linux with pacman." >&2
  exit 1
fi

MISSING=()
for pkg in libusb wtype base-devel pkgconf; do
  if ! pacman -Q "$pkg" >/dev/null 2>&1; then
    MISSING+=("$pkg")
  fi
done

if ((${#MISSING[@]} > 0)); then
  echo "Installing missing packages: ${MISSING[*]}"
  sudo pacman -S --needed "${MISSING[@]}"
fi

echo "Running offline unit tests..."
bash "$ROOT/test.sh"

echo "Building vibe-mic-3..."
make -C "$ROOT" clean all

echo "Installing binary to ~/.local/bin/vibe-mic-3..."
install -d "$HOME/.local/bin"
install -m 755 "$ROOT/vibe-mic-3" "$HOME/.local/bin/vibe-mic-3"

CFG_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/vibe-mic-3"
if [[ ! -f "$CFG_DIR/config" ]]; then
  echo "Creating default config at $CFG_DIR/config..."
  install -d "$CFG_DIR"
  install -m 644 "$ROOT/config/config.example" "$CFG_DIR/config"
else
  echo "Keeping existing config at $CFG_DIR/config"
fi

echo "Installing udev rules (requires sudo)..."
sudo install -m 644 "$ROOT/systemd/99-dji-mic3.rules" /etc/udev/rules.d/99-dji-mic3.rules
sudo udevadm control --reload-rules
sudo udevadm trigger --subsystem-match=usb --subsystem-match=input

echo "Installing systemd user service..."
SERVICE_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/systemd/user"
install -d "$SERVICE_DIR"
install -m 644 "$ROOT/systemd/vibe-mic-3.service" "$SERVICE_DIR/vibe-mic-3.service"
systemctl --user daemon-reload
systemctl --user enable --now vibe-mic-3.service

echo ""
echo "Done! vibe-mic-3 is installed and running (starts paused by default)."
echo "  Check status:   vibe-mic-3 status"
echo "  Start listening: vibe-mic-3 resume"
echo "  Pause listening: vibe-mic-3 pause"
echo "  Replug the DJI Mic 3 USB receiver once if udev permissions have not applied yet."
