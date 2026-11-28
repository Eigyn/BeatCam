#include "SpectatorCamera.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <ctime>
#include <exception>
#include <filesystem>
#include <string>
#include <unordered_set>
#include <vector>

#include "Config.hpp"
#include "Recording.hpp"
#include "RenderBridge.hpp"
#include "System/Type.hpp"
#include "UnityEngine/AudioListener.hpp"
#include "UnityEngine/AudioSettings.hpp"
#include "UnityEngine/CameraClearFlags.hpp"
#include "UnityEngine/Component.hpp"
#include "UnityEngine/Object.hpp"
#include "UnityEngine/Quaternion.hpp"
#include "UnityEngine/Rendering/GraphicsDeviceType.hpp"
#include "UnityEngine/StereoTargetEyeMask.hpp"
#include "UnityEngine/SystemInfo.hpp"
#include "UnityEngine/Time.hpp"
#include "UnityEngine/Transform.hpp"
#include "UnityEngine/Vector3.hpp"
#include "System/IntPtr.hpp"
#include "logging.hpp"

DEFINE_TYPE(BeatCam, SpectatorCamera);
DEFINE_TYPE(BeatCam, AudioTap);

using namespace UnityEngine;

namespace BeatCam {
    struct SpectatorState {
        Config config;
        std::shared_ptr<Recording> recording;
        uint32_t texture = 0;
        float accumulator = 0;
        bool gamePaused = false;
        bool resumeAfterAppPause = false;
        // Frame-time stats, logged every 30 s.
        std::vector<float> frameTimes;
        float windowTime = 0;
        int renders = 0;
        double renderCpuMs = 0;
    };

    namespace {
        // Exceptions from il2cpp calls must not escape into Unity or the game's hooks.
        template <typename F>
        bool Guard(char const* where, F&& f) {
            try {
                f();
                return true;
            } catch (std::exception const& e) {
                ERROR("{} failed: {}", where, e.what());
            } catch (...) {
                ERROR("{} failed", where);
            }
            return false;
        }

        std::string Timestamp() {
            std::time_t now = std::time(nullptr);
            char buf[32];
            std::strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", std::localtime(&now));
            return buf;
        }

        std::shared_ptr<Recording> StartRecording(Config const& c) {
            RecordingSettings s{c.width, c.height, c.fps, c.bitrate, c.audio, AudioSettings::get_outputSampleRate(), ""};
            std::string const file = "/BeatCam_" + Timestamp() + ".mp4";
            s.path = c.outputDir + file;
            if (auto r = Recording::Start(s)) return r;
            // Fall back to our own folder, which mods can always write.
            std::string const fallback = DataDir() + "Recordings";
            std::error_code ec;
            std::filesystem::create_directories(fallback, ec);
            s.path = fallback + file;
            return Recording::Start(s);
        }

        void LogStats(SpectatorState& s) {
            auto& v = s.frameTimes;
            float const maxDt = *std::max_element(v.begin(), v.end());
            // No per-frame "missed" count: OpenXR pacing lets a slow main-thread frame borrow from
            // the next, so deltaTime alternates without any dropped headset frame. A drop shows as
            // fps below the refresh rate; GPU-side drops need OVR Metrics Tool.
            INFO("Perf: {:.1f} fps, worst {:.1f} ms, {} spectator renders, Render() {:.2f} ms CPU", v.size() / s.windowTime,
                 maxDt * 1000, s.renders, s.renders ? s.renderCpuMs / s.renders : 0.0);
            v.clear();
            s.windowTime = 0;
            s.renders = 0;
            s.renderCpuMs = 0;
        }
    }

    void SpectatorCamera::AttachTo(GlobalNamespace::AudioTimeSyncController* song) {
        Guard("Creating the spectator camera", [&] {
            auto host = song->get_gameObject();
            if (host->GetComponent<SpectatorCamera*>()) return;
            Config config = LoadConfig();
            if (!config.enabled) return;
            auto self = host->AddComponent<SpectatorCamera*>();
            self->song = song;
            self->state = new SpectatorState{config};
            // A half-built spectator cleans itself up through OnDestroy.
            if (!Guard("Setting up the spectator camera", [&] { self->Init(); })) Object::Destroy(self);
        });
    }

