#include "Recording.hpp"

#include <android/native_window.h>
#include <fcntl.h>
#include <jni.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <ctime>
#include <thread>

#include "logging.hpp"
#include "scotland2/shared/modloader.h"

namespace BeatCam {
    namespace {
        constexpr int32_t kColorFormatSurface = 0x7F000789;  // MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface
        constexpr int32_t kAacProfileLc = 2;
        constexpr int kAudioBitrate = 128'000;
        constexpr int64_t kAudioWaitNs = 3'000'000'000;   // give up on audio if no callback by then
        constexpr int64_t kStopTimeoutNs = 5'000'000'000;  // finish the file even if an encoder never ends
        constexpr uint64_t kMinFreeBytes = 500ull << 20;    // don't start a recording that would fill the storage
        constexpr float kMaxGameAudioDelay = .5f;          // seconds; SpectatorCamera clamps the game's latency to it

        std::atomic<float> gameVolume = 1, microphoneVolume = 1;  // see Recording::SetVolumes
        std::atomic<float> gameAudioDelay = 0;                    // seconds, see Recording::SetGameAudioDelay

        int64_t MonotonicNs() {
            timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            return int64_t(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
        }

        AMediaCodec* CreateVideoEncoder(RecordingSettings const& s, ANativeWindow** window) {
            AMediaCodec* codec = AMediaCodec_createEncoderByType("video/avc");
            if (!codec) return nullptr;
            AMediaFormat* f = AMediaFormat_new();
            AMediaFormat_setString(f, AMEDIAFORMAT_KEY_MIME, "video/avc");
            AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_WIDTH, s.width);
            AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_HEIGHT, s.height);
            AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_BIT_RATE, s.bitrate);
            AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_FRAME_RATE, s.fps);
            AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_I_FRAME_INTERVAL, 1);
            AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_COLOR_FORMAT, kColorFormatSurface);
            media_status_t st = AMediaCodec_configure(codec, f, nullptr, nullptr, AMEDIACODEC_CONFIGURE_FLAG_ENCODE);
            AMediaFormat_delete(f);
            if (st == AMEDIA_OK) st = AMediaCodec_createInputSurface(codec, window);
            if (st == AMEDIA_OK) st = AMediaCodec_start(codec);
            if (st != AMEDIA_OK) {
                ERROR("Video encoder setup failed ({}) for {}x{}@{}", (int)st, s.width, s.height, s.fps);
                AMediaCodec_delete(codec);
                return nullptr;
            }
            return codec;
        }

        // A file written straight to storage stays out of Android's media index (the headset's
        // gallery) until a restart rescans; MediaScannerConnection.scanFile adds it now. Any thread.
        void AddToGallery(std::string const& path) {
            JNIEnv* env = nullptr;
            if (!modloader_jvm) return;
            bool attached = false;
            if (modloader_jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_EDETACHED) {
                if (modloader_jvm->AttachCurrentThread(&env, nullptr) != JNI_OK) return;
                attached = true;
            }
            jclass thread = env->FindClass("android/app/ActivityThread");
            jobject app = thread ? env->CallStaticObjectMethod(thread, env->GetStaticMethodID(thread, "currentApplication", "()Landroid/app/Application;")) : nullptr;
            jclass scanner = env->FindClass("android/media/MediaScannerConnection");
            jclass string = env->FindClass("java/lang/String");
            if (!env->ExceptionCheck() && app && scanner && string) {
                jmethodID scan = env->GetStaticMethodID(scanner, "scanFile",
                    "(Landroid/content/Context;[Ljava/lang/String;[Ljava/lang/String;Landroid/media/MediaScannerConnection$OnScanCompletedListener;)V");
                jobjectArray paths = env->NewObjectArray(1, string, env->NewStringUTF(path.c_str()));
                if (scan && paths) env->CallStaticVoidMethod(scanner, scan, app, paths, nullptr, nullptr);
            }
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                WARNING("Could not add {} to the gallery; it shows after a restart", path);
            }
            if (attached) modloader_jvm->DetachCurrentThread();
        }

        AMediaCodec* CreateAudioEncoder(int sampleRate) {
            AMediaCodec* codec = AMediaCodec_createEncoderByType("audio/mp4a-latm");
            if (!codec) return nullptr;
            AMediaFormat* f = AMediaFormat_new();
            AMediaFormat_setString(f, AMEDIAFORMAT_KEY_MIME, "audio/mp4a-latm");
            AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_SAMPLE_RATE, sampleRate);
            AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_CHANNEL_COUNT, 2);
            AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_BIT_RATE, kAudioBitrate);
            AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_AAC_PROFILE, kAacProfileLc);
            media_status_t st = AMediaCodec_configure(codec, f, nullptr, nullptr, AMEDIACODEC_CONFIGURE_FLAG_ENCODE);
            AMediaFormat_delete(f);
            if (st == AMEDIA_OK) st = AMediaCodec_start(codec);
            if (st != AMEDIA_OK) {
                ERROR("Audio encoder setup failed ({}) at {} Hz", (int)st, sampleRate);
                AMediaCodec_delete(codec);
                return nullptr;
            }
            return codec;
        }
    }

    std::shared_ptr<Recording> Recording::Start(RecordingSettings settings) {
        std::shared_ptr<Recording> r(new Recording());
        r->settings = std::move(settings);
        auto& s = r->settings;

        std::string const dir = s.path.substr(0, s.path.find_last_of('/'));
        struct statvfs fs{};
        if (statvfs(dir.c_str(), &fs) == 0 && uint64_t(fs.f_bavail) * fs.f_frsize < kMinFreeBytes) {
            ERROR("Not recording: less than 500 MB free in {}", dir);
            return nullptr;
        }
        // Never replace a file: a recording started in the same second (an app resume) gets "-2" etc.
        std::string const stem = s.path.substr(0, s.path.rfind('.')), extension = s.path.substr(stem.size());
        for (int n = 2; (r->fd = open(s.path.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0644)) < 0 && errno == EEXIST && n < 100; n++)
            s.path = stem + "-" + std::to_string(n) + extension;
        if (r->fd < 0) {
            WARNING("Can't create {}: {}", s.path, strerror(errno));
            return nullptr;
        }
        r->muxer = AMediaMuxer_new(r->fd, AMEDIAMUXER_OUTPUT_FORMAT_MPEG_4);
        r->video = r->muxer ? CreateVideoEncoder(s, &r->window) : nullptr;
        if (!r->video) {
            ERROR("Recording not started: no muxer or video encoder");
            return nullptr;  // the destructor removes the empty file
        }
        if (s.audio) {
            r->audio = CreateAudioEncoder(s.sampleRate);
            if (!r->audio) WARNING("Recording without audio: no AAC encoder");
        }
        r->acceptAudio = r->audio != nullptr;
        if (r->audio) {
            // Made now, so the audio thread doesn't allocate: the longest wait for the game audio, and
            // the queue's two seconds plus one callback's samples past them (see PushAudio).
            r->gameDelayLine.assign((size_t(std::lround(kMaxGameAudioDelay * s.sampleRate)) + 1) * 2, 0.0f);
            r->audioQueue.reserve(size_t(s.sampleRate) * 2 * 2 + 16384);
            r->silenceQueue.reserve(16);
            r->silenceLocal.reserve(16);
        }
        if (r->audio && s.microphone) {
            // The stream closes in Finish, while the worker still holds the recording.
            Recording* raw = r.get();
            r->microphone = Microphone::Capture::Open(s.sampleRate, [raw](float const* samples, int frames) { raw->PushMicrophone(samples, frames); });
        }

        // Logged first: the worker may clear audio or microphone as soon as it runs.
        INFO("Recording {}x{}@{} {} kbps, game audio {}, microphone {}, to {}", s.width, s.height, s.fps, s.bitrate / 1000,
             r->audio && s.gameAudio ? "on" : "off", r->microphone ? "on" : "off", s.path);
        std::thread([r] { r->Run(); }).detach();
        return r;
    }

    Recording::~Recording() {
        // Everything that could still touch the codecs or window (render commands, the
        // worker) holds a reference, so this runs after all of them are done.
        if (video) AMediaCodec_delete(video);
        if (audio) AMediaCodec_delete(audio);
        if (window) ANativeWindow_release(window);
        if (videoTrack.format) AMediaFormat_delete(videoTrack.format);
        if (audioTrack.format) AMediaFormat_delete(audioTrack.format);
        if (muxer) AMediaMuxer_delete(muxer);
        if (fd >= 0) {
            close(fd);
            if (!muxerStarted) unlink(settings.path.c_str());
        }
    }

    int64_t Recording::VideoFramePtsNs() {
        std::lock_guard lock(clockMutex);
        int64_t const now = MonotonicNs();
        if (!clockStarted) {
            clock.Start(now);
            clockStarted = true;
        }
        return clock.Elapsed(now);
    }

    int64_t Recording::ElapsedNs() {
        std::lock_guard lock(clockMutex);
        return clockStarted ? clock.Elapsed(MonotonicNs()) : 0;
    }

    void Recording::SetPaused(bool value) {
        std::scoped_lock lock(clockMutex, microphoneMutex);
        // Before the first frame there is no clock to stop; frames resume it.
        if (clockStarted) value ? clock.Pause(MonotonicNs()) : clock.Resume(MonotonicNs());
        paused = value;
        microphoneQueue.clear();
    }

    void Recording::PushAudio(float const* samples, int frames, int channels) {
        // Audio from before the first video frame or from a pause is dropped, so both tracks start
        // together and the pause leaves no gap. The microphone keeps capturing meanwhile; what it
        // heard then isn't part of the video either.
        if (!acceptAudio || paused || !clockStarted || frames <= 0 || channels <= 0) {
            std::lock_guard micLock(microphoneMutex);
            microphoneQueue.clear();
            return;
        }
        int64_t const nowUs = ElapsedNs() / 1000;
        if (!audioSeen) {
            audioStartUs = nowUs;
            audioSeen = true;
        }
        std::lock_guard lock(audioMutex);
        if (!acceptAudio) return;  // shutdown may have finished waiting for this callback
        // Bound memory if the worker stalls: two seconds of stereo.
        size_t const cap = size_t(settings.sampleRate) * 2 * 2;
        if (audioQueue.size() > cap) return;
        // Audio timestamps count samples, so a stretch without callbacks (a scene load with no active
        // listener, an audio dropout, or samples dropped above) would pull the rest of the sound
        // early. It becomes silence: over 0.2 s at once, and a shorter one once every gap in a
        // quarter second still exceeds 20 ms. Callback jitter closes again within that.
        int64_t const rate = settings.sampleRate;
        int64_t const gap = (nowUs - audioStartUs) * rate / 1'000'000 - audioFramesPushed;
        gapFloor = std::min(gapFloor, gap);
        bool const settled = nowUs - gapWindowUs >= 250'000;
        int64_t silence = 0;
        if (gap > rate / 5) silence = std::min(gap, rate * 10);
        else if (settled && gapFloor > rate / 50) silence = gapFloor;
        if (silence > 0 || settled) {
            gapFloor = INT64_MAX;
            gapWindowUs = nowUs;
        }
        if (silence > 0) silenceQueue.emplace_back(audioQueue.size(), silence);  // written by the worker
        audioFramesPushed += silence + frames;
        thread_local std::vector<float> voice;
        {
            std::lock_guard micLock(microphoneMutex);
            // The voice heard during a gap that just became silence still waits at the front; it goes,
            // all but one callback's worth, so the voice stays with the picture like the game audio.
            if (silence > 0 && microphoneQueue.size() > size_t(frames))
                microphoneQueue.erase(microphoneQueue.begin(),
                                      microphoneQueue.begin() + std::min(microphoneQueue.size() - size_t(frames), size_t(silence)));
            auto const take = std::min(microphoneQueue.size(), size_t(frames));
            voice.assign(microphoneQueue.begin(), microphoneQueue.begin() + take);
            microphoneQueue.erase(microphoneQueue.begin(), microphoneQueue.begin() + take);
        }
        // The game draws everything late by its audio latency, so notes land when they're heard;
        // its sound is mixed before that, so it waits here as long to match the picture. The
        // microphone is live, like the picture. A changed latency applies at once: a longer one
        // starts with silence (the older frames it reaches back to were played), a shorter one skips ahead.
        size_t const ring = gameDelayLine.size() / 2;
        size_t const delay = std::min(size_t(std::lround(std::max(0.0f, gameAudioDelay.load()) * rate)), ring - 1);
        for (; delayFrames < delay; ++delayFrames) {
            size_t const played = (delayWrite + ring - delayFrames - 1) % ring;
            gameDelayLine[played * 2] = gameDelayLine[played * 2 + 1] = 0;
        }
        delayFrames = delay;
        // A source that is off has a gain of 0 (see SetVolumes).
        float const game = gameVolume.load(), mic = microphoneVolume.load();
        size_t const base = audioQueue.size();
        audioQueue.resize(base + size_t(frames) * 2);
        int16_t* out = audioQueue.data() + base;
        for (int i = 0; i < frames; i++) {
            float* in = &gameDelayLine[delayWrite * 2];
            in[0] = samples[i * channels];
            in[1] = channels > 1 ? samples[i * channels + 1] : samples[i * channels];
            float const* held = &gameDelayLine[((delayWrite + ring - delay) % ring) * 2];
            delayWrite = (delayWrite + 1) % ring;
            float const v = size_t(i) < voice.size() ? voice[i] * mic : 0.0f;
            out[i * 2] = int16_t(std::clamp(held[0] * game + v, -1.0f, 1.0f) * 32767.0f);
            out[i * 2 + 1] = int16_t(std::clamp(held[1] * game + v, -1.0f, 1.0f) * 32767.0f);
        }
    }

    void Recording::SetGameAudioDelay(float seconds) { gameAudioDelay = seconds; }

    void Recording::SetVolumes(float game, float microphone) {
        gameVolume = game;
        microphoneVolume = microphone;
    }

    void Recording::PushMicrophone(float const* samples, int frames) {
        std::lock_guard lock(microphoneMutex);
        // Off (or at 0%): nothing it hears is kept, nor what still waits, so a running recording stops
        // taking the voice the moment the setting changes.
        if (microphoneVolume.load() <= 0) {
            microphoneQueue.clear();
            return;
        }
        if (!acceptAudio || paused || !clockStarted) return;
        microphoneQueue.insert(microphoneQueue.end(), samples, samples + frames);
        // Keep the voice close to the game audio: past 0.2 s waiting (the game audio paused or
        // stalled), keep only the newest 50 ms.
        size_t const rate = size_t(settings.sampleRate);
        if (microphoneQueue.size() > rate / 5) microphoneQueue.erase(microphoneQueue.begin(), microphoneQueue.end() - rate / 20);
    }

    void Recording::EndVideoInput() {
        if (videoInputEnded.exchange(true)) return;
        media_status_t st = AMediaCodec_signalEndOfInputStream(video);
        if (st != AMEDIA_OK) WARNING("signalEndOfInputStream failed ({})", (int)st);
    }

    void Recording::Stop(bool immediate) {
        stopRequested = true;
        if (immediate) EndVideoInput();
    }

    void Recording::Run() {
        int64_t stopSeenNs = 0;
        while (!(videoTrack.done && (!audio || audioTrack.done))) {
            if (audio && !audioInputEnded) FeedAudio(stopRequested && videoTrack.done);
            Drain(video, videoTrack, 10'000);
            // Once the video has ended the wait moves to the audio, so its last frames don't spin the loop.
            if (audio) Drain(audio, audioTrack, videoTrack.done ? 10'000 : 0);

            // Also when the video ends first: the muxer waits for audio, so a short recording that
            // never got any would otherwise lose its video too, and video would pile up in memory.
            if (audio && (!audioSeen || !audioTrack.format) && (ElapsedNs() > kAudioWaitNs || videoTrack.done))
                DropAudio(audioSeen ? "the AAC encoder never reported its format" : "S4: no OnAudioFilterRead callbacks");
            // The audio format can arrive before the first samples do (see TryStartMuxer).
            TryStartMuxer();

            if (stopRequested) {
                int64_t now = MonotonicNs();
                if (!stopSeenNs) stopSeenNs = now;
                if (now - stopSeenNs > kStopTimeoutNs) {
                    WARNING("Encoders did not finish within 5 s; closing the file anyway");
                    break;
                }
            }
        }
        Finish();
    }

    void Recording::FeedAudio(bool endInput) {
        // While the encoder takes no input, samples wait in the capped queue instead of growing here.
        if (endInput || audioLocal.size() < size_t(settings.sampleRate) * 2 * 2) {
            size_t const base = audioLocal.size();
            {
                std::lock_guard lock(audioMutex);
                if (endInput) acceptAudio = false;
                audioLocal.insert(audioLocal.end(), audioQueue.begin(), audioQueue.end());
                audioQueue.clear();
                silenceLocal.swap(silenceQueue);
            }
            // The audio thread's gaps as silence, the last first so the earlier positions still hold.
            for (auto it = silenceLocal.rbegin(); it != silenceLocal.rend(); ++it)
                audioLocal.insert(audioLocal.begin() + base + it->first, size_t(it->second) * 2, int16_t(0));
            silenceLocal.clear();
        }
        // Read from the front by a cursor; what went to the encoder is dropped once at the end.
        size_t used = 0;
        while (used < audioLocal.size() || endInput) {
            ssize_t idx = AMediaCodec_dequeueInputBuffer(audio, 0);
            if (idx < 0) break;
            size_t cap = 0;
            uint8_t* buf = AMediaCodec_getInputBuffer(audio, idx, &cap);
            size_t const left = (audioLocal.size() - used) * sizeof(int16_t);
            size_t bytes = std::min(cap & ~size_t(3), left);
            memcpy(buf, audioLocal.data() + used, bytes);
            int64_t ptsUs = audioStartUs + audioFramesQueued * 1'000'000 / settings.sampleRate;
            bool last = endInput && bytes == left;
            AMediaCodec_queueInputBuffer(audio, idx, 0, bytes, ptsUs, last ? AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM : 0);
            audioFramesQueued += bytes / 4;
            used += bytes / sizeof(int16_t);
            if (last) {
                audioInputEnded = true;
                acceptAudio = false;
                break;
            }
        }
        audioLocal.erase(audioLocal.begin(), audioLocal.begin() + used);
    }

    void Recording::DropAudio(char const* reason) {
        WARNING("Recording video only: {}", reason);
        acceptAudio = false;
        AMediaCodec_stop(audio);
        AMediaCodec_delete(audio);
        audio = nullptr;
        TryStartMuxer();
    }

    void Recording::Drain(AMediaCodec* codec, Track& track, int64_t timeoutUs) {
        if (track.done) return;
        AMediaCodecBufferInfo info;
        while (true) {
            ssize_t idx = AMediaCodec_dequeueOutputBuffer(codec, &info, timeoutUs);
            timeoutUs = 0;
            if (idx == AMEDIACODEC_INFO_TRY_AGAIN_LATER) return;
            if (idx == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) continue;
            if (idx == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
                if (track.format) AMediaFormat_delete(track.format);
                track.format = AMediaCodec_getOutputFormat(codec);
                TryStartMuxer();
                continue;
            }
            if (idx < 0) {
                ERROR("dequeueOutputBuffer failed ({})", (int)idx);
                track.done = true;
                Stop(true);
                return;
            }
            size_t size = 0;
            uint8_t* data = AMediaCodec_getOutputBuffer(codec, idx, &size);
            // Codec config (SPS/PPS, AAC config) is already in the track format.
            if (data && info.size > 0 && !(info.flags & AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG)) Write(track, data, info);
            AMediaCodec_releaseOutputBuffer(codec, idx, false);
            if (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) {
                track.done = true;
                return;
            }
        }
    }

    void Recording::TryStartMuxer() {
        // The AAC encoder reports its format before any input, so also wait for real audio;
        // otherwise a dropped audio stream leaves an empty track in the file.
        if (muxerStarted || muxerFailed || !videoTrack.format || (audio && (!audioTrack.format || !audioSeen))) return;
        videoTrack.index = AMediaMuxer_addTrack(muxer, videoTrack.format);
        if (audio) audioTrack.index = AMediaMuxer_addTrack(muxer, audioTrack.format);
        if (videoTrack.index < 0 || (audio && audioTrack.index < 0) || AMediaMuxer_start(muxer) != AMEDIA_OK) {
            ERROR("Muxer failed to start; nothing will be saved");
            muxerFailed = true;
            Stop(true);
            return;
        }
        muxerStarted = true;
        for (auto& p : pending) {
            if (p.track->index >= 0) WriteToMuxer(*p.track, p.data.data(), p.info);
        }
        pending.clear();
    }

    void Recording::Write(Track& track, uint8_t const* data, AMediaCodecBufferInfo info) {
        // NDK output pointers already include the offset, even when older Android reports it again.
        info.offset = 0;
        if (&track == &videoTrack) videoFrames++;
        if (muxerStarted) {
            WriteToMuxer(track, data, info);
            return;
        }
        // Samples that arrive before both track formats are known.
        PendingSample p{&track, std::vector<uint8_t>(data + info.offset, data + info.offset + info.size), info};
        p.info.offset = 0;
        pending.push_back(std::move(p));
    }

    void Recording::WriteToMuxer(Track& track, uint8_t const* data, AMediaCodecBufferInfo const& info) {
        if (writeFailed) return;
        media_status_t st = AMediaMuxer_writeSampleData(muxer, track.index, data, &info);
        if (st == AMEDIA_OK) return;
        // Usually a full disk: end the file here so what was written stays playable.
        ERROR("Writing the recording failed ({}); stopping it", (int)st);
        writeFailed = true;
        Stop(true);
    }

    void Recording::Finish() {
        acceptAudio = false;
        microphone.reset();
        bool saved = false;
        if (muxerStarted) {
            if (media_status_t st = AMediaMuxer_stop(muxer); st == AMEDIA_OK) {
                INFO("Saved {} ({} video frames, {:.1f} s, audio {})", settings.path, videoFrames, ElapsedNs() / 1e9,
                     audio ? "on" : "off");
                saved = true;
            } else {
                ERROR("Could not finish {} ({}); the file may not play", settings.path, (int)st);
            }
        } else {
            WARNING("Nothing was encoded; removing {}", settings.path);
        }
        AMediaMuxer_delete(muxer);
        muxer = nullptr;
        if (saved) {
            close(fd);
            fd = -1;
            AddToGallery(settings.path);
        }
        if (video) AMediaCodec_stop(video);
        if (audio) AMediaCodec_stop(audio);
        // fd, codecs and window are released by the destructor (see there).
    }

    namespace {
        std::mutex targetMutex;
        std::weak_ptr<Recording> target;  // guarded by targetMutex
    }

    void SetAudioTarget(std::shared_ptr<Recording> const& recording) {
        std::lock_guard lock(targetMutex);
        target = recording;
    }

    void PushAudioToTarget(float const* samples, int frames, int channels) {
        std::shared_ptr<Recording> r;
        {
            std::lock_guard lock(targetMutex);
            r = target.lock();
        }
        if (r) r->PushAudio(samples, frames, channels);
    }
}
