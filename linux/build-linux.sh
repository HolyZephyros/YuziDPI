#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD_DIR="$SCRIPT_DIR/build"
ARCH="$(uname -m)"
OUT_BIN="${1:-$SCRIPT_DIR/yuzidpi-linux-${ARCH}}"

if ! command -v g++ >/dev/null 2>&1 || ! command -v pkg-config >/dev/null 2>&1; then
    echo "[!] Missing build tools (g++ / pkg-config)."
    echo "    Ubuntu/Debian: sudo apt install -y g++ pkg-config libgtk-3-dev libfontconfig1-dev"
    echo "    Fedora:        sudo dnf install -y gcc-c++ pkgconf-pkg-config gtk3-devel fontconfig-devel"
    echo "    Arch Linux:    sudo pacman -S --needed base-devel gtk3 fontconfig"
    exit 1
fi

if ! pkg-config --exists gtk+-3.0 fontconfig; then
    echo "[!] Missing GTK3 or Fontconfig development headers."
    echo "    Ubuntu/Debian: sudo apt install -y libgtk-3-dev libfontconfig1-dev"
    echo "    Fedora:        sudo dnf install -y gtk3-devel fontconfig-devel"
    echo "    Arch Linux:    sudo pacman -S --needed gtk3 fontconfig"
    exit 1
fi

mkdir -p "$BUILD_DIR"
cp "$ROOT_DIR/src/fonts/Inter-Regular.ttf"  "$BUILD_DIR/inter_regular.ttf"
cp "$ROOT_DIR/src/fonts/Inter-SemiBold.ttf" "$BUILD_DIR/inter_semibold.ttf"
cp "$SCRIPT_DIR/assets/logo.png"            "$BUILD_DIR/logo.png"

echo "[*] Embedding Inter v20 fonts and icon..."
(
    cd "$BUILD_DIR"
    ld -r -b binary -z noexecstack -o assets_res.o inter_regular.ttf inter_semibold.ttf logo.png
    objcopy --rename-section .data=.rodata,alloc,load,readonly,data,contents assets_res.o
)

# Use static libstdc++/libgcc when available for maximum cross-distro portability
EXTRA_LINK_FLAGS=""
if g++ -x c++ - -fno-pie -no-pie -static-libstdc++ -static-libgcc -o "$BUILD_DIR/probe_static" <<< 'int main(){return 0;}' >/dev/null 2>&1; then
    EXTRA_LINK_FLAGS="-static-libstdc++ -static-libgcc"
    rm -f "$BUILD_DIR/probe_static"
fi

echo "[*] Compiling YuziDPI universal native Linux binary ($ARCH, ET_EXEC, $EXTRA_LINK_FLAGS)..."
# shellcheck disable=SC2046
g++ -std=c++17 -O2 -fno-pie -no-pie $EXTRA_LINK_FLAGS \
    -Wall -Wextra -Wno-unused-parameter -Wl,--as-needed \
    "$SCRIPT_DIR/src/main.cpp" \
    "$SCRIPT_DIR/src/dpi_engine.cpp" \
    "$BUILD_DIR/assets_res.o" \
    -o "$OUT_BIN" \
    $(pkg-config --cflags --libs gtk+-3.0 fontconfig) -lpthread -ldl

chmod +x "$OUT_BIN"
rm -rf "$BUILD_DIR"

echo "[OK] Build complete: $OUT_BIN ($(stat -c%s "$OUT_BIN") bytes)"
