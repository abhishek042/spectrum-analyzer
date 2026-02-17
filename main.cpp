// ============================================================
//  AudioMoth Spectrum Analyzer
//  ImGui + OpenGL3 + PortAudio + FFT
//  Build: see Makefile
// ============================================================

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#include <GLFW/glfw3.h>
#include <portaudio.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

// ─── Constants ───────────────────────────────────────────────
#define SAMPLE_RATE       384000
#define FFT_SIZE          4096          // must be power-of-two
#define FRAMES_PER_BUFFER 1024
#define NUM_BINS          (FFT_SIZE / 2)
#define MAX_DEVICES       32

// ─── Types ───────────────────────────────────────────────────
using Complex = std::complex<double>;
using CArray  = std::vector<Complex>;

// ─── Shared state ────────────────────────────────────────────
struct AudioState {
    std::mutex   mtx;
    float        magnitudes[NUM_BINS] = {};   // dBFS, smoothed
    float        peak[NUM_BINS]       = {};   // peak hold
    float        peakTimer[NUM_BINS]  = {};
    float        waterfall[128][NUM_BINS / 4] = {};  // downsampled rows
    int          waterfallRow = 0;
    float        inputLevel  = 0.f;
    int          deviceIndex = -1;
};

static AudioState g_audio;

// ─── FFT (Cooley–Tukey, radix-2 in-place) ───────────────────
static void fft(CArray& x) {
    size_t N = x.size();
    if (N <= 1) return;

    // bit-reversal permutation
    for (size_t i = 1, j = 0; i < N; ++i) {
        size_t bit = N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(x[i], x[j]);
    }

    for (size_t len = 2; len <= N; len <<= 1) {
        double ang = -2.0 * M_PI / len;
        Complex wlen(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < N; i += len) {
            Complex w(1.0, 0.0);
            for (size_t j = 0; j < len / 2; ++j) {
                Complex u = x[i + j];
                Complex v = x[i + j + len / 2] * w;
                x[i + j]           = u + v;
                x[i + j + len / 2] = u - v;
                w *= wlen;
            }
        }
    }
}

// ─── Hann window ─────────────────────────────────────────────
static float g_hannWindow[FFT_SIZE];
static void buildHannWindow() {
    for (int i = 0; i < FFT_SIZE; ++i)
        g_hannWindow[i] = 0.5f * (1.f - std::cos(2.f * M_PI * i / (FFT_SIZE - 1)));
}

// ─── Ring buffer for audio samples ───────────────────────────
static float    g_ring[FFT_SIZE * 2] = {};
static int      g_ringWrite = 0;
static std::mutex g_ringMtx;

// ─── PortAudio callback ───────────────────────────────────────
static int audioCallback(
    const void* in, void*,
    unsigned long frames,
    const PaStreamCallbackTimeInfo*,
    PaStreamCallbackFlags, void*)
{
    if (!in) return paContinue;
    const int16_t* src = reinterpret_cast<const int16_t*>(in);

    {
        std::lock_guard<std::mutex> lk(g_ringMtx);
        for (unsigned i = 0; i < frames; ++i) {
            float s = src[i] / 32768.f;
            g_ring[g_ringWrite % (FFT_SIZE * 2)] = s;
            ++g_ringWrite;
        }
    }
    return paContinue;
}

