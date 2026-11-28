#include "SpectatorCamera.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <ctime>
#include <exception>
#include <filesystem>
#include <random>
#include <string>
#include <unordered_set>
#include <vector>

#include "BeatSaber/Settings/RoomSettings.hpp"
#include "BeatSaber/Settings/Settings.hpp"
#include "Unity/Mathematics/float3.hpp"
#include "CameraStore.hpp"
#include "Config.hpp"
#include "CullingMask.hpp"
#include "GlobalNamespace/EnvironmentSpawnRotation.hpp"
#include "GlobalNamespace/SettingsManager.hpp"
#include "GlobalNamespace/VRCenterAdjust.hpp"
#include "Level.hpp"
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
#include "beatsaber-hook/shared/utils/typedefs-wrappers.hpp"
#include "logging.hpp"

DEFINE_TYPE(BeatCam, SpectatorCamera);
DEFINE_TYPE(BeatCam, AudioTap);

using namespace UnityEngine;

// bs-cordl value types have empty default constructors (fields stay uninitialized), so every
// Vector3 and Quaternion here is constructed with explicit values.

namespace BeatCam {
    // One configured camera. The pose logic is ported from Camera2 (MIT):
    // Middlewares/Smoothfollow.cs, Follow360.cs, MovementScriptProcessor.cs and the transformer
    // order of Utils/TransformChain.cs.
    struct View {
        CameraConfig config;
        SafePtrUnity<Camera> camera;
        // Each camera renders full-frame into its own texture, placed in the video by the
        // render bridge, as Camera2 does. Sharing one texture through Camera.rect breaks the
        // game's post-processing, which redraws the whole target.
        SafePtrUnity<RenderTexture> texture;
        FrameLayer layer{};
        float fov = 0;

        bool smoothReady = false;
        Vector3 smoothPos = Vector3(0, 0, 0);
        Quaternion smoothRot = Quaternion(0, 0, 0, 1);

        float rotateAmount = 0;
        Vector3 follow360Pos = Vector3(0, 0, 0);
        Quaternion follow360Rot = Quaternion(0, 0, 0, 1);

        MovementScript const* script = nullptr;
        std::optional<MovementPlayer> player;
        Vector3 lastPos = Vector3(0, 0, 0), scriptPos = Vector3(0, 0, 0);
        Quaternion lastRot = Quaternion(0, 0, 0, 1), scriptRot = Quaternion(0, 0, 0, 1);
        float lastFov = 0;
    };

    struct SpectatorState {
        Config config;
        CameraSetup setup;
        std::vector<View> views;  // in render order (Camera2 "layer", low to high)
        SafePtrUnity<Transform> head;
        SafePtrUnity<GlobalNamespace::EnvironmentSpawnRotation> spawnRotation;
        float spawnLookupTimer = 0;
        Vector3 roomCenter = Vector3(0, 0, 0);
        std::shared_ptr<Recording> recording;
        float accumulator = 0;
        float sinceRender = 0;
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

        Quaternion const kIdentity(0, 0, 0, 1);
        Vector3 Vec(float const (&v)[3]) { return Vector3(v[0], v[1], v[2]); }
        Vector3 Add(Vector3 a, Vector3 b) { return Vector3(a.x + b.x, a.y + b.y, a.z + b.z); }
        Vector3 Sub(Vector3 a, Vector3 b) { return Vector3(a.x - b.x, a.y - b.y, a.z - b.z); }
        Vector3 Rotate(Quaternion q, Vector3 v) { return Quaternion::op_Multiply(q, v); }
        Quaternion Mul(Quaternion a, Quaternion b) { return Quaternion::op_Multiply(a, b); }
        Quaternion Euler(float const (&e)[3]) { return Quaternion::Euler(e[0], e[1], e[2]); }

        // Camera2 Smoothfollow.ClampAngle: limits like -80:80 on a 0..360 Euler angle.
        float ClampAngle(float angle, float from, float to) {
            if (angle < 0) angle += 360;
            if (angle > 180) return std::max(angle, 360 + from);
            return std::min(angle, to);
        }

