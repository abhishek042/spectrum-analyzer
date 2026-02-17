#include <iostream>
#include "portaudio.h"

int main() {
    Pa_Initialize();

    int dev = 6; // AudioMoth device index

    const double rates[] = {
        44100, 48000, 96000, 192000, 384000
    };

    PaStreamParameters in{};
    in.device = dev;
    in.channelCount = 1;
    in.sampleFormat = paInt16;
    in.suggestedLatency =
        Pa_GetDeviceInfo(dev)->defaultLowInputLatency;
    in.hostApiSpecificStreamInfo = nullptr;

    for (double rate : rates) {
        PaError err = Pa_IsFormatSupported(
            &in, nullptr, rate
        );

        std::cout << rate << " Hz -> "
                  << (err == paFormatIsSupported ? "SUPPORTED" : "NOT supported")
                  << "\n";
    }

    Pa_Terminate();
}