// ─── Process one FFT frame ────────────────────────────────────
static void processFFT() {
    static int   waterfallTick = 0;

    // copy FFT_SIZE samples from ring
    CArray samples(FFT_SIZE);
    {
        std::lock_guard<std::mutex> lk(g_ringMtx);
        int base = g_ringWrite - FFT_SIZE;
        for (int i = 0; i < FFT_SIZE; ++i) {
            float s = g_ring[((base + i) % (FFT_SIZE * 2) + FFT_SIZE * 2) % (FFT_SIZE * 2)];
            samples[i] = Complex(s * g_hannWindow[i], 0.0);
        }
    }

    fft(samples);

    // Convert to dBFS
    const float ref  = (float)FFT_SIZE;  // full-scale amplitude after windowing
    std::lock_guard<std::mutex> lk(g_audio.mtx);

    float level = 0.f;
    for (int i = 0; i < NUM_BINS; ++i) {
        float mag = (float)std::abs(samples[i]) / ref;
        float db  = 20.f * std::log10(mag + 1e-10f);
        // Smooth: attack fast, release slow
        float prev = g_audio.magnitudes[i];
        float alpha = (db > prev) ? 0.7f : 0.15f;
        g_audio.magnitudes[i] = prev * (1.f - alpha) + db * alpha;

        // Peak hold: hold for ~2s then decay
        if (g_audio.magnitudes[i] >= g_audio.peak[i]) {
            g_audio.peak[i]      = g_audio.magnitudes[i];
            g_audio.peakTimer[i] = 2.5f;
        } else {
            if (g_audio.peakTimer[i] > 0.f) {
                g_audio.peakTimer[i] -= 0.016f;  // ~60fps
            } else {
                g_audio.peak[i] = std::max(g_audio.peak[i] - 0.3f,
                                           g_audio.magnitudes[i]);
            }
        }
        if (i < 4) level = std::max(level, std::abs(g_audio.magnitudes[i]));
    }
    g_audio.inputLevel = level;

    // Waterfall: update every ~4 frames downsampled to NUM_BINS/4 columns
    if (++waterfallTick >= 4) {
        waterfallTick = 0;
        int row = g_audio.waterfallRow;
        int step = 4; // downsample 4:1
        for (int i = 0; i < NUM_BINS / 4; ++i) {
            float mx = -120.f;
            for (int j = 0; j < step; ++j)
                mx = std::max(mx, g_audio.magnitudes[i * step + j]);
            // normalize 0..1
            g_audio.waterfall[row][i] = (mx + 100.f) / 100.f;
        }
        g_audio.waterfallRow = (row + 1) % 128;
    }
}

// ─── Device enumeration ───────────────────────────────────────
struct DeviceInfo { int  idx; std::string name; double maxRate; int  maxCh; };
static std::vector<DeviceInfo> g_devices;

static void enumerateDevices() {
    g_devices.clear();
    int n = Pa_GetDeviceCount();
    for (int i = 0; i < n; ++i) {
        const PaDeviceInfo* info = Pa_GetDeviceInfo(i);
        if (info && info->maxInputChannels > 0) {
            g_devices.push_back({i, info->name,
                                 info->defaultSampleRate,
                                 info->maxInputChannels});
        }
    }
}

// ─── Stream management ───────────────────────────────────────
static PaStream* g_stream     = nullptr;
static double    g_streamRate = SAMPLE_RATE;

static bool openStream(int deviceIdx) {
    if (g_stream) {
        Pa_StopStream(g_stream);
        Pa_CloseStream(g_stream);
        g_stream = nullptr;
    }

    const PaDeviceInfo* di = Pa_GetDeviceInfo(deviceIdx);
    if (!di) {
        fprintf(stderr, "Invalid device index %d\n", deviceIdx);
        return false;
    }

    PaStreamParameters input{};
    input.device           = deviceIdx;
    input.channelCount     = 1;
    input.sampleFormat     = paInt16;
    input.suggestedLatency = di->defaultLowInputLatency;
    input.hostApiSpecificStreamInfo = nullptr;

    // Try 384 kHz first, then device default, then common rates
    const double ratesToTry[] = {
        384000, 192000, 96000, 48000,
        di->defaultSampleRate, 44100, 0
    };
    PaError err = paInvalidSampleRate;
    for (int r = 0; ratesToTry[r] > 0; ++r) {
        err = Pa_OpenStream(&g_stream, &input, nullptr,
                            ratesToTry[r], FRAMES_PER_BUFFER,
                            paNoFlag, audioCallback, nullptr);
        if (err == paNoError) {
            g_streamRate = ratesToTry[r];
            fprintf(stderr, "Opened device %d at %.0f Hz\n",
                    deviceIdx, g_streamRate);
            break;
        }
    }

    if (err != paNoError) {
        fprintf(stderr, "Failed to open device %d: %s\n",
                deviceIdx, Pa_GetErrorText(err));
        g_stream = nullptr;
        return false;
    }

    Pa_StartStream(g_stream);
    g_audio.deviceIndex = deviceIdx;
    return true;
}

