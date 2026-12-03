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

namespace BeatCam {
    struct RecordingSettings {
        int width;
        int height;
        int fps;
        int bitrate;
        bool audio;  // an audio track: game audio, the microphone or both
        int sampleRate;
        std::string path;
        bool gameAudio = true;
        bool microphone = false;  // mixed into the audio track when the game can use it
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

        // Audio thread. Interleaved floats; kept as 16-bit stereo. Each call also mixes in the
        // microphone samples that arrived since, so the voice follows the game audio's clock.
        void PushAudio(float const* samples, int frames, int channels);
        // Any thread: gains for game audio and the microphone (1 = as captured, 0 for a source that
        // is off), applied from the next samples on in every recording, so a running one follows the
        // settings: a microphone turned off is cut at once, including the voice still waiting.
        static void SetVolumes(float game, float microphone);
        // Any thread: the game's audio latency (AudioTimeSyncController), which game audio is held
        // back by so it matches the picture. Kept for later recordings.
        static void SetGameAudioDelay(float seconds);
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
        std::mutex audioMutex;
        std::vector<int16_t> audioQueue;  // guarded by audioMutex
        // Silence for gaps in the audio, as (position in audioQueue, frames). The worker writes it,
        // so the audio thread never fills seconds of it. Guarded by audioMutex.
        std::vector<std::pair<size_t, int64_t>> silenceQueue;
        int64_t audioFramesPushed = 0;    // guarded by audioMutex; includes silence
        int64_t gapFloor = INT64_MAX, gapWindowUs = 0;  // guarded by audioMutex; see PushAudio
        // Guarded by audioMutex: stereo game audio waiting out the latency, in a ring of frames made
        // in Start. The next frame goes in at delayWrite; delayFrames is the wait in force.
        std::vector<float> gameDelayLine;
        size_t delayWrite = 0, delayFrames = 0;
        std::mutex microphoneMutex;
        std::vector<float> microphoneQueue;  // mono, guarded by microphoneMutex
        // Closed in Finish; declared after its queue, so it would close before the queue goes away anyway.
        std::unique_ptr<Microphone::Capture> microphone;
        std::vector<int16_t> audioLocal;  // worker only
        std::vector<std::pair<size_t, int64_t>> silenceLocal;  // worker only
        int64_t audioFramesQueued = 0;
        bool audioInputEnded = false;
    };

    // The recording the AudioTap feeds. Main thread sets it; the audio thread reads it.
    void SetAudioTarget(std::shared_ptr<Recording> const& recording);
    void PushAudioToTarget(float const* samples, int frames, int channels);
}
