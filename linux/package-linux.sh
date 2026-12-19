#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
SRC_BIN="${1:-$SCRIPT_DIR/yuzidpi-linux-x86_64}"
OUT_DIR="${2:-$PWD}"

if [[ ! -f "$SRC_BIN" ]]; then
    echo "[!] Binary not found: $SRC_BIN"
    exit 1
fi

VERSION="$(grep -oE 'YUZIDPI_VERSION_STR[[:space:]]+"[0-9.]+"' "$SCRIPT_DIR/src/ota_updater.h" | grep -oE '[0-9.]+')"
if [[ -z "$VERSION" ]]; then
    echo "[!] Failed to read version from linux/src/ota_updater.h"
    exit 1
fi

SRC_BIN="$(realpath "$SRC_BIN")"
OUT_DIR="$(realpath "$OUT_DIR")"
WORK_DIR="$(mktemp -d)"
trap 'rm -rf "$WORK_DIR"' EXIT

DESKTOP_FILE="$WORK_DIR/yuzidpi.desktop"
cat > "$DESKTOP_FILE" <<'EOF'
[Desktop Entry]
Type=Application
Name=YuziDPI
GenericName=Network Packet Optimizer
Comment=Smart Local Proxy & Network Packet Optimizer
Exec=/usr/bin/yuzidpi
Icon=yuzidpi
Terminal=false
Categories=Network;Utility;
StartupWMClass=yuzidpi
EOF

# ---------- 1. Build Debian / Ubuntu (.deb) ----------
echo "[*] Building Debian/Ubuntu package (yuzidpi-amd64.deb, v$VERSION)..."
DEB_ROOT="$WORK_DIR/deb-pkg"
mkdir -p "$DEB_ROOT/DEBIAN" \
         "$DEB_ROOT/usr/bin" \
         "$DEB_ROOT/usr/share/icons/hicolor/64x64/apps" \
         "$DEB_ROOT/usr/share/applications" \
         "$DEB_ROOT/usr/share/doc/yuzidpi"

install -m 755 "$SRC_BIN" "$DEB_ROOT/usr/bin/yuzidpi"
install -m 644 "$SCRIPT_DIR/assets/logo.png" "$DEB_ROOT/usr/share/icons/hicolor/64x64/apps/yuzidpi.png"
install -m 644 "$DESKTOP_FILE" "$DEB_ROOT/usr/share/applications/yuzidpi.desktop"
install -m 644 "$ROOT_DIR/LICENSE" "$DEB_ROOT/usr/share/doc/yuzidpi/copyright"

INSTALLED_KB="$(du -sk "$DEB_ROOT/usr" | awk '{print $1}')"

cat > "$DEB_ROOT/DEBIAN/control" <<EOF
Package: yuzidpi
Version: ${VERSION}
Section: net
Priority: optional
Architecture: amd64
Installed-Size: ${INSTALLED_KB}
Maintainer: YuziDPI <https://github.com/HolyZephyros/YuziDPI>
Homepage: https://github.com/HolyZephyros/YuziDPI
Depends: libgtk-3-0t64 | libgtk-3-0, libfontconfig1, libglib2.0-0t64 | libglib2.0-0
Description: Smart Local Proxy & Network Packet Optimizer
 Driverless, ultra-lightweight native GTK3 Smart Local Proxy (HTTP/SOCKS5)
 and Network Packet Optimizer for Linux with per-domain/per-application
 routing rules and built-in headless CLI mode.
EOF

cat > "$DEB_ROOT/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database -q /usr/share/applications || true
command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
EOF
chmod 755 "$DEB_ROOT/DEBIAN/postinst"
cp "$DEB_ROOT/DEBIAN/postinst" "$DEB_ROOT/DEBIAN/postrm"
chmod 755 "$DEB_ROOT/DEBIAN/postrm"

dpkg-deb --root-owner-group --build "$DEB_ROOT" "$OUT_DIR/yuzidpi-amd64.deb"
dpkg-deb --info "$OUT_DIR/yuzidpi-amd64.deb"
dpkg-deb --contents "$OUT_DIR/yuzidpi-amd64.deb"

# ---------- 2. Build Fedora / RHEL / openSUSE (.rpm) ----------
echo "[*] Building Fedora/RHEL/openSUSE package (yuzidpi-x86_64.rpm, v$VERSION)..."
RPM_TOP="$WORK_DIR/rpmbuild"
mkdir -p "$RPM_TOP"/{BUILD,RPMS,SOURCES,SPECS,SRPMS}

SPEC_FILE="$RPM_TOP/SPECS/yuzidpi.spec"
cat > "$SPEC_FILE" <<EOF
%define debug_package %{nil}
%define _binary_payload w2.xzdio
%global __strip /bin/true
%global __os_install_post %{nil}
%global _build_id_links none

Name:           yuzidpi
Version:        ${VERSION}
Release:        1
Summary:        Smart Local Proxy & Network Packet Optimizer
License:        MIT
URL:            https://github.com/HolyZephyros/YuziDPI
BuildArch:      x86_64
AutoReqProv:    no
Requires:       libgtk-3.so.0()(64bit)
Requires:       libfontconfig.so.1()(64bit)
Requires:       libgio-2.0.so.0()(64bit)

%description
Driverless, ultra-lightweight native GTK3 Smart Local Proxy (HTTP/SOCKS5)
and Network Packet Optimizer for Linux with per-domain/per-application
routing rules and built-in headless CLI mode.

%install
install -Dm755 "${SRC_BIN}" "%{buildroot}/usr/bin/yuzidpi"
install -Dm644 "${SCRIPT_DIR}/assets/logo.png" "%{buildroot}/usr/share/icons/hicolor/64x64/apps/yuzidpi.png"
install -Dm644 "${DESKTOP_FILE}" "%{buildroot}/usr/share/applications/yuzidpi.desktop"
install -Dm644 "${ROOT_DIR}/LICENSE" "%{buildroot}/usr/share/licenses/yuzidpi/LICENSE"

%post
command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database -q /usr/share/applications || true
command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true

%postun
command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database -q /usr/share/applications || true
command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true

%files
%attr(0755,root,root) /usr/bin/yuzidpi
%attr(0644,root,root) /usr/share/icons/hicolor/64x64/apps/yuzidpi.png
%attr(0644,root,root) /usr/share/applications/yuzidpi.desktop
%attr(0644,root,root) /usr/share/licenses/yuzidpi/LICENSE
EOF

rpmbuild -bb --target x86_64-linux --define "_topdir $RPM_TOP" "$SPEC_FILE"
BUILT_RPM="$(find "$RPM_TOP/RPMS" -name '*.rpm' | head -n 1)"
if [[ -z "$BUILT_RPM" || ! -f "$BUILT_RPM" ]]; then
    echo "[!] Built RPM not found!"
    exit 1
fi
cp "$BUILT_RPM" "$OUT_DIR/yuzidpi-x86_64.rpm"
rpm -qip "$OUT_DIR/yuzidpi-x86_64.rpm"
rpm -qlp "$OUT_DIR/yuzidpi-x86_64.rpm"
rpm -qpR "$OUT_DIR/yuzidpi-x86_64.rpm"

echo "[OK] Packages created:"
ls -lh "$OUT_DIR/yuzidpi-amd64.deb" "$OUT_DIR/yuzidpi-x86_64.rpm"