        // Unity's Mathf.LerpAngle.
        float LerpAngle(float a, float b, float t) {
            float d = b - a;
            d = std::clamp(d - std::floor(d / 360) * 360, 0.0f, 360.0f);
            if (d > 180) d -= 360;
            return a + d * std::clamp(t, 0.0f, 1.0f);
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
            INFO("Perf: {:.1f} fps, worst {:.1f} ms, {} renders of {} cameras, Render() {:.2f} ms CPU", v.size() / s.windowTime,
                 maxDt * 1000, s.renders, s.views.size(), s.renders ? s.renderCpuMs / s.renders : 0.0);
            v.clear();
            s.windowTime = 0;
            s.renders = 0;
            s.renderCpuMs = 0;
        }

        // Ported from Camera2 Behaviours/Cam.cs (MIT): clone the HMD camera so the spectator
        // renders the same scene, then strip what makes the clone follow the headset.
        GameObject* CloneHeadCamera(Camera* main) {
            // MainCameraCullingMask is not in Camera2's list: on Quest it would reset our masks.
            static std::unordered_set<std::string> const strip = {"AudioListener",     "LIV",
                                                                    "MainCamera",        "MeshCollider",
                                                                    "TrackedPoseDriver", "DepthTextureController",
                                                                    "MainCameraCullingMask"};
            auto clone = Object::Instantiate(main->get_gameObject());
            clone->set_tag("Untagged");
            auto t = clone->get_transform();
            for (int i = t->get_childCount() - 1; i >= 0; i--) Object::Destroy(t->GetChild(i)->get_gameObject());
            for (auto component : clone->GetComponents<Component*>()) {
                if (strip.contains(static_cast<std::string>(component->GetType()->get_Name()))) Object::DestroyImmediate(component);
            }
            auto cam = clone->GetComponent<Camera*>();
            cam->set_enabled(false);  // rendered by hand in LateUpdate, at the output frame rate
            cam->set_stereoTargetEye(StereoTargetEyeMask::None);
            cam->set_clearFlags(CameraClearFlags::SolidColor);
            return clone;
        }

        // The camera's own texture, sized like its part of the video (Camera2 Cam.UpdateRenderTextureAndView,
        // without render scale), and where that part sits.
        std::pair<RenderTexture*, FrameLayer> CreateTexture(CameraConfig const& c, int outWidth, int outHeight) {
            auto const& r = c.viewRect;
            // Camera2 limits a view to twice the screen size.
            int const w = std::clamp(int(std::lround(r.width * outWidth)), 16, 2 * outWidth);
            int const h = std::clamp(int(std::lround(r.height * outHeight)), 16, 2 * outHeight);
            auto rt = RenderTexture::New_ctor(w, h, 24);
            // No MSAA: the encoder samples this texture directly, and an MSAA target has no
            // single texture to sample.
            rt->set_antiAliasing(1);
            rt->set_useMipMap(false);
            rt->Create();
            auto const gl = uint32_t(reinterpret_cast<uintptr_t>(static_cast<void*>(rt->GetNativeTexturePtr().m_value)));
            return {rt, FrameLayer{gl, int(std::lround(r.x * outWidth)), int(std::lround(r.y * outHeight)), w, h}};
        }

        void ConfigureCamera(Camera* cam, CameraConfig const& c, int gameMask, RenderTexture* target) {
            cam->set_targetTexture(target);
            cam->ResetAspect();
            cam->set_fieldOfView(c.fov);
            cam->set_orthographic(c.orthographic);
            cam->set_orthographicSize(c.fov * 0.0333f);  // Camera2's FOV-to-size factor
            cam->set_farClipPlane(c.farZ);
            if (c.nearZ > 0) cam->set_nearClipPlane(c.nearZ);
            cam->set_depth(float(c.layer));
            cam->set_cullingMask(BuildCullingMask(gameMask, c));
        }

