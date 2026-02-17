#!/usr/bin/env bash
# ============================================================
#  install_alsa.sh
#  Installs ALSA userspace tools and dev libraries
#  Required for arecord, libasound2, and PortAudio ALSA backend
#  Run with: sudo ./scripts/install_alsa.sh
# ============================================================
set -euo pipefail

if [ "$EUID" -ne 0 ]; then
    echo "✗ This script must be run as root: sudo $0"
    exit 1
fi

echo "==> Updating package list..."
apt-get update -qq

echo "==> Installing ALSA packages..."
apt-get install -y \
    alsa-utils \
    alsa-tools \
    libasound2 \
    libasound2-dev \
    libasound2-plugins

echo ""
echo "==> Verifying arecord..."
if command -v arecord &>/dev/null; then
    echo "    ✓ arecord: $(arecord --version 2>&1 | head -1)"
else
    echo "    ✗ arecord not found — installation may have failed"
    exit 1
fi

echo ""
echo "==> Sound cards currently detected:"
cat /proc/asound/cards 2>/dev/null || echo "    (none found)"

echo ""
echo "==> /dev/snd/ permissions:"
ls -la /dev/snd/ 2>/dev/null || echo "    (no /dev/snd/ found)"

echo ""
echo "✓ ALSA installed. Run ./scripts/setup_permissions.sh next to configure user access."
