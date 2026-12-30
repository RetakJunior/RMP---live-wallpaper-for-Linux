#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")/.."

echo "=== RMP Live Wallpaper Installer ==="
if command -v apt-get >/dev/null 2>&1; then
    echo "Detected Debian / Ubuntu / Linux Mint."
    echo "Recommended runtime packages: libmpv2 python3-gi gir1.2-gtk-3.0"
elif command -v pacman >/dev/null 2>&1; then
    echo "Detected Arch Linux."
    echo "Recommended runtime packages: mpv python-gobject gtk3"
fi

make
sudo make install
echo "Installed RMP to /usr/local/bin/rmp"
echo "Run 'rmp check' to verify GPU acceleration, or 'rmp' to open the control panel."