        // Camera2 GameScenes.cs: the platform outline is not on the floor layer, so hiding the
        // floor needs it moved there.
        void MovePlatformToItsLayer() {
            for (char const* path : {"Environment/PlayersPlace/Construction", "Environment/PlayersPlace/Frame",
                                     "Environment/PlayersPlace/RectangleFakeGlow"})
                if (auto go = GameObject::Find(path)) go->set_layer(Layer::PlayerPlatform);
        }

        void UpdateSmoothFollow(View& v, Transform* head, float dt) {
            auto const& sf = v.config.smoothFollow;
            Vector3 pos = head->get_position();
            Quaternion rot = head->get_rotation();
            auto clampPos = [](float& value, Range const& r) {
                if (r.IsSet()) value = std::clamp(value, r.min, r.max);
            };
            clampPos(pos.x, sf.posX);
            clampPos(pos.y, sf.posY);
            clampPos(pos.z, sf.posZ);
            if (sf.rotX.IsSet() || sf.rotY.IsSet() || sf.rotZ.IsSet()) {
                Vector3 e = rot.get_eulerAngles();
                if (sf.rotX.IsSet()) e.x = ClampAngle(e.x, sf.rotX.min, sf.rotX.max);
                if (sf.rotY.IsSet()) e.y = ClampAngle(e.y, sf.rotY.min, sf.rotY.max);
                if (sf.rotZ.IsSet()) e.z = ClampAngle(e.z, sf.rotZ.min, sf.rotZ.max);
                rot = Quaternion::Euler(e.x, e.y, e.z);
            }
            if (!v.smoothReady) {
                v.smoothPos = pos;
                v.smoothRot = rot;
                v.smoothReady = true;
            } else {
                v.smoothPos = Vector3::Lerp(v.smoothPos, pos, dt * sf.position);
                v.smoothRot = Quaternion::Slerp(v.smoothRot, rot, dt * sf.rotation);
            }
        }

        void UpdateFollow360(View& v, Vector3 offsetPos, Vector3 roomCenter, float targetRotation, float dt) {
            if (targetRotation == 0 || v.rotateAmount == targetRotation) return;
            float step = targetRotation;
            // Don't spend steps on the last little bit.
            if (std::abs(v.rotateAmount - targetRotation) > 0.3f) step = LerpAngle(v.rotateAmount, targetRotation, dt * v.config.follow360.smoothing);
            Quaternion r = Quaternion::Euler(0, step, 0);
            // Orbit the room center, expressed as an offset on top of the camera's own position.
            v.follow360Pos = Sub(Add(Rotate(r, Sub(offsetPos, roomCenter)), roomCenter), offsetPos);
            v.follow360Rot = r;
            v.rotateAmount = step;
        }

        void UpdateMovementScript(View& v, float dt, float songTime) {
            auto const& frames = v.script->frames;
            auto active = v.player->Update(dt, songTime, [&](int i) {
                auto const& f = frames[i];
                v.lastPos = v.scriptPos = Vec(f.position);
                v.lastRot = v.scriptRot = Euler(f.rotation);
                if (f.fov > 0) v.lastFov = v.fov = f.fov;
            });
            if (!active) return;
            auto const& f = frames[active->first];
            float const p = active->second;
            v.scriptPos = Vector3::LerpUnclamped(v.lastPos, Vec(f.position), p);
            v.scriptRot = Quaternion::Lerp(v.lastRot, Euler(f.rotation), p);
            if (f.fov > 0) v.fov = v.lastFov + (f.fov - v.lastFov) * p;
        }

