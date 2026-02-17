#include <iostream>
#include <vector>
#include <complex>
#include <cmath>
#include "portaudio.h"

#define MIC_DEVICE_INDEX 6
#define SAMPLE_RATE 384000
#define FRAMES_PER_BUFFER 1024

using Complex = std::complex<double>;
using CArray = std::vector<Complex>;

void fft(CArray& x) {
    size_t N = x.size();
    if (N <= 1) return;

    CArray even(N/2), odd(N/2);
    for (size_t i = 0; i < N/2; i++) {
        even[i] = x[i*2];
        odd[i]  = x[i*2 + 1];
    }

    fft(even);
    fft(odd);

    for (size_t k = 0; k < N/2; k++) {
        Complex t = std::polar(1.0, -2 * M_PI * k / N) * odd[k];
        x[k] = even[k] + t;
        x[k + N/2] = even[k] - t;
    }
}

static int audioCallback(
    const void* inputBuffer,
    void*,
    unsigned long frames,
    const PaStreamCallbackTimeInfo*,
    PaStreamCallbackFlags,
    void*)
{
    if (!inputBuffer) return paContinue;

    const int16_t* in = (const int16_t*)inputBuffer;
    CArray samples(frames);

    for (unsigned i = 0; i < frames; i++) {
        samples[i] = Complex(in[i], 0.0);
    }

    fft(samples);

    std::cout << "\033[2J\033[H";
    for (int i = 1; i < 30; i++) {
        double mag = std::abs(samples[i]);
        int bars = mag / 5000;

        std::cout << (i * SAMPLE_RATE / FRAMES_PER_BUFFER) << " Hz | ";
        while (bars--) std::cout << "#";
        std::cout << "\n";
    }

    return paContinue;
}

int main() {
    Pa_Initialize();

    PaStreamParameters input{};
    input.device = MIC_DEVICE_INDEX;
    input.channelCount = 1;
    input.sampleFormat = paInt16;   // 🔥 FIX
    input.suggestedLatency =
        Pa_GetDeviceInfo(MIC_DEVICE_INDEX)->defaultLowInputLatency;
    input.hostApiSpecificStreamInfo = nullptr;

    PaStream* stream;
    PaError err = Pa_OpenStream(
        &stream,
        &input,
        nullptr,
        SAMPLE_RATE,
        FRAMES_PER_BUFFER,
        paNoFlag,
        audioCallback,
        nullptr
    );

    if (err != paNoError) {
        std::cerr << "Failed to open stream: "
                  << Pa_GetErrorText(err) << "\n";
        return 1;
    }

    Pa_StartStream(stream);

    std::cout << "🎤 AudioMoth spectrum analyzer running\n";
    std::cout << "Press ENTER to stop\n";
    std::cin.get();

    Pa_StopStream(stream);
    Pa_CloseStream(stream);
    Pa_Terminate();
}
