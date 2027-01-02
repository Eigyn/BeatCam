#include "SpectatorCamera.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <ctime>
#include <exception>
#include <filesystem>
#include <list>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "Avatar.hpp"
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
#include "PoseMath.hpp"
#include "PreviewScreen.hpp"
#include "Recording.hpp"
#include "RenderBridge.hpp"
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

DEFINE_TYPE(Qamera2, SpectatorCamera);
DEFINE_TYPE(Qamera2, AudioTap);
DEFINE_TYPE(Qamera2, MenuPreviewRunner);
DEFINE_TYPE(Qamera2, ManualRecorder);

using namespace UnityEngine;

// bs-cordl value types start uninitialized, so every Vector3 and Quaternion here gets explicit values.
namespace Qamera2 {
    using namespace PoseMath;

    // The pose logic is ported from Camera2 (MIT): Middlewares/Smoothfollow.cs, Follow360.cs,
    // MovementScriptProcessor.cs and the transformer order of Utils/TransformChain.cs.
    struct View {
        CameraConfig config;
        SafePtrUnity<Camera> camera;
        SafePtrUnity<Transform> transform;
        // One per camera: sharing one through Camera.rect breaks the game's post-processing.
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
        CameraSetup setup;  // the views' scripts point into it
        std::list<View> views;
        std::vector<View*> shown;
        SafePtrUnity<Transform> head;
        SafePtrUnity<GlobalNamespace::EnvironmentSpawnRotation> spawnRotation;
        float spawnLookupTimer = 0;
        Vector3 roomCenter = Vector3(0, 0, 0);
        std::shared_ptr<Recording> recording;
        std::unique_ptr<PreviewScreen> outputPreview;
        FramePacer pacer;
        bool songStopped = false;
        bool resumeAfterAppPause = false;
        int frames = 0, renders = 0;
        float windowTime = 0, worstFrame = 0;
        double renderCpuMs = 0;
    };

    struct MenuPreviewState {
        SafePtrUnity<Camera> main;
        SafePtrUnity<Transform> previewParent;
        SpectatorState output;
        std::unique_ptr<PreviewScreen> monitor;
        std::list<View> monitorViews;
        Config monitorConfig;
        std::string selected;
        std::unique_ptr<WorldCamGizmo> gizmo;
        std::function<void(Pose)> onRelease;
        std::unique_ptr<PreviewScreen> studio;
        std::list<View> studioViews;
        FramePacer pacer;
        bool waiting = false;
        float waitTime = 0;
        Camera* levelCamera = nullptr;  // compared only: it may be destroyed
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
        Quaternion Euler(float const (&e)[3]) { return PoseMath::Euler<Quaternion>(e[0], e[1], e[2]); }

        float ClampAngle(float angle, float from, float to) {
            if (angle > 180) angle -= 360;
            return std::clamp(angle, from, to);
        }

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

        struct VideoFrame {
            int width, height, offsetX;
        };

        VideoFrame RecordingFrame(Config const& c) {
            if (!c.portrait) return {c.width, c.height, 0};
            int const w = CanvasLayout::PortraitWidth(c.width, c.height);
            return {w, c.height, (c.width - w) / 2};
        }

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
            std::string const file = "/Qamera2_" + Timestamp() + ".mp4";
            s.path = c.outputDir + file;
            if (auto r = Recording::Start(s)) return r;
            std::string const fallback = DataDir() + "Recordings";
            std::error_code ec;
            std::filesystem::create_directories(fallback, ec);
            s.path = fallback + file;
            return Recording::Start(s);
        }

        std::shared_ptr<Recording> manualRecording;
        SafePtrUnity<ManualRecorder> manualHost;
        SafePtrUnity<AudioListener> tappedListener;
        SafePtrUnity<AudioTap> activeTap;