        // Camera2's transformer chain: smooth follow, position offset, 360 follow, movement
        // script, each applied on top of the previous result.
        void UpdateView(SpectatorState& s, View& v, float dt, float songTime) {
            auto const& c = v.config;
            Vector3 pos(0, 0, 0);
            Quaternion rot = kIdentity;
            auto apply = [&](Vector3 p, Quaternion r, bool absolute) {
                pos = Add(pos, absolute ? p : Rotate(rot, p));
                rot = absolute ? Mul(r, rot) : Mul(rot, r);
            };

            if (c.type == CameraType::FirstPerson && s.head) {
                UpdateSmoothFollow(v, s.head.ptr(), dt);
                apply(v.smoothPos, v.smoothRot, false);
            }

            bool const scripted = v.player && c.type != CameraType::FirstPerson;
            bool const fromOrigin = scripted && c.movement.fromOrigin;
            Vector3 const offsetPos = fromOrigin ? Vector3(0, 0, 0) : Vec(c.targetPos);
            // Non-pivoting offsets look wrong on 360 levels, so Camera2 forces pivoting there.
            bool const absolute = c.type != CameraType::Positionable && !c.smoothFollow.pivotingOffset && !Level::is360;
            apply(offsetPos, fromOrigin ? kIdentity : Euler(c.targetRot), absolute);

            if (c.type == CameraType::Positionable && c.follow360.enabled && Level::is360 && s.spawnRotation) {
                UpdateFollow360(v, offsetPos, s.roomCenter, s.spawnRotation->get_targetRotation(), dt);
                apply(v.follow360Pos, v.follow360Rot, true);
            }

            if (scripted) {
                UpdateMovementScript(v, dt, songTime);
                apply(v.scriptPos, v.scriptRot, false);
            }

            auto t = v.camera->get_transform();
            t->set_position(pos);
            t->set_rotation(rot);
            v.camera->set_fieldOfView(v.fov);
        }
    }

    void SpectatorCamera::AttachTo(GlobalNamespace::AudioTimeSyncController* song) {
        Guard("Creating the spectator cameras", [&] {
            auto host = song->get_gameObject();
            if (host->GetComponent<SpectatorCamera*>()) return;
            Config config = LoadConfig();
            if (!config.enabled) return;
            auto self = host->AddComponent<SpectatorCamera*>();
            self->song = song;
            self->state = new SpectatorState{config};
            // A half-built spectator cleans itself up through OnDestroy.
            if (!Guard("Setting up the spectator cameras", [&] { self->Init(); })) Object::Destroy(self);
        });
    }

