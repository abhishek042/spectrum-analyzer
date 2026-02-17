# ============================================================
#  AudioMoth Spectrum Analyzer — Makefile
#  Supports: Linux, macOS
#
#  Dependencies (install before building):
#    Linux:  sudo apt install libglfw3-dev libportaudio2 portaudio19-dev
#            + download ImGui (see README)
#    macOS:  brew install glfw portaudio
#            + download ImGui (see README)
# ============================================================

CXX     := g++
TARGET  := spectrum_analyzer

# ── ImGui paths (edit if needed) ────────────────────────────
IMGUI_DIR := imgui

SRCS := main.cpp \
        $(IMGUI_DIR)/imgui.cpp \
        $(IMGUI_DIR)/imgui_draw.cpp \
        $(IMGUI_DIR)/imgui_tables.cpp \
        $(IMGUI_DIR)/imgui_widgets.cpp \
        $(IMGUI_DIR)/backends/imgui_impl_glfw.cpp \
        $(IMGUI_DIR)/backends/imgui_impl_opengl3.cpp

CXXFLAGS := -std=c++17 -O2 -Wall \
            -I$(IMGUI_DIR) \
            -I$(IMGUI_DIR)/backends

# ── Platform detection ───────────────────────────────────────
UNAME := $(shell uname)

ifeq ($(UNAME), Linux)
    CXXFLAGS += $(shell pkg-config --cflags glfw3 portaudio-2.0)
    LIBS     := $(shell pkg-config --libs   glfw3 portaudio-2.0) \
                -lGL -ldl -lpthread
endif

ifeq ($(UNAME), Darwin)
    CXXFLAGS += -I/opt/homebrew/include -I/usr/local/include
    LIBS     := -L/opt/homebrew/lib -L/usr/local/lib \
                -lglfw -lportaudio \
                -framework OpenGL \
                -framework Cocoa \
                -framework IOKit \
                -framework CoreVideo \
                -framework CoreAudio \
                -framework AudioUnit \
                -lpthread
endif

# ── Build ────────────────────────────────────────────────────
.PHONY: all clean

all: $(TARGET)

$(TARGET): $(SRCS)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LIBS)
	@echo "✓ Built: ./$(TARGET)"

clean:
	rm -f $(TARGET)