// ─── Color map: deep blue → cyan → green → yellow → red ──────
static ImVec4 heatmap(float t) {
    t = std::max(0.f, std::min(1.f, t));
    // 5-stop gradient
    const float stops[5][3] = {
        {0.02f, 0.02f, 0.15f},   // near-black blue
        {0.00f, 0.40f, 0.80f},   // deep blue
        {0.00f, 0.90f, 0.70f},   // cyan-green
        {1.00f, 0.85f, 0.00f},   // yellow
        {1.00f, 0.10f, 0.05f},   // red
    };
    float s = t * 4.f;
    int   i = (int)s; if (i > 3) i = 3;
    float f = s - i;
    return ImVec4(
        stops[i][0] + f * (stops[i+1][0] - stops[i][0]),
        stops[i][1] + f * (stops[i+1][1] - stops[i][1]),
        stops[i][2] + f * (stops[i+1][2] - stops[i][2]),
        1.f);
}

// ─── Draw spectrum (bar chart with peak hold) ─────────────────
static void drawSpectrum(const ImVec2& pos, const ImVec2& size,
                         float minDb, float maxDb,
                         bool logScale, int binStart, int binEnd)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Background grid
    const int gridLines = 6;
    for (int g = 0; g <= gridLines; ++g) {
        float t   = (float)g / gridLines;
        float db  = maxDb - t * (maxDb - minDb);
        float y   = pos.y + t * size.y;
        ImU32 col = (g == 0) ? IM_COL32(255,255,255,40) : IM_COL32(255,255,255,15);
        dl->AddLine({pos.x, y}, {pos.x + size.x, y}, col, 1.f);

        char label[16]; snprintf(label, sizeof(label), "%.0fdB", db);
        dl->AddText({pos.x + 4, y - 11}, IM_COL32(180,180,180,160), label);
    }

    int numBins = binEnd - binStart;
    if (numBins <= 0) return;

    // Lock and copy
    float mags[NUM_BINS], peaks[NUM_BINS];
    {
        std::lock_guard<std::mutex> lk(g_audio.mtx);
        memcpy(mags,  g_audio.magnitudes, sizeof(mags));
        memcpy(peaks, g_audio.peak,       sizeof(peaks));
    }

    float barW = size.x / numBins;
    for (int i = 0; i < numBins; ++i) {
        int b = binStart + i;

        // log-scale mapping: redistribute bars
        int srcBin = b;
        if (logScale && numBins > 1) {
            float logPos = (float)i / (numBins - 1);
            float logFreq = std::pow(10.f, logPos * std::log10((float)numBins));
            srcBin = binStart + (int)(logFreq / numBins * numBins);
            srcBin = std::max(binStart, std::min(binEnd - 1, srcBin));
        }

        float db = std::max(minDb, std::min(maxDb, mags[srcBin]));
        float t  = (db - minDb) / (maxDb - minDb);
        float h  = t * size.y;

        float x0 = pos.x + i * barW;
        float x1 = x0 + barW - 1.f;
        float y0 = pos.y + size.y - h;
        float y1 = pos.y + size.y;

        // Color by amplitude
        ImVec4 c4  = heatmap(t);
        ImU32  col = ImGui::ColorConvertFloat4ToU32(c4);

        // Gradient bar: darker at base
        ImU32 colBase = IM_COL32(
            (int)(c4.x * 80), (int)(c4.y * 80), (int)(c4.z * 80), 220);
        dl->AddRectFilledMultiColor({x0, y0}, {x1, y1}, col, col, colBase, colBase);

        // Peak hold line
        float pdb = std::max(minDb, std::min(maxDb, peaks[srcBin]));
        float pt  = (pdb - minDb) / (maxDb - minDb);
        float py  = pos.y + size.y - pt * size.y;
        dl->AddLine({x0, py}, {x1, py}, IM_COL32(255, 255, 200, 200), 1.5f);
    }
}

