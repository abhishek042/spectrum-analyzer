#!/usr/bin/env bash
# ============================================================
#  install_imgui.sh
#  Clones Dear ImGui into the project directory
#  Run from the repo root: ./scripts/install_imgui.sh
# ============================================================
set -euo pipefail

IMGUI_DIR="$(cd "$(dirname "$0")/.." && pwd)/imgui"
IMGUI_TAG="v1.91.6"   # last tested tag — change to "master" for latest

echo "==> Installing Dear ImGui ($IMGUI_TAG) into: $IMGUI_DIR"

if [ -d "$IMGUI_DIR/.git" ]; then
    echo "    imgui/ already exists — pulling latest..."
    git -C "$IMGUI_DIR" fetch --tags
    git -C "$IMGUI_DIR" checkout "$IMGUI_TAG"
else
    git clone --depth 1 --branch "$IMGUI_TAG" \
        https://github.com/ocornut/imgui.git "$IMGUI_DIR"
fi

# Verify the files we actually need are present
REQUIRED=(
    "imgui.h"
    "imgui.cpp"
    "imgui_draw.cpp"
    "imgui_tables.cpp"
    "imgui_widgets.cpp"
    "backends/imgui_impl_glfw.h"
    "backends/imgui_impl_glfw.cpp"
    "backends/imgui_impl_opengl3.h"
    "backends/imgui_impl_opengl3.cpp"
)

echo "==> Verifying required ImGui files..."
ALL_OK=true
for f in "${REQUIRED[@]}"; do
    if [ -f "$IMGUI_DIR/$f" ]; then
        echo "    ✓ $f"
    else
        echo "    ✗ MISSING: $f"
        ALL_OK=false
    fi
done

if $ALL_OK; then
    echo ""
    echo "✓ ImGui installed successfully. You can now run: make"
else
    echo ""
    echo "✗ Some files are missing. Try deleting imgui/ and re-running this script."
    exit 1
fi
