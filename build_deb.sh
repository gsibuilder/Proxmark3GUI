#!/usr/bin/env bash
set -euo pipefail

# Build a Debian/Ubuntu/Kali .deb package for Proxmark3GUI (Qt 6 + Gemini Agentic AI)
# Usage:
#   ./build_deb.sh                 # Build .deb into ./build-deb/
#   ./build_deb.sh --install-deps  # Install Qt 6 build dependencies via apt first
#   VERSION=0.3.0 ./build_deb.sh   # Override package version

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PRO_FILE="${SCRIPT_DIR}/src/Proxmark3GUI.pro"
BUILD_ROOT="${SCRIPT_DIR}/build-deb"
COMPILE_DIR="${BUILD_ROOT}/build"
STAGE_DIR="${BUILD_ROOT}/pkg"

PKG_NAME="proxmark3gui"
ARCH="$(dpkg --print-architecture)"
PRO_VERSION="$(grep -E '^VERSION\s*=' "${PRO_FILE}" | head -n1 | awk -F'=' '{print $2}' | tr -d '[:space:]')"
VERSION="${VERSION:-${PRO_VERSION:-0.2.8}-1}"
INSTALL_DEPS=false

for arg in "$@"; do
    case "$arg" in
        --install-deps)
            INSTALL_DEPS=true
            ;;
        -h|--help)
            echo "Usage: $0 [--install-deps]"
            echo "  --install-deps   Install Qt 6 build dependencies via sudo apt-get"
            echo "  VERSION=x.y.z    Override Debian package version (default: ${VERSION})"
            exit 0
            ;;
        *)
            echo "Unknown option: $arg" >&2
            exit 1
            ;;
    esac
done

if [ "${INSTALL_DEPS}" = true ]; then
    echo "[*] Installing Qt 6 build dependencies..."
    sudo apt-get update
    sudo apt-get install -y build-essential qmake6 qt6-base-dev qt6-serialport-dev dpkg-dev
fi

# Locate qmake6
QMAKE6=""
for cand in qmake6 /usr/lib/qt6/bin/qmake /usr/bin/qmake6; do
    if command -v "${cand}" >/dev/null 2>&1; then
        QMAKE6="$(command -v "${cand}")"
        break
    fi
done

if [ -z "${QMAKE6}" ]; then
    echo "[!] qmake6 not found. Run:" >&2
    echo "    $0 --install-deps" >&2
    echo "    # or: sudo apt-get install -y build-essential qmake6 qt6-base-dev qt6-serialport-dev" >&2
    exit 1
fi

if ! command -v dpkg-deb >/dev/null 2>&1; then
    echo "[!] dpkg-deb not found. Install dpkg-dev first." >&2
    exit 1
fi

echo "[*] Package : ${PKG_NAME} (${VERSION}, ${ARCH})"
echo "[*] qmake6  : ${QMAKE6} ($("${QMAKE6}" -query QT_VERSION))"

rm -rf "${COMPILE_DIR}" "${STAGE_DIR}"
mkdir -p "${COMPILE_DIR}" "${STAGE_DIR}"

echo "[*] Configuring with qmake6..."
"${QMAKE6}" "${PRO_FILE}" -o "${COMPILE_DIR}/Makefile"

echo "[*] Compiling Proxmark3GUI (Qt 6) with $(nproc) jobs..."
make -C "${COMPILE_DIR}" -j"$(nproc)"

BINARY="${COMPILE_DIR}/Proxmark3GUI"
if [ ! -x "${BINARY}" ]; then
    echo "[!] Build failed: ${BINARY} not found." >&2
    exit 1
fi

if command -v strip >/dev/null 2>&1; then
    strip --strip-unneeded "${BINARY}" || true
fi

echo "[*] Staging Debian package tree..."
install -d "${STAGE_DIR}/DEBIAN"
install -d "${STAGE_DIR}/usr/bin"
install -d "${STAGE_DIR}/usr/lib/${PKG_NAME}"
install -d "${STAGE_DIR}/usr/share/applications"
install -d "${STAGE_DIR}/usr/share/icons/hicolor/scalable/apps"
install -d "${STAGE_DIR}/usr/share/doc/${PKG_NAME}"

# Install main Qt 6 binary & companion web gateway
install -m 0755 "${BINARY}" "${STAGE_DIR}/usr/lib/${PKG_NAME}/Proxmark3GUI"
install -m 0755 "${SCRIPT_DIR}/src/online_gateway.py" "${STAGE_DIR}/usr/lib/${PKG_NAME}/online_gateway.py"

# Launcher in /usr/bin
cat > "${STAGE_DIR}/usr/bin/${PKG_NAME}" <<'EOF'
#!/usr/bin/env bash
exec /usr/lib/proxmark3gui/Proxmark3GUI "$@"
EOF
chmod 0755 "${STAGE_DIR}/usr/bin/${PKG_NAME}"