// ─── Draw waterfall ───────────────────────────────────────────
static void drawWaterfall(const ImVec2& pos, const ImVec2& size) {
    ImDrawList* dl = ImGui::GetWindowDrawList();

    float waterfall[128][NUM_BINS / 4];
    int   head;
    {
        std::lock_guard<std::mutex> lk(g_audio.mtx);
        memcpy(waterfall, g_audio.waterfall, sizeof(waterfall));
        head = g_audio.waterfallRow;
    }

    int numRows = 128;
    int numCols = NUM_BINS / 4;
    float cellW = size.x / numCols;
    float cellH = size.y / numRows;

    for (int r = 0; r < numRows; ++r) {
        // oldest row at top, newest at bottom
        int row = (head + r) % numRows;
        for (int c = 0; c < numCols; ++c) {
            float t   = waterfall[row][c];
            ImVec4 c4 = heatmap(t);
            ImU32 col = ImGui::ColorConvertFloat4ToU32(c4);
            float x0  = pos.x + c * cellW;
            float y0  = pos.y + r * cellH;
            dl->AddRectFilled({x0, y0}, {x0 + cellW + 0.5f, y0 + cellH + 0.5f}, col);
        }
    }

    // border
    dl->AddRect(pos, {pos.x + size.x, pos.y + size.y},
                IM_COL32(80, 80, 80, 200), 0.f, 0, 1.f);
}