        // Unity mixes through the one active and enabled listener; a filter on any other is never called.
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
            // Destroy would come too late: a restart on app resume would still find this tap.
            if (activeTap) Object::DestroyImmediate(activeTap.ptr());
            RenderBridge::QueueEnd(manualRecording);
            manualRecording->Stop(immediate);
            manualRecording.reset();
        }

        void FeedManualRecording(std::vector<FrameLayer> const& layers, Config const& config) {
            if (!manualRecording) return;
            if (!manualRecording->AcceptsVideoFrames()) {
                EndManualRecording(false);
                return;
            }
            auto const frame = RecordingFrame(config);
            if (manualRecording->Width() != frame.width || manualRecording->Height() != frame.height) {
                WARNING("The video size changed to {}x{}; saving the recording", frame.width, frame.height);
                EndManualRecording(false);
                return;
            }
            RenderBridge::QueueFrame(manualRecording, InFrame(layers, frame), manualRecording->VideoFramePtsNs());
        }

        void LogStats(SpectatorState& s) {
            INFO("Perf: {:.1f} fps, worst {:.1f} ms, {} renders of {} cameras, Render() {:.2f} ms CPU", s.frames / s.windowTime,
                 s.worstFrame * 1000, s.renders, s.views.size(), s.renders ? s.renderCpuMs / s.renders : 0.0);
            s.frames = s.renders = 0;
            s.windowTime = s.worstFrame = 0;
            s.renderCpuMs = 0;
        }

        // Ported from Camera2 Behaviours/Cam.cs (MIT).
        GameObject* CloneHeadCamera(Camera* main, bool menu = false) {
            // MainCameraCullingMask is not in Camera2's list: on Quest it would reset our masks.
            static constexpr std::string_view strip[]{"AudioListener", "LIV", "MainCamera", "MeshCollider", "TrackedPoseDriver",
                                                      "DepthTextureController", "MainCameraCullingMask"};
            // An allowlist: other mods' components must go before the clone can run their callbacks.
            static constexpr std::string_view menuComponents[]{"Transform", "Camera", "Skybox", "MainEffectController",
                                                               "ImageEffectController", "BloomPrePass"};
            GameObject* staging = nullptr;
            if (menu) {
                staging = GameObject::New_ctor("Qamera2 Inactive Camera Parent");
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
                if (!component) continue;
                std::string_view const type = il2cpp_functions::class_get_name(
                    il2cpp_functions::object_get_class(reinterpret_cast<Il2CppObject*>(component)));
                if (menu ? !std::ranges::contains(menuComponents, type) : std::ranges::contains(strip, type))
                    Object::DestroyImmediate(component);
            }
            auto cam = clone->GetComponent<Camera*>();
            cam->set_enabled(false);
            cam->set_stereoTargetEye(StereoTargetEyeMask::None);
            cam->set_clearFlags(menu && main->get_clearFlags() == CameraClearFlags::Skybox ?
                                CameraClearFlags::Skybox : CameraClearFlags::SolidColor);
            if (staging) {
                t->SetParent(nullptr, false);
                Object::Destroy(staging);
            }
            return clone;
        }

        FrameLayer TextureRect(CameraConfig const& c, int outWidth, int outHeight) {
            auto const p = CanvasLayout::ToPixels(c.viewRect, outWidth, outHeight);
            return {0, p.x, p.y, p.width, p.height};
        }

        std::vector<float> PortraitGuides(Config const& config) {
            if (!config.portrait) return {};
            float const half = float(CanvasLayout::PortraitWidth(config.width, config.height)) / float(config.width) / 2;
            return {.5f - half, .5f + half};
        }

        // Call after every Create: the texture's alpha is the game's glow, which a preview would draw as black.
        uint32_t OpaqueName(RenderTexture* texture) {
            auto const name = uint32_t(reinterpret_cast<uintptr_t>(static_cast<void*>(texture->GetNativeTexturePtr().m_value)));
            RenderBridge::QueueIgnoreAlpha(name);
            return name;
        }

        std::pair<RenderTexture*, FrameLayer> CreateTexture(FrameLayer rect, bool capture) {
            // The game's bloom reads glow from alpha. In a format without alpha every pixel glows, and the picture is white.
            auto rt = RenderTexture::New_ctor(rect.width, rect.height, 24, RenderTextureFormat::ARGB32);
            rt->set_antiAliasing(1);  // an MSAA target has no single texture for the encoder to sample
            rt->set_useMipMap(false);
            rt->Create();
            auto const name = OpaqueName(rt);
            if (capture) rect.texture = name;
            rect.linear = QualitySettings::get_activeColorSpace() == ColorSpace::Linear;
            return {rt, rect};
        }

        void ShowHmdOnlyLayer(Camera* main) { main->set_cullingMask(main->get_cullingMask() | Bit(Layer::HmdOnly)); }

        void ConfigureCamera(Camera* cam, CameraConfig const& c, Camera* main, RenderTexture* target) {
            cam->set_targetTexture(target);
            cam->set_forceIntoRenderTexture(true);
            cam->ResetAspect();
            cam->set_fieldOfView(c.fov);
            cam->set_orthographic(c.orthographic);
            cam->set_orthographicSize(c.fov * 0.0333f);  // Camera2's FOV-to-size factor
            // Unity draws nothing with the near plane at or past the far one.
            float const far = std::max(c.farZ, .02f);
            cam->set_farClipPlane(far);
            cam->set_nearClipPlane(std::clamp(c.nearZ > 0 ? c.nearZ : main->get_nearClipPlane(), .01f, far - .01f));
            cam->set_depth(float(c.layer));
            cam->set_cullingMask(BuildCullingMask(main->get_cullingMask(), c));
        }

        std::vector<View*> ByLayer(std::list<View>& views) {
            std::vector<View*> order;
            for (auto& v : views) order.push_back(&v);
            std::ranges::sort(order, DrawsBefore, [](auto v) -> auto const& { return v->config; });
            return order;
        }

        // Cached: every change to the views or their layout must clear `shown`.
        std::vector<View*> const& Shown(SpectatorState& s) {
            if (!s.shown.empty()) return s.shown;
            s.shown = ByLayer(s.views);
            std::vector<CanvasLayout::Pixels> rects;
            for (auto v : s.shown) rects.push_back({v->layer.x, v->layer.y, v->layer.width, v->layer.height});
            for (size_t i = rects.size(); i-- > 0;)
                if (CanvasLayout::Covered(rects[i], std::span(rects).subspan(i + 1))) s.shown.erase(s.shown.begin() + i);
            return s.shown;
        }

        std::unique_ptr<PreviewScreen> ShowOutput(SpectatorState& s, bool inSong) {
            auto screen = std::make_unique<PreviewScreen>(nullptr);
            float const aspect = float(s.config.width) / s.config.height;
            float const width = inSong ? 1.15f : 1.35f;
            screen->PlaceInWorld(inSong ? Vector3(2.15f, 1.62f, 3.5f) : Vector3(1.65f, 2.65f, 3.3f),
                                 PoseMath::Euler<Quaternion>(inSong ? 0 : -12, inSong ? 25 : 27, 0), width, width / aspect);
            std::vector<PreviewLayer> layers;
            for (auto v : Shown(s)) layers.push_back({v->texture.ptr(), v->layer});
            screen->SetLayers(layers, s.config.width, s.config.height, PortraitGuides(s.config));
            return screen;
        }

        // From Camera2 Utils/GameScenes.cs (MIT): the platform outline isn't on the floor's layer.
        void MovePlatformToItsLayer() {
            for (char const* path : {"Environment/PlayersPlace/Construction", "Environment/PlayersPlace/Frame",
                                     "Environment/PlayersPlace/RectangleFakeGlow"})
                if (auto go = GameObject::Find(path)) go->set_layer(Layer::PlayerPlatform);
        }

        void UpdateSmoothFollow(View& v, Transform* head, float dt) {
            auto const& sf = v.config.smoothFollow;
            Vector3 pos(0, 0, 0);
            Quaternion rot = kIdentity;
            head->GetPositionAndRotation(byref(pos), byref(rot));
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
                rot = PoseMath::Euler<Quaternion>(e.x, e.y, e.z);
            }
            if (!v.smoothReady) {
                v.smoothPos = pos;
                v.smoothRot = rot;
                v.smoothReady = true;
            } else {
                v.smoothPos = Lerp(v.smoothPos, pos, std::clamp(dt * sf.position, 0.0f, 1.0f));
                v.smoothRot = Quaternion::Slerp(v.smoothRot, rot, dt * sf.rotation);
            }
        }

        void UpdateFollow360(View& v, Vector3 offsetPos, Vector3 roomCenter, float targetRotation, float dt) {
            if (v.rotateAmount == targetRotation) return;
            float step = targetRotation;
            if (std::abs(v.rotateAmount - targetRotation) > 0.3f) step = LerpAngle(v.rotateAmount, targetRotation, dt * v.config.follow360.smoothing);
            Quaternion const r = PoseMath::Euler<Quaternion>(0, step, 0);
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
            v.scriptPos = Lerp(v.lastPos, Vec(f.position), p);
            v.scriptRot = Quaternion::Lerp(v.lastRot, Euler(f.rotation), p);
            if (f.fov > 0) v.fov = v.lastFov + (f.fov - v.lastFov) * p;
        }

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
            bool const absolute = c.type != CameraType::Positionable && !c.smoothFollow.pivotingOffset && !Level::is360;
            apply(offsetPos, fromOrigin ? kIdentity : Euler(c.targetRot), absolute);

            if (c.type == CameraType::Positionable && c.follow360.enabled && Level::is360 && s.spawnRotation) {
                UpdateFollow360(v, offsetPos, s.roomCenter, s.spawnRotation->_targetRotation, dt);
                apply(v.follow360Pos, v.follow360Rot, true);
            }

            if (scripted) {
                UpdateMovementScript(v, holdScripts && !v.script->activeInPause ? 0 : dt, songTime);
                apply(v.scriptPos, v.scriptRot, false);
            }

            v.transform->SetPositionAndRotation(pos, rot);
            v.camera->set_fieldOfView(v.fov);
            if (c.orthographic) v.camera->set_orthographicSize(v.fov * 0.0333f);
        }

        // An app pause can lose the textures. Unity would make them again under new GL names, which capture samples by.
        void RenderView(View& v) {
            if (!v.texture->IsCreated()) {
                v.texture->Create();
                auto const name = OpaqueName(v.texture.ptr());
                if (v.layer.texture) v.layer.texture = name;
            }
            Avatar::ShowTo(v.config.type == CameraType::FirstPerson ? AvatarViewer::FirstPerson : AvatarViewer::Positionable);
            if (v.config.visible.excludeAvatars) Avatar::HideAll();
            v.camera->Render();
            Avatar::Unhide();
            Avatar::ShowTo(AvatarViewer::Headset);
        }

        // A new texture shows leftover GPU memory until the camera first draws into it.
        void RenderNow(SpectatorState& s, View& v, float dt = 0) {
            UpdateView(s, v, dt, 0);
            RenderView(v);
        }

        SafePtrUnity<MenuPreviewRunner> menuPreview;
        // Compared only: it may be destroyed.
        Camera* lastLevelCamera = nullptr;

        MenuPreviewState* GetMenuPreview() {
            if (menuPreview && menuPreview->state && menuPreview->state->main) return menuPreview->state;
            StopMenuPreviews();
            auto main = Camera::get_main();
            if (!main) return nullptr;
            auto host = GameObject::New_ctor("Qamera2 Menu Preview Rig");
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

        View CreateMenuView(Camera* main, CameraConfig const& config, FrameLayer rect, bool capture) {
            View view{config};
            auto go = CloneHeadCamera(main, true);
            go->set_name("Qamera2 Menu Camera");
            go->set_layer(Layer::HmdOnly);
            view.camera = go->GetComponent<Camera*>();
            view.transform = go->get_transform();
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

        // Returns the old texture if it was replaced, for the caller to destroy once nothing shows it.
        RenderTexture* Reconfigure(View& view, CameraConfig const& config, FrameLayer rect, Camera* main, bool capture) {
            RenderTexture* previous = nullptr;
            if (rect.width != view.layer.width || rect.height != view.layer.height || !view.texture->IsCreated()) {
                previous = view.texture.ptr();
                auto [texture, layer] = CreateTexture(rect, capture);
                view.texture = texture;
                view.layer = layer;
            } else {
                view.layer.x = rect.x;
                view.layer.y = rect.y;
            }
            view.config = config;
            view.fov = config.fov;
            ConfigureCamera(view.camera.ptr(), config, main, view.texture.ptr());
            return previous;
        }

        std::pair<int, int> MonitorSize(Config const& config) { return {640, std::max(16, 640 * config.height / config.width)}; }

        View* FindView(std::list<View>& views, std::string const& name) {
            auto it = std::ranges::find_if(views, [&](View const& v) { return v.config.name == name; });
            return it == views.end() ? nullptr : &*it;
        }

        void ComposeMonitor(MenuPreviewState& state) {
            auto const [width, height] = MonitorSize(state.monitorConfig);
            std::vector<PreviewLayer> layers;
            for (auto view : ByLayer(state.monitorViews))
                layers.push_back({view->texture.ptr(), view->layer, view->config.name});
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

        void ShowMenuCapture(SpectatorState& output) {
            if (output.views.empty()) return;
            std::vector<FrameLayer> layers;
            for (auto view : Shown(output)) layers.push_back(view->layer);
            FeedManualRecording(layers, output.config);
            XrCapture::Show(std::move(layers), output.config.width, output.config.height, output.config.portrait);
        }

        void ClearMenuOutput(SpectatorState& state) {
            if (!state.views.empty()) XrCapture::Hold();
            state.outputPreview.reset();
            state.shown.clear();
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

        constexpr float kPreviewForward = 1.0f;
    }

    void SyncMenuOutput(Config const& config, CameraSetup const& setup) {
        Guard("Updating the Qamera2 output preview", [&] {
            auto state = GetMenuPreview();
            if (!state) return;
            auto& output = state->output;
            if (!output.views.empty()) XrCapture::Hold();  // before any of their textures goes
            output.outputPreview.reset();
            output.shown.clear();
            output.config = config;
            auto const cameras = CamerasFor(setup, {SceneType::Menu});
            for (auto it = output.views.begin(); it != output.views.end();) {
                if (it->camera && it->texture && std::ranges::contains(cameras, it->config.name, &CameraConfig::name)) {
                    ++it;
                } else {
                    it->Release();
                    it = output.views.erase(it);
                }
            }
            for (auto const& camera : cameras) {
                auto const rect = TextureRect(camera, config.width, config.height);
                auto view = FindView(output.views, camera.name);
                if (!view) view = &output.views.emplace_back(CreateMenuView(state->main.ptr(), camera, rect, true));
                else if (auto previous = Reconfigure(*view, camera, rect, state->main.ptr(), true)) Object::Destroy(previous);
                RenderNow(output, *view);
            }
            // Right away, so recordings never flash the game's view while cameras are rebuilt.
            ShowMenuCapture(output);
            if (output.views.empty()) XrCapture::Stop();
            if (config.preview != PreviewVisibility::Hidden) output.outputPreview = ShowOutput(output, false);
        });
    }

    void RestoreMenuOutput() {
        Guard("Restoring the Qamera2 output preview", [] {
            if (menuPreview && (menuPreview->state->output.outputPreview || !menuPreview->state->output.views.empty())) return;
            SyncMenuOutput(LoadConfig(), {LoadCameras(), LoadScenes()});
        });
    }

    void RestoreMenuOutputWhenReady() {
        Guard("Waiting for the menu camera", [] {
            Camera* main = Camera::get_main();
            if (menuPreview && menuPreview->state && menuPreview->state->main && menuPreview->state->main.ptr() == main) return;
            StopMenuPreviews();
            auto host = GameObject::New_ctor("Qamera2 Menu Preview Rig");
            menuPreview = host->AddComponent<MenuPreviewRunner*>();
            menuPreview->state = new MenuPreviewState;
            menuPreview->state->waiting = true;
            menuPreview->state->levelCamera = lastLevelCamera;
        });
    }

    bool StartManualRecording() {
        if (manualRecording) return true;
        Guard("Starting a recording", [] {
            if (LoadCameras().empty()) {
                WARNING("Not recording: there are no cameras");
                return;
            }
            auto const config = LoadConfig();
            manualRecording = StartRecording(config);
            if (!manualRecording) return;
            // The game audio paces the microphone too.
            if (config.audio || config.microphone) {
                SetAudioTarget(manualRecording);
                TapActiveListener();
            }
            if (!manualHost) {
                auto go = GameObject::New_ctor("Qamera2 Manual Recording");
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
        // Scene loads switch the active listener; without following it the recording loses the game audio.
        if (!manualRecording || (tappedListener && tappedListener->get_isActiveAndEnabled() && activeTap)) return;
        Guard("Following the game audio", [] { TapActiveListener(); });
    }

    void ManualRecorder::OnApplicationPause(bool pauseStatus) {
        Guard("Handling app pause", [&] {
            if (pauseStatus && manualRecording) {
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
        Guard("Opening the Qamera2 monitor", [&] {
            auto state = GetMenuPreview();
            if (!state) return;
            ClearMonitor(*state);
            state->previewParent = parent;
            state->monitorConfig = config;
            state->selected = selected;
            auto const [width, height] = MonitorSize(config);
            for (auto const& camera : setup.cameras)
                RenderNow(state->output, state->monitorViews.emplace_back(
                                             CreateMenuView(state->main.ptr(), camera, TextureRect(camera, width, height), false)));
            state->monitor = std::make_unique<PreviewScreen>(parent);
            state->monitor->PullForward(kPreviewForward);
            state->monitor->ShowNames(config.cameraNames);
            state->monitor->Highlight(selected);
            auto const head = state->output.head->get_position();
            auto const at = parent->get_position();
            INFO("Settings preview screen is {:.2f} m from the head before moving {:.2f} m closer", std::hypot(at.x - head.x, at.z - head.z),
                 kPreviewForward);
            ComposeMonitor(*state);
            state->monitor->FaceViewer(head);
        });
    }

    void UpdateCameraPreview(CameraConfig const& camera) {
        Guard("Updating the Qamera2 monitor", [&] {
            if (!menuPreview || !menuPreview->state->monitor) return;
            auto& state = *menuPreview->state;
            auto view = FindView(state.monitorViews, camera.name);
            if (!view) return;
            auto const [width, height] = MonitorSize(state.monitorConfig);
            bool const restacked = view->config.layer != camera.layer;
            auto const previous = Reconfigure(*view, camera, TextureRect(camera, width, height), state.main.ptr(), false);
            if (previous) RenderNow(state.output, *view);
            if (restacked || !state.monitor->MoveLayer(camera.name, view->layer, view->texture.ptr())) ComposeMonitor(state);
            if (previous) Object::Destroy(previous);
            if (state.gizmo && camera.name == state.selected) state.gizmo->SetPose(ConfiguredPose(camera));
        });
    }

    void PreviewCameraArea(CameraConfig const& camera) {
        Guard("Moving a camera on the Qamera2 monitor", [&] {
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
            menuPreview->state->monitor->Highlight(name);
        });
    }

    void ShowPreviewGrip(std::string const& name, std::optional<CanvasLayout::Grip> grip) {
        Guard("Lighting up a camera's frame", [&] {
            if (menuPreview && menuPreview->state->monitor) menuPreview->state->monitor->ShowGrip(name, grip);
        });
    }

    void ShowPreviewNames(bool show) {
        Guard("Showing the camera names", [&] {
            if (menuPreview && menuPreview->state->monitor) menuPreview->state->monitor->ShowNames(show);
        });
    }

    RectTransform* CameraPreviewFrame() {
        return menuPreview && menuPreview->state->monitor ? menuPreview->state->monitor->Frame() : nullptr;
    }

    bool MenuCameraGizmoAimed() { return menuPreview && menuPreview->state->gizmo && menuPreview->state->gizmo->IsAimed(); }

    bool MoveMenuOutputCamera(CameraConfig const& camera) {
        bool moved = false;
        Guard("Moving a Qamera2 menu camera", [&] {
            auto view = menuPreview ? FindView(menuPreview->state->output.views, camera.name) : nullptr;
            if (!view) {
                moved = true;
                return;
            }
            auto& output = menuPreview->state->output;
            auto const rect = TextureRect(camera, output.config.width, output.config.height);
            if (rect.width != view->layer.width || rect.height != view->layer.height) return;
            view->layer.x = rect.x;
            view->layer.y = rect.y;
            view->config.viewRect = camera.viewRect;
            view->config.layer = camera.layer;
            output.shown.clear();
            if (output.outputPreview) output.outputPreview = ShowOutput(output, false);
            moved = true;
        });
        return moved;
    }

    void SetMenuCameraGizmo(std::function<void(Pose)> onRelease) {
        Guard("Updating the Qamera2 camera handle", [&] {
            if (!menuPreview || !menuPreview->state->monitor) return;
            auto& state = *menuPreview->state;
            state.gizmo.reset();
            state.onRelease = std::move(onRelease);
            auto view = FindView(state.monitorViews, state.selected);
            if (state.onRelease && view) state.gizmo = std::make_unique<WorldCamGizmo>(ConfiguredPose(view->config));
        });
    }

    void CloseCameraPreview() {
        Guard("Closing the Qamera2 monitor", [&] {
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
            camera.visible.ui = false;
            int const width = 640, height = 360;
            auto& view = state->studioViews.emplace_back(CreateMenuView(state->main.ptr(), camera, FrameLayer{0, 0, 0, width, height}, false));
            RenderNow(state->output, view);
            state->studio = std::make_unique<PreviewScreen>(parent);
            auto const head = state->output.head->get_position();
            state->studio->PullForward(1.5f);
            state->studio->MoveToward(head, 1.02f);
            PreviewLayer const layers[]{{view.texture.ptr(), view.layer}};
            state->studio->SetLayers(layers, width, height);
            state->studio->FaceViewer(head);
        });
    }

    void SetStudioPreviewPose(Pose pose, float fov) {
        Guard("Moving the studio preview", [&] {
            if (!menuPreview || menuPreview->state->studioViews.empty()) return;
            auto& view = menuPreview->state->studioViews.front();
            view.transform->SetPositionAndRotation(pose.position, pose.rotation);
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
        Guard("Closing the Qamera2 menu previews", [&] {
            if (!menuPreview) return;
            auto go = menuPreview->get_gameObject();
            menuPreview.clear();
            go->SetActive(false);
            Object::Destroy(go);
        });
    }

    void MenuPreviewRunner::LateUpdate() {
        if (!state) return;
        Guard("Rendering the Qamera2 menu previews", [&] {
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
                auto const change = state->gizmo->Update(WorldCamGizmo::ReadHands());
                if (change != WorldCamGizmo::Change::Idle) {
                    auto const pose = state->gizmo->Pose();
                    for (auto* views : {&state->output.views, &state->monitorViews})
                        for (auto& view : *views)
                            if (view.config.name == state->selected) SetViewPose(view, pose);
                    if (change == WorldCamGizmo::Change::Released && state->onRelease) {
                        auto callback = state->onRelease;  // it may replace onRelease
                        callback(pose);
                    }
                }
            }
            auto& output = state->output;
            if (!output.outputPreview && output.views.empty() && !state->monitor && !state->studio) {
                DropMenuRigIfIdle();
                return;
            }
            float const step = state->pacer.Step(output.config.fps, Time::get_unscaledDeltaTime(), XrCapture::RefreshRate());
            if (step < 0) return;
            for (auto& view : output.views) UpdateView(output, view, step, 0);
            for (auto view : Shown(output)) RenderView(*view);
            ShowMenuCapture(output);
            if (state->monitor) {
                state->monitor->FaceViewer(output.head->get_position());
                for (auto& view : state->monitorViews) RenderNow(output, view, step);
            }
            if (state->studio) state->studio->FaceViewer(output.head->get_position());
            for (auto& view : state->studioViews) RenderView(view);
        });
    }

    void MenuPreviewRunner::OnDestroy() {
        if (!state) return;
        Guard("Destroying the Qamera2 menu previews", [&] {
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
            auto self = host->AddComponent<SpectatorCamera*>();
            self->song = song;
            self->state = new SpectatorState{LoadConfig()};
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

        Level::relayerWalls = std::any_of(active.begin(), active.end(), [](auto const& v) { return v.visible.walls != WallVisibility::Visible; });
        if (Level::relayerWalls) {
            // Wall cores are on their own layer now, which the headset must keep seeing.
            main->set_cullingMask(main->get_cullingMask() | Bit(Layer::WallTextures));
        }
        if (std::any_of(active.begin(), active.end(), [](auto const& v) { return !v.visible.floor; })) MovePlatformToItsLayer();

        for (auto vr : Object::FindObjectsOfType<GlobalNamespace::VRCenterAdjust*>()) {
            if (auto settings = vr->_settingsManager) {
                auto const center = settings->settings.room.center;
                s.roomCenter = Vector3(center.x, center.y, center.z);
                break;
            }
        }

        std::vector<CanvasLayout::Pixels> areas;
        for (auto const& cfg : active) areas.push_back(CanvasLayout::ToPixels(cfg.viewRect, c.width, c.height));
        auto templateObject = CloneHeadCamera(main);
        std::string list;
        for (size_t i = 0; i < active.size(); ++i) {
            auto const& cfg = active[i];
            if (CanvasLayout::Covered(areas[i], std::span(areas).subspan(i + 1))) {
                list += cfg.name + " (covered) ";
                continue;
            }
            auto& v = s.views.emplace_back(View{cfg});
            auto go = Object::Instantiate(templateObject);
            go->set_name("Qamera2_" + cfg.name);
            v.camera = go->GetComponent<Camera*>();
            v.transform = go->get_transform();
            auto [rt, layer] = CreateTexture(TextureRect(cfg, c.width, c.height), true);
            v.texture = rt;
            v.layer = layer;
            ConfigureCamera(v.camera.ptr(), cfg, main, rt);
            v.fov = v.lastFov = cfg.fov;
            std::vector<MovementScript const*> scripts;
            for (auto const& name : cfg.movement.scripts)
                if (auto it = s.setup.scripts.find(name); it != s.setup.scripts.end()) scripts.push_back(&it->second);
            if (!scripts.empty() && cfg.type != CameraType::FirstPerson) {
                v.script = scripts[std::random_device{}() % scripts.size()];
                v.player.emplace(v.script);
            }
            list += cfg.name + (v.script ? " (scripted) " : " ");
        }
        Object::Destroy(templateObject);
        INFO("Cameras for this song: {}{}", list, Level::is360 ? "(360 level)" : "");

        if (c.preview == PreviewVisibility::MenusAndSongs) s.outputPreview = ShowOutput(s, true);
        if (!c.enabled || !c.renderEnabled || manualRecording) return;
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
            using SongState = GlobalNamespace::AudioTimeSyncController_State;
            auto& s = *state;
            float const dt = Time::get_unscaledDeltaTime();
            s.frames++;
            s.worstFrame = std::max(s.worstFrame, dt);
            s.windowTime += dt;
            if (s.windowTime >= 30.0f) LogStats(s);

            SongState const songState = song ? song->_state : SongState::Playing;
            bool const paused = songState != SongState::Playing;
            bool const stopped = songState == SongState::Stopped;
            if (stopped != s.songStopped) {
                s.songStopped = stopped;
                if (s.recording) s.recording->SetPaused(stopped);
            }
            if (s.recording && !s.recording->AcceptsVideoFrames()) EndRecording(false);
            if (s.views.empty()) return;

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
            for (auto v : Shown(s)) {
                if (!v->camera || !v->texture) continue;
                UpdateView(s, *v, step, songTime, paused);
                RenderView(*v);
                layers.push_back(v->layer);
            }
            s.renderCpuMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            s.renders++;
            FeedManualRecording(layers, s.config);
            if (s.recording && !stopped)
                RenderBridge::QueueFrame(s.recording, InFrame(layers, RecordingFrame(s.config)), s.recording->VideoFramePtsNs());
            XrCapture::Show(std::move(layers), s.config.width, s.config.height, s.config.portrait);
        });
    }

    void SpectatorCamera::OnApplicationPause(bool pauseStatus) {
        if (!state) return;
        Guard("Handling app pause", [&] {
            if (pauseStatus && state->recording) {
                // The app may be killed while suspended, and Unity may not render again first.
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
        Recording::SetGameAudioDelay(0);
        if (!state) return;
        Guard("Destroying the spectator cameras", [&] {
            EndRecording(false);
            XrCapture::Hold();
            if (audioTap) Object::Destroy(audioTap);
            // Unity queues the texture releases behind our pending render-thread events.
            state->outputPreview.reset();
            for (auto& v : state->views) v.Release();
        });
        Level::relayerWalls = false;
        Level::is360 = false;
        delete state;
        state = nullptr;
    }

    void AudioTap::OnAudioFilterRead(ArrayW<float> data, int channels) {
        if (channels > 0) PushAudioToTarget(data.begin(), int(data.size()) / channels, channels);
    }
}
