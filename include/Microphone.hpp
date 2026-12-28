#pragma once

#include <functional>
#include <memory>

struct AAudioStreamStruct;

// The headset microphone, for mixing the player's voice into BeatCam's recordings. Beat Saber
// doesn't ask for microphone access; a patch (MBF) adds it, and the player then allows it.
namespace BeatCam::Microphone {
    enum class Access { NotPatched, NotAllowed, Allowed };

    // Main thread only, both.
    Access GetAccess();
    void RequestAccess();

    // onSamples runs on the audio input thread with mono floats.
    class Capture {
       public:
        // nullptr without access or if the stream can't open at sampleRate.
        static std::unique_ptr<Capture> Open(int sampleRate, std::function<void(float const*, int)> onSamples);
        ~Capture();
        Capture(Capture const&) = delete;
        Capture& operator=(Capture const&) = delete;

       private:
        Capture() = default;
        AAudioStreamStruct* stream = nullptr;
        std::function<void(float const*, int)> onSamples;
    };
}