    void SpectatorCamera::Init() {
        auto const& c = state->config;
        static bool loggedDevice = false;
        if (!loggedDevice) {
            loggedDevice = true;
            int api = SystemInfo::get_graphicsDeviceType().value__;
            INFO("Device {}, graphics API {} ({})", static_cast<std::string>(SystemInfo::get_deviceModel()), api,
                 api == 11 ? "OpenGLES3" : api == 21 ? "Vulkan" : "other");
        }

        auto main = Camera::get_main();
        if (!main) {
            ERROR("No main camera; spectator not created");
            return;
        }

        // Ported from Camera2 Behaviours/Cam.cs (MIT): clone the HMD camera so the spectator
        // renders the same scene, then strip what makes the clone follow the headset.
        static std::unordered_set<std::string> const strip = {"AudioListener", "LIV", "MainCamera", "MeshCollider",
                                                                "TrackedPoseDriver", "DepthTextureController"};
        auto clone = Object::Instantiate(main->get_gameObject());
        clone->set_name("BeatCamSpectator");
        clone->set_tag("Untagged");
        auto t = clone->get_transform();
        for (int i = t->get_childCount() - 1; i >= 0; i--) Object::Destroy(t->GetChild(i)->get_gameObject());
        for (auto component : clone->GetComponents<Component*>()) {
            if (strip.contains(static_cast<std::string>(component->GetType()->get_Name()))) Object::DestroyImmediate(component);
        }

        spectator = clone->GetComponent<Camera*>();
        spectator->set_enabled(false);  // rendered by hand in LateUpdate, at the output frame rate
        spectator->set_stereoTargetEye(StereoTargetEyeMask::None);
        spectator->set_clearFlags(CameraClearFlags::SolidColor);
        spectator->set_fieldOfView(c.fov);

        target = RenderTexture::New_ctor(c.width, c.height, 24);
        // No MSAA: the encoder samples this texture directly, and an MSAA target has no
        // single texture to sample.
        target->set_antiAliasing(1);
        target->set_useMipMap(false);
        target->Create();
        spectator->set_targetTexture(target);
        spectator->set_aspect(float(c.width) / float(c.height));
        state->texture = uint32_t(reinterpret_cast<uintptr_t>(static_cast<void*>(target->GetNativeTexturePtr().m_value)));

        t->set_position(Vector3(c.position[0], c.position[1], c.position[2]));
        t->set_rotation(Quaternion::Euler(c.rotation[0], c.rotation[1], c.rotation[2]));

        if (!c.renderEnabled) {
            INFO("renderEnabled is false; measuring frame times only");
            return;
        }

        if (c.audio) {
            // Unity mixes through the one active and enabled listener; a filter on any other is never called.
            for (auto l : Object::FindObjectsOfType<AudioListener*>()) {
                if (!l->get_isActiveAndEnabled()) continue;
                audioTap = l->get_gameObject()->AddComponent<AudioTap*>();
                break;
            }
            if (!audioTap) WARNING("No active AudioListener; recording video only");
        }
        BeginRecording();
    }

    void SpectatorCamera::BeginRecording() {
        state->recording = StartRecording(state->config);
        if (state->recording && audioTap) SetAudioTarget(state->recording);
        state->gamePaused = false;
    }

    void SpectatorCamera::EndRecording(bool immediate) {
        if (!state->recording) return;
        SetAudioTarget(nullptr);
        RenderBridge::QueueEnd(state->recording);
        state->recording->Stop(immediate);
        state->recording.reset();
    }

    void SpectatorCamera::LateUpdate() {
        if (!state) return;
        Guard("Spectator update", [&] {
            auto& s = *state;
            float const dt = Time::get_unscaledDeltaTime();
            s.frameTimes.push_back(dt);
            s.windowTime += dt;
            if (s.windowTime >= 30.0f) LogStats(s);

            // Pausing the game pauses the recording, so the file has no pause-menu gap.
            bool const paused = song && song->get_state() != GlobalNamespace::AudioTimeSyncController_State::Playing;
            if (paused != s.gamePaused) {
                s.gamePaused = paused;
                if (s.recording) s.recording->SetPaused(paused);
            }
            if (paused || !s.config.renderEnabled || !spectator) return;

            float const interval = 1.0f / float(s.config.fps);
            s.accumulator += dt;
            if (s.accumulator < interval) return;
            s.accumulator = std::fmod(s.accumulator, interval);

            auto const t0 = std::chrono::steady_clock::now();
            spectator->Render();
            s.renderCpuMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            s.renders++;
            if (s.recording) RenderBridge::QueueFrame(s.recording, s.texture, s.recording->VideoFramePtsNs());
        });
    }

    void SpectatorCamera::OnApplicationPause(bool pauseStatus) {
        if (!state) return;
        Guard("Handling app pause", [&] {
            if (pauseStatus && state->recording) {
                // The app may be killed while suspended, so finish the file now. Unity may not
                // render again first, hence the immediate stop.
                INFO("App paused; finishing the recording");
                EndRecording(true);
                state->resumeAfterAppPause = true;
            } else if (!pauseStatus && state->resumeAfterAppPause) {
                state->resumeAfterAppPause = false;
                INFO("App resumed; starting a new recording");
                BeginRecording();
            }
        });
    }

    void SpectatorCamera::OnDestroy() {
        if (!state) return;
        Guard("Destroying the spectator camera", [&] {
            EndRecording(false);
            if (audioTap) Object::Destroy(audioTap);
            if (spectator) Object::Destroy(spectator->get_gameObject());
            // Unity queues the texture release behind our pending render-thread events.
            if (target) Object::Destroy(target);
        });
        delete state;
        state = nullptr;
    }

    void AudioTap::OnAudioFilterRead(ArrayW<float> data, int channels) {
        if (channels > 0) PushAudioToTarget(data.begin(), int(data.size()) / channels, channels);
    }
}