    void SpectatorCamera::Init() {
        auto& s = *state;
        auto const& c = s.config;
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
        s.head = main->get_transform();
        s.setup = LoadCameraSetup();

        std::vector<SceneType> candidates;
        if (Level::is360) candidates.push_back(SceneType::Playing360);
        candidates.push_back(SceneType::Playing);
        candidates.push_back(SceneType::Menu);
        std::vector<std::string> names;
        for (auto const& cam : s.setup.cameras) names.push_back(cam.name);
        std::vector<CameraConfig> active;
        for (auto const& name : ResolveCameras(s.setup.scenes, candidates, names))
            for (auto const& cam : s.setup.cameras)
                if (cam.name == name) active.push_back(cam);
        if (active.empty()) {
            WARNING("No cameras assigned to this scene in Scenes.json; not recording");
            return;
        }
        std::stable_sort(active.begin(), active.end(), [](auto const& a, auto const& b) { return a.layer < b.layer; });

        Level::relayerWalls = std::any_of(active.begin(), active.end(), [](auto const& v) { return v.visible.walls != WallVisibility::Visible; });
        if (Level::relayerWalls) {
            // Wall cores move to their own layer, which the headset must keep seeing (Camera2 TransparentWalls.cs).
            main->set_cullingMask(main->get_cullingMask() | Bit(Layer::WallTextures));
        }
        if (std::any_of(active.begin(), active.end(), [](auto const& v) { return !v.visible.floor; })) MovePlatformToItsLayer();

        for (auto vr : Object::FindObjectsOfType<GlobalNamespace::VRCenterAdjust*>()) {
            if (auto settings = vr->_settingsManager) {
                auto const center = settings->settings.room.center;  // Unity.Mathematics.float3
                s.roomCenter = Vector3(center.x, center.y, center.z);
                break;
            }
        }

        int const gameMask = main->get_cullingMask();
        auto templateObject = CloneHeadCamera(main);
        static std::mt19937 random{std::random_device{}()};
        std::string list;
        for (auto const& cfg : active) {
            auto go = Object::Instantiate(templateObject);
            go->set_name("BeatCam_" + cfg.name);
            View v{cfg};
            v.camera = go->GetComponent<Camera*>();
            auto [rt, layer] = CreateTexture(cfg, c.width, c.height);
            v.texture = rt;
            v.layer = layer;
            ConfigureCamera(v.camera.ptr(), cfg, gameMask, rt);
            v.fov = v.lastFov = cfg.fov;
            // Camera2 picks one of the camera's scripts at random.
            std::vector<MovementScript const*> scripts;
            for (auto const& name : cfg.movement.scripts)
                if (auto it = s.setup.scripts.find(name); it != s.setup.scripts.end()) scripts.push_back(&it->second);
            if (!scripts.empty() && cfg.type != CameraType::FirstPerson) {
                v.script = scripts[std::uniform_int_distribution<size_t>(0, scripts.size() - 1)(random)];
                v.player.emplace(v.script);
                // Start on the first keyframe, not the origin: Camera2's camera outlives songs, so
                // in practice it already sits where the script ended, which is the start pose.
                auto const& first = v.script->frames.front();
                v.lastPos = v.scriptPos = Vec(first.position);
                v.lastRot = v.scriptRot = Euler(first.rotation);
                if (first.fov > 0) v.fov = v.lastFov = first.fov;
            }
            list += cfg.name + (v.script ? " (scripted) " : " ");
            s.views.push_back(std::move(v));
        }
        Object::Destroy(templateObject);
        INFO("Cameras for this song: {}{}", list, Level::is360 ? "(360 level)" : "");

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
            if (paused || !s.config.renderEnabled || s.views.empty()) {
                s.sinceRender = 0;  // time spent paused must not advance movement scripts
                return;
            }

            if (Level::is360 && !s.spawnRotation && (s.spawnLookupTimer -= dt) <= 0) {
                s.spawnLookupTimer = 1.0f;
                auto found = Object::FindObjectsOfType<GlobalNamespace::EnvironmentSpawnRotation*>();
                if (found.size() > 0) s.spawnRotation = found[0];
            }

            s.sinceRender += dt;
            float const interval = 1.0f / float(s.config.fps);
            s.accumulator += dt;
            if (s.accumulator < interval) return;
            s.accumulator = std::fmod(s.accumulator, interval);

            float const step = s.sinceRender;
            s.sinceRender = 0;
            float const songTime = song ? song->_songTime : 0;
            auto const t0 = std::chrono::steady_clock::now();
            std::vector<FrameLayer> layers;
            for (auto& v : s.views) {
                if (!v.camera || !v.texture) continue;
                UpdateView(s, v, step, songTime);
                v.camera->Render();
                layers.push_back(v.layer);
            }
            s.renderCpuMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            s.renders++;
            if (s.recording) RenderBridge::QueueFrame(s.recording, std::move(layers), s.recording->VideoFramePtsNs());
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
        Guard("Destroying the spectator cameras", [&] {
            EndRecording(false);
            if (audioTap) Object::Destroy(audioTap);
            // Unity queues the texture releases behind our pending render-thread events.
            for (auto& v : state->views) {
                if (v.camera) Object::Destroy(v.camera->get_gameObject());
                if (v.texture) Object::Destroy(v.texture.ptr());
            }
        });
        Level::relayerWalls = false;
        delete state;
        state = nullptr;
    }

    void AudioTap::OnAudioFilterRead(ArrayW<float> data, int channels) {
        if (channels > 0) PushAudioToTarget(data.begin(), int(data.size()) / channels, channels);
    }
}
