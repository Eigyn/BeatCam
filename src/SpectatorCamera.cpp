#include "SpectatorCamera.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <ctime>
#include <exception>
#include <filesystem>
#include <random>
#include <string>
#include <tuple>
#include <unordered_map>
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
#include "PreviewScreen.hpp"
#include "Recording.hpp"
#include "RenderBridge.hpp"
#include "System/Type.hpp"
#include "UnityEngine/AudioListener.hpp"
#include "UnityEngine/AudioSettings.hpp"
#include "UnityEngine/CameraClearFlags.hpp"
#include "UnityEngine/ColorSpace.hpp"
#include "UnityEngine/QualitySettings.hpp"
#include "UnityEngine/Component.hpp"
#include "UnityEngine/Object.hpp"
#include "UnityEngine/Quaternion.hpp"
#include "UnityEngine/Rect.hpp"
#include "UnityEngine/RenderTextureFormat.hpp"
#include "UnityEngine/Rendering/GraphicsDeviceType.hpp"
#include "UnityEngine/StereoTargetEyeMask.hpp"
#include "UnityEngine/SystemInfo.hpp"
#include "UnityEngine/Time.hpp"
#include "UnityEngine/Transform.hpp"
#include "UnityEngine/Vector3.hpp"
#include "System/IntPtr.hpp"
#include "WorldCamGizmo.hpp"
#include "FramePacer.hpp"
#include "XrCapture.hpp"
#include "beatsaber-hook/shared/utils/typedefs-wrappers.hpp"
#include "logging.hpp"

DEFINE_TYPE(BeatCam, SpectatorCamera);
DEFINE_TYPE(BeatCam, AudioTap);
DEFINE_TYPE(BeatCam, MenuPreviewRunner);
DEFINE_TYPE(BeatCam, ManualRecorder);

using namespace UnityEngine;

// bs-cordl value types have empty default constructors (fields stay uninitialized), so every
// Vector3 and Quaternion here is constructed with explicit values.

namespace BeatCam {
    // BeatCam's view replaces the game's in the headset's recorder, casting and streams everywhere,
    // so the cameras render even with no recording or preview.
    constexpr bool kReplaceCapture = true;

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

