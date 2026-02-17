#!/usr/bin/env bash
# ============================================================
#  install_portaudio.sh
#  Installs PortAudio + GLFW + OpenGL dev libraries
#  (everything needed to compile the spectrum analyzer)
#  Run with: sudo ./scripts/install_portaudio.sh
# ============================================================
set -euo pipefail

if [ "$EUID" -ne 0 ]; then
    echo "✗ This script must be run as root: sudo $0"
    exit 1
fi

echo "==> Updating package list..."
apt-get update -qq

echo "==> Installing PortAudio..."
apt-get install -y \
    portaudio19-dev \
    libportaudio2

echo "==> Installing GLFW and OpenGL..."
apt-get install -y \
    libglfw3-dev \
    libgl1-mesa-dev \
    libglu1-mesa-dev \
    libx11-dev \
    libxrandr-dev \
    libxinerama-dev \
    libxcursor-dev \
    libxi-dev

echo "==> Installing build tools (if missing)..."
apt-get install -y \
    build-essential \
    g++ \
    git \
    pkg-config

# ── Verify ───────────────────────────────────────────────────
echo ""
echo "==> Verifying installations..."

check() {
    local label="$1"
    local cmd="$2"
    if eval "$cmd" &>/dev/null; then
        echo "    ✓ $label"
    else
        echo "    ✗ $label — something may have gone wrong"
    fi
}

check "PortAudio headers"  "pkg-config --exists portaudio-2.0"
check "GLFW headers"       "pkg-config --exists glfw3"
check "OpenGL"             "test -f /usr/include/GL/gl.h"
check "g++ compiler"       "command -v g++"
check "git"                "command -v git"

echo ""
echo "==> Library versions:"
pkg-config --modversion portaudio-2.0 2>/dev/null && echo "    PortAudio: $(pkg-config --modversion portaudio-2.0)"
pkg-config --modversion glfw3         2>/dev/null && echo "    GLFW:      $(pkg-config --modversion glfw3)"
g++ --version | head -1

echo ""
echo "✓ All dependencies installed."
echo "  Next steps:"
echo "    1. ./scripts/install_imgui.sh       — clone Dear ImGui"
echo "    2. sudo ./scripts/install_alsa.sh   — install ALSA tools"
echo "    3. sudo ./scripts/setup_permissions.sh  — configure audio access"
echo "    4. make                              — build the analyzer"
echo "    5. ./run.sh                          — launch"
