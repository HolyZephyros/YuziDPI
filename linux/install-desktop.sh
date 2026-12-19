#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ARCH="$(uname -m)"
SRC_BIN="${1:-$SCRIPT_DIR/yuzidpi-linux-${ARCH}}"

if [[ ! -f "$SRC_BIN" ]]; then
    echo "[!] Binary not found: $SRC_BIN"
    echo "    Run ./linux/build-linux.sh first or pass the binary path as an argument."
    exit 1
fi

BIN_DIR="$HOME/.local/bin"
ICON_DIR="$HOME/.local/share/icons/hicolor/64x64/apps"
APP_DIR="$HOME/.local/share/applications"

mkdir -p "$BIN_DIR" "$ICON_DIR" "$APP_DIR"
install -m 755 "$SRC_BIN" "$BIN_DIR/yuzidpi"
if [[ -f "$SCRIPT_DIR/assets/logo.png" ]]; then
    install -m 644 "$SCRIPT_DIR/assets/logo.png" "$ICON_DIR/yuzidpi.png"
fi

cat > "$APP_DIR/yuzidpi.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=YuziDPI
Comment=Smart Local Proxy & Network Packet Optimizer
Exec=$BIN_DIR/yuzidpi
Icon=yuzidpi
Terminal=false
Categories=Network;Utility;
StartupWMClass=yuzidpi
EOF

command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$APP_DIR" >/dev/null 2>&1 || true

echo "[OK] Installed:"
echo "     Binary:   $BIN_DIR/yuzidpi"
echo "     Launcher: $APP_DIR/yuzidpi.desktop"