// ─── Main ─────────────────────────────────────────────────────
int main(int argc, char** argv) {
    buildHannWindow();

    // ── Write a minimal ~/.asoundrc that only exposes the AudioMoth ──
    // This bypasses the broken system ALSA config (missing card 0).
    // Parse --card N (ALSA card number, default 1) from CLI.
    int alsaCard = 1;
    for (int i = 1; i < argc - 1; ++i) {
        if (strcmp(argv[i], "--card") == 0 || strcmp(argv[i], "-c") == 0)
            alsaCard = atoi(argv[i + 1]);
    }

    const char* home = getenv("HOME");
    if (home) {
        char asoundrc[512];
        snprintf(asoundrc, sizeof(asoundrc), "%s/.asoundrc_spectrum", home);
        FILE* f = fopen(asoundrc, "w");
        if (f) {
            fprintf(f,
                "pcm.audiomoth {\n"
                "    type hw\n"
                "    card %d\n"
                "    device 0\n"
                "}\n"
                "ctl.audiomoth {\n"
                "    type hw\n"
                "    card %d\n"
                "}\n"
                "pcm.!default {\n"
                "    type hw\n"
                "    card %d\n"
                "    device 0\n"
                "}\n"
                "ctl.!default {\n"
                "    type hw\n"
                "    card %d\n"
                "}\n",
                alsaCard, alsaCard, alsaCard, alsaCard);
            fclose(f);
            setenv("ALSA_CONFIG_PATH", asoundrc, 1);
            fprintf(stderr, "Using ALSA config: %s (card %d)\n",
                    asoundrc, alsaCard);
        }
    }

    // Init PortAudio
    if (Pa_Initialize() != paNoError) {
        fprintf(stderr, "PortAudio init failed\n");
        return 1;
    }
    enumerateDevices();

    // Print all devices so user can see what's available
    fprintf(stderr, "=== Audio Input Devices ===\n");
    for (auto& d : g_devices)
        fprintf(stderr, "  [%d] %s\n", d.idx, d.name.c_str());
    fprintf(stderr, "===========================\n");

    // Parse --device N or -d N from command line
    int forcedDev = -1;
    for (int i = 1; i < argc - 1; ++i) {
        if (strcmp(argv[i], "--device") == 0 || strcmp(argv[i], "-d") == 0) {
            forcedDev = atoi(argv[i + 1]);
        }
    }

    // Pick device: CLI flag > AudioMoth by name > index 0 > system default
    int defaultDev = paNoDevice;
    if (forcedDev >= 0) {
        defaultDev = forcedDev;
        fprintf(stderr, "Using CLI device index: %d\n", defaultDev);
    } else {
        // Try to find AudioMoth by name
        for (auto& d : g_devices) {
            std::string lower = d.name;
            std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
            if (lower.find("audiomoth") != std::string::npos ||
                lower.find("384khz")   != std::string::npos ||
                lower.find("384 khz")  != std::string::npos ||
                lower.find("ultrasound") != std::string::npos) {
                defaultDev = d.idx;
                fprintf(stderr, "Auto-selected AudioMoth: [%d] %s\n",
                        defaultDev, d.name.c_str());
                break;
            }
        }
        // If still nothing, just grab the first input device
        if (defaultDev == paNoDevice && !g_devices.empty()) {
            defaultDev = g_devices[0].idx;
            fprintf(stderr, "Using first available input: [%d] %s\n",
                    defaultDev, g_devices[0].name.c_str());
        }
        // Last resort: system default
        if (defaultDev == paNoDevice) {
            defaultDev = Pa_GetDefaultInputDevice();
            if (defaultDev != paNoDevice)
                fprintf(stderr, "Using system default input: %d\n", defaultDev);
        }
    }

    if (defaultDev != paNoDevice) openStream(defaultDev);

    // Init GLFW
    glfwSetErrorCallback([](int, const char* desc) {
        fprintf(stderr, "GLFW: %s\n", desc);
    });
    if (!glfwInit()) return 1;

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#endif
    glfwWindowHint(GLFW_SAMPLES, 4);

    GLFWwindow* window = glfwCreateWindow(
        1400, 900, "AudioMoth Spectrum Analyzer", nullptr, nullptr);
    if (!window) return 1;

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);  // vsync

    // Init ImGui
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    // ── Styling ───────────────────────────────────────────────
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding    = 8.f;
    style.FrameRounding     = 4.f;
    style.GrabRounding      = 4.f;
    style.ScrollbarRounding = 4.f;
    style.FramePadding      = {8, 5};
    style.ItemSpacing       = {8, 6};
    style.WindowBorderSize  = 1.f;

    // Custom dark palette
    auto& c = style.Colors;
    c[ImGuiCol_WindowBg]         = {0.06f, 0.06f, 0.09f, 1.f};
    c[ImGuiCol_Header]           = {0.10f, 0.40f, 0.60f, 0.5f};
    c[ImGuiCol_HeaderHovered]    = {0.10f, 0.55f, 0.75f, 0.7f};
    c[ImGuiCol_FrameBg]          = {0.12f, 0.12f, 0.18f, 1.f};
    c[ImGuiCol_FrameBgHovered]   = {0.18f, 0.18f, 0.28f, 1.f};
    c[ImGuiCol_SliderGrab]       = {0.00f, 0.80f, 0.70f, 1.f};
    c[ImGuiCol_SliderGrabActive] = {0.00f, 1.00f, 0.85f, 1.f};
    c[ImGuiCol_Button]           = {0.10f, 0.35f, 0.55f, 0.9f};
    c[ImGuiCol_ButtonHovered]    = {0.15f, 0.50f, 0.75f, 1.f};
    c[ImGuiCol_TitleBg]          = {0.04f, 0.04f, 0.08f, 1.f};
    c[ImGuiCol_TitleBgActive]    = {0.06f, 0.20f, 0.35f, 1.f};
    c[ImGuiCol_CheckMark]        = {0.00f, 0.90f, 0.75f, 1.f};
    c[ImGuiCol_Separator]        = {0.20f, 0.20f, 0.30f, 1.f};
    c[ImGuiCol_PopupBg]          = {0.07f, 0.07f, 0.11f, 0.97f};

    // Load a monospace font
    io.Fonts->AddFontDefault();

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330");

    // ── UI state ─────────────────────────────────────────────
    float minDb       = -100.f;
    float maxDb       = 0.f;
    bool  logScale    = true;
    bool  showPeak    = true;
    bool  showWfall   = true;
    float wfallRatio  = 0.30f;   // fraction of height for waterfall
    int   binStart    = 0;
    int   binEnd      = NUM_BINS;
    int   selectedDev = defaultDev;
    char  devComboLabel[256] = "Select device...";

    // find default device name for combo
    for (auto& d : g_devices)
        if (d.idx == defaultDev) {
            snprintf(devComboLabel, sizeof(devComboLabel), "[%d] %s", d.idx, d.name.c_str());
            break;
        }

    // ── Main loop ────────────────────────────────────────────
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        processFFT();

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        int fbW, fbH;
        glfwGetFramebufferSize(window, &fbW, &fbH);

        // ── Full-screen main window ───────────────────────────
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({(float)fbW, (float)fbH});
        ImGui::Begin("##main", nullptr,
            ImGuiWindowFlags_NoTitleBar |
            ImGuiWindowFlags_NoResize   |
            ImGuiWindowFlags_NoMove     |
            ImGuiWindowFlags_NoBringToFrontOnFocus);

        // ── Top bar ──────────────────────────────────────────
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.f, 0.9f, 0.75f, 1.f));
        ImGui::Text("  ◈  SPECTRUM ANALYZER");
        ImGui::PopStyleColor();
        ImGui::SameLine(0, 40);

        // Input level meter
        float lvl = g_audio.inputLevel;
        float meterW = 160.f;
        ImVec2 mp = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(mp, {mp.x + meterW, mp.y + 14},
                          IM_COL32(20, 20, 30, 255), 3);
        float fill = std::max(0.f, std::min(1.f, (lvl + 100.f) / 100.f));
        ImVec4 lc  = heatmap(fill);
        dl->AddRectFilled(mp, {mp.x + fill * meterW, mp.y + 14},
                          ImGui::ColorConvertFloat4ToU32(lc), 3);
        dl->AddText({mp.x + 4, mp.y}, IM_COL32(255,255,255,200), "INPUT");
        ImGui::Dummy({meterW, 14});

        ImGui::SameLine(0, 20);

        // Device selector
        ImGui::SetNextItemWidth(260);
        if (ImGui::BeginCombo("##dev", devComboLabel)) {
            for (auto& d : g_devices) {
                bool sel = (d.idx == selectedDev);
                char label[300];
                snprintf(label, sizeof(label), "[%d] %s", d.idx, d.name.c_str());
                if (ImGui::Selectable(label, sel)) {
                    selectedDev = d.idx;
                    snprintf(devComboLabel, sizeof(devComboLabel), "%s", label);
                    openStream(d.idx);
                }
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }

        ImGui::SameLine(0, 16);
        ImGui::Checkbox("Log Scale", &logScale);
        ImGui::SameLine();
        ImGui::Checkbox("Peak Hold", &showPeak);
        ImGui::SameLine();
        ImGui::Checkbox("Waterfall", &showWfall);

        ImGui::SameLine(0, 20);
        ImGui::SetNextItemWidth(80);
        ImGui::SliderFloat("Min dB", &minDb, -140.f, -40.f, "%.0f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80);
        ImGui::SliderFloat("Max dB", &maxDb, -40.f, 0.f, "%.0f");
        if (maxDb <= minDb) maxDb = minDb + 10.f;

        ImGui::Separator();

        // ── Frequency range selectors ─────────────────────────
        float nyquist  = SAMPLE_RATE / 2.f;
        float hzPerBin = nyquist / NUM_BINS;

        float freqStart = binStart * hzPerBin;
        float freqEnd   = binEnd   * hzPerBin;

        ImGui::SetNextItemWidth(120);
        if (ImGui::SliderFloat("Lo (Hz)", &freqStart, 0.f, freqEnd - 100.f, "%.0f"))
            binStart = (int)(freqStart / hzPerBin);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120);
        if (ImGui::SliderFloat("Hi (Hz)", &freqEnd, freqStart + 100.f, nyquist, "%.0f"))
            binEnd = (int)(freqEnd / hzPerBin);
        binStart = std::max(0, std::min(NUM_BINS - 2, binStart));
        binEnd   = std::max(binStart + 1, std::min(NUM_BINS, binEnd));

        ImGui::SameLine(0, 20);
        if (ImGui::Button("Full Range")) { binStart = 0; binEnd = NUM_BINS; }
        ImGui::SameLine();
        if (ImGui::Button("20Hz–20kHz")) {
            binStart = (int)(20.f    / hzPerBin);
            binEnd   = (int)(20000.f / hzPerBin);
        }
        ImGui::SameLine();
        if (ImGui::Button("Ultrasonic")) {
            binStart = (int)(20000.f  / hzPerBin);
            binEnd   = NUM_BINS;
        }

        if (showWfall) {
            ImGui::SameLine(0, 20);
            ImGui::SetNextItemWidth(100);
            ImGui::SliderFloat("Waterfall %", &wfallRatio, 0.10f, 0.60f, "%.0f%%");
        }

        ImGui::Separator();

        // ── Canvas ───────────────────────────────────────────
        ImVec2 canvasPos  = ImGui::GetCursorScreenPos();
        ImVec2 canvasSize = {
            ImGui::GetContentRegionAvail().x,
            ImGui::GetContentRegionAvail().y - 4.f
        };

        float specH  = showWfall
                     ? canvasSize.y * (1.f - wfallRatio)
                     : canvasSize.y;
        float wfallH = canvasSize.y - specH;

        // Spectrum background
        ImGui::GetWindowDrawList()->AddRectFilled(
            canvasPos,
            {canvasPos.x + canvasSize.x, canvasPos.y + specH},
            IM_COL32(8, 8, 14, 255), 6.f);

        drawSpectrum(canvasPos, {canvasSize.x, specH},
                     minDb, maxDb, logScale, binStart, binEnd);

        // Frequency axis labels
        {
            int numLabels = 10;
            for (int i = 0; i <= numLabels; ++i) {
                float t = (float)i / numLabels;
                float bin = binStart + t * (binEnd - binStart);
                float freq = bin * hzPerBin;
                float x = canvasPos.x + t * canvasSize.x;
                char label[32];
                if (freq >= 1000.f)
                    snprintf(label, sizeof(label), "%.1fk", freq / 1000.f);
                else
                    snprintf(label, sizeof(label), "%.0f", freq);
                ImGui::GetWindowDrawList()->AddText(
                    {x, canvasPos.y + specH - 16},
                    IM_COL32(160, 160, 160, 200), label);
            }
        }

        // Waterfall
        if (showWfall && wfallH > 10.f) {
            ImVec2 wpos = {canvasPos.x, canvasPos.y + specH + 4.f};
            ImGui::GetWindowDrawList()->AddRectFilled(
                wpos, {wpos.x + canvasSize.x, wpos.y + wfallH},
                IM_COL32(4, 4, 8, 255), 6.f);
            drawWaterfall(wpos, {canvasSize.x, wfallH});

            // Waterfall label
            ImGui::GetWindowDrawList()->AddText(
                {wpos.x + 6, wpos.y + 4},
                IM_COL32(120, 120, 150, 200), "WATERFALL");
        }

        // Invisible widget to fill canvas area so ImGui doesn't clip
        ImGui::Dummy({canvasSize.x, canvasSize.y});

        ImGui::End();

        // Render
        ImGui::Render();
        glViewport(0, 0, fbW, fbH);
        glClearColor(0.04f, 0.04f, 0.07f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    // Cleanup
    if (g_stream) {
        Pa_StopStream(g_stream);
        Pa_CloseStream(g_stream);
    }
    Pa_Terminate();

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
