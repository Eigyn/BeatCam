#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <media/NdkMediaCodec.h>
#include <media/NdkMediaMuxer.h>

#include "MediaClock.hpp"

struct ANativeWindow;

namespace BeatCam {
    struct RecordingSettings {
        int width;
        int height;
        int fps;
        int bitrate;
        bool audio;
        int sampleRate;
        std::string path;
    };

    // One MP4 file. Video frames are drawn into InputWindow() on the render thread
    // (RenderBridge), audio arrives from the audio thread (PushAudio), and a worker
    // thread drains both encoders into the muxer.
    class Recording {
       public:
        // nullptr if the file or an encoder can't be created.
        static std::shared_ptr<Recording> Start(RecordingSettings settings);
        ~Recording();

        ANativeWindow* InputWindow() const { return window; }
        int Width() const { return settings.width; }
        int Height() const { return settings.height; }
        std::string const& Path() const { return settings.path; }
        bool AcceptsVideoFrames() const { return !stopRequested; }
        // Main thread, once per submitted frame: its timestamp in ns. The first call starts
        // the clock, so video and audio both begin at zero; players ignore any start offset
        // between tracks (MediaMuxer writes no edit list).
        int64_t VideoFramePtsNs();
        // Nanoseconds of recorded time since the first frame (paused time excluded).
        int64_t ElapsedNs();
        // Main thread. While paused, audio is dropped and the clock stands still, so the
        // file continues seamlessly on resume. The caller stops submitting frames.
        void SetPaused(bool paused);

        // Audio thread. Interleaved floats; kept as 16-bit stereo.
        void PushAudio(float const* samples, int frames, int channels);
        // After the last frame was swapped into InputWindow(). Safe to call more than once.
        void EndVideoInput();
        // Main thread. The worker finishes the file once the video input has ended.
        // immediate: end the video input now instead of waiting for the render thread,
        // for when the app may be killed before Unity renders again.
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
        std::mutex audioMutex;
        std::vector<int16_t> audioQueue;  // guarded by audioMutex
        int64_t audioFramesPushed = 0;    // guarded by audioMutex; includes inserted silence
        std::vector<int16_t> audioLocal;  // worker only
        int64_t audioFramesQueued = 0;
        bool audioInputEnded = false;
    };

    // The recording the AudioTap feeds. Main thread sets it; the audio thread reads it.
    void SetAudioTarget(std::shared_ptr<Recording> const& recording);
    void PushAudioToTarget(float const* samples, int frames, int channels);
}