# Documentation & license
install -m 0644 "${SCRIPT_DIR}/LICENSE" "${STAGE_DIR}/usr/share/doc/${PKG_NAME}/copyright"
install -m 0644 "${SCRIPT_DIR}/README.md" "${STAGE_DIR}/usr/share/doc/${PKG_NAME}/README.md"

# Desktop entry
cat > "${STAGE_DIR}/usr/share/applications/${PKG_NAME}.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Proxmark3GUI
GenericName=RFID/NFC Security & Proxmark3 GUI
Comment=Qt 6 GUI for Proxmark3 with Gemini Agentic AI, EMV Inspector, and Auto Type & Clone
Exec=/usr/bin/${PKG_NAME}
Icon=${PKG_NAME}
Terminal=false
Categories=Utility;Electronics;Security;
Keywords=RFID;NFC;Proxmark3;Mifare;EMV;T55xx;Gemini;AI;
StartupWMClass=Proxmark3GUI
EOF
chmod 0644 "${STAGE_DIR}/usr/share/applications/${PKG_NAME}.desktop"

# Vector icon
cat > "${STAGE_DIR}/usr/share/icons/hicolor/scalable/apps/${PKG_NAME}.svg" <<'EOF'
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256">
  <defs>
    <linearGradient id="bg" x1="0" y1="0" x2="1" y2="1">
      <stop offset="0%" stop-color="#14151f"/>
      <stop offset="100%" stop-color="#2a1448"/>
    </linearGradient>
    <linearGradient id="accent" x1="0" y1="0" x2="1" y2="1">
      <stop offset="0%" stop-color="#00e5ff"/>
      <stop offset="100%" stop-color="#e040fb"/>
    </linearGradient>
  </defs>
  <rect width="256" height="256" rx="44" fill="url(#bg)"/>
  <rect x="14" y="14" width="228" height="228" rx="34" fill="none" stroke="url(#accent)" stroke-width="6"/>
  <circle cx="128" cy="112" r="24" fill="none" stroke="#00e5ff" stroke-width="8"/>
  <path d="M84 112 A44 44 0 0 1 172 112" fill="none" stroke="#00e5ff" stroke-width="8" stroke-linecap="round"/>
  <path d="M60 112 A68 68 0 0 1 196 112" fill="none" stroke="#e040fb" stroke-width="8" stroke-linecap="round"/>
  <text x="128" y="198" text-anchor="middle" font-family="DejaVu Sans, sans-serif" font-weight="bold" font-size="40" fill="#ffffff">PM3</text>
</svg>
EOF
chmod 0644 "${STAGE_DIR}/usr/share/icons/hicolor/scalable/apps/${PKG_NAME}.svg"

INSTALLED_SIZE="$(du -sk "${STAGE_DIR}" | awk '{print $1}')"

# DEBIAN/control — supports both Ubuntu 24.04+ (t64) and Debian/Kali Qt 6 runtime packages
cat > "${STAGE_DIR}/DEBIAN/control" <<EOF
Package: ${PKG_NAME}
Version: ${VERSION}
Section: utils
Priority: optional
Architecture: ${ARCH}
Installed-Size: ${INSTALLED_SIZE}
Maintainer: Proxmark3GUI Contributors <noreply@github.com>
Depends: libc6, libstdc++6, libqt6core6t64 | libqt6core6, libqt6gui6t64 | libqt6gui6, libqt6widgets6t64 | libqt6widgets6, libqt6network6t64 | libqt6network6, libqt6serialport6
Recommends: proxmark3, python3, python3-flask
Description: Qt 6 GUI for Proxmark3 with Gemini Agentic AI and Auto Type & Clone
 Cross-platform Qt 6 graphical interface for the Proxmark3 RFID/NFC client.
 Includes native Gemini Agentic AI tool-calling, a dedicated AI Agent tab,
 EMV smartcard & TLV inspector, online payment gateway, Mifare/LF/T55xx tools,
 hardware antenna diagnostics, and an Auto Type & Clone wizard.
EOF
chmod 0644 "${STAGE_DIR}/DEBIAN/control"

cat > "${STAGE_DIR}/DEBIAN/postinst" <<'EOF'
#!/usr/bin/env bash
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q /usr/share/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
fi
EOF
chmod 0755 "${STAGE_DIR}/DEBIAN/postinst"

cat > "${STAGE_DIR}/DEBIAN/postrm" <<'EOF'
#!/usr/bin/env bash
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q /usr/share/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
fi
EOF
chmod 0755 "${STAGE_DIR}/DEBIAN/postrm"

DEB_OUT="${BUILD_ROOT}/${PKG_NAME}_${VERSION}_${ARCH}.deb"
echo "[*] Building .deb package: ${DEB_OUT}"
dpkg-deb --root-owner-group --build "${STAGE_DIR}" "${DEB_OUT}"

echo ""
echo "[+] Build complete!"
echo "    Package : ${DEB_OUT}"
echo "    Size    : $(du -h "${DEB_OUT}" | awk '{print $1}')"
echo ""
echo "Install with:"
echo "    sudo apt install -y \"${DEB_OUT}\""
