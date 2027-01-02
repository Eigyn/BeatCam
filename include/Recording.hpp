#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <media/NdkMediaCodec.h>
#include <media/NdkMediaMuxer.h>

#include "MediaClock.hpp"
#include "Microphone.hpp"

struct ANativeWindow;

namespace Qamera2 {
    struct RecordingSettings {
        int width;
        int height;
        int fps;
        int bitrate;
        bool audio;
        int sampleRate;
        std::string path;
        bool gameAudio = true;
        bool microphone = false;
    };

    // Video comes from the render thread and audio from the audio thread; a worker drains both encoders.
    class Recording {
       public:
        static std::shared_ptr<Recording> Start(RecordingSettings settings);
        ~Recording();

        ANativeWindow* InputWindow() const { return window; }
        int Width() const { return settings.width; }
        int Height() const { return settings.height; }
        bool AcceptsVideoFrames() const { return !stopRequested; }
        // Main thread. The first call starts the clock, so both tracks begin at zero: players ignore a start offset.
        int64_t VideoFramePtsNs();
        int64_t ElapsedNs();
        // Main thread. The caller stops submitting frames meanwhile.
        void SetPaused(bool paused);

        // Audio thread. Interleaved floats.
        void PushAudio(float const* samples, int frames, int channels);
        // Any thread. 1 = as captured, 0 = source off.
        static void SetVolumes(float game, float microphone);
        // Any thread. The game's audio latency, which the game audio is held back by.
        static void SetGameAudioDelay(float seconds);
        // After the last frame was swapped into InputWindow().
        void EndVideoInput();
        // Main thread. immediate: the app may be killed before Unity renders again.
        void Stop(bool immediate = false);

       private:
        struct Track {
            AMediaFormat* format = nullptr;
            ssize_t index = -1;
            bool done = false;
        };
        struct PendingSample {
            Track* track;
            std::vector<uint8_t> data;
            AMediaCodecBufferInfo info;
        };

        Recording() = default;
        void PushMicrophone(float const* samples, int frames);
        void Run();
        void Drain(AMediaCodec* codec, Track& track, int64_t timeoutUs);
        void FeedAudio(bool endInput);
        void DropAudio(char const* reason);
        void TryStartMuxer();
        void Write(Track& track, uint8_t const* data, AMediaCodecBufferInfo info);
        void WriteToMuxer(Track& track, uint8_t const* data, AMediaCodecBufferInfo const& info);
        void Finish();

        RecordingSettings settings{};
        std::mutex clockMutex;
        MediaClock clock;  // guarded by clockMutex
        std::atomic<bool> clockStarted = false;
        int fd = -1;
        AMediaMuxer* muxer = nullptr;
        AMediaCodec* video = nullptr;
        AMediaCodec* audio = nullptr;
        ANativeWindow* window = nullptr;
        Track videoTrack, audioTrack;
        bool muxerStarted = false;
        bool muxerFailed = false;
        bool writeFailed = false;
        std::vector<PendingSample> pending;
        int64_t videoFrames = 0;

        std::atomic<bool> stopRequested = false;
        std::atomic<bool> videoInputEnded = false;
        std::atomic<bool> paused = false;
        std::atomic<bool> acceptAudio = false;
        std::atomic<bool> audioSeen = false;
        std::atomic<int64_t> audioStartUs = 0;
        std::mutex audioMutex;  // guards everything down to delayFrames
        std::vector<int16_t> audioQueue;
        // (position in audioQueue, frames), written by the worker so the audio thread never fills seconds of silence.
        std::vector<std::pair<size_t, int64_t>> silenceQueue;
        int64_t audioFramesPushed = 0;
        int64_t gapFloor = INT64_MAX, gapWindowUs = 0;
        std::vector<float> gameDelayLine;
        size_t delayWrite = 0, delayFrames = 0;
        std::mutex microphoneMutex;
        std::vector<float> microphoneQueue;  // mono, guarded by microphoneMutex
        std::unique_ptr<Microphone::Capture> microphone;  // after its queue, so it closes first
        // Worker only.
        std::vector<int16_t> audioLocal;
        std::vector<std::pair<size_t, int64_t>> silenceLocal;
        int64_t audioFramesQueued = 0;
        bool audioInputEnded = false;
    };

    // The main thread sets it; the audio thread reads it.
    void SetAudioTarget(std::shared_ptr<Recording> const& recording);
    void PushAudioToTarget(float const* samples, int frames, int channels);
}