        void Release() {
            if (camera) Object::Destroy(camera->get_gameObject());
            if (texture) Object::Destroy(texture.ptr());
        }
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
        std::unique_ptr<PreviewScreen> outputPreview;
        FramePacer pacer;
        bool songStopped = false;
        bool resumeAfterAppPause = false;
        // Frame-time stats, logged every 30 s.
        std::vector<float> frameTimes;
        float windowTime = 0;
        int renders = 0;
        double renderCpuMs = 0;
    };

    struct MenuPreviewState {
        SafePtrUnity<Camera> main;
        SafePtrUnity<Transform> previewParent;
        SpectatorState output;
        // The settings monitor: every camera of the setup, whatever its scene, stacked by layer with
        // each one's area outlined and named. Small views of the same canvas, rendered while shown.
        std::unique_ptr<PreviewScreen> monitor;
        std::vector<View> monitorViews;  // drawn through ByLayer
        Config monitorConfig;            // its canvas and portrait lines
        std::string selected;            // highlighted, and the one the handle moves
        std::unique_ptr<WorldCamGizmo> gizmo;
        std::function<void(Pose)> onRelease;
        // The movement script studio's preview camera (one view) and its screen.
        std::unique_ptr<PreviewScreen> studio;
        std::vector<View> studioViews;
        FramePacer pacer;
        // Set by RestoreMenuOutputWhenReady until the main camera is no longer the level's.
        bool waiting = false;
        float waitTime = 0;
        Camera* levelCamera = nullptr;  // compared only; it is being destroyed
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

        // Limits like -80:80 on a 0..360 Euler angle. Camera2's Smoothfollow.ClampAngle checks only
        // one bound per half turn, so a range like 30:60 let 20 through; this checks both.
        float ClampAngle(float angle, float from, float to) {
            if (angle > 180) angle -= 360;
            return std::clamp(angle, from, to);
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

        // A video's frame: the canvas, or in portrait mode its middle 9:16 starting offsetX in.
        struct VideoFrame {
            int width, height, offsetX;
        };

        VideoFrame RecordingFrame(Config const& c) {
            if (!c.portrait) return {c.width, c.height, 0};
            int const w = CanvasLayout::PortraitWidth(c.width, c.height);
            return {w, c.height, (c.width - w) / 2};
        }

        // The cameras' layers placed in that frame; parts outside it are cropped (see RenderBridge Composite).
        std::vector<FrameLayer> InFrame(std::vector<FrameLayer> layers, VideoFrame const& frame) {
            for (auto& l : layers) l.x -= frame.offsetX;
            return layers;
        }

        std::shared_ptr<Recording> StartRecording(Config const& c) {
            auto const frame = RecordingFrame(c);
            RecordingSettings s{frame.width, frame.height, c.fps, c.bitrate, c.audio || c.microphone, AudioSettings::get_outputSampleRate(), ""};
            s.gameAudio = c.audio;
            s.microphone = c.microphone;
            Recording::SetVolumes(c.audio ? c.gameVolume / 100.0f : 0, c.microphone ? c.microphoneVolume / 100.0f : 0);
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

        std::shared_ptr<Recording> manualRecording;
        SafePtrUnity<ManualRecorder> manualHost;
        // The last listener tapped and its tap, so ManualRecorder::Update only searches when they change.
        SafePtrUnity<AudioListener> tappedListener;
        SafePtrUnity<AudioTap> activeTap;

        // The tap on the active listener, added if it has none. Unity mixes through the one active
        // and enabled listener; a filter on any other is never called.
        AudioTap* TapActiveListener() {
            for (auto l : Object::FindObjectsOfType<AudioListener*>()) {
                if (!l->get_isActiveAndEnabled()) continue;
                auto go = l->get_gameObject();
                AudioTap* tap = go->GetComponent<AudioTap*>();
                if (!tap) tap = go->AddComponent<AudioTap*>();
                tappedListener = l;
                activeTap = tap;
                return tap;
            }
            return nullptr;
        }

        void EndManualRecording(bool immediate) {
            if (!manualRecording) return;
            SetAudioTarget(nullptr);
            RenderBridge::QueueEnd(manualRecording);
            manualRecording->Stop(immediate);
            manualRecording.reset();
        }

        void FeedManualRecording(std::vector<FrameLayer> const& layers, Config const& config) {
            if (!manualRecording) return;
            if (!manualRecording->AcceptsVideoFrames()) {
                EndManualRecording(false);  // the encoder stopped (error or full storage)
                return;
            }
            // Cameras laid out for another output (BeatCam.json edited between songs) would land in
            // the wrong place in this video, so it ends here rather than freeze.
            auto const frame = RecordingFrame(config);
            if (manualRecording->Width() != frame.width || manualRecording->Height() != frame.height) {
                WARNING("The video size changed to {}x{}; saving the recording", frame.width, frame.height);
                EndManualRecording(false);
                return;
            }
            RenderBridge::QueueFrame(manualRecording, InFrame(layers, frame), manualRecording->VideoFramePtsNs());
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
        GameObject* CloneHeadCamera(Camera* main, bool menu = false) {
            // MainCameraCullingMask is not in Camera2's list: on Quest it would reset our masks.
            static std::unordered_set<std::string> const strip = {"AudioListener",     "LIV",
                                                                    "MainCamera",        "MeshCollider",
                                                                    "TrackedPoseDriver", "DepthTextureController",
                                                                    "MainCameraCullingMask"};
            // The menu preview needs the game's environment effects. Strip menu controllers
            // and other mods' components before the clone can run their Unity callbacks.
            static std::unordered_set<std::string> const menuComponents = {
                "Transform", "Camera", "Skybox", "MainEffectController", "ImageEffectController", "BloomPrePass"};
            GameObject* staging = nullptr;
            if (menu) {
                staging = GameObject::New_ctor("BeatCam Inactive Camera Parent");
                staging->SetActive(false);
            }
            auto clone = staging ? Object::Instantiate(main->get_gameObject(), staging->get_transform(), false)
                                 : Object::Instantiate(main->get_gameObject());
            clone->set_tag("Untagged");
            if (menu) clone->SetActive(false);
            auto t = clone->get_transform();
            for (int i = t->get_childCount() - 1; i >= 0; i--) {
                auto child = t->GetChild(i)->get_gameObject();
                if (menu) child->SetActive(false);
                Object::Destroy(child);
            }
            for (auto component : clone->GetComponents<Component*>()) {
                auto const type = static_cast<std::string>(component->GetType()->get_Name());
                if (menu ? !menuComponents.contains(type) : strip.contains(type)) Object::DestroyImmediate(component);
            }
            auto cam = clone->GetComponent<Camera*>();
            cam->set_enabled(false);  // rendered by hand in LateUpdate, at the output frame rate
            cam->set_stereoTargetEye(StereoTargetEyeMask::None);
            cam->set_clearFlags(menu && main->get_clearFlags() == CameraClearFlags::Skybox ?
                                CameraClearFlags::Skybox : CameraClearFlags::SolidColor);
            if (staging) {
                t->SetParent(nullptr, false);
                Object::Destroy(staging);
            }
            return clone;
        }

        // The camera's own texture, sized like its part of the canvas (Camera2 Cam.UpdateRenderTextureAndView,
        // without render scale, kept inside the canvas), and where that part sits.
        FrameLayer TextureRect(CameraConfig const& c, int outWidth, int outHeight) {
            auto const p = CanvasLayout::ToPixels(c.viewRect, outWidth, outHeight);
            return {0, p.x, p.y, p.width, p.height};
        }

        // A portrait recorder shows the canvas's middle 9:16 at full height (see XrCapture): the x
        // positions of its edges as fractions of a width x height canvas, when the lines are on.
        std::vector<float> PortraitGuides(Config const& config) {
            if (!config.portrait) return {};
            // Exactly what BeatCam's portrait videos keep; the headset's recorder is within 3 px of it.
            float const half = float(CanvasLayout::PortraitWidth(config.width, config.height)) / float(config.width) / 2;
            return {.5f - half, .5f + half};
        }

        uint32_t NativeName(RenderTexture* texture) {
            return uint32_t(reinterpret_cast<uintptr_t>(static_cast<void*>(texture->GetNativeTexturePtr().m_value)));
        }

        std::pair<RenderTexture*, FrameLayer> CreateTexture(FrameLayer rect, bool encoder) {
            // The game writes glow into camera alpha, which a preview would draw as black. No alpha
            // channel: previews show the rendered RGB as an opaque image, like the encoder.
            auto const format = SystemInfo::SupportsRenderTextureFormat(RenderTextureFormat::RGB111110Float) ?
                                RenderTextureFormat::RGB111110Float : RenderTextureFormat::RGB565;
            auto rt = RenderTexture::New_ctor(rect.width, rect.height, 24, format);
            // No MSAA: the encoder samples this texture directly, and an MSAA target has no
            // single texture to sample.
            rt->set_antiAliasing(1);
            rt->set_useMipMap(false);
            rt->Create();
            if (encoder) rect.texture = NativeName(rt);
            // In a linear-color-space game every target samples as linear (sRGB ones decode, float
            // and plain ones store linear); in a gamma game all of them hold sRGB-encoded values.
            rect.linear = QualitySettings::get_activeColorSpace() == ColorSpace::Linear;
            return {rt, rect};
        }

        // The headset camera must draw BeatCam's HMD-only layer (world preview, camera handle); the
        // menu's camera leaves it out. Spectator cameras still drop it in BuildCullingMask.
        void ShowHmdOnlyLayer(Camera* main) { main->set_cullingMask(main->get_cullingMask() | Bit(Layer::HmdOnly)); }

        void ConfigureCamera(Camera* cam, CameraConfig const& c, Camera* main, RenderTexture* target) {
            cam->set_targetTexture(target);
            cam->set_forceIntoRenderTexture(true);
            cam->ResetAspect();
            cam->set_fieldOfView(c.fov);
            cam->set_orthographic(c.orthographic);
            cam->set_orthographicSize(c.fov * 0.0333f);  // Camera2's FOV-to-size factor
            // Unity draws nothing with the near plane at or past the far one (a 20 m near clip on the
            // Side style's 10 m far clip, or an edited file).
            float const far = std::max(c.farZ, .02f);
            cam->set_farClipPlane(far);
            cam->set_nearClipPlane(std::clamp(c.nearZ > 0 ? c.nearZ : main->get_nearClipPlane(), .01f, far - .01f));
            cam->set_depth(float(c.layer));
            cam->set_cullingMask(BuildCullingMask(main->get_cullingMask(), c));
        }

        // Views in drawing order, low layers first and equal layers by name, as CamerasFor orders a
        // scene; the list itself keeps its order (views don't move). shownOnly: without the ones the
        // views drawn over them hide completely, which needn't render or go into a video.
        template <typename Views>
        auto ByLayer(Views& views, bool shownOnly = false) {
            std::vector<decltype(&views.front())> order;
            for (auto& v : views) order.push_back(&v);
            std::ranges::sort(order, [](auto a, auto b) {
                return std::tie(a->config.layer, a->config.name) < std::tie(b->config.layer, b->config.name);
            });
            if (shownOnly) {
                std::vector<CanvasLayout::Pixels> rects;
                for (auto v : order) rects.push_back({v->layer.x, v->layer.y, v->layer.width, v->layer.height});
                for (size_t i = order.size(); i-- > 0;)
                    if (CanvasLayout::Covered(rects[i], std::span(rects).subspan(i + 1))) order.erase(order.begin() + i);
            }
            return order;
        }

        std::unique_ptr<PreviewScreen> ShowOutput(SpectatorState const& s, bool inSong) {
            auto screen = std::make_unique<PreviewScreen>(nullptr);
            float const aspect = float(s.config.width) / s.config.height;
            float const width = inSong ? 1.15f : 1.35f;
            // Menu: above and left of the leaderboard, so it covers none of its buttons, and tilted
            // down toward the player.
            screen->PlaceInWorld(inSong ? Vector3(2.15f, 1.62f, 3.5f) : Vector3(1.65f, 2.65f, 3.3f),
                                 Quaternion::Euler(inSong ? 0 : -12, inSong ? 25 : 27, 0), width, width / aspect);
            std::vector<PreviewLayer> layers;
            for (auto v : ByLayer(s.views)) layers.push_back({v->texture.ptr(), v->layer});
            screen->SetLayers(layers, s.config.width, s.config.height, PortraitGuides(s.config));
            return screen;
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
            // Camera2 also skipped a target of 0, which left the camera turned when the track came back.
            if (v.rotateAmount == targetRotation) return;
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
            auto active = v.player->Update(dt, songTime, [&](int i, bool reset) {
                auto const& f = frames[i];
                if (reset) v.lastFov = v.fov = v.config.fov;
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
        // holdScripts: the song is paused, so movement scripts stay where they are (except CameraPlus
        // scripts made to keep moving in the pause menu).
        void UpdateView(SpectatorState& s, View& v, float dt, float songTime, bool holdScripts = false) {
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
                UpdateMovementScript(v, holdScripts && !v.script->activeInPause ? 0 : dt, songTime);
                apply(v.scriptPos, v.scriptRot, false);
            }

            auto t = v.camera->get_transform();
            t->set_position(pos);
            t->set_rotation(rot);
            v.camera->set_fieldOfView(v.fov);
            // Script keyframes zoom orthographic cameras too (ConfigureCamera's factor).
            if (c.orthographic) v.camera->set_orthographicSize(v.fov * 0.0333f);
        }

        // Draws the view's camera into its texture. Unity drops render textures with a lost graphics
        // context (an app pause can take it) and makes them again under new GL names, which capture
        // samples by, so a lost one is made again here and its new name taken.
        void RenderView(View& v) {
            if (!v.texture->IsCreated()) {
                v.texture->Create();
                if (v.layer.texture) v.layer.texture = NativeName(v.texture.ptr());
            }
            v.camera->Render();
        }

        // A new texture shows leftover GPU memory until the camera first draws into it, so a
        // preview renders once before it is shown.
        void RenderNow(SpectatorState& s, View& v) {
            UpdateView(s, v, 0, 0);
            RenderView(v);
        }

        SafePtrUnity<MenuPreviewRunner> menuPreview;
        // The last level's head camera, compared only: it may already be destroyed.
        Camera* lastLevelCamera = nullptr;

        MenuPreviewState* GetMenuPreview() {
            if (menuPreview && menuPreview->state && menuPreview->state->main) return menuPreview->state;
            StopMenuPreviews();
            auto main = Camera::get_main();
            if (!main) return nullptr;
            auto host = GameObject::New_ctor("BeatCam Menu Preview Rig");
            menuPreview = host->AddComponent<MenuPreviewRunner*>();
            menuPreview->state = new MenuPreviewState;
            menuPreview->state->main = main;
            menuPreview->state->output.head = main->get_transform();
            ShowHmdOnlyLayer(main);
            return menuPreview->state;
        }

        void DropMenuRigIfIdle() {
            if (menuPreview && !menuPreview->state->monitor && !menuPreview->state->studio && !menuPreview->state->output.outputPreview &&
                menuPreview->state->output.views.empty())
                StopMenuPreviews();
        }

        void ClearStudio(MenuPreviewState& state) {
            state.studio.reset();
            for (auto& v : state.studioViews) v.Release();
            state.studioViews.clear();
        }

        // capture: the view also feeds the recorder and casting, which need its GL texture.
        View CreateMenuView(Camera* main, CameraConfig const& config, FrameLayer rect, bool capture) {
            View view{config};
            auto go = CloneHeadCamera(main, true);
            go->set_name("BeatCam Menu Camera");
            go->set_layer(Layer::HmdOnly);
            view.camera = go->GetComponent<Camera*>();
            view.camera->set_rect(Rect(0, 0, 1, 1));
            view.camera->ResetProjectionMatrix();
            view.camera->ResetWorldToCameraMatrix();
            auto [texture, layer] = CreateTexture(rect, capture);
            view.texture = texture;
            view.layer = layer;
            ConfigureCamera(view.camera.ptr(), config, main, texture);
            view.fov = config.fov;
            go->SetActive(true);
            return view;
        }

        // The monitor's canvas: the output's shape at a cheaper size, so cameras sit where they record.
        std::pair<int, int> MonitorSize(Config const& config) { return {640, std::max(16, 640 * config.height / config.width)}; }

        View* FindView(std::vector<View>& views, std::string const& name) {
            auto it = std::ranges::find_if(views, [&](View const& v) { return v.config.name == name; });
            return it == views.end() ? nullptr : &*it;
        }

        void ComposeMonitor(MenuPreviewState& state) {
            auto const [width, height] = MonitorSize(state.monitorConfig);
            std::vector<PreviewLayer> layers;
            for (auto view : ByLayer(state.monitorViews))
                layers.push_back({view->texture.ptr(), view->layer, view->config.name, view->config.name == state.selected});
            state.monitor->SetLayers(layers, width, height, PortraitGuides(state.monitorConfig));
        }

        void ClearMonitor(MenuPreviewState& state) {
            state.gizmo.reset();
            state.onRelease = {};
            state.monitor.reset();
            for (auto& v : state.monitorViews) v.Release();
            state.monitorViews.clear();
            state.previewParent.clear();
        }

        // The menu cameras' latest render goes to the headset's capture and the manual recording.
        void ShowMenuCapture(SpectatorState const& output) {
            if (!kReplaceCapture || output.views.empty()) return;
            std::vector<FrameLayer> layers;
            for (auto view : ByLayer(output.views, true)) layers.push_back(view->layer);
            FeedManualRecording(layers, output.config);
            XrCapture::Show(std::move(layers), output.config.width, output.config.height, output.config.portrait);
        }

        void ClearMenuOutput(SpectatorState& state) {
            if (!state.views.empty()) XrCapture::Hold();
            state.outputPreview.reset();
            for (auto& v : state.views) v.Release();
            state.views.clear();
        }

        Pose ConfiguredPose(CameraConfig const& config) {
            return Pose(Vec(config.targetPos), Euler(config.targetRot));
        }

        void SetViewPose(View& view, Pose pose) {
            auto const euler = pose.rotation.get_eulerAngles();
            std::array const position{pose.position.x, pose.position.y, pose.position.z};
            std::array const rotation{euler.x, euler.y, euler.z};
            std::ranges::copy(position, view.config.targetPos);
            std::ranges::copy(rotation, view.config.targetRot);
        }

        // How far the settings preview sits in front of its screen, toward the player, in meters.
        // shortcut: a fixed guess (0.4 was still too far); tune with the distance logged in OpenCameraPreview.
        constexpr float kPreviewForward = 1.0f;
    }

    void SyncMenuOutput(Config const& config, CameraSetup const& setup) {
        Guard("Updating the BeatCam output preview", [&] {
            if (config.preview == PreviewVisibility::Hidden && !kReplaceCapture) {
                if (menuPreview) {
                    ClearMenuOutput(menuPreview->state->output);
                    menuPreview->state->output.config = config;
                }
                DropMenuRigIfIdle();
                return;
            }
            auto state = GetMenuPreview();
            if (!state) return;
            auto& output = state->output;
            // Rebuilt cameras keep their smoothing, so a settings change doesn't snap a view to the head.
            std::unordered_map<std::string, std::pair<Vector3, Quaternion>> smoothing;
            for (auto const& v : output.views)
                if (v.smoothReady) smoothing.emplace(v.config.name, std::pair{v.smoothPos, v.smoothRot});
            ClearMenuOutput(output);
            output.config = config;
            if (!kReplaceCapture) {
                // The world screen alone uses the output aspect and layer layout at a smaller menu resolution.
                output.config.width = std::min(config.width, 960);
                output.config.height = std::max(16, output.config.width * config.height / config.width);
            }
            for (auto const& camera : CamerasFor(setup, {SceneType::Menu})) {
                auto& view = output.views.emplace_back(CreateMenuView(state->main.ptr(), camera,
                                                                      TextureRect(camera, output.config.width, output.config.height), kReplaceCapture));
                if (auto it = smoothing.find(camera.name); it != smoothing.end()) {
                    view.smoothReady = true;
                    std::tie(view.smoothPos, view.smoothRot) = it->second;
                }
                RenderNow(output, view);
            }
            // Right away, so recordings never flash the game's view while cameras are rebuilt.
            ShowMenuCapture(output);
            if (output.views.empty()) XrCapture::Stop();
            if (config.preview != PreviewVisibility::Hidden) output.outputPreview = ShowOutput(output, false);
        });
    }

    void RestoreMenuOutput() {
        Guard("Restoring the BeatCam output preview", [] {
            if (menuPreview && (menuPreview->state->output.outputPreview || !menuPreview->state->output.views.empty())) return;
            auto const config = LoadConfig();
            if (config.preview != PreviewVisibility::Hidden || kReplaceCapture) SyncMenuOutput(config, LoadCameraSetup());
        });
    }

    void RestoreMenuOutputWhenReady() {
        Guard("Waiting for the menu camera", [] {
            // Already running on the current camera (a menu scene change inside the menu): keep it.
            Camera* main = Camera::get_main();
            if (menuPreview && menuPreview->state && menuPreview->state->main && menuPreview->state->main.ptr() == main) return;
            StopMenuPreviews();
            auto host = GameObject::New_ctor("BeatCam Menu Preview Rig");
            menuPreview = host->AddComponent<MenuPreviewRunner*>();
            menuPreview->state = new MenuPreviewState;
            menuPreview->state->waiting = true;
            // Waiting for any camera other than the level's, so a menu camera that is already main
            // starts right away.
            menuPreview->state->levelCamera = lastLevelCamera;
        });
    }

    bool StartManualRecording() {
        if (manualRecording) return true;
        Guard("Starting a recording", [] {
            // Nothing would feed it (also on app resume, after the last camera was deleted).
            if (LoadCameraSetup().cameras.empty()) {
                WARNING("Not recording: there are no cameras");
                return;
            }
            auto const config = LoadConfig();
            manualRecording = StartRecording(config);
            if (!manualRecording) return;
            // The game audio also paces the microphone. ManualRecorder::Update keeps it tapped.
            if (config.audio || config.microphone) {
                SetAudioTarget(manualRecording);
                TapActiveListener();
            }
            if (!manualHost) {
                auto go = GameObject::New_ctor("BeatCam Manual Recording");
                Object::DontDestroyOnLoad(go);
                manualHost = go->AddComponent<ManualRecorder*>();
            }
        });
        return manualRecording != nullptr;
    }

    void StopManualRecording() {
        Guard("Stopping the recording", [] { EndManualRecording(false); });
    }

    bool ManualRecordingActive() { return manualRecording != nullptr; }

    void ManualRecorder::Update() {
        // Scene loads switch the active listener, and a level's tap goes with its spectator, so
        // follow whichever is active; otherwise the recording loses the game audio around loads.
        if (!manualRecording || (tappedListener && tappedListener->get_isActiveAndEnabled() && activeTap)) return;
        Guard("Following the game audio", [] { TapActiveListener(); });
    }

    void ManualRecorder::OnApplicationPause(bool pauseStatus) {
        Guard("Handling app pause", [&] {
            if (pauseStatus && manualRecording) {
                // The app may be killed while suspended, so finish the file now.
                INFO("App paused; finishing the recording");
                EndManualRecording(true);
                resumeRecording = true;
            } else if (!pauseStatus && resumeRecording) {
                resumeRecording = false;
                INFO("App resumed; starting a new recording");
                StartManualRecording();
            }
        });
    }

    void OpenCameraPreview(Transform* parent, Config const& config, CameraSetup const& setup, std::string const& selected) {
        Guard("Opening the BeatCam monitor", [&] {
            auto state = GetMenuPreview();
            if (!state) return;
            // Rebuilt cameras keep their smoothing, so reopening doesn't snap a view to the head.
            std::unordered_map<std::string, std::pair<Vector3, Quaternion>> smoothing;
            for (auto const& v : state->monitorViews)
                if (v.smoothReady) smoothing.emplace(v.config.name, std::pair{v.smoothPos, v.smoothRot});
            ClearMonitor(*state);
            state->previewParent = parent;
            state->monitorConfig = config;
            state->selected = selected;
            auto const [width, height] = MonitorSize(config);
            for (auto const& camera : setup.cameras) {
                auto& view = state->monitorViews.emplace_back(CreateMenuView(state->main.ptr(), camera, TextureRect(camera, width, height), false));
                if (auto it = smoothing.find(camera.name); it != smoothing.end()) {
                    view.smoothReady = true;
                    std::tie(view.smoothPos, view.smoothRot) = it->second;
                }
                RenderNow(state->output, view);
            }
            state->monitor = std::make_unique<PreviewScreen>(parent);
            state->monitor->PullForward(kPreviewForward);
            auto const head = state->main->get_transform()->get_position();
            auto const at = parent->get_position();
            INFO("Settings preview screen is {:.2f} m from the head before moving {:.2f} m closer",
                 std::sqrt((at.x - head.x) * (at.x - head.x) + (at.z - head.z) * (at.z - head.z)), kPreviewForward);
            ComposeMonitor(*state);
            state->monitor->FaceViewer(head);
        });
    }

    void UpdateCameraPreview(CameraConfig const& camera) {
        Guard("Updating the BeatCam monitor", [&] {
            if (!menuPreview || !menuPreview->state->monitor) return;
            auto& state = *menuPreview->state;
            auto view = FindView(state.monitorViews, camera.name);
            if (!view) return;
            auto const [width, height] = MonitorSize(state.monitorConfig);
            auto const rect = TextureRect(camera, width, height);
            RenderTexture* previous = nullptr;
            if (rect.width != view->layer.width || rect.height != view->layer.height) {
                previous = view->texture.ptr();
                auto [texture, layer] = CreateTexture(rect, false);
                view->texture = texture;
                view->layer = layer;
            } else {
                // Only moved: the texture stays and is drawn somewhere else.
                view->layer.x = rect.x;
                view->layer.y = rect.y;
            }
            view->config = camera;
            view->fov = camera.fov;
            ConfigureCamera(view->camera.ptr(), camera, state.main.ptr(), view->texture.ptr());
            if (previous) RenderNow(state.output, *view);
            ComposeMonitor(state);
            if (previous) Object::Destroy(previous);  // after the monitor stopped showing it
            if (state.gizmo && camera.name == state.selected) state.gizmo->SetPose(ConfiguredPose(camera));
        });
    }

    void PreviewCameraArea(CameraConfig const& camera) {
        Guard("Moving a camera on the BeatCam monitor", [&] {
            if (!menuPreview || !menuPreview->state->monitor) return;
            auto& state = *menuPreview->state;
            auto const [width, height] = MonitorSize(state.monitorConfig);
            state.monitor->MoveLayer(camera.name, TextureRect(camera, width, height));
        });
    }

    void SelectPreviewCamera(std::string const& name) {
        Guard("Highlighting the selected camera", [&] {
            if (!menuPreview || !menuPreview->state->monitor) return;
            menuPreview->state->selected = name;
            ComposeMonitor(*menuPreview->state);
        });
    }

    bool MoveMenuOutputCamera(CameraConfig const& camera) {
        bool moved = false;
        Guard("Moving a BeatCam menu camera", [&] {
            auto view = menuPreview ? FindView(menuPreview->state->output.views, camera.name) : nullptr;
            if (!view) {
                moved = true;  // not in the menu output
                return;
            }
            auto& output = menuPreview->state->output;
            auto const rect = TextureRect(camera, output.config.width, output.config.height);
            if (rect.width != view->layer.width || rect.height != view->layer.height) return;
            view->layer.x = rect.x;
            view->layer.y = rect.y;
            view->config.viewRect = camera.viewRect;
            view->config.layer = camera.layer;
            // The capture and recording take the new layout on the next frame, after it renders any
            // camera the change uncovered (a covered one isn't rendered).
            if (output.outputPreview) output.outputPreview = ShowOutput(output, false);
            moved = true;
        });
        return moved;
    }

    void SetMenuCameraGizmo(std::function<void(Pose)> onRelease) {
        Guard("Updating the BeatCam camera handle", [&] {
            if (!menuPreview || !menuPreview->state->monitor) return;
            auto& state = *menuPreview->state;
            state.gizmo.reset();
            state.onRelease = std::move(onRelease);
            auto view = FindView(state.monitorViews, state.selected);
            if (state.onRelease && view) state.gizmo = std::make_unique<WorldCamGizmo>(ConfiguredPose(view->config));
        });
    }

    void CloseCameraPreview() {
        Guard("Closing the BeatCam monitor", [&] {
            if (menuPreview) ClearMonitor(*menuPreview->state);
            DropMenuRigIfIdle();
        });
    }

    void OpenStudioPreview(Transform* parent) {
        Guard("Opening the studio preview", [&] {
            auto state = GetMenuPreview();
            if (!state) return;
            ClearStudio(*state);
            CameraConfig camera;
            camera.name = "Studio";
            camera.type = CameraType::Positionable;
            camera.visible.ui = false;  // the studio's own screens
            int const width = 640, height = 360;
            auto& view = state->studioViews.emplace_back(CreateMenuView(state->main.ptr(), camera, FrameLayer{0, 0, 0, width, height}, false));
            RenderNow(state->output, view);
            state->studio = std::make_unique<PreviewScreen>(parent);
            // Pull the preview off the angled side screen, keeping it above the timeline and clear of the center panel.
            auto const head = state->main->get_transform()->get_position();
            state->studio->PullForward(1.5f);
            state->studio->MoveToward(head, 1.02f);
            std::vector<PreviewLayer> const layers{{view.texture.ptr(), view.layer}};
            state->studio->SetLayers(layers, width, height);
            state->studio->FaceViewer(head);
        });
    }

    void SetStudioPreviewPose(Pose pose, float fov) {
        Guard("Moving the studio preview", [&] {
            if (!menuPreview || menuPreview->state->studioViews.empty()) return;
            auto& view = menuPreview->state->studioViews.front();
            view.camera->get_transform()->SetPositionAndRotation(pose.position, pose.rotation);
            view.camera->set_fieldOfView(fov);
        });
    }

    void CloseStudioPreview() {
        Guard("Closing the studio preview", [&] {
            if (menuPreview) ClearStudio(*menuPreview->state);
            DropMenuRigIfIdle();
        });
    }

    void StopMenuPreviews() {
        Guard("Closing the BeatCam menu previews", [&] {
            if (!menuPreview) return;
            auto go = menuPreview->get_gameObject();
            menuPreview.clear();
            go->SetActive(false);
            Object::Destroy(go);
        });
    }

    void MenuPreviewRunner::LateUpdate() {
        if (!state) return;
        Guard("Rendering the BeatCam menu previews", [&] {
            if (state->waiting) {
                Camera* main = Camera::get_main();
                if (main && main != state->levelCamera) {
                    INFO("Menu camera is back; starting the menu cameras");
                    state->waiting = false;
                    state->main = main;
                    state->output.head = main->get_transform();
                    ShowHmdOnlyLayer(main);
                    RestoreMenuOutput();
                } else if ((state->waitTime += Time::get_unscaledDeltaTime()) > 10) {
                    WARNING("The menu camera did not come back; menu cameras start with the main menu");
                    get_gameObject()->SetActive(false);
                    Object::Destroy(get_gameObject());
                }
                return;
            }
            if (!state->main) {
                get_gameObject()->SetActive(false);
                Object::Destroy(get_gameObject());
                return;
            }
            if (state->monitor && (!state->previewParent || !state->previewParent->get_gameObject()->get_activeInHierarchy()))
                ClearMonitor(*state);
            if (state->gizmo) {
                auto const change = state->gizmo->Update();
                if (change != WorldCamGizmo::Change::Idle) {
                    auto const pose = state->gizmo->Pose();
                    for (auto* views : {&state->output.views, &state->monitorViews})
                        for (auto& view : *views)
                            if (view.config.name == state->selected) SetViewPose(view, pose);
                    if (change == WorldCamGizmo::Change::Released && state->onRelease) {
                        auto callback = state->onRelease;
                        callback(pose);
                    }
                }
            }
            auto& output = state->output;
            if (!output.outputPreview && output.views.empty() && !state->monitor && !state->studio) {
                DropMenuRigIfIdle();
                return;
            }
            // A preview screen alone gets by with 30 fps; recordings and streams get the output rate.
            float const step = state->pacer.Step(kReplaceCapture ? output.config.fps : std::min(output.config.fps, 30),
                                                 Time::get_unscaledDeltaTime(), XrCapture::RefreshRate());
            if (step < 0) return;
            // Every output view keeps following the head, so one a settings change uncovers is in place;
            // only the ones that show render.
            for (auto& view : output.views) UpdateView(output, view, step, 0);
            for (auto view : ByLayer(output.views, true)) RenderView(*view);
            ShowMenuCapture(output);
            if (state->monitor) {
                // All of them: a Display drag can uncover any camera on the monitor before it is saved.
                state->monitor->FaceViewer(state->main->get_transform()->get_position());
                for (auto& view : state->monitorViews) {
                    UpdateView(output, view, step, 0);
                    RenderView(view);
                }
            }
            // Posed by the studio, so only drawn here.
            if (state->studio) state->studio->FaceViewer(state->main->get_transform()->get_position());
            for (auto& view : state->studioViews) RenderView(view);
        });
    }

    void MenuPreviewRunner::OnDestroy() {
        if (!state) return;
        Guard("Destroying the BeatCam menu previews", [&] {
            ClearMonitor(*state);
            ClearStudio(*state);
            ClearMenuOutput(state->output);
        });
        delete state;
        state = nullptr;
    }

    void SpectatorCamera::AttachTo(GlobalNamespace::AudioTimeSyncController* song) {
        Guard("Creating the spectator cameras", [&] {
            auto host = song->get_gameObject();
            if (host->GetComponent<SpectatorCamera*>()) return;
            Config config = LoadConfig();
            // The cameras also feed the headset's capture, so they run with recording off.
            if (!config.enabled && config.preview != PreviewVisibility::MenusAndSongs && !kReplaceCapture) return;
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
            INFO("Device {}, graphics API {} ({}), {} color space", static_cast<std::string>(SystemInfo::get_deviceModel()), api,
                 api == 11 ? "OpenGLES3" : api == 21 ? "Vulkan" : "other",
                 QualitySettings::get_activeColorSpace() == ColorSpace::Linear ? "linear" : "gamma");
        }

        auto main = Camera::get_main();
        if (!main) {
            ERROR("No main camera; spectator not created");
            return;
        }
        s.head = main->get_transform();
        ShowHmdOnlyLayer(main);
        lastLevelCamera = main;
        if (song) {
            // Recordings hold the game audio back by this (see Recording::PushAudio), also later
            // ones and a Start/Stop recording that is already running.
            float const latency = std::clamp(float(song->_audioLatency), 0.0f, 0.5f);
            Recording::SetGameAudioDelay(latency);
            INFO("Game audio latency {:.0f} ms", latency * 1000);
        }
        s.setup = LoadCameraSetup();

        std::vector<SceneType> candidates;
        if (Level::is360) candidates.push_back(SceneType::Playing360);
        candidates.push_back(SceneType::Playing);
        candidates.push_back(SceneType::Menu);
        auto const active = CamerasFor(s.setup, candidates);
        if (active.empty()) {
            WARNING("No cameras assigned to this scene in Scenes.json; not recording");
            XrCapture::Stop();
            return;
        }
        bool const showOutput = c.preview == PreviewVisibility::MenusAndSongs;
        // A running manual recording takes this song too, so it doesn't get its own file.
        bool const record = c.enabled && c.renderEnabled && !manualRecording;
        if (!showOutput && !record && !kReplaceCapture) {
            INFO("renderEnabled is false; measuring frame times only");
            return;
        }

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

        auto templateObject = CloneHeadCamera(main);
        static std::mt19937 random{std::random_device{}()};
        std::string list;
        for (auto const& cfg : active) {
            auto go = Object::Instantiate(templateObject);
            go->set_name("BeatCam_" + cfg.name);
            View v{cfg};
            v.camera = go->GetComponent<Camera*>();
            auto [rt, layer] = CreateTexture(TextureRect(cfg, c.width, c.height), record || kReplaceCapture);
            v.texture = rt;
            v.layer = layer;
            ConfigureCamera(v.camera.ptr(), cfg, main, rt);
            v.fov = v.lastFov = cfg.fov;
            // Camera2 picks one of the camera's scripts at random.
            std::vector<MovementScript const*> scripts;
            for (auto const& name : cfg.movement.scripts)
                if (auto it = s.setup.scripts.find(name); it != s.setup.scripts.end()) scripts.push_back(&it->second);
            if (!scripts.empty() && cfg.type != CameraType::FirstPerson) {
                v.script = scripts[std::uniform_int_distribution<size_t>(0, scripts.size() - 1)(random)];
                // Its first update, before the first render, puts the camera where the script starts:
                // on its last keyframe if it loops (as the studio previews it), else on its first.
                v.player.emplace(v.script);
            }
            list += cfg.name + (v.script ? " (scripted) " : " ");
            s.views.push_back(std::move(v));
        }
        Object::Destroy(templateObject);
        INFO("Cameras for this song: {}{}", list, Level::is360 ? "(360 level)" : "");

        if (showOutput) s.outputPreview = ShowOutput(s, true);
        if (!record) return;
        if (c.audio || c.microphone) {
            audioTap = TapActiveListener();
            if (!audioTap) WARNING("No active AudioListener; recording video only");
        }
        BeginRecording();
    }

    void SpectatorCamera::BeginRecording() {
        state->recording = StartRecording(state->config);
        if (state->recording && audioTap) SetAudioTarget(state->recording);
        state->songStopped = false;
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

            // The recording keeps the pause menu, voice included; only the stretches before the song
            // starts and after it ends are cut. Movement scripts hold whenever the song isn't playing.
            auto const songState = song ? song->get_state() : GlobalNamespace::AudioTimeSyncController_State::Playing;
            bool const paused = songState != GlobalNamespace::AudioTimeSyncController_State::Playing;
            bool const stopped = songState == GlobalNamespace::AudioTimeSyncController_State::Stopped;
            if (stopped != s.songStopped) {
                s.songStopped = stopped;
                if (s.recording) s.recording->SetPaused(stopped);
            }
            if (s.recording && !s.recording->AcceptsVideoFrames()) EndRecording(false);
            bool const live = s.outputPreview || kReplaceCapture;
            if ((stopped && !live) || (!s.recording && !live) || s.views.empty()) {
                s.pacer.sinceDraw = 0;
                return;
            }

            if (Level::is360 && !s.spawnRotation && (s.spawnLookupTimer -= dt) <= 0) {
                s.spawnLookupTimer = 1.0f;
                auto found = Object::FindObjectsOfType<GlobalNamespace::EnvironmentSpawnRotation*>();
                if (found.size() > 0) s.spawnRotation = found[0];
            }

            float const step = s.pacer.Step(s.config.fps, dt, XrCapture::RefreshRate());
            if (step < 0) return;
            float const songTime = song ? song->_songTime : 0;
            auto const t0 = std::chrono::steady_clock::now();
            std::vector<FrameLayer> layers;
            for (auto v : ByLayer(s.views, true)) {
                if (!v->camera || !v->texture) continue;
                UpdateView(s, *v, step, songTime, paused);
                RenderView(*v);
                layers.push_back(v->layer);
            }
            s.renderCpuMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            s.renders++;
            FeedManualRecording(layers, s.config);  // pauses included
            if (kReplaceCapture) XrCapture::Show(layers, s.config.width, s.config.height, s.config.portrait);
            if (s.recording && !stopped)
                RenderBridge::QueueFrame(s.recording, InFrame(std::move(layers), RecordingFrame(s.config)), s.recording->VideoFramePtsNs());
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
        // Menus draw their picture when their sound plays, so a running recording stops holding it back.
        Recording::SetGameAudioDelay(0);
        if (!state) return;
        Guard("Destroying the spectator cameras", [&] {
            EndRecording(false);
            XrCapture::Hold();  // until the menu cameras take over
            if (audioTap) Object::Destroy(audioTap);
            // Unity queues the texture releases behind our pending render-thread events.
            state->outputPreview.reset();
            for (auto& v : state->views) v.Release();
        });
        Level::relayerWalls = false;
        Level::is360 = false;  // menu cameras must not take the level's 360 offset handling
        delete state;
        state = nullptr;
    }

    void AudioTap::OnAudioFilterRead(ArrayW<float> data, int channels) {
        if (channels > 0) PushAudioToTarget(data.begin(), int(data.size()) / channels, channels);
    }
}
