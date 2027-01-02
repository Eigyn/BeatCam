#pragma once

#include <functional>
#include <memory>

struct AAudioStreamStruct;

namespace Qamera2::Microphone {
    enum class Access { NotPatched, NotAllowed, Allowed };

    // Main thread only, both.
    Access GetAccess();
    void RequestAccess();

    // onSamples runs on the audio input thread with mono floats.
    class Capture {
       public:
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
