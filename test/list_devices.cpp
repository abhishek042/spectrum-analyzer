#include <iostream>
#include "portaudio.h"

int main() {
    Pa_Initialize();

    int numDevices = Pa_GetDeviceCount();
    for (int i = 0; i < numDevices; i++) {
        const PaDeviceInfo* info = Pa_GetDeviceInfo(i);
        const PaHostApiInfo* api = Pa_GetHostApiInfo(info->hostApi);

        if (info->maxInputChannels > 0) {
            std::cout << "Index: " << i << "\n";
            std::cout << "  Name: " << info->name << "\n";
            std::cout << "  API : " << api->name << "\n";
            std::cout << "  Max Input Channels: " << info->maxInputChannels << "\n\n";
        }
    }

    Pa_Terminate();
    return 0;
}
